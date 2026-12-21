#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "mc/core/alert_text.hpp"
#include "mc/core/features.hpp"
#include "mc/core/hints.hpp"
#include "mc/core/hysteresis.hpp"
#include "mc/core/learner.hpp"
#include "mc/core/record_log.hpp"

void setUp(void) {}

void tearDown(void) {}

namespace {

constexpr double kPi = 3.14159265358979323846;

class MemoryFlash : public mc::FlashStorage {
  public:
    explicit MemoryFlash(std::size_t sectors)
        : bytes_(sectors * mc::kFlashSectorSize, 0xFF) {}

    std::size_t size() const override { return bytes_.size(); }
    bool read(std::size_t offset, std::uint8_t* data,
              std::size_t length) override {
        if (offset + length > bytes_.size()) {
            return false;
        }
        std::copy_n(bytes_.begin() + static_cast<long>(offset), length, data);
        return true;
    }
    bool write(std::size_t offset, const std::uint8_t* data,
               std::size_t length) override {
        if (offset + length > bytes_.size()) {
            return false;
        }
        for (std::size_t index = 0; index < length; ++index) {
            bytes_[offset + index] &= data[index];  // NOR: bits only clear
        }
        return true;
    }
    bool erase_sector(std::size_t sector) override {
        const std::size_t start = sector * mc::kFlashSectorSize;
        if (start + mc::kFlashSectorSize > bytes_.size()) {
            return false;
        }
        std::fill_n(bytes_.begin() + static_cast<long>(start),
                    mc::kFlashSectorSize, 0xFF);
        ++erases;
        return true;
    }

    std::vector<std::uint8_t> bytes_;
    std::size_t erases = 0;
};

bool collect_sequences(const mc::RecordBytes& record, void* context) {
    static_cast<std::vector<std::uint32_t>*>(context)->push_back(
        mc::record_sequence(record));
    return true;
}

std::vector<std::int16_t> vibration_window(double f1, double a1, double f2,
                                           double a2) {
    std::vector<std::int16_t> samples(mc::kVibrationWindowSize * 3U);
    for (std::size_t index = 0; index < mc::kVibrationWindowSize; ++index) {
        const double t = static_cast<double>(index) /
                         static_cast<double>(mc::kVibrationSampleRateHz);
        const double g = a1 * std::sin(2.0 * kPi * f1 * t) +
                         a2 * std::sin(2.0 * kPi * f2 * t);
        samples[index * 3U] = static_cast<std::int16_t>(std::lround(g * 8192.0));
        samples[index * 3U + 1U] = 0;
        samples[index * 3U + 2U] = 8192;  // 1 g, constant
    }
    return samples;
}

}  // namespace

void test_streaming_audio_matches_batch(void) {
    std::mt19937 generator(7);
    std::normal_distribution<double> noise(0.0, 200000.0);
    std::vector<std::int32_t> samples(mc::kAudioFeatureSamples);
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] = static_cast<std::int32_t>(
            noise(generator) +
            1e5 * std::sin(2.0 * kPi * 11000.0 * static_cast<double>(index) /
                           48000.0));
    }

    mc::AudioFeatures batch;
    TEST_ASSERT_TRUE(mc::extract_audio_features(samples.data(), samples.size(),
                                                batch));

    mc::AudioFeatureAccumulator accumulator;
    std::size_t offset = 0;
    while (offset < samples.size()) {
        const std::size_t chunk = std::min<std::size_t>(480, samples.size() - offset);
        TEST_ASSERT_EQUAL_UINT32(chunk, accumulator.push(samples.data() + offset, chunk));
        offset += chunk;
    }
    TEST_ASSERT_TRUE(accumulator.complete());
    TEST_ASSERT_EQUAL_UINT32(0U, accumulator.push(samples.data(), 10));

    mc::AudioFeatures streamed;
    TEST_ASSERT_TRUE(accumulator.result(streamed));
    for (std::size_t band = 0; band < mc::kAudioBandCount; ++band) {
        TEST_ASSERT_EQUAL_FLOAT(batch.band_log_energy[band],
                                streamed.band_log_energy[band]);
    }
    TEST_ASSERT_EQUAL_FLOAT(batch.total_level, streamed.total_level);
    TEST_ASSERT_EQUAL_FLOAT(batch.envelope_kurtosis, streamed.envelope_kurtosis);

    accumulator.reset();
    TEST_ASSERT_FALSE(accumulator.complete());
    TEST_ASSERT_FALSE(accumulator.result(streamed));
}

