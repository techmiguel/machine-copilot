#pragma once

#include <cstddef>
#include <cstdint>

#include "mc/core/scorer.hpp"

namespace mc {

// Failure-mode hints. They point at the feature group that moved the most;
// they are never a diagnosis.
enum class Hint : std::uint8_t {
    None,
    Imbalance,     // rotation 1x
    Misalignment,  // rotation 2x
    Looseness,     // rotation 3x and vibration bands
    Vibration,     // overall vibration RMS
    Bearing,       // 8-16 kHz bands and envelope kurtosis
    Noise,         // overall sound level
    Thermal,       // delta T and its slope
};

inline constexpr double kHintMinimumZ = 3.0;
inline constexpr std::uint8_t kNoFeature = 0xFF;

const char* to_string(Hint hint) noexcept;
const char* feature_name(std::size_t index) noexcept;
Hint hint_for_feature(std::size_t index) noexcept;

// Index of the feature with the largest |z|, or kNoFeature when no |z|
// reaches kHintMinimumZ.
std::uint8_t top_feature(const ScoreResult& score) noexcept;
Hint hint_for(const ScoreResult& score) noexcept;

}  // namespace mc
