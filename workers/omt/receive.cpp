#include "libomt.h"
#include "frame.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr auto frameTypes = OMTFrameType(OMTFrameType_Video | OMTFrameType_Audio);
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(std::array<std::uint32_t, 10>) == OmtWire::headerSize);
static_assert(OMTFrameType_Video == OmtWire::video && OMTFrameType_Audio == OmtWire::audio);

bool writeFrame(const OMTMediaFrame &frame)
{
    if (!frame.Data || frame.DataLength <= 0 || std::uint32_t(frame.DataLength) > OmtWire::maxPayload)
        return true;
    const auto timestamp = std::uint64_t(frame.Timestamp);
    // Dimensions and stride for video, sample rate, channels and plane length for audio.
    std::array<std::uint32_t, 10> header{OmtWire::magic, std::uint32_t(frame.Type), std::uint32_t(frame.DataLength),
        0, 0, 0, 0, 0, std::uint32_t(timestamp), std::uint32_t(timestamp >> 32)};
    if (frame.Type == OMTFrameType_Video && frame.Codec == OMTCodec_UYVY) {
        if (frame.Width <= 0 || frame.Width > 8192 || frame.Width % 2 != 0
            || frame.Height <= 0 || frame.Stride < frame.Width * 2
            || frame.DataLength / frame.Stride < frame.Height)
            return true;
        header[3] = std::uint32_t(frame.Width);
        header[4] = std::uint32_t(frame.Height);
        header[5] = std::uint32_t(frame.Stride);
        header[6] = frame.FrameRateN > 0 ? std::uint32_t(frame.FrameRateN) : 0;
        header[7] = frame.FrameRateD > 0 ? std::uint32_t(frame.FrameRateD) : 0;
    } else if (frame.Type == OMTFrameType_Audio && frame.Codec == OMTCodec_FPA1) {
        if (frame.SampleRate <= 0 || frame.Channels <= 0 || frame.Channels > 32
            || frame.SamplesPerChannel <= 0
            || frame.DataLength / (frame.Channels * int(sizeof(float))) < frame.SamplesPerChannel)
            return true;
        header[3] = std::uint32_t(frame.SampleRate);
        header[4] = std::uint32_t(frame.Channels);
        header[5] = std::uint32_t(frame.SamplesPerChannel);
    } else {
        return true;
    }
    return std::fwrite(header.data(), sizeof(header), 1, stdout) == 1
        && std::fwrite(frame.Data, std::size_t(frame.DataLength), 1, stdout) == 1
        && std::fflush(stdout) == 0;
}

}

int main(int argc, char **argv)
{
    if (argc != 2 || std::strncmp(argv[1], "omt://", 6) != 0 || argv[1][6] == '\0') {
        std::fputs("Usage: liveforge-omt-receive omt://host:port\n", stderr);
        return 2;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) == -1)
        return 1;
#endif
    omt_setloggingfilename(nullptr);
    auto *receive = omt_receive_create(argv[1], frameTypes, OMTPreferredVideoFormat_UYVY, OMTReceiveFlags_None);
    if (!receive) {
        std::fputs("Could not create the OMT receiver\n", stderr);
        omt_shutdown();
        return 1;
    }
    while (true) {
        const auto *frame = omt_receive(receive, frameTypes, 100);
        if (frame && !writeFrame(*frame))
            break;
    }
    omt_receive_destroy(receive);
    omt_shutdown();
    return 0;
}
