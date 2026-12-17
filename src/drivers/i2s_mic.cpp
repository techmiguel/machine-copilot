#include "i2s_mic.hpp"

namespace mc::drivers {

bool I2sMicrophone::initialize() noexcept {
    return false;
}

std::size_t I2sMicrophone::read(std::int16_t* samples, std::size_t frames) noexcept {
    (void)samples;
    (void)frames;
    return 0;
}

}  // namespace mc::drivers