void test_rotation_prefers_the_fundamental(void) {
    // Weak 1x at 20 Hz under a strong blade-pass tone at 60 Hz.
    auto samples = vibration_window(20.0, 0.05, 60.0, 0.2);
    double hz = 0.0;
    TEST_ASSERT_TRUE(mc::estimate_rotation_hz(samples.data(),
                                              mc::kVibrationWindowSize, 8192.0,
                                              50.0, hz));
    TEST_ASSERT_DOUBLE_WITHIN(0.5, 20.0, hz);

    // A strong mains line at 50 Hz is skipped.
    samples = vibration_window(23.0, 0.05, 50.0, 0.5);
    TEST_ASSERT_TRUE(mc::estimate_rotation_hz(samples.data(),
                                              mc::kVibrationWindowSize, 8192.0,
                                              50.0, hz));
    TEST_ASSERT_DOUBLE_WITHIN(0.5, 23.0, hz);

    TEST_ASSERT_FALSE(mc::estimate_rotation_hz(nullptr, 0, 8192.0, 50.0, hz));
}

void test_hints_follow_the_largest_z(void) {
    mc::ScoreResult score;
    TEST_ASSERT_EQUAL_UINT8(mc::kNoFeature, mc::top_feature(score));
    TEST_ASSERT_EQUAL_STRING("none", mc::to_string(mc::hint_for(score)));

    score.z[mc::kAudioFeatureCount] = 6.2;  // rotation 1x
    score.z[0] = -4.0;
    TEST_ASSERT_EQUAL_UINT8(mc::kAudioFeatureCount, mc::top_feature(score));
    TEST_ASSERT_EQUAL_STRING("imbalance", mc::to_string(mc::hint_for(score)));
    TEST_ASSERT_EQUAL_STRING("rotation_1x",
                             mc::feature_name(mc::kAudioFeatureCount));

    score.z[mc::kTemperatureDeltaFeature] = -9.0;
    TEST_ASSERT_EQUAL_STRING("thermal", mc::to_string(mc::hint_for(score)));
    TEST_ASSERT_EQUAL_STRING("bearing",
                             mc::to_string(mc::hint_for_feature(3)));
    TEST_ASSERT_EQUAL_STRING("misalignment",
                             mc::to_string(mc::hint_for_feature(11)));
    TEST_ASSERT_EQUAL_STRING("looseness",
                             mc::to_string(mc::hint_for_feature(14)));
    TEST_ASSERT_EQUAL_STRING("vibration",
                             mc::to_string(mc::hint_for_feature(17)));
}

