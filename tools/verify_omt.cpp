#include "libomt.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numbers>
#include <thread>

namespace {

bool verifyLoopback(bool sendOnly, const char *color)
{
    using namespace std::chrono_literals;
    constexpr int width = 320;
    constexpr int height = 192;
    constexpr int audioSamples = 1920;
    constexpr auto frameTypes = OMTFrameType(OMTFrameType_Video | OMTFrameType_Audio);

    omt_settings_set_string("DiscoveryServer", "omt://127.0.0.1:16401");
    omt_settings_set_integer("NetworkPortStart", 16400);
    omt_settings_set_integer("NetworkPortEnd", 16401);
    const std::unique_ptr<omt_send_t, decltype(&omt_send_destroy)> send(
        omt_send_create("LiveForge SDK test", OMTQuality_Medium), omt_send_destroy);
    const std::unique_ptr<omt_receive_t, decltype(&omt_receive_destroy)> receive(
        sendOnly ? nullptr : omt_receive_create("omt://127.0.0.1:16400", frameTypes, OMTPreferredVideoFormat_UYVY, OMTReceiveFlags_None),
        omt_receive_destroy);
    if (!send || (!sendOnly && !receive)) {
        std::fprintf(stderr, "Could not create the OMT loopback endpoints\n");
        return false;
    }

    const bool cyan = color && std::strcmp(color, "cyan") == 0;
    const std::array<std::uint8_t, 4> uyvy = color
        ? (cyan ? std::array<std::uint8_t, 4>{166, 170, 16, 170}
                : std::array<std::uint8_t, 4>{202, 106, 222, 106})
        : std::array<std::uint8_t, 4>{128, 100, 128, 100};
    std::array<std::uint8_t, width * height * 2> pixels;
    for (std::size_t i = 0; i < pixels.size(); i += uyvy.size())
        std::copy(uyvy.begin(), uyvy.end(), pixels.begin() + i);
    OMTMediaFrame video{};
    video.Type = OMTFrameType_Video;
    video.Codec = OMTCodec_UYVY;
    video.Width = width;
    video.Height = height;
    video.Stride = width * 2;
    video.FrameRateN = 25;
    video.FrameRateD = 1;
    video.AspectRatio = float(width) / height;
    video.ColorSpace = OMTColorSpace_BT601;
    video.Data = pixels.data();
    video.DataLength = int(pixels.size());

    std::array<float, 2 * audioSamples> samples;
    std::fill_n(samples.begin(), audioSamples, 0.25f);
    std::fill_n(samples.begin() + audioSamples, audioSamples, -0.125f);
    if (color) {
        const int frequency = cyan ? 1000 : 750;
        for (int i = 0; i < audioSamples; ++i) {
            const auto sample = float(0.25 * std::sin(2 * std::numbers::pi * frequency * i / 48000));
            samples[i] = samples[audioSamples + i] = sample;
        }
    }
    OMTMediaFrame audio{};
    audio.Type = OMTFrameType_Audio;
    audio.Codec = OMTCodec_FPA1;
    audio.SampleRate = 48000;
    audio.Channels = 2;
    audio.SamplesPerChannel = audioSamples;
    audio.Data = samples.data();
    audio.DataLength = int(samples.size() * sizeof(float));

    bool videoPassed = false;
    bool audioPassed = false;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    for (std::int64_t tick = 1; std::chrono::steady_clock::now() < deadline; ++tick) {
        audio.Timestamp = video.Timestamp = tick * 400000;
        omt_send(send.get(), &video);
        omt_send(send.get(), &audio);
        if (sendOnly) {
            std::this_thread::sleep_for(40ms);
            continue;
        }
        if (const auto *frame = omt_receive(receive.get(), frameTypes, 40); frame && frame->Data) {
            if (frame->Type == OMTFrameType_Video && frame->Codec == OMTCodec_UYVY
                && frame->Width == width && frame->Height == height && frame->Stride >= width * 2
                && frame->DataLength / frame->Stride >= height) {
                const auto *data = static_cast<const std::uint8_t *>(frame->Data);
                videoPassed = std::abs(int(data[(height / 2) * frame->Stride + width + 1]) - 100) <= 8;
            } else if (frame->Type == OMTFrameType_Audio && frame->Codec == OMTCodec_FPA1
                       && frame->SampleRate == 48000 && frame->Channels == 2 && frame->SamplesPerChannel > 0
                       && frame->DataLength / int(sizeof(float) * 2) >= frame->SamplesPerChannel) {
                const auto *data = static_cast<const float *>(frame->Data);
                audioPassed = std::abs(data[0] - 0.25f) < 0.01f
                    && std::abs(data[frame->SamplesPerChannel] + 0.125f) < 0.01f;
            }
        }
        if (videoPassed && audioPassed) {
            std::puts("PASS OMT loopback video and two planar audio channels");
            return true;
        }
        std::this_thread::sleep_for(20ms);
    }
    if (sendOnly)
        return true;
    std::fprintf(stderr, "OMT loopback timed out, connections=%d, video=%s, audio=%s\n",
                 omt_send_connections(send.get()), videoPassed ? "pass" : "missing", audioPassed ? "pass" : "missing");
    return false;
}

}

int main(int argc, char **argv)
{
    const bool sendOnly = (argc == 2 || argc == 3) && std::strcmp(argv[1], "--send-fixture") == 0;
    if (argc > 1 && !sendOnly)
        return 2;
    const auto *color = argc == 3 ? argv[2] : nullptr;
    if (color && std::strcmp(color, "cyan") != 0 && std::strcmp(color, "magenta") != 0)
        return 2;
    omt_setloggingfilename(nullptr);
    const bool passed = verifyLoopback(sendOnly, color);
    omt_shutdown();
    return passed ? 0 : 1;
}
