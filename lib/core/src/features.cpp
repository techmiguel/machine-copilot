#include "mc/core/features.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

#include "mc/core/fft.hpp"

namespace mc {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kAudioFullScale = 8388608.0;
constexpr double kKurtosisVarianceFloor = 1e-30;
constexpr double kKurtosisRelativeVarianceFloor = 1e-20;

static_assert(kAudioWindowSize == dsp::kFftSize);
static_assert(kVibrationWindowSize == dsp::kFftSize);

using Complex = std::complex<double>;

struct HannWindow {
    std::array<double, dsp::kFftSize> values{};
    double sum = 0.0;
    double sum_squares = 0.0;
};

const HannWindow& hann_1024() {
    static const HannWindow window = [] {
        HannWindow result;
        const auto count = static_cast<double>(dsp::kFftSize);
        for (std::size_t index = 0; index < dsp::kFftSize; ++index) {
            const double angle =
                kTwoPi * static_cast<double>(index) / count;
            result.values[index] = 0.5 - 0.5 * std::cos(angle);
            result.sum += result.values[index];
            result.sum_squares += result.values[index] * result.values[index];
        }
        return result;
    }();
    return window;
}

int audio_band_for_frequency(double frequency) noexcept {
    const double low = static_cast<double>(kAudioBandLowHz);
    const double high = static_cast<double>(kAudioBandHighHz);
    if (frequency < low || frequency >= high) {
        return -1;
    }
    const int band = static_cast<int>((frequency - low) / 1000.0);
    return band >= 0 && band < static_cast<int>(kAudioBandCount) ? band : -1;
}

int vibration_band_for_frequency(double frequency) noexcept {
    if (frequency >= 5.0 && frequency < 50.0) {
        return 0;
    }
    if (frequency >= 50.0 && frequency < 100.0) {
        return 1;
    }
    if (frequency >= 100.0 && frequency < 200.0) {
        return 2;
    }
    if (frequency >= 200.0 && frequency < 500.0) {
        return 3;
    }
    return -1;
}

double envelope_kurtosis(const double* values, std::size_t count) noexcept {
    if (values == nullptr || count == 0) {
        return 0.0;
    }
    double sum = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        sum += values[index];
    }
    const double mean = sum / static_cast<double>(count);

    double squared = 0.0;
    double fourth = 0.0;
    for (std::size_t index = 0; index < count; ++index) {
        const double difference = values[index] - mean;
        const double square = difference * difference;
        squared += square;
        fourth += square * square;
    }
    const double variance = squared / static_cast<double>(count);
    if (mean <= 0.0 || variance <= kKurtosisVarianceFloor ||
        variance <= kKurtosisRelativeVarianceFloor * mean * mean) {
        return 0.0;
    }
    return (fourth / static_cast<double>(count)) / (variance * variance);
}

double log_power(double power) {
    return 10.0 * std::log10(power + kSpectralPowerFloor);
}

}  // namespace

std::size_t feature_count(SignalKind kind) noexcept {
    switch (kind) {
        case SignalKind::Audio:
            return kAudioFeatureCount;
        case SignalKind::Vibration:
            return kVibrationFeatureCount;
        case SignalKind::Temperature:
            return kTemperatureFeatureCount;
    }
    return 0;
}

FeatureVector combine_features(const AudioFeatures& audio,
                               const VibrationFeatures& vibration,
                               const TemperatureFeatures& temperature) noexcept {
    FeatureVector values{};
    std::size_t index = 0;
    for (const float value : audio.band_log_energy) {
        values[index++] = static_cast<double>(value);
    }
    values[index++] = static_cast<double>(audio.total_level);
    values[index++] = static_cast<double>(audio.envelope_kurtosis);
    for (const float value : vibration.rotation_amplitudes) {
        values[index++] = static_cast<double>(value);
    }
    for (const float value : vibration.band_log_energy) {
        values[index++] = static_cast<double>(value);
    }
    values[index++] = static_cast<double>(vibration.rms);
    values[index++] = static_cast<double>(temperature.delta_c);
    values[index++] = static_cast<double>(temperature.slope_c_per_min);
    return values;
}

