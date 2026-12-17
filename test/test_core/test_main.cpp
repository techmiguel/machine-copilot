#include <unity.h>

#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <random>
#include <vector>

#include "mc/core/features.hpp"
#include "mc/core/fft.hpp"
#include "mc/core/hysteresis.hpp"
#include "mc/core/model.hpp"
#include "mc/core/raw_protocol.hpp"
#include "mc/core/scorer.hpp"
#include "mc/core/signature.hpp"
#include "mc/core/state_machine.hpp"

void setUp(void) {}

void tearDown(void) {}

void test_feature_counts_match_the_v1_layout(void) {
    TEST_ASSERT_EQUAL_UINT32(8U, static_cast<std::uint32_t>(mc::kAudioBandCount));
    TEST_ASSERT_EQUAL_UINT32(10U, static_cast<std::uint32_t>(mc::kAudioFeatureCount));
    TEST_ASSERT_EQUAL_UINT32(8U, static_cast<std::uint32_t>(mc::kVibrationFeatureCount));
    TEST_ASSERT_EQUAL_UINT32(2U, static_cast<std::uint32_t>(mc::kTemperatureFeatureCount));
    TEST_ASSERT_EQUAL_UINT32(20U, static_cast<std::uint32_t>(mc::kFeatureCount));

    TEST_ASSERT_EQUAL_UINT32(
        10U, static_cast<std::uint32_t>(mc::feature_count(mc::SignalKind::Audio)));
    TEST_ASSERT_EQUAL_UINT32(
        8U, static_cast<std::uint32_t>(mc::feature_count(mc::SignalKind::Vibration)));
    TEST_ASSERT_EQUAL_UINT32(
        2U, static_cast<std::uint32_t>(mc::feature_count(mc::SignalKind::Temperature)));
}

void test_empty_signature_has_no_samples(void) {
    const mc::Signature signature = mc::make_empty_signature(mc::MachineState::Starting);

    TEST_ASSERT_EQUAL_UINT32(
        static_cast<std::uint32_t>(mc::MachineState::Starting),
        static_cast<std::uint32_t>(signature.state));
    TEST_ASSERT_FLOAT_WITHIN(0.0001F, 0.0F, signature.rotation_frequency_hz);
    for (const auto& feature : signature.features) {
        TEST_ASSERT_EQUAL_DOUBLE(0.0, feature.mean);
        TEST_ASSERT_EQUAL_DOUBLE(0.0, feature.variance);
        TEST_ASSERT_EQUAL_UINT32(0U, static_cast<std::uint32_t>(feature.samples));
    }
}

void test_score_result_defaults(void) {
    const mc::ScoreResult result;

    TEST_ASSERT_EQUAL_DOUBLE(0.0, result.distance);
    for (const double value : result.z) {
        TEST_ASSERT_EQUAL_DOUBLE(0.0, value);
    }
}

void test_hysteresis_starts_clear_with_v1_defaults(void) {
    mc::Hysteresis hysteresis;

    TEST_ASSERT_EQUAL_DOUBLE(0.1, hysteresis.config().alpha);
    TEST_ASSERT_EQUAL_DOUBLE(3.0, hysteresis.config().threshold_on);
    TEST_ASSERT_EQUAL_DOUBLE(1.8, hysteresis.config().threshold_off);
    TEST_ASSERT_EQUAL_UINT32(10U, hysteresis.config().raise_count);
    TEST_ASSERT_EQUAL_UINT32(30U, hysteresis.config().clear_count);
    TEST_ASSERT_EQUAL_DOUBLE(0.0, hysteresis.ewma());
    TEST_ASSERT_FALSE(hysteresis.alarm());

    hysteresis.reset();
    TEST_ASSERT_EQUAL_DOUBLE(0.0, hysteresis.ewma());
    TEST_ASSERT_FALSE(hysteresis.alarm());
}

void test_state_machine_starts_off(void) {
    const mc::StateMachine machine;

    TEST_ASSERT_EQUAL_UINT32(
        static_cast<std::uint32_t>(mc::MachineState::Off),
        static_cast<std::uint32_t>(machine.state()));
    TEST_ASSERT_EQUAL_STRING("off", mc::to_string(mc::MachineState::Off));
    TEST_ASSERT_EQUAL_STRING("starting", mc::to_string(mc::MachineState::Starting));
    TEST_ASSERT_EQUAL_STRING("working", mc::to_string(mc::MachineState::Working));
}

