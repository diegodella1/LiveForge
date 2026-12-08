#pragma once

#include <cstdint>

namespace OmtWire {
inline constexpr std::uint32_t magic = 0x31544d4f; // OMT1
inline constexpr std::uint32_t video = 2;
inline constexpr std::uint32_t audio = 4;
inline constexpr std::uint32_t headerSize = 40;
inline constexpr std::uint32_t maxPayload = 32 * 1024 * 1024;
}
