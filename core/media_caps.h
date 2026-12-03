#pragma once

namespace LiveForgeMedia {
inline constexpr auto video =
    "video/x-raw,format=I420,width=1920,height=1080,framerate=30/1,pixel-aspect-ratio=1/1,colorimetry=bt709";
inline constexpr auto audio = "audio/x-raw,rate=48000,channels=2,layout=interleaved";
}