void test_history_and_event_round_trip(void) {
    mc::HistoryEntry history;
    history.unix_time = 1766200000U;
    history.state = mc::MachineState::Working;
    history.alarm = true;
    history.ewma = 4.37F;
    history.delta_t_c = -1.25F;
    history.top_feature = 10;
    mc::HistoryEntry decoded;
    TEST_ASSERT_TRUE(mc::decode_history(mc::encode_history(history), decoded));
    TEST_ASSERT_EQUAL_UINT32(history.unix_time, decoded.unix_time);
    TEST_ASSERT_TRUE(decoded.alarm);
    TEST_ASSERT_FALSE(decoded.learning);
    TEST_ASSERT_FLOAT_WITHIN(0.006F, 4.37F, decoded.ewma);
    TEST_ASSERT_FLOAT_WITHIN(0.006F, -1.25F, decoded.delta_t_c);
    TEST_ASSERT_EQUAL_UINT8(10, decoded.top_feature);

    history.ewma = 1e9F;
    TEST_ASSERT_TRUE(mc::decode_history(mc::encode_history(history), decoded));
    TEST_ASSERT_FLOAT_WITHIN(0.01F, 655.35F, decoded.ewma);

    mc::EventEntry event;
    event.type = mc::EventType::AlarmRaised;
    event.state = mc::MachineState::Working;
    event.top_feature = 10;
    event.ewma = 5.5F;
    event.top_z = 6.2F;
    mc::EventEntry decoded_event;
    mc::RecordBytes bytes = mc::encode_event(event);
    TEST_ASSERT_TRUE(mc::decode_event(bytes, decoded_event));
    TEST_ASSERT_EQUAL_STRING("alarm_raised", mc::to_string(decoded_event.type));
    TEST_ASSERT_FLOAT_WITHIN(0.06F, 6.2F, decoded_event.top_z);

    bytes[5] ^= 0x01U;
    TEST_ASSERT_FALSE(mc::decode_event(bytes, decoded_event));
}

void test_record_log_wraps_and_remounts(void) {
    MemoryFlash flash(2);
    mc::RecordLog log(flash);
    TEST_ASSERT_TRUE(log.mount());
    TEST_ASSERT_EQUAL_UINT32(0U, log.next_sequence());

    for (int index = 0; index < 1000; ++index) {
        mc::HistoryEntry entry;
        mc::RecordBytes record = mc::encode_history(entry);
        TEST_ASSERT_TRUE(log.append(record));
    }
    TEST_ASSERT_EQUAL_UINT32(1000U, log.next_sequence());

    std::vector<std::uint32_t> sequences;
    log.read_latest(5, collect_sequences, &sequences);
    TEST_ASSERT_EQUAL_UINT32(5U, sequences.size());
    TEST_ASSERT_EQUAL_UINT32(999U, sequences[0]);
    TEST_ASSERT_EQUAL_UINT32(995U, sequences[4]);

    // After wrapping, everything except the sector being refilled survives.
    sequences.clear();
    const std::size_t available = log.read_latest(10000, collect_sequences, &sequences);
    TEST_ASSERT_TRUE(available >= mc::kRecordsPerSector);
    TEST_ASSERT_TRUE(available < 2 * mc::kRecordsPerSector);
    for (std::size_t index = 1; index < sequences.size(); ++index) {
        TEST_ASSERT_EQUAL_UINT32(sequences[index - 1] - 1U, sequences[index]);
    }

    mc::RecordLog remounted(flash);
    TEST_ASSERT_TRUE(remounted.mount());
    TEST_ASSERT_EQUAL_UINT32(1000U, remounted.next_sequence());
}

void test_record_log_skips_a_torn_write(void) {
    MemoryFlash flash(2);
    mc::RecordLog log(flash);
    TEST_ASSERT_TRUE(log.mount());
    for (int index = 0; index < 10; ++index) {
        mc::RecordBytes record = mc::encode_history({});
        TEST_ASSERT_TRUE(log.append(record));
    }
    // Power lost half way through record 10: only some bytes programmed.
    const std::uint8_t torn[] = {0x0A, 0x00, 0x00, 0x00, 0x12, 0x34};
    flash.write(10 * mc::kRecordSize, torn, sizeof(torn));

    mc::RecordLog remounted(flash);
    TEST_ASSERT_TRUE(remounted.mount());
    TEST_ASSERT_EQUAL_UINT32(10U, remounted.next_sequence());
    mc::RecordBytes record = mc::encode_history({});
    TEST_ASSERT_TRUE(remounted.append(record));

    std::vector<std::uint32_t> sequences;
    remounted.read_latest(3, collect_sequences, &sequences);
    TEST_ASSERT_EQUAL_UINT32(1U, sequences.size());  // the torn slot stops the walk
    TEST_ASSERT_EQUAL_UINT32(10U, sequences[0]);
    mc::RecordBytes stored{};
    flash.read(11 * mc::kRecordSize, stored.data(), stored.size());
    TEST_ASSERT_TRUE(mc::record_valid(stored));
}

