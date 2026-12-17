#include "mc/core/model.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "mc/core/checksum.hpp"

namespace mc {
namespace {

constexpr std::uint8_t kMagic[] = {'M', 'C', 'M'};
constexpr std::size_t kSignatureCount = 3;
constexpr std::size_t kHeaderSize = 3 + 1 + 1 + 2;
constexpr std::size_t kSignatureBytes =
    1 + 8 + kFeatureCount * (8 + 8 + 8);
constexpr std::size_t kEncodedSize =
    kHeaderSize + kSignatureCount * kSignatureBytes + 5 * 8 + 4;

void put_u16(std::vector<std::uint8_t>& output, std::uint16_t value) {
    output.push_back(static_cast<std::uint8_t>(value));
    output.push_back(static_cast<std::uint8_t>(value >> 8));
}

void put_u32(std::vector<std::uint8_t>& output, std::uint32_t value) {
    output.push_back(static_cast<std::uint8_t>(value));
    output.push_back(static_cast<std::uint8_t>(value >> 8));
    output.push_back(static_cast<std::uint8_t>(value >> 16));
    output.push_back(static_cast<std::uint8_t>(value >> 24));
}

void put_u64(std::vector<std::uint8_t>& output, std::uint64_t value) {
    for (std::size_t index = 0; index < 8; ++index) {
        output.push_back(
            static_cast<std::uint8_t>(value >> (index * 8)));
    }
}

void put_f64(std::vector<std::uint8_t>& output, double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    put_u64(output, bits);
}

bool read_u16(const std::uint8_t*& cursor, const std::uint8_t* end,
              std::uint16_t& value) noexcept {
    if (static_cast<std::size_t>(end - cursor) < 2) {
        return false;
    }
    value = static_cast<std::uint16_t>(cursor[0]) |
            static_cast<std::uint16_t>(cursor[1]) << 8;
    cursor += 2;
    return true;
}

bool read_u64(const std::uint8_t*& cursor, const std::uint8_t* end,
              std::uint64_t& value) noexcept {
    if (static_cast<std::size_t>(end - cursor) < 8) {
        return false;
    }
    value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(cursor[index]) << (index * 8);
    }
    cursor += 8;
    return true;
}

bool read_f64(const std::uint8_t*& cursor, const std::uint8_t* end,
              double& value) noexcept {
    std::uint64_t bits = 0;
    if (!read_u64(cursor, end, bits)) {
        return false;
    }
    std::memcpy(&value, &bits, sizeof(value));
    return std::isfinite(value);
}

double percentile_linear(const std::vector<double>& sorted, double percentile) {
    if (sorted.size() == 1) {
        return sorted[0];
    }
    const double position =
        percentile * static_cast<double>(sorted.size() - 1);
    const std::size_t lower = static_cast<std::size_t>(std::floor(position));
    const std::size_t upper = static_cast<std::size_t>(std::ceil(position));
    const double fraction = position - static_cast<double>(lower);
    return sorted[lower] +
           (sorted[upper] - sorted[lower]) * fraction;
}

}  // namespace

MachineModel::MachineModel() noexcept {
    signatures[0].state = MachineState::Off;
    signatures[1].state = MachineState::Starting;
    signatures[2].state = MachineState::Working;
}

Signature& MachineModel::signature(MachineState state) noexcept {
    return signatures[static_cast<std::size_t>(state)];
}

const Signature& MachineModel::signature(MachineState state) const noexcept {
    return signatures[static_cast<std::size_t>(state)];
}

MachineModel make_empty_model() noexcept {
    return MachineModel();
}

bool derive_off_thresholds(const Signature& off_signature,
                           const OffThresholdConfig& config,
                           OffThresholds& thresholds) noexcept {
    if (off_signature.state != MachineState::Off ||
        off_signature.features[kAudioTotalLevelFeature].samples == 0U ||
        off_signature.features[kVibrationRmsFeature].samples == 0U) {
        return false;
    }

    const double floor =
        config.variance_floor > 0.0 ? config.variance_floor : 0.0;
    const FeatureStats& sound =
        off_signature.features[kAudioTotalLevelFeature];
    const FeatureStats& vibration =
        off_signature.features[kVibrationRmsFeature];
    const double sound_std = std::sqrt(std::max(sound.variance, floor));
    const double vibration_std =
        std::sqrt(std::max(vibration.variance, floor));

    thresholds.sound_dbfs = sound.mean + config.sigma_margin * sound_std;
    thresholds.vibration_g =
        vibration.mean + config.sigma_margin * vibration_std;
    return true;
}

