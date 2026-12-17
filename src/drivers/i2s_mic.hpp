#pragma once

#include <cstddef>
#include <cstdint>

namespace mc::drivers {

// INMP441 I2S microphone. The implementation is added in MC-C2.
class I2sMicrophone {
  public:
    bool initialize() noexcept;
    std::size_t read(std::int16_t* samples, std::size_t frames) noexcept;
};

}  // namespace mc::drivers
