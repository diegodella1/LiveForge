#pragma once

#include "media_caps.h"
#include "loudness_meter.h"

#include <array>
#include <deque>
#include <mutex>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>

// Shares Program video per profile and routes audio to each destination on the Program clock.
// Studio owns encoder lifetime on its control thread. Streaming callbacks acquire the relay mutex.
class ProgramRelay {
public:
    void attach(GstElement *program);
    bool start(int slot, GstElement *destination, GstClockTime origin, int audioBus, int profile,
               bool receiverReady, GstClockTime audioDelay);
    void setReceiverReady(int slot, bool ready);
    void stop(int slot, bool drain);
    void poll();
    QVariantMap loudness() const { return loudness_.values(); }
    void resetLoudness() { loudness_.reset(); }

private:
    struct Route {
        GstAppSrc *video = nullptr;
        GstAppSrc *audio = nullptr;
        GstClockTime origin = 0;
        GstClockTime firstVideoPts = GST_CLOCK_TIME_NONE;
        int profile = -1;
        int audioBus = 0;
        bool receiverReady = true;
        GstClockTime audioDelay = 0;
        bool needsKeyframe = true;
        bool requestedKeyframe = false;
        std::deque<GstBuffer *> audioBeforeVideo;
    };

    struct Encoder {
        GstElement *pipeline = nullptr;
        GstAppSrc *input = nullptr;
        ProgramRelay *relay = nullptr;
        GstClockTime startPts = GST_CLOCK_TIME_NONE;
        int profile = -1;
        bool requestKeyframe = false;
    };

    enum class Track { RawVideo, EncodedVideo, Audio };
    bool prepareEncoder(int profile);
    GstFlowReturn forward(GstAppSink *sink, Track track, int profile = -1);
    void forwardEncoded(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts);
    void forwardAudio(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts);

    LoudnessMeter loudness_;
    std::mutex mutex_;
    std::array<Route, 4> routes_{};
    std::array<Encoder, LiveForgeMedia::recordingProfiles.size()> encoders_{};
};
