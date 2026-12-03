#include "program_relay.h"

void ProgramRelay::attach(GstElement *program)
{
    const auto attachTap = [this, program](const char *name,
                                           GstFlowReturn (*forward)(GstAppSink *, gpointer)) {
        auto *sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(program), name));
        GstAppSinkCallbacks callbacks{};
        callbacks.new_sample = forward;
        gst_app_sink_set_callbacks(sink, &callbacks, this, nullptr);
        gst_object_unref(sink);
    };
    attachTap("program_video_tap", +[](GstAppSink *sink, gpointer data) {
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::Video);
    });
    attachTap("program_audio_tap", +[](GstAppSink *sink, gpointer data) {
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::ProgramAudio);
    });
    attachTap("aux_audio_tap", +[](GstAppSink *sink, gpointer data) {
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::AuxiliaryAudio);
    });
}

void ProgramRelay::start(int slot, GstElement *destination, GstClockTime origin, bool auxiliary)
{
    std::lock_guard lock(mutex_);
    routes_[slot] = {
        GST_APP_SRC(gst_bin_get_by_name(GST_BIN(destination), "program_video_in")),
        GST_APP_SRC(gst_bin_get_by_name(GST_BIN(destination), "program_audio_in")),
        origin, auxiliary
    };
}

void ProgramRelay::stop(int slot, bool drain)
{
    std::lock_guard lock(mutex_);
    auto &route = routes_[slot];
    for (auto *source : {route.video, route.audio}) {
        if (!source)
            continue;
        if (drain)
            gst_app_src_end_of_stream(source);
        gst_object_unref(source);
    }
    route = {};
}

GstFlowReturn ProgramRelay::forward(GstAppSink *sink, Track track)
{
    auto *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_EOS;
    auto *buffer = gst_sample_get_buffer(sample);
    const auto *segment = gst_sample_get_segment(sample);
    if (buffer && segment && segment->format == GST_FORMAT_TIME) {
        const auto pts = gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
        const auto dts = gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_DTS(buffer));
        if (GST_CLOCK_TIME_IS_VALID(pts)) {
            std::lock_guard lock(mutex_);
            for (const auto &route : routes_) {
                const bool video = track == Track::Video;
                auto *source = video ? route.video : route.audio;
                if (!source || pts < route.origin
                    || (!video && route.auxiliary != (track == Track::AuxiliaryAudio)))
                    continue;
                auto *copy = gst_buffer_copy(buffer);
                GST_BUFFER_PTS(copy) = pts - route.origin;
                GST_BUFFER_DTS(copy) = GST_CLOCK_TIME_IS_VALID(dts) && dts >= route.origin
                    ? dts - route.origin : GST_CLOCK_TIME_NONE;
                gst_app_src_push_buffer(source, copy);
            }
        }
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}
