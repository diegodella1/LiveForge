#pragma once

#include <array>
#include <mutex>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>

// Moves Program samples between independent pipelines without replacing their clock times.
class ProgramRelay {
public:
    void attach(GstElement *program);
    void start(int slot, GstElement *destination, GstClockTime origin, bool auxiliary);
    void stop(int slot, bool drain);

private:
    struct Route {
        GstAppSrc *video = nullptr;
        GstAppSrc *audio = nullptr;
        GstClockTime origin = 0;
        bool auxiliary = false;
    };

    enum class Track { Video, ProgramAudio, AuxiliaryAudio };
    GstFlowReturn forward(GstAppSink *sink, Track track);

    std::mutex mutex_;
    std::array<Route, 3> routes_{};
};
