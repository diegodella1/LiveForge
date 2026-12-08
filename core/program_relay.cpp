#include "program_relay.h"

#include <QString>
#include <algorithm>
#include <cstddef>
#include <utility>
#include <gst/video/video-event.h>

namespace {
constexpr guint64 defaultVideoQueueLimit = 32;
constexpr GstClockTime rtmpAudioHoldLimit = GST_SECOND;

GstBuffer *withRunningTime(GstBuffer *buffer, GstClockTime pts, GstClockTime dts, GstClockTime origin)
{
    auto *copy = gst_buffer_copy(buffer);
    GST_BUFFER_PTS(copy) = pts - origin;
    GST_BUFFER_DTS(copy) = GST_CLOCK_TIME_IS_VALID(dts) && dts >= origin ? dts - origin : GST_CLOCK_TIME_NONE;
    return copy;
}
}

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
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::RawVideo);
    });
    attachTap("program_audio_tap", +[](GstAppSink *sink, gpointer data) {
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::Audio, 0);
    });
    attachTap("loudness_audio_tap", +[](GstAppSink *sink, gpointer data) {
        auto *sample = gst_app_sink_pull_sample(sink);
        if (!sample)
            return GST_FLOW_EOS;
        auto *buffer = gst_sample_get_buffer(sample);
        GstMapInfo audio{};
        if (buffer && gst_buffer_map(buffer, &audio, GST_MAP_READ)) {
            auto &meter = static_cast<ProgramRelay *>(data)->loudness_;
            meter.add(reinterpret_cast<const float *>(audio.data), audio.size / (2 * sizeof(float)));
            gst_buffer_unmap(buffer, &audio);
        }
        gst_sample_unref(sample);
        return GST_FLOW_OK;
    });
    attachTap("aux_audio_tap", +[](GstAppSink *sink, gpointer data) {
        return static_cast<ProgramRelay *>(data)->forward(sink, Track::Audio, 1);
    });
    for (int bus = 2; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        const auto name = QByteArray("aux_audio_tap_") + QByteArray::number(bus);
        auto *sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(program), name.constData()));
        g_object_set_data(G_OBJECT(sink), "liveforge-bus", GINT_TO_POINTER(bus));
        attachTap(name.constData(), +[](GstAppSink *sample, gpointer data) {
            const int bus = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(sample), "liveforge-bus"));
            return static_cast<ProgramRelay *>(data)->forward(sample, Track::Audio, bus);
        });
        gst_object_unref(sink);
    }
}

void ProgramRelay::attachVideoRoute(int slot, GstAppSink *sink)
{
    g_object_set_data(G_OBJECT(sink), "liveforge-video-route", GINT_TO_POINTER(slot));
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = +[](GstAppSink *tap, gpointer data) {
        const auto route = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tap), "liveforge-video-route"));
        return static_cast<ProgramRelay *>(data)->forward(tap, Track::RawVideo, route);
    };
    gst_app_sink_set_callbacks(sink, &callbacks, this, nullptr);
}

bool ProgramRelay::prepareEncoder(int encoderIndex, int profile)
{
    auto &encoder = encoders_[encoderIndex];
    if (encoder.pipeline)
        return true;

    const auto &format = LiveForgeMedia::recordingProfiles[profile];
    QString graph = QStringLiteral("appsrc name=raw format=time is-live=true block=false emit-signals=false "
                                   "max-bytes=0 max-buffers=8 leaky-type=downstream ");
    if (format.width != LiveForgeMedia::recordingProfiles.front().width
        || format.height != LiveForgeMedia::recordingProfiles.front().height)
        graph += QStringLiteral("! videoscale ! video/x-raw,width=%1,height=%2 ").arg(format.width).arg(format.height);
    graph += QStringLiteral("! %1 ! h264parse config-interval=-1 ! %2 "
                            "! appsink name=encoded sync=false async=false")
                 .arg(LiveForgeMedia::h264Encoder(fps_, format), QString::fromLatin1(LiveForgeMedia::h264Caps));
    return openEncoder(encoder, graph, LiveForgeMedia::videoCaps(fps_), encoderIndex, Track::EncodedVideo);
}

