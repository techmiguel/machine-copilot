#include "app/sensing.hpp"

#include <algorithm>
#include <atomic>
#include <memory>

#include "board/pins.hpp"
#include "drivers/i2s_mic.hpp"
#include "drivers/imu.hpp"
#include "drivers/ntc.hpp"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace mc::app {
namespace {

constexpr const char* kTag = "mc-sense";
constexpr std::size_t kImuChunk = drivers::Mpu6050::kMaxFifoBytes / 6U;
constexpr TickType_t kImuPollPeriod = pdMS_TO_TICKS(50);

QueueHandle_t g_audio_queue = nullptr;
SemaphoreHandle_t g_window_mutex = nullptr;
// Ring buffers written by the vibration task.
std::unique_ptr<SensorWindow> g_ring;
std::size_t g_vibration_head = 0;  // next sample slot
std::size_t g_vibration_count = 0;
std::size_t g_temperature_head = 0;
std::size_t g_temperature_count = 0;
bool g_battery_adc = false;
// Deep-sleep handshake with the vibration task, which owns the I2C bus.
std::atomic<int> g_sleep_request{0};  // 0 none, 1 stop, 2 motion wake
std::atomic<std::uint8_t> g_motion_threshold{20};
SemaphoreHandle_t g_sleep_done = nullptr;
std::atomic<bool> g_sleep_ok{false};

void audio_task(void*) {
    auto mic = std::make_unique<drivers::I2sMicrophone>();
    auto accumulator = std::make_unique<AudioFeatureAccumulator>();
    auto block = std::make_unique<std::array<std::int32_t,
                                             drivers::I2sMicrophone::kBlockFrames>>();
    while (!mic->initialize()) {
        ESP_LOGE(kTag, "microphone init failed, retrying");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    for (;;) {
        if (!mic->read(block->data(), block->size())) {
            ESP_LOGW(kTag, "I2S read failed");
            accumulator->reset();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        std::size_t offset = 0;
        while (offset < block->size()) {
            offset += accumulator->push(block->data() + offset,
                                        block->size() - offset);
            if (accumulator->complete()) {
                AudioPacket packet;
                packet.timestamp_us = esp_timer_get_time();
                accumulator->result(packet.features);
                xQueueOverwrite(g_audio_queue, &packet);
                accumulator->reset();
            }
        }
    }
}

void vibration_task(void*) {
    auto imu = std::make_unique<drivers::Mpu6050>();
    std::array<std::int16_t, kImuChunk * 3U> chunk{};
    drivers::Ntc machine_ntc;
    drivers::Ntc ambient_ntc;
    adc_oneshot_unit_handle_t adc = nullptr;

    adc_oneshot_unit_init_cfg_t adc_config{};
    adc_config.unit_id = ADC_UNIT_1;
    adc_config.clk_src = ADC_RTC_CLK_SRC_DEFAULT;
    adc_config.ulp_mode = ADC_ULP_MODE_DISABLE;
    bool ntc_ok = adc_oneshot_new_unit(&adc_config, &adc) == ESP_OK &&
                  machine_ntc.initialize(adc, board::kMachineNtcChannel) &&
                  ambient_ntc.initialize(adc, board::kAmbientNtcChannel);
    if (!ntc_ok) {
        ESP_LOGE(kTag, "NTC init failed");
    }
    bool imu_ok = imu->initialize() && imu->reset_fifo();
    if (!imu_ok) {
        ESP_LOGE(kTag, "MPU6050 init failed");
    }
    adc_cali_handle_t battery_cali = nullptr;
    if (g_battery_adc && adc != nullptr) {
        adc_oneshot_chan_cfg_t channel{};
        channel.atten = ADC_ATTEN_DB_12;
        channel.bitwidth = ADC_BITWIDTH_12;
        adc_cali_curve_fitting_config_t cali{};
        cali.unit_id = ADC_UNIT_1;
        cali.chan = board::kBatteryChannel;
        cali.atten = ADC_ATTEN_DB_12;
        cali.bitwidth = ADC_BITWIDTH_12;
        if (adc_oneshot_config_channel(adc, board::kBatteryChannel, &channel) != ESP_OK ||
            adc_cali_create_scheme_curve_fitting(&cali, &battery_cali) != ESP_OK) {
            ESP_LOGE(kTag, "battery ADC init failed");
            battery_cali = nullptr;
        }
    }

    std::int64_t next_temperature_us = esp_timer_get_time();
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, kImuPollPeriod);

        const int sleep_request = g_sleep_request.exchange(0);
        if (sleep_request != 0) {
            const bool ok = sleep_request == 2
                                ? imu->enable_motion_wake(g_motion_threshold.load())
                                : true;
            g_sleep_ok.store(ok);
            imu_ok = false;  // the IMU stays in its sleep setup until reboot
            xSemaphoreGive(g_sleep_done);
            vTaskSuspend(nullptr);
        }

        std::size_t count = 0;
        if (imu_ok) {
            count = imu->read_fifo(chunk.data(), kImuChunk);
            if (imu->faulted()) {
                // Overflow or bus error: the window restarts from fresh data.
                ESP_LOGW(kTag, "IMU FIFO fault, resetting");
                imu_ok = imu->reset_fifo();
                count = 0;
                xSemaphoreTake(g_window_mutex, portMAX_DELAY);
                g_vibration_count = 0;
                xSemaphoreGive(g_window_mutex);
            }
        } else {
            imu_ok = imu->initialize() && imu->reset_fifo();
        }

        float machine = 0.0F;
        float ambient = 0.0F;
        float battery_v = 0.0F;
        bool new_temperature = false;
        const std::int64_t now = esp_timer_get_time();
        if (now >= next_temperature_us) {
            next_temperature_us += 1000000;
            if (next_temperature_us <= now) {
                next_temperature_us = now + 1000000;
            }
            new_temperature = ntc_ok && machine_ntc.read_temperature_c(machine) &&
                              ambient_ntc.read_temperature_c(ambient);
            int raw = 0;
            int millivolts = 0;
            if (battery_cali != nullptr &&
                adc_oneshot_read(adc, board::kBatteryChannel, &raw) == ESP_OK &&
                adc_cali_raw_to_voltage(battery_cali, raw, &millivolts) == ESP_OK) {
                battery_v = 2.0F * static_cast<float>(millivolts) / 1000.0F;
            }
        }

        xSemaphoreTake(g_window_mutex, portMAX_DELAY);
        for (std::size_t sample = 0; sample < count; ++sample) {
            std::copy_n(chunk.data() + sample * 3U, 3,
                        g_ring->vibration.data() + g_vibration_head * 3U);
            g_vibration_head = (g_vibration_head + 1) % kVibrationWindowSize;
            g_vibration_count = std::min(g_vibration_count + 1, kVibrationWindowSize);
        }
        if (new_temperature) {
            g_ring->machine_c[g_temperature_head] = machine;
            g_ring->ambient_c[g_temperature_head] = ambient;
            g_temperature_head = (g_temperature_head + 1) % kTemperatureFeatureSamples;
            ++g_temperature_count;
        }
        if (battery_v > 0.0F) {
            g_ring->battery_v = battery_v;
        }
        g_ring->imu_ok = imu_ok;
        g_ring->ntc_ok = ntc_ok && (new_temperature || g_temperature_count > 0);
        xSemaphoreGive(g_window_mutex);
    }
}

}  // namespace

