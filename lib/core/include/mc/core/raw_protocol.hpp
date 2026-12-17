#pragma once

#include <cstddef>
#include <cstdint>

namespace mc::raw {

inline constexpr std::uint8_t kProtocolVersion = 1;
inline constexpr std::size_t kHeaderSize = 24;
inline constexpr std::size_t kCrcSize = 4;
inline constexpr std::size_t kMaxPayloadBytes = 4096;
inline constexpr std::size_t kMaxFrameSize = kHeaderSize + kMaxPayloadBytes + kCrcSize;

enum class BlockType : std::uint8_t {
    Audio = 0x01,
    Imu = 0x02,
    Temperature = 0x03,
    SessionStart = 0x10,
    SessionEnd = 0x11,
};

enum class SessionEndReason : std::uint8_t {
    Duration = 0x00,
    StopCommand = 0x01,
    LinkError = 0x02,
    SensorError = 0x03,
};

struct BlockHeader {
    BlockType type = BlockType::SessionStart;
    std::uint32_t sequence = 0;
    std::uint64_t timestamp_us = 0;
    std::uint32_t sample_count = 0;
    std::uint32_t payload_bytes = 0;
};

// Standard CRC-32 (IEEE 802.3), same value as zlib.crc32().
std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;

// Serializes a block with the v1 frame layout:
// magic("MC"), version, type, sequence, timestamp_us, sample_count,
// payload_bytes, payload, crc32(header + payload), all fixed-width fields
// little endian. Returns the frame size, or 0 if the input is invalid.
std::size_t encode_block(const BlockHeader& header, const std::uint8_t* payload,
                         std::uint8_t* destination, std::size_t capacity) noexcept;

}  // namespace mc::raw