void test_raw_protocol_crc32(void) {
    const std::uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};

    TEST_ASSERT_EQUAL_HEX32(0xCBF43926U, mc::raw::crc32(data, sizeof(data)));
}

void test_raw_protocol_golden_frame(void) {
    const std::uint8_t payload[] = {0x11, 0x22, 0x33, 0x44,
                                    0x55, 0x66, 0x77, 0x88};
    const std::uint8_t expected[] = {
        0x4D, 0x43, 0x01, 0x01, 0x04, 0x03, 0x02, 0x01,
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
        0x02, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x25, 0x25, 0xC7, 0x08,
    };
    const mc::raw::BlockHeader header{
        mc::raw::BlockType::Audio,
        0x01020304U,
        0x0102030405060708ULL,
        2U,
        8U,
    };
    std::uint8_t frame[mc::raw::kMaxFrameSize] = {};

    const std::size_t size =
        mc::raw::encode_block(header, payload, frame, sizeof(frame));
    TEST_ASSERT_EQUAL_UINT32(36U, static_cast<std::uint32_t>(size));
    TEST_ASSERT_EQUAL_MEMORY(expected, frame, sizeof(expected));

    TEST_ASSERT_EQUAL_UINT32(
        0U,
        static_cast<std::uint32_t>(
            mc::raw::encode_block(header, payload, frame, sizeof(expected) - 1)));
}

void test_fft_1024_resolves_a_bin_tone(void) {
    constexpr double kPi = 3.14159265358979323846;
    std::vector<std::complex<double>> data(mc::dsp::kFftSize);
    for (std::size_t index = 0; index < mc::dsp::kFftSize; ++index) {
        data[index] = {std::cos(2.0 * kPi * 100.0 * static_cast<double>(index) /
                                static_cast<double>(mc::dsp::kFftSize)),
                       0.0};
    }

    mc::dsp::fft_1024(data.data());

    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 512.0, data[100].real());
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 512.0, data[924].real());
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, data[100].imag());
    TEST_ASSERT_TRUE(std::abs(data[50]) < 1e-9);
}

void test_audio_features_tone(void) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kAmplitude = 0.5;
    constexpr double kFrequency = 12500.0;
    std::vector<std::int32_t> samples(mc::kAudioFeatureSamples);
    for (std::size_t index = 0; index < samples.size(); ++index) {
        const double value =
            kAmplitude *
            std::sin(2.0 * kPi * kFrequency * static_cast<double>(index) /
                     static_cast<double>(mc::kAudioSampleRateHz));
        samples[index] = static_cast<std::int32_t>(
            std::lround(value * 8388608.0));
    }

    mc::AudioFeatures features;
    TEST_ASSERT_TRUE(extract_audio_features(samples.data(), samples.size(),
                                             features));

    std::size_t loudest_band = 0;
    for (std::size_t band = 1; band < mc::kAudioBandCount; ++band) {
        TEST_ASSERT_TRUE(std::isfinite(features.band_log_energy[band]));
        if (features.band_log_energy[band] >
            features.band_log_energy[loudest_band]) {
            loudest_band = band;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(4U, static_cast<std::uint32_t>(loudest_band));

    const double expected_level =
        20.0 * std::log10(kAmplitude / std::sqrt(2.0));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, static_cast<float>(expected_level),
                             features.total_level);
    TEST_ASSERT_TRUE(std::isfinite(features.envelope_kurtosis));

    std::vector<std::int32_t> too_short(mc::kAudioWindowSize, 0);
    TEST_ASSERT_FALSE(extract_audio_features(
        too_short.data(), too_short.size(), features));
}