bool ProgramRelay::prepareAudioEncoder(int bus)
{
    auto &encoder = audioEncoders_[bus];
    if (encoder.pipeline)
        return true;
    const auto graph = QStringLiteral(
        "appsrc name=raw format=time is-live=true block=false emit-signals=false max-bytes=0 max-buffers=32 leaky-type=downstream "
        "! audioconvert ! avenc_aac bitrate=%1 ! aacparse ! audio/mpeg,mpegversion=4,stream-format=raw "
        "! appsink name=encoded sync=false async=false").arg(LiveForgeMedia::aacBitsPerSecond);
    return openEncoder(encoder, graph, QString::fromLatin1(LiveForgeMedia::audio) + ",format=F32LE", bus, Track::EncodedAudio);
}

bool ProgramRelay::openEncoder(Encoder &encoder, const QString &graph, const QString &format, int index, Track track)
{
    GError *error = nullptr;
    auto *pipeline = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error || !pipeline) {
        g_clear_error(&error);
        if (pipeline)
            gst_object_unref(pipeline);
        return false;
    }

    auto *input = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(pipeline), "raw"));
    auto *caps = gst_caps_from_string(format.toLatin1().constData());
    gst_app_src_set_caps(input, caps);
    gst_caps_unref(caps);
    auto *sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline), "encoded"));
    encoder.relay = this;
    encoder.index = index;
    encoder.track = track;
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = +[](GstAppSink *sink, gpointer data) {
        auto &encoder = *static_cast<Encoder *>(data);
        return encoder.relay->forward(sink, encoder.track, encoder.index);
    };
    gst_app_sink_set_callbacks(sink, &callbacks, &encoder, nullptr);
    gst_object_unref(sink);
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(input);
        gst_object_unref(pipeline);
        return false;
    }
    std::lock_guard lock(mutex_);
    encoder.pipeline = pipeline;
    encoder.input = input;
    return true;
}

bool ProgramRelay::start(int slot, GstElement *destination, GstClockTime origin, int audioBus, int profile,
                         bool receiverReady, GstClockTime audioDelay, bool sharedAac, bool paceAudioWithVideo,
                         std::shared_ptr<VideoCounts> counts, int routedVideo)
{
    const int videoEncoder = routedVideo < 0 ? profile : programEncoderCount + routedVideo;
    const bool videoWasOpen = encoders_[videoEncoder].pipeline;
    if (!prepareEncoder(videoEncoder, profile))
        return false;
    if (sharedAac && !prepareAudioEncoder(audioBus)) {
        if (!videoWasOpen) {
            Encoder unused;
            {
                std::lock_guard lock(mutex_);
                unused = detachEncoder(encoders_[videoEncoder]);
            }
            closeEncoder(unused);
        }
        return false;
    }

    auto *video = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(destination), "program_video_in"));
    auto *audio = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(destination), "program_audio_in"));
    const int rtmpVideoQueue = qEnvironmentVariableIntValue("LIVEFORGE_TEST_RTMP_VIDEO_QUEUE");
    const guint64 queueLimit = paceAudioWithVideo && rtmpVideoQueue >= 16 && rtmpVideoQueue <= 128
        ? guint64(rtmpVideoQueue) : defaultVideoQueueLimit;
    gst_app_src_set_max_buffers(video, queueLimit);
    if (paceAudioWithVideo && qEnvironmentVariableIsSet("LIVEFORGE_TRACE_PRODUCTION_RTMP"))
        qInfo("RTMP paced video queue: %d buffers", int(queueLimit));
    {
        std::lock_guard lock(mutex_);
        routes_[slot] = {video, audio, origin, GST_CLOCK_TIME_NONE, videoEncoder, audioBus, receiverReady, audioDelay};
        routes_[slot].videoQueueLimit = queueLimit;
        routes_[slot].audioQueueLimit = gst_app_src_get_max_buffers(audio);
        routes_[slot].videoCounts = std::move(counts);
        routes_[slot].sharedAac = sharedAac;
        routes_[slot].paceAudioWithVideo = paceAudioWithVideo;
        auto &encoder = encoders_[videoEncoder];
        if (!GST_CLOCK_TIME_IS_VALID(encoder.startPts))
            encoder.startPts = origin;
    }
    return true;
}

