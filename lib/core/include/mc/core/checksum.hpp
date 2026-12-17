#pragma once

#include <cstddef>
#include <cstdint>

namespace mc {

// Standard CRC-32 (IEEE 802.3), same value as zlib.crc32().
std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;

}  // namespace mc
