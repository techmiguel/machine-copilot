#pragma once

#include "esp_adc/adc_oneshot.h"

namespace mc::drivers {

// NTC 10 kOhm B3950 in a 10 kOhm divider to ground, with the 10 kOhm resistor
// to 3V3. The ADC conversion assumes an ideal 12-bit, 12 dB channel.
class Ntc {
  public:
    Ntc() = default;

    bool initialize(adc_oneshot_unit_handle_t adc, adc_channel_t channel);
    bool read_temperature_c(float& temperature_c);

  private:
    adc_oneshot_unit_handle_t adc_ = nullptr;
    adc_channel_t channel_ = ADC_CHANNEL_0;
};

}  // namespace mc::drivers
