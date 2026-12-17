#pragma once

namespace mc::drivers {

// MPU6050 accelerometer. The implementation is added in MC-C2.
class Mpu6050 {
  public:
    bool initialize() noexcept;
    bool read_acceleration(float& x_g, float& y_g, float& z_g) noexcept;
};

}  // namespace mc::drivers
