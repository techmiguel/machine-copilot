#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mc {

inline constexpr std::size_t kAudioSampleRateHz = 48000;
inline constexpr std::size_t kAudioWindowSize = 1024;
inline constexpr std::size_t kAudioHopSize = 512;
inline constexpr std::size_t kAudioFeatureSamples = kAudioSampleRateHz;
inline constexpr std::size_t kAudioFftFrames =
    1U + (kAudioFeatureSamples - kAudioWindowSize) / kAudioHopSize;
inline constexpr std::size_t kAudioBandCount = 8;
inline constexpr float kAudioBandLowHz = 8000.0F;
inline constexpr float kAudioBandHighHz = 16000.0F;

inline constexpr std::size_t kVibrationSampleRateHz = 1000;
inline constexpr std::size_t kVibrationWindowSize = 1024;
inline constexpr std::size_t kVibrationBandCount = 4;
inline constexpr std::size_t kVibrationHarmonicCount = 3;

inline constexpr std::size_t kTemperatureSampleRateHz = 1;
inline constexpr std::size_t kTemperatureFeatureSamples = 60;

inline constexpr double kSpectralPowerFloor = 1e-12;

inline constexpr std::size_t kAudioFeatureCount = kAudioBandCount + 2;
inline constexpr std::size_t kVibrationFeatureCount =
    kVibrationHarmonicCount + kVibrationBandCount + 1;
inline constexpr std::size_t kTemperatureFeatureCount = 2;
inline constexpr std::size_t kFeatureCount =
    kAudioFeatureCount + kVibrationFeatureCount + kTemperatureFeatureCount;

// Positions in the combined v1 feature vector.
inline constexpr std::size_t kAudioTotalLevelFeature = kAudioBandCount;
inline constexpr std::size_t kVibrationRmsFeature =
    kAudioFeatureCount + kVibrationHarmonicCount + kVibrationBandCount;
inline constexpr std::size_t kTemperatureDeltaFeature =
    kAudioFeatureCount + kVibrationFeatureCount;

using FeatureVector = std::array<double, kFeatureCount>;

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

// Returns the number of scalar features in a signal group.
std::size_t feature_count(SignalKind kind) noexcept;

// Flattens the three signal groups in the order used by the model and by
// tools/ref/features.py.
FeatureVector combine_features(const AudioFeatures& audio,
                               const VibrationFeatures& vibration,
                               const TemperatureFeatures& temperature) noexcept;

// Audio: one second of 24-bit mono samples stored as signed int32 values.
// The bands and the 8-16 kHz envelope use 1024-sample Hann windows with 50%
// overlap; the total level uses the whole second.
bool extract_audio_features(const std::int32_t* samples, std::size_t sample_count,
                            AudioFeatures& features);

// Vibration: 1024 interleaved x, y, z samples at 1 kHz. The values are raw
// accelerometer counts, converted to g with lsb_per_g. rotation_hz is the
// learned rotation frequency. The highest-AC-energy axis is analysed.
bool extract_vibration_features(const std::int16_t* samples,
                                std::size_t sample_count, double rotation_hz,
                                double lsb_per_g, VibrationFeatures& features);

// Temperature: 60 one-second samples of machine and ambient temperature.
// delta_c is the mean machine minus ambient value and slope_c_per_min is the
// least-squares slope of that difference.
bool extract_temperature_features(const float* machine_c,
                                  const float* ambient_c, std::size_t sample_count,
                                  TemperatureFeatures& features);

}  // namespace mc