void ProgramRelay::setReceiverReady(int slot, bool ready)
{
    std::lock_guard lock(mutex_);
    auto &route = routes_[slot];
    if (!route.video || route.receiverReady == ready)
        return;
    route.receiverReady = ready;
    if (ready) {
        route.firstVideoPts = GST_CLOCK_TIME_NONE;
        route.lastVideoPts = GST_CLOCK_TIME_NONE;
        route.droppedPendingAudio = false;
        route.needsKeyframe = true;
        route.requestedKeyframe = true;
        encoders_[route.videoEncoder].requestKeyframe = true;
    } else {
        for (auto *buffer : route.pendingAudio)
            gst_buffer_unref(buffer);
        route.pendingAudio.clear();
    }
}

void ProgramRelay::stop(int slot, bool drain)
{
    Route route;
    Encoder videoEncoder, audioEncoder;
    {
        std::lock_guard lock(mutex_);
        route = std::exchange(routes_[slot], {});
        if (route.videoEncoder < 0)
            return;
        const auto stillUsing = [&route](const Route &other) { return other.videoEncoder == route.videoEncoder; };
        if (std::none_of(routes_.begin(), routes_.end(), stillUsing))
            videoEncoder = detachEncoder(encoders_[route.videoEncoder]);
        if (route.sharedAac && std::none_of(routes_.begin(), routes_.end(), [&route](const Route &other) {
                return other.sharedAac && other.audioBus == route.audioBus;
            }))
            audioEncoder = detachEncoder(audioEncoders_[route.audioBus]);
    }
    for (auto *source : {route.video, route.audio}) {
        if (drain)
            gst_app_src_end_of_stream(source);
        gst_object_unref(source);
    }
    for (auto *buffer : route.pendingAudio)
        gst_buffer_unref(buffer);
    closeEncoder(videoEncoder);
    closeEncoder(audioEncoder);
}

void ProgramRelay::startRaw(RawDestination destination, GstAppSrc *video, GstAppSrc *audio,
                            GstClockTime origin, GstClockTime audioDelay, int audioBus, int routedVideo)
{
    stopRaw(destination);
    std::lock_guard lock(mutex_);
    auto &route = rawRoutes_[static_cast<std::size_t>(destination)];
    route.video = GST_APP_SRC(gst_object_ref(video));
    route.origin = origin;
    route.audioDelay = audioDelay;
    route.audioBus = audioBus;
    route.rawPicture = routedVideo;
    if (audio) {
        route.audio = GST_APP_SRC(gst_object_ref(audio));
        route.audioQueueLimit = gst_app_src_get_max_buffers(audio);
    }
}

void ProgramRelay::stopRaw(RawDestination destination)
{
    Route route;
    {
        std::lock_guard lock(mutex_);
        route = std::exchange(rawRoutes_[static_cast<std::size_t>(destination)], {});
    }
    if (route.video)
        gst_object_unref(route.video);
    if (route.audio)
        gst_object_unref(route.audio);
    for (auto *buffer : route.pendingAudio)
        gst_buffer_unref(buffer);
}

