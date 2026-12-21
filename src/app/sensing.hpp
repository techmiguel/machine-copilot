#pragma once

#include <array>
#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "mc/core/features.hpp"

namespace mc::app {

// One second of audio features, posted by the audio task. Its arrival is the
// 1 Hz clock of the decision task.
struct AudioPacket {
    AudioFeatures features{};
    std::int64_t timestamp_us = 0;
};

// The last vibration window and the last minute of temperatures, copied out
// by the decision task once per second.
struct SensorWindow {
    std::array<std::int16_t, kVibrationWindowSize * 3U> vibration{};
    bool vibration_ready = false;
    std::array<float, kTemperatureFeatureSamples> machine_c{};
    std::array<float, kTemperatureFeatureSamples> ambient_c{};
    bool temperature_ready = false;
    bool imu_ok = false;
    bool ntc_ok = false;
    float battery_v = 0.0F;  // 0 when not measured
};

// battery_adc: the divider on GPIO10 is fitted; read it once per second.
bool start_sensing(QueueHandle_t audio_queue, bool battery_adc);
// Puts the MPU6050 in its motion-wake mode (or just stops reading it) before
// deep sleep. Returns false if the IMU did not answer.
bool sensing_prepare_sleep(bool motion_wake, std::uint8_t threshold);
void copy_sensor_window(SensorWindow& window);

}  // namespace mc::app
