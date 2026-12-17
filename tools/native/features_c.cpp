#include <cstddef>
#include <cstdint>

#include "mc/core/features.hpp"

#if defined(_WIN32)
#define MC_NATIVE_API __declspec(dllexport)
#else
#define MC_NATIVE_API
#endif

extern "C" {

MC_NATIVE_API int mc_extract_audio_features(const std::int32_t* samples,
                                            std::size_t sample_count,
                                            float* output) {
    if (output == nullptr) {
        return 0;
    }
    mc::AudioFeatures features;
    if (!mc::extract_audio_features(samples, sample_count, features)) {
        return 0;
    }
    for (std::size_t index = 0; index < features.band_log_energy.size();
         ++index) {
        output[index] = features.band_log_energy[index];
    }
    output[mc::kAudioBandCount] = features.total_level;
    output[mc::kAudioBandCount + 1U] = features.envelope_kurtosis;
    return 1;
}

MC_NATIVE_API int mc_extract_vibration_features(
    const std::int16_t* samples, std::size_t sample_count, double rotation_hz,
    double lsb_per_g, float* output) {
    if (output == nullptr) {
        return 0;
    }
    mc::VibrationFeatures features;
    if (!mc::extract_vibration_features(samples, sample_count, rotation_hz,
                                        lsb_per_g, features)) {
        return 0;
    }
    for (std::size_t index = 0; index < features.rotation_amplitudes.size();
         ++index) {
        output[index] = features.rotation_amplitudes[index];
    }
    for (std::size_t index = 0; index < features.band_log_energy.size();
         ++index) {
        output[mc::kVibrationHarmonicCount + index] =
            features.band_log_energy[index];
    }
    output[mc::kVibrationFeatureCount - 1U] = features.rms;
    return 1;
}

MC_NATIVE_API int mc_extract_temperature_features(
    const float* machine_c, const float* ambient_c, std::size_t sample_count,
    float* output) {
    if (output == nullptr) {
        return 0;
    }
    mc::TemperatureFeatures features;
    if (!mc::extract_temperature_features(machine_c, ambient_c, sample_count,
                                          features)) {
        return 0;
    }
    output[0] = features.delta_c;
    output[1] = features.slope_c_per_min;
    return 1;
}

}  // extern "C"
