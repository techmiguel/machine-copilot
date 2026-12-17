#include <unity.h>

#include <cstdint>

#include "mc/core/features.hpp"
#include "mc/core/hysteresis.hpp"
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

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_feature_counts_match_the_v1_layout);
    RUN_TEST(test_empty_signature_has_no_samples);
    RUN_TEST(test_score_result_defaults);
    RUN_TEST(test_hysteresis_starts_clear_with_v1_defaults);
    RUN_TEST(test_state_machine_starts_off);
    RUN_TEST(test_raw_protocol_crc32);
    RUN_TEST(test_raw_protocol_golden_frame);
    return UNITY_END();
}
