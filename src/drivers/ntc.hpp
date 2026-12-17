#pragma once

namespace mc::drivers {

// NTC channel for the machine or ambient probe. The implementation is added
// in MC-C2.
class Ntc {
  public:
    bool read_temperature_c(float& temperature_c) noexcept;
};

}  // namespace mc::drivers
