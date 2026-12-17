#include "imu.hpp"

namespace mc::drivers {

bool Mpu6050::initialize() noexcept {
    return false;
}

bool Mpu6050::read_acceleration(float& x_g, float& y_g, float& z_g) noexcept {
    (void)x_g;
    (void)y_g;
    (void)z_g;
    return false;
}

}  // namespace mc::drivers
