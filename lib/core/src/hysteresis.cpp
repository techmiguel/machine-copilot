#include "mc/core/hysteresis.hpp"

namespace mc {

Hysteresis::Hysteresis(HysteresisConfig config) noexcept
    : config_(config) {}

void Hysteresis::reset() noexcept {
    ewma_ = 0.0;
    above_count_ = 0;
    below_count_ = 0;
    alarm_ = false;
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