namespace {

struct Plant {
    std::mt19937 generator{42};
    std::normal_distribution<double> unit{0.0, 1.0};

    mc::FeatureVector features(bool on, double since_s) {
        mc::FeatureVector values{};
        for (double& value : values) {
            value = (on ? 10.0 : 0.0) + unit(generator);
        }
        if (on) {
            const bool transient = since_s < 5.0;
            values[mc::kVibrationRmsFeature] =
                (transient ? 0.15 : 0.05) + 0.002 * unit(generator);
            values[mc::kAudioTotalLevelFeature] = -40.0 + 0.5 * unit(generator);
        } else {
            values[mc::kVibrationRmsFeature] = 0.002 + 0.0002 * unit(generator);
            values[mc::kAudioTotalLevelFeature] = -80.0 + 0.5 * unit(generator);
        }
        return values;
    }
};

}  // namespace

void test_learner_runs_the_guided_sequence(void) {
    mc::LearnerConfig config;
    config.off_seconds = 30;
    config.rotation_skip_seconds = 2;
    config.rotation_seconds = 8;
    config.start_window_seconds = 20;
    config.min_working_seconds = 100;
    config.min_starts = 3;
    config.validation_seconds = 100;
    mc::Learner learner(config);
    Plant plant;

    double t = 0.0;
    learner.start(t);
    TEST_ASSERT_TRUE(learner.active());
    TEST_ASSERT_EQUAL_STRING("off_baseline", mc::to_string(learner.phase()));

    auto run = [&](bool on, int seconds) {
        for (int second = 0; second < seconds && learner.active(); ++second) {
            mc::LearnInput input;
            input.timestamp_s = ++t;
            input.features = plant.features(on, static_cast<double>(second));
            input.rotation_valid = learner.rotation_hz() > 0.0;
            input.rotation_estimate_hz = on ? 20.0 + 0.1 * plant.unit(plant.generator) : 0.0;
            learner.add(input);
        }
    };

    run(false, 40);
    TEST_ASSERT_EQUAL_STRING("wait_start", mc::to_string(learner.phase()));
    run(true, 60);
    TEST_ASSERT_EQUAL_STRING("collecting", mc::to_string(learner.phase()));
    TEST_ASSERT_DOUBLE_WITHIN(0.2, 20.0, learner.rotation_hz());
    for (int cycle = 0; cycle < 3; ++cycle) {
        run(false, 15);
        run(true, 60);
    }
    TEST_ASSERT_EQUAL_STRING("validating", mc::to_string(learner.phase()));
    TEST_ASSERT_EQUAL_UINT32(3U, learner.progress().starts);
    run(true, 120);
    TEST_ASSERT_EQUAL_STRING("done", mc::to_string(learner.phase()));

    const mc::MachineModel& model = learner.model();
    TEST_ASSERT_DOUBLE_WITHIN(0.5, 5.0, model.t_start_seconds);
    TEST_ASSERT_TRUE(model.signature(mc::MachineState::Starting).features[0].samples > 0U);
    TEST_ASSERT_TRUE(model.signature(mc::MachineState::Working).features[0].samples >= 100U);
    TEST_ASSERT_TRUE(model.off_vibration_threshold_g > 0.002);
    TEST_ASSERT_TRUE(model.off_vibration_threshold_g < 0.05);
    TEST_ASSERT_TRUE(model.threshold_on >= mc::kMinimumAlarmThresholdOn);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.6 * model.threshold_on, model.threshold_off);
    TEST_ASSERT_FLOAT_WITHIN(0.2F, 20.0F,
                             model.signature(mc::MachineState::Working).rotation_frequency_hz);

    std::vector<std::uint8_t> blob = mc::encode_model(model);
    mc::MachineModel restored;
    TEST_ASSERT_TRUE(mc::decode_model(blob.data(), blob.size(), restored));
}

