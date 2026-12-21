#include "app/decision.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

#include "app/sensing.hpp"
#include "app/shared.hpp"
#include "drivers/imu.hpp"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "mc/core/hysteresis.hpp"
#include "mc/core/scorer.hpp"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-decide";
// Used for the vibration features only until the rotation is learned; the
// harmonic amplitudes are not used by learning or scoring before that.
constexpr double kPlaceholderRotationHz = 25.0;
constexpr std::uint32_t kDecisionsPerHistoryRecord = 60;

std::atomic<std::uint32_t> g_mains_mhz{50000};
std::atomic<std::uint32_t> g_fixed_rotation_mhz{0};
std::atomic<bool> g_cycle_mode{false};
std::atomic<bool> g_flush_history{false};
bool g_log_boot = true;

// Kept in RTC memory across deep sleep, so the alarm counters of cycle mode
// add up over several short wake windows.
constexpr std::uint32_t kRtcMagic = 0x4D434831;  // "MCH1"
struct RtcDecision {
    std::uint32_t magic;
    HysteresisState hysteresis;
};
RTC_DATA_ATTR RtcDecision g_rtc;

QueueHandle_t g_audio_queue = nullptr;

struct Runtime {
    MachineModel model;
    bool model_ready = false;
    StateMachine machine;
    Hysteresis hysteresis;
    Scorer scorer;
    Learner learner;
    SensorWindow window;
    Status status;
    ScoreResult score;
    // History aggregation over one minute.
    std::uint32_t minute_count = 0;
    double minute_peak_ewma = 0.0;
    bool minute_alarm = false;

    void configure() {
        StateMachineConfig machine_config;
        machine_config.t_start_seconds = model.t_start_seconds;
        machine_config.vibration_off_threshold_g = model.off_vibration_threshold_g;
        machine_config.sound_off_threshold_dbfs = model.off_sound_threshold_dbfs;
        machine.configure(machine_config);
        machine.reset();
        HysteresisConfig hysteresis_config;
        hysteresis_config.threshold_on = model.threshold_on;
        hysteresis_config.threshold_off = model.threshold_off;
        hysteresis = Hysteresis(hysteresis_config);
        score = ScoreResult{};
        publish_model(model, model_ready);
    }
};

void log_event(EventType type, const Runtime& runtime) {
    EventEntry event;
    event.unix_time = unix_time_now();
    event.type = type;
    event.state = runtime.status.state;
    event.top_feature = runtime.status.top_feature;
    event.ewma = static_cast<float>(runtime.status.ewma);
    event.top_z = static_cast<float>(runtime.status.top_z);
    if (!event_append(event)) {
        ESP_LOGW(kTag, "event log write failed");
    }
    ESP_LOGI(kTag, "event %s state=%s ewma=%.2f hint=%s", to_string(type),
             to_string(runtime.status.state), runtime.status.ewma,
             to_string(runtime.status.hint));
}

LearnerConfig learner_config() {
    LearnerConfig config;
    config.fixed_rotation_hz = g_fixed_rotation_mhz.load() / 1000.0;
    return config;
}

void handle_command(Runtime& runtime, double now_s) {
    switch (take_learn_request()) {
        case LearnCommand::Start:
            runtime.learner = Learner(learner_config());
            runtime.learner.start(now_s);
            runtime.hysteresis.reset();
            runtime.status.alarm = false;
            log_event(EventType::LearnStarted, runtime);
            break;
        case LearnCommand::Cancel:
            if (runtime.learner.active()) {
                runtime.learner.cancel();
                ESP_LOGI(kTag, "learning cancelled");
            }
            break;
        case LearnCommand::None:
            break;
    }
}

