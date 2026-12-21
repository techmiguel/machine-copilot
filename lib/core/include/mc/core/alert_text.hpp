#pragma once

#include <string>

#include "mc/core/record_log.hpp"

namespace mc {

// Event types worth a message; boot and learn_started are only logged.
bool event_is_alert(EventType type) noexcept;

// Plain-text message for Telegram, e.g.
//   machine-copilot 3FA2: ALARM
//   possible imbalance (rotation_1x +6.2 sigma)
//   drift 5.50, alarm above 3.90, state working
// threshold_on <= 0 leaves the threshold out.
std::string alert_text(const EventEntry& event, const std::string& device_id,
                       double threshold_on);

// One-line JSON for the MQTT event topic.
std::string alert_json(const EventEntry& event);

}  // namespace mc