void copy_sensor_window(SensorWindow& window) {
    xSemaphoreTake(g_window_mutex, portMAX_DELAY);
    // Oldest sample first, as extract_vibration_features expects.
    for (std::size_t index = 0; index < kVibrationWindowSize; ++index) {
        const std::size_t source = (g_vibration_head + index) % kVibrationWindowSize;
        std::copy_n(g_ring->vibration.data() + source * 3U, 3,
                    window.vibration.data() + index * 3U);
    }
    window.vibration_ready = g_vibration_count == kVibrationWindowSize;

    const std::size_t filled = std::min(g_temperature_count, kTemperatureFeatureSamples);
    window.temperature_ready = filled > 0;
    for (std::size_t index = 0; index < kTemperatureFeatureSamples; ++index) {
        // Until the first minute is full, the oldest reading pads the window.
        const std::size_t age = kTemperatureFeatureSamples - index;  // 60..1
        const std::size_t back = std::min(age, filled);
        const std::size_t source =
            (g_temperature_head + kTemperatureFeatureSamples - back) %
            kTemperatureFeatureSamples;
        window.machine_c[index] = g_ring->machine_c[source];
        window.ambient_c[index] = g_ring->ambient_c[source];
    }
    window.imu_ok = g_ring->imu_ok;
    window.ntc_ok = g_ring->ntc_ok;
    window.battery_v = g_ring->battery_v;
    xSemaphoreGive(g_window_mutex);
}

bool sensing_prepare_sleep(bool motion_wake, std::uint8_t threshold) {
    g_motion_threshold.store(threshold);
    g_sleep_request.store(motion_wake ? 2 : 1);
    if (xSemaphoreTake(g_sleep_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    return g_sleep_ok.load();
}

bool start_sensing(QueueHandle_t audio_queue, bool battery_adc) {
    g_audio_queue = audio_queue;
    g_battery_adc = battery_adc;
    g_sleep_done = xSemaphoreCreateBinary();
    g_window_mutex = xSemaphoreCreateMutex();
    g_ring = std::make_unique<SensorWindow>();
    // Audio on core 1 next to the decision task; Wi-Fi stays on core 0.
    return xTaskCreatePinnedToCore(audio_task, "audio", 12288, nullptr, 6,
                                   nullptr, 1) == pdPASS &&
           xTaskCreatePinnedToCore(vibration_task, "vib", 6144, nullptr, 5,
                                   nullptr, 1) == pdPASS;
}

}  // namespace mc::app