void ProgramRelay::startRecordingAudio(int slot, GstElement *destination, GstClockTime origin, int videoRoute,
                                       int audioBuses, GstClockTime programDelay)
{
    RecordingAudio recording;
    recording.videoRoute = videoRoute;
    for (int bus = 0; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        if (!(audioBuses & (1 << bus)))
            continue;
        const auto name = QByteArray("record_audio_bus_") + QByteArray::number(bus);
        auto *input = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(destination), name.constData()));
        auto &track = recording.tracks.emplace_back();
        track.audio = input;
        track.audioBus = bus;
        track.origin = origin;
        track.audioQueueLimit = gst_app_src_get_max_buffers(input);
        track.firstVideoPts = videoRoute >= 0 ? GST_CLOCK_TIME_NONE : origin;
        track.audioDelay = bus == 0 ? programDelay : 0;
    }
    std::lock_guard lock(mutex_);
    recordingAudio_[slot] = std::move(recording);
}

void ProgramRelay::stopRecordingAudio(int slot, bool drain)
{
    RecordingAudio recording;
    {
        std::lock_guard lock(mutex_);
        recording = std::exchange(recordingAudio_[slot], {});
    }
    for (auto &track : recording.tracks) {
        if (drain)
            gst_app_src_end_of_stream(track.audio);
        gst_object_unref(track.audio);
        for (auto *buffer : track.pendingAudio)
            gst_buffer_unref(buffer);
    }
}

ProgramRelay::Encoder ProgramRelay::detachEncoder(Encoder &encoder)
{
    const auto detached = encoder;
    encoder.pipeline = nullptr;
    encoder.input = nullptr;
    encoder.startPts = GST_CLOCK_TIME_NONE;
    encoder.requestKeyframe = false;
    return detached;
}

void ProgramRelay::closeEncoder(Encoder encoder)
{
    if (!encoder.pipeline)
        return;
    gst_element_set_state(encoder.pipeline, GST_STATE_NULL);
    gst_object_unref(encoder.input);
    gst_object_unref(encoder.pipeline);
}

void ProgramRelay::poll()
{
    for (auto &encoder : encoders_) {
        if (!encoder.pipeline)
            continue;
        bool requestKeyframe;
        {
            std::lock_guard lock(mutex_);
            requestKeyframe = std::exchange(encoder.requestKeyframe, false);
        }
        if (requestKeyframe) {
            auto *videoEncoder = gst_bin_get_by_name(GST_BIN(encoder.pipeline), "video_encoder");
            auto *pad = gst_element_get_static_pad(videoEncoder, "src");
            gst_pad_send_event(pad, gst_video_event_new_upstream_force_key_unit(GST_CLOCK_TIME_NONE, TRUE, 0));
            gst_object_unref(pad);
            gst_object_unref(videoEncoder);
        }
        pollEncoderFailure(encoder);
    }
    for (const auto &encoder : audioEncoders_)
        if (encoder.pipeline)
            pollEncoderFailure(encoder);
}

