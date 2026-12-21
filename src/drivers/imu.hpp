#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "driver/i2c_master.h"

namespace mc::drivers {

// MPU6050 accelerometer configured at 1 kHz, +/-4 g, accelerometer-only FIFO.
// read_fifo() returns whole FIFO samples as raw signed 16-bit counts.
class Mpu6050 {
  public:
    Mpu6050() = default;
    Mpu6050(const Mpu6050&) = delete;
    Mpu6050& operator=(const Mpu6050&) = delete;
    ~Mpu6050();

    bool initialize();
    bool reset_fifo();
    std::size_t read_fifo(std::int16_t* samples, std::size_t max_samples);
    bool faulted() const noexcept;
    // Before deep sleep: accelerometer-only low-power cycle at 5 Hz with the
    // motion interrupt latched high on INT (MOT_THR in ~2 mg steps; not
    // calibrated yet). initialize() undoes it after the wake-up.
    bool enable_motion_wake(std::uint8_t threshold);
    void shutdown();

    static constexpr std::uint16_t kLsbPerG = 8192;
    static constexpr std::uint16_t kAccelRangeG = 4;
    static constexpr std::size_t kMaxFifoBytes = 1024;

  private:
    bool write_register(std::uint8_t reg, std::uint8_t value);
    bool read_registers(std::uint8_t reg, std::uint8_t* data, std::size_t size);

    i2c_master_bus_handle_t bus_ = nullptr;
    i2c_master_dev_handle_t device_ = nullptr;
    std::array<std::uint8_t, kMaxFifoBytes> fifo_buffer_{};
    bool faulted_ = false;
};

}  // namespace mc::drivers
