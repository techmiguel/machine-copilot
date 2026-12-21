#pragma once

#include "hal/adc_types.h"
#include "hal/gpio_types.h"

namespace mc::board {

// Prototype pinout (ESP32-S3 DevKitC-1 N8R8). Keep these values in sync with
// the wiring table in the project guide and with hardware/ when MC-H1 lands.
inline constexpr gpio_num_t kMicBclk = GPIO_NUM_4;
inline constexpr gpio_num_t kMicWs = GPIO_NUM_5;
inline constexpr gpio_num_t kMicSd = GPIO_NUM_6;

inline constexpr gpio_num_t kImuSda = GPIO_NUM_8;
inline constexpr gpio_num_t kImuScl = GPIO_NUM_9;
inline constexpr gpio_num_t kImuInt = GPIO_NUM_7;

inline constexpr gpio_num_t kBuzzer = GPIO_NUM_11;
// Status LED through 330 Ohm to GND (high = on).
inline constexpr gpio_num_t kStatusLed = GPIO_NUM_12;
// The DevKitC BOOT button, active low; only read after boot.
inline constexpr gpio_num_t kButton = GPIO_NUM_0;
inline constexpr gpio_num_t kBatteryAdc = GPIO_NUM_10;

inline constexpr adc_channel_t kMachineNtcChannel = ADC_CHANNEL_0;  // GPIO1
inline constexpr adc_channel_t kAmbientNtcChannel = ADC_CHANNEL_1;  // GPIO2
// Battery through a 2 x 1 MOhm divider (battery = 2 x ADC voltage).
inline constexpr adc_channel_t kBatteryChannel = ADC_CHANNEL_9;  // GPIO10

}  // namespace mc::board