void learn_step(Runtime& runtime, const FeatureVector& features, double now_s,
                double rotation_hz) {
    LearnInput input;
    input.timestamp_s = now_s;
    input.features = features;
    input.rotation_valid = rotation_hz > 0.0;
    if (runtime.learner.phase() == LearnPhase::Rotation &&
        runtime.window.vibration_ready) {
        double estimate = 0.0;
        if (estimate_rotation_hz(runtime.window.vibration.data(),
                                 kVibrationWindowSize,
                                 drivers::Mpu6050::kLsbPerG,
                                 g_mains_mhz.load() / 1000.0, estimate)) {
            input.rotation_estimate_hz = estimate;
        }
    }
    runtime.learner.add(input);

    if (runtime.learner.phase() == LearnPhase::Done) {
        runtime.model = runtime.learner.model();
        runtime.model_ready = true;
        if (!model_save(runtime.model)) {
            ESP_LOGE(kTag, "model save failed; it is kept until reboot");
        }
        runtime.configure();
        ESP_LOGI(kTag, "learning done: rotation %.2f Hz, T_start %.0f s, T_on %.2f",
                 runtime.model.signature(MachineState::Working).rotation_frequency_hz,
                 runtime.model.t_start_seconds, runtime.model.threshold_on);
        log_event(EventType::LearnDone, runtime);
    } else if (runtime.learner.phase() == LearnPhase::Failed) {
        log_event(EventType::LearnFailed, runtime);
    }
}

void monitor_step(Runtime& runtime, const FeatureVector& features, double now_s) {
    Status& status = runtime.status;
    status.state = runtime.machine.update(features[kVibrationRmsFeature],
                                          features[kAudioTotalLevelFeature], now_s);
    const Signature& signature = runtime.model.signature(status.state);
    // Off is not scored: the room, not the machine, sets that signature, and
    // a noisy room must not raise a machine alarm. The EWMA holds meanwhile.
    if (status.state == MachineState::Off || signature.features[0].samples == 0U) {
        status.distance = 0.0;
        runtime.score = ScoreResult{};
        return;
    }
    FeatureVector scored = features;
    if (g_cycle_mode.load()) {
        // A 10 s window cannot measure the 60 s ΔT slope; neutral, not scored.
        constexpr std::size_t kSlope = kTemperatureDeltaFeature + 1U;
        scored[kSlope] = signature.features[kSlope].mean;
    }
    runtime.score = runtime.scorer.score(signature, scored);
    status.distance = runtime.score.distance;
    const bool was_alarm = runtime.hysteresis.alarm();
    const bool alarm = runtime.hysteresis.update(status.distance);
    status.ewma = runtime.hysteresis.ewma();
    status.alarm = alarm;
    status.top_feature = top_feature(runtime.score);
    status.top_z = status.top_feature == kNoFeature ? 0.0 : runtime.score.z[status.top_feature];
    status.hint = hint_for(runtime.score);
    g_rtc.magic = kRtcMagic;
    g_rtc.hysteresis = runtime.hysteresis.state();
    if (alarm != was_alarm) {
        log_event(alarm ? EventType::AlarmRaised : EventType::AlarmCleared, runtime);
    }
}

void record_history(Runtime& runtime, const FeatureVector& features) {
    runtime.minute_peak_ewma = std::max(runtime.minute_peak_ewma, runtime.status.ewma);
    runtime.minute_alarm = runtime.minute_alarm || runtime.status.alarm;
    ++runtime.minute_count;
    const bool flush = g_flush_history.exchange(false);
    if (runtime.minute_count < kDecisionsPerHistoryRecord && !flush) {
        return;
    }
    HistoryEntry entry;
    entry.unix_time = unix_time_now();
    entry.state = runtime.status.state;
    entry.alarm = runtime.minute_alarm;
    entry.learning = runtime.learner.active();
    entry.ewma = static_cast<float>(runtime.minute_peak_ewma);
    entry.delta_t_c = static_cast<float>(features[kTemperatureDeltaFeature]);
    entry.top_feature = runtime.status.top_feature;
    if (!history_append(entry)) {
        ESP_LOGW(kTag, "history write failed");
    }
    runtime.minute_count = 0;
    runtime.minute_peak_ewma = 0.0;
    runtime.minute_alarm = false;
}