void test_vibration_features_tone(void) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kSampleRate = 1000.0;
    constexpr double kRotationHz = 26.0 * kSampleRate / 1024.0;
    constexpr double kTwoPi = 2.0 * kPi;
    std::vector<std::int16_t> samples(mc::kVibrationWindowSize * 3U);

    for (std::size_t index = 0; index < mc::kVibrationWindowSize; ++index) {
        const double time = static_cast<double>(index) / kSampleRate;
        const double x =
            0.10 * std::sin(kTwoPi * kRotationHz * time) +
            0.03 * std::sin(kTwoPi * 2.0 * kRotationHz * time) +
            0.02 * std::sin(kTwoPi * 3.0 * kRotationHz * time);
        const double y = 0.004 * std::sin(kTwoPi * 50.0 * time);
        const double z = 1.0 + 0.002 * std::sin(kTwoPi * 100.0 * time);
        samples[index * 3U] = static_cast<std::int16_t>(std::lround(x * 8192.0));
        samples[index * 3U + 1U] =
            static_cast<std::int16_t>(std::lround(y * 8192.0));
        samples[index * 3U + 2U] =
            static_cast<std::int16_t>(std::lround(z * 8192.0));
    }

    mc::VibrationFeatures features;
    TEST_ASSERT_TRUE(extract_vibration_features(
        samples.data(), mc::kVibrationWindowSize, kRotationHz, 8192.0,
        features));

    TEST_ASSERT_FLOAT_WITHIN(0.002F, 0.10F,
                             features.rotation_amplitudes[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.002F, 0.03F,
                             features.rotation_amplitudes[1]);
    TEST_ASSERT_FLOAT_WITHIN(0.002F, 0.02F,
                             features.rotation_amplitudes[2]);
    const double expected_rms =
        std::sqrt((0.10 * 0.10 + 0.03 * 0.03 + 0.02 * 0.02) / 2.0);
    TEST_ASSERT_FLOAT_WITHIN(0.002F, static_cast<float>(expected_rms),
                             features.rms);
    for (const float value : features.band_log_energy) {
        TEST_ASSERT_TRUE(std::isfinite(value));
    }

    TEST_ASSERT_FALSE(extract_vibration_features(
        samples.data(), mc::kVibrationWindowSize, 0.0, 8192.0, features));
    TEST_ASSERT_FALSE(extract_vibration_features(
        samples.data(), mc::kVibrationWindowSize - 1U, kRotationHz, 8192.0,
        features));
}

void test_temperature_features_ramp(void) {
    std::array<float, mc::kTemperatureFeatureSamples> machine{};
    std::array<float, mc::kTemperatureFeatureSamples> ambient{};
    for (std::size_t index = 0; index < machine.size(); ++index) {
        machine[index] = 25.0F + 0.01F * static_cast<float>(index);
        ambient[index] = 20.0F;
    }

    mc::TemperatureFeatures features;
    TEST_ASSERT_TRUE(extract_temperature_features(
        machine.data(), ambient.data(), machine.size(), features));
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 5.295F, features.delta_c);
    TEST_ASSERT_FLOAT_WITHIN(1e-4F, 0.6F, features.slope_c_per_min);

    TEST_ASSERT_FALSE(extract_temperature_features(
        machine.data(), ambient.data(), machine.size() - 1U, features));
}

void test_welford_matches_population_moments(void) {
    const double values[] = {2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0};
    mc::FeatureStats stats;
    for (const double value : values) {
        mc::welford_add(stats, value);
    }

    TEST_ASSERT_EQUAL_UINT32(8U, static_cast<std::uint32_t>(stats.samples));
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 5.0, stats.mean);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 4.0, stats.variance);
}

void test_combined_feature_order(void) {
    mc::AudioFeatures audio;
    audio.band_log_energy = {0.0F, 1.0F, 2.0F, 3.0F,
                             4.0F, 5.0F, 6.0F, 7.0F};
    audio.total_level = 8.0F;
    audio.envelope_kurtosis = 9.0F;

    mc::VibrationFeatures vibration;
    vibration.rotation_amplitudes = {10.0F, 11.0F, 12.0F};
    vibration.band_log_energy = {13.0F, 14.0F, 15.0F, 16.0F};
    vibration.rms = 17.0F;

    mc::TemperatureFeatures temperature;
    temperature.delta_c = 18.0F;
    temperature.slope_c_per_min = 19.0F;

    const mc::FeatureVector features =
        mc::combine_features(audio, vibration, temperature);
    for (std::size_t index = 0; index < features.size(); ++index) {
        TEST_ASSERT_DOUBLE_WITHIN(
            1e-12, static_cast<double>(index), features[index]);
    }

    TEST_ASSERT_EQUAL_UINT32(
        8U, static_cast<std::uint32_t>(mc::kAudioTotalLevelFeature));
    TEST_ASSERT_EQUAL_UINT32(
        17U, static_cast<std::uint32_t>(mc::kVibrationRmsFeature));

    mc::Signature signature = mc::make_empty_signature(mc::MachineState::Working);
    TEST_ASSERT_FALSE(mc::signature_complete(signature));
    mc::signature_add(signature, features);
    TEST_ASSERT_TRUE(mc::signature_complete(signature));
}

