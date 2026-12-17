#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "driver/i2s_std.h"

namespace mc::drivers {

// INMP441 on the left channel of a 32-bit stereo I2S frame. The microphone
// returns 24-bit, left-justified samples; read() shifts them to signed 24-bit
// values stored in int32_t.
class I2sMicrophone {
  public:
    I2sMicrophone() = default;
    I2sMicrophone(const I2sMicrophone&) = delete;
    I2sMicrophone& operator=(const I2sMicrophone&) = delete;
    ~I2sMicrophone();

    bool initialize();
    bool read(std::int32_t* destination, std::size_t frames);
    void shutdown();

    static constexpr std::size_t kBlockFrames = 480;

  private:
    i2s_chan_handle_t rx_ = nullptr;
    bool enabled_ = false;
    std::array<std::int32_t, 2 * kBlockFrames> stereo_{};
};

}  // namespace mc::drivers
