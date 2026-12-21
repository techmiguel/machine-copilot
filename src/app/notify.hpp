#pragma once

#include <string>

#include "app/storage.hpp"

namespace mc::app {

// Delivers logged events to Telegram and MQTT (MC-C6) and publishes the live
// state to MQTT with Home Assistant discovery. Every channel keeps its own
// cursor in NVS, so events raised while the network is down are sent when it
// comes back, and a reboot does not resend them. Nothing here touches the
// decision task.
bool start_notify(const Config& config);
void notify_update_config(const Config& config);
void notify_request_test();
std::string notify_summary();  // JSON for /api/now
// True when a configured channel still has an alert event to send. Works
// before start_notify(), so cycle mode only turns Wi-Fi on when needed.
bool notify_has_pending(const Config& config);

}  // namespace mc::app