void test_scorer_has_distance_one_on_healthy_data(void) {
    std::mt19937 generator(12345U);
    std::normal_distribution<double> normal(0.0, 1.0);
    constexpr std::size_t kTrainingSamples = 2000U;
    constexpr std::size_t kTestSamples = 2000U;

    mc::Signature signature =
        mc::make_empty_signature(mc::MachineState::Working);
    for (std::size_t sample = 0; sample < kTrainingSamples; ++sample) {
        mc::FeatureVector features{};
        for (double& value : features) {
            value = normal(generator);
        }
        mc::signature_add(signature, features);
    }
    TEST_ASSERT_TRUE(mc::signature_complete(signature));

    const mc::Scorer scorer;
    double distance_sum = 0.0;
    for (std::size_t sample = 0; sample < kTestSamples; ++sample) {
        mc::FeatureVector features{};
        for (double& value : features) {
            value = normal(generator);
        }
        distance_sum += scorer.score(signature, features).distance;
    }
    const double mean_distance =
        distance_sum / static_cast<double>(kTestSamples);
    TEST_ASSERT_TRUE(mean_distance > 0.9);
    TEST_ASSERT_TRUE(mean_distance < 1.1);
}

void test_hysteresis_ignores_a_five_second_spike(void) {
    mc::Hysteresis hysteresis;
    for (int index = 0; index < 10; ++index) {
        TEST_ASSERT_FALSE(hysteresis.update(1.0));
    }
    for (int index = 0; index < 5; ++index) {
        TEST_ASSERT_FALSE(hysteresis.update(10.0));
    }
    for (int index = 0; index < 100; ++index) {
        TEST_ASSERT_FALSE(hysteresis.update(1.0));
    }
}

void test_hysteresis_triggers_and_clears_on_sustained_change(void) {
    mc::Hysteresis hysteresis;
    for (int index = 0; index < 10; ++index) {
        (void)hysteresis.update(1.0);
    }
    for (int index = 0; index < 20; ++index) {
        (void)hysteresis.update(10.0);
    }
    TEST_ASSERT_TRUE(hysteresis.alarm());

    for (int index = 0; index < 200; ++index) {
        (void)hysteresis.update(1.0);
    }
    TEST_ASSERT_FALSE(hysteresis.alarm());
}

void test_state_machine_transitions(void) {
    mc::StateMachineConfig config;
    config.t_start_seconds = 5.0;
    config.vibration_off_threshold_g = 0.05;
    config.sound_off_threshold_dbfs = -40.0;
    mc::StateMachine machine(config);

    TEST_ASSERT_TRUE(machine.update(0.01, -60.0, 0.0) ==
                     mc::MachineState::Off);
    TEST_ASSERT_TRUE(machine.update(0.10, -20.0, 100.0) ==
                     mc::MachineState::Starting);
    TEST_ASSERT_TRUE(machine.update(0.10, -20.0, 104.9) ==
                     mc::MachineState::Starting);
    TEST_ASSERT_TRUE(machine.update(0.10, -20.0, 105.1) ==
                     mc::MachineState::Working);
    TEST_ASSERT_TRUE(machine.update(0.01, -60.0, 106.0) ==
                     mc::MachineState::Off);
    TEST_ASSERT_TRUE(machine.update(0.10, -20.0, 107.0) ==
                     mc::MachineState::Starting);

    mc::StateMachineConfig immediate = config;
    immediate.t_start_seconds = 0.0;
    mc::StateMachine no_startup(immediate);
    TEST_ASSERT_TRUE(no_startup.update(0.10, -20.0, 0.0) ==
                     mc::MachineState::Working);
}

void test_off_thresholds_from_signature(void) {
    mc::Signature off = mc::make_empty_signature(mc::MachineState::Off);
    off.features[mc::kAudioTotalLevelFeature] = {-60.0, 4.0, 12U};
    off.features[mc::kVibrationRmsFeature] = {0.01, 1e-4, 12U};

    mc::OffThresholds thresholds;
    const mc::OffThresholdConfig config;
    TEST_ASSERT_TRUE(mc::derive_off_thresholds(off, config, thresholds));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -54.0, thresholds.sound_dbfs);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.04, thresholds.vibration_g);

    const mc::Signature empty = mc::make_empty_signature(mc::MachineState::Off);
    TEST_ASSERT_FALSE(mc::derive_off_thresholds(empty, config, thresholds));
}

