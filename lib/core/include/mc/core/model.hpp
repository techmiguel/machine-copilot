#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "mc/core/features.hpp"
#include "mc/core/signature.hpp"
#include "mc/core/state_machine.hpp"

namespace mc {

inline constexpr std::uint8_t kModelFormatVersion = 1;
inline constexpr double kMinimumAlarmThresholdOn = 3.0;
inline constexpr double kAlarmOnFactor = 1.5;
inline constexpr double kAlarmOffFactor = 0.6;

struct MachineModel {
    MachineModel() noexcept;

    std::array<Signature, 3> signatures{};
    double t_start_seconds = 0.0;
    double off_vibration_threshold_g = 0.0;
    double off_sound_threshold_dbfs = 0.0;
    double threshold_on = kMinimumAlarmThresholdOn;
    double threshold_off = kMinimumAlarmThresholdOn * kAlarmOffFactor;

    Signature& signature(MachineState state) noexcept;
    const Signature& signature(MachineState state) const noexcept;
};

MachineModel make_empty_model() noexcept;

struct OffThresholdConfig {
    double sigma_margin = 3.0;
    double variance_floor = 1e-6;
};

struct OffThresholds {
    double vibration_g = 0.0;
    double sound_dbfs = 0.0;
};

// Derives the off/on boundary from the learned off signature: mean plus
// sigma_margin standard deviations for vibration RMS and sound total level.
bool derive_off_thresholds(const Signature& off_signature,
                           const OffThresholdConfig& config,
                           OffThresholds& thresholds) noexcept;

struct AlarmThresholds {
    double threshold_on = kMinimumAlarmThresholdOn;
    double threshold_off = kMinimumAlarmThresholdOn * kAlarmOffFactor;
};

// T_on = max(3, 1.5 * percentile_99.9(validation D)),
// T_off = 0.6 * T_on.
bool derive_alarm_thresholds(const double* validation_scores,
                             std::size_t count,
                             AlarmThresholds& thresholds) noexcept;

// Portable model blob for NVS: magic, version, three signatures and the
// learned thresholds, followed by a CRC-32.
std::vector<std::uint8_t> encode_model(const MachineModel& model);
bool decode_model(const std::uint8_t* data, std::size_t size,
                  MachineModel& model) noexcept;

static_assert(sizeof(MachineModel) <= 2048,
              "statistical model state should stay under 2 KB");

}  // namespace mc