void ProgramRelay::pollEncoderFailure(const Encoder &encoder)
{
    auto *bus = gst_element_get_bus(encoder.pipeline);
    auto *failure = gst_bus_pop_filtered(bus, GstMessageType(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
    gst_object_unref(bus);
    if (!failure)
        return;
    const bool audio = encoder.track == Track::EncodedAudio;
    GError *error = nullptr;
    if (GST_MESSAGE_TYPE(failure) == GST_MESSAGE_ERROR)
        gst_message_parse_error(failure, &error, nullptr);
    if (!error)
        error = g_error_new_literal(GST_STREAM_ERROR, GST_STREAM_ERROR_FAILED,
                                    audio ? "Program audio encoder stopped." : "Program video encoder stopped.");
    for (const auto &route : routes_) {
        if (route.video && (audio ? route.sharedAac && route.audioBus == encoder.index : route.videoEncoder == encoder.index)) {
            auto *source = GST_ELEMENT(route.video);
            gst_element_post_message(source, gst_message_new_error(GST_OBJECT(source), error, nullptr));
        }
    }
    g_error_free(error);
    gst_message_unref(failure);
}

void ProgramRelay::forwardEncoded(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts)
{
    if (route.videoCounts)
        route.videoCounts->encodedAtTap.fetch_add(1, std::memory_order_relaxed);
    // Bound each destination independently. After a gap, resume on a keyframe with headers.
    const bool delta = GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DELTA_UNIT);
    const auto queued = gst_app_src_get_current_level_buffers(route.video);
    if (queued >= route.videoQueueLimit) {
        route.needsKeyframe = true;
        if (!delta)
            route.requestedKeyframe = false;
        return;
    }
    if (route.needsKeyframe && delta) {
        // Leave room for the recovery keyframe before asking the shared encoder for it.
        if (!route.requestedKeyframe && queued < route.videoQueueLimit / 2) {
            encoders_[route.videoEncoder].requestKeyframe = true;
            route.requestedKeyframe = true;
        }
        return;
    }

    auto *copy = withRunningTime(buffer, pts, dts, route.origin);
    if (route.needsKeyframe)
        GST_BUFFER_FLAG_SET(copy, GST_BUFFER_FLAG_DISCONT);
    if (route.paceAudioWithVideo && GST_CLOCK_TIME_IS_VALID(route.firstVideoPts))
        flushPendingAudio(route, pts - route.origin);
    if (gst_app_src_push_buffer(route.video, copy) == GST_FLOW_OK) {
        if (route.videoCounts)
            route.videoCounts->acceptedByOutputInput.fetch_add(1, std::memory_order_relaxed);
        if (!GST_CLOCK_TIME_IS_VALID(route.firstVideoPts)) {
            route.firstVideoPts = pts;
            flushPendingAudio(route, route.paceAudioWithVideo ? pts - route.origin : GST_CLOCK_TIME_NONE);
        }
        route.lastVideoPts = pts;
        route.needsKeyframe = false;
        route.requestedKeyframe = false;
    } else {
        route.needsKeyframe = true;
        route.requestedKeyframe = false;
    }
}

void ProgramRelay::flushPendingAudio(Route &route, GstClockTime through)
{
    const auto first = route.firstVideoPts - route.origin;
    while (!route.pendingAudio.empty()) {
        auto *packet = route.pendingAudio.front();
        const auto pts = GST_BUFFER_PTS(packet);
        if (GST_CLOCK_TIME_IS_VALID(through) && pts > through)
            break;
        route.pendingAudio.pop_front();
        if (pts < first) {
            gst_buffer_unref(packet);
            continue;
        }
        if (std::exchange(route.droppedPendingAudio, false))
            GST_BUFFER_FLAG_SET(packet, GST_BUFFER_FLAG_DISCONT);
        gst_app_src_push_buffer(route.audio, packet);
    }
}

void ProgramRelay::forwardAudio(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts)
{
    pts += route.audioDelay;
    if (GST_CLOCK_TIME_IS_VALID(dts))
        dts += route.audioDelay;
    if (GST_CLOCK_TIME_IS_VALID(route.firstVideoPts)) {
        if (pts < route.firstVideoPts)
            return;
        if (!route.paceAudioWithVideo || pts <= route.lastVideoPts) {
            auto *copy = withRunningTime(buffer, pts, dts, route.origin);
            if (std::exchange(route.droppedPendingAudio, false))
                GST_BUFFER_FLAG_SET(copy, GST_BUFFER_FLAG_DISCONT);
            gst_app_src_push_buffer(route.audio, copy);
            return;
        }
    }
    // A live FLV mux can emit audio ahead of a delayed video encoder and drop
    // video that then arrives with an earlier timestamp. Bound the wait per route.
    const auto relativePts = pts - route.origin;
    while (!route.pendingAudio.empty()
           && (route.pendingAudio.size() >= route.audioQueueLimit
               || (route.paceAudioWithVideo && relativePts > GST_BUFFER_PTS(route.pendingAudio.front())
                   && relativePts - GST_BUFFER_PTS(route.pendingAudio.front()) > rtmpAudioHoldLimit))) {
        gst_buffer_unref(route.pendingAudio.front());
        route.pendingAudio.pop_front();
        route.droppedPendingAudio = route.paceAudioWithVideo;
    }
    route.pendingAudio.push_back(withRunningTime(buffer, pts, dts, route.origin));
}

GstFlowReturn ProgramRelay::forward(GstAppSink *sink, Track track, int index)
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
            if (track == Track::RawVideo) {
                for (auto &route : rawRoutes_) {
                    if (!route.video || route.rawPicture != index || pts < route.origin)
                        continue;
                    const auto pushed = gst_app_src_push_buffer(route.video, withRunningTime(buffer, pts, dts, route.origin));
                    if (route.audio && pushed == GST_FLOW_OK && !GST_CLOCK_TIME_IS_VALID(route.firstVideoPts)) {
                        route.firstVideoPts = pts;
                        flushPendingAudio(route, GST_CLOCK_TIME_NONE);
                    }
                }
                const int first = index < 0 ? 0 : programEncoderCount + index;
                const int end = index < 0 ? programEncoderCount : first + 1;
                std::array<bool, programEncoderCount + LiveForgeMedia::routedPictureCount> accepted{};
                for (int encoderIndex = first; encoderIndex < end; ++encoderIndex) {
                    const auto &encoder = encoders_[encoderIndex];
                    if (!encoder.input || !GST_CLOCK_TIME_IS_VALID(encoder.startPts) || pts < encoder.startPts)
                        continue;
                    accepted[encoderIndex] =
                        gst_app_src_push_buffer(encoder.input, withRunningTime(buffer, pts, dts, 0)) == GST_FLOW_OK;
                }
                for (auto &route : routes_) {
                    if (!route.videoCounts || !route.receiverReady || pts < route.origin
                        || route.videoEncoder < first || route.videoEncoder >= end)
                        continue;
                    route.videoCounts->rawAtTap.fetch_add(1, std::memory_order_relaxed);
                    if (accepted[route.videoEncoder])
                        route.videoCounts->acceptedByEncoderInput.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                if (track == Track::Audio) {
                    for (auto &route : rawRoutes_) {
                        if (route.audio && route.audioBus == index && pts >= route.origin)
                            forwardAudio(route, buffer, pts, dts);
                    }
                    for (auto &recording : recordingAudio_) {
                        for (auto &audioTrack : recording.tracks) {
                            if (audioTrack.audioBus != index || pts < audioTrack.origin)
                                continue;
                            if (recording.videoRoute >= 0 && !GST_CLOCK_TIME_IS_VALID(audioTrack.firstVideoPts)) {
                                audioTrack.firstVideoPts = routes_[recording.videoRoute].firstVideoPts;
                                if (GST_CLOCK_TIME_IS_VALID(audioTrack.firstVideoPts))
                                    flushPendingAudio(audioTrack, GST_CLOCK_TIME_NONE);
                            }
                            forwardAudio(audioTrack, buffer, pts, dts);
                        }
                    }
                }
                if (track == Track::Audio && audioEncoders_[index].input)
                    gst_app_src_push_buffer(audioEncoders_[index].input, withRunningTime(buffer, pts, dts, 0));
                for (auto &route : routes_) {
                    if (!route.video || !route.receiverReady || pts < route.origin)
                        continue;
                    if (track == Track::EncodedVideo) {
                        if (route.videoEncoder == index)
                            forwardEncoded(route, buffer, pts, dts);
                    } else if (route.audioBus == index && route.sharedAac == (track == Track::EncodedAudio)) {
                        if (route.sharedAac && !route.audioCapsSet) {
                            auto *caps = gst_sample_get_caps(sample);
                            if (!caps)
                                continue;
                            gst_app_src_set_caps(route.audio, caps);
                            route.audioCapsSet = true;
                        }
                        forwardAudio(route, buffer, pts, dts);
                    }
                }
            }
        }
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}