bool derive_alarm_thresholds(const double* validation_scores,
                             std::size_t count,
                             AlarmThresholds& thresholds) noexcept {
    if (validation_scores == nullptr || count == 0) {
        return false;
    }

    std::vector<double> sorted(validation_scores,
                               validation_scores + count);
    for (const double value : sorted) {
        if (!std::isfinite(value)) {
            return false;
        }
    }
    std::sort(sorted.begin(), sorted.end());
    const double percentile = percentile_linear(sorted, 0.999);
    thresholds.threshold_on =
        std::max(kMinimumAlarmThresholdOn, kAlarmOnFactor * percentile);
    thresholds.threshold_off =
        kAlarmOffFactor * thresholds.threshold_on;
    return true;
}

std::vector<std::uint8_t> encode_model(const MachineModel& model) {
    std::vector<std::uint8_t> output;
    output.reserve(kEncodedSize);
    for (const std::uint8_t byte : kMagic) {
        output.push_back(byte);
    }
    output.push_back(kModelFormatVersion);
    output.push_back(static_cast<std::uint8_t>(kSignatureCount));
    put_u16(output, static_cast<std::uint16_t>(kFeatureCount));

    for (const Signature& signature : model.signatures) {
        output.push_back(static_cast<std::uint8_t>(signature.state));
        put_f64(output, static_cast<double>(signature.rotation_frequency_hz));
        for (const FeatureStats& stats : signature.features) {
            put_f64(output, stats.mean);
            put_f64(output, stats.variance);
            put_u64(output, stats.samples);
        }
    }

    put_f64(output, model.t_start_seconds);
    put_f64(output, model.off_vibration_threshold_g);
    put_f64(output, model.off_sound_threshold_dbfs);
    put_f64(output, model.threshold_on);
    put_f64(output, model.threshold_off);

    const std::uint32_t checksum = mc::crc32(output.data(), output.size());
    put_u32(output, checksum);
    return output;
}

bool decode_model(const std::uint8_t* data, std::size_t size,
                  MachineModel& model) noexcept {
    if (data == nullptr || size != kEncodedSize) {
        return false;
    }
    if (data[0] != kMagic[0] || data[1] != kMagic[1] ||
        data[2] != kMagic[2] || data[3] != kModelFormatVersion) {
        return false;
    }
    const std::uint32_t expected_crc =
        static_cast<std::uint32_t>(data[size - 4]) |
        static_cast<std::uint32_t>(data[size - 3]) << 8 |
        static_cast<std::uint32_t>(data[size - 2]) << 16 |
        static_cast<std::uint32_t>(data[size - 1]) << 24;
    if (mc::crc32(data, size - 4) != expected_crc) {
        return false;
    }

    const std::uint8_t* cursor = data + 4;
    const std::uint8_t* end = data + size - 4;
    if (cursor >= end || *cursor++ != kSignatureCount) {
        return false;
    }
    std::uint16_t feature_count = 0;
    if (!read_u16(cursor, end, feature_count) ||
        feature_count != kFeatureCount) {
        return false;
    }

    MachineModel parsed;
    for (std::size_t state_index = 0; state_index < kSignatureCount;
         ++state_index) {
        if (cursor >= end) {
            return false;
        }
        const std::uint8_t raw_state = *cursor++;
        if (raw_state != state_index) {
            return false;
        }
        Signature& signature = parsed.signatures[state_index];
        signature.state = static_cast<MachineState>(raw_state);
        double rotation_hz = 0.0;
        if (!read_f64(cursor, end, rotation_hz) || rotation_hz < 0.0) {
            return false;
        }
        signature.rotation_frequency_hz = static_cast<float>(rotation_hz);
        for (FeatureStats& stats : signature.features) {
            if (!read_f64(cursor, end, stats.mean) ||
                !read_f64(cursor, end, stats.variance) ||
                stats.variance < 0.0 ||
                !read_u64(cursor, end, stats.samples)) {
                return false;
            }
        }
    }

    if (!read_f64(cursor, end, parsed.t_start_seconds) ||
        parsed.t_start_seconds < 0.0 ||
        !read_f64(cursor, end, parsed.off_vibration_threshold_g) ||
        !read_f64(cursor, end, parsed.off_sound_threshold_dbfs) ||
        !read_f64(cursor, end, parsed.threshold_on) ||
        parsed.threshold_on <= 0.0 ||
        !read_f64(cursor, end, parsed.threshold_off) ||
        parsed.threshold_off < 0.0 || cursor != end) {
        return false;
    }

    model = parsed;
    return true;
}

}  // namespace mc