void decision_task(void*) {
    auto runtime = std::make_unique<Runtime>();
    runtime->model_ready = model_load(runtime->model);
    ESP_LOGI(kTag, "model %s", runtime->model_ready ? "loaded" : "not learned yet");
    runtime->configure();
    if (g_log_boot) {
        g_rtc.magic = 0;  // a power-on starts the alarm counters afresh
        log_event(EventType::Boot, *runtime);
    } else if (g_rtc.magic == kRtcMagic && runtime->model_ready) {
        runtime->hysteresis.restore(g_rtc.hysteresis);
        runtime->status.alarm = runtime->hysteresis.alarm();
        runtime->status.ewma = runtime->hysteresis.ewma();
    }

    for (;;) {
        AudioPacket packet;
        Status& status = runtime->status;
        if (xQueueReceive(g_audio_queue, &packet, pdMS_TO_TICKS(3000)) != pdTRUE) {
            status.sensors_ok = false;
            status.uptime_s = esp_timer_get_time() / 1e6;
            publish_status(status);
            ESP_LOGW(kTag, "no audio for 3 s");
            continue;
        }
        const double now_s = static_cast<double>(packet.timestamp_us) / 1e6;
        handle_command(*runtime, now_s);

        copy_sensor_window(runtime->window);
        const double rotation_hz =
            runtime->learner.active()
                ? runtime->learner.rotation_hz()
                : (runtime->model_ready
                       ? runtime->model.signature(MachineState::Working).rotation_frequency_hz
                       : 0.0);
        VibrationFeatures vibration;
        TemperatureFeatures temperature;
        const bool vibration_ok =
            runtime->window.vibration_ready &&
            extract_vibration_features(runtime->window.vibration.data(),
                                       kVibrationWindowSize,
                                       rotation_hz > 0.0 ? rotation_hz : kPlaceholderRotationHz,
                                       drivers::Mpu6050::kLsbPerG, vibration);
        const bool temperature_ok =
            runtime->window.temperature_ready &&
            extract_temperature_features(runtime->window.machine_c.data(),
                                         runtime->window.ambient_c.data(),
                                         kTemperatureFeatureSamples, temperature);

        ++status.decisions;
        status.uptime_s = now_s;
        status.sensors_ok = vibration_ok && temperature_ok;
        status.machine_c = runtime->window.machine_c.back();
        status.ambient_c = runtime->window.ambient_c.back();
        status.battery_v = runtime->window.battery_v;
        status.rotation_hz = rotation_hz;
        status.model_ready = runtime->model_ready;
        status.threshold_on = runtime->model.threshold_on;
        status.threshold_off = runtime->model.threshold_off;

        if (status.sensors_ok) {
            status.features = combine_features(packet.features, vibration, temperature);
            if (runtime->learner.active()) {
                learn_step(*runtime, status.features, now_s, rotation_hz);
            } else if (runtime->model_ready) {
                monitor_step(*runtime, status.features, now_s);
            }
            record_history(*runtime, status.features);
        }
        status.learn = runtime->learner.progress();
        publish_status(status);
    }
}

}  // namespace

void decision_update_config(const Config& config) {
    g_mains_mhz.store(static_cast<std::uint32_t>(config.mains_hz * 1000.0 + 0.5));
    g_fixed_rotation_mhz.store(
        static_cast<std::uint32_t>(config.fixed_rotation_hz * 1000.0 + 0.5));
    g_cycle_mode.store(config.power_cycle);
}

void decision_flush_history() {
    g_flush_history.store(true);
}

bool start_decision(const Config& config, bool log_boot) {
    g_log_boot = log_boot;
    decision_update_config(config);
    g_audio_queue = xQueueCreate(1, sizeof(AudioPacket));
    if (g_audio_queue == nullptr || !start_sensing(g_audio_queue, config.battery_adc)) {
        return false;
    }
    // The vibration FFT runs here, with its 8 KB float buffer on this stack.
    return xTaskCreatePinnedToCore(decision_task, "decision", 16384, nullptr, 4,
                                   nullptr, 1) == pdPASS;
}

}  // namespace mc::app
