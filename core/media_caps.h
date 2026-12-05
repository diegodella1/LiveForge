#pragma once

#include <array>

namespace LiveForgeMedia {
inline constexpr int auxiliaryBusCount = 7;
#if defined(_WIN32)
// The compositor consumes CPU frames; hardware decoders can expose D3D memory
// before downstream negotiation, leaving the CPU-only decode branches unlinked.
inline constexpr auto decoder = "uridecodebin force-sw-decoders=true";
#else
inline constexpr auto decoder = "uridecodebin";
#endif
inline constexpr auto video =
    "video/x-raw,format=I420,width=1920,height=1080,framerate=30/1,pixel-aspect-ratio=1/1,colorimetry=bt709";
inline constexpr auto audio = "audio/x-raw,rate=48000,channels=2,layout=interleaved";
inline constexpr auto h264Caps = "video/x-h264,stream-format=byte-stream,alignment=au";
inline constexpr auto h264Encoder = "x264enc name=video_encoder tune=zerolatency speed-preset=ultrafast key-int-max=60 bitrate=";

struct RecordingProfile {
    int width;
    int height;
    int videoKbps;
};

inline constexpr std::array recordingProfiles{
    RecordingProfile{1920, 1080, 4500},
    RecordingProfile{1280, 720, 2500},
};
}
