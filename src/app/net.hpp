#pragma once

#include <string>

#include "app/storage.hpp"

namespace mc::app {

// Station mode when Wi-Fi is configured; the setup access point
// "machine-copilot-XXXX" (WPA2, per-device key) when it is not, or when the
// station has not connected within 30 s. Nothing here blocks the decision.
bool start_network(const Config& config);
std::string network_summary();  // for /api/now: mode and IP
bool network_connected();

}  // namespace mc::app