bool extract_audio_features(const std::int32_t* samples,
                            std::size_t sample_count,
                            AudioFeatures& features) {
    if (samples == nullptr || sample_count != kAudioFeatureSamples) {
        return false;
    }

    const HannWindow& hann = hann_1024();
    const double frequency_resolution =
        static_cast<double>(kAudioSampleRateHz) /
        static_cast<double>(dsp::kFftSize);
    const double power_scale =
        2.0 / (static_cast<double>(dsp::kFftSize) * hann.sum_squares);

    double total_power = 0.0;
    for (std::size_t index = 0; index < sample_count; ++index) {
        const double value =
            static_cast<double>(samples[index]) / kAudioFullScale;
        total_power += value * value;
    }

    std::array<double, kAudioBandCount> band_power_sum{};
    std::array<double, kAudioFftFrames> envelope{};
    std::vector<Complex> spectrum(dsp::kFftSize);

    for (std::size_t frame = 0; frame < kAudioFftFrames; ++frame) {
        const std::size_t start = frame * kAudioHopSize;
        for (std::size_t index = 0; index < dsp::kFftSize; ++index) {
            const double value =
                static_cast<double>(samples[start + index]) / kAudioFullScale;
            spectrum[index] = Complex(value * hann.values[index], 0.0);
        }
        dsp::fft_1024(spectrum.data());

        std::array<double, kAudioBandCount> frame_band_power{};
        for (std::size_t bin = 1; bin < dsp::kFftSize / 2; ++bin) {
            const int band = audio_band_for_frequency(
                static_cast<double>(bin) * frequency_resolution);
            if (band < 0) {
                continue;
            }
            frame_band_power[static_cast<std::size_t>(band)] +=
                power_scale * std::norm(spectrum[bin]);
        }

        double band_total = 0.0;
        for (std::size_t band = 0; band < kAudioBandCount; ++band) {
            band_power_sum[band] += frame_band_power[band];
            band_total += frame_band_power[band];
        }
        envelope[frame] = std::sqrt(band_total);
    }

    AudioFeatures result;
    for (std::size_t band = 0; band < kAudioBandCount; ++band) {
        const double mean_power =
            band_power_sum[band] / static_cast<double>(kAudioFftFrames);
        result.band_log_energy[band] =
            static_cast<float>(log_power(mean_power));
    }
    result.total_level = static_cast<float>(
        log_power(total_power / static_cast<double>(sample_count)));
    result.envelope_kurtosis = static_cast<float>(
        envelope_kurtosis(envelope.data(), envelope.size()));
    features = result;
    return true;
}

