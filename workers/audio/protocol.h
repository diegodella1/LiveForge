#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace PluginAudio {
inline constexpr int sampleRate = 48000;
inline constexpr size_t maxFrames = 4096;
inline constexpr uint8_t ready = 1;
inline constexpr uint8_t unsupported = 2;
struct Block {
    uint32_t sequence;
    uint32_t frames;
    std::array<float, 2 * maxFrames> stereo;
};
inline constexpr size_t blockSize(size_t frames)
{
    return offsetof(Block, stereo) + frames * 2 * sizeof(float);
}
}