void test_alarm_thresholds_from_validation(void) {
    std::vector<double> scores(100U);
    for (std::size_t index = 0; index < scores.size(); ++index) {
        scores[index] = static_cast<double>(index + 1U);
    }

    mc::AlarmThresholds thresholds;
    TEST_ASSERT_TRUE(mc::derive_alarm_thresholds(
        scores.data(), scores.size(), thresholds));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 149.8515, thresholds.threshold_on);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 89.9109, thresholds.threshold_off);

    const double low_scores[] = {1.0, 1.0, 1.0};
    TEST_ASSERT_TRUE(mc::derive_alarm_thresholds(
        low_scores, 3U, thresholds));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 3.0, thresholds.threshold_on);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.8, thresholds.threshold_off);
}

void test_model_serialization_round_trip(void) {
    mc::MachineModel model = mc::make_empty_model();
    model.signature(mc::MachineState::Working).rotation_frequency_hz = 17.5F;
    model.signature(mc::MachineState::Working).features[0] =
        {1.0, 2.0, 3U};
    model.signature(mc::MachineState::Working).features[19] =
        {-4.0, 0.5, 6U};
    model.t_start_seconds = 4.5;
    model.off_vibration_threshold_g = 0.06;
    model.off_sound_threshold_dbfs = -45.0;
    model.threshold_on = 6.0;
    model.threshold_off = 3.6;

    const std::vector<std::uint8_t> encoded = mc::encode_model(model);
    TEST_ASSERT_TRUE(encoded.size() <= 2048U);

    mc::MachineModel decoded = mc::make_empty_model();
    TEST_ASSERT_TRUE(
        mc::decode_model(encoded.data(), encoded.size(), decoded));
    TEST_ASSERT_TRUE(decoded.signature(mc::MachineState::Off).state ==
                     mc::MachineState::Off);
    TEST_ASSERT_TRUE(decoded.signature(mc::MachineState::Starting).state ==
                     mc::MachineState::Starting);
    TEST_ASSERT_TRUE(decoded.signature(mc::MachineState::Working).state ==
                     mc::MachineState::Working);
    TEST_ASSERT_FLOAT_WITHIN(
        1e-6F, 17.5F,
        decoded.signature(mc::MachineState::Working).rotation_frequency_hz);
    TEST_ASSERT_DOUBLE_WITHIN(
        1e-12, 1.0,
        decoded.signature(mc::MachineState::Working).features[0].mean);
    TEST_ASSERT_DOUBLE_WITHIN(
        1e-12, -4.0,
        decoded.signature(mc::MachineState::Working).features[19].mean);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 4.5, decoded.t_start_seconds);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 6.0, decoded.threshold_on);
    TEST_ASSERT_DOUBLE_WITHIN(1e-12, 3.6, decoded.threshold_off);

    std::vector<std::uint8_t> corrupted = encoded;
    corrupted.back() ^= 0xFFU;
    TEST_ASSERT_FALSE(
        mc::decode_model(corrupted.data(), corrupted.size(), decoded));
    TEST_ASSERT_FALSE(mc::decode_model(
        encoded.data(), encoded.size() - 1U, decoded));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_feature_counts_match_the_v1_layout);
    RUN_TEST(test_empty_signature_has_no_samples);
    RUN_TEST(test_score_result_defaults);
    RUN_TEST(test_hysteresis_starts_clear_with_v1_defaults);
    RUN_TEST(test_state_machine_starts_off);
    RUN_TEST(test_raw_protocol_crc32);
    RUN_TEST(test_raw_protocol_golden_frame);
    RUN_TEST(test_fft_1024_resolves_a_bin_tone);
    RUN_TEST(test_audio_features_tone);
    RUN_TEST(test_vibration_features_tone);
    RUN_TEST(test_temperature_features_ramp);
    RUN_TEST(test_welford_matches_population_moments);
    RUN_TEST(test_combined_feature_order);
    RUN_TEST(test_scorer_has_distance_one_on_healthy_data);
    RUN_TEST(test_hysteresis_ignores_a_five_second_spike);
    RUN_TEST(test_hysteresis_triggers_and_clears_on_sustained_change);
    RUN_TEST(test_state_machine_transitions);
    RUN_TEST(test_off_thresholds_from_signature);
    RUN_TEST(test_alarm_thresholds_from_validation);
    RUN_TEST(test_model_serialization_round_trip);
    return UNITY_END();
}
