#include "mc/core/hints.hpp"

#include <array>
#include <cmath>

namespace mc {
namespace {

// Same names as tools/ref/features.py FEATURE_NAMES.
constexpr std::array<const char*, kFeatureCount> kFeatureNames = {
    "log_energy_8000_9000_hz",   "log_energy_9000_10000_hz",
    "log_energy_10000_11000_hz", "log_energy_11000_12000_hz",
    "log_energy_12000_13000_hz", "log_energy_13000_14000_hz",
    "log_energy_14000_15000_hz", "log_energy_15000_16000_hz",
    "total_level",               "envelope_kurtosis",
    "rotation_1x",               "rotation_2x",
    "rotation_3x",               "log_energy_5_50_hz",
    "log_energy_50_100_hz",      "log_energy_100_200_hz",
    "log_energy_200_500_hz",     "rms",
    "delta_t_c",                 "delta_t_slope_c_per_min",
};

}  // namespace

const char* to_string(Hint hint) noexcept {
    switch (hint) {
        case Hint::None:
            return "none";
        case Hint::Imbalance:
            return "imbalance";
        case Hint::Misalignment:
            return "misalignment";
        case Hint::Looseness:
            return "looseness";
        case Hint::Vibration:
            return "vibration";
        case Hint::Bearing:
            return "bearing";
        case Hint::Noise:
            return "noise";
        case Hint::Thermal:
            return "thermal";
    }
    return "none";
}

const char* feature_name(std::size_t index) noexcept {
    return index < kFeatureNames.size() ? kFeatureNames[index] : "none";
}

Hint hint_for_feature(std::size_t index) noexcept {
    constexpr std::size_t kRotation1x = kAudioFeatureCount;
    if (index < kAudioBandCount || index == kAudioBandCount + 1U) {
        return Hint::Bearing;
    }
    if (index == kAudioTotalLevelFeature) {
        return Hint::Noise;
    }
    if (index == kRotation1x) {
        return Hint::Imbalance;
    }
    if (index == kRotation1x + 1U) {
        return Hint::Misalignment;
    }
    if (index > kRotation1x + 1U && index < kVibrationRmsFeature) {
        return Hint::Looseness;
    }
    if (index == kVibrationRmsFeature) {
        return Hint::Vibration;
    }
    if (index < kFeatureCount) {
        return Hint::Thermal;
    }
    return Hint::None;
}

std::uint8_t top_feature(const ScoreResult& score) noexcept {
    std::uint8_t best = kNoFeature;
    double best_z = kHintMinimumZ;
    for (std::size_t index = 0; index < kFeatureCount; ++index) {
        const double magnitude = std::abs(score.z[index]);
        if (magnitude >= best_z) {
            best = static_cast<std::uint8_t>(index);
            best_z = magnitude;
        }
    }
    return best;
}

Hint hint_for(const ScoreResult& score) noexcept {
    const std::uint8_t index = top_feature(score);
    return index == kNoFeature ? Hint::None : hint_for_feature(index);
}

}  // namespace mc
