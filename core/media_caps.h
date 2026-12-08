#pragma once

#include <array>
#include <QString>

namespace LiveForgeMedia {
inline constexpr int auxiliaryBusCount = 7;
inline constexpr int rtmpDestinationCount = 4;
inline constexpr int srtDestinationCount = 4;
inline constexpr int internalRouteCount = 4;
inline constexpr int routedPictureCount = srtDestinationCount + internalRouteCount;
inline constexpr int networkDestinationLimit = 5;
inline constexpr int isolatedRecorderCount = 4;
inline constexpr int recordingDestinationCount = 2 + isolatedRecorderCount;
inline constexpr int aacBitsPerSecond = 128000;
#if defined(_WIN32)
// The compositor consumes CPU frames; hardware decoders can expose D3D memory
// before downstream negotiation, leaving the CPU-only decode branches unlinked.
inline constexpr auto decoder = "uridecodebin force-sw-decoders=true";
inline constexpr auto rtmpDecoder = "rtmp2src name=rtmp_input ! decodebin force-sw-decoders=true";
#else
inline constexpr auto decoder = "uridecodebin";
inline constexpr auto rtmpDecoder = "rtmp2src name=rtmp_input ! decodebin";
#endif
enum class FrameRate { Fps30 = 30, Fps60 = 60 };

inline QString videoCaps(int fps, int width = 1920, int height = 1080)
{
    return QStringLiteral("video/x-raw,format=I420,width=%1,height=%2,framerate=%3/1,"
                          "pixel-aspect-ratio=1/1,colorimetry=bt709").arg(width).arg(height).arg(fps);
}

inline QString clipVideoCaps(int fps)
{
    // Keep the intervideo bridge on the same format for black and decoded pictures.
    return videoCaps(fps) + QStringLiteral(",chroma-site=mpeg2");
}

inline QString nativeVideoCaps(int fps)
{
    return QStringLiteral("video/x-raw,format=I420,framerate=%1/1,colorimetry=bt709").arg(fps);
}

inline bool useDecoderClipIsoTimestamps()
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_DIRECT_CLIP_ISO", &overridden);
    return !overridden || setting == 1;
}

inline QString alphaVideoCaps(int fps, int width = 1920, int height = 1080)
{
    return QStringLiteral("video/x-raw,format=BGRA,width=%1,height=%2,framerate=%3/1,pixel-aspect-ratio=1/1")
        .arg(width).arg(height).arg(fps);
}

inline QString planarAlphaVideoCaps(int fps, int width = 1920, int height = 1080)
{
    return videoCaps(fps, width, height).replace(QStringLiteral("format=I420"), QStringLiteral("format=A420"));
}

inline constexpr auto audio = "audio/x-raw,rate=48000,channels=2,layout=interleaved";
inline constexpr auto h264Caps = "video/x-h264,stream-format=byte-stream,alignment=au";

struct RecordingProfile {
    int width;
    int height;
    int videoKbps;
    bool mezzanine = false;
};

inline constexpr std::array recordingProfiles{
    RecordingProfile{1920, 1080, 4500},
    RecordingProfile{1280, 720, 2500},
    RecordingProfile{1920, 1080, 80000, true},
    RecordingProfile{1280, 720, 45000, true},
};

inline QString h264Encoder(int fps, const RecordingProfile &profile, const QString &name = QStringLiteral("video_encoder"))
{
    return QStringLiteral("x264enc name=%1 tune=zerolatency speed-preset=ultrafast key-int-max=%2 bitrate=%3")
        .arg(name).arg(profile.mezzanine ? 1 : fps * 2).arg(profile.videoKbps);
}
}
