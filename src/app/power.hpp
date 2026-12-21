#pragma once

#include "app/storage.hpp"

namespace mc::app {

// Cycle (battery) mode, MC-C7:
//   wake (timer, or IMU motion when the machine was off) -> measure_s
//   decisions with Wi-Fi off -> history record -> Wi-Fi only if an alert is
//   waiting or the hourly sync is due -> deep sleep until the next period.
// After a power-on or reset the module stays awake for 10 minutes with the
// panel on, so it can be reached and configured; learning also keeps it
// awake until it ends.
bool woke_from_deep_sleep();
// network_up: start_network() already ran (power-on path).
bool start_power(const Config& config, bool network_up);
void power_update_config(const Config& config);

}  // namespace mc::app