bool extract_vibration_features(const std::int16_t* samples,
                                std::size_t sample_count, double rotation_hz,
                                double lsb_per_g,
                                VibrationFeatures& features) {
    if (samples == nullptr || sample_count != kVibrationWindowSize ||
        !(rotation_hz > 0.0) || !(lsb_per_g > 0.0) ||
        !std::isfinite(rotation_hz) || !std::isfinite(lsb_per_g)) {
        return false;
    }

    std::array<double, 3> mean{};
    for (std::size_t index = 0; index < sample_count; ++index) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            mean[axis] += static_cast<double>(
                              samples[index * 3U + axis]) /
                          lsb_per_g;
        }
    }
    for (double& value : mean) {
        value /= static_cast<double>(sample_count);
    }

    std::array<double, 3> variance{};
    for (std::size_t index = 0; index < sample_count; ++index) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double difference =
                static_cast<double>(samples[index * 3U + axis]) / lsb_per_g -
                mean[axis];
            variance[axis] += difference * difference;
        }
    }
    for (double& value : variance) {
        value /= static_cast<double>(sample_count);
    }

    std::size_t selected_axis = 0;
    if (variance[1] > variance[selected_axis]) {
        selected_axis = 1;
    }
    if (variance[2] > variance[selected_axis]) {
        selected_axis = 2;
    }

    std::vector<double> signal(sample_count);
    double signal_square_sum = 0.0;
    for (std::size_t index = 0; index < sample_count; ++index) {
        signal[index] =
            static_cast<double>(samples[index * 3U + selected_axis]) /
                lsb_per_g -
            mean[selected_axis];
        signal_square_sum += signal[index] * signal[index];
    }

    const HannWindow& hann = hann_1024();
    std::vector<Complex> spectrum(dsp::kFftSize);
    for (std::size_t index = 0; index < dsp::kFftSize; ++index) {
        spectrum[index] = Complex(signal[index] * hann.values[index], 0.0);
    }
    dsp::fft_1024(spectrum.data());

    const double frequency_resolution =
        static_cast<double>(kVibrationSampleRateHz) /
        static_cast<double>(dsp::kFftSize);
    const double power_scale =
        2.0 / (static_cast<double>(dsp::kFftSize) * hann.sum_squares);

    std::array<double, kVibrationBandCount> band_power{};
    for (std::size_t bin = 1; bin < dsp::kFftSize / 2; ++bin) {
        const int band = vibration_band_for_frequency(
            static_cast<double>(bin) * frequency_resolution);
        if (band < 0) {
            continue;
        }
        band_power[static_cast<std::size_t>(band)] +=
            power_scale * std::norm(spectrum[bin]);
    }

    VibrationFeatures result;
    for (std::size_t band = 0; band < kVibrationBandCount; ++band) {
        result.band_log_energy[band] =
            static_cast<float>(log_power(band_power[band]));
    }

    const double nyquist = static_cast<double>(kVibrationSampleRateHz) / 2.0;
    const double amplitude_scale = 2.0 / hann.sum;
    for (std::size_t harmonic = 0; harmonic < kVibrationHarmonicCount;
         ++harmonic) {
        const double target = rotation_hz * static_cast<double>(harmonic + 1U);
        if (target <= 0.0 || target >= nyquist) {
            result.rotation_amplitudes[harmonic] = 0.0F;
            continue;
        }

        const long center = static_cast<long>(
            std::floor(target / frequency_resolution + 0.5));
        const long low = std::max(1L, center - 1);
        const long high = std::min(
            static_cast<long>(dsp::kFftSize / 2 - 1), center + 1);
        double best = 0.0;
        for (long bin = low; bin <= high; ++bin) {
            const double amplitude =
                amplitude_scale * std::abs(spectrum[static_cast<std::size_t>(bin)]);
            if (amplitude > best) {
                best = amplitude;
            }
        }
        result.rotation_amplitudes[harmonic] = static_cast<float>(best);
    }

    result.rms = static_cast<float>(
        std::sqrt(signal_square_sum / static_cast<double>(sample_count)));
    features = result;
    return true;
}

bool extract_temperature_features(const float* machine_c,
                                  const float* ambient_c,
                                  std::size_t sample_count,
                                  TemperatureFeatures& features) {
    if (machine_c == nullptr || ambient_c == nullptr ||
        sample_count != kTemperatureFeatureSamples) {
        return false;
    }

    std::array<double, kTemperatureFeatureSamples> differences{};
    double mean_difference = 0.0;
    for (std::size_t index = 0; index < sample_count; ++index) {
        differences[index] = static_cast<double>(machine_c[index]) -
                             static_cast<double>(ambient_c[index]);
        mean_difference += differences[index];
    }
    mean_difference /= static_cast<double>(sample_count);

    const double mean_time =
        (static_cast<double>(sample_count) - 1.0) / 2.0;
    double numerator = 0.0;
    double denominator = 0.0;
    for (std::size_t index = 0; index < sample_count; ++index) {
        const double centered_time =
            static_cast<double>(index) - mean_time;
        const double centered_difference =
            differences[index] - mean_difference;
        numerator += centered_time * centered_difference;
        denominator += centered_time * centered_time;
    }

    TemperatureFeatures result;
    result.delta_c = static_cast<float>(mean_difference);
    result.slope_c_per_min = static_cast<float>(
        (denominator > 0.0 ? numerator / denominator : 0.0) * 60.0);
    features = result;
    return true;
}

}  // namespace mc
