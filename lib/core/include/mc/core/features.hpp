#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mc {

inline constexpr std::size_t kAudioSampleRateHz = 48000;
inline constexpr std::size_t kAudioWindowSize = 1024;
inline constexpr std::size_t kAudioBandCount = 8;
inline constexpr float kAudioBandLowHz = 8000.0F;
inline constexpr float kAudioBandHighHz = 16000.0F;

inline constexpr std::size_t kVibrationSampleRateHz = 1000;
inline constexpr std::size_t kVibrationWindowSize = 1024;
inline constexpr std::size_t kVibrationBandCount = 4;
inline constexpr std::size_t kVibrationHarmonicCount = 3;

inline constexpr std::size_t kAudioFeatureCount = kAudioBandCount + 2;
inline constexpr std::size_t kVibrationFeatureCount =
    kVibrationHarmonicCount + kVibrationBandCount + 1;
inline constexpr std::size_t kTemperatureFeatureCount = 2;
inline constexpr std::size_t kFeatureCount =
    kAudioFeatureCount + kVibrationFeatureCount + kTemperatureFeatureCount;

enum class SignalKind : std::uint8_t {
    Audio,
    Vibration,
    Temperature,
};

struct AudioFeatures {
    std::array<float, kAudioBandCount> band_log_energy{};
    float total_level = 0.0F;
    float envelope_kurtosis = 0.0F;
};

struct VibrationFeatures {
    std::array<float, kVibrationHarmonicCount> rotation_amplitudes{};
    std::array<float, kVibrationBandCount> band_log_energy{};
    float rms = 0.0F;
};

struct TemperatureFeatures {
    float delta_c = 0.0F;
    float slope_c_per_min = 0.0F;
};

// Returns the number of scalar features in a signal group. Extraction itself
// is implemented in MC-C3 and must match tools/ref/features.py.
std::size_t feature_count(SignalKind kind) noexcept;

}  // namespace mc
