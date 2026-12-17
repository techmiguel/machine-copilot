#include "mc/core/hysteresis.hpp"

namespace mc {

Hysteresis::Hysteresis(HysteresisConfig config) noexcept
    : config_(config) {}

bool Hysteresis::update(double distance) {
    if (!initialized_) {
        ewma_ = distance;
        initialized_ = true;
    } else {
        ewma_ = config_.alpha * distance +
                (1.0 - config_.alpha) * ewma_;
    }

    if (!alarm_) {
        below_count_ = 0;
        if (ewma_ > config_.threshold_on) {
            ++above_count_;
        } else {
            above_count_ = 0;
        }
        if (above_count_ >= config_.raise_count) {
            alarm_ = true;
            above_count_ = 0;
            below_count_ = 0;
        }
    } else {
        above_count_ = 0;
        if (ewma_ < config_.threshold_off) {
            ++below_count_;
        } else {
            below_count_ = 0;
        }
        if (below_count_ >= config_.clear_count) {
            alarm_ = false;
            above_count_ = 0;
            below_count_ = 0;
        }
    }
    return alarm_;
}

void Hysteresis::reset() noexcept {
    ewma_ = 0.0;
    above_count_ = 0;
    below_count_ = 0;
    alarm_ = false;
    initialized_ = false;
}

double Hysteresis::ewma() const noexcept {
    return ewma_;
}

bool Hysteresis::alarm() const noexcept {
    return alarm_;
}

const HysteresisConfig& Hysteresis::config() const noexcept {
    return config_;
}

}  // namespace mc
