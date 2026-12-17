#include "mc/core/raw_protocol.hpp"

#include <cstring>

namespace mc::raw {
namespace {

void put_u32(std::uint8_t* destination, std::uint32_t value) noexcept {
    destination[0] = static_cast<std::uint8_t>(value);
    destination[1] = static_cast<std::uint8_t>(value >> 8);
    destination[2] = static_cast<std::uint8_t>(value >> 16);
    destination[3] = static_cast<std::uint8_t>(value >> 24);
}

void put_u64(std::uint8_t* destination, std::uint64_t value) noexcept {
    for (std::size_t index = 0; index < 8; ++index) {
        destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
    }
}

bool is_known_type(BlockType type) noexcept {
    switch (type) {
        case BlockType::Audio:
        case BlockType::Imu:
        case BlockType::Temperature:
        case BlockType::SessionStart:
        case BlockType::SessionEnd:
            return true;
    }
    return false;
}

}  // namespace

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t index = 0; index < size; ++index) {
        crc ^= data[index];
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0U - (crc & 1U);
            crc = (crc >> 1) ^ (0xEDB88320U & mask);
        }
    }
    return ~crc;
}

std::size_t encode_block(const BlockHeader& header, const std::uint8_t* payload,
                         std::uint8_t* destination, std::size_t capacity) noexcept {
    if (destination == nullptr || !is_known_type(header.type)) {
        return 0;
    }
    if (header.payload_bytes > kMaxPayloadBytes) {
        return 0;
    }
    if (header.payload_bytes > 0 && payload == nullptr) {
        return 0;
    }
    const std::size_t frame_size = kHeaderSize + header.payload_bytes + kCrcSize;
    if (capacity < frame_size) {
        return 0;
    }

    destination[0] = static_cast<std::uint8_t>('M');
    destination[1] = static_cast<std::uint8_t>('C');
    destination[2] = kProtocolVersion;
    destination[3] = static_cast<std::uint8_t>(header.type);
    put_u32(destination + 4, header.sequence);
    put_u64(destination + 8, header.timestamp_us);
    put_u32(destination + 16, header.sample_count);
    put_u32(destination + 20, header.payload_bytes);

    if (header.payload_bytes > 0) {
        std::memcpy(destination + kHeaderSize, payload, header.payload_bytes);
    }

    const std::uint32_t checksum = crc32(destination, kHeaderSize + header.payload_bytes);
    put_u32(destination + kHeaderSize + header.payload_bytes, checksum);
    return frame_size;
}

}  // namespace mc::raw
