#include "ntc.hpp"

#include <cmath>

#include "esp_err.h"
#include "esp_log.h"

namespace mc::drivers {
namespace {

constexpr const char* kTag = "mc-ntc";
constexpr double kSeriesResistance = 10000.0;
constexpr double kNominalResistance = 10000.0;
constexpr double kNominalTemperatureK = 298.15;
constexpr double kBeta = 3950.0;
constexpr double kKelvinOffset = 273.15;
constexpr double kFullScale = 4095.0;

}  // namespace

bool Ntc::initialize(adc_oneshot_unit_handle_t adc, adc_channel_t channel) {
    if (adc == nullptr) {
        return false;
    }
    adc_oneshot_chan_cfg_t config{};
    config.atten = ADC_ATTEN_DB_12;
    config.bitwidth = ADC_BITWIDTH_12;
    if (adc_oneshot_config_channel(adc, channel, &config) != ESP_OK) {
        ESP_LOGE(kTag, "ADC channel configuration failed");
        return false;
    }
    adc_ = adc;
    channel_ = channel;
    return true;
}

bool Ntc::read_temperature_c(float& temperature_c) {
    if (adc_ == nullptr) {
        return false;
    }

    int raw = 0;
    if (adc_oneshot_read(adc_, channel_, &raw) != ESP_OK) {
        return false;
    }
    if (raw <= 0 || static_cast<double>(raw) >= kFullScale) {
        return false;
    }

    // NTC to ground: ratio = R_ntc / (R_series + R_ntc) = counts / 4095.
    const double counts = static_cast<double>(raw);
    const double resistance =
        kSeriesResistance * counts / (kFullScale - counts);
    if (resistance <= 0.0) {
        return false;
    }

    const double kelvin =
        1.0 / (1.0 / kNominalTemperatureK +
               std::log(resistance / kNominalResistance) / kBeta);
    temperature_c = static_cast<float>(kelvin - kKelvinOffset);
    return true;
}

}  // namespace mc::drivers