void test_learner_fixed_rotation_and_cancel(void) {
    mc::LearnerConfig config;
    config.off_seconds = 10;
    config.fixed_rotation_hz = 24.0;
    mc::Learner learner(config);
    Plant plant;
    learner.start(0.0);
    double t = 0.0;
    for (int second = 0; second < 12; ++second) {
        mc::LearnInput input;
        input.timestamp_s = ++t;
        input.features = plant.features(second >= 10, 0.0);
        learner.add(input);
    }
    TEST_ASSERT_EQUAL_STRING("collecting", mc::to_string(learner.phase()));
    TEST_ASSERT_EQUAL_DOUBLE(24.0, learner.rotation_hz());
    learner.cancel();
    TEST_ASSERT_FALSE(learner.active());
    TEST_ASSERT_EQUAL_STRING("idle", mc::to_string(learner.phase()));
}

void test_alert_text_and_json(void) {
    mc::EventEntry event;
    event.sequence = 7;
    event.type = mc::EventType::AlarmRaised;
    event.state = mc::MachineState::Working;
    event.top_feature = static_cast<std::uint8_t>(mc::kAudioFeatureCount);
    event.ewma = 5.5F;
    event.top_z = 6.2F;
    TEST_ASSERT_TRUE(mc::event_is_alert(event.type));
    TEST_ASSERT_FALSE(mc::event_is_alert(mc::EventType::Boot));
    TEST_ASSERT_FALSE(mc::event_is_alert(mc::EventType::LearnStarted));

    TEST_ASSERT_EQUAL_STRING(
        "machine-copilot 3FA2: ALARM\n"
        "possible imbalance (rotation_1x +6.2 sigma)\n"
        "drift 5.50, alarm above 3.90, state working",
        mc::alert_text(event, "3FA2", 3.9).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"sequence\":7,\"time\":0,\"type\":\"alarm_raised\",\"state\":\"working\","
        "\"ewma\":5.50,\"hint\":\"imbalance\",\"top_feature\":\"rotation_1x\",\"top_z\":6.2}",
        mc::alert_json(event).c_str());

    event.type = mc::EventType::AlarmCleared;
    event.top_feature = mc::kNoFeature;
    event.ewma = 1.2F;
    TEST_ASSERT_EQUAL_STRING(
        "machine-copilot 3FA2: alarm cleared\ndrift 1.20, state working",
        mc::alert_text(event, "3FA2", 0.0).c_str());
}

void test_hysteresis_survives_a_restore(void) {
    // Ten decisions above T_on split over two short wake windows still raise
    // the alarm when the state is carried across the sleep.
    mc::Hysteresis first;
    for (int index = 0; index < 6; ++index) {
        TEST_ASSERT_FALSE(first.update(10.0));
    }
    const mc::HysteresisState saved = first.state();

    mc::Hysteresis second;
    second.restore(saved);
    TEST_ASSERT_EQUAL_DOUBLE(first.ewma(), second.ewma());
    bool alarm = false;
    for (int index = 0; index < 4; ++index) {
        alarm = second.update(10.0);
    }
    TEST_ASSERT_TRUE(alarm);

    mc::Hysteresis fresh;
    for (int index = 0; index < 4; ++index) {
        alarm = fresh.update(10.0);
    }
    TEST_ASSERT_FALSE(alarm);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_streaming_audio_matches_batch);
    RUN_TEST(test_rotation_prefers_the_fundamental);
    RUN_TEST(test_hints_follow_the_largest_z);
    RUN_TEST(test_history_and_event_round_trip);
    RUN_TEST(test_record_log_wraps_and_remounts);
    RUN_TEST(test_record_log_skips_a_torn_write);
    RUN_TEST(test_learner_runs_the_guided_sequence);
    RUN_TEST(test_learner_fixed_rotation_and_cancel);
    RUN_TEST(test_alert_text_and_json);
    RUN_TEST(test_hysteresis_survives_a_restore);
    return UNITY_END();
}
