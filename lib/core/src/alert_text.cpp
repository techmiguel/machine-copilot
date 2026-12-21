#include "mc/core/alert_text.hpp"

#include <cmath>
#include <cstdio>

namespace mc {
namespace {

std::string fixed(double value, int decimals) {
    if (!std::isfinite(value)) {
        return "n/a";
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%.*f", decimals, value);
    return text;
}

std::string hint_line(const EventEntry& event) {
    if (event.top_feature == kNoFeature) {
        return {};
    }
    const Hint hint = hint_for_feature(event.top_feature);
    return std::string("possible ") + to_string(hint) + " (" +
           feature_name(event.top_feature) + " " +
           (event.top_z >= 0.0F ? "+" : "") + fixed(event.top_z, 1) + " sigma)";
}

}  // namespace

bool event_is_alert(EventType type) noexcept {
    return type == EventType::AlarmRaised || type == EventType::AlarmCleared ||
           type == EventType::LearnDone || type == EventType::LearnFailed;
}

std::string alert_text(const EventEntry& event, const std::string& device_id,
                       double threshold_on) {
    std::string text = "machine-copilot " + device_id + ": ";
    switch (event.type) {
        case EventType::AlarmRaised:
            text += "ALARM";
            break;
        case EventType::AlarmCleared:
            text += "alarm cleared";
            break;
        case EventType::LearnDone:
            text += "learning done, monitoring";
            break;
        case EventType::LearnFailed:
            text += "learning failed, start it again with the machine off";
            break;
        default:
            text += to_string(event.type);
            break;
    }
    if (event.type == EventType::AlarmRaised) {
        const std::string hint = hint_line(event);
        if (!hint.empty()) {
            text += "\n" + hint;
        }
    }
    if (event.type == EventType::AlarmRaised ||
        event.type == EventType::AlarmCleared) {
        text += "\ndrift " + fixed(event.ewma, 2);
        if (threshold_on > 0.0) {
            text += ", alarm above " + fixed(threshold_on, 2);
        }
        text += ", state " + std::string(to_string(event.state));
    }
    return text;
}

std::string alert_json(const EventEntry& event) {
    const Hint hint = event.top_feature == kNoFeature
                          ? Hint::None
                          : hint_for_feature(event.top_feature);
    return std::string("{\"sequence\":") + std::to_string(event.sequence) +
           ",\"time\":" + std::to_string(event.unix_time) + ",\"type\":\"" +
           to_string(event.type) + "\",\"state\":\"" + to_string(event.state) +
           "\",\"ewma\":" + fixed(event.ewma, 2) + ",\"hint\":\"" +
           to_string(hint) + "\",\"top_feature\":\"" +
           feature_name(event.top_feature) + "\",\"top_z\":" +
           fixed(event.top_z, 1) + "}";
}

}  // namespace mc
