#include "studio.h"
#include "canvas_finish.h"
#include "encoder_preflight.h"
#include "media_caps.h"
#include "portable_project.h"
#include "video_delay.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QLocale>
#include <QMap>
#include <QMetaMethod>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QUuid>
#include <QUrlQuery>
#include <QDebug>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/audio/audio.h>
#include <gst/pbutils/pbutils.h>
#include <gst/video/video.h>
#if defined(Q_OS_WIN)
#include <io.h>
#include <qt_windows.h>
#else
#include <unistd.h>
#endif

class ClipIsoTrack {
public:
    ClipIsoTrack(GstAppSrc *destination, GstClockTime outputBase, int videoRate, GstClockTime presentationDelay = 0)
        : destination_(destination), outputBase_(outputBase), video_(videoRate > 0),
          period_(video_ ? gst_util_uint64_scale_round(1, GST_SECOND, videoRate) : 10 * GST_MSECOND),
          presentationDelay_(presentationDelay) {}

    ~ClipIsoTrack()
    {
        gst_buffer_replace(&fallback_, nullptr);
        gst_caps_replace(&caps_, nullptr);
        gst_object_unref(destination_);
    }

    void forward(GstPad *pad, GstBuffer *buffer)
    {
        auto *event = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
        if (!event)
            return;
        const GstSegment *segment;
        gst_event_parse_segment(event, &segment);
        const auto running = segment->format == GST_FORMAT_TIME
            ? gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer)) : GST_CLOCK_TIME_NONE;
        gst_event_unref(event);
        auto *sink = gst_pad_get_parent_element(pad);
        const auto base = sink ? gst_element_get_base_time(sink) : GST_CLOCK_TIME_NONE;
        if (sink)
            gst_object_unref(sink);
        const auto outputBase = GST_CLOCK_TIME_IS_VALID(outputBase_) ? outputBase_
            : gst_element_get_base_time(GST_ELEMENT(destination_));
        if (!GST_CLOCK_TIME_IS_VALID(base) || !GST_CLOCK_TIME_IS_VALID(outputBase) || !GST_CLOCK_TIME_IS_VALID(running)
            || running >= GST_CLOCK_TIME_NONE - base || base + running < outputBase)
            return;
        const auto pts = base + running - outputBase + presentationDelay_;
        auto *caps = gst_pad_get_current_caps(pad);
        if (!caps)
            return;
        const std::lock_guard lock(mutex_);
        if (!caps_ || !gst_caps_is_equal(caps, caps_)) {
            gst_caps_replace(&caps_, caps);
            gst_app_src_set_caps(destination_, caps);
            if (!video_)
                makeSilence(caps);
        }
        gst_caps_unref(caps);
        if (GST_CLOCK_TIME_IS_VALID(holdSince_)) {
            if (video_)
                gst_buffer_replace(&fallback_, buffer);
            return;
        }
        if (GST_CLOCK_TIME_IS_VALID(last_) && pts <= last_)
            return;
        if (resume_) {
            fillTo(pts);
            resume_ = false;
        }
        const auto duration = GST_BUFFER_DURATION_IS_VALID(buffer) ? GST_BUFFER_DURATION(buffer) : period_;
        if (push(buffer, pts, duration, false) && video_)
            gst_buffer_replace(&fallback_, buffer);
    }

    void setHold(bool hold, GstClockTime now)
    {
        const std::lock_guard lock(mutex_);
        if (hold == GST_CLOCK_TIME_IS_VALID(holdSince_))
            return;
        if (hold) {
            holdSince_ = now;
            holdStart_ = next_;
        } else {
            holdSince_ = GST_CLOCK_TIME_NONE;
            resume_ = GST_CLOCK_TIME_IS_VALID(holdStart_);
        }
    }

    void updateHold(GstClockTime now, bool finalizing = false)
    {
        const std::lock_guard lock(mutex_);
        if (!GST_CLOCK_TIME_IS_VALID(holdSince_) || !GST_CLOCK_TIME_IS_VALID(holdStart_) || now <= holdSince_)
            return;
        // Leave room for decoder timing on resume. The first decoded buffer fills the remaining gap.
        constexpr GstClockTime resumeMargin = 100 * GST_MSECOND;
        const auto elapsed = now - holdSince_;
        if (finalizing)
            fillTo(std::min(now, holdStart_ + elapsed));
        else if (elapsed > resumeMargin)
            fillTo(holdStart_ + elapsed - resumeMargin);
    }

    quint64 heldFrames() const
    {
        const std::lock_guard lock(mutex_);
        return heldFrames_;
    }

private:
    void makeSilence(GstCaps *caps)
    {
        gst_buffer_replace(&fallback_, nullptr);
        GstAudioInfo audio;
        gst_audio_info_init(&audio);
        if (!gst_audio_info_from_caps(&audio, caps) || GST_AUDIO_INFO_LAYOUT(&audio) != GST_AUDIO_LAYOUT_INTERLEAVED)
            return;
        const auto size = gst_util_uint64_scale(period_, GST_AUDIO_INFO_RATE(&audio), GST_SECOND) * GST_AUDIO_INFO_BPF(&audio);
        auto *silence = gst_buffer_new_allocate(nullptr, size, nullptr);
        GstMapInfo map;
        if (silence && gst_buffer_map(silence, &map, GST_MAP_WRITE)) {
            gst_audio_format_info_fill_silence(audio.finfo, map.data, map.size);
            gst_buffer_unmap(silence, &map);
            fallback_ = silence;
        } else if (silence) {
            gst_buffer_unref(silence);
        }
    }

    bool push(GstBuffer *buffer, GstClockTime pts, GstClockTime duration, bool held)
    {
        auto *copy = gst_buffer_copy(buffer);
        if (!copy)
            return false;
        GST_BUFFER_PTS(copy) = pts;
        GST_BUFFER_DTS(copy) = GST_CLOCK_TIME_NONE;
        GST_BUFFER_DURATION(copy) = duration;
        if (held) {
            GST_BUFFER_OFFSET(copy) = GST_BUFFER_OFFSET_NONE;
            GST_BUFFER_OFFSET_END(copy) = GST_BUFFER_OFFSET_NONE;
            GST_BUFFER_FLAG_UNSET(copy, GST_BUFFER_FLAG_DISCONT);
            GST_BUFFER_FLAG_UNSET(copy, GST_BUFFER_FLAG_RESYNC);
            GST_BUFFER_FLAG_UNSET(copy, GST_BUFFER_FLAG_GAP);
        }
        if (gst_app_src_push_buffer(destination_, copy) != GST_FLOW_OK)
            return false;
        last_ = pts;
        next_ = pts + duration;
        return true;
    }

    void fillTo(GstClockTime end)
    {
        if (!fallback_ || !GST_CLOCK_TIME_IS_VALID(next_))
            return;
        const auto capacity = gst_app_src_get_max_buffers(destination_);
        for (auto queued = gst_app_src_get_current_level_buffers(destination_);
             queued < capacity && next_ < end && end - next_ >= period_; ++queued) {
            if (!push(fallback_, next_, period_, true))
                break;
            if (video_)
                ++heldFrames_;
        }
    }

    GstAppSrc *const destination_;
    const GstClockTime outputBase_;
    const bool video_;
    const GstClockTime period_;
    const GstClockTime presentationDelay_;
    mutable std::mutex mutex_;
    GstCaps *caps_ = nullptr;
    GstBuffer *fallback_ = nullptr;
    GstClockTime last_ = GST_CLOCK_TIME_NONE;
    GstClockTime next_ = GST_CLOCK_TIME_NONE;
    GstClockTime holdSince_ = GST_CLOCK_TIME_NONE;
    GstClockTime holdStart_ = GST_CLOCK_TIME_NONE;
    bool resume_ = false;
    quint64 heldFrames_ = 0;
};

namespace {
constexpr QSize telestratorSize(960, 540);
constexpr int sceneSource = 5;
constexpr int nestedScenePad = sceneSource;
constexpr int sourceCount = sceneSource + 1;
constexpr int frameWidth = 1920;
constexpr int frameHeight = 1080;
constexpr int overlayPad = sourceCount;
constexpr int blackoutPad = overlayPad + 1;
constexpr int sceneMixPad(int index) { return index == 0 ? sceneSource : blackoutPad + index; }
constexpr int firstCamera = 3;
constexpr int clipSource = 2;
constexpr int blackSource = 1;
constexpr int playlistLimit = 256;
constexpr int legacyProjectVersion = 1;
constexpr int trimProjectVersion = 2;
constexpr int rundownProjectVersion = 3;
constexpr int fallbackProjectVersion = 4;
constexpr int colorProjectVersion = 5;
constexpr int chromaProjectVersion = 6;
constexpr int lumaProjectVersion = 7;
constexpr int productionProjectVersion = 8;
constexpr int transitionProjectVersion = 9;
constexpr int routingProjectVersion = 10;
constexpr int auxiliaryTapProjectVersion = 11;
constexpr int channelMatrixProjectVersion = 12;
constexpr int auxiliaryBusesProjectVersion = 13;
constexpr int auxiliaryRoutesProjectVersion = 14;
constexpr int busChannelMatrixProjectVersion = 15;
constexpr int videoDelayProjectVersion = 16;
constexpr int documentProjectVersion = 17;
constexpr int canvasFinishProjectVersion = 18;
constexpr int inputCameraProjectVersion = 19;
constexpr int webDataProjectVersion = 20;
constexpr int videoFallbackProjectVersion = 21;
constexpr int channelRecoveryProjectVersion = 22;
constexpr int rundownCueProjectVersion = 23;
constexpr int despillProjectVersion = 24;
constexpr int internalRoutesProjectVersion = 25;
constexpr int webDataFeedProjectVersion = 26;
constexpr int inputLifecycleProjectVersion = 27;
constexpr auto clipPictureTimeKey = "liveforge-clip-picture-time";
constexpr auto playlistPictureTimeout = 7 * GST_SECOND;
constexpr int lumaKeyMode = 3;
constexpr unsigned keyEffectLuma = 1u << 16;
constexpr unsigned keyEffectGreen = 2u << 16;
constexpr unsigned keyEffectBlue = 3u << 16;
constexpr unsigned keyEffectMode = 0xffff0000u;
constexpr unsigned matteRouteBits = 8;
constexpr quint64 matteRouteMask = (1u << matteRouteBits) - 1;
constexpr int mattePreviewIntervalMs = 100;
constexpr int maxStreamRetries = 5;
constexpr int outputAudioBps = LiveForgeMedia::aacBitsPerSecond;
constexpr int mezzaninePcmBps = 48000 * 2 * 24;
using LiveForgeMedia::recordingProfiles;

#if defined(Q_OS_WIN)
GstBusSyncReply prioritizeAudioTransport(GstBus *, GstMessage *message, gpointer)
{
    if (GST_MESSAGE_TYPE(message) != GST_MESSAGE_STREAM_STATUS)
        return GST_BUS_PASS;
    GstStreamStatusType type;
    GstElement *owner = nullptr;
    gst_message_parse_stream_status(message, &type, &owner);
    if (!owner || (type != GST_STREAM_STATUS_TYPE_ENTER && type != GST_STREAM_STATUS_TYPE_LEAVE))
        return GST_BUS_PASS;
    const auto *name = GST_ELEMENT_NAME(owner);
    if (qstrcmp(name, "clip_audio_program_delivery") != 0 && qstrcmp(name, "clip_audio_iso_delivery") != 0
        && !g_str_has_prefix(name, "clip_audio_receive_") && !g_str_has_prefix(name, "input_audio_")
        && !g_str_has_prefix(name, "bank_audio_delivery_"))
        return GST_BUS_PASS;

    // Late readers overrun the inter-audio adapter, then fill missing periods with silence.
    // Restore the worker's previous priority when it leaves the task.
    thread_local int previousPriority = THREAD_PRIORITY_ERROR_RETURN;
    const auto thread = GetCurrentThread();
    if (type == GST_STREAM_STATUS_TYPE_ENTER) {
        const int priority = GetThreadPriority(thread);
        if (priority != THREAD_PRIORITY_ERROR_RETURN && priority < THREAD_PRIORITY_ABOVE_NORMAL
            && SetThreadPriority(thread, THREAD_PRIORITY_ABOVE_NORMAL)) {
            previousPriority = priority;
            if (qEnvironmentVariableIsSet("LIVEFORGE_TRACE_CLIP_AUDIO"))
                qInfo() << "Prioritized audio transport" << name;
        }
    } else if (previousPriority != THREAD_PRIORITY_ERROR_RETURN) {
        SetThreadPriority(thread, previousPriority);
        previousPriority = THREAD_PRIORITY_ERROR_RETURN;
    }
    return GST_BUS_PASS;
}
#endif

GstPadProbeReturn applyLayerKeyEffect(GstPad *pad, GstPadProbeInfo *probe, gpointer data)
{
    const auto parameters = static_cast<std::atomic_uint *>(data)->load(std::memory_order_relaxed);
    if (parameters == 0)
        return GST_PAD_PROBE_OK;
    auto *caps = gst_pad_get_current_caps(pad);
    if (!caps)
        return GST_PAD_PROBE_OK;
    GstVideoInfo info;
    const auto effect = parameters & keyEffectMode;
    const bool parsed = gst_video_info_from_caps(&info, caps);
    gst_caps_unref(caps);
    if (!parsed)
        return GST_PAD_PROBE_OK;
    const auto format = GST_VIDEO_INFO_FORMAT(&info);
    const bool rgb = format == GST_VIDEO_FORMAT_BGRA;
    if (!rgb && (effect != keyEffectLuma || format != GST_VIDEO_FORMAT_AYUV))
        return GST_PAD_PROBE_OK;

    auto *buffer = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(probe));
    GST_PAD_PROBE_INFO_DATA(probe) = buffer;
    if (!buffer)
        return GST_PAD_PROBE_DROP;
    GstVideoFrame frame;
    if (!gst_video_frame_map(&frame, &info, buffer, GST_MAP_READWRITE))
        return GST_PAD_PROBE_OK;
    auto *row = static_cast<guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0));
    const auto stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
    if (effect != keyEffectLuma) {
        const int channel = effect == keyEffectGreen ? 1 : 0;
        const int neighbor = 1 - channel;
        const int amount = parameters & 0xffu;
        for (int y = 0; y < GST_VIDEO_FRAME_HEIGHT(&frame); ++y, row += stride) {
            auto *pixel = row;
            for (int x = 0; x < GST_VIDEO_FRAME_WIDTH(&frame); ++x, pixel += 4) {
                const int excess = pixel[channel] - std::max(pixel[neighbor], pixel[2]);
                if (excess > 0 && pixel[3] != 0)
                    pixel[channel] -= (excess * amount + 50) / 100;
            }
        }
        gst_video_frame_unmap(&frame);
        return GST_PAD_PROBE_OK;
    }
    const int cutoff = (parameters >> 8) & 0xffu;
    const int softness = parameters & 0xffu;
    const bool limited = info.colorimetry.range == GST_VIDEO_COLOR_RANGE_16_235;
    std::array<guint8, 256> matte;
    for (int value = 0; value < int(matte.size()); ++value) {
        const int luma = limited ? std::clamp((value - 16) * 255 / 219, 0, 255) : value;
        const int coverage = softness == 0 ? (luma > cutoff ? 255 : 0)
                                           : std::clamp((luma - cutoff) * 255 / softness, 0, 255);
        matte[value] = guint8(coverage);
    }
    if (rgb) {
        for (int y = 0; y < GST_VIDEO_FRAME_HEIGHT(&frame); ++y, row += stride) {
            auto *pixel = row;
            for (int x = 0; x < GST_VIDEO_FRAME_WIDTH(&frame); ++x, pixel += 4) {
                const int luma = (19 * pixel[0] + 183 * pixel[1] + 54 * pixel[2] + 128) >> 8;
                pixel[3] = guint8(int(pixel[3]) * matte[luma] / 255);
            }
        }
    } else {
        for (int y = 0; y < GST_VIDEO_FRAME_HEIGHT(&frame); ++y, row += stride) {
            auto *pixel = row;
            for (int x = 0; x < GST_VIDEO_FRAME_WIDTH(&frame); ++x, pixel += 4)
                pixel[0] = guint8(int(pixel[0]) * matte[pixel[1]] / 255);
        }
    }
    gst_video_frame_unmap(&frame);
    return GST_PAD_PROBE_OK;
}

struct InterVideoTiming {
    const std::atomic_bool *enabled;
    GstClockTime frameDuration;
    guint32 segmentSequence = GST_SEQNUM_INVALID;
    GstClockTime correctedThrough = GST_CLOCK_TIME_NONE;
};

GstPadProbeReturn keepInterVideoTimestampsCurrent(GstPad *pad, GstPadProbeInfo *probe, gpointer data)
{
    auto &timing = *static_cast<InterVideoTiming *>(data);
    if (timing.enabled && !timing.enabled->load(std::memory_order_relaxed)) {
        timing.correctedThrough = GST_CLOCK_TIME_NONE;
        return GST_PAD_PROBE_OK;
    }
    auto *event = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
    if (!event)
        return GST_PAD_PROBE_OK;
    const GstSegment *segment = nullptr;
    gst_event_parse_segment(event, &segment);
    if (segment->format != GST_FORMAT_TIME) {
        gst_event_unref(event);
        return GST_PAD_PROBE_OK;
    }
    auto *buffer = GST_PAD_PROBE_INFO_BUFFER(probe);
    const auto original = gst_segment_to_running_time(segment, GST_FORMAT_TIME, GST_BUFFER_PTS(buffer));
    if (timing.segmentSequence != gst_event_get_seqnum(event)) {
        timing.segmentSequence = gst_event_get_seqnum(event);
        timing.correctedThrough = GST_CLOCK_TIME_NONE;
    }
    auto *source = gst_pad_get_parent_element(pad);
    const auto now = source ? gst_element_get_current_running_time(source) : GST_CLOCK_TIME_NONE;
    if (source)
        gst_object_unref(source);
    const auto frameDuration = timing.frameDuration;
    GstClockTime timestamp = original;
    bool corrected = false;
    if (GST_CLOCK_TIME_IS_VALID(now) && GST_CLOCK_TIME_IS_VALID(original)
        && now > original && now - original > 2 * frameDuration) {
        // intervideosrc reads a current frame even when its frame counter runs late.
        const auto currentFrame = now / frameDuration * frameDuration;
        const auto position = gst_segment_position_from_running_time(segment, GST_FORMAT_TIME, currentFrame);
        if (GST_CLOCK_TIME_IS_VALID(position)) {
            buffer = gst_buffer_make_writable(buffer);
            GST_BUFFER_PTS(buffer) = position;
            GST_PAD_PROBE_INFO_DATA(probe) = buffer;
            timestamp = currentFrame;
            corrected = true;
        }
    }
    gst_event_unref(event);
    if (!GST_CLOCK_TIME_IS_VALID(timestamp))
        return GST_PAD_PROBE_OK;
    if (GST_CLOCK_TIME_IS_VALID(timing.correctedThrough) && timestamp <= timing.correctedThrough)
        return GST_PAD_PROBE_DROP;
    timing.correctedThrough = corrected ? timestamp : GST_CLOCK_TIME_NONE;
    return GST_PAD_PROBE_OK;
}

bool validRecordingProfile(int profile)
{
    return profile >= 0 && profile < int(recordingProfiles.size());
}
using LiveForgeMedia::audio;

constexpr auto studioFactories = {
    "compositor", "input-selector", "audiomixer", "intervideosrc", "intervideosink", "interaudiosrc",
    "videoconvert", "videoscale", "videorate", "audioconvert", "audioresample", "level",
    "valve", "videocrop", "videoflip", "videobalance", "appsrc", "appsink", "uridecodebin", "lfvideodelay",
    "videotestsrc", "audiotestsrc", "tee", "queue", "volume", "capsfilter"
};

QStringList missingFactories(std::initializer_list<const char *> names)
{
    QStringList missing;
    for (const auto *name : names) {
        if (auto *factory = gst_element_factory_find(name))
            gst_object_unref(factory);
        else
            missing.append(QString::fromLatin1(name));
    }
    return missing;
}

GstElement *parse(const QString &description, QString &error)
{
    GError *failure = nullptr;
    GstElement *pipeline = gst_parse_launch(description.toUtf8().constData(), &failure);
    if (failure) {
        error = QString::fromUtf8(failure->message);
        g_error_free(failure);
        if (pipeline)
            gst_object_unref(pipeline);
        return nullptr;
    }
    return pipeline;
}

void release(GstElement *&pipeline)
{
    if (!pipeline)
        return;
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
    pipeline = nullptr;
}

GstElement *element(GstElement *pipeline, const char *name)
{
    return gst_bin_get_by_name(GST_BIN(pipeline), name);
}

struct VideoMarker {
    const char *label;
    const char *stage;
    QPointF position;
    std::shared_ptr<std::atomic<quint64>> frames;
    GstVideoInfo video{};
    int lastBright = -1;
    bool describeFormat = true;
};

std::shared_ptr<std::atomic<quint64>> watchVideoMarker(GstElement *bin, const char *elementName, const char *padName,
                                                     const char *label, const char *stage, QPointF position,
                                                     bool countFrames = false)
{
    auto *node = element(bin, elementName);
    if (!node)
        return {};
    auto *pad = gst_element_get_static_pad(node, padName);
    gst_object_unref(node);
    if (!pad)
        return {};
    const auto frames = countFrames ? std::make_shared<std::atomic<quint64>>(0) : nullptr;
    gst_pad_add_probe(pad, GstPadProbeType(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM),
        +[](GstPad *pad, GstPadProbeInfo *probe, gpointer data) {
            auto &marker = *static_cast<VideoMarker *>(data);
            if (GST_PAD_PROBE_INFO_TYPE(probe) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
                auto *event = GST_PAD_PROBE_INFO_EVENT(probe);
                if (GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
                    GstCaps *caps = nullptr;
                    gst_event_parse_caps(event, &caps);
                    gst_video_info_from_caps(&marker.video, caps);
                    marker.describeFormat = true;
                }
                return GST_PAD_PROBE_OK;
            }
            if (marker.frames)
                marker.frames->fetch_add(1, std::memory_order_relaxed);
            if (!marker.video.finfo) {
                auto *caps = gst_pad_get_current_caps(pad);
                if (!caps)
                    return GST_PAD_PROBE_OK;
                const bool valid = gst_video_info_from_caps(&marker.video, caps);
                gst_caps_unref(caps);
                if (!valid)
                    return GST_PAD_PROBE_OK;
            }
            const auto format = GST_VIDEO_INFO_FORMAT(&marker.video);
            if (std::exchange(marker.describeFormat, false)) {
                qInfo() << marker.label << "flash format" << marker.stage << gst_video_format_to_string(format)
                        << GST_VIDEO_INFO_WIDTH(&marker.video) << GST_VIDEO_INFO_HEIGHT(&marker.video);
            }
            const bool planarLuma = format == GST_VIDEO_FORMAT_I420 || format == GST_VIDEO_FORMAT_A420;
            if (!planarLuma && format != GST_VIDEO_FORMAT_BGRA)
                return GST_PAD_PROBE_OK;
            auto *buffer = GST_PAD_PROBE_INFO_BUFFER(probe);
            GstVideoFrame frame;
            if (!gst_video_frame_map(&frame, &marker.video, buffer, GST_MAP_READ))
                return GST_PAD_PROBE_OK;
            const int x = int(GST_VIDEO_FRAME_WIDTH(&frame) * marker.position.x());
            const int y = int(GST_VIDEO_FRAME_HEIGHT(&frame) * marker.position.y());
            const auto *row = static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0))
                + y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
            const int level = planarLuma ? row[x]
                : std::min({row[4 * x], row[4 * x + 1], row[4 * x + 2]});
            gst_video_frame_unmap(&frame);
            const int bright = level > 220;
            if (bright != marker.lastBright) {
                marker.lastBright = bright;
                const auto pts = GST_BUFFER_PTS(buffer);
                qInfo() << marker.label << "flash" << marker.stage << "bright" << bright << "level" << level
                        << "pts_ms" << (GST_CLOCK_TIME_IS_VALID(pts) ? qint64(pts / GST_MSECOND) : -1)
                        << "monotonic_ms" << qint64(gst_util_get_timestamp() / GST_MSECOND);
            }
            return GST_PAD_PROBE_OK;
        }, new VideoMarker{label, stage, position, frames}, +[](gpointer data) { delete static_cast<VideoMarker *>(data); });
    gst_object_unref(pad);
    return frames;
}

std::pair<GstPad *, gulong> forwardIsoSource(GstElement *source, const char *sinkName,
                                           const std::shared_ptr<ClipIsoTrack> &track)
{
    auto *sink = element(source, sinkName);
    auto *pad = gst_element_get_static_pad(sink, "sink");
    gst_object_unref(sink);
    const auto probe = gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
        +[](GstPad *pad, GstPadProbeInfo *info, gpointer data) {
            (*static_cast<std::shared_ptr<ClipIsoTrack> *>(data))->forward(pad, GST_PAD_PROBE_INFO_BUFFER(info));
            return GST_PAD_PROBE_OK;
        }, new std::shared_ptr<ClipIsoTrack>(track),
        +[](gpointer data) { delete static_cast<std::shared_ptr<ClipIsoTrack> *>(data); });
    return {pad, probe};
}

void disconnectIsoSource(std::array<std::pair<GstPad *, gulong>, 2> &probes)
{
    for (auto &[pad, probe] : probes) {
        if (!pad)
            continue;
        gst_pad_remove_probe(pad, probe);
        gst_object_unref(std::exchange(pad, nullptr));
    }
}

GstMessage *message(GstElement *pipeline)
{
    auto *bus = gst_element_get_bus(pipeline);
    auto *item = gst_bus_pop(bus);
    gst_object_unref(bus);
    return item;
}

QString diagnostic(GstMessage *item)
{
    GError *error = nullptr;
    gst_message_parse_error(item, &error, nullptr);
    const auto reason = error ? QString::fromUtf8(error->message) : QStringLiteral("Unknown media error");
    g_clear_error(&error);
    return reason;
}

void setPadAlpha(GstElement *compositor, int slot, double value)
{
    const auto name = QByteArray("sink_") + QByteArray::number(slot);
    auto *pad = gst_element_get_static_pad(compositor, name.constData());
    g_object_set(pad, "alpha", value, nullptr);
    gst_object_unref(pad);
}

bool queueGraphic(GstElement *pipeline, const char *sourceName, const QImage &image, int fps)
{
    auto *buffer = gst_buffer_new_allocate(nullptr, image.sizeInBytes(), nullptr);
    if (!buffer)
        return false;
    gst_buffer_fill(buffer, 0, image.constBits(), image.sizeInBytes());
    GST_BUFFER_DURATION(buffer) = GST_SECOND / fps;
    auto *source = element(pipeline, sourceName);
    const auto result = gst_app_src_push_buffer(GST_APP_SRC(source), buffer);
    gst_object_unref(source);
    return result == GST_FLOW_OK;
}

bool writeProjectFile(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QString gstDeviceLabel(GstDevice *device)
{
    auto *name = gst_device_get_display_name(device);
    const auto label = QString::fromUtf8(name);
    g_free(name);
    return label;
}

QString gstDeviceId(GstDevice *device)
{
    auto *properties = gst_device_get_properties(device);
    if (!properties)
        return gstDeviceLabel(device);
    auto *description = gst_structure_to_string(properties);
    const QString identifier = QString::fromUtf8(description);
    g_free(description);
    gst_structure_free(properties);
    return identifier;
}

int listedDeviceIndex(const QList<GstDevice *> &devices, const QString &id)
{
    int found = -1;
    for (int index = 0; index < devices.size(); ++index) {
        if (gstDeviceId(devices[index]) != id)
            continue;
        if (found >= 0)
            return -1;
        found = index;
    }
    return found;
}

QStringList audioDeviceLabels(const char *deviceClass, QList<GstDevice *> &devices, const QString &defaultOption)
{
    for (auto *device : devices)
        gst_object_unref(device);
    devices.clear();
    auto *monitor = gst_device_monitor_new();
    gst_device_monitor_add_filter(monitor, deviceClass, nullptr);
    auto *found = gst_device_monitor_get_devices(monitor);
    gst_object_unref(monitor);
    QStringList labels{defaultOption};
    for (auto *item = found; item; item = item->next) {
        auto *device = GST_DEVICE(item->data);
        devices.append(device);
        labels.append(gstDeviceLabel(device));
    }
    g_list_free(found);
    return labels;
}
}

Studio::Studio(QObject *parent, LiveForgeMedia::FrameRate rate, bool demoInputs)
    : QObject(parent), videoRate_(int(rate)), relay_(videoRate_)
{
#if defined(Q_OS_LINUX)
    connect(&audioPlugin_, &PluginAudio::Host::changed, this, &Studio::audioPluginChanged);
#endif
    for (const auto changed : {&Studio::selectionChanged, &Studio::sceneChanged, &Studio::sceneCatalogChanged,
                               &Studio::inputCanvasesChanged, &Studio::overlayChannelsChanged, &Studio::mediaInputsChanged})
        connect(this, changed, this, &Studio::videoTallyChanged);
    connect(this, &Studio::videoTallyChanged, this, &Studio::updateNdiTally);
    connect(this, &Studio::transportChanged, this, [this] { transportCacheClock_.invalidate(); });
    connect(this, &Studio::statusChanged, this, &Studio::transportChanged);
    connect(this, &Studio::mediaInputsChanged, this, &Studio::transportChanged);
    connect(this, &Studio::mediaInputsChanged, this, &Studio::refreshInputCanvases);
    for (const auto changed : {&Studio::multiviewSourcesChanged, &Studio::sceneCatalogChanged, &Studio::mediaInputsChanged, &Studio::builtInInputNamesChanged}) {
        connect(this, changed, this, [this] { multiviewOutputDirty_ = multiviewOutput_ != nullptr; });
    }
    for (const auto changed : {&Studio::builtInInputNamesChanged, &Studio::sceneCatalogChanged, &Studio::mediaInputsChanged})
        connect(this, changed, this, &Studio::internalRoutesChanged);
    transportTimer_.setInterval(250);
    connect(&transportTimer_, &QTimer::timeout, this, &Studio::transportChanged);
    transportTimer_.start();
    connect(this, &Studio::mediaInputsChanged, this, &Studio::probeNextInputDuration);
    connect(this, &Studio::statusChanged, this, &Studio::probeNextInputDuration);
    connect(&inputDurationProbe_, &QFutureWatcher<qint64>::finished, this, [this] {
        inputDurations_.insert(std::exchange(inputDurationPath_, {}), inputDurationProbe_.result());
        emit transportChanged();
        probeNextInputDuration();
    });
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge"));
    loudnessTarget_ = std::clamp(settings.value("audio/loudnessTarget", -23).toInt(), -36, -8);
    truePeakTarget_ = std::clamp(settings.value("audio/truePeakTarget", -1).toInt(), -12, 0);
    savedSceneLayouts_ = settings.value(QStringLiteral("scenes/layouts")).toList();
    if (demoInputs) {
        scenes_[0] = defaultScene(0);
        scenes_[1] = defaultScene(1);
        sceneOrder_ = {0, 1};
        enabledBuiltInInputs_ = {0, 1, 2, 3, 4};
        preview_ = 0;
    }
    timer_.setInterval(16);
    connect(&timer_, &QTimer::timeout, this, &Studio::tick);
    connect(this, &Studio::playlistChanged, this, &Studio::prepareNextPlaylistClip);
    connect(this, &Studio::playlistChanged, this, &Studio::refreshRundownConfiguration);
    connect(this, &Studio::mediaInputsChanged, this, [this] {
        if (!playlistFallbackId_.isEmpty())
            refreshRundownConfiguration();
    });
    connect(this, &Studio::nextPlaylistStatusChanged, this, [this] {
        if (!rundownPreloadId_.isEmpty())
            emit rundownChanged();
    });
    rundownTimer_.setInterval(250);
    connect(&rundownTimer_, &QTimer::timeout, this, [this] { pollRundown(QDateTime::currentDateTimeUtc()); });
    connect(this, &Studio::playlistChanged, this, &Studio::probeNextPlaylistDuration);
    connect(this, &Studio::playlistChanged, this, &Studio::playlistDurationsChanged);
    connect(&playlistDurationProbe_, &QFutureWatcher<qint64>::finished, this, [this] {
        const QString path = std::exchange(playlistDurationPath_, {});
        if (std::any_of(playlist_.cbegin(), playlist_.cend(),
                        [&path](const auto &entry) { return entry.path == path; })) {
            if (playlistMediaDurations_.value(path, -1) < 0) {
                playlistMediaDurations_.insert(path, playlistDurationProbe_.result());
                emit playlistDurationsChanged();
            }
        }
        probeNextPlaylistDuration();
    });
    connect(this, &Studio::mediaInputsChanged, this, &Studio::audioSettingsChanged);
    connect(this, &Studio::mediaInputsChanged, this, &Studio::audioChannelsChanged);
    connect(this, &Studio::cameraInputsChanged, this, &Studio::audioChannelsChanged);
    connect(this, &Studio::builtInInputNamesChanged, this, &Studio::audioChannelsChanged);
    connect(this, &Studio::builtInInputNamesChanged, this, &Studio::guestReturnsChanged);
    connect(this, &Studio::audioChannelsChanged, this, &Studio::refreshGuestReturns);
    connect(this, &Studio::audioSettingsChanged, this, &Studio::refreshGuestReturns);
    connect(this, &Studio::mediaInputsChanged, this, &Studio::overlayChannelsChanged);
    connect(this, &Studio::cameraInputsChanged, this, &Studio::overlayChannelsChanged);
    for (auto &stream : streams_) {
        stream.retry.setSingleShot(true);
        connect(&stream.retry, &QTimer::timeout, this, [this, destination = &stream] {
            if (pipeline_ && !destination->url.isEmpty() && !destination->output.pipeline)
                startOutput(destination->output, false, destination->url);
        });
    }
    connect(&browser_, &BrowserRenderer::failed, this, &Studio::browserFailed);
    connect(&recordingWriteProbe_, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        const auto folder = recordingWriteCheck_.value("folder");
        recordingWriteCheck_ = recordingWriteProbe_.result();
        recordingWriteCheck_.insert("folder", folder);
        emit recordingWriteCheckChanged();
    });
    connect(&encoderPreflightProbe_, &QFutureWatcher<QVariantMap>::finished, this, [this] {
        encoderPreflight_ = encoderPreflightProbe_.result();
        emit encoderPreflightChanged();
    });
    connect(this, &Studio::statusChanged, this, [this] {
        if (encoderPreflightProbe_.isRunning() && hasActiveMediaOutputs())
            encoderPreflightCancelled_.store(true, std::memory_order_relaxed);
    });
    connect(&portableProjectExport_, &QFutureWatcher<QString>::finished, this, [this] {
        const auto result = portableProjectExport_.result();
        report(result.isEmpty() ? tr("Could not export the portable project. Check the selected assets and destination.")
                                : tr("Portable project saved to %1.").arg(QDir::toNativeSeparators(result)));
    });
    connect(&portableProjectOpen_, &QFutureWatcher<QPair<QUrl, QByteArray>>::finished, this, [this] {
        const auto result = portableProjectOpen_.result();
        if (result.first.isEmpty()) {
            report(tr("The portable project or its asset manifest could not be verified."));
        } else if (portableProjectOpenSource_ != projectUrl_ || portableProjectOpenBaseline_ != serializeProject()) {
            report(tr("The current project changed while checking the portable copy. Open it again to replace this project."));
        } else if (readProject(result.first, false, false, &result.second)) {
            resetProjectBaseline();
        }
        portableProjectOpenBaseline_.clear();
    });
    connect(&browser_, &BrowserRenderer::frameReady, this, [this](const QImage &image) {
        if (!pushGraphic(image)) {
            browserFailed(tr("The HTML renderer returned an invalid frame."));
            return;
        }
        if (!overlayLoaded_) {
            overlayLoaded_ = true;
            setOverlay(false);
        }
    });
}

Studio::~Studio()
{
    encoderPreflightCancelled_.store(true, std::memory_order_relaxed);
    encoderPreflightProbe_.waitForFinished();
    stopAudioPlugin();
    if (ndiDiscovery_) {
        gst_device_provider_stop(ndiDiscovery_);
        gst_object_unref(ndiDiscovery_);
    }
    const bool traceShutdown = qEnvironmentVariableIsSet("LIVEFORGE_TRACE_SHUTDOWN");
    const auto trace = [traceShutdown](const char *step) {
        if (traceShutdown)
            qInfo("Studio shutdown: %s", step);
    };
    trace("stopping auxiliary outputs");
    if (stingerCancel_) stingerCancel_->store(true);
    watchInput(-1);
    closeGuestReturns();
    closeBusDeviceRoutes();
    closeMonitor(QStringLiteral("Idle"));
    closeDeckLinkOutput();
    closeNdiOutput();
    closeVirtualCamera();
    timer_.stop();
    rundownTimer_.stop();
    browser_.stop(true);
    for (const auto &input : mediaInputs_) {
        if (input->browser)
            input->browser->stop(true);
    }
    for (auto &stream : streams_) {
        stream.retry.stop();
        releaseOutput(stream.output);
    }
    for (auto &destination : srtDestinations_)
        releaseOutput(destination.output);
    releaseOutput(record_);
    releaseOutput(backupRecord_);
    for (auto &output : isolated_)
        releaseOutput(output);
    if (pipeline_) {
        // Wake queued downstream queries before deactivating the dynamic video pads.
        trace("flushing the shared media pipeline");
        gst_element_send_event(pipeline_, gst_event_new_flush_start());
        trace("stopping the shared media pipeline");
        gst_element_set_state(pipeline_, GST_STATE_NULL);
    }
    closeStinger();
    resetOverlayChannels({});
    trace("releasing separate source pipelines");
    release(preload_.pipeline);
    release(clip_);
    release(mic_);
    for (auto &camera : camera_) {
        release(camera.sound);
        release(camera.pipeline);
    }
    trace("releasing dynamic source pads");
    clearMediaInputs();
    BrowserRenderer::finishRetiredWorkers();
    clearNestedSceneLinks();
    clearBuiltInAudioProcessors();
    release(pipeline_);
    for (auto *device : devices_)
        gst_object_unref(device);
    for (auto *device : audioDevices_)
        gst_object_unref(device);
    for (auto *device : monitorOutputs_)
        gst_object_unref(device);
    for (auto *device : guestOutputs_)
        gst_object_unref(device);
    for (auto *device : busDevices_)
        gst_object_unref(device);
    if (monitorOutput_)
        gst_object_unref(monitorOutput_);
    trace("complete");
}

QString Studio::thumbnailBranch(const QString &tee, const QString &suffix)
{
    return QStringLiteral(
        "%1. ! valve name=thumbnail_gate_%2 drop=true drop-mode=forward-sticky-events "
        "! queue max-size-buffers=1 max-size-bytes=0 max-size-time=0 leaky=downstream "
        "! videorate drop-only=true max-rate=4 ! videoscale ! videoconvert "
        "! video/x-raw,format=BGRA,width=192,height=108,framerate=4/1,pixel-aspect-ratio=1/1 "
        "! appsink name=thumbnail_%2 sync=false async=false max-buffers=1 drop=true "
    ).arg(tee, suffix);
}

bool Studio::start()
{
    const auto missing = missingFactories(studioFactories);
    if (!missing.isEmpty()) {
        report(tr("Media engine unavailable. Missing %1").arg(missing.join(", ")));
        return false;
    }
    if (auto *filter = gst_element_factory_find("alpha")) {
        chromaAvailable_ = true;
        gst_object_unref(filter);
    }
    QString barsFeed = QStringLiteral("videotestsrc is-live=true pattern=smpte");
    QString blackFeed = QStringLiteral("videotestsrc is-live=true pattern=black");
    if (auto *freeze = gst_element_factory_find("imagefreeze")) {
        // Black never changes. Repeat the same pixels at the negotiated studio rate.
        blackFeed = QStringLiteral("videotestsrc pattern=black num-buffers=1 ! imagefreeze is-live=true");
        if (qEnvironmentVariableIntValue("LIVEFORGE_TEST_FREEZE_BARS") == 1)
            barsFeed = QStringLiteral("videotestsrc pattern=smpte num-buffers=1 ! imagefreeze is-live=true");
        gst_object_unref(freeze);
    }
    deinterlaceAvailable_ = missingFactories({"deinterlace"}).isEmpty();
    const auto video = LiveForgeMedia::videoCaps(videoRate_);
    const auto overlayVideo = LiveForgeMedia::alphaVideoCaps(videoRate_);
    const auto telestratorVideo = LiveForgeMedia::alphaVideoCaps(videoRate_, telestratorSize.width(), telestratorSize.height());
    // A planar alpha format lets the compositor accept transparent overlays while keeping Program in YUV.
    bool overrideProgramFormat = false;
    const int programFormat = qEnvironmentVariableIntValue("LIVEFORGE_TEST_PROGRAM_A420", &overrideProgramFormat);
    const bool planarProgram = overrideProgramFormat ? programFormat == 1 : videoRate_ == 60;
    const auto programMixCaps = planarProgram
        ? QString(video).replace(QStringLiteral("format=I420"), QStringLiteral("format=A420")) + QStringLiteral(" ! ")
        : QString{};
    const bool shareProgramPlanes = planarProgram && qEnvironmentVariableIntValue("LIVEFORGE_TEST_PROGRAM_SHARE_YUV") == 1
        && registerCanvasAlphaStrip();
    const auto programConversion = programMixCaps
        + (shareProgramPlanes ? QStringLiteral("lfcanvasalphastrip") : QStringLiteral("videoconvert"));
    clockedClipProgramAudio_ = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CLOCKED_CLIP_PROGRAM_AUDIO") == 1;
    QString clipAudioInputs;
    for (int lane = 0; lane < 2; ++lane) {
        const auto receive = clockedClipProgramAudio_
            ? QStringLiteral("appsrc name=clip_audio_receive_%1 is-live=true format=time block=false emit-signals=false "
                             "max-bytes=0 max-buffers=64 leaky-type=downstream ")
            : QStringLiteral("interaudiosrc name=clip_audio_receive_%1 channel=lf-clip-%1-a "
                             "latency-time=20000000 buffer-time=60000000 period-time=10000000 ");
        clipAudioInputs += (receive + QStringLiteral("! clip_audio_lanes.sink_%1 ")).arg(lane);
    }
    QString graph = QStringLiteral(
        "compositor name=mix background=black force-live=true ignore-inactive-pads=true "
        "! %8 ! %1 ! tee name=program "
        "program. ! queue max-size-buffers=8 max-size-bytes=0 max-size-time=0 leaky=downstream "
        // Clock feedback lets the compositor skip overdue frames. Allow two frames of lateness.
        "! appsink name=program_video_tap sync=true async=false qos=true max-lateness=%6 "
        "processing-deadline=0 max-buffers=4 drop=true "
        "program. ! queue max-size-buffers=2 leaky=downstream ! valve name=display_gate drop=true "
        "! videoconvert ! video/x-raw,format=BGRA ! appsink name=display_view sync=false async=false max-buffers=1 drop=true "
        "program. ! valve name=srt_program_gate drop=true drop-mode=forward-sticky-events "
        "! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
        "! intervideosink channel=lf-srt-program sync=false async=false "
        "audiomixer name=audio_mix force-live=true ignore-inactive-pads=true min-upstream-latency=20000000 "
        "! audioconvert ! %2,format=F32LE ! volume name=master ! lfaudioprocessor name=master_processor "
        "! volume name=blackout_gain ! lfaudioprocessor name=program_channel_map ! level name=master_meter interval=100000000 ! audioconvert ! audio/x-raw,format=F32LE ! tee name=program_audio "
        "program_audio. ! queue max-size-time=250000000 leaky=downstream "
        "! appsink name=program_audio_tap sync=false async=false max-buffers=25 drop=true "
        "program_audio. ! queue max-size-time=250000000 max-size-buffers=0 max-size-bytes=0 leaky=downstream "
        "! appsink name=loudness_audio_tap sync=false async=false max-buffers=25 drop=true "
        "audiomixer name=aux_mix force-live=true ignore-inactive-pads=true min-upstream-latency=20000000 "
        "! audioconvert ! %2,format=F32LE ! lfaudioprocessor name=aux_channel_map_1 "
        "! queue max-size-time=250000000 leaky=downstream "
        "! appsink name=aux_audio_tap sync=false async=false max-buffers=25 drop=true "
        "audiotestsrc is-live=true wave=sine volume=0.1 ! %2 ! volume name=pilot mute=true ! audio_mix. "
        "%9"
        "input-selector name=clip_audio_lanes sync-streams=false "
        "! audioconvert ! %2,format=F32LE ! lfaudioprocessor name=clip_processor ! level name=clip_meter interval=100000000 ! tee name=clip_tap clip_tap. ! volume name=clip_trim ! "
        "queue max-size-time=200000000 leaky=downstream ! volume name=clip_volume mute=true ! audio_mix. "
        "clip_tap. ! queue max-size-time=200000000 leaky=downstream ! volume name=aux_clip mute=true ! aux_mix. "
        "interaudiosrc channel=lf-microphone latency-time=20000000 buffer-time=60000000 period-time=10000000 "
        "! audioconvert ! %2,format=F32LE ! lfaudioprocessor name=mic_processor ! level name=mic_meter interval=100000000 ! tee name=mic_tap mic_tap. ! volume name=mic_volume mute=true ! "
        "queue max-size-time=200000000 leaky=downstream ! volume name=mic_program ! audio_mix. "
        "mic_tap. ! queue max-size-time=200000000 leaky=downstream ! volume name=aux_mic mute=true ! aux_mix. "
        // Keep clip lanes and Preview on the studio format across live pad changes.
        "intervideosrc name=clip_video_input_0 channel=lf-clip-0-v timeout=18446744073709551615 ! %10 ! clip_video_lanes.sink_0 "
        "intervideosrc name=clip_video_input_1 channel=lf-clip-1-v timeout=18446744073709551615 ! %10 ! clip_video_lanes.sink_1 "
        "input-selector name=preview sync-streams=false ! compositor background=black start-time-selection=first ! %3 ! videoconvert ! %1 ! tee name=preview_video "
        "preview_video. ! queue max-size-buffers=2 leaky=downstream ! valve name=preview_display_gate drop=true "
        "! videoconvert ! video/x-raw,format=BGRA ! appsink name=preview_display_view sync=false async=false max-buffers=1 drop=true "
        "preview_video. ! valve name=srt_preview_gate drop=true drop-mode=forward-sticky-events "
        "! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
        "! intervideosink channel=lf-srt-preview sync=false async=false "
        "intervideosrc channel=lf-graphic timeout=18446744073709551615 ! %3 "
        "! queue max-size-buffers=6 max-size-time=200000000 max-size-bytes=0 leaky=downstream ! mix.sink_%4 "
        "appsrc name=graphic format=time is-live=true do-timestamp=true max-buffers=1 leaky-type=downstream "
        "! %3 ! intervideosink channel=lf-graphic sync=false async=false "
        // The fade-to-black layer is uniform, so only the mixer needs its full rectangle.
        "videotestsrc is-live=true pattern=black ! video/x-raw,format=I420,width=16,height=16,framerate=%7/1,pixel-aspect-ratio=1/1,colorimetry=bt709 "
        "! queue max-size-buffers=6 max-size-time=200000000 max-size-bytes=0 leaky=downstream ! mix.sink_%5 "
    ).arg(video, audio, overlayVideo, QString::number(overlayPad), QString::number(blackoutPad),
          QString::number(gst_util_uint64_scale_round(2, GST_SECOND, videoRate_)), QString::number(videoRate_),
          programConversion, clipAudioInputs).arg(LiveForgeMedia::clipVideoCaps(videoRate_));
    const int drawingPad = blackoutPad + int(sceneSlots.size());
    graph += QStringLiteral(
        "appsrc name=telestrator_image is-live=true format=time do-timestamp=true max-bytes=0 "
        "max-buffers=1 leaky-type=downstream ! imagefreeze is-live=true allow-replace=true ! %1,interlace-mode=progressive "
        "! valve name=telestrator_gate drop=true drop-mode=forward-sticky-events "
        "! queue max-size-buffers=2 max-size-time=0 max-size-bytes=0 leaky=downstream ! mix.sink_%2 "
    ).arg(telestratorVideo, QString::number(drawingPad));
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        graph += QStringLiteral(
            "interaudiosrc channel=lf-camera-audio-%1 latency-time=20000000 buffer-time=60000000 period-time=10000000 "
            "! audioconvert ! %2,format=F32LE ! lfaudioprocessor name=camera_processor_%1 ! level name=camera_audio_meter_%1 interval=100000000 "
            "! tee name=camera_audio_tap_%1 camera_audio_tap_%1. ! volume name=camera_audio_trim_%1 ! "
            "queue max-size-time=200000000 leaky=downstream "
            "! volume name=camera_audio_gate_%1 mute=true ! audio_mix. "
            "camera_audio_tap_%1. ! queue max-size-time=200000000 leaky=downstream "
            "! volume name=camera_audio_aux_%1 mute=true ! aux_mix. "
        ).arg(QString::number(slot), audio);
    }
    for (int bus = 2; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        graph += QStringLiteral("audiomixer name=aux_mix_%1 force-live=true ignore-inactive-pads=true min-upstream-latency=20000000 "
                                 "! audioconvert ! %2,format=F32LE ! lfaudioprocessor name=aux_channel_map_%1 ! queue max-size-time=250000000 leaky=downstream "
                                 "! appsink name=aux_audio_tap_%1 sync=false async=false max-buffers=25 drop=true ")
                     .arg(QString::number(bus), audio);
    }
    graph += extraAuxiliaryBranches("clip_tap", "clip_send");
    graph += extraAuxiliaryBranches("mic_tap", "mic_send");
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        graph += extraAuxiliaryBranches(QStringLiteral("camera_audio_tap_%1").arg(slot),
                                        QStringLiteral("camera_send_%1").arg(slot));
    }
    for (int index = 0; index < sceneSource; ++index) {
        const QString feed[] = {barsFeed,
                                blackFeed,
                                "input-selector name=clip_video_lanes sync-streams=false",
                                "intervideosrc channel=lf-camera-0",
                                "intervideosrc channel=lf-camera-1"};
        graph += QStringLiteral(
            "%1 ! %2 ! lfinputframing name=source_crop_%3 ! %2 ! tee name=canvas_raw_%3 canvas_raw_%3. ! queue max-size-buffers=2 leaky=downstream ! input-selector name=canvas_output_%3 sync-streams=false ! tee name=s%3 "
            "s%3. ! queue max-size-buffers=6 max-size-time=200000000 max-size-bytes=0 leaky=downstream ! videocrop name=mix_crop_%3 ! mix.sink_%3 "
            "s%3. ! queue max-size-buffers=2 leaky=downstream ! preview.sink_%3 "
        ).arg(feed[index], video, QString::number(index));
        graph += thumbnailBranch(QStringLiteral("s%1").arg(index), QString::number(index));
        for (int scene = 0; scene < int(sceneSlots.size()); ++scene) {
            for (int branch = 0; branch < sceneBranchCount; ++branch) {
                graph += QStringLiteral("s%1. ! %2.sink_%1 ")
                             .arg(QString::number(index), sceneInputName(scene, branch));
            }
        }
    }
    const bool suspendIdleSceneClocks = qEnvironmentVariableIntValue("LIVEFORGE_TEST_SUSPEND_IDLE_SCENE_CLOCKS") == 1;
    if (suspendIdleSceneClocks)
        qInfo() << "Idle scene clocks suspend when their scenes have no consumers";
    for (int scene = 0; scene < int(sceneSlots.size()); ++scene) {
        const QString mixer = QStringLiteral("scene_mixer_%1").arg(scene);
        const QString output = QStringLiteral("scene_video_%1").arg(scene);
        const auto clockGate = suspendIdleSceneClocks
            ? QStringLiteral("! valve name=scene_clock_%1 drop=true drop-mode=forward-sticky-events ").arg(scene)
            : QString{};
        for (int branch = 0; branch < sceneBranchCount; ++branch) {
            const auto selector = sceneInputName(scene, branch);
            const auto chroma = chromaAvailable_
                ? QStringLiteral("! alpha name=%1_key prefer-passthrough=true ! capsfilter name=%1_matte ").arg(selector)
                : QString{};
            graph += QStringLiteral(
                "input-selector name=%1 sync-streams=false "
                "! valve name=%1_gate drop=true drop-mode=forward-sticky-events "
                "! videocrop name=%1_crop ! videoflip name=%1_rotate %5! videobalance name=%1_color ! videoconvert ! lfcubelut name=%1_lut ! videoconvert "
                "! videoscale ! video/x-raw,width=1920,height=1080,pixel-aspect-ratio=1/1 "
                "! queue max-size-buffers=3 leaky=downstream ! %2.sink_%3 "
                "queue name=%1_nested max-size-buffers=3 max-size-bytes=0 max-size-time=0 leaky=downstream "
                "! %1.sink_%4 "
            ).arg(selector, mixer, QString::number(branch), QString::number(nestedScenePad), chroma);
        }
        // A live black clock input drives each scene from the first timestamp it receives,
        // including scenes enabled after the engine has already been running.
        graph += QStringLiteral(
            "videotestsrc is-live=true pattern=black ! video/x-raw,format=I420,width=16,height=16,framerate=%7/1 %8"
            "! queue max-size-buffers=2 max-size-time=0 max-size-bytes=0 leaky=downstream ! %1.sink_4 "
            "compositor name=%1 background=black start-time-selection=first ignore-inactive-pads=true "
            "! valve name=%3_gate drop=true drop-mode=transform-to-gap "
            "! queue max-size-buffers=2 max-size-time=0 max-size-bytes=0 leaky=downstream "
            "! videoconvert ! %2 ! lfinputframing name=%3_crop ! %2 ! tee name=canvas_raw_%6 canvas_raw_%6. ! queue max-size-buffers=2 leaky=downstream ! input-selector name=canvas_output_%6 sync-streams=false ! tee name=%3 "
            "%3. ! queue max-size-buffers=3 leaky=downstream ! videocrop name=mix_crop_%6 ! mix.sink_%4 "
            "%3. ! queue max-size-buffers=2 leaky=downstream ! preview.sink_%5 "
        ).arg(mixer, video, output, QString::number(sceneMixPad(scene)),
              QString::number(sceneSource + scene), QString::number(sceneSlots[scene]), QString::number(videoRate_), clockGate);
        graph += thumbnailBranch(output, QString::number(sceneSlots[scene]));
    }
    for (const auto &branch : {QStringLiteral("program"), QStringLiteral("preview_video")}) {
        graph += branch + QStringLiteral(
            ". ! valve name=%1_monitor_gate drop=true drop-mode=forward-sticky-events "
            "! queue max-size-buffers=2 leaky=downstream ! videoscale "
            "! video/x-raw,width=640,height=360 ! videoconvert ! video/x-raw,format=BGRA ! appsink name=%1_view sync=false async=false "
            "max-buffers=1 drop=true "
        ).arg(branch);
    }

    QString error;
    pipeline_ = parse(graph, error);
    if (!pipeline_) {
        report(tr("Media engine unavailable. %1").arg(error));
        return false;
    }
    const auto setMixerLatency = [this](const char *name, int milliseconds) {
        if (milliseconds <= 0 || milliseconds > 200)
            return;
        auto *mixer = element(pipeline_, name);
        g_object_set(mixer, "latency", GstClockTime(milliseconds) * GST_MSECOND, nullptr);
        gst_object_unref(mixer);
    };
    setMixerLatency("audio_mix", qEnvironmentVariableIntValue("LIVEFORGE_TEST_PROGRAM_AUDIO_MIX_MS"));
    // Give Aux 1 time to receive audio blocks delayed by other live sources.
    constexpr int defaultAuxMixerLatency = 20;
    bool overrideAuxMixerLatency = false;
    const int requestedAuxMixerLatency = qEnvironmentVariableIntValue("LIVEFORGE_TEST_AUX_AUDIO_MIX_MS", &overrideAuxMixerLatency);
    const int auxMixerLatency = overrideAuxMixerLatency ? requestedAuxMixerLatency : defaultAuxMixerLatency;
    setMixerLatency("aux_mix", auxMixerLatency);
    cacheBuiltInAudioProcessors();
    auto *bus = gst_element_get_bus(pipeline_);
    // The studio polls this bus for latency changes, errors and meter readings.
    // A project reload can post thousands of child state changes before that poll.
    gst_bus_set_sync_handler(bus, +[](GstBus *bus, GstMessage *message, gpointer data) {
        if (GST_MESSAGE_TYPE(message) != GST_MESSAGE_STATE_CHANGED) {
#if defined(Q_OS_WIN)
            return prioritizeAudioTransport(bus, message, data);
#else
            Q_UNUSED(bus);
            Q_UNUSED(data);
            return GST_BUS_PASS;
#endif
        }
        gst_message_unref(message);
        return GST_BUS_DROP;
    }, nullptr, nullptr);
    gst_object_unref(bus);
    monitorFeedsActive_ = false;
    programMixerQosDrops_ = 0;
    observedProgramCrop_.clear();
    programCropQosDrops_ = 0;
    observedProgramCanvas_.clear();
    productionStageFrames_.clear();
    programCanvasQosDrops_ = 0;
    programCanvasConvertQosDrops_ = 0;

    for (int slot = 0; slot < sceneSource; ++slot) {
        // Each feed already emits fixed studio caps. Editing a downstream
        // scene must not renegotiate the shared source across all consumers.
        auto *tee = element(pipeline_, (QByteArray("s") + QByteArray::number(slot)).constData());
        auto *pad = gst_element_get_static_pad(tee, "sink");
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_UPSTREAM,
                          +[](GstPad *pad, GstPadProbeInfo *info, gpointer) {
            return GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_RECONFIGURE
                && gst_pad_has_current_caps(pad) ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
        }, nullptr, nullptr);
        gst_object_unref(pad);
        gst_object_unref(tee);
    }
    for (const auto *name : {"clip_video_input_0", "clip_video_input_1"}) {
        auto *source = element(pipeline_, name);
        auto *pad = gst_element_get_static_pad(source, "src");
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, keepInterVideoTimestampsCurrent,
                          new InterVideoTiming{&clipClockCorrection_, GstClockTime(GST_SECOND) / videoRate_},
                          [](gpointer state) { delete static_cast<InterVideoTiming *>(state); });
        gst_object_unref(pad);
        gst_object_unref(source);
    }
    if (qEnvironmentVariableIntValue("LIVEFORGE_TRACE_CLIP_ISO_VIDEO") == 1) {
        const QPointF center(.5, .5);
        watchVideoMarker(pipeline_, "clip_video_input_0", "src", "ISO", "clip-bridge", center);
        watchVideoMarker(pipeline_, "mix", "sink_2", "ISO", "program-input", center);
        watchVideoMarker(pipeline_, "program_video_tap", "sink", "ISO", "program-tap", center);
    }
    if (chromaAvailable_) {
        struct LayerKeyProbe {
            Studio *studio;
            std::atomic_uint *key;
            int route;
        };
        for (int scene = 0; scene < int(sceneSlots.size()); ++scene) {
            for (int branch = 0; branch < sceneBranchCount; ++branch) {
                auto &key = layerKeyEffects_[scene][branch];
                key.store(0, std::memory_order_relaxed);
                const auto name = sceneInputName(scene, branch).toLatin1() + "_matte";
                auto *filter = element(pipeline_, name.constData());
                auto *pad = gst_element_get_static_pad(filter, "src");
                gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *pad, GstPadProbeInfo *info, gpointer data) {
                    const auto &layer = *static_cast<const LayerKeyProbe *>(data);
                    const auto result = applyLayerKeyEffect(pad, info, layer.key);
                    if (result == GST_PAD_PROBE_OK)
                        layer.studio->captureLayerMatte(pad, GST_PAD_PROBE_INFO_BUFFER(info), layer.route);
                    return result;
                }, new LayerKeyProbe{this, &key, scene * sceneBranchCount + branch},
                   +[](gpointer data) { delete static_cast<LayerKeyProbe *>(data); });
                gst_object_unref(pad);
                gst_object_unref(filter);
            }
        }
    }
    selectClipLane(0);
    relay_.attach(pipeline_);
    auto *graphic = element(pipeline_, "graphic");
    auto *graphicCaps = gst_caps_from_string(overlayVideo.toLatin1().constData());
    gst_app_src_set_caps(GST_APP_SRC(graphic), graphicCaps);
    gst_caps_unref(graphicCaps);
    gst_object_unref(graphic);
    auto *drawing = element(pipeline_, "telestrator_image");
    auto *drawingCaps = gst_caps_from_string(LiveForgeMedia::alphaVideoCaps(0, telestratorSize.width(), telestratorSize.height()).toLatin1().constData());
    gst_caps_set_simple(drawingCaps, "interlace-mode", G_TYPE_STRING, "progressive", nullptr);
    gst_app_src_set_caps(GST_APP_SRC(drawing), drawingCaps);
    gst_caps_unref(drawingCaps);
    gst_object_unref(drawing);
    auto *compositor = element(pipeline_, "mix");
    const int programWorkers = qEnvironmentVariableIntValue("LIVEFORGE_TEST_PROGRAM_BLEND_THREADS");
    if (programWorkers > 0 && programWorkers <= 64
        && g_object_class_find_property(G_OBJECT_GET_CLASS(compositor), "max-threads")) {
        g_object_set(compositor, "max-threads", guint(programWorkers), nullptr);
        qInfo() << "Program compositor workers:" << programWorkers;
    }
    const auto drawingPadName = QByteArray("sink_") + QByteArray::number(drawingPad);
    auto *drawingSink = gst_element_get_static_pad(compositor, drawingPadName.constData());
    g_object_set(drawingSink, "width", frameWidth, "height", frameHeight, "zorder", 140u, "alpha", 0.0, nullptr);
    gst_object_unref(drawingSink);
    for (guint slot = 0; slot <= blackoutPad; ++slot) {
        const auto name = QByteArray("sink_") + QByteArray::number(slot);
        auto *pad = gst_element_get_static_pad(compositor, name.constData());
        g_object_set(pad, "zorder", slot, nullptr);
        gst_object_unref(pad);
    }
    for (const auto [index, zorder] : {std::pair{overlayPad, 100u}, std::pair{blackoutPad, 200u}}) {
        const auto name = QByteArray("sink_") + QByteArray::number(index);
        auto *pad = gst_element_get_static_pad(compositor, name.constData());
        g_object_set(pad, "zorder", zorder, "alpha", 0.0, nullptr);
        gst_object_unref(pad);
    }
    const auto blackoutPadName = QByteArray("sink_") + QByteArray::number(blackoutPad);
    auto *blackoutSink = gst_element_get_static_pad(compositor, blackoutPadName.constData());
    g_object_set(blackoutSink, "width", frameWidth, "height", frameHeight, nullptr);
    gst_object_unref(blackoutSink);
    for (int index = 1; index < int(sceneSlots.size()); ++index) {
        const auto name = QByteArray("sink_") + QByteArray::number(sceneMixPad(index));
        auto *pad = gst_element_get_static_pad(compositor, name.constData());
        g_object_set(pad, "zorder", guint(sceneSlots[index]), "alpha", 0.0, nullptr);
        gst_object_unref(pad);
    }
    gst_object_unref(compositor);
    for (int index = 0; index < int(sceneSlots.size()); ++index) {
        const auto name = QByteArray("scene_mixer_") + QByteArray::number(index);
        auto *sceneMixer = element(pipeline_, name.constData());
        setPadAlpha(sceneMixer, sceneBranchCount, 0);
        gst_object_unref(sceneMixer);
        applyScene(index);
    }
    updateMix(1);
    select(preview_);
    // Force-live mixers can run during preroll. Give them the same clock epoch
    // before activation so they cannot advance on a zero base time.
    auto *clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(pipeline_), clock);
    gst_element_set_start_time(pipeline_, GST_CLOCK_TIME_NONE);
    gst_element_set_base_time(pipeline_, gst_clock_get_time(clock));
    recordingClockUtc_ = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    recordingClockId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    gst_object_unref(clock);
    if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        report(tr("Media engine could not start."));
        return false;
    }
    timer_.start();
    rundownTimer_.start();
    return true;
}

void Studio::observeProgramFrames()
{
    if (!pipeline_)
        return;
    auto *tee = element(pipeline_, "program");
    auto *pad = gst_element_get_static_pad(tee, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *, gpointer data) {
        static_cast<std::atomic<quint64> *>(data)->fetch_add(1, std::memory_order_relaxed);
        return GST_PAD_PROBE_OK;
    }, &mixedProgramFrames_, nullptr);
    gst_object_unref(pad);
    gst_object_unref(tee);
}

void Studio::observeProductionFlash(int sourceSlot, int canvasSlot, double tileScale)
{
    const auto *input = mediaInput(sourceSlot);
    if (!input || !input->decoder || !input->bin)
        return;
    productionStageFrames_.clear();
    const auto watch = [this](GstElement *bin, const char *name, const char *pad, const char *stage, QPointF position) {
        if (auto count = watchVideoMarker(bin, name, pad, "Production", stage, position, true))
            productionStageFrames_.insert(QString::fromLatin1(stage), std::move(count));
    };
    // Both sync fixtures put the white marker inside the first canvas tile.
    const QPointF sourceMarker(.0875, .12);
    const QPointF composedMarker = sourceMarker * tileScale;
    watch(input->decoder, "picture", "sink", "decoder", sourceMarker);
    watch(input->bin, "image", "sink", "input", sourceMarker);
    const auto canvasName = QByteArray("canvas_mix_") + QByteArray::number(canvasSlot);
    if (auto *canvas = element(pipeline_, canvasName.constData())) {
        observedProgramCanvas_ = canvasName;
        if (auto *convert = element(canvas, "canvas_convert")) {
            gboolean qos = FALSE;
            g_object_get(convert, "qos", &qos, nullptr);
            qInfo() << "Production canvas conversion QoS enabled" << (qos != FALSE);
            gst_object_unref(convert);
        }
        watch(canvas, "mixer", "sink_1", "canvas-layer", sourceMarker);
        watch(canvas, "mixer", "src", "canvas-mix-output", composedMarker);
        watch(canvas, "canvas_end", "src", "canvas", composedMarker);
        gst_object_unref(canvas);
    }
    const auto programPad = QByteArray("sink_") + QByteArray::number(canvasSlot);
    observedProgramCrop_ = QByteArray("mix_crop_") + QByteArray::number(canvasSlot);
    if (auto *crop = element(pipeline_, observedProgramCrop_.constData())) {
        if (qEnvironmentVariableIntValue("LIVEFORGE_TEST_PROGRAM_CROP_QOS_OFF") == 1)
            g_object_set(crop, "qos", FALSE, nullptr);
        gboolean qos = FALSE;
        g_object_get(crop, "qos", &qos, nullptr);
        qInfo() << "Production crop QoS enabled" << (qos != FALSE);
        gst_object_unref(crop);
    }
    watch(pipeline_, observedProgramCrop_.constData(), "sink", "program-queue-output", composedMarker);
    watch(pipeline_, observedProgramCrop_.constData(), "src", "program-crop-output", composedMarker);
    watch(pipeline_, "mix", programPad.constData(), "program-input", composedMarker);
    watch(pipeline_, "mix", "src", "program-mix-output", composedMarker);
    watch(pipeline_, "program", "sink", "program", composedMarker);
}

void Studio::dumpProductionGraphs() const
{
    if (!pipeline_ || !qEnvironmentVariableIsSet("GST_DEBUG_DUMP_DOT_DIR"))
        return;
    GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(pipeline_), GST_DEBUG_GRAPH_SHOW_MEDIA_TYPE, "production-studio");
    for (const auto &input : mediaInputs_) {
        if (!input->decoder || !GST_IS_BIN(input->decoder))
            continue;
        const auto file = QByteArray("production-input-") + QByteArray::number(input->slot);
        GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(input->decoder), GST_DEBUG_GRAPH_SHOW_MEDIA_TYPE, file.constData());
    }
}

QVariantMap Studio::programFrameStats() const
{
    if (!pipeline_)
        return {};
    auto *tap = element(pipeline_, "program_video_tap");
    auto *stats = gst_base_sink_get_stats(GST_BASE_SINK(tap));
    guint64 rendered = 0, dropped = 0;
    gst_structure_get_uint64(stats, "rendered", &rendered);
    gst_structure_get_uint64(stats, "dropped", &dropped);
    gst_structure_free(stats);
    gst_object_unref(tap);
    QVariantMap counters{{"mixed", qulonglong(mixedProgramFrames_.load(std::memory_order_relaxed))},
            {"mix_qos_dropped", qulonglong(programMixerQosDrops_)},
            {"crop_qos_dropped", qulonglong(programCropQosDrops_)},
            {"canvas_qos_dropped", qulonglong(programCanvasQosDrops_)},
            {"canvas_convert_qos_dropped", qulonglong(programCanvasConvertQosDrops_)},
            {"tap_rendered", qulonglong(rendered)}, {"tap_dropped", qulonglong(dropped)}};
    for (auto it = productionStageFrames_.cbegin(); it != productionStageFrames_.cend(); ++it)
        counters.insert(it.key(), qulonglong(it.value()->load(std::memory_order_relaxed)));
    return counters;
}

void Studio::report(const QString &notice)
{
    notice_ = notice;
    emit statusChanged();
}

void Studio::select(int index)
{
    if (!pipeline_ || index < 0)
        return;
    if (const auto *input = mediaInput(index); input && input->audioOnly && input->bin) {
        previewAudio_ = index;
        emit selectionChanged();
        return;
    }
    previewAudio_ = -1;
    const int scene = sceneIndex(index);
    if (scene >= 0 && scenes_[scene].id.isEmpty())
        return;
    if (index != preview_)
        endSceneEdit();
    if (index >= sourceCount && scene < 0) {
        auto *input = mediaInput(index);
        if (!input || !input->bin || input->audioOnly)
            return;
        setFullVideoEnabled(*input, true);
        const auto &link = input->links[1];
        g_object_set(link.target, "active-pad", link.pad, nullptr);
    } else {
        auto *selector = element(pipeline_, "preview");
        auto name = QByteArray("sink_") + QByteArray::number(scene < 0 ? index : sceneSource + scene);
        auto *pad = gst_element_get_static_pad(selector, name.constData());
        g_object_set(selector, "active-pad", pad, nullptr);
        gst_object_unref(pad);
        gst_object_unref(selector);
    }
    // Only the selected alpha input needs to convert to Preview's common format.
    const auto setPreviewConversion = [this](int slot, bool enabled) {
        const auto *input = mediaInput(slot);
        if (!input || !input->bin || !input->hasAlpha())
            return;
        auto *gate = element(input->bin, "preview_convert_gate");
        g_object_set(gate, "drop", !enabled, nullptr);
        gst_object_unref(gate);
    };
    if (preview_ != index)
        setPreviewConversion(preview_, false);
    setPreviewConversion(index, true);
    preview_ = index;
    updateSceneActivity();
    emit selectionChanged();
}

void Studio::take(int milliseconds)
{
    if (pipeline_ && previewAudio_ >= 0 && !playlistRunning_ && !transitioning()) {
        const int audio = previewAudio_;
        previewAudio_ = -1;
        restartInput(audio);
        emit selectionChanged();
        return;
    }
    if (!pipeline_ || playlistRunning_ || preview_ == program_ || transitioning())
        return;
    beginTake(preview_, milliseconds, transitionStyle_);
}

bool Studio::beginTake(int target, int milliseconds, const QString &style)
{
    const bool useStinger = milliseconds > 0 && style == "stinger";
    if (useStinger && (!stingerAsset_ || !stingerBin_)) {
        report(tr("Prepare a stinger before using this transition."));
        return false;
    }
    endSceneEdit();
    fadeTarget_ = target;
    activeTransitionStyle_ = style;
    if (useStinger)
        return startStinger();
    cueProgramInputs(fadeTarget_);
    if (milliseconds <= 0) {
        finishTake();
        return true;
    }
    mergeActive_ = style == "merge" && sceneIndex(program_) >= 0 && sceneIndex(fadeTarget_) >= 0
        && !usesSource(program_, fadeTarget_) && !usesSource(fadeTarget_, program_);
    mergeSingleScene_ = false;
    if (mergeActive_) {
        const auto &from = scenes_[sceneIndex(program_)];
        const auto &to = scenes_[sceneIndex(fadeTarget_)];
        // A duplicate with only geometry/opacity edits can animate in Program
        // without superimposing two independently scheduled compositor feeds.
        mergeSingleScene_ = from.layerIds == to.layerIds && from.transforms == to.transforms
            && from.colors == to.colors && from.chroma == to.chroma;
        for (int branch = 0; mergeSingleScene_ && branch < sceneBranchCount; ++branch) {
            const auto current = from.layerAt(branch);
            const auto next = to.layerAt(branch);
            mergeSingleScene_ = current.source == next.source && current.visible == next.visible
                && (current.opacity > 0) == (next.opacity > 0);
        }
    }
    fadeDuration_ = std::clamp(milliseconds, 100, 3000);
    fade_.start();
    updateMix(0);
    emit selectionChanged();
    return true;
}

void Studio::moveTBar(double position)
{
    if (previewAudio_ >= 0) {
        if (position >= 1)
            take();
        return;
    }
    if (!pipeline_ || playlistRunning_ || fade_.isValid())
        return;
    if (position <= 0) {
        if (!manualFade_)
            return;
        manualFade_ = false;
        updateMix(0);
        emit selectionChanged();
        return;
    }
    if (!manualFade_) {
        if (preview_ == program_)
            return;
        endSceneEdit();
        fadeTarget_ = preview_;
        cueProgramInputs(fadeTarget_);
        manualFade_ = true;
        emit selectionChanged();
    }
    if (position >= 1)
        finishTake();
    else
        updateMix(position);
}

void Studio::setTransitionStyle(const QString &style)
{
    if (transitioning() || !QStringList{"fade", "merge", "stinger", "slide", "zoom", "fly", "wipe"}.contains(style)) return;
    transitionStyle_ = style;
    emit statusChanged();
}

void Studio::setTransitionDirection(const QString &direction)
{
    if (transitioning() || !QStringList{"left", "right", "up", "down"}.contains(direction)) return;
    transitionDirection_ = direction;
    emit statusChanged();
}

void Studio::configureTransitions(int milliseconds, bool fadeProgramAudio)
{
    if (fadeProgramAudio != blackoutAudio_ && (blackedOut_ || blackoutFade_.isValid())) {
        report(tr("Restore Program before changing its fade-to-black audio policy."));
        return;
    }
    configuredFadeMilliseconds_ = std::clamp(milliseconds, 100, 3000);
    blackoutAudio_ = fadeProgramAudio;
    emit statusChanged();
}

void Studio::setProgramAudioDelay(int milliseconds)
{
    if (record_.pipeline || backupRecord_.pipeline || activeSrtDestinations() || deckLinkOutput_ || ndiOutput_
        || std::any_of(isolated_.cbegin(), isolated_.cend(), [](const auto &output) {
            return output.pipeline && (output.additionalAudioBuses & 1);
        })
        || std::any_of(streams_.cbegin(), streams_.cend(), [](const auto &stream) { return stream.output.pipeline; }))
        return;
    const int delay = std::clamp(milliseconds, 0, 500);
    if (programAudioDelayMs_ == delay)
        return;
    programAudioDelayMs_ = delay;
    emit statusChanged();
}

void Studio::toggleBlackout()
{
    if (!pipeline_)
        return;
    blackedOut_ = !blackedOut_;
    blackoutStart_ = blackoutAmount_;
    blackoutFade_.start();
    emit blackoutChanged(blackedOut_);
    emit statusChanged();
}

void Studio::finishTake()
{
    const bool transition = transitioning();
    activeTransitionStyle_.clear();
    if (stingerPlaying_) {
        stingerPlaying_ = false;
        if (stingerVideoPad_) g_object_set(stingerVideoPad_, "alpha", 0.0, nullptr);
    }
    endSceneEdit();
    const int previousProgram = program_;
    program_ = fadeTarget_;
    fade_.invalidate();
    manualFade_ = false;
    if (mergeActive_) {
        mergeActive_ = false;
        mergeSingleScene_ = false;
        if (sceneIndex(previousProgram) >= 0) applyScene(sceneIndex(previousProgram));
        if (sceneIndex(program_) >= 0) applyScene(sceneIndex(program_));
    }
    updateMix(1);
    select(previousProgram);
    if (program_ != previousProgram)
        emit programTakeCompleted(transition);
}

void Studio::updateMix(double amount)
{
    mixAmount_ = amount;
    if (mergeActive_ && transitioning())
        applyMergeGeometry();
    updateSceneActivity();
    auto *compositor = element(pipeline_, "mix");
    const auto updatePad = [&](int index, int padIndex) {
        auto *pad = gst_element_get_static_pad(compositor, (QByteArray("sink_") + QByteArray::number(padIndex)).constData());
        updateTransitionPad(pad, index, amount);
        if (pad) gst_object_unref(pad);
    };
    for (int slot = 0; slot < sceneSource; ++slot)
        updatePad(slot, slot);
    for (const int scene : sceneOrder_)
        updatePad(sceneSlots[scene], sceneMixPad(scene));
    gst_object_unref(compositor);
    auto *volume = element(pipeline_, "clip_volume");
    const auto clipGain = audioFollowGain(clipSource, clipAudio_.follow, amount);
    g_object_set(volume, "mute", !clip_ || !clipAudio_.program || clipGain == 0, "volume", clipGain, nullptr);
    gst_object_unref(volume);
    for (int slot = 0; slot < int(camera_.size()); ++slot)
        updateCameraAudio(slot);
    updateMediaMix(amount);
}

void Studio::applyMergeGeometry()
{
    applyScene(sceneIndex(program_), true);
    applyScene(sceneIndex(fadeTarget_), true);
}

void Studio::updateTransitionPad(GstPad *pad, int source, double amount)
{
    if (!pad) return;
    double alpha = source == program_ ? 1 : 0;
    int x = 0, y = 0, width = -1, height = -1;
    int left = 0, right = 0, top = 0, bottom = 0;
    guint order = guint(source);
    const auto &style = activeTransitionStyle_;
    const bool motion = fade_.isValid() && !stingerPlaying_
        && (style == "slide" || style == "zoom" || style == "fly" || style == "wipe");
    if (motion) {
        width = frameWidth; height = frameHeight;
        const double eased = amount * amount * (3 - 2 * amount);
        alpha = source == program_ || source == fadeTarget_ ? 1 : 0;
        order = source == fadeTarget_ ? 90u : 0u;
        if (source == fadeTarget_) {
            if (style == "zoom" || style == "fly") {
                width = std::max(2, int(frameWidth * eased) & ~1);
                height = std::max(2, int(frameHeight * eased) & ~1);
                x = (frameWidth - width) / 2; y = (frameHeight - height) / 2;
                alpha = eased;
            }
            if (style == "slide" || style == "fly") {
                if (transitionDirection_ == "left") x += int(frameWidth * (1 - eased));
                if (transitionDirection_ == "right") x -= int(frameWidth * (1 - eased));
                if (transitionDirection_ == "up") y += int(frameHeight * (1 - eased));
                if (transitionDirection_ == "down") y -= int(frameHeight * (1 - eased));
            }
            if (style == "wipe") {
                const int horizontal = std::min(frameWidth - 2, int(frameWidth * (1 - eased)) & ~1);
                const int vertical = std::min(frameHeight - 2, int(frameHeight * (1 - eased)) & ~1);
                if (transitionDirection_ == "left") x = left = horizontal;
                if (transitionDirection_ == "right") right = horizontal;
                if (transitionDirection_ == "up") y = top = vertical;
                if (transitionDirection_ == "down") bottom = vertical;
                width = frameWidth - left - right; height = frameHeight - top - bottom;
                alpha = amount > 0 ? 1 : 0;
            }
        }
    } else if (transitioning() && !mergeSingleScene_) {
        if (source == program_ && program_ > fadeTarget_) alpha = 1 - amount;
        if (source == fadeTarget_) alpha = fadeTarget_ > program_ ? amount : 1;
    }
    g_object_set(pad, "alpha", alpha, nullptr);
    int previousX, previousY, previousWidth, previousHeight;
    guint previousOrder;
    g_object_get(pad, "xpos", &previousX, "ypos", &previousY, "width", &previousWidth,
                 "height", &previousHeight, "zorder", &previousOrder, nullptr);
    // Geometry setters trigger allocation/caps work. Ordinary mixing and
    // freshly attached sources must retain their native size without repeatedly
    // renegotiating branches that share the same input tee.
    if (previousX != x || previousY != y || previousWidth != width || previousHeight != height)
        g_object_set(pad, "xpos", x, "ypos", y, "width", width, "height", height, nullptr);
    if (previousOrder != order) g_object_set(pad, "zorder", order, nullptr);
    auto *crop = element(mediaInput(source) ? mediaInput(source)->bin : pipeline_, (QByteArray("mix_crop_") + QByteArray::number(source)).constData());
    if (crop) {
        int oldLeft, oldRight, oldTop, oldBottom;
        g_object_get(crop, "left", &oldLeft, "right", &oldRight, "top", &oldTop, "bottom", &oldBottom, nullptr);
        if (oldLeft != left || oldRight != right || oldTop != top || oldBottom != bottom)
            g_object_set(crop, "left", left, "right", right, "top", top, "bottom", bottom, nullptr);
        gst_object_unref(crop);
    }
}

double Studio::audioFollowGain(int slot, bool follow, double amount) const
{
    if (!follow)
        return 1.0;
    // A source contributes once even when it appears in Program and several overlays.
    if (std::any_of(overlays_.cbegin(), overlays_.cend(), [this, slot](const auto &channel) {
        return channel.live && usesSource(channel.live->cue.source, slot);
    })) return 1.0;
    const double current = usesSource(program_, slot) ? 1.0 : 0.0;
    if (!transitioning())
        return current;
    const double target = usesSource(fadeTarget_, slot) ? 1.0 : 0.0;
    return current + (target - current) * amount;
}

int Studio::sceneIndex(int slot)
{
    const auto found = std::find(sceneSlots.begin(), sceneSlots.end(), slot);
    return found == sceneSlots.end() ? -1 : int(found - sceneSlots.begin());
}

Studio::SceneEntry Studio::defaultScene(int index)
{
    SceneEntry entry;
    entry.id = index == 0 ? QStringLiteral("9471accb-e88a-41d7-986e-f5da14d00674")
                          : QStringLiteral("099dc10d-1762-49db-9ea0-cf9f7ddfdafc");
    entry.name = index == 0 ? tr("Scene A") : tr("Scene B");
    return entry;
}

QStringList Studio::builtInInputNames() const
{
    QStringList names{tr("Color bars"), tr("Black"), tr("Clip"), tr("Camera A"), tr("Camera B")};
    for (int slot = 0; slot < names.size(); ++slot) {
        if (!builtInInputNames_[slot].isEmpty())
            names[slot] = builtInInputNames_[slot];
    }
    return names;
}

void Studio::renameBuiltInInput(int slot, const QString &name)
{
    const auto label = name.trimmed();
    if (slot < clipSource || slot >= int(builtInInputNames_.size()) || label.size() > 80
        || builtInInputNames_[slot] == label)
        return;
    builtInInputNames_[slot] = label;
    emit builtInInputNamesChanged();
}

void Studio::setMultiviewSources(const QStringList &sources)
{
    const qsizetype limit = qsizetype(builtInInputNames_.size() + sceneSlots.size()) + maxLoadedMedia;
    const auto validKey = [this](const QString &key) {
        if (key.startsWith("builtin:")) {
            bool valid = false;
            const int slot = key.sliced(8).toInt(&valid);
            return valid && slot >= 0 && slot < int(builtInInputNames_.size())
                && key == QStringLiteral("builtin:%1").arg(slot);
        }
        return key.isEmpty() || !QUuid(key).isNull();
    };
    if (sources.size() > limit || !std::all_of(sources.begin(), sources.end(), validKey)
        || sources == multiviewSources_)
        return;
    multiviewSources_ = sources;
    emit multiviewSourcesChanged();
}

QVariantList Studio::sceneCatalog() const
{
    QVariantList catalog;
    for (const int index : sceneOrder_) {
        const auto &entry = scenes_[index];
        catalog.append(QVariantMap{{"id", entry.id}, {"name", entry.name}, {"slot", sceneSlots[index]},
                                   {"index", index}, {"isScene", true}});
    }
    return catalog;
}

QVariantList Studio::nestedSceneSources() const
{
    QVariantList sources;
    for (const int index : sceneOrder_) {
        if (!sceneContainsSource(sceneSlots[index], sceneEditorSlot(), false))
            sources.append(QVariantMap{{"slot", sceneSlots[index]},
                                       {"name", tr("Scene · %1").arg(scenes_[index].name)}});
    }
    return sources;
}

int Studio::createScene(int copySlot)
{
    if (!pipeline_)
        return -1;
    const int original = sceneIndex(copySlot);
    if (copySlot != -1 && (original < 0 || scenes_[original].id.isEmpty()))
        return -1;
    const auto available = std::find_if(scenes_.begin(), scenes_.end(), [](const SceneEntry &entry) {
        return entry.id.isEmpty();
    });
    if (available == scenes_.end()) {
        report(tr("This project has reached its scene limit."));
        return -1;
    }
    const int index = int(available - scenes_.begin());
    if (original >= 0) {
        *available = scenes_[original];
        const auto suffix = tr(" copy");
        available->name = available->name.left(sceneNameLimit - suffix.size()) + suffix;
    } else {
        available->name = tr("Scene %1").arg(index + 1);
        available->composition.background = 1;
    }
    available->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    available->active = false;
    if (!applyScene(index)) {
        *available = {};
        applyScene(index);
        report(tr("The duplicated scene could not connect its nested layers."));
        return -1;
    }
    sceneOrder_.append(index);
    emit sceneCatalogChanged();
    editScene(index);
    return sceneSlots[index];
}

void Studio::renameScene(int slot, const QString &name)
{
    const int index = sceneIndex(slot);
    const auto title = name.trimmed();
    if (index < 0 || scenes_[index].id.isEmpty() || title.isEmpty() || title.size() > sceneNameLimit)
        return;
    scenes_[index].name = title;
    emit sceneCatalogChanged();
    emit sceneChanged();
}

void Studio::moveScene(int slot, int steps)
{
    const auto row = sceneOrder_.indexOf(sceneIndex(slot));
    if (row < 0 || (steps != -1 && steps != 1) || row + steps < 0 || row + steps >= sceneOrder_.size())
        return;
    sceneOrder_.move(row, row + steps);
    emit sceneCatalogChanged();
    emit sceneChanged();
}

void Studio::removeScene(int slot)
{
    const int index = sceneIndex(slot);
    if (index < 0 || scenes_[index].id.isEmpty() || !pipeline_)
        return;
    if (routedVideoUses(slot)) {
        report(tr("Stop the output using this scene before removing it."));
        return;
    }
    if (sourceOnAir(slot) || transitioning()) {
        report(tr("Take the scene off Program before removing it."));
        return;
    }
    if (overlayReferences(slot) || canvasReferences(slot) || std::any_of(scenes_.begin(), scenes_.end(), [slot](const auto &scene) { return scene.references(slot); })) {
        report(tr("Remove this scene from the layers that reference it before deleting it."));
        return;
    }
    if (preview_ == slot)
        select(blackSource);
    discardSceneHistoryForSource(slot);
    resetInputCanvas(slot);
    overlayPreferences_.remove(scenes_[index].id);
    scenes_[index] = {};
    sceneHistory_[index] = {};
    sceneOrder_.removeOne(index);
    applyScene(index);
    if (sceneEditorIndex_ == index)
        sceneEditorIndex_ = sceneOrder_.isEmpty() ? 0 : sceneOrder_.front();
    emit sceneCatalogChanged();
    emit sceneChanged();
}

QString Studio::sceneInputName(int scene, int branch)
{
    return QStringLiteral("scene_%1_input_%2").arg(scene).arg(branch);
}

QVariantMap Studio::sceneValues(const Scene &scene)
{
    return {{"background", scene.background}, {"inset", scene.inset},
            {"size", scene.size}, {"horizontal", scene.horizontal},
            {"vertical", scene.vertical}, {"opacity", scene.opacity}};
}

QVariantMap Studio::scene() const
{
    return sceneValues(scenes_[sceneEditorIndex_].composition);
}

bool Studio::SceneLayout::references(int source) const
{
    return composition.background == source || composition.inset == source
        || std::any_of(layers.begin(), layers.end(), [source](const auto &layer) { return layer.source == source; });
}

Studio::Layer Studio::SceneLayout::layerAt(int branch) const
{
    if (branch == 0)
        return {composition.background, 100, 0, 0, 100, true};
    if (branch == 1)
        return {composition.inset, composition.size, composition.horizontal, composition.vertical,
                composition.opacity, true};
    return layers[branch - 2];
}

bool Studio::usesSource(int input, int source) const
{
    return sceneContainsSource(input, source, true);
}

bool Studio::sceneContainsSource(int input, int source, bool visibleOnly) const
{
    QSet<int> visited;
    const auto search = [&](const auto &visit, int slot) -> bool {
        if (slot == source) return true;
        if (visited.contains(slot)) return false;
        visited.insert(slot);
        const auto canvas = inputCanvases_.value(QString::number(slot)).toList();
        for (int i = 1; i < canvas.size(); ++i) {
            const auto layer = canvas[i].toMap();
            if ((!visibleOnly || (layer.value("visible", true).toBool() && layer.value("opacity", 100).toDouble() > 0))
                && visit(visit, layer.value("source").toInt())) return true;
        }
        const int index = sceneIndex(slot);
        if (index >= 0 && !scenes_[index].id.isEmpty()) {
            for (int branch = 0; branch < sceneBranchCount; ++branch) {
                const auto layer = scenes_[index].layerAt(branch);
                if (layer.source >= 0 && (!visibleOnly || (layer.visible && layer.opacity > 0)) && visit(visit, layer.source)) return true;
            }
        }
        return false;
    };
    return search(search, input);
}

bool Studio::validSceneGraph(const SceneEntries &scenes)
{
    enum class Visit { Pending, Active, Done };
    std::array<Visit, sceneSlots.size()> marks{};
    const auto check = [&](const auto &visit, int index) -> bool {
        if (scenes[index].id.isEmpty() || marks[index] == Visit::Active)
            return false;
        if (marks[index] == Visit::Done)
            return true;
        marks[index] = Visit::Active;
        for (int branch = 0; branch < sceneBranchCount; ++branch) {
            const int child = sceneIndex(scenes[index].layerAt(branch).source);
            if (child >= 0 && !visit(visit, child))
                return false;
        }
        marks[index] = Visit::Done;
        return true;
    };
    for (int index = 0; index < int(scenes.size()); ++index) {
        if (!scenes[index].id.isEmpty() && !check(check, index))
            return false;
    }
    return true;
}

bool Studio::sceneSourceAvailable(int slot) const
{
    const int index = sceneIndex(slot);
    if (index >= 0)
        return !scenes_[index].id.isEmpty();
    const auto *input = mediaInput(slot);
    return (slot >= 0 && slot < sceneSource) || (input && input->bin);
}

bool Studio::sourceOnAir(int source, bool includePreparingOverlays) const
{
    return usesSource(program_, source) || (transitioning() && usesSource(fadeTarget_, source))
        || overlayInputLive(source, includePreparingOverlays);
}

QVariantMap Studio::videoTally() const
{
    QVariantMap tally;
    const auto append = [this, &tally](int slot) {
        const bool program = sourceOnAir(slot, false);
        const bool preview = usesSource(preview_, slot);
        if (program || preview)
            tally.insert(QString::number(slot), QVariantMap{{"program", program}, {"preview", preview}});
    };
    for (int slot = 0; slot < sceneSource; ++slot)
        append(slot);
    for (int index : sceneOrder_)
        append(sceneSlots[index]);
    for (const auto &input : mediaInputs_) {
        if (input->bin && !input->audioOnly)
            append(input->slot);
    }
    return tally;
}

void Studio::updateNdiTally()
{
#if defined(LIVEFORGE_NDI_TALLY)
    NdiTally::Sources sources;
    for (const auto &input : mediaInputs_) {
        if (!input->bin || !input->network || input->audioOnly)
            continue;
        const auto url = mediaUrl(*input);
        if (url.scheme() != "ndi")
            continue;
        const bool program = sourceOnAir(input->slot, false);
        const bool preview = usesSource(preview_, input->slot);
        if (!program && !preview)
            continue;
        auto &state = sources[{QUrlQuery(url).queryItemValue(QStringLiteral("name"), QUrl::FullyDecoded),
                               url.authority(QUrl::FullyEncoded)}];
        state.program |= program;
        state.preview |= preview;
    }
    ndiTally_.update(std::move(sources));
#endif
}

bool Studio::sceneEditable() const
{
    return canEditScene(sceneSlots[sceneEditorIndex_]);
}

bool Studio::canEditScene(int slot) const
{
    const int index = sceneIndex(slot);
    return pipeline_ && index >= 0 && !scenes_[index].id.isEmpty() && !sourceOnAir(slot) && !transitioning();
}

void Studio::editScene(int index)
{
    if (index < 0 || index >= int(scenes_.size()) || scenes_[index].id.isEmpty())
        return;
    endSceneEdit();
    sceneEditorIndex_ = index;
    select(sceneSlots[index]);
    emit sceneChanged();
}

void Studio::configureScene(int background, int inset, int size, int horizontal, int vertical, int opacity)
{
    if (!sceneEditable()) {
        report(tr("Take the scene off Program before editing it."));
        return;
    }
    if (!sceneSourceAvailable(background) || (inset != -1 && !sceneSourceAvailable(inset)))
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    layout.composition = {background, inset, std::clamp(size, 10, 65),
              std::clamp(horizontal, 0, 100), std::clamp(vertical, 0, 100),
              std::clamp(opacity, 0, 100)};
    applySceneEdit(layout);
}

bool Studio::applyScenePreset(int slot, int preset, int first, int second, int third)
{
    if (slot != sceneEditorSlot() || slot != preview_ || !sceneEditable()
        || !sceneSourceAvailable(first) || !sceneSourceAvailable(second))
        return false;

    SceneLayout layout;
    switch (preset) {
    case 0:
    case 1:
        layout.composition = {first, second, 32, preset == 0 ? 94 : 6, 92, 100};
        break;
    case 2:
        layout.composition = {blackSource, first, 48, 2, 50, 100};
        layout.layers[0] = {second, 48, 98, 50, 100, true};
        break;
    case 3:
        if (!sceneSourceAvailable(third))
            return false;
        layout.composition = {blackSource, first, 64, 3, 50, 100};
        layout.layers[0] = {second, 31, 98, 24, 100, true};
        layout.layers[1] = {third, 31, 98, 76, 100, true};
        break;
    default:
        return false;
    }
    return applySceneEdit(layout);
}

bool Studio::saveSceneLayout(int slot, const QString &name)
{
    const auto label = name.trimmed();
    if (slot != sceneEditorSlot() || slot != preview_ || !sceneEditable() || label.isEmpty()
        || label.size() > sceneNameLimit || savedSceneLayouts_.size() >= 32
        || std::any_of(savedSceneLayouts_.begin(), savedSceneLayouts_.end(), [&label](const QVariant &preset) {
            return preset.toMap().value("name").toString().compare(label, Qt::CaseInsensitive) == 0;
        }))
        return false;

    QVariantList layers;
    int sources = 0;
    const auto &scene = scenes_[sceneEditorIndex_];
    for (int index = 0; index < sceneBranchCount; ++index) {
        const auto layer = scene.layerAt(index);
        const bool assignable = layer.source >= 0 && layer.source != blackSource;
        sources += assignable;
        layers.append(QVariantMap{{"assignable", assignable}, {"black", layer.source == blackSource},
                                  {"size", layer.size}, {"x", layer.x}, {"y", layer.y},
                                  {"opacity", layer.opacity}, {"visible", layer.visible},
                                  {"transform", scene.transforms[index].values()},
                                  {"color", scene.colors[index].values()}, {"chroma", scene.chroma[index].values()}});
    }
    if (sources == 0)
        return false;

    auto presets = savedSceneLayouts_;
    presets.append(QVariantMap{{"name", label}, {"layers", layers}, {"sourceCount", sources}});
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge"));
    settings.setValue(QStringLiteral("scenes/layouts"), presets);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    savedSceneLayouts_ = presets;
    emit savedSceneLayoutsChanged();
    return true;
}

bool Studio::applySavedSceneLayout(int slot, int index, const QVariantList &sources)
{
    if (slot != sceneEditorSlot() || slot != preview_ || !sceneEditable()
        || index < 0 || index >= savedSceneLayouts_.size())
        return false;
    const auto preset = savedSceneLayouts_[index].toMap();
    const auto layers = preset.value("layers").toList();
    if (layers.size() != sceneBranchCount || sources.size() != preset.value("sourceCount").toInt())
        return false;

    SceneLayout layout;
    qsizetype next = 0;
    for (int branch = 0; branch < sceneBranchCount; ++branch) {
        const auto saved = layers[branch].toMap();
        int source = saved.value("black").toBool() ? blackSource : -1;
        if (saved.value("assignable").toBool()) {
            if (next >= sources.size())
                return false;
            bool valid = false;
            source = sources[next++].toInt(&valid);
            if (!valid || !sceneSourceAvailable(source))
                return false;
        }
        const int size = std::clamp(saved.value("size").toInt(), 10, branch == 1 ? 65 : 100);
        const int x = std::clamp(saved.value("x").toInt(), 0, 100);
        const int y = std::clamp(saved.value("y").toInt(), 0, 100);
        const int opacity = std::clamp(saved.value("opacity").toInt(), 0, 100);
        if (branch == 0)
            layout.composition.background = source >= 0 ? source : blackSource;
        else if (branch == 1)
            layout.composition = {layout.composition.background, source, size, x, y, opacity};
        else
            layout.layers[branch - 2] = {source, size, x, y, opacity, saved.value("visible").toBool()};

        const auto transform = saved.value("transform").toMap();
        const auto color = saved.value("color").toMap();
        const auto chroma = saved.value("chroma").toMap();
        layout.transforms[branch] = {transform.value("left").toInt(), transform.value("top").toInt(),
                                     transform.value("right").toInt(), transform.value("bottom").toInt(),
                                     transform.value("rotation").toInt()};
        layout.colors[branch] = {color.value("brightness").toInt(), color.value("contrast", 100).toInt(),
                                 color.value("saturation", 100).toInt(), color.value("hue").toInt(),
                                 color.value("bypass").toBool(), color.value("lutPath").toString(), color.value("lutBypass").toBool()};
        if (!prepareLut(layout.colors[branch].lutPath)) return false;
        layout.chroma[branch] = {chroma.value("mode").toInt(), chroma.value("angle", 20).toInt(),
                                 chroma.value("noiseRadius", 2).toInt(), chroma.value("darkSensitivity", 100).toInt(),
                                 chroma.value("lightSensitivity", 100).toInt()};
        if (!layout.transforms[branch].valid() || !layout.colors[branch].valid() || !layout.chroma[branch].valid())
            return false;
    }
    return next == sources.size() && applySceneEdit(layout);
}

QVariantList Studio::extraLayers() const
{
    return layerValues(scenes_[sceneEditorIndex_].layers);
}

bool Studio::LayerTransform::valid() const
{
    const auto cropValid = [](int value) { return value >= 0 && value <= 45; };
    return cropValid(left) && cropValid(top) && cropValid(right) && cropValid(bottom)
        && rotation >= 0 && rotation < 4;
}

QVariantMap Studio::LayerTransform::values() const
{
    return {{"left", left}, {"top", top}, {"right", right}, {"bottom", bottom}, {"rotation", rotation}};
}

QVariantList Studio::layerTransforms() const
{
    QVariantList values;
    for (const auto &transform : scenes_[sceneEditorIndex_].transforms)
        values.append(transform.values());
    return values;
}

void Studio::transformLayer(int layer, int left, int top, int right, int bottom, int rotation)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount)
        return;
    const LayerTransform transform{left, top, right, bottom, rotation};
    if (!transform.valid())
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    layout.transforms[layer] = transform;
    applySceneEdit(layout);
}

bool Studio::LayerColor::valid() const
{
    return brightness >= -100 && brightness <= 100 && contrast >= 0 && contrast <= 200
        && saturation >= 0 && saturation <= 200 && hue >= -100 && hue <= 100;
}

QVariantMap Studio::LayerColor::values() const
{
    return {{"brightness", brightness}, {"contrast", contrast}, {"saturation", saturation},
            {"hue", hue}, {"bypass", bypass}, {"lutPath", lutPath}, {"lutBypass", lutBypass}};
}

QVariantList Studio::layerColors() const
{
    QVariantList values;
    for (const auto &color : scenes_[sceneEditorIndex_].colors)
        values.append(color.values());
    return values;
}

void Studio::adjustLayerColor(int layer, int brightness, int contrast, int saturation, int hue, bool bypass)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount)
        return;
    const auto &previous = scenes_[sceneEditorIndex_].colors[layer];
    const LayerColor color{brightness, contrast, saturation, hue, bypass, previous.lutPath, previous.lutBypass};
    if (!color.valid())
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    layout.colors[layer] = color;
    applySceneEdit(layout);
}

QVariantList Studio::layerChroma() const
{
    QVariantList values;
    for (const auto &key : scenes_[sceneEditorIndex_].chroma)
        values.append(key.values());
    return values;
}

QVariantMap Studio::LayerChroma::values() const
{
    QVariantMap result{{"mode", mode}, {"angle", angle}, {"noiseRadius", noiseRadius},
                       {"darkSensitivity", darkSensitivity}, {"lightSensitivity", lightSensitivity}};
    if (despill)
        result.insert(QStringLiteral("despill"), despill);
    return result;
}

void Studio::adjustLayerChroma(int layer, int mode, int angle)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount)
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    auto &key = layout.chroma[layer];
    key.mode = mode;
    key.angle = angle;
    const auto *input = mediaInput(layout.layerAt(layer).source);
    if (!key.valid() || (mode != 0 && (!chromaAvailable_ || (input && input->hasAlpha()))))
        return;
    applySceneEdit(layout);
}

void Studio::tuneLayerChroma(int layer, int noiseRadius, int darkSensitivity, int lightSensitivity)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount || !chromaAvailable_)
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    auto &key = layout.chroma[layer];
    const auto *input = mediaInput(layout.layerAt(layer).source);
    if (key.mode == 0 || (input && input->hasAlpha()))
        return;
    key.noiseRadius = noiseRadius;
    key.darkSensitivity = darkSensitivity;
    key.lightSensitivity = lightSensitivity;
    if (key.valid())
        applySceneEdit(layout);
}

void Studio::setLayerDespill(int layer, int amount)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount || !chromaAvailable_)
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    auto &key = layout.chroma[layer];
    const auto *input = mediaInput(layout.layerAt(layer).source);
    if ((key.mode != 1 && key.mode != 2) || (input && input->hasAlpha()))
        return;
    key.despill = amount;
    if (key.valid())
        applySceneEdit(layout);
}

void Studio::setLayerMattePreview(int layer)
{
    mattePreviewLayer_ = layer >= 0 && layer < sceneBranchCount ? layer : -1;
    updateLayerMattePreview();
}

int Studio::layerMatteRoute() const
{
    if (mattePreviewLayer_ < 0 || !chromaAvailable_ || preview_ != sceneEditorSlot() || !sceneEditable())
        return -1;
    const auto &scene = scenes_[sceneEditorIndex_];
    const auto layer = scene.layerAt(mattePreviewLayer_);
    const auto *source = mediaInput(layer.source);
    if (layer.source < 0 || !layer.visible || scene.chroma[mattePreviewLayer_].mode == 0
        || (source && source->hasAlpha()))
        return -1;
    return sceneEditorIndex_ * sceneBranchCount + mattePreviewLayer_;
}

void Studio::updateLayerMattePreview()
{
    static_assert(sceneSlots.size() * sceneBranchCount <= matteRouteMask);
    const int route = layerMatteRoute();
    if (route != mattePreviewRoute_) {
        mattePreviewRoute_ = route;
        mattePreviewTicket_ = route < 0 ? 0 : (++mattePreviewSequence_ << matteRouteBits) | quint64(route + 1);
        matteCaptureRequest_.store(0, std::memory_order_relaxed);
        mattePreviewInterval_.invalidate();
        emit layerMatteFrame({});
    }
    if (route >= 0 && (!mattePreviewInterval_.isValid() || mattePreviewInterval_.hasExpired(mattePreviewIntervalMs))) {
        mattePreviewInterval_.start();
        matteCaptureRequest_.store(mattePreviewTicket_, std::memory_order_relaxed);
    }
}

void Studio::captureLayerMatte(GstPad *pad, GstBuffer *buffer, int route)
{
    auto ticket = matteCaptureRequest_.load(std::memory_order_relaxed);
    if ((ticket & matteRouteMask) != quint64(route + 1)
        || !matteCaptureRequest_.compare_exchange_strong(ticket, 0, std::memory_order_relaxed))
        return;
    auto *caps = gst_pad_get_current_caps(pad);
    if (!caps)
        return;
    GstVideoInfo info;
    const bool hasAlpha = gst_video_info_from_caps(&info, caps)
        && GST_VIDEO_FORMAT_INFO_HAS_ALPHA(info.finfo)
        && GST_VIDEO_INFO_COMP_DEPTH(&info, 3) == 8;
    gst_caps_unref(caps);
    GstVideoFrame source;
    if (!hasAlpha || !gst_video_frame_map(&source, &info, buffer, GST_MAP_READ))
        return;
    const int sourceWidth = GST_VIDEO_FRAME_COMP_WIDTH(&source, 3);
    const int sourceHeight = GST_VIDEO_FRAME_COMP_HEIGHT(&source, 3);
    const auto size = QSize(sourceWidth, sourceHeight).scaled(320, 180, Qt::KeepAspectRatio);
    QImage matte(size, QImage::Format_Grayscale8);
    const auto *alpha = GST_VIDEO_FRAME_COMP_DATA(&source, 3);
    const int stride = GST_VIDEO_FRAME_COMP_STRIDE(&source, 3);
    const int pixelStride = GST_VIDEO_FRAME_COMP_PSTRIDE(&source, 3);
    for (int y = 0; y < matte.height(); ++y) {
        const auto *row = alpha + (y * sourceHeight / matte.height()) * stride;
        auto *target = matte.scanLine(y);
        for (int x = 0; x < matte.width(); ++x)
            target[x] = row[(x * sourceWidth / matte.width()) * pixelStride];
    }
    gst_video_frame_unmap(&source);
    QMetaObject::invokeMethod(this, [this, ticket, route, matte = std::move(matte)] {
        if (ticket == mattePreviewTicket_ && route == layerMatteRoute())
            emit layerMatteFrame(matte);
    }, Qt::QueuedConnection);
}

QVariantList Studio::layerValues(const std::array<Layer, 2> &layers)
{
    QVariantList values;
    for (const auto &layer : layers) {
        values.append(QVariantMap{{"source", layer.source}, {"size", layer.size},
                                  {"x", layer.x}, {"y", layer.y}, {"opacity", layer.opacity},
                                  {"visible", layer.visible}});
    }
    return values;
}

void Studio::configureLayer(int row, int source, int size, int x, int y, int opacity, bool visible)
{
    SceneLayout layout = scenes_[sceneEditorIndex_];
    if (!sceneEditable() || row < 0 || row >= int(layout.layers.size()))
        return;
    if (source != -1 && !sceneSourceAvailable(source))
        return;
    layout.layers[row] = {source, std::clamp(size, 10, 100), std::clamp(x, 0, 100),
                     std::clamp(y, 0, 100), std::clamp(opacity, 0, 100), visible};
    applySceneEdit(layout);
}

void Studio::swapLayers()
{
    if (!sceneEditable())
        return;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    std::swap(layout.layers[0], layout.layers[1]);
    std::swap(layout.transforms[2], layout.transforms[3]);
    std::swap(layout.colors[2], layout.colors[3]);
    std::swap(layout.layerIds[2], layout.layerIds[3]);
    std::swap(layout.chroma[2], layout.chroma[3]);
    applySceneEdit(layout);
}

bool Studio::sceneCanUndo() const
{
    return !sceneHistory_[sceneEditorIndex_].undo.isEmpty();
}

bool Studio::sceneCanRedo() const
{
    return !sceneHistory_[sceneEditorIndex_].redo.isEmpty();
}

void Studio::beginSceneEdit()
{
    if (sceneEditable() && !sceneEditStart_)
        sceneEditStart_ = scenes_[sceneEditorIndex_];
}

void Studio::endSceneEdit()
{
    if (!sceneEditStart_)
        return;
    const auto before = std::exchange(sceneEditStart_, std::nullopt);
    if (*before != static_cast<const SceneLayout &>(scenes_[sceneEditorIndex_])) {
        rememberSceneEdit(*before);
        emit sceneChanged();
    }
}

void Studio::rememberSceneEdit(const SceneLayout &before)
{
    constexpr int historyLimit = 40;
    auto &history = sceneHistory_[sceneEditorIndex_];
    if (history.undo.size() == historyLimit)
        history.undo.removeFirst();
    history.undo.append(before);
    history.redo.clear();
}

bool Studio::applySceneEdit(const SceneLayout &layout)
{
    auto &current = static_cast<SceneLayout &>(scenes_[sceneEditorIndex_]);
    if (current == layout)
        return true;
    auto proposed = scenes_;
    static_cast<SceneLayout &>(proposed[sceneEditorIndex_]) = layout;
    if (!validSceneGraph(proposed) || !validInputGraph(proposed, inputCanvases_)) {
        report(tr("This layer would create a circular scene reference."));
        return false;
    }
    const auto previous = current;
    current = layout;
    if (!applyScene(sceneEditorIndex_)) {
        current = previous;
        applyScene(sceneEditorIndex_);
        report(tr("Could not connect the nested scene."));
        return false;
    }
    if (!sceneEditStart_)
        rememberSceneEdit(previous);
    emit sceneChanged();
    return true;
}

void Studio::undoSceneEdit()
{
    restoreSceneEdit(false);
}

void Studio::redoSceneEdit()
{
    restoreSceneEdit(true);
}

void Studio::restoreSceneEdit(bool redo)
{
    if (!sceneEditable())
        return;
    endSceneEdit();
    auto &history = sceneHistory_[sceneEditorIndex_];
    auto &from = redo ? history.redo : history.undo;
    auto &to = redo ? history.undo : history.redo;
    if (from.isEmpty())
        return;
    auto &current = static_cast<SceneLayout &>(scenes_[sceneEditorIndex_]);
    auto proposed = scenes_;
    static_cast<SceneLayout &>(proposed[sceneEditorIndex_]) = from.last();
    if (!validSceneGraph(proposed) || !validInputGraph(proposed, inputCanvases_)) {
        report(tr("This edit would create a circular scene reference."));
        return;
    }
    const auto previous = current;
    current = from.last();
    if (!applyScene(sceneEditorIndex_)) {
        current = previous;
        applyScene(sceneEditorIndex_);
        report(tr("Could not restore the nested scene."));
        return;
    }
    from.removeLast();
    to.append(previous);
    emit sceneChanged();
}

void Studio::discardSceneHistoryForSource(int source)
{
    endSceneEdit();
    bool changed = false;
    const auto references = [source](const auto &layout) { return layout.references(source); };
    for (auto &history : sceneHistory_) {
        if (std::any_of(history.undo.begin(), history.undo.end(), references)
            || std::any_of(history.redo.begin(), history.redo.end(), references)) {
            history = {};
            changed = true;
        }
    }
    if (changed)
        emit sceneChanged();
}

void Studio::updateSceneActivity(bool refresh)
{
    for (int index = 0; index < int(scenes_.size()); ++index) {
        auto &entry = scenes_[index];
        const auto slot = sceneSlots[index];
        const bool active = !entry.id.isEmpty()
            && (usesSource(preview_, slot) || sourceOnAir(slot) || usesSource(inputViewerSlot_, slot)
                || routedVideoUses(slot) || multiviewUses(slot));
        if (!refresh && active == entry.active)
            continue;
        entry.active = active;
        const auto outputName = QByteArray("scene_video_") + QByteArray::number(index) + "_gate";
        auto *output = element(pipeline_, outputName.constData());
        g_object_set(output, "drop", !active, nullptr);
        gst_object_unref(output);
        const auto clockName = QByteArray("scene_clock_") + QByteArray::number(index);
        if (auto *clock = element(pipeline_, clockName.constData())) {
            g_object_set(clock, "drop", !active, nullptr);
            gst_object_unref(clock);
        }
        for (int branch = 0; branch < sceneBranchCount; ++branch) {
            const auto layer = entry.layerAt(branch);
            const bool enabled = active && layer.source >= 0 && layer.visible && layer.opacity > 0;
            const auto *selected = mediaInput(layer.source);
            const bool still = selected && selected->hasAlpha() && selected->bin;
            const auto name = sceneInputName(index, branch).toLatin1() + "_gate";
            auto *gate = element(pipeline_, name.constData());
            g_object_set(gate, "drop", !enabled || still, nullptr);
            gst_object_unref(gate);
            for (const auto &input : mediaInputs_) {
                const auto &link = input->links[2 + index * sceneBranchCount + branch];
                if (link.gate)
                    g_object_set(link.gate, "drop", !enabled || input.get() != selected || !input->decoder, nullptr);
            }
        }
    }
}

void Studio::disconnectNestedScene(int scene, int branch)
{
    auto &link = nestedSceneLinks_[scene][branch];
    if (!link.output)
        return;
    if (auto *sink = gst_pad_get_peer(link.output)) {
        gst_pad_unlink(link.output, sink);
        gst_object_unref(sink);
    }
    auto *tee = gst_pad_get_parent_element(link.output);
    gst_element_release_request_pad(tee, link.output);
    gst_object_unref(tee);
    gst_object_unref(link.output);
    link = {};
}

void Studio::clearNestedSceneLinks()
{
    for (int scene = 0; scene < int(nestedSceneLinks_.size()); ++scene) {
        for (int branch = 0; branch < sceneBranchCount; ++branch)
            disconnectNestedScene(scene, branch);
    }
}

bool Studio::connectNestedScene(int scene, int branch, int source)
{
    auto &link = nestedSceneLinks_[scene][branch];
    const int child = sceneIndex(source);
    if (child >= 0 && link.source == source)
        return true;
    if (link.output) {
        const auto selectorName = sceneInputName(scene, branch).toLatin1();
        auto *selector = element(pipeline_, selectorName.constData());
        auto *black = gst_element_get_static_pad(selector, "sink_1");
        g_object_set(selector, "active-pad", black, nullptr);
        gst_object_unref(black);
        gst_object_unref(selector);
        disconnectNestedScene(scene, branch);
        auto *queue = element(pipeline_, (selectorName + "_nested").constData());
        gst_element_set_state(queue, GST_STATE_READY);
        gst_element_sync_state_with_parent(queue);
        gst_object_unref(queue);
    }
    if (child < 0)
        return true;
    const auto teeName = QByteArray("scene_video_") + QByteArray::number(child);
    const auto queueName = sceneInputName(scene, branch).toLatin1() + "_nested";
    auto *tee = element(pipeline_, teeName.constData());
    auto *queue = element(pipeline_, queueName.constData());
    auto *sink = gst_element_get_static_pad(queue, "sink");
    auto *output = gst_element_request_pad_simple(tee, "src_%u");
    const bool linked = output && gst_pad_link(output, sink) == GST_PAD_LINK_OK;
    if (linked) {
        link = {output, source};
    } else if (output) {
        gst_element_release_request_pad(tee, output);
        gst_object_unref(output);
    }
    gst_object_unref(sink);
    gst_object_unref(queue);
    gst_object_unref(tee);
    return linked;
}

bool Studio::applyScene(int index, bool geometryOnly)
{
    const auto activate = [this, index](int source, int branch) {
        if (const auto *input = mediaInput(source)) {
            if (input->bin && !input->hasAlpha()) {
                const auto &link = input->links[2 + index * sceneBranchCount + branch];
                g_object_set(link.target, "active-pad", link.pad, nullptr);
                return;
            }
            source = blackSource;
        }
        const auto name = sceneInputName(index, branch).toLatin1();
        auto *selector = element(pipeline_, name.constData());
        const auto padName = QByteArray("sink_") + QByteArray::number(sceneIndex(source) >= 0 ? nestedScenePad : source);
        auto *pad = gst_element_get_static_pad(selector, padName.constData());
        g_object_set(selector, "active-pad", pad, nullptr);
        gst_object_unref(pad);
        gst_object_unref(selector);
    };
    const auto &entry = scenes_[index];
    if (!geometryOnly) {
        for (int branch = 0; branch < sceneBranchCount; ++branch) {
            if (!connectNestedScene(index, branch, entry.layerAt(branch).source))
                return false;
        }
    }
    const auto mixer = QByteArray("scene_mixer_") + QByteArray::number(index);
    auto *compositor = element(pipeline_, mixer.constData());
    // Empty slots must not generate forced-live 1080p frames.
    if (entry.id.isEmpty() && !gst_element_is_locked_state(compositor)) {
        gst_element_set_locked_state(compositor, true);
        gst_element_set_state(compositor, GST_STATE_NULL);
    } else if (!entry.id.isEmpty() && gst_element_is_locked_state(compositor)) {
        gst_element_set_locked_state(compositor, false);
        gst_element_sync_state_with_parent(compositor);
    }
    const auto place = [this, index](GstPad *pad, const Layer &originalLayer, int branch, bool visible,
                          const LayerTransform &transform) {
        auto layer = originalLayer;
        if (mergeActive_ && transitioning()) {
            const int from = sceneIndex(program_), to = sceneIndex(fadeTarget_);
            const int other = index == from ? to : index == to ? from : -1;
            if (other >= 0) {
                const auto &ids = scenes_[other].layerIds;
                const auto found = std::find(ids.begin(), ids.end(), scenes_[index].layerIds[branch]);
                if (found != ids.end()) {
                    const int partner = int(found - ids.begin());
                    const auto match = scenes_[other].layerAt(partner);
                    if (match.source == layer.source && match.visible && layer.visible
                        && scenes_[other].transforms[partner] == transform) {
                        const double eased = mixAmount_ * mixAmount_ * (3 - 2 * mixAmount_);
                        const double t = index == from ? eased : 1 - eased;
                        const auto interpolate = [t](int a, int b) { return int(std::lround(a + (b-a)*t)); };
                        layer.size = interpolate(layer.size, match.size);
                        layer.x = interpolate(layer.x, match.x); layer.y = interpolate(layer.y, match.y);
                        layer.opacity = interpolate(layer.opacity, match.opacity);
                    }
                }
            }
        }
        const int width = (frameWidth * layer.size / 100) & ~1;
        const int height = (frameHeight * layer.size / 100) & ~1;
        QSize visibleImage(width, height);
        if (transform != LayerTransform{}) {
            QSize cropped(frameWidth - ((frameWidth * transform.left / 100) & ~1)
                                      - ((frameWidth * transform.right / 100) & ~1),
                          frameHeight - ((frameHeight * transform.top / 100) & ~1)
                                      - ((frameHeight * transform.bottom / 100) & ~1));
            if (transform.rotation % 2 != 0)
                cropped.transpose();
            visibleImage = cropped.scaled(width, height, Qt::KeepAspectRatio);
        }
        const int x = (frameWidth - width) * layer.x / 100 + (width - visibleImage.width()) / 2;
        const int y = (frameHeight - height) * layer.y / 100 + (height - visibleImage.height()) / 2;
        const double alpha = visible ? layer.opacity / 100.0 : 0.0;
        int oldWidth, oldHeight, oldX, oldY;
        guint oldOrder;
        double oldAlpha;
        g_object_get(pad, "width", &oldWidth, "height", &oldHeight, "xpos", &oldX, "ypos", &oldY,
                     "alpha", &oldAlpha, "zorder", &oldOrder, nullptr);
        if (oldWidth != visibleImage.width() || oldHeight != visibleImage.height())
            g_object_set(pad, "width", visibleImage.width(), "height", visibleImage.height(), nullptr);
        if (oldX != x || oldY != y)
            g_object_set(pad, "xpos", x, "ypos", y, nullptr);
        if (oldAlpha != alpha)
            g_object_set(pad, "alpha", alpha, nullptr);
        if (oldOrder != guint(branch))
            g_object_set(pad, "zorder", guint(branch), nullptr);
    };
    const auto configureTransform = [](GstElement *container, const QByteArray &name, const LayerTransform &transform) {
        auto *crop = element(container, (name + "_crop").constData());
        for (const auto &[property, pixels] : {std::pair{"left", frameWidth * transform.left / 100},
                                              std::pair{"top", frameHeight * transform.top / 100},
                                              std::pair{"right", frameWidth * transform.right / 100},
                                              std::pair{"bottom", frameHeight * transform.bottom / 100}}) {
            int previous = 0;
            g_object_get(crop, property, &previous, nullptr);
            if (previous != (pixels & ~1))
                g_object_set(crop, property, pixels & ~1, nullptr);
        }
        gst_object_unref(crop);
        auto *rotate = element(container, (name + "_rotate").constData());
        int previousRotation = 0;
        g_object_get(rotate, "video-direction", &previousRotation, nullptr);
        if (previousRotation != transform.rotation)
            g_object_set(rotate, "video-direction", transform.rotation, nullptr);
        gst_object_unref(rotate);
    };
    const auto configureColor = [this](GstElement *container, const QByteArray &name, const LayerColor &settings) {
        auto *lut = element(container, (name + "_lut").constData());
        ColorLut::configure(lut, settings.bypass || settings.lutBypass ? nullptr : lutCache_.value(settings.lutPath));
        if (lut) gst_object_unref(lut);
        const auto color = settings.bypass ? LayerColor{} : settings;
        auto *filter = element(container, (name + "_color").constData());
        for (const auto &[property, value] : {std::pair{"brightness", color.brightness}, {"contrast", color.contrast},
                                              {"saturation", color.saturation}, {"hue", color.hue}}) {
            double previous = 0;
            g_object_get(filter, property, &previous, nullptr);
            if (previous != value / 100.0)
                g_object_set(filter, property, value / 100.0, nullptr);
        }
        gst_object_unref(filter);
    };
    const auto configureKey = [this, index](const QByteArray &name, int branch, const LayerChroma &settings) {
        auto *filter = element(pipeline_, (name + "_key").constData());
        const bool useLuma = settings.mode == lumaKeyMode;
        const int nextMethod = useLuma ? 0 : settings.mode;
        const bool useDespill = settings.despill && (settings.mode == 1 || settings.mode == 2);
        unsigned parameters = 0;
        if (useLuma)
            parameters = keyEffectLuma | (unsigned(settings.angle * 255 / 90) << 8) | unsigned(settings.noiseRadius);
        else if (useDespill)
            parameters = (settings.mode == 1 ? keyEffectGreen : keyEffectBlue) | unsigned(settings.despill);
        const auto previous = layerKeyEffects_[index][branch].exchange(parameters, std::memory_order_relaxed);
        int method = 0;
        float angle = 0, noiseRadius = 0;
        guint darkSensitivity = 0, lightSensitivity = 0;
        g_object_get(filter, "method", &method, "angle", &angle, "noise-level", &noiseRadius,
                     "black-sensitivity", &darkSensitivity, "white-sensitivity", &lightSensitivity, nullptr);
        if (angle != settings.angle)
            g_object_set(filter, "angle", double(settings.angle), nullptr);
        if (noiseRadius != settings.noiseRadius)
            g_object_set(filter, "noise-level", double(settings.noiseRadius), nullptr);
        if (darkSensitivity != guint(settings.darkSensitivity))
            g_object_set(filter, "black-sensitivity", guint(settings.darkSensitivity), nullptr);
        if (lightSensitivity != guint(settings.lightSensitivity))
            g_object_set(filter, "white-sensitivity", guint(settings.lightSensitivity), nullptr);
        if (method != nextMethod)
            g_object_set(filter, "method", nextMethod, nullptr);
        const auto previousEffect = previous & keyEffectMode;
        if ((previousEffect == keyEffectLuma) != useLuma)
            g_object_set(filter, "prefer-passthrough", gboolean(!useLuma), nullptr);
        if ((previousEffect == keyEffectLuma) != useLuma || (previousEffect >= keyEffectGreen) != useDespill) {
            auto *matte = element(pipeline_, (name + "_matte").constData());
            // A layer with spill reduction can already be delivering BGRA.
            auto *caps = useLuma ? gst_caps_from_string("video/x-raw,format=(string){AYUV,BGRA}")
                : useDespill ? gst_caps_from_string("video/x-raw,format=BGRA") : gst_caps_new_any();
            g_object_set(matte, "caps", caps, nullptr);
            gst_caps_unref(caps);
            gst_object_unref(matte);
        }
        gst_object_unref(filter);
    };
    for (int branch = 0; branch < sceneBranchCount; ++branch) {
        const auto layer = entry.layerAt(branch);
        if (!geometryOnly)
            activate(layer.source < 0 ? blackSource : layer.source, branch);
        const auto *selected = mediaInput(layer.source);
        const bool still = selected && selected->hasAlpha() && selected->bin;
        const bool visible = layer.source >= 0 && layer.visible;
        const auto &transform = entry.transforms[branch];
        const auto &color = entry.colors[branch];
        const auto name = sceneInputName(index, branch).toLatin1();
        if (!geometryOnly) {
            configureTransform(pipeline_, name, transform);
            configureColor(pipeline_, name, color);
            if (chromaAvailable_)
                configureKey(name, branch, still ? LayerChroma{} : entry.chroma[branch]);
        }
        const auto padName = QByteArray("sink_") + QByteArray::number(branch);
        auto *pad = gst_element_get_static_pad(compositor, padName.constData());
        place(pad, layer, branch, visible && !still, transform);
        gst_object_unref(pad);
        // Still images keep alpha on dedicated pads. Video selectors stay in I420.
        for (const auto &input : mediaInputs_) {
            const auto &link = input->links[2 + index * sceneBranchCount + branch];
            if (link.gate)
                place(link.pad, layer, branch, visible && input.get() == selected && (!input->web || input->decoder), transform);
        }
        if (still && !geometryOnly) {
            configureTransform(selected->bin, name + "_out", transform);
            configureColor(selected->bin, name + "_out", color);
        }
    }
    gst_object_unref(compositor);
    if (!geometryOnly)
        updateSceneActivity(true);
    return true;
}

void Studio::setProgramSend(int slot, bool enabled)
{
    auto *audio = inputAudio(slot);
    if (!audio || audio->program == enabled)
        return;
    audio->program = enabled;
    if (pipeline_) {
        if (slot == microphoneAudioSlot)
            applyInputAudio(slot);
        else
            updateMix(mixAmount_);
    }
    emit audioSettingsChanged();
}

void Studio::setAuxiliarySend(int slot, bool enabled)
{
    auto *audio = inputAudio(slot);
    if (!audio || audio->auxiliary == enabled)
        return;
    audio->auxiliary = enabled;
    applyInputAudio(slot);
    emit audioSettingsChanged();
    emit statusChanged();
}

QStringList Studio::audioBusNames() const
{
    QStringList names{tr("Program")};
    for (int bus = 1; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        const auto &name = auxiliaryBusNames_[bus - 1];
        names.append(name.isEmpty() ? tr("Aux %1").arg(bus) : name);
    }
    return names;
}

void Studio::renameAudioBus(int bus, const QString &name)
{
    if (bus < 1 || bus > LiveForgeMedia::auxiliaryBusCount || name.size() > 48)
        return;
    const auto clean = name.simplified();
    if (auxiliaryBusNames_[bus - 1] == clean)
        return;
    auxiliaryBusNames_[bus - 1] = clean;
    emit audioBusNamesChanged();
}

void Studio::setBusSend(int slot, int bus, bool enabled)
{
    if (bus == 1) {
        setAuxiliarySend(slot, enabled);
        return;
    }
    auto *audio = inputAudio(slot);
    if (!audio || bus < 2 || bus > LiveForgeMedia::auxiliaryBusCount)
        return;
    const int bit = 1 << (bus - 2);
    const int next = enabled ? audio->extraAuxiliarySends | bit : audio->extraAuxiliarySends & ~bit;
    if (next == audio->extraAuxiliarySends)
        return;
    audio->extraAuxiliarySends = next;
    applyInputAudio(slot);
    emit audioSettingsChanged();
}

void Studio::setAuxiliaryPreFader(int slot, bool enabled)
{
    setBusPreFader(slot, 1, enabled);
}

void Studio::setBusPreFader(int slot, int bus, bool enabled)
{
    auto *audio = inputAudio(slot);
    if (!audio || bus < 1 || bus > LiveForgeMedia::auxiliaryBusCount)
        return;
    auto &route = audio->auxiliaryRoutes[bus - 1];
    if (route.preFader == enabled)
        return;
    route.preFader = enabled;
    applyInputAudio(slot);
    emit audioSettingsChanged();
}

void Studio::setBusLevel(int slot, int bus, double level)
{
    auto *audio = inputAudio(slot);
    if (!audio || bus < 1 || bus > LiveForgeMedia::auxiliaryBusCount
        || !std::isfinite(level) || level < 0.0 || level > 1.0)
        return;
    auto &route = audio->auxiliaryRoutes[bus - 1];
    if (route.level == level)
        return;
    route.level = level;
    applyInputAudio(slot);
    emit audioSettingsChanged();
}

void Studio::setAuxiliaryExcludedSource(int slot)
{
    if (slot == auxiliaryExcludedSource_ || (slot != noAuxiliaryExclusion && !inputAudio(slot)))
        return;
    const int previous = std::exchange(auxiliaryExcludedSource_, slot);
    applyInputAudio(slot);
    applyInputAudio(previous);
    emit auxiliaryExcludedSourceChanged();
}

void Studio::setAuxiliaryClip(bool enabled)
{
    setAuxiliarySend(clipSource, enabled);
}

void Studio::setAuxiliaryMic(bool enabled)
{
    setAuxiliarySend(microphoneAudioSlot, enabled);
}

void Studio::setProgramDisplayActive(bool active)
{
    if (!pipeline_)
        return;
    auto *gate = element(pipeline_, "display_gate");
    g_object_set(gate, "drop", !active, nullptr);
    gst_object_unref(gate);
    displayActive_ = active;
}

void Studio::setPreviewDisplayActive(bool active)
{
    if (!pipeline_) return;
    auto *gate = element(pipeline_, "preview_display_gate");
    g_object_set(gate, "drop", !active, nullptr); gst_object_unref(gate);
    previewDisplayActive_ = active;
}

void Studio::setTone(bool enabled)
{
    if (!pipeline_)
        return;
    auto *pilot = element(pipeline_, "pilot");
    g_object_set(pilot, "mute", !enabled, nullptr);
    gst_object_unref(pilot);
    tone_ = enabled;
    emit statusChanged();
}

void Studio::setGain(double gain)
{
    if (!std::isfinite(gain))
        return;
    masterGain_ = std::clamp(gain, 0.0, 1.0);
    if (pipeline_) {
        auto *master = element(pipeline_, "master");
        g_object_set(master, "volume", masterGain_, "mute", masterMuted_, nullptr);
        gst_object_unref(master);
    }
    emit audioSettingsChanged();
}

void Studio::setMasterMuted(bool muted)
{
    masterMuted_ = muted;
    setGain(masterGain_);
}

void Studio::setMicrophoneGain(double gain)
{
    configureInputAudio(microphoneAudioSlot, gain, microphoneAudio_.muted, false);
}

QVariantList Studio::audioChannels() const
{
    QVariantList result{
        QVariantMap{{"slot", microphoneAudioSlot}, {"name", tr("Microphone")}, {"canFollow", false}},
        QVariantMap{{"slot", clipSource}, {"name", inputName(clipSource)}, {"canFollow", true}}
    };
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        if (camera_[slot].sound)
            result.append(QVariantMap{{"slot", firstCamera + slot}, {"name", inputName(firstCamera + slot)},
                                      {"canFollow", true}});
    }
    for (const auto &input : mediaInputs_) {
        if (input->loaded)
            result.append(QVariantMap{{"slot", input->slot}, {"name", input->name},
                                      {"hasAudio", input->hasAudio()}, {"canFollow", !input->audioOnly},
                                      {"audioOnly", input->audioOnly}});
    }
    return result;
}

QVariantMap Studio::audioValues(const InputAudio &settings)
{
    const bool preFader = settings.auxiliaryRoutes.front().preFader;
    QVariantList routes;
    bool independent = false;
    for (const auto &route : settings.auxiliaryRoutes) {
        routes.append(QVariantMap{{"preFader", route.preFader}, {"level", route.level}});
        independent = independent || route.preFader != preFader || route.level != 1.0;
    }
    QVariantMap values{{"gain", settings.gain}, {"muted", settings.muted}, {"follow", settings.follow},
                        {"auxiliary", settings.auxiliary}, {"processing", settings.processing}, {"program", settings.program},
                        {"auxiliaryPreFader", preFader}, {"channelMatrix", settings.channelMatrix},
                        {"extraAuxiliarySends", settings.extraAuxiliarySends}};
    if (independent)
        values.insert("auxiliaryRoutes", routes);
    return values;
}

bool Studio::readAudioValues(const QJsonValue &value, InputAudio &settings, int projectVersion)
{
    if (value.isUndefined())
        return true;
    const auto data = value.toObject();
    const auto gain = data.value("gain").toDouble(-1.0);
    const auto auxiliary = data.value("auxiliary");
    if (gain < 0.0 || gain > 1.0 || !data.value("muted").isBool() || !data.value("follow").isBool())
        return false;
    if (!auxiliary.isUndefined() && !auxiliary.isBool())
        return false;
    const auto program = data.value("program");
    if (!program.isUndefined() && (!program.isBool() || (!program.toBool() && projectVersion < routingProjectVersion)))
        return false;
    const auto preFader = data.value("auxiliaryPreFader");
    if (!preFader.isUndefined() && (!preFader.isBool() || (preFader.toBool() && projectVersion < auxiliaryTapProjectVersion)))
        return false;
    const auto matrix = data.value("channelMatrix");
    const int channelMatrix = matrix.isUndefined() ? AudioProcessing::identityMatrix : matrix.toInt(-1);
    if (channelMatrix < 0 || channelMatrix > AudioProcessing::matrixMask
        || (channelMatrix != AudioProcessing::identityMatrix && projectVersion < channelMatrixProjectVersion))
        return false;
    const auto sends = data.value("extraAuxiliarySends");
    const int extraSends = sends.isUndefined() ? 0 : sends.toInt(-1);
    if (extraSends < 0 || extraSends >= (1 << (LiveForgeMedia::auxiliaryBusCount - 1))
        || (extraSends != 0 && projectVersion < auxiliaryBusesProjectVersion))
        return false;
    auto processing = AudioProcessing::defaults();
    const auto processingField = data.value("processing");
    if (!processingField.isUndefined()) {
        if (!processingField.isObject()) return false;
        processing = processingField.toObject().toVariantMap();
        if (!AudioProcessing::validate(processing)) return false;
    }
    InputAudio restored{gain, data.value("muted").toBool(), data.value("follow").toBool(), 0.0,
                        auxiliary.toBool(), processing, program.toBool(true), channelMatrix, extraSends};
    restored.auxiliaryRoutes.fill({preFader.toBool(), 1.0});
    const auto routes = data.value("auxiliaryRoutes");
    if (!routes.isUndefined()) {
        const auto array = routes.toArray();
        if (projectVersion < auxiliaryRoutesProjectVersion || array.size() != LiveForgeMedia::auxiliaryBusCount)
            return false;
        for (qsizetype index = 0; index < array.size(); ++index) {
            const auto route = array[index].toObject();
            const auto pre = route.value("preFader");
            const auto level = route.value("level").toDouble(-1.0);
            if (!pre.isBool() || !std::isfinite(level) || level < 0.0 || level > 1.0)
                return false;
            restored.auxiliaryRoutes[size_t(index)] = {pre.toBool(), level};
        }
    }
    settings = restored;
    return true;
}

QVariantMap Studio::audioSettings() const
{
    QVariantMap result{{"-100", QVariantMap{{"processing", masterProcessing_}}},
                       {QString::number(microphoneAudioSlot), audioValues(microphoneAudio_)},
                       {QString::number(clipSource), audioValues(clipAudio_)}};
    for (int slot = 0; slot < int(camera_.size()); ++slot)
        result.insert(QString::number(firstCamera + slot), audioValues(camera_[slot].audio));
    for (const auto &input : mediaInputs_)
        result.insert(QString::number(input->slot), audioValues(input->audio));
    return result;
}

QVariantMap Studio::audioLevels() const
{
    QVariantMap result{{QString::number(microphoneAudioSlot), microphoneAudio_.peak},
                       {QString::number(clipSource), clipAudio_.peak}};
    for (int slot = 0; slot < int(camera_.size()); ++slot)
        result.insert(QString::number(firstCamera + slot), camera_[slot].audio.peak);
    for (const auto &input : mediaInputs_) {
        if (input->audioMeter)
            result.insert(QString::number(input->slot), input->audio.peak);
    }
    return result;
}

Studio::InputAudio *Studio::inputAudio(int slot)
{
    if (slot == microphoneAudioSlot)
        return &microphoneAudio_;
    if (slot == clipSource)
        return &clipAudio_;
    if (slot >= firstCamera && slot < sceneSource)
        return &camera_[slot - firstCamera].audio;
    auto *input = mediaInput(slot);
    return input ? &input->audio : nullptr;
}

bool Studio::sendsAuxiliary(int slot, const InputAudio &settings, int bus) const
{
    if (bus == 1)
        return settings.auxiliary && slot != auxiliaryExcludedSource_;
    return bus >= 2 && bus <= LiveForgeMedia::auxiliaryBusCount
        && (settings.extraAuxiliarySends & (1 << (bus - 2)));
}

double Studio::auxiliarySendGain(int slot, const InputAudio &settings, int bus) const
{
    if (!sendsAuxiliary(slot, settings, bus) || settings.muted
        || (slot == microphoneAudioSlot && micState_ != tr("Live")))
        return 0.0;
    const auto &route = settings.auxiliaryRoutes[bus - 1];
    return route.level * (route.preFader ? 1.0 : settings.gain);
}

bool Studio::auxiliaryOnAir(int slot, const InputAudio &settings) const
{
    const auto usesInput = [&](const Output &output) {
        if (!output.pipeline)
            return false;
        if (output.audioBus > 0 && auxiliarySendGain(slot, settings, output.audioBus) > 0.0)
            return true;
        if (output.additionalAudioBuses) {
            for (int bus = 1; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
                if ((output.additionalAudioBuses & (1 << bus)) && auxiliarySendGain(slot, settings, bus) > 0.0)
                    return true;
            }
        }
        return false;
    };
    return usesInput(record_) || usesInput(backupRecord_) || std::any_of(isolated_.cbegin(), isolated_.cend(), usesInput)
        || std::any_of(srtDestinations_.cbegin(), srtDestinations_.cend(), [&](const auto &destination) {
            return usesInput(destination.output);
        })
        || std::any_of(streams_.cbegin(), streams_.cend(), [&](const auto &stream) { return usesInput(stream.output); });
}

void Studio::applyAuxiliarySend(GstElement *send, int slot, const InputAudio &settings, int bus) const
{
    const double gain = auxiliarySendGain(slot, settings, bus);
    g_object_set(send, "volume", gain, "mute", gain == 0.0, nullptr);
}

QString Studio::extraAuxiliaryBranches(const QString &tap, const QString &prefix, bool inMediaBin)
{
    QString graph;
    for (int bus = 2; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        const auto id = QString::number(bus);
        graph += QStringLiteral("%1. ! valve name=%2_gate_%3 drop=true "
                                 "! queue max-size-time=200000000 leaky=downstream "
                                 "! volume name=%2_%3 mute=true ").arg(tap, prefix, id);
        if (!inMediaBin)
            graph += QStringLiteral("! aux_mix_%1. ").arg(id);
    }
    return graph;
}

void Studio::applyExtraAuxiliarySends(GstElement *bin, const QByteArray &prefix, int slot, const InputAudio &settings) const
{
    for (int bus = 2; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        const auto id = QByteArray::number(bus);
        const auto name = prefix + '_' + id;
        auto *send = element(bin, name.constData());
        applyAuxiliarySend(send, slot, settings, bus);
        gst_object_unref(send);
        const auto gateName = prefix + "_gate_" + id;
        auto *gate = element(bin, gateName.constData());
        g_object_set(gate, "drop", auxiliarySendGain(slot, settings, bus) == 0.0, nullptr);
        gst_object_unref(gate);
    }
}

void Studio::applyInputAudio(int slot)
{
    applyAudioProcessing(slot);
    if (!pipeline_)
        return;
    if (slot == microphoneAudioSlot || slot == clipSource) {
        const bool mic = slot == microphoneAudioSlot;
        const auto &settings = mic ? microphoneAudio_ : clipAudio_;
        auto *volume = element(pipeline_, mic ? "mic_volume" : "clip_trim");
        g_object_set(volume, "volume", settings.gain,
                     "mute", settings.muted || (mic && micState_ != tr("Live")), nullptr);
        gst_object_unref(volume);
        if (mic) {
            auto *program = element(pipeline_, "mic_program");
            g_object_set(program, "mute", !settings.program, nullptr);
            gst_object_unref(program);
        }
        auto *aux = element(pipeline_, mic ? "aux_mic" : "aux_clip");
        applyAuxiliarySend(aux, slot, settings);
        gst_object_unref(aux);
        applyExtraAuxiliarySends(pipeline_, mic ? "mic_send" : "clip_send", slot, settings);
    } else if (slot >= firstCamera && slot < sceneSource) {
        auto *trim = element(pipeline_, qPrintable(QStringLiteral("camera_audio_trim_%1").arg(slot - firstCamera)));
        const auto &audio = camera_[slot - firstCamera].audio;
        g_object_set(trim, "volume", audio.gain, "mute", audio.muted, nullptr);
        gst_object_unref(trim);
        auto *aux = element(pipeline_, qPrintable(QStringLiteral("camera_audio_aux_%1").arg(slot - firstCamera)));
        applyAuxiliarySend(aux, slot, audio);
        gst_object_unref(aux);
        applyExtraAuxiliarySends(pipeline_, "camera_send_" + QByteArray::number(slot - firstCamera), slot, audio);
    } else if (const auto *input = mediaInput(slot); input && input->audioTrim) {
        g_object_set(input->audioTrim, "volume", input->audio.gain, "mute", input->audio.muted, nullptr);
        applyAuxiliarySend(input->auxiliaryGain, slot, input->audio);
        applyExtraAuxiliarySends(input->bin, "input_send", slot, input->audio);
    }
}

void Studio::configureInputAudio(int slot, double gain, bool muted, bool follow)
{
    auto *settings = inputAudio(slot);
    if (!settings || !std::isfinite(gain))
        return;
    const auto *media = mediaInput(slot);
    const bool nextFollow = slot != microphoneAudioSlot && !(media && media->audioOnly) && follow;
    const bool routingChanged = settings->follow != nextFollow;
    settings->gain = std::clamp(gain, 0.0, 1.0);
    settings->muted = muted;
    settings->follow = nextFollow;
    applyInputAudio(slot);
    if (pipeline_ && routingChanged)
        updateMix(mixAmount_);
    emit audioSettingsChanged();
}

GstElement *Studio::monitorTap(int slot, bool afterFader) const
{
    if (!pipeline_)
        return nullptr;
    if (slot <= auxiliaryMonitorSlot && slot > auxiliaryMonitorSlot - LiveForgeMedia::auxiliaryBusCount)
        return audioBusProcessor(1 + auxiliaryMonitorSlot - slot);
    if (slot == microphoneAudioSlot && mic_ && micState_ == tr("Live"))
        return element(pipeline_, afterFader ? "mic_program" : "mic_meter");
    if (slot == clipSource && clip_)
        return element(pipeline_, afterFader ? "clip_volume" : "clip_meter");
    if (slot >= firstCamera && slot < sceneSource && camera_[slot - firstCamera].sound)
        return element(pipeline_, qPrintable((afterFader ? QStringLiteral("camera_audio_gate_%1")
                                                        : QStringLiteral("camera_audio_meter_%1")).arg(slot - firstCamera)));
    if (const auto *input = mediaInput(slot); input && input->hasAudio() && input->decoder && input->audioMeter)
        return GST_ELEMENT(gst_object_ref(afterFader ? input->gain : input->audioMeter));
    return nullptr;
}

void Studio::listenTo(int slot, bool afterFader)
{
    if (monitor_ && monitorSource_ == slot && monitorAfterFader_ == afterFader)
        stopListening();
    else
        startMonitor(slot, afterFader, false);
}

void Studio::listenToBus(int bus)
{
    if (bus >= 1 && bus <= LiveForgeMedia::auxiliaryBusCount)
        listenTo(auxiliaryMonitorSlot - (bus - 1));
}

void Studio::listenToAuxiliary()
{
    listenTo(auxiliaryMonitorSlot);
}

QString Studio::monitorOutputName() const
{
    return monitorOutput_ ? monitorOutputName_ : tr("Default audio output");
}

QStringList Studio::monitorOutputs()
{
    return audioDeviceLabels("Audio/Sink", monitorOutputs_, tr("Default audio output"));
}

void Studio::selectMonitorOutput(int index)
{
    if (index < 0 || index > monitorOutputs_.size())
        return;
    auto *device = index > 0 ? monitorOutputs_[index - 1] : nullptr;
    if (device == monitorOutput_)
        return;
    stopListening();
    if (monitorOutput_)
        gst_object_unref(monitorOutput_);
    monitorOutput_ = device ? GST_DEVICE(gst_object_ref(device)) : nullptr;
    monitorOutputName_ = device ? gstDeviceLabel(device) : QString{};
    emit monitorChanged();
}

QVariantMap Studio::monitorDeviceAssignment() const
{
    return {{"id", monitorOutput_ ? gstDeviceId(monitorOutput_) : QString{}}, {"name", monitorOutputName_}};
}

QString Studio::monitorDeviceAssignmentIssue(const QVariantMap &assignment) const
{
    if (monitor_ && assignment != monitorDeviceAssignment())
        return tr("Stop audio monitoring before changing its output in a studio profile.");
    return {};
}

QString Studio::restoreMonitorDeviceAssignment(const QVariantMap &assignment)
{
    if (monitorDeviceAssignment() == assignment)
        return {};
    const auto id = assignment.value("id").toString();
    const auto name = assignment.value("name").toString();
    if (id.isEmpty() && name.isEmpty()) {
        selectMonitorOutput(0);
        return {};
    }
    monitorOutputs();
    const int index = id.isEmpty() ? -1 : listedDeviceIndex(monitorOutputs_, id);
    if (index < 0)
        return tr("Monitor output is unavailable: %1").arg(name);
    selectMonitorOutput(index + 1);
    return {};
}

QStringList Studio::busOutputDevices()
{
    return audioDeviceLabels("Audio/Sink", busDevices_, {}).mid(1);
}

QVariantList Studio::busDeviceRoutes() const
{
    QVariantList results;
    for (const auto &route : busOutputs_) {
        QString state;
        switch (route.output.state()) {
        case GuestReturn::State::Idle: state = tr("Idle"); break;
        case GuestReturn::State::Starting: state = tr("Starting"); break;
        case GuestReturn::State::Sending: state = tr("Sending"); break;
        case GuestReturn::State::Error: state = tr("Error"); break;
        }
        results.append(QVariantMap{{"active", route.output.active()}, {"state", state}, {"device", route.deviceName}});
    }
    return results;
}

void Studio::startBusDeviceRoute(int bus, int device)
{
    if (device >= 0 && device < busDevices_.size())
        startBusDeviceRoute(bus, busDevices_[device], {});
}

bool Studio::probeBusDeviceRoute(int bus, const QString &path)
{
    return startBusDeviceRoute(bus, nullptr, path);
}

bool Studio::startBusDeviceRoute(int bus, GstDevice *device, const QString &probePath)
{
    if (!pipeline_ || bus < 0 || bus >= int(busOutputs_.size()))
        return false;
    auto &route = busOutputs_[bus];
    if (route.output.active())
        return false;
    const auto name = device ? gstDeviceLabel(device) : probePath;
    const auto usesOutput = [&name](const auto &other) {
        return other.output.active() && other.deviceName == name;
    };
    if (std::any_of(busOutputs_.begin(), busOutputs_.end(), usesOutput)
        || std::any_of(guestRoutes_.begin(), guestRoutes_.end(), usesOutput)) {
        report(tr("Choose an output device that is not already in use by a bus or guest return."));
        return false;
    }

    route.deviceName = name;
    auto *tap = bus == 0 ? element(pipeline_, "master_meter")
                         : monitorTap(auxiliaryMonitorSlot - (bus - 1), false);
    if (tap) {
        if (route.output.start(device, probePath))
            route.output.updateSources({{bus, tap}});
        gst_object_unref(tap);
    }
    if (!route.output.active())
        report(tr("Could not start the output for %1.").arg(audioBusNames().value(bus)));
    else
        report({});
    emit busDeviceRoutesChanged();
    return route.output.active();
}

void Studio::stopBusDeviceRoute(int bus)
{
    if (bus < 0 || bus >= int(busOutputs_.size()))
        return;
    busOutputs_[bus].output.stop();
    busOutputs_[bus].deviceName.clear();
    emit busDeviceRoutesChanged();
}

void Studio::closeBusDeviceRoutes()
{
    for (auto &route : busOutputs_) {
        route.output.stop();
        route.deviceName.clear();
    }
    emit busDeviceRoutesChanged();
}

void Studio::pollBusDeviceRoutes()
{
    bool changed = false;
    for (int bus = 0; bus < int(busOutputs_.size()); ++bus) {
        auto &output = busOutputs_[bus].output;
        if (!output.poll())
            continue;
        changed = true;
        if (output.state() == GuestReturn::State::Error)
            report(tr("The output device for %1 stopped.").arg(audioBusNames().value(bus)));
    }
    if (changed)
        emit busDeviceRoutesChanged();
}

QStringList Studio::guestReturnOutputs()
{
    return audioDeviceLabels("Audio/Sink", guestOutputs_, {}).mid(1);
}

QVariantList Studio::guestReturns() const
{
    QVariantList results;
    const auto sourceLabel = [this](int slot) {
        if (slot == noAuxiliaryExclusion)
            return QString{};
        return slot == microphoneAudioSlot ? tr("Microphone") : inputName(slot);
    };
    for (const auto &route : guestRoutes_) {
        QString state;
        switch (route.output.state()) {
        case GuestReturn::State::Idle: state = tr("Idle"); break;
        case GuestReturn::State::Starting: state = tr("Starting"); break;
        case GuestReturn::State::Sending: state = tr("Sending"); break;
        case GuestReturn::State::Error: state = tr("Error"); break;
        }
        results.append(QVariantMap{{"active", route.output.active()}, {"state", state},
                                   {"error", route.output.state() == GuestReturn::State::Error},
                                   {"source", sourceLabel(route.guest.slot)},
                                   {"guestSlot", route.guest.slot}, {"shareAudioSlot", route.shareAudio.slot},
                                   {"output", route.deviceName}});
    }
    return results;
}

void Studio::startGuestReturn(int route, int exclude, int device, int shareAudio)
{
    if (device < 0 || device >= guestOutputs_.size())
        return;
    startGuestReturn(route, exclude, guestOutputs_.at(device), {}, shareAudio);
}

bool Studio::probeGuestReturn(int route, int exclude, const QString &path, int shareAudio)
{
    return startGuestReturn(route, exclude, nullptr, path, shareAudio);
}

bool Studio::assignGuestReturnShareAudio(GuestRoute &route, int guest, int shareAudio)
{
    const auto *share = mediaInput(shareAudio);
    if (shareAudio != noAuxiliaryExclusion && (shareAudio == guest || !share || !share->hasAudio())) {
        report(tr("Choose a separate screen-share audio input or leave it unset."));
        return false;
    }
    route.shareAudio = {shareAudio, share ? share->id : QString{}};
    return true;
}

bool Studio::setGuestReturnShareAudio(int index, int shareAudio)
{
    if (!pipeline_ || index < 0 || index >= int(guestRoutes_.size()))
        return false;
    auto &route = guestRoutes_[index];
    if (!route.output.active() || !assignGuestReturnShareAudio(route, route.guest.slot, shareAudio))
        return false;
    refreshGuestReturns();
    if (route.output.active())
        report({});
    return route.output.active();
}

bool Studio::startGuestReturn(int index, int exclude, GstDevice *device, const QString &probePath, int shareAudio)
{
    if (!pipeline_ || index < 0 || index >= int(guestRoutes_.size()))
        return false;
    auto &route = guestRoutes_[index];
    if (route.output.active())
        return false;
    const auto *input = mediaInput(exclude);
    if (!inputAudio(exclude) || (input && !input->hasAudio())) {
        report(tr("Choose the guest source to exclude from this return."));
        return false;
    }
    const auto output = device ? gstDeviceLabel(device) : probePath;
    const auto usesOutput = [&output](const auto &other) {
        return other.output.active() && other.deviceName == output;
    };
    if (std::any_of(guestRoutes_.begin(), guestRoutes_.end(), usesOutput)
        || std::any_of(busOutputs_.begin(), busOutputs_.end(), usesOutput)) {
        report(tr("Choose an output device that is not already in use by a bus or guest return."));
        return false;
    }
    if (!assignGuestReturnShareAudio(route, exclude, shareAudio))
        return false;
    route.guest = {exclude, input ? input->id : QString{}};
    route.deviceName = output;
    const bool started = route.output.start(device, probePath);
    if (started)
        refreshGuestReturns();
    if (route.output.active())
        report({});
    else
        report(tr("Guest return %1 could not start. Check its audio output.").arg(index + 1));
    emit guestReturnsChanged();
    return route.output.active();
}

void Studio::stopGuestReturn(int index)
{
    if (index < 0 || index >= int(guestRoutes_.size()))
        return;
    guestRoutes_[index].output.stop();
    emit guestReturnsChanged();
}

void Studio::closeGuestReturns()
{
    for (auto &route : guestRoutes_)
        route.output.stop();
    emit guestReturnsChanged();
}

void Studio::refreshGuestReturns()
{
    if (!pipeline_ || std::none_of(guestRoutes_.cbegin(), guestRoutes_.cend(),
                                  [](const auto &route) { return route.output.active(); }))
        return;
    QMap<int, GstElement *> sources;
    if (microphoneAudio_.auxiliary)
        sources.insert(microphoneAudioSlot, element(pipeline_, "mic_volume"));
    if (clipAudio_.auxiliary)
        sources.insert(clipSource, element(pipeline_, "clip_trim"));
    for (int i = 0; i < int(camera_.size()); ++i) {
        if (camera_[i].audio.auxiliary)
            sources.insert(firstCamera + i,
                           element(pipeline_, qPrintable(QStringLiteral("camera_audio_trim_%1").arg(i))));
    }
    for (const auto &input : mediaInputs_) {
        if (input->hasAudio() && input->audioTrim && input->audio.auxiliary)
            sources.insert(input->slot, GST_ELEMENT(gst_object_ref(input->audioTrim)));
    }
    const auto sourceStillAssigned = [this](const GuestRoute::Exclusion &source) {
        if (source.mediaId.isEmpty())
            return true;
        const auto *input = mediaInput(source.slot);
        return input && input->id == source.mediaId && input->hasAudio();
    };
    for (int index = 0; index < int(guestRoutes_.size()); ++index) {
        auto &route = guestRoutes_[index];
        if (!route.output.active())
            continue;
        if (!sourceStillAssigned(route.guest) || !sourceStillAssigned(route.shareAudio)) {
            route.output.stop(GuestReturn::State::Error);
            report(tr("Guest return %1 stopped because its excluded source is unavailable.").arg(index + 1));
            continue;
        }
        auto mix = sources;
        mix.remove(route.guest.slot);
        mix.remove(route.shareAudio.slot);
        route.output.updateSources(mix);
    }
    for (auto *source : sources)
        gst_object_unref(source);
    emit guestReturnsChanged();
}

void Studio::pollGuestReturns()
{
    bool changed = false;
    for (int index = 0; index < int(guestRoutes_.size()); ++index) {
        auto &returnOutput = guestRoutes_[index].output;
        if (!returnOutput.poll())
            continue;
        changed = true;
        if (returnOutput.state() == GuestReturn::State::Error)
            report(tr("Guest return %1 stopped. Check its audio output.").arg(index + 1));
    }
    if (changed)
        emit guestReturnsChanged();
}

bool Studio::probeMonitor(int slot, bool afterFader)
{
    return startMonitor(slot, afterFader, true);
}

bool Studio::probeAuxiliaryMonitor()
{
    return probeMonitor(auxiliaryMonitorSlot);
}

bool Studio::startMonitor(int slot, bool afterFader, bool probe)
{
    auto *tap = monitorTap(slot, afterFader);
    if (!tap) {
        report(tr("Load this source and enable its audio before listening."));
        return false;
    }
    closeMonitor(tr("Idle"));
    monitorPad_ = gst_element_get_static_pad(tap, "src");
    gst_object_unref(tap);
#if defined(Q_OS_LINUX)
    const auto device = QStringLiteral("pulsesink");
#elif defined(Q_OS_WIN)
    const auto device = QStringLiteral("wasapi2sink");
#else
    const auto device = QStringLiteral("autoaudiosink");
#endif
    const bool selectedDevice = !probe && monitorOutput_;
    QString graph = QStringLiteral(
        "appsrc name=listen_input format=time is-live=true do-timestamp=true block=false emit-signals=false "
        "max-bytes=0 max-buffers=16 leaky-type=downstream "
        "! audioconvert ! audioresample ! volume name=listen_volume "
        "! level name=listen_level interval=100000000 "
    );
    if (!selectedDevice)
        graph += QStringLiteral("! %1 sync=false").arg(probe ? QStringLiteral("fakesink async=false") : device);
    QString error;
    monitor_ = parse(graph, error);
    if (monitor_ && selectedDevice) {
        auto *sink = gst_device_create_element(monitorOutput_, "listen_output");
        const bool attached = sink && gst_bin_add(GST_BIN(monitor_), sink);
        if (attached) {
            auto *level = element(monitor_, "listen_level");
            if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "sync"))
                g_object_set(sink, "sync", FALSE, nullptr);
            const bool linked = gst_element_link(level, sink);
            gst_object_unref(level);
            if (!linked)
                release(monitor_);
        } else {
            if (sink)
                gst_object_unref(sink);
            release(monitor_);
        }
    }
    if (!monitor_) {
        closeMonitor(tr("Error"));
        report(tr("The selected monitoring device could not be opened."));
        return false;
    }
    auto *volume = element(monitor_, "listen_volume");
    g_object_set(volume, "volume", monitorVolume_, nullptr);
    gst_object_unref(volume);
    if (gst_element_set_state(monitor_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        closeMonitor(tr("Error"));
        report(tr("The selected monitoring device could not be opened."));
        return false;
    }
    // The nonblocking bridge keeps a failed or slow audio device off the production pipelines.
    auto *input = element(monitor_, "listen_input");
    monitorProbeId_ = gst_pad_add_probe(monitorPad_, GST_PAD_PROBE_TYPE_BUFFER,
        +[](GstPad *pad, GstPadProbeInfo *info, gpointer data) {
            auto *caps = gst_pad_get_current_caps(pad);
            if (!caps)
                return GST_PAD_PROBE_OK;
            auto *buffer = gst_buffer_copy(gst_pad_probe_info_get_buffer(info));
            GST_BUFFER_PTS(buffer) = GST_CLOCK_TIME_NONE;
            GST_BUFFER_DTS(buffer) = GST_CLOCK_TIME_NONE;
            auto *sample = gst_sample_new(buffer, caps, nullptr, nullptr);
            gst_app_src_push_sample(GST_APP_SRC(data), sample);
            gst_sample_unref(sample);
            gst_buffer_unref(buffer);
            gst_caps_unref(caps);
            return GST_PAD_PROBE_OK;
        }, input, +[](gpointer data) { gst_object_unref(data); });
    monitorSource_ = slot;
    monitorAfterFader_ = afterFader;
    monitorState_ = tr("Starting");
    monitorOpening_.start();
    emit monitorChanged();
    return true;
}

void Studio::closeMonitor(const QString &state)
{
    if (!monitor_ && !monitorPad_ && monitorState_ == state)
        return;
    if (monitorPad_) {
        if (monitorProbeId_)
            gst_pad_remove_probe(monitorPad_, monitorProbeId_);
        gst_object_unref(std::exchange(monitorPad_, nullptr));
    }
    monitorProbeId_ = 0;
    release(monitor_);
    monitorOpening_.invalidate();
    monitorSource_ = -2;
    monitorAfterFader_ = false;
    monitorState_ = state;
    monitorPeak_ = 0;
    emit monitorChanged();
    emit monitorLevelChanged();
}

void Studio::stopListening()
{
    closeMonitor(tr("Idle"));
}

void Studio::setMonitorVolume(double gain)
{
    if (!std::isfinite(gain))
        return;
    monitorVolume_ = std::clamp(gain, 0.0, 1.0);
    if (monitor_) {
        auto *volume = element(monitor_, "listen_volume");
        g_object_set(volume, "volume", monitorVolume_, nullptr);
        gst_object_unref(volume);
    }
    emit monitorChanged();
}

void Studio::pollMonitor()
{
    if (!monitor_)
        return;
    auto *tap = monitorTap(monitorSource_, monitorAfterFader_);
    auto *origin = gst_pad_get_parent_element(monitorPad_);
    const bool sameSource = tap && tap == origin;
    if (tap)
        gst_object_unref(tap);
    if (origin)
        gst_object_unref(origin);
    if (!sameSource) {
        closeMonitor(tr("Error"));
        report(tr("The monitored source is no longer available."));
        return;
    }
    while (auto *item = message(monitor_)) {
        const auto type = GST_MESSAGE_TYPE(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            gst_message_unref(item);
            closeMonitor(tr("Error"));
            report(tr("The monitoring device stopped. Check its connection."));
            return;
        }
        const auto *value = gst_message_get_structure(item);
        if (value && gst_structure_has_name(value, "level")) {
            if (monitorOpening_.isValid()) {
                monitorOpening_.invalidate();
                monitorState_ = tr("Listening");
                emit monitorChanged();
            }
            updateLevel(item, value);
        }
        gst_message_unref(item);
    }
    if (monitorOpening_.isValid() && monitorOpening_.hasExpired(5000)) {
        closeMonitor(tr("Error"));
        report(tr("The monitored source did not deliver audio in time."));
    }
}

void Studio::setMicrophone(bool enabled)
{
    if (!pipeline_ || (enabled && mic_))
        return;
    for (const char *name : {"mic_volume", "aux_mic"}) {
        auto *volume = element(pipeline_, name);
        g_object_set(volume, "mute", TRUE, nullptr);
        gst_object_unref(volume);
    }
    if (!enabled) {
        release(mic_);
        micStarting_.invalidate();
        micState_ = tr("Idle");
        applyInputAudio(microphoneAudioSlot);
        emit statusChanged();
        return;
    }
#if defined(Q_OS_LINUX)
    const auto backend = QStringLiteral("pulsesrc");
#elif defined(Q_OS_WIN)
    const auto backend = QStringLiteral("wasapi2src");
#else
    const QString backend;
#endif
    QString error;
    if (!backend.isEmpty()) {
        mic_ = parse(QStringLiteral(
            "%1 ! queue max-size-time=200000000 max-size-bytes=0 max-size-buffers=0 leaky=downstream "
            "! audioconvert ! audioresample ! %2 ! identity name=mic_counter "
            "! interaudiosink channel=lf-microphone sync=false"
        ).arg(backend, audio), error);
    }
    if (!mic_) {
        micState_ = tr("Error");
        report(tr("Audio capture is unavailable. %1").arg(error));
        return;
    }
    auto *counter = element(mic_, "mic_counter");
    g_signal_connect(counter, "handoff", G_CALLBACK(+[](GstElement *, GstBuffer *, gpointer data) {
        static_cast<std::atomic_uint *>(data)->fetch_add(1, std::memory_order_relaxed);
    }), &micBuffers_);
    gst_object_unref(counter);
    micBuffers_.store(0, std::memory_order_relaxed);
    micState_ = tr("Starting");
    micStarting_.start();
    if (gst_element_set_state(mic_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        release(mic_);
        micState_ = tr("Error");
        micStarting_.invalidate();
        report(tr("The default audio input could not start."));
    } else {
        report({});
    }
}

void Studio::pollMicrophone()
{
    if (!mic_)
        return;
    while (auto *item = message(mic_)) {
        const bool failed = GST_MESSAGE_TYPE(item) == GST_MESSAGE_ERROR
                         || GST_MESSAGE_TYPE(item) == GST_MESSAGE_EOS;
        gst_message_unref(item);
        if (failed) {
            setMicrophone(false);
            micState_ = tr("Error");
            report(tr("The default audio input disconnected."));
            return;
        }
    }
    if (!micStarting_.isValid())
        return;
    if (micBuffers_.load(std::memory_order_relaxed) > 0) {
        micStarting_.invalidate();
        micState_ = tr("Live");
        applyInputAudio(microphoneAudioSlot);
        emit statusChanged();
    } else if (micStarting_.hasExpired(7000)) {
        setMicrophone(false);
        micState_ = tr("Error");
        report(tr("The default audio input returned no samples."));
    }
}

bool Studio::joinSource(GstElement *&source, const QString &description, GstDevice *device, int cameraSlot)
{
    QString error;
    auto *candidate = parse(description, error);
    if (!candidate) {
        report(error);
        return false;
    }
    auto *capture = gst_device_create_element(device, "capture");
    auto *entry = element(candidate, "video_input");
    if (!capture || !gst_bin_add(GST_BIN(candidate), capture)) {
        if (capture)
            gst_object_unref(capture);
        gst_object_unref(entry);
        gst_object_unref(candidate);
        report(tr("Camera could not be opened."));
        return false;
    }
    auto *counter = element(candidate, "camera_counter");
    g_signal_connect(counter, "handoff", G_CALLBACK(+[](GstElement *, GstBuffer *, gpointer data) {
        static_cast<std::atomic_uint *>(data)->fetch_add(1, std::memory_order_relaxed);
    }), &camera_[cameraSlot].frames);
    gst_object_unref(counter);
    const bool linked = gst_element_link(capture, entry);
    gst_object_unref(entry);
    if (!linked) {
        gst_object_unref(candidate);
        report(tr("Camera format is unavailable."));
        return false;
    }
    release(source);
    source = candidate;
    camera_[cameraSlot].frames.store(0, std::memory_order_relaxed);
    if (gst_element_set_state(source, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        release(source);
        report(tr("Source could not be started."));
        return false;
    }
    emit statusChanged();
    return true;
}

const char *Studio::mpegDeinterlacingStage(const QUrl &url) const
{
    if (!deinterlaceAvailable_ || !url.isLocalFile())
        return "";
    const auto extension = QFileInfo(url.toLocalFile()).suffix().toLower();
    return extension == "vob" || extension == "mpg" || extension == "mpeg"
        ? "deinterlace mode=auto tff=auto ! " : "";
}

QString Studio::sourceAudioPeriodStage()
{
    // Keep decoded blocks aligned to the 10 ms receive period so a late
    // delivery does not shift the following audio by part of a period.
    if (auto *splitter = gst_element_factory_find("audiobuffersplit")) {
        gst_object_unref(splitter);
        return QStringLiteral("! audiobuffersplit output-buffer-duration=1/100 ");
    }
    return {};
}

void Studio::configureAudioDeliveryPriority(GstElement *decoder)
{
#if defined(Q_OS_WIN)
    auto *bus = gst_element_get_bus(decoder);
    gst_bus_set_sync_handler(bus, prioritizeAudioTransport, nullptr, nullptr);
    gst_object_unref(bus);
#else
    Q_UNUSED(decoder);
#endif
}

void Studio::connectClockedFileAudio(MediaInput &input)
{
    auto *clock = gst_element_get_clock(pipeline_);
    if (!clock)
        clock = gst_system_clock_obtain();
    gst_pipeline_use_clock(GST_PIPELINE(input.decoder), clock);
    gst_object_unref(clock);

    const auto name = QByteArray("input_audio_") + QByteArray::number(input.slot);
    auto *destination = GST_APP_SRC(element(input.bin, name.constData()));
    auto *track = new ClipIsoTrack(destination, GST_CLOCK_TIME_NONE, 0);
    auto *sink = element(input.decoder, "picture");
    // Feed decoded samples ahead of their presentation time. A preroll buffer
    // must wait for playback, including after a seek while paused.
    g_signal_connect_data(sink, "handoff", G_CALLBACK(+[](GstElement *, GstBuffer *buffer, GstPad *pad, gpointer data) {
        static_cast<ClipIsoTrack *>(data)->forward(pad, buffer);
    }), track, +[](gpointer data, GClosure *) { delete static_cast<ClipIsoTrack *>(data); }, GConnectFlags{});
    gst_object_unref(sink);
    qInfo() << "Local audio uses Studio timestamps on input" << input.slot;
}

GstElement *Studio::makeClip(const QUrl &url, int lane, bool trimmed, bool standby,
                            std::atomic<guint32> &sequence)
{
    const auto programAudioSink = clockedClipProgramAudio_
        ? QStringLiteral("fakesink name=clip_audio_program async=false sync=true ts-offset=-120000000")
        : QStringLiteral("interaudiosink name=clip_audio_program channel=lf-clip-%1-a async=false").arg(lane);
    QString graph = QStringLiteral(
        "%4 name=decoder caps=\"video/x-raw; audio/x-raw\" "
        "decoder. ! queue ! video/x-raw ! videoconvert ! %5videoscale add-borders=true ! videorate "
        "! %1 ! tee name=clip_video_output "
        "clip_video_output. ! queue ! intervideosink name=clip_sink channel=lf-clip-%3-v "
        "decoder. ! queue name=clip_audio_decoded ! audio/x-raw ! audioconvert ! audioresample ! %2 %6! tee name=clip_audio_output "
        "clip_audio_output. ! queue name=clip_audio_program_delivery "
        "! %7 "
    ).arg(LiveForgeMedia::clipVideoCaps(videoRate_), audio, QString::number(lane), QString::fromLatin1(LiveForgeMedia::decoder),
          QString::fromLatin1(mpegDeinterlacingStage(url)), sourceAudioPeriodStage(), programAudioSink);
    if (lane == 0 && !standby) {
        graph += QStringLiteral(
            "clip_video_output. ! queue max-size-buffers=4 leaky=downstream ! intervideosink channel=lf-clip-iso-v async=false "
            "clip_audio_output. ! queue name=clip_audio_iso_delivery "
            "! interaudiosink name=clip_audio_iso channel=lf-clip-iso-a async=false");
    }
    QString error;
    auto *candidate = parse(graph, error);
    if (!candidate) {
        if (!standby)
            report(error);
        return nullptr;
    }
    configureAudioDeliveryPriority(candidate);
    auto *decoder = element(candidate, "decoder");
    g_object_set(decoder, "uri", url.toEncoded().constData(), nullptr);
    gst_object_unref(decoder);
    const int audioLead = std::clamp(qEnvironmentVariableIntValue("LIVEFORGE_TEST_CLIP_AUDIO_LEAD_MS"), 0, 40);
    if (audioLead && !clockedClipProgramAudio_ && !trimmed && !standby) {
        auto *sink = element(candidate, "clip_audio_program");
        gst_base_sink_set_ts_offset(GST_BASE_SINK(sink), -GstClockTimeDiff(audioLead) * GstClockTimeDiff(GST_MSECOND));
        gst_object_unref(sink);
    }
    if (clockedClipProgramAudio_) {
        auto *clock = gst_system_clock_obtain();
        gst_pipeline_use_clock(GST_PIPELINE(candidate), clock);
        gst_object_unref(clock);
        const auto name = QByteArray("clip_audio_receive_") + QByteArray::number(lane);
        // The Program picture still traverses the intervideo bridge and compositor.
        constexpr GstClockTime programVideoDelay = 100 * GST_MSECOND;
        const auto track = std::make_shared<ClipIsoTrack>(GST_APP_SRC(element(pipeline_, name.constData())),
                                                         gst_element_get_base_time(pipeline_), 0, programVideoDelay);
        // Pace ahead of the mixer deadline while retaining the decoder cadence.
        gst_object_unref(forwardIsoSource(candidate, "clip_audio_program", track).first);
    }

    if (qEnvironmentVariableIsSet("LIVEFORGE_TRACE_CLIP_AUDIO")) {
        struct ClipAudioTrace {
            const char *branch;
            bool decodedQueue;
            GstClockTime lastArrival = GST_CLOCK_TIME_NONE;
        };
        for (const auto *branch : {"clip_audio_decoded", "clip_audio_output", "clip_audio_program", "clip_audio_iso"}) {
            auto *audioElement = element(candidate, branch);
            if (!audioElement)
                continue;
            auto *audioPad = gst_element_get_static_pad(audioElement, "sink");
            gst_pad_add_probe(audioPad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *pad, GstPadProbeInfo *info, gpointer data) {
                auto &trace = *static_cast<ClipAudioTrace *>(data);
                const auto now = gst_util_get_timestamp();
                const auto previous = std::exchange(trace.lastArrival, now);
                if (GST_CLOCK_TIME_IS_VALID(previous) && now - previous > 50 * GST_MSECOND) {
                    const auto pts = GST_BUFFER_PTS(GST_PAD_PROBE_INFO_BUFFER(info));
                    auto log = qInfo();
                    log << "Clip audio delivery gap" << trace.branch << "ms" << (now - previous) / GST_MSECOND
                        << "PTS ms" << (GST_CLOCK_TIME_IS_VALID(pts) ? qint64(pts / GST_MSECOND) : -1);
                    if (trace.decodedQueue) {
                        if (auto *queue = gst_pad_get_parent_element(pad)) {
                            guint64 queued = 0;
                            g_object_get(queue, "current-level-time", &queued, nullptr);
                            gst_object_unref(queue);
                            log << "queued ms" << queued / GST_MSECOND;
                        }
                    }
                }
                return GST_PAD_PROBE_OK;
            }, new ClipAudioTrace{branch, qstrcmp(branch, "clip_audio_decoded") == 0},
                +[](gpointer data) { delete static_cast<ClipAudioTrace *>(data); });
            gst_object_unref(audioPad);
            gst_object_unref(audioElement);
        }
    }

    if (lane == 0 && !standby && qEnvironmentVariableIntValue("LIVEFORGE_TRACE_CLIP_ISO_VIDEO") == 1)
        watchVideoMarker(candidate, "clip_sink", "sink", "ISO", "clip-decoder", QPointF(.5, .5));
    auto *sink = element(candidate, "clip_sink");
    bool overrideVideoLead = false;
    const auto requestedVideoLead = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CLIP_VIDEO_LEAD_MS", &overrideVideoLead);
    // Give the Program compositor time to sample the decoded picture from the Clip bridge.
    constexpr int defaultClipVideoLeadMs = 20;
    const auto videoLead = overrideVideoLead ? requestedVideoLead : defaultClipVideoLeadMs;
    if (!trimmed && !standby && videoLead > 0)
        gst_base_sink_set_ts_offset(GST_BASE_SINK(sink), -GstClockTimeDiff(videoLead) * GstClockTimeDiff(GST_MSECOND));
    if (trimmed && !standby)
        g_object_set(sink, "show-preroll-frame", FALSE, nullptr);
    auto *pad = gst_element_get_static_pad(sink, "sink");
    auto *pictureTime = new std::atomic<GstClockTime>{GST_CLOCK_TIME_NONE};
    g_object_set_data_full(G_OBJECT(candidate), clipPictureTimeKey, pictureTime,
                          +[](gpointer data) { delete static_cast<std::atomic<GstClockTime> *>(data); });
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *, gpointer data) {
        static_cast<std::atomic<GstClockTime> *>(data)->store(gst_util_get_timestamp(), std::memory_order_relaxed);
        return GST_PAD_PROBE_OK;
    }, pictureTime, nullptr);
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, +[](
        GstPad *pad, GstPadProbeInfo *info, gpointer) {
        if (GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_EOS) {
            auto *sink = gst_pad_get_parent_element(pad);
            if (sink) {
                gst_element_post_message(sink, gst_message_new_application(
                    GST_OBJECT(sink), gst_structure_new_empty("liveforge-clip-ended")));
                gst_object_unref(sink);
            }
        }
        return GST_PAD_PROBE_OK;
    }, nullptr, nullptr);
    struct ClipReady {
        std::atomic<guint32> *seek;
        bool ready;
        bool waitForFirstRender;
    };
    auto *ready = new ClipReady{&sequence, !trimmed, trimmed && !standby};
    gst_pad_add_probe(pad, GstPadProbeType(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM), +[](
        GstPad *pad, GstPadProbeInfo *info, gpointer data) {
        auto &ready = *static_cast<ClipReady *>(data);
        if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
            auto *event = gst_pad_probe_info_get_event(info);
            if (GST_EVENT_TYPE(event) == GST_EVENT_SEGMENT) {
                const auto expected = ready.seek->load(std::memory_order_acquire);
                ready.ready = ready.ready || (expected != GST_SEQNUM_INVALID && gst_event_get_seqnum(event) == expected);
            }
            return GST_PAD_PROBE_OK;
        }
        if (!ready.ready || std::exchange(ready.waitForFirstRender, false))
            return GST_PAD_PROBE_OK;
        auto *sink = gst_pad_get_parent_element(pad);
        if (sink) {
            gst_element_post_message(sink, gst_message_new_application(
                GST_OBJECT(sink), gst_structure_new_empty("liveforge-clip-frame")));
            gst_object_unref(sink);
        }
        return GST_PAD_PROBE_REMOVE;
    }, ready, +[](gpointer data) { delete static_cast<ClipReady *>(data); });
    gst_object_unref(pad);
    gst_object_unref(sink);
    return candidate;
}

bool Studio::seekClip(GstElement *clip, const ClipRange &range, std::atomic<guint32> &sequence)
{
    auto *seek = gst_event_new_seek(1.0, GST_FORMAT_TIME,
        GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
        GST_SEEK_TYPE_SET, range.inMs * qint64(GST_MSECOND),
        range.outMs >= 0 ? GST_SEEK_TYPE_SET : GST_SEEK_TYPE_NONE,
        range.outMs >= 0 ? range.outMs * qint64(GST_MSECOND) : -1);
    sequence.store(gst_event_get_seqnum(seek), std::memory_order_release);
    // The linked video sink routes the seek for media with a video track alone.
    auto *picture = element(clip, "clip_sink");
    const bool accepted = gst_element_send_event(picture, seek);
    gst_object_unref(picture);
    return accepted;
}

void Studio::loadClip(const QUrl &url)
{
    if (playlistRunning_ || isoActive(clipSource)) {
        report(tr("Stop the playlist or clip ISO before opening a new clip."));
        return;
    }
    if (!pipeline_ || !url.isLocalFile() || !QFileInfo(url.toLocalFile()).isFile()) {
        report(tr("Select an existing local video."));
        return;
    }
    const bool programAudio = clipAudio_.program && !clipAudio_.follow && clipAudio_.gain > 0.0;
    const bool auxiliaryAudio = auxiliaryOnAir(clipSource, clipAudio_);
    if (sourceOnAir(clipSource) || (clip_ && !clipAudio_.muted && (programAudio || auxiliaryAudio))) {
        report(tr("Remove the clip from Program and recording audio before replacing it."));
        return;
    }
    openClip(url);
}

void Studio::openClip(const QUrl &url)
{
    const bool trimmed = pendingPlaylistSeek_.has_value();
    auto *candidate = makeClip(url, clipLane_, trimmed, false, playlistSeekSequence_);
    if (!candidate)
        return;
    release(clip_);
    clip_ = candidate;
    if (gst_element_set_state(clip_, trimmed ? GST_STATE_PAUSED : GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        release(clip_);
        report(tr("Source could not be started."));
        return;
    }
    if (!playlistRunning_)
        clipPath_ = url.toLocalFile();
    addBuiltInInput(2);
    sourceState_ = tr("Clip loading");
    updateMix(1);
    emit statusChanged();
}

QVariantList Studio::rundownCueTargets(bool audio) const
{
    QVariantList targets;
    const auto append = [&](int slot, const QString &label) {
        const auto id = playlistSourceIdentity(slot);
        if (!id.isEmpty())
            targets.append(QVariantMap{{"id", id}, {"name", label}, {"slot", slot}});
    };
    if (audio) {
        targets.append(QVariantMap{{"id", "master"}, {"name", tr("Program master")}, {"slot", -2}});
        for (const auto &entry : audioChannels()) {
            const auto channel = entry.toMap();
            if (channel.value("hasAudio", true).toBool())
                append(channel.value("slot").toInt(), channel.value("name").toString());
        }
        return targets;
    }
    for (int slot = 0; slot < sceneSource; ++slot) {
        if (slot != clipSource)
            append(slot, inputName(slot));
    }
    for (int index : sceneOrder_)
        append(sceneSlots[index], inputName(sceneSlots[index]));
    for (const auto &input : mediaInputs_) {
        if (input->bin && !input->audioOnly)
            append(input->slot, input->name);
    }
    return targets;
}

int Studio::rundownCueTarget(const QString &id, bool audio) const
{
    for (const auto &value : rundownCueTargets(audio)) {
        const auto target = value.toMap();
        if (target.value("id") == id)
            return target.value("slot").toInt();
    }
    return -3;
}

QVariantMap Studio::playlistCue(int index) const
{
    if (index < 0 || index >= playlist_.size() || !playlist_[index].cue)
        return {};
    return Rundown::toJson(*playlist_[index].cue).toVariantMap();
}

bool Studio::setPlaylistCue(int index, const QVariantMap &settings)
{
    const auto cue = Rundown::cueFromJson(QJsonObject::fromVariantMap(settings));
    if (!cue || (index == -1 && playlist_.size() >= playlistLimit)
        || (index != -1 && (!canEditPlaylistClip(index) || !playlist_[index].cue)))
        return false;
    if (index == -1) {
        playlist_.append(PlaylistEntry{{}, {}, QUuid::createUuid().toString(QUuid::WithoutBraces), cue});
    } else {
        playlist_[index].cue = cue;
        playlistCueStates_.remove(playlist_[index].id);
    }
    emit playlistChanged();
    return true;
}

QString Studio::playlistCueName(const PlaylistEntry &entry) const
{
    if (!entry.cue)
        return QFileInfo(entry.path).fileName();
    const auto &cue = *entry.cue;
    const auto targetName = [this, &cue](bool audio) {
        const int slot = rundownCueTarget(cue.target, audio);
        if (slot == -3)
            return tr("Unavailable source");
        if (cue.target == "master")
            return tr("Program master");
        return slot == microphoneAudioSlot ? tr("Microphone") : inputName(slot);
    };
    switch (cue.type) {
    case Rundown::CueType::Take:
        if (!cue.durationMs)
            return tr("Cut to %1").arg(targetName(false));
        return tr("Take %1 (%2)").arg(targetName(false), cue.style);
    case Rundown::CueType::Overlay:
        return (cue.enabled ? tr("Take overlay %1") : tr("Hide overlay %1")).arg(cue.channel + 1);
    case Rundown::CueType::Audio:
        return cue.enabled ? tr("Mute %1").arg(targetName(true))
                           : tr("Set %1 to %2%").arg(targetName(true)).arg(qRound(cue.gain * 100));
    case Rundown::CueType::Wait:
        return tr("Wait");
    }
    return {};
}

QVariantList Studio::playlistCueStates() const
{
    QVariantList states;
    for (const auto &entry : playlist_)
        states.append(playlistCueStates_.value(entry.id));
    return states;
}

void Studio::setPlaylistCueState(const PlaylistEntry &entry, const QString &state)
{
    playlistCueStates_.insert(entry.id, state);
}

bool Studio::playlistCueAvailable(const Rundown::Cue &cue) const
{
    switch (cue.type) {
    case Rundown::CueType::Take:
        return rundownCueTarget(cue.target, false) != -3
            && (cue.style != "stinger" || (stingerAsset_ && stingerBin_));
    case Rundown::CueType::Audio: return rundownCueTarget(cue.target, true) != -3;
    case Rundown::CueType::Overlay: return !cue.enabled || !overlays_[cue.channel].cue.empty();
    case Rundown::CueType::Wait: return true;
    }
    return false;
}

bool Studio::runPlaylistCue(const Rundown::Cue &cue)
{
    if (!playlistCueAvailable(cue))
        return false;
    switch (cue.type) {
    case Rundown::CueType::Take: {
        const int target = rundownCueTarget(cue.target, false);
        return target == program_ || beginTake(target, cue.durationMs, cue.style);
    }
    case Rundown::CueType::Audio: {
        if (cue.target == "master") {
            masterMuted_ = cue.enabled;
            setGain(cue.gain);
        } else {
            const int slot = rundownCueTarget(cue.target, true);
            configureInputAudio(slot, cue.gain, cue.enabled, inputAudio(slot)->follow);
        }
        return true;
    }
    case Rundown::CueType::Overlay:
        if (cue.enabled) {
            if (!stageOverlayChannel(cue.channel))
                return false;
            playlistOverlay_ = overlays_[cue.channel].cue;
            emit overlayChannelsChanged();
        } else {
            hideOverlayChannel(cue.channel);
        }
        return true;
    case Rundown::CueType::Wait:
        return true;
    }
    return false;
}

void Studio::cancelPlaylistCue()
{
    if (!playlistCueClock_.isValid())
        return;
    playlistCueClock_.invalidate();
    const auto &cue = *playlist_[playlistIndex_].cue;
    if (cue.type == Rundown::CueType::Overlay && cue.enabled) {
        auto &channel = overlays_[cue.channel];
        if (channel.pending && channel.pending->cue == playlistOverlay_) {
            closeOverlayFeed(channel.pending);
            updateSceneActivity();
            emit overlayChannelsChanged();
        }
    }
}

void Studio::pollPlaylistCue()
{
    if (!playlistCueClock_.isValid())
        return;
    const auto &cue = *playlist_[playlistIndex_].cue;
    bool completed = true;
    if (cue.type == Rundown::CueType::Wait) {
        if (!playlistCueClock_.hasExpired(cue.durationMs))
            return;
        if (!checkpointPlaylistTake()) {
            endPlaylist(blackSource, false);
            return;
        }
    } else if (cue.type == Rundown::CueType::Take) {
        if (transitioning())
            return;
    } else if (cue.type == Rundown::CueType::Overlay && cue.enabled) {
        const auto &channel = overlays_[cue.channel];
        if (channel.pending && channel.pending->cue == playlistOverlay_)
            return;
        completed = channel.live && channel.live->cue == playlistOverlay_;
    }
    finishPlaylistClip(completed);
}

QStringList Studio::playlistNames() const
{
    QStringList names;
    for (const auto &entry : playlist_)
        names.append(playlistCueName(entry));
    return names;
}

void Studio::probeNextPlaylistDuration()
{
    if (playlistRunning_)
        return;
    QSet<QString> paths;
    for (const auto &entry : playlist_)
        paths.insert(entry.path);
    for (auto it = playlistMediaDurations_.begin(); it != playlistMediaDurations_.end();) {
        if (paths.contains(it.key()))
            ++it;
        else
            it = playlistMediaDurations_.erase(it);
    }
    if (!playlistDurationPath_.isEmpty())
        return;
    const auto pending = std::find_if(playlist_.cbegin(), playlist_.cend(), [this](const auto &entry) {
        return !entry.cue && !playlistMediaDurations_.contains(entry.path);
    });
    if (pending == playlist_.cend())
        return;
    playlistDurationPath_ = pending->path;
    playlistDurationProbe_.setFuture(QtConcurrent::run([path = playlistDurationPath_]() -> qint64 {
        if (!QFileInfo(path).isFile())
            return -1;
        auto *discoverer = gst_discoverer_new(3 * GST_SECOND, nullptr);
        if (!discoverer)
            return -1;
        const auto uri = QUrl::fromLocalFile(path).toEncoded();
        auto *media = gst_discoverer_discover_uri(discoverer, uri.constData(), nullptr);
        qint64 result = -1;
        if (media) {
            const auto duration = gst_discoverer_info_get_duration(media);
            auto *streams = gst_discoverer_info_get_video_streams(media);
            if (streams && gst_discoverer_info_get_result(media) == GST_DISCOVERER_OK
                && GST_CLOCK_TIME_IS_VALID(duration) && duration > 0)
                result = qint64(duration / GST_MSECOND);
            gst_discoverer_stream_info_list_free(streams);
            gst_discoverer_info_unref(media);
        }
        g_object_unref(discoverer);
        return result;
    }));
}

qint64 Studio::playlistDuration(const PlaylistEntry &entry) const
{
    if (entry.cue)
        return entry.cue->durationMs > 0 ? entry.cue->durationMs : -1;
    const auto duration = playlistMediaDurations_.value(entry.path, -1);
    if (duration < 0)
        return -1;
    const auto end = entry.range.outMs >= 0 ? std::min(duration, entry.range.outMs) : duration;
    return std::max(qint64(0), end - entry.range.inMs);
}

QVariantList Studio::playlistDurations() const
{
    QVariantList durations;
    for (const auto &entry : playlist_)
        durations.append(playlistDuration(entry));
    return durations;
}

void Studio::readPlayingDuration(GstElement *clip, const PlaylistEntry &entry)
{
    if (playlistMediaDurations_.value(entry.path, -1) >= 0)
        return;
    auto *picture = element(clip, "clip_sink");
    gint64 duration = -1;
    const bool known = gst_element_query_duration(picture, GST_FORMAT_TIME, &duration);
    gst_object_unref(picture);
    if (known && duration > 0) {
        playlistMediaDurations_.insert(entry.path, qint64(duration) / qint64(GST_MSECOND));
        emit playlistDurationsChanged();
    }
}

int Studio::nextPlaylistIndex() const
{
    if (!playlistRunning_ || playlist_.isEmpty())
        return -1;
    const int next = playlistIndex_ + 1;
    if (next < playlist_.size())
        return next;
    const bool hasTimedItem = std::any_of(playlist_.cbegin(), playlist_.cend(), [](const auto &entry) {
        return !entry.cue || entry.cue->durationMs > 0;
    });
    return playlistRepeat_ && hasTimedItem ? 0 : -1;
}

QString Studio::nextPlaylistStatus() const
{
    switch (preload_.state) {
    case PreloadState::Idle: return {};
    case PreloadState::Preparing: return tr("Preparing");
    case PreloadState::Ready: return tr("Ready");
    case PreloadState::Unavailable: return tr("Unavailable");
    }
    return {};
}

void Studio::clearNextPlaylistClip()
{
    release(preload_.pipeline);
    preload_.started.invalidate();
    preload_.index = -1;
    if (std::exchange(preload_.state, PreloadState::Idle) != PreloadState::Idle)
        emit nextPlaylistStatusChanged();
}

void Studio::prepareNextPlaylistClip()
{
    const int index = nextPlaylistIndex();
    if (index < 0 || playlistStarting_.isValid() || playlist_[index].cue) {
        if (rundownPreloadId_.isEmpty())
            clearNextPlaylistClip();
        return;
    }
    preparePlaylistClip(index);
}

void Studio::preparePlaylistClip(int index)
{
    const auto &entry = playlist_.at(index);
    if (entry.cue) {
        clearNextPlaylistClip();
        return;
    }
    if (preload_.index == index && preload_.entry == entry)
        return;
    clearNextPlaylistClip();
    preload_.index = index;
    preload_.entry = entry;
    preload_.needsSeek = entry.range.trimmed();
    preload_.hasFrame = false;
    preload_.prerolled = false;
    preload_.seekSequence.store(GST_SEQNUM_INVALID, std::memory_order_relaxed);
    const QFileInfo file(entry.path);
    if (file.isFile() && file.isReadable()) {
        preload_.pipeline = makeClip(QUrl::fromLocalFile(file.filePath()), 1 - clipLane_,
                                    preload_.needsSeek, true, preload_.seekSequence);
    }
    if (preload_.pipeline
        && gst_element_set_state(preload_.pipeline, GST_STATE_PAUSED) != GST_STATE_CHANGE_FAILURE) {
        preload_.started.start();
        preload_.state = PreloadState::Preparing;
    } else {
        release(preload_.pipeline);
        preload_.state = PreloadState::Unavailable;
    }
    emit nextPlaylistStatusChanged();
}

void Studio::pollNextPlaylistClip()
{
    if (!preload_.pipeline)
        return;
    bool failed = false;
    while (auto *item = message(preload_.pipeline)) {
        const auto type = GST_MESSAGE_TYPE(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            failed = true;
        } else if (type == GST_MESSAGE_ASYNC_DONE && GST_MESSAGE_SRC(item) == GST_OBJECT(preload_.pipeline)) {
            if (std::exchange(preload_.needsSeek, false))
                failed = !seekClip(preload_.pipeline, preload_.entry.range, preload_.seekSequence);
            else
                preload_.prerolled = true;
        } else if (type == GST_MESSAGE_APPLICATION) {
            const auto *data = gst_message_get_structure(item);
            preload_.hasFrame |= gst_structure_has_name(data, "liveforge-clip-frame");
            failed = gst_structure_has_name(data, "liveforge-clip-ended");
        }
        gst_message_unref(item);
        if (failed)
            break;
    }
    if (failed || (preload_.started.isValid() && preload_.started.hasExpired(7000))) {
        release(preload_.pipeline);
        preload_.started.invalidate();
        preload_.state = PreloadState::Unavailable;
        emit nextPlaylistStatusChanged();
    } else if (preload_.state == PreloadState::Preparing && preload_.hasFrame && preload_.prerolled) {
        preload_.started.invalidate();
        preload_.state = PreloadState::Ready;
        readPlayingDuration(preload_.pipeline, preload_.entry);
        emit nextPlaylistStatusChanged();
    }
}

void Studio::selectClipLane(int lane)
{
    const auto name = QByteArray("sink_") + QByteArray::number(lane);
    for (const auto *selectorName : {"clip_video_lanes", "clip_audio_lanes"}) {
        auto *selector = element(pipeline_, selectorName);
        auto *pad = gst_element_get_static_pad(selector, name.constData());
        g_object_set(selector, "active-pad", pad, nullptr);
        gst_object_unref(pad);
        gst_object_unref(selector);
    }
    clipLane_ = lane;
}

QVariantList Studio::rehearsePlaylist(int index) const
{
    QVariantList actions;
    if (index < 0 || index >= playlist_.size())
        return actions;
    bool hasTimedItem = false;
    const qsizetype first = playlistRepeat_ ? 0 : index;
    for (qsizetype row = first; row < playlist_.size(); ++row) {
        const auto &entry = playlist_.at(row);
        if (entry.cue) {
            const bool available = playlistCueAvailable(*entry.cue);
            hasTimedItem |= available && entry.cue->durationMs > 0;
            if (row >= index)
                actions.append(QVariantMap{{"action", playlistCueName(entry)}, {"skipped", !available},
                                           {"durationMs", playlistDuration(entry)}});
            continue;
        }
        const QFileInfo file(entry.path);
        const bool available = file.isFile() && file.isReadable();
        hasTimedItem |= available;
        if (row < index)
            continue;
        actions.append(QVariantMap{
            {"action", available ? tr("Play clip") : tr("Skip unreadable file")},
            {"name", file.fileName()}, {"path", file.absoluteFilePath()}, {"skipped", !available},
            {"inMs", entry.range.inMs}, {"outMs", entry.range.outMs}, {"durationMs", playlistDuration(entry)}
        });
    }
    QString end = playlistRestoreProgram_ ? tr("Return to previous Program source") : tr("End on black");
    if (playlistRepeat_ && hasTimedItem)
        end = tr("Repeat from the first clip");
    actions.append(QVariantMap{{"action", end}});
    if (!playlistFallbackId_.isEmpty()) {
        const auto *fallback = playlistFallback();
        actions.append(QVariantMap{{"action", tr("Fallback if no clip can play")},
                                   {"name", fallback ? fallback->name : tr("Missing fallback source")},
                                   {"path", fallback ? fallback->path : QString{}},
                                   {"skipped", playlistFallbackSource() < 0}});
    }
    return actions;
}

void Studio::appendPlaylist(const QList<QUrl> &urls)
{
    for (const auto &url : urls) {
        if (playlist_.size() >= playlistLimit) {
            report(tr("A playlist can contain up to %1 clips.").arg(playlistLimit));
            break;
        }
        if (url.isLocalFile())
            playlist_.append(PlaylistEntry{url.toLocalFile(), {}, QUuid::createUuid().toString(QUuid::WithoutBraces)});
    }
    emit playlistChanged();
}

bool Studio::canEditPlaylistClip(int index) const
{
    return index >= 0 && index < playlist_.size() && (!playlistRunning_ || index > playlistIndex_);
}

bool Studio::validClipRange(const ClipRange &range)
{
    constexpr auto maxMs = std::numeric_limits<gint64>::max() / qint64(GST_MSECOND);
    return range.inMs >= 0 && range.inMs <= maxMs
        && (range.outMs == -1 || (range.outMs > range.inMs && range.outMs <= maxMs));
}

QVariantMap Studio::playlistRange(int index) const
{
    if (index < 0 || index >= playlist_.size() || playlist_[index].cue)
        return {};
    const auto &range = playlist_.at(index).range;
    return {{"inMs", range.inMs}, {"outMs", range.outMs}};
}

bool Studio::setPlaylistRange(int index, qint64 inMs, qint64 outMs)
{
    const ClipRange range{inMs, outMs};
    if (!canEditPlaylistClip(index) || playlist_[index].cue || !validClipRange(range))
        return false;
    playlist_[index].range = range;
    emit playlistChanged();
    return true;
}

void Studio::movePlaylistClip(int from, int to)
{
    if (!canEditPlaylistClip(from) || !canEditPlaylistClip(to))
        return;
    playlist_.move(from, to);
    emit playlistChanged();
}

void Studio::removePlaylistClip(int index)
{
    if (!canEditPlaylistClip(index))
        return;
    playlistCueStates_.remove(playlist_[index].id);
    playlist_.removeAt(index);
    emit playlistChanged();
}

void Studio::setPlaylistRepeat(bool repeat)
{
    playlistRepeat_ = repeat;
    emit playlistChanged();
}

void Studio::setPlaylistRestoreProgram(bool restore)
{
    if (playlistRestoreProgram_ == restore)
        return;
    playlistRestoreProgram_ = restore;
    emit playlistChanged();
}

const Studio::MediaInput *Studio::playlistFallback() const
{
    const auto found = std::find_if(mediaInputs_.cbegin(), mediaInputs_.cend(), [this](const auto &input) {
        return input->id == playlistFallbackId_ && input->canBePlaylistFallback();
    });
    return found == mediaInputs_.cend() ? nullptr : found->get();
}

int Studio::playlistFallbackSource() const
{
    const auto *fallback = playlistFallback();
    return fallback && fallback->playlistFallbackReady() ? fallback->slot : -1;
}

int Studio::startPlaylistFallback()
{
    const int slot = playlistFallbackSource();
    const auto *fallback = mediaInput(slot);
    // Keep a preloaded video on its existing lane and resume it from its cue.
    if (fallback && !fallback->image && fallback->paused && fallback->state != tr("Ended"))
        playInput(slot, true);
    return slot;
}

void Studio::setPlaylistFallbackId(const QString &id)
{
    if (playlistFallbackId_ == id)
        return;
    if (!id.isEmpty() && std::none_of(mediaInputs_.cbegin(), mediaInputs_.cend(), [&id](const auto &input) {
        return input->id == id && input->canBePlaylistFallback();
    }))
        return;
    playlistFallbackId_ = id;
    const auto *fallback = playlistFallback();
    if (fallback && !fallback->image && fallback->loaded && !mediaInputOnAir(*fallback)) {
        if (fallback->state == tr("Ended"))
            stopInput(fallback->slot);
        else if (!fallback->paused)
            playInput(fallback->slot, false);
    }
    emit playlistChanged();
}

QString Studio::playlistSourceIdentity(int slot) const
{
    if (const auto *entry = mediaInput(slot))
        return entry->id;
    const int index = sceneIndex(slot);
    if (index >= 0)
        return scenes_[index].id;
    if (slot >= firstCamera && slot < sceneSource)
        return camera_[slot - firstCamera].pipeline ? camera_[slot - firstCamera].key : QString{};
    return QString::number(slot);
}

void Studio::takePlaylistSource(int index)
{
    fadeTarget_ = index;
    finishTake();
}

void Studio::startPlaylist(int index)
{
    if (!pipeline_ || playlistRunning_ || transitioning() || index < 0 || index >= playlist_.size())
        return;
    if (isoActive(clipSource)) {
        report(tr("Stop the clip ISO before starting the playlist."));
        return;
    }
    if (rundownArmed_ && rundownSaved()) {
        if (!lockRundownExecution()) {
            report(rundownStatus());
            return;
        }
        auto next = rundownExecution_;
        next.nextClip = playlist_[index].id;
        if (!saveRundownExecution(next)) {
            report(rundownStatus());
            return;
        }
        rundownTracking_ = true;
        rundownResume_ = false;
    }
    beginPlaylist(index);
}

bool Studio::rundownCanTake() const
{
    return pipeline_ && !transitioning() && !isoActive(clipSource);
}

void Studio::beginPlaylist(int index)
{
    if (!playlistRunning_) {
        playlistPreviousSource_ = program_;
        playlistPreviousIdentity_ = playlistSourceIdentity(program_);
    }
    playlistRunning_ = true;
    // Playlist clips retain their segment timing through trims and scheduled takes.
    clipClockCorrection_.store(false, std::memory_order_relaxed);
    playlistStarting_.invalidate();
    cancelPlaylistCue();
    playlistCueStates_.clear();
    rundownPreloadId_.clear();
    playlistFailures_ = 0;
    playlistSkipped_ = 0;
    playlistIndex_ = index - 1;
    setTone(false);
    advancePlaylist();
}

void Studio::nextPlaylistClip()
{
    const int next = nextPlaylistIndex();
    if (next < 0 || next == playlistIndex_ || transitioning())
        return;
    const bool waitCue = playlistCueClock_.isValid() && playlist_[playlistIndex_].cue->type == Rundown::CueType::Wait;
    if ((playlistStarting_.isValid() || waitCue) && !checkpointPlaylistTake())
        return;
    cancelPlaylistCue();
    finishPlaylistClip(true, true);
}

void Studio::stopPlaylist()
{
    endPlaylist(blackSource);
}

void Studio::endPlaylist(int source, bool clearCheckpoint)
{
    if (!playlistRunning_)
        return;
    if (std::exchange(rundownTracking_, false) && clearCheckpoint && !rundownExecution_.nextClip.isEmpty()) {
        auto next = rundownExecution_;
        next.nextClip.clear();
        if (!saveRundownExecution(next))
            report(rundownStatus());
    }
    playlistStarting_.invalidate();
    cancelPlaylistCue();
    if (playlistIndex_ >= 0 && playlistCueStates_.value(playlist_[playlistIndex_].id) == tr("Active"))
        setPlaylistCueState(playlist_[playlistIndex_], tr("Stopped"));
    pendingPlaylistSeek_.reset();
    playlistRunning_ = false;
    clipClockCorrection_.store(true, std::memory_order_relaxed);
    playlistIndex_ = -1;
    takePlaylistSource(source);
    release(clip_);
    clearNextPlaylistClip();
    selectClipLane(0);
    sourceState_ = tr("No clip");
    emit playlistChanged();
    emit statusChanged();
}

void Studio::advancePlaylist()
{
    pendingPlaylistSeek_.reset();
    playlistSeekSequence_.store(GST_SEQNUM_INVALID, std::memory_order_relaxed);
    while (playlistFailures_ < playlist_.size()) {
        const int next = nextPlaylistIndex();
        if (next < 0)
            break;
        if (next == 0 && playlistIndex_ >= 0)
            playlistCueStates_.clear();
        playlistIndex_ = next;

        const auto &entry = playlist_.at(playlistIndex_);
        if (entry.cue) {
            clearNextPlaylistClip();
            if (entry.cue->type != Rundown::CueType::Wait && !checkpointPlaylistTake()) {
                endPlaylist(blackSource, false);
                return;
            }
            if (runPlaylistCue(*entry.cue)) {
                setPlaylistCueState(entry, tr("Active"));
                playlistCueClock_.start();
                emit playlistChanged();
                return;
            }
            setPlaylistCueState(entry, tr("Skipped"));
            ++playlistFailures_;
            ++playlistSkipped_;
            continue;
        }
        setPlaylistCueState(entry, tr("Active"));
        const QFileInfo file(entry.path);
        const bool prepared = preload_.index == next && preload_.entry == entry;
        if (prepared && preload_.state == PreloadState::Ready) {
            // Preroll may be several seconds old when a scheduled start takes the prepared clip.
            auto *pictureTime = static_cast<std::atomic<GstClockTime> *>(
                g_object_get_data(G_OBJECT(preload_.pipeline), clipPictureTimeKey));
            pictureTime->store(gst_util_get_timestamp(), std::memory_order_relaxed);
            if (gst_element_set_state(preload_.pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE) {
                if (!checkpointPlaylistTake()) {
                    endPlaylist(blackSource, false);
                    return;
                }
                auto *previous = clip_;
                clip_ = std::exchange(preload_.pipeline, nullptr);
                selectClipLane(1 - clipLane_);
                clearNextPlaylistClip();
                sourceState_ = tr("Clip playing");
                takePlaylistSource(clipSource);
                release(previous);
                emit playlistChanged();
                emit statusChanged();
                return;
            }
            clearNextPlaylistClip();
        } else if ((!prepared || preload_.state != PreloadState::Unavailable) && file.isFile() && file.isReadable()) {
            const int fallback = playlistFailures_ > 0 ? startPlaylistFallback() : -1;
            takePlaylistSource(fallback >= 0 ? fallback : blackSource);
            release(clip_);
            clearNextPlaylistClip();
            if (entry.range.trimmed())
                pendingPlaylistSeek_ = entry.range;
            openClip(QUrl::fromLocalFile(file.filePath()));
            if (clip_) {
                if (playlistSkipped_ > 0)
                    report(tr("Playlist skipped %1 unavailable clips.").arg(playlistSkipped_));
                playlistStarting_.start();
                emit playlistChanged();
                return;
            }
            pendingPlaylistSeek_.reset();
        }
        setPlaylistCueState(entry, tr("Skipped"));
        ++playlistFailures_;
        ++playlistSkipped_;
    }
    const int previous = playlistPreviousSource_;
    const bool restore = playlistRestoreProgram_ && !playlistPreviousIdentity_.isEmpty()
        && sceneSourceAvailable(previous) && !usesSource(previous, clipSource)
        && playlistSourceIdentity(previous) == playlistPreviousIdentity_;
    const int fallback = playlistFailures_ > 0 ? startPlaylistFallback() : -1;
    if (fallback >= 0) {
        endPlaylist(fallback);
        report(tr("Playlist stopped. Fallback on Program: %1.").arg(inputName(fallback)));
        return;
    }
    endPlaylist(restore ? previous : blackSource);
    report(playlistSkipped_ > 0 ? tr("Playlist stopped. Skipped %1 unavailable clips.").arg(playlistSkipped_)
                                : tr("Playlist finished."));
}

void Studio::finishPlaylistClip(bool success, bool skipped)
{
    setPlaylistCueState(playlist_[playlistIndex_], success && !skipped ? tr("Done") : tr("Skipped"));
    playlistCueClock_.invalidate();
    if (success)
        playlistFailures_ = 0;
    else {
        ++playlistFailures_;
        ++playlistSkipped_;
    }
    playlistStarting_.invalidate();
    advancePlaylist();
}

namespace {
GList *enumerateCameras()
{
#if defined(Q_OS_LINUX)
    // Probe video hardware directly. PipeWire discovery can wait on an absent session.
    auto *provider = gst_device_provider_factory_get_by_name("v4l2deviceprovider");
    auto *found = provider ? gst_device_provider_get_devices(provider) : nullptr;
    if (provider)
        gst_object_unref(provider);
#else
    auto *monitor = gst_device_monitor_new();
    gst_device_monitor_add_filter(monitor, "Video/Source", nullptr);
    auto *found = gst_device_monitor_get_devices(monitor);
    gst_object_unref(monitor);
#endif
    return found;
}

QString cameraKey(GstDevice *device)
{
    auto *properties = gst_device_get_properties(device);
    if (!properties)
        return {};
    QString key;
#if defined(Q_OS_LINUX)
    const auto path = QString::fromUtf8(gst_structure_get_string(properties, "device.path"));
    const auto node = QFileInfo(path).canonicalFilePath();
    if (!node.isEmpty()) {
        for (const auto &directory : {QStringLiteral("/dev/v4l/by-id"), QStringLiteral("/dev/v4l/by-path")}) {
            for (const auto &alias : QDir(directory).entryInfoList(QDir::Files | QDir::System, QDir::Name)) {
                if (alias.isSymLink() && alias.canonicalFilePath() == node) {
                    key = QStringLiteral("v4l2:") + alias.absoluteFilePath();
                    break;
                }
            }
            if (!key.isEmpty())
                break;
        }
    }
#else
    for (const char *field : {"device.path", "device.strid", "device.symbolic-link"}) {
        if (const auto *value = gst_structure_get_string(properties, field)) {
            key = QStringLiteral("gst:") + QString::fromUtf8(value);
            break;
        }
    }
#endif
    gst_structure_free(properties);
    return key;
}

}

QStringList Studio::cameras()
{
    for (auto *device : devices_)
        gst_object_unref(device);
    devices_.clear();
    auto *found = enumerateCameras();
    QStringList names;
    for (auto *entry = found; entry; entry = entry->next) {
        auto *device = GST_DEVICE(entry->data);
        devices_.append(device);
        auto *name = gst_device_get_display_name(device);
        names.append(QString::fromUtf8(name));
        g_free(name);
    }
    g_list_free(found);
    return names;
}

QStringList Studio::cameraAudioDevices()
{
    return audioDeviceLabels("Audio/Source", audioDevices_, tr("No camera audio"));
}

QVariantList Studio::cameraInputs() const
{
    QVariantList result;
    for (const auto &camera : camera_) {
        const auto state = camera.pipeline ? (camera.opening.isValid() ? tr("Connecting") : tr("Ready")) :
            camera.name.isEmpty() ? tr("Unassigned") :
            camera.key.isEmpty() ? tr("Unavailable") : tr("Reconnecting");
        result.append(QVariantMap{{"slot", firstCamera + int(result.size())}, {"name", camera.name},
                                  {"state", state}, {"audioName", camera.soundName}});
    }
    return result;
}

QVariantList Studio::cameraAssignments() const
{
    QVariantList assignments;
    for (const auto &camera : camera_) {
        assignments.append(QVariantMap{{"videoId", camera.key}, {"videoName", camera.name},
                                       {"audioId", camera.soundId}, {"audioName", camera.soundName}});
    }
    return assignments;
}

QString Studio::cameraAssignmentsIssue(const QVariantList &assignments)
{
    if (assignments.size() != qsizetype(camera_.size()))
        return tr("The profile must include both camera slots.");
    const auto first = assignments[0].toMap();
    const auto second = assignments[1].toMap();
    for (const auto &field : {QStringLiteral("videoId"), QStringLiteral("audioId")}) {
        if (!first.value(field).toString().isEmpty() && first.value(field) == second.value(field))
            return tr("A device is assigned to both camera slots.");
    }
    const auto current = cameraAssignments();
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        if (current[slot] != assignments[slot] && !checkCameraEdit(slot))
            return tr("Take the affected cameras off Program and stop their ISO recordings before importing.");
    }
    return {};
}

QStringList Studio::restoreCameraAssignments(const QVariantList &assignments)
{
    const auto current = cameraAssignments();
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        const auto before = current[slot].toMap();
        const auto saved = assignments[slot].toMap();
        if (before.value("videoId") != saved.value("videoId") || before.value("videoName") != saved.value("videoName")) {
            clearCamera(slot);
            camera_[slot].key = saved.value("videoId").toString();
            camera_[slot].name = saved.value("videoName").toString();
        } else if (before.value("audioId") != saved.value("audioId")) {
            stopCameraAudio(slot);
        }
    }
    retryCameraConnections(true);

    cameraAudioDevices();
    QStringList issues;
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        const auto saved = assignments[slot].toMap();
        const auto videoName = saved.value("videoName").toString();
        if (!videoName.isEmpty() && !camera_[slot].pipeline)
            issues.append(tr("Camera %1 is unavailable: %2").arg(slot + 1).arg(videoName));
        const auto audioId = saved.value("audioId").toString();
        if (audioId.isEmpty() || audioId == camera_[slot].soundId)
            continue;
        const int index = camera_[slot].pipeline ? listedDeviceIndex(audioDevices_, audioId) : -1;
        if (index >= 0)
            assignCameraAudio(slot, index + 1);
        if (audioId != camera_[slot].soundId)
            issues.append(tr("Camera %1 audio needs to be assigned: %2").arg(slot + 1).arg(saved.value("audioName").toString()));
    }
    emit cameraInputsChanged();
    return issues;
}

bool Studio::assignCameraAudio(int slot, int device)
{
    if (!pipeline_ || slot < 0 || slot >= int(camera_.size()) || device < 0 || device > audioDevices_.size())
        return false;
    auto &camera = camera_[slot];
    if (device == 0) {
        stopCameraAudio(slot);
        return true;
    }
    if (!camera.pipeline) {
        report(tr("Assign a camera before adding its audio."));
        return false;
    }
    auto *selected = audioDevices_[device - 1];
    const auto name = gstDeviceLabel(selected);
    const auto id = gstDeviceId(selected);
    if (camera.sound && camera.soundId == id)
        return true;
    if (camera_[1 - slot].sound && camera_[1 - slot].soundId == id) {
        report(tr("This audio device is already assigned to the other camera."));
        return false;
    }

    QString error;
    auto *candidate = parse(QStringLiteral(
        "queue name=capture_in max-size-time=200000000 max-size-bytes=0 max-size-buffers=0 leaky=downstream "
        "! audioconvert ! audioresample ! %1 ! identity name=camera_sound_counter signal-handoffs=true "
        "! tee name=camera_audio_output "
        "camera_audio_output. ! queue ! interaudiosink channel=lf-camera-audio-%2 sync=false async=false "
        "camera_audio_output. ! queue ! interaudiosink channel=lf-camera-iso-audio-%2 sync=false async=false"
    ).arg(audio, QString::number(slot)), error);
    auto *source = gst_device_create_element(selected, "capture");
    if (!candidate || !source || !gst_bin_add(GST_BIN(candidate), source)) {
        if (source)
            gst_object_unref(source);
        if (candidate)
            gst_object_unref(candidate);
        report(tr("Could not open the camera audio device."));
        return false;
    }
    auto *entry = element(candidate, "capture_in");
    const bool linked = gst_element_link(source, entry);
    gst_object_unref(entry);
    if (!linked) {
        gst_object_unref(candidate);
        report(tr("The camera audio device has an unsupported format."));
        return false;
    }
    release(camera.sound);
    camera.soundName.clear();
    camera.sound = candidate;
    camera.soundBuffers.store(0, std::memory_order_relaxed);
    auto *counter = element(candidate, "camera_sound_counter");
    g_signal_connect(counter, "handoff", G_CALLBACK(+[](GstElement *, GstBuffer *, gpointer data) {
        static_cast<std::atomic_uint *>(data)->fetch_add(1, std::memory_order_relaxed);
    }), &camera.soundBuffers);
    gst_object_unref(counter);
    if (gst_element_set_state(camera.sound, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        stopCameraAudio(slot);
        report(tr("The camera audio device could not start."));
        return false;
    }
    camera.soundName = name;
    camera.soundId = id;
    applyInputAudio(firstCamera + slot);
    updateCameraAudio(slot);
    emit cameraInputsChanged();
    report({});
    return true;
}

void Studio::updateCameraAudio(int slot)
{
    const auto &camera = camera_[slot];
    auto *gate = element(pipeline_, qPrintable(QStringLiteral("camera_audio_gate_%1").arg(slot)));
    const auto gain = audioFollowGain(firstCamera + slot, camera.audio.follow, mixAmount_);
    g_object_set(gate, "mute", !camera.sound || !camera.pipeline || !camera.audio.program || gain == 0.0, "volume", gain, nullptr);
    gst_object_unref(gate);
}

void Studio::stopCameraAudio(int slot)
{
    auto &camera = camera_[slot];
    release(camera.sound);
    camera.soundName.clear();
    camera.soundId.clear();
    camera.soundBuffers.store(0, std::memory_order_relaxed);
    camera.audio.peak = 0.0;
    if (pipeline_)
        updateCameraAudio(slot);
    emit cameraInputsChanged();
}

void Studio::pollCameraAudio(int slot)
{
    auto &camera = camera_[slot];
    while (camera.sound) {
        auto *item = message(camera.sound);
        if (!item)
            return;
        const auto type = GST_MESSAGE_TYPE(item);
        gst_message_unref(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            stopCameraAudio(slot);
            report(tr("Audio disconnected from %1.").arg(inputName(firstCamera + slot)));
        }
    }
}

bool Studio::checkCameraEdit(int slot)
{
    if (!pipeline_ || slot < 0 || slot >= int(camera_.size()))
        return false;
    if (isoActive(firstCamera + slot)) {
        report(tr("Stop this camera's ISO before changing the assignment."));
        return false;
    }
    if (sourceOnAir(firstCamera + slot)
        || (camera_[slot].sound && auxiliaryOnAir(firstCamera + slot, camera_[slot].audio))) {
        report(tr("Remove the camera from Program and recording audio before changing the assignment."));
        return false;
    }
    return true;
}

bool Studio::loadCamera(int index, int slot)
{
    if (index < 0 || index >= devices_.size() || !checkCameraEdit(slot))
        return false;
    auto *device = devices_[index];
    addBuiltInInput(slot + 3);
    const auto key = cameraKey(device);
    auto &camera = camera_[slot];
    if (!key.isEmpty() && camera_[1 - slot].key == key) {
        report(tr("This camera is already assigned to the other slot."));
        return false;
    }
    if (camera.pipeline && !key.isEmpty() && camera.key == key)
        return true;
    if (camera.sound)
        stopCameraAudio(slot);
    const bool loaded = connectCamera(device, slot, key);
    if (loaded)
        report({});
    return loaded;
}

bool Studio::connectCamera(GstDevice *device, int slot, const QString &key)
{
    auto &camera = camera_[slot];
    const bool loaded = joinSource(camera.pipeline, QStringLiteral(
        "queue name=video_input ! decodebin ! videoconvert ! videoscale add-borders=true ! videorate "
        "! %1 ! identity name=camera_counter signal-handoffs=true ! tee name=camera_video_output "
        "camera_video_output. ! queue ! intervideosink channel=lf-camera-%2 "
        "camera_video_output. ! queue max-size-buffers=4 leaky=downstream ! intervideosink channel=lf-camera-iso-%2 async=false"
    ).arg(LiveForgeMedia::videoCaps(videoRate_), QString::number(slot)), device, slot);
    if (loaded) addBuiltInInput(slot + firstCamera);
    if (loaded || !camera.pipeline) {
        auto *name = gst_device_get_display_name(device);
        camera.name = QString::fromUtf8(name);
        g_free(name);
        camera.key = key;
        camera.sinceFrame.invalidate();
        camera.observedFrames = 0;
        if (loaded)
            camera.opening.start();
        else
            camera.opening.invalidate();
        updateCameraAudio(slot);
        emit cameraInputsChanged();
    }
    return loaded;
}

void Studio::retryCameraConnections(bool immediately)
{
    if (!pipeline_ || (!immediately && lastCameraScan_.isValid() && !lastCameraScan_.hasExpired(2500)))
        return;
    if (std::none_of(camera_.begin(), camera_.end(), [](const auto &camera) {
        return !camera.pipeline && !camera.key.isEmpty();
    })) {
        return;
    }
    lastCameraScan_.start();
    auto *found = enumerateCameras();
    for (auto *entry = found; entry; entry = entry->next) {
        auto *device = GST_DEVICE(entry->data);
        const auto key = cameraKey(device);
        if (key.isEmpty())
            continue;
        for (int slot = 0; slot < int(camera_.size()); ++slot) {
            if (!camera_[slot].pipeline && camera_[slot].key == key)
                connectCamera(device, slot, key);
        }
    }
    for (auto *entry = found; entry; entry = entry->next)
        gst_object_unref(entry->data);
    g_list_free(found);
}

void Studio::clearCamera(int slot)
{
    if (!checkCameraEdit(slot))
        return;
    if (preview_ == firstCamera + slot)
        select(blackSource);
    auto &camera = camera_[slot];
    stopCameraAudio(slot);
    release(camera.pipeline);
    camera.name.clear();
    camera.key.clear();
    camera.issue.clear();
    camera.opening.invalidate();
    camera.sinceFrame.invalidate();
    camera.frames.store(0, std::memory_order_relaxed);
    report({});
    emit cameraInputsChanged();
}

bool Studio::requestCameraProbeInterruption(int slot)
{
    auto *capture = camera_.at(slot).pipeline;
    return capture && gst_element_post_message(capture, gst_message_new_eos(GST_OBJECT(capture)));
}

void Studio::loadOverlay(const QUrl &url)
{
    if (!pipeline_ || !url.isLocalFile())
        return;
    if (overlayState_ == tr("Graphic on air")) {
        report(tr("Hide the on-air graphic before replacing it."));
        return;
    }
    const auto path = url.toLocalFile();
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "html" || suffix == "htm") {
        startBrowser(path);
        return;
    }
    QImage image(path);
    if (image.isNull()) {
        report(tr("The graphic could not be opened."));
        return;
    }
    stopBrowser();
    if (!pushGraphic(image)) {
        report(tr("The graphic could not be queued."));
        return;
    }
    overlayLoaded_ = true;
    overlayPath_ = path;
    setOverlay(false);
    report({});
}

bool Studio::pushGraphic(const QImage &image)
{
    if (!pipeline_)
        return false;
    QImage canvas(1920, 1080, QImage::Format_ARGB32);
    canvas.fill(Qt::transparent);
    const auto scaled = image.scaled(canvas.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32);
    const int x = (canvas.width() - scaled.width()) / 2;
    const int y = (canvas.height() - scaled.height()) / 2;
    for (int row = 0; row < scaled.height(); ++row)
        std::memcpy(canvas.scanLine(y + row) + x * 4, scaled.constScanLine(row), scaled.width() * 4);
    if (!queueGraphic(pipeline_, "graphic", canvas, videoRate_))
        return false;
    emit graphicPreview(canvas.scaled(640, 360, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    return true;
}

void Studio::setTelestratorLive(bool live)
{
    if (!pipeline_ || telestratorLive_ == live)
        return;
    if (live) {
        if (telestratorCanvas_.isNull()) {
            telestratorCanvas_ = QImage(telestratorSize, QImage::Format_ARGB32);
            telestratorCanvas_.fill(Qt::transparent);
        }
        if (!queueGraphic(pipeline_, "telestrator_image", telestratorCanvas_, videoRate_)) {
            report(tr("The telestrator layer could not be started."));
            return;
        }
    }
    auto *gate = element(pipeline_, "telestrator_gate");
    g_object_set(gate, "drop", !live, nullptr);
    gst_object_unref(gate);
    auto *mix = element(pipeline_, "mix");
    setPadAlpha(mix, blackoutPad + int(sceneSlots.size()), live ? 1.0 : 0.0);
    gst_object_unref(mix);
    telestratorDirty_ = false;
    telestratorLive_ = live;
    emit telestratorLiveChanged();
}

void Studio::drawTelestratorStroke(QPointF from, QPointF to, qreal thickness, const QColor &color, bool erase)
{
    if (!telestratorLive_ || !std::isfinite(thickness) || !color.isValid()
        || !std::isfinite(from.x()) || !std::isfinite(from.y())
        || !std::isfinite(to.x()) || !std::isfinite(to.y()))
        return;
    const auto pixel = [](QPointF point) {
        return QPointF(std::clamp(point.x(), 0.0, 1.0) * (telestratorSize.width() - 1),
                       std::clamp(point.y(), 0.0, 1.0) * (telestratorSize.height() - 1));
    };
    QPainter painter(&telestratorCanvas_);
    painter.setRenderHint(QPainter::Antialiasing);
    if (erase)
        painter.setCompositionMode(QPainter::CompositionMode_Clear);
    const auto width = std::clamp(thickness, 2.0, 80.0) / 2;
    const auto start = pixel(from);
    const auto end = pixel(to);
    if (start == end) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(start, width / 2, width / 2);
    } else {
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(start, end);
    }
    telestratorDirty_ = true;
}

void Studio::clearTelestrator()
{
    if (telestratorCanvas_.isNull())
        return;
    telestratorCanvas_.fill(Qt::transparent);
    telestratorDirty_ = telestratorLive_;
}

bool Studio::htmlAvailable() const
{
    return BrowserRenderer::available();
}

void Studio::startBrowser(const QString &path)
{
    stopBrowser();
    overlayLoaded_ = false;
    emit graphicPreview({});
    overlayPath_ = path;
    overlayState_ = tr("Loading HTML");
    report({});
    browser_.start(QUrl::fromLocalFile(path));
}

void Studio::stopBrowser()
{
    browser_.stop();
}

void Studio::browserFailed(const QString &reason)
{
    if (overlayLoaded_)
        setOverlay(false);
    stopBrowser();
    overlayLoaded_ = false;
    overlayState_ = tr("Graphic error");
    emit graphicPreview({});
    report(reason);
}


void Studio::setOverlay(bool visible)
{
    if (!pipeline_ || !overlayLoaded_)
        return;
    auto *compositor = element(pipeline_, "mix");
    setPadAlpha(compositor, overlayPad, visible ? 1 : 0);
    gst_object_unref(compositor);
    overlayState_ = visible ? tr("Graphic on air") : tr("Graphic ready");
    emit statusChanged();
}

QString Studio::projectName() const
{
    if (!hasProject())
        return recoveredProject_ ? tr("Recovered project") : tr("Untitled project");
    const QFileInfo file(projectUrl_.toLocalFile());
    if (file.suffix() == "previous")
        return tr("%1 · Previous revision").arg(QFileInfo(file.completeBaseName()).completeBaseName());
    return file.completeBaseName();
}

void Studio::saveCurrentProject()
{
    if (hasProject())
        saveProject(projectUrl_);
}

void Studio::openPreviousProject()
{
    if (!hasProject())
        return;
    const auto path = projectUrl_.toLocalFile() + ".previous";
    if (!QFileInfo(path).isFile()) {
        report(tr("This project has no previous revision yet."));
        return;
    }
    if (readProject(QUrl::fromLocalFile(path), false, false))
        resetProjectBaseline();
}

void Studio::enableProjectRecovery()
{
    if (!pipeline_ || recoveryLock_)
        return;
    savedProject_ = serializeProject();
    trackProjectChanges_ = true;
    const auto location = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const auto folder = QDir(location).filePath(QStringLiteral("recovery"));
    if (location.isEmpty() || !QDir().mkpath(folder)) {
        report(tr("The project recovery folder is unavailable."));
        return;
    }
    recoveryPath_ = QDir(folder).filePath(QStringLiteral("project.lfproject"));
    auto lock = std::make_unique<QLockFile>(recoveryPath_ + ".lock");
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        report(tr("Automatic project recovery is unavailable in this window."));
        return;
    }
    recoveryLock_ = std::move(lock);
    recoveryPending_ = QFileInfo::exists(recoveryPath_);
    connect(&recoveryTimer_, &QTimer::timeout, this, &Studio::autosaveProject);
    recoveryTimer_.start(5000);
    emit recoveryChanged();
}

bool Studio::projectHasChanges() const
{
    return trackProjectChanges_ && serializeProject() != savedProject_;
}

void Studio::autosaveProject()
{
    if (!recoveryLock_ || recoveryPending_)
        return;
    const auto data = serializeProject();
    if (data == savedProject_ && lastDraft_.isEmpty())
        return;
    if (data != savedProject_ && data == lastDraft_)
        return;
    const bool saved = data == savedProject_
        ? QFile::remove(recoveryPath_) || !QFileInfo::exists(recoveryPath_)
        : data.size() <= projectSizeLimit && writeProjectFile(recoveryPath_, data);
    if (!saved) {
        if (!recoveryFailed_)
            report(tr("The project recovery copy could not be updated. Save the project manually."));
        recoveryFailed_ = true;
        return;
    }
    recoveryFailed_ = false;
    lastDraft_ = data == savedProject_ ? QByteArray{} : data;
}

void Studio::resetProjectBaseline()
{
    if (!trackProjectChanges_)
        return;
    savedProject_ = serializeProject();
    autosaveProject();
}

void Studio::restoreProjectDraft()
{
    if (!recoveryPending_ || !readProject(QUrl::fromLocalFile(recoveryPath_), true))
        return;
    lastDraft_ = serializeProject();
    recoveryPending_ = false;
    emit recoveryChanged();
}

void Studio::discardProjectDraft()
{
    if (!recoveryPending_)
        return;
    if (!QFile::remove(recoveryPath_) && QFileInfo::exists(recoveryPath_)) {
        report(tr("The recovery copy could not be discarded."));
        return;
    }
    recoveryPending_ = false;
    emit recoveryChanged();
}

QByteArray Studio::serializeProject(const QDir *projectFolder, bool disarmRundown,
                                    const std::function<QString(const QString &)> &mapAsset) const
{
    const auto relative = [projectFolder, &mapAsset](const QString &path) {
        if (path.isEmpty())
            return path;
        return mapAsset ? mapAsset(path) : projectFolder ? projectFolder->relativeFilePath(path) : path;
    };
    QJsonArray playlist;
    const bool hasFallback = !playlistFallbackId_.isEmpty();
    const bool hasColor = std::any_of(scenes_.cbegin(), scenes_.cend(), [](const auto &scene) {
        return !scene.id.isEmpty() && std::any_of(scene.colors.cbegin(), scene.colors.cend(), [](const auto &color) {
            return color != LayerColor{};
        });
    });
    const bool hasChroma = std::any_of(scenes_.cbegin(), scenes_.cend(), [](const auto &scene) {
        return !scene.id.isEmpty() && std::any_of(scene.chroma.cbegin(), scene.chroma.cend(), [](const auto &key) {
            return key != LayerChroma{};
        });
    });
    const bool hasLuma = std::any_of(scenes_.cbegin(), scenes_.cend(), [](const auto &scene) {
        return !scene.id.isEmpty() && std::any_of(scene.chroma.cbegin(), scene.chroma.cend(), [](const auto &key) {
            return key.mode == lumaKeyMode;
        });
    });
    bool processingUsed = masterProcessing_ != AudioProcessing::defaults();
    bool routingUsed = false;
    bool preFaderUsed = false;
    bool channelMatrixUsed = false;
    bool extraSendsUsed = false;
    bool independentAuxiliaryRoutes = false;
    QJsonArray busNames;
    for (const auto &name : auxiliaryBusNames_)
        busNames.append(name);
    const bool customBusNames = std::any_of(auxiliaryBusNames_.begin(), auxiliaryBusNames_.end(),
                                            [](const auto &name) { return !name.isEmpty(); });
    const bool customBusChannelMatrices = std::any_of(audioBusChannelMatrices_.begin(), audioBusChannelMatrices_.end(),
        [](int matrix) { return matrix != AudioProcessing::identityMatrix; });
    for (const auto &settings : audioSettings()) {
        const auto audio = settings.toMap();
        processingUsed = processingUsed || audio.value("processing").toMap() != AudioProcessing::defaults();
        routingUsed = routingUsed || !audio.value("program", true).toBool();
        preFaderUsed = preFaderUsed || audio.value("auxiliaryPreFader").toBool();
        extraSendsUsed = extraSendsUsed || audio.value("extraAuxiliarySends").toInt() != 0;
        independentAuxiliaryRoutes = independentAuxiliaryRoutes || audio.contains("auxiliaryRoutes");
        channelMatrixUsed = channelMatrixUsed
            || audio.value("channelMatrix", AudioProcessing::identityMatrix).toInt() != AudioProcessing::identityMatrix;
    }
    bool lutUsed = false;
    for (const auto &scene : scenes_) for (const auto &color : scene.colors) lutUsed = lutUsed || !color.lutPath.isEmpty();
    const bool extendedTransitions = !stingerPath_.isEmpty() || !overlayPreferences_.isEmpty()
        || (transitionStyle_ != "fade" && transitionStyle_ != "merge") || transitionDirection_ != "left";
    const bool planned = rundownArmed_ || !rundownStarts_.isEmpty() || rundownTracking_ || hasFallback || hasColor || hasChroma || processingUsed || routingUsed || preFaderUsed || channelMatrixUsed || extraSendsUsed || independentAuxiliaryRoutes || customBusNames || lutUsed || transitionStyle_ != "fade" || extendedTransitions;
    int projectVersion = planned ? rundownProjectVersion : legacyProjectVersion;
    if (hasLuma)
        projectVersion = lumaProjectVersion;
    else if (hasChroma)
        projectVersion = chromaProjectVersion;
    else if (hasColor)
        projectVersion = colorProjectVersion;
    else if (hasFallback)
        projectVersion = fallbackProjectVersion;
    if (projectVersion == legacyProjectVersion && std::any_of(playlist_.begin(), playlist_.end(),
        [](const auto &entry) { return entry.range.trimmed(); }))
        projectVersion = trimProjectVersion;
    QJsonArray inputs;
    bool inputDelayUsed = false;
    bool documentsUsed = false;
    bool webDataUsed = false;
    bool webDataFeedUsed = false;
    bool customNetworkRetryUsed = false;
    for (const auto &input : mediaInputs_) {
        const auto address = mediaUrl(*input);
        QJsonObject entry{{"slot", input->slot}, {"id", input->id}, {"name", input->name},
                          {"path", address.isLocalFile() ? relative(input->path) : input->path},
                          {"loaded", input->loaded},
                          {"audioOnly", input->audioOnly},
                          {"loop", input->loop},
                          {"audio", QJsonObject::fromVariantMap(audioValues(input->audio))},
                          {"kind", input->solidColor.isValid() ? "color" : !input->audioDevice.isEmpty() ? "audio-capture" : input->screen ? "screen" : input->network ? "network" :
                                   input->web ? "web" : input->image ? "image" : "video"}};
        if (mapAsset && (input->network || (input->web && !address.isLocalFile()))) {
            entry.insert("kind", "video");
            entry.insert("path", QStringLiteral("missing/remote-%1.mp4").arg(input->slot));
            entry.insert("name", tr("Remote source %1").arg(input->slot));
        }
        if (!mapAsset && input->network && input->networkRetryLimit >= 0) {
            entry.insert("networkRetryLimit", input->networkRetryLimit);
            customNetworkRetryUsed = true;
        }
        if (input->screen)
            entry.insert("showCursor", input->screenCursor);
        if (!input->webData.isEmpty()) {
            entry.insert("webData", QJsonDocument::fromJson(input->webData).object());
            webDataUsed = true;
        }
        const auto &feed = input->webDataFeed;
        if (!mapAsset && !feed.url.isEmpty()) {
            QJsonObject definition{
                {feed.url.isLocalFile() ? "file" : "url", feed.url.isLocalFile()
                    ? relative(feed.url.toLocalFile()) : feed.url.toString(QUrl::FullyEncoded)},
                {"format", feed.csv ? "csv" : "json"}};
            if (!feed.fields.isEmpty())
                definition.insert("fields", feed.fields);
            entry.insert("webDataFeed", definition);
            webDataFeedUsed = true;
        }
        if (input->videoDelayMs > 0) {
            entry.insert("videoDelayMs", input->videoDelayMs);
            inputDelayUsed = true;
        }
        if (input->image && isPdfFile(input->path)) {
            entry.insert("documentPage", input->documentPage);
            documentsUsed = true;
        }
        if (!input->files.isEmpty()) {
            QJsonArray files;
            for (int index = 0; index < input->files.size(); ++index)
                files.append(QJsonObject{{"path", relative(input->files[index])}, {"seconds", input->imageSeconds.value(index, 5)}});
            entry.insert("sequenceKind", input->sequenceKind);
            entry.insert("files", files);
            entry.insert("itemIndex", input->itemIndex);
        }
        inputs.append(entry);
    }
    const auto serializeScene = [this, &relative](const SceneEntry &entry) {
        const auto &composition = entry.composition;
        auto settings = QJsonObject::fromVariantMap(sceneValues(composition));
        const auto storeSource = [this](QJsonObject &item, int slot, const QString &field, int fallback,
                                        const QString &inputId, const QString &sceneId) {
            const int nested = sceneIndex(slot);
            if (nested >= 0) {
                item.insert(field, fallback);
                item.insert(sceneId, scenes_[nested].id);
            } else if (const auto *input = mediaInput(slot)) {
                item.insert(inputId, input->id);
            }
        };
        storeSource(settings, composition.background, "background", blackSource, "backgroundInputId", "backgroundSceneId");
        storeSource(settings, composition.inset, "inset", -1, "insetInputId", "insetSceneId");
        QJsonArray layers;
        const auto values = layerValues(entry.layers);
        for (qsizetype i = 0; i < values.size(); ++i) {
            auto item = QJsonObject::fromVariantMap(values[i].toMap());
            storeSource(item, entry.layers[i].source, "source", -1, "inputId", "sceneId");
            layers.append(item);
        }
        QJsonArray transforms;
        for (const auto &transform : entry.transforms)
            transforms.append(QJsonObject::fromVariantMap(transform.values()));
        QJsonArray layerIds;
        for (const auto &id : entry.layerIds) layerIds.append(id);
        QJsonObject serialized{{"layerIds", layerIds}, {"scene", settings}, {"extraLayers", layers}, {"transforms", transforms}};
        if (std::any_of(entry.colors.cbegin(), entry.colors.cend(), [](const auto &color) { return color != LayerColor{}; })) {
            QJsonArray colors;
            for (const auto &color : entry.colors) {
                auto fields = QJsonObject::fromVariantMap(color.values());
                fields["lutPath"] = relative(color.lutPath);
                colors.append(fields);
            }
            serialized.insert("colors", colors);
        }
        if (std::any_of(entry.chroma.cbegin(), entry.chroma.cend(), [](const auto &key) { return key != LayerChroma{}; })) {
            QJsonArray keys;
            for (const auto &key : entry.chroma)
                keys.append(QJsonObject::fromVariantMap(key.values()));
            serialized.insert("chroma", keys);
        }
        return serialized;
    };
    const auto first = serializeScene(scenes_[0]);
    QJsonArray sceneCollection;
    for (const int index : sceneOrder_) {
        auto item = serializeScene(scenes_[index]);
        item.insert("id", scenes_[index].id);
        item.insert("name", scenes_[index].name);
        item.insert("slot", sceneSlots[index]);
        sceneCollection.append(item);
    }
    const int previewScene = sceneIndex(preview_);
    QJsonArray cameraAssignments;
    for (const auto &camera : camera_) {
        if (camera.key.isEmpty())
            cameraAssignments.append(QJsonValue::Null);
        else
            cameraAssignments.append(QJsonObject{{"id", camera.key}, {"name", camera.name}});
    }
    if (processingUsed || lutUsed || transitionStyle_ != "fade") projectVersion = productionProjectVersion;
    if (extendedTransitions) projectVersion = transitionProjectVersion;
    if (routingUsed) projectVersion = routingProjectVersion;
    if (preFaderUsed) projectVersion = auxiliaryTapProjectVersion;
    if (channelMatrixUsed) projectVersion = channelMatrixProjectVersion;
    if (extraSendsUsed || customBusNames) projectVersion = auxiliaryBusesProjectVersion;
    if (independentAuxiliaryRoutes) projectVersion = auxiliaryRoutesProjectVersion;
    if (customBusChannelMatrices) projectVersion = busChannelMatrixProjectVersion;
    if (inputDelayUsed) projectVersion = videoDelayProjectVersion;
    if (documentsUsed) projectVersion = documentProjectVersion;
    if (CanvasFinish::anyEnabled(inputCanvases_)) projectVersion = canvasFinishProjectVersion;
    if (usesInputCamera(inputCanvases_)) projectVersion = inputCameraProjectVersion;
    if (webDataUsed) projectVersion = webDataProjectVersion;
    if (const auto *fallback = playlistFallback(); fallback && !fallback->image)
        projectVersion = videoFallbackProjectVersion;
    if (customNetworkRetryUsed || rundownHoldOnOpen_)
        projectVersion = channelRecoveryProjectVersion;
    if (std::any_of(playlist_.cbegin(), playlist_.cend(), [](const auto &entry) { return entry.cue.has_value(); }))
        projectVersion = rundownCueProjectVersion;
    if (std::any_of(scenes_.cbegin(), scenes_.cend(), [](const auto &scene) {
        return !scene.id.isEmpty() && std::any_of(scene.chroma.cbegin(), scene.chroma.cend(),
            [](const auto &key) { return key.despill != 0; });
    }))
        projectVersion = despillProjectVersion;
    const bool customInternalRoutes = std::any_of(internalRoutes_.cbegin(), internalRoutes_.cend(), [](const auto &route) {
        return route != InternalRoute{};
    });
    if (customInternalRoutes)
        projectVersion = internalRoutesProjectVersion;
    if (webDataFeedUsed)
        projectVersion = webDataFeedProjectVersion;
    if (enabledBuiltInInputs_ != QList<int>{0, 1, 2, 3, 4} || sceneOrder_.isEmpty()
        || std::any_of(mediaInputs_.cbegin(), mediaInputs_.cend(), [](const auto &input) { return input->solidColor.isValid(); }))
        projectVersion = inputLifecycleProjectVersion;
    const bool storesRundown = projectVersion >= rundownProjectVersion;
    for (const auto &entry : playlist_) {
        if (entry.cue) {
            playlist.append(QJsonObject{{"id", entry.id}, {"cue", Rundown::toJson(*entry.cue)}});
            continue;
        }
        const auto path = relative(entry.path);
        if (storesRundown) {
            playlist.append(QJsonObject{{"id", entry.id}, {"path", path},
                                       {"inMs", entry.range.inMs}, {"outMs", entry.range.outMs}});
        } else if (entry.range.trimmed()) {
            playlist.append(QJsonObject{{"path", path}, {"inMs", entry.range.inMs}, {"outMs", entry.range.outMs}});
        } else {
            playlist.append(path);
        }
    }
    QJsonObject project{{"schemaVersion", projectVersion},
                        {"audioMixer", QJsonObject{
                            {"masterGain", masterGain_}, {"masterMuted", masterMuted_},
                            {"processing", QJsonObject::fromVariantMap(masterProcessing_)},
                            {"clip", QJsonObject::fromVariantMap(audioValues(clipAudio_))},
                            {"microphone", QJsonObject::fromVariantMap(audioValues(microphoneAudio_))},
                            {"cameraA", QJsonObject::fromVariantMap(audioValues(camera_[0].audio))},
                            {"cameraB", QJsonObject::fromVariantMap(audioValues(camera_[1].audio))},
                        }},
                        {"cameraAssignments", cameraAssignments},
                        {"extraLayers", first.value("extraLayers")},
                        {"inputs", inputs},
                        {"inputFraming", QJsonObject::fromVariantMap(inputFraming_)},
                        {"inputCanvases", QJsonObject::fromVariantMap(inputCanvases_)},
                        {"inputOverlayChannels", QJsonObject::fromVariantMap(overlayPreferences_)},
                        {"overlays", saveOverlayChannels()},
                        {"scene", first.value("scene")},
                        {"scenes", sceneCollection},
                        {"secondScene", serializeScene(scenes_[1])},
                        {"auxiliaryClip", auxiliaryClip()},
                        {"auxiliaryMic", auxiliaryMic()},
                        {"fadeMilliseconds", configuredFadeMilliseconds_},
                        {"transitionStyle", transitionStyle_},
                        {"transitionDirection", transitionDirection_},
                        {"stinger", QJsonObject{{"file", relative(stingerPath_)}, {"cutMs", stingerCutMs_}, {"volume", stingerVolume_}}},
                        {"blackoutAudio", blackoutAudio_},
                        {"playlist", playlist},
                        {"playlistRepeat", playlistRepeat_},
                        {"clipLoop", clipLoop_},
                        {"preview", previewScene > 1 ? blackSource : preview_},
                        {"clip", relative(clipPath_)},
                        {"graphic", relative(overlayPath_)}};
    if (projectVersion >= inputLifecycleProjectVersion)
        project.insert("enabledBuiltInInputs", QJsonArray::fromVariantList(enabledBuiltInInputs()));
    QJsonObject sourceNames;
    for (int slot = clipSource; slot < int(builtInInputNames_.size()); ++slot) {
        if (!builtInInputNames_[slot].isEmpty())
            sourceNames.insert(QString::number(slot), builtInInputNames_[slot]);
    }
    if (!sourceNames.isEmpty())
        project.insert("sourceNames", sourceNames);
    if (programAudioDelayMs_ != 0)
        project.insert("programAudioDelayMs", programAudioDelayMs_);
    QJsonObject overlayData;
    for (int slot = 0; slot < overlayCount; ++slot) {
        const auto &data = overlays_[slot].data;
        QJsonObject binding;
        if (!data.path.isEmpty()) {
            binding.insert("file", relative(data.path));
        } else if (!mapAsset && !data.url.isEmpty()) {
            binding.insert("url", data.url.toString(QUrl::FullyEncoded));
            binding.insert("format", data.csv ? "csv" : "json");
        }
        if (!binding.isEmpty()) {
            binding.insert("followOnAir", data.followOnAir);
            if (data.headlineField != "headline")
                binding.insert("headlineField", data.headlineField);
            if (data.detailField != "detail")
                binding.insert("detailField", data.detailField);
            overlayData.insert(QString::number(slot), binding);
        }
    }
    if (!overlayData.isEmpty())
        project.insert("overlayData", overlayData);
    if (!multiviewSources_.isEmpty())
        project.insert("multiviewSources", QJsonArray::fromStringList(multiviewSources_));
    if (customInternalRoutes) {
        QJsonArray routes;
        for (const auto &route : internalRoutes_)
            routes.append(QJsonObject{{"name", route.name}, {"source", route.source}, {"audioBus", route.audioBus}});
        project.insert("internalRoutes", routes);
    }
    if (playlistRestoreProgram_)
        project.insert("playlistRestoreProgram", true);
    if (hasFallback)
        project.insert("playlistFallbackId", playlistFallbackId_);
    if (storesRundown) {
        QJsonArray starts;
        for (const auto &start : rundownStarts_)
            starts.append(Rundown::toJson(start));
        QJsonObject rundown{{"armed", rundownArmed_ && !disarmRundown}, {"starts", starts}};
        if (rundownHoldOnOpen_)
            rundown.insert("holdOnOpen", true);
        project.insert("rundown", rundown);
    }
    if (customBusNames)
        project.insert("auxiliaryBusNames", busNames);
    if (customBusChannelMatrices)
        project.insert("audioBusChannelMatrices", QJsonArray::fromVariantList(audioBusChannelMatrices()));
    if (const auto *excluded = mediaInput(auxiliaryExcludedSource_))
        project.insert("auxiliaryExcludedSource", excluded->id);
    else if (auxiliaryExcludedSource_ != noAuxiliaryExclusion)
        project.insert("auxiliaryExcludedSource", auxiliaryExcludedSource_);
    if (const auto *input = mediaInput(preview_))
        project.insert("previewInputId", input->id);
    if (previewScene >= 0)
        project.insert("previewSceneId", scenes_[previewScene].id);
    return QJsonDocument(project).toJson();
}

QStringList Studio::portableProjectAssets() const
{
    QSet<QString> assets;
    serializeProject(nullptr, true, [&](const QString &path) {
        const QFileInfo file(path);
        if (file.isFile())
            assets.insert(file.absoluteFilePath());
        return path;
    });
    auto paths = assets.values();
    paths.sort(Qt::CaseInsensitive);
    return paths;
}

void Studio::exportPortableProject(const QUrl &destination, const QStringList &selectedAssets)
{
    if (portableProjectExport_.isRunning()) {
        report(tr("A portable project is already being exported."));
        return;
    }
    if (!destination.isLocalFile() || !QFileInfo(destination.toLocalFile()).isDir()) {
        report(tr("Choose an existing destination folder."));
        return;
    }
    const QSet<QString> selected(selectedAssets.cbegin(), selectedAssets.cend());
    QMap<QString, QString> paths, copied;
    QStringList missing;
    const auto project = serializeProject(nullptr, true, [&](const QString &path) {
        const QFileInfo asset(path);
        const auto original = asset.absoluteFilePath();
        if (paths.contains(original))
            return paths.value(original);
        const auto leaf = asset.fileName().replace(QRegularExpression(QStringLiteral("[^a-zA-Z0-9._-]")), QStringLiteral("_"));
        const bool include = selected.contains(original);
        const auto relative = QStringLiteral("%1/%2-%3").arg(include ? QStringLiteral("assets") : QStringLiteral("missing"))
            .arg(paths.size() + 1).arg(leaf);
        paths.insert(original, relative);
        if (include)
            copied.insert(relative, original);
        else
            missing.append(relative);
        return relative;
    });
    for (const auto &value : QJsonDocument::fromJson(project).object().value("inputs").toArray()) {
        const auto path = value.toObject().value("path").toString();
        if (path.startsWith(QStringLiteral("missing/remote-")))
            missing.append(path);
    }
    if (project.size() > projectSizeLimit) {
        report(tr("The portable project exceeds the supported project size."));
        return;
    }
    const auto parent = destination.toLocalFile();
    portableProjectExport_.setFuture(QtConcurrent::run([parent, project, copied, missing]() -> QString {
        QTemporaryDir staging(QDir(parent).filePath(QStringLiteral(".liveforge-portable-XXXXXX")));
        if (!staging.isValid())
            return {};
        const QDir directory(staging.path());
        if (!directory.mkpath(QStringLiteral("assets")))
            return {};
        QJsonArray included;
        for (auto it = copied.cbegin(); it != copied.cend(); ++it) {
            const auto output = directory.filePath(it.key());
            if (!QFileInfo(it.value()).isFile() || !QFile::copy(it.value(), output))
                return {};
            QFile file(output);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
                return {};
            included.append(QJsonObject{{"path", it.key()}, {"bytes", file.size()},
                                        {"sha256", QString::fromLatin1(hash.result().toHex())}});
        }
        const auto projectName = QStringLiteral("project.lfproject");
        const QJsonObject manifest{{"format", "liveforge-portable-project"}, {"version", 1}, {"project", projectName},
                                   {"assets", included}, {"omittedAssets", QJsonArray::fromStringList(missing)}};
        if (!writeProjectFile(directory.filePath(projectName), project) || !writeProjectFile(
                directory.filePath(QStringLiteral("manifest.json")), QJsonDocument(manifest).toJson()))
            return {};
        const auto leaf = QStringLiteral("LiveForge-Project-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        const auto finalPath = QDir(parent).filePath(leaf);
        return QDir().rename(directory.path(), finalPath) ? finalPath : QString{};
    }));
}

void Studio::openPortableProject(const QUrl &directory)
{
    if (portableProjectOpen_.isRunning()) {
        report(tr("A portable project is already being checked."));
        return;
    }
    portableProjectOpenSource_ = projectUrl_;
    portableProjectOpenBaseline_ = serializeProject();
    portableProjectOpen_.setFuture(QtConcurrent::run([directory] {
        return PortableProject::validate(directory, projectSizeLimit);
    }));
}

void Studio::saveProject(const QUrl &url)
{
    if (!url.isLocalFile())
        return;
    const auto path = url.toLocalFile();
    const QFileInfo destination(path);
    const QFileInfo current(projectUrl_.toLocalFile());
    const auto canonical = destination.canonicalFilePath();
    const bool separateProject = hasProject() && (canonical.isEmpty()
        ? destination.absoluteFilePath() != current.absoluteFilePath() : canonical != current.canonicalFilePath());
    const auto projectFolder = destination.dir();
    const auto data = serializeProject(&projectFolder, separateProject);
    QLockFile lock(path + ".lock");
    if (!lock.tryLock(0)) {
        report(tr("The project could not be locked for saving."));
        return;
    }
    QByteArray previous;
    QFile existing(path);
    if (existing.exists()) {
        if (!existing.open(QIODevice::ReadOnly) || existing.size() > projectSizeLimit) {
            report(tr("The previous project could not be read. Save as a new file."));
            return;
        }
        previous = existing.readAll();
        if (existing.error() != QFileDevice::NoError) {
            report(tr("The previous project could not be read. Save as a new file."));
            return;
        }
        existing.close();
    }
    if (data.size() > projectSizeLimit) {
        report(tr("The project exceeds the file size limit."));
        return;
    }
    const int previousVersion = previous != data && !previous.isEmpty()
        ? QJsonDocument::fromJson(previous).object().value("schemaVersion").toInt() : 0;
    if ((previousVersion >= legacyProjectVersion && previousVersion <= inputLifecycleProjectVersion)
        && !writeProjectFile(path + ".previous", previous)) {
        report(tr("The previous version could not be saved. The current project was left intact."));
        return;
    }
    if (previous != data && !writeProjectFile(path, data)) {
        report(tr("The project could not be saved."));
        return;
    }
    QString journalError;
    if (separateProject && std::exchange(rundownTracking_, false) && !rundownExecution_.nextClip.isEmpty()) {
        auto next = rundownExecution_;
        next.nextClip.clear();
        if (!saveRundownExecution(next))
            journalError = rundownStatus();
    }
    if (separateProject)
        rundownArmed_ = false;
    const bool newJournal = !hasProject() || separateProject;
    projectUrl_ = url;
    recoveredProject_ = false;
    refreshRundownConfiguration();
    rundownSavedConfiguration_ = rundownConfiguration_;
    rundownSavedProjectDigest_ = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    if (std::exchange(rundownOutdated_, false))
        rundownFailure_.clear();
    if (newJournal)
        loadRundownExecution();
    else if (!rundownArmed_ && !rundownTracking_)
        rundownLock_.reset();
    if (rundownTracking_ && !playlistStarting_.isValid()) {
        const bool resumeWait = playlistCueClock_.isValid() && playlist_[playlistIndex_].cue->type == Rundown::CueType::Wait;
        if (!checkpointPlaylistTake(resumeWait))
            journalError = rundownStatus();
    }
    emit rundownChanged();
    emit projectChanged();
    report(journalError);
    resetProjectBaseline();
}

void Studio::openProject(const QUrl &url)
{
    if (readProject(url, false))
        resetProjectBaseline();
}

bool Studio::readProject(const QUrl &url, bool recover, bool allowRundown, const QByteArray *verified)
{
    if (!pipeline_ || !url.isLocalFile())
        return false;
    if (hasActiveMediaOutputs() || transitioning()) {
        report(tr("Stop active outputs and transitions before opening a project."));
        return false;
    }
    QFile file(url.toLocalFile());
    if (!verified && (!file.open(QIODevice::ReadOnly) || file.size() > projectSizeLimit)) {
        report(tr("The project could not be opened."));
        return false;
    }
    const auto savedData = verified ? *verified : file.readAll();
    const auto project = QJsonDocument::fromJson(savedData).object();
    const int projectVersion = project.value("schemaVersion").toInt();
    int selection = project.value("preview").toInt(-1);
    if (projectVersion < legacyProjectVersion || projectVersion > inputLifecycleProjectVersion || selection < 0
        || !project.value("clip").isString() || !project.value("graphic").isString()) {
        report(tr("Invalid or unsupported project."));
        return false;
    }
    decltype(internalRoutes_) restoredInternalRoutes{};
    const auto internalRoutes = project.value("internalRoutes");
    if (projectVersion == internalRoutesProjectVersion || !internalRoutes.isUndefined()) {
        const auto routes = internalRoutes.toArray();
        if (projectVersion < internalRoutesProjectVersion || !internalRoutes.isArray()
            || routes.size() != qsizetype(restoredInternalRoutes.size())) {
            report(tr("Invalid internal routes."));
            return false;
        }
        for (int index = 0; index < routes.size(); ++index) {
            const auto definition = routes[index].toObject();
            const auto name = definition.value("name");
            const auto source = definition.value("source");
            const InternalRoute route{name.toString(), source.toString(), definition.value("audioBus").toInt(-1)};
            if (!name.isString() || !source.isString() || !validInternalRoute(route)) {
                report(tr("Invalid internal route %1.").arg(index + 1));
                return false;
            }
            restoredInternalRoutes[index] = route;
        }
    }
    const auto assignmentsField = project.value("cameraAssignments");
    decltype(builtInInputNames_) restoredSourceNames;
    const auto sourceNames = project.value("sourceNames").toObject();
    for (int slot = clipSource; slot < int(restoredSourceNames.size()); ++slot) {
        const auto name = sourceNames.value(QString::number(slot)).toString().trimmed();
        if (name.size() <= 80)
            restoredSourceNames[slot] = name;
    }
    const auto assignments = assignmentsField.toArray();
    if (!assignmentsField.isUndefined()) {
        if (!assignmentsField.isArray() || assignments.size() != qsizetype(camera_.size())) {
            report(tr("Invalid camera assignments."));
            return false;
        }
        QStringList identifiers;
        for (const auto &assignment : assignments) {
            if (assignment.isNull())
                continue;
            const auto entry = assignment.toObject();
            const auto key = entry.value("id").toString();
            const auto name = entry.value("name").toString();
            if (key.isEmpty() || key.size() > 1024 || name.isEmpty() || name.size() > 256
                || identifiers.contains(key)) {
                report(tr("Invalid camera assignment."));
                return false;
            }
            identifiers.append(key);
        }
    }
    QList<int> restoredBuiltIns{0, 1, 2, 3, 4};
    if (projectVersion >= inputLifecycleProjectVersion) {
        const auto field = project.value("enabledBuiltInInputs");
        if (!field.isArray() || field.toArray().size() > 5) {
            report(tr("Invalid built-in input list."));
            return false;
        }
        restoredBuiltIns.clear();
        for (const auto &value : field.toArray()) {
            const int slot = value.toInt(-1);
            if (!value.isDouble() || value.toDouble() != slot || slot < 0 || slot > 4 || restoredBuiltIns.contains(slot)) {
                report(tr("Invalid built-in input list."));
                return false;
            }
            restoredBuiltIns.append(slot);
        }
        std::sort(restoredBuiltIns.begin(), restoredBuiltIns.end());
    }
    const auto projectFolder = QFileInfo(url.toLocalFile()).dir();
    const auto preferredOverlays = project.value("inputOverlayChannels");
    if (!preferredOverlays.isUndefined() && !preferredOverlays.isObject()) return false;
    const auto restoredOverlayPreferences = preferredOverlays.toObject().toVariantMap();
    for (auto i = restoredOverlayPreferences.cbegin(); i != restoredOverlayPreferences.cend(); ++i) {
        bool ok = false; const double channel = i.value().toDouble(&ok);
        const bool builtIn = i.key().size() == 9 && i.key().startsWith("builtin:")
            && i.key().back() >= QLatin1Char('0') && i.key().back() <= QLatin1Char('4');
        if ((!builtIn && QUuid(i.key()).isNull()) || !ok || !std::isfinite(channel)
            || channel < 0 || channel >= overlayCount || channel != int(channel)) return false;
    }
    const auto restoredStyle = project.value("transitionStyle").toString("fade");
    if (!QStringList{"fade", "merge", "stinger", "slide", "zoom", "fly", "wipe"}.contains(restoredStyle)) { report(tr("Invalid transition style.")); return false; }
    const auto restoredDirection = project.value("transitionDirection").toString("left");
    if (!QStringList{"left", "right", "up", "down"}.contains(restoredDirection)) return false;
    const auto stingerField = project.value("stinger");
    if (!stingerField.isUndefined() && !stingerField.isObject()) return false;
    const auto savedStinger = stingerField.toObject();
    if ((!savedStinger.value("file").isUndefined() && !savedStinger.value("file").isString())
        || (!savedStinger.value("cutMs").isUndefined() && !savedStinger.value("cutMs").isDouble())
        || (!savedStinger.value("volume").isUndefined() && !savedStinger.value("volume").isDouble())) return false;
    const auto stingerFile = savedStinger.value("file").toString();
    const int stingerCut = savedStinger.value("cutMs").toInt(500);
    const double stingerVolume = savedStinger.value("volume").toDouble(1);
    if (stingerCut < 0 || stingerCut >= 10000 || !std::isfinite(stingerVolume) || stingerVolume < 0 || stingerVolume > 1) return false;
    const auto mixerField = project.value("audioMixer");
    const auto mixerSettings = mixerField.toObject();
    const double restoredMaster = mixerSettings.value("masterGain").toDouble(1.0);
    const bool restoredMasterMuted = mixerSettings.value("masterMuted").toBool(false);
    auto restoredProcessing = AudioProcessing::defaults();
    if (mixerSettings.contains("processing")) {
        restoredProcessing = mixerSettings.value("processing").toObject().toVariantMap();
        if (!mixerSettings.value("processing").isObject() || !AudioProcessing::validate(restoredProcessing)) {
            report(tr("Invalid master processing settings.")); return false;
        }
    }
    if (!std::isfinite(restoredMaster) || restoredMaster < 0 || restoredMaster > 1) {
        report(tr("Invalid master volume."));
        return false;
    }
    const auto restoredFraming = project.value("inputFraming").toObject().toVariantMap();
    for (auto it = restoredFraming.cbegin(); it != restoredFraming.cend(); ++it) {
        const auto values = it.value().toMap();
        const double zoom = values.value("zoom").toDouble();
        const double x = values.value("x").toDouble();
        const double y = values.value("y").toDouble();
        bool slotValid = false;
        const int slot = it.key().toInt(&slotValid);
        if (!slotValid || slot < 0 || slot > lastMediaSlot
            || !std::isfinite(zoom) || zoom < 1 || zoom > 4
            || !std::isfinite(x) || std::abs(x) > 1 || !std::isfinite(y) || std::abs(y) > 1) {
            report(tr("Invalid input framing."));
            return false;
        }
    }
    InputAudio restoredClip;
    InputAudio restoredMicrophone{1.0, false, false, 0.0};
    std::array<InputAudio, 2> restoredCameraAudio;
    if ((!mixerField.isUndefined() && !mixerField.isObject())
        || !readAudioValues(mixerSettings.value("clip"), restoredClip, projectVersion)
        || !readAudioValues(mixerSettings.value("microphone"), restoredMicrophone, projectVersion)
        || !readAudioValues(mixerSettings.value("cameraA"), restoredCameraAudio[0], projectVersion)
        || !readAudioValues(mixerSettings.value("cameraB"), restoredCameraAudio[1], projectVersion)) {
        report(tr("Invalid project audio settings."));
        return false;
    }
    restoredMicrophone.follow = false;
    const auto inputsValue = project.value("inputs");
    const auto inputs = inputsValue.toArray();
    if ((!inputsValue.isUndefined() && !inputsValue.isArray()) || inputs.size() > mediaLibraryLimit) {
        report(tr("Invalid project media library."));
        return false;
    }
    std::vector<std::unique_ptr<MediaInput>> restoredInputs;
    restoredInputs.reserve(inputs.size());
    QSet<int> restoredSlots;
    QSet<QUuid> restoredIds;
    int loadedMedia = 0;
    for (const auto &entry : inputs) {
        const auto item = entry.toObject();
        const auto slot = item.value("slot").toInt(-1);
        const auto id = item.value("id").toString();
        const QUuid uuid(id);
        const auto path = item.value("path").toString();
        const auto name = item.value("name").toString().trimmed();
        const auto loaded = item.value("loaded");
        const auto kind = item.value("kind");
        const bool screen = kind.toString() == "screen";
        const bool network = kind.toString() == "network";
        const bool capture = kind.toString() == "audio-capture";
        const bool solid = kind.toString() == "color";
        if (!validMediaSlot(slot) || uuid.isNull()
            || (screen ? !path.isEmpty() : path.isEmpty()) || name.isEmpty() || name.size() > 80
            || (!loaded.isUndefined() && !loaded.isBool())
            || (!kind.isUndefined() && !screen && !network && kind.toString() != "video"
                && kind.toString() != "image" && kind.toString() != "web" && !capture && !solid)
            || (solid && (projectVersion < inputLifecycleProjectVersion || QUrl(path).scheme() != "color"
                          || item.value("audioOnly").toBool() || !item.value("files").toArray().isEmpty()))
            || (capture && (QUrl(path).scheme() != "audio-capture" || QUrl(path).path().isEmpty()))
            || (kind.toString() == "web" && !isRemotePage(QUrl(path)) && !isHtmlFile(path))
            || (network && !isNetworkStream(QUrl(path)))
            || restoredSlots.contains(slot) || restoredIds.contains(uuid)) {
            report(tr("Invalid input bank entry."));
            return false;
        }
        restoredSlots.insert(slot);
        restoredIds.insert(uuid);
        auto input = std::make_unique<MediaInput>();
        input->slot = slot;
        input->id = id;
        input->name = name;
        if (solid && !setMediaLocation(*input, QUrl(path), false)) {
            report(tr("Invalid color input."));
            return false;
        }
        if (!readAudioValues(item.value("audio"), input->audio, projectVersion)) {
            report(tr("Invalid audio settings for input %1.").arg(name));
            return false;
        }
        input->web = kind.toString() == "web";
        input->screen = screen;
        input->network = network;
        if (const auto retries = item.value("networkRetryLimit"); !retries.isUndefined()) {
            input->networkRetryLimit = retries.toInt(-1);
            if (projectVersion < channelRecoveryProjectVersion || !network || input->networkRetryLimit < 0
                || input->networkRetryLimit > maxNetworkRetryLimit) {
                report(tr("Invalid retry limit for input %1.").arg(name));
                return false;
            }
        }
        input->audioDevice = capture ? QUrl(path).path() : QString{};
        input->audioOnly = capture || item.value("audioOnly").toBool(isAudioFile(path));
        if (input->audioOnly)
            input->audio.follow = false;
        input->screenCursor = item.value("showCursor").toBool(true);
        if (!screen && !solid)
            input->path = capture || network || (input->web && isRemotePage(QUrl(path))) ? path : projectFolder.absoluteFilePath(path);
        if (const auto data = item.value("webData"); !data.isUndefined()) {
            if (projectVersion < webDataProjectVersion || !input->web || isRemotePage(QUrl(path)) || !data.isObject()) {
                report(tr("Invalid graphics data for input %1.").arg(name));
                return false;
            }
            input->webData = QJsonDocument(data.toObject()).toJson(QJsonDocument::Compact);
            if (input->webData.size() > BrowserRenderer::graphicsDataLimit) {
                report(tr("Graphics data for input %1 exceeds 64 KiB.").arg(name));
                return false;
            }
        }
        if (const auto data = item.value("webDataFeed"); !data.isUndefined()) {
            const auto definition = data.toObject();
            const auto file = definition.value("file").toString();
            const auto url = overlayDataAddress(definition.value("url").toString());
            const auto format = definition.value("format").toString();
            const auto fields = definition.value("fields");
            if (verified || projectVersion < webDataFeedProjectVersion || !input->web || isRemotePage(QUrl(path))
                || file.isEmpty() == url.isEmpty() || (format != "json" && format != "csv")
                || (!fields.isUndefined() && (!fields.isObject() || !validWebDataFields(fields.toObject(), format == "csv")))) {
                report(tr("Invalid graphics feed for input %1.").arg(name));
                return false;
            }
            auto &feed = input->webDataFeed;
            feed.url = file.isEmpty() ? url : QUrl::fromLocalFile(projectFolder.absoluteFilePath(file));
            feed.fields = fields.toObject();
            feed.csv = format == "csv";
            feed.active = feed.url.isLocalFile();
            feed.status = feed.active ? tr("Waiting for graphics data") : tr("Graphics data feed paused");
        }
        input->image = solid || (kind.isUndefined() ? isImageFile(path) : kind.toString() == "image");
        if (const auto value = item.value("documentPage"); !value.isUndefined()) {
            input->documentPage = value.toInt(-1);
            if (projectVersion < documentProjectVersion || !input->image || !isPdfFile(path) || input->documentPage < 0) {
                report(tr("Invalid PDF page for input %1.").arg(name));
                return false;
            }
        }
        if (const auto value = item.value("videoDelayMs"); !value.isUndefined()) {
            input->videoDelayMs = value.toInt(-1);
            if (projectVersion < videoDelayProjectVersion || !input->canDelayVideo() || input->videoDelayMs < 0
                || input->videoDelayMs > VideoDelay::maximumMilliseconds(input->hasAlpha())) {
                report(tr("Invalid video delay for input %1.").arg(name));
                return false;
            }
        }
        input->loop = item.value("loop").toBool();
        input->paused = input->audioOnly && !capture && !network;
        const auto files = item.value("files").toArray();
        if (!files.isEmpty()) {
            input->sequenceKind = item.value("sequenceKind").toString();
            if (files.size() > 256 || (input->sequenceKind != "images" && input->sequenceKind != "audio" && input->sequenceKind != "video")
                || input->image != (input->sequenceKind == "images") || input->audioOnly != (input->sequenceKind == "audio")
                || capture || network || input->web || screen) {
                report(tr("Invalid input playlist.")); return false;
            }
            for (const auto &file : files) {
                const auto entry = file.toObject();
                const auto location = entry.value("path").toString();
                const int seconds = entry.value("seconds").toInt(5);
                if (location.isEmpty() || seconds < 1 || seconds > 3600 || (input->image && !isImageFile(location))) {
                    report(tr("Invalid input playlist item.")); return false;
                }
                input->files.append(projectFolder.absoluteFilePath(location));
                input->imageSeconds.append(seconds);
            }
            input->itemIndex = item.value("itemIndex").toInt();
            if (input->itemIndex < 0 || input->itemIndex >= input->files.size()) {
                report(tr("Invalid input playlist position.")); return false;
            }
            input->path = input->files[input->itemIndex];
            input->paused = true;
            input->stopped = true;
        }
        input->loaded = loaded.toBool(true);
        if (input->loaded && ++loadedMedia > maxLoadedMedia) {
            report(tr("The project has too many loaded media sources."));
            return false;
        }
        restoredInputs.push_back(std::move(input));
    }
    const auto restoredSource = [&restoredInputs](int slot) {
        return std::any_of(restoredInputs.begin(), restoredInputs.end(), [slot](const auto &input) {
            return input->slot == slot && input->loaded;
        });
    };
    const auto resolveSource = [&restoredInputs](const QJsonValue &identifier, int legacy) {
        if (identifier.isUndefined())
            return legacy;
        const QUuid id(identifier.toString());
        if (!id.isNull()) {
            for (const auto &input : restoredInputs) {
                if (QUuid(input->id) == id)
                    return input->slot;
            }
        }
        return -2;
    };
    selection = resolveSource(project.value("previewInputId"), selection);
    decltype(auxiliaryBusNames_) restoredBusNames{};
    const auto busNames = project.value("auxiliaryBusNames");
    if (!busNames.isUndefined()) {
        const auto names = busNames.toArray();
        if (projectVersion < auxiliaryBusesProjectVersion || names.size() != LiveForgeMedia::auxiliaryBusCount
            || std::any_of(names.begin(), names.end(), [](const auto &name) {
                return !name.isString() || name.toString().size() > 48;
            })) {
            report(tr("Invalid auxiliary bus names."));
            return false;
        }
        for (qsizetype index = 0; index < names.size(); ++index)
            restoredBusNames[size_t(index)] = names[index].toString();
    }
    decltype(audioBusChannelMatrices_) restoredBusChannelMatrices;
    restoredBusChannelMatrices.fill(AudioProcessing::identityMatrix);
    const auto busChannelMatrices = project.value("audioBusChannelMatrices");
    if (!busChannelMatrices.isUndefined()) {
        const auto matrices = busChannelMatrices.toArray();
        if (projectVersion < busChannelMatrixProjectVersion || matrices.size() != qsizetype(restoredBusChannelMatrices.size())) {
            report(tr("Invalid audio bus channel matrices."));
            return false;
        }
        for (qsizetype bus = 0; bus < matrices.size(); ++bus) {
            const int matrix = matrices[bus].toInt(-1);
            if (matrix < 0 || matrix > AudioProcessing::matrixMask) {
                report(tr("Invalid audio bus channel matrix."));
                return false;
            }
            restoredBusChannelMatrices[bus] = matrix;
        }
    }
    int restoredExclusion = noAuxiliaryExclusion;
    const auto excluded = project.value("auxiliaryExcludedSource");
    if (!excluded.isUndefined()) {
        if (excluded.isString()) {
            restoredExclusion = resolveSource(excluded, noAuxiliaryExclusion);
            if (restoredExclusion == noAuxiliaryExclusion) {
                report(tr("The excluded source is missing from this project."));
                return false;
            }
        } else {
            restoredExclusion = excluded.toInt(-3);
            if (restoredExclusion != microphoneAudioSlot
                && (restoredExclusion < clipSource || restoredExclusion >= sceneSource)) {
                report(tr("Invalid Aux 1 exclusion."));
                return false;
            }
        }
    }
    const auto playlistValue = project.value("playlist");
    const auto playlist = playlistValue.toArray();
    if ((!playlistValue.isUndefined() && !playlistValue.isArray()) || playlist.size() > playlistLimit) {
        report(tr("Invalid project playlist."));
        return false;
    }
    QList<PlaylistEntry> restoredPlaylist;
    QSet<QString> clipIds;
    for (const auto &entry : playlist) {
        PlaylistEntry clip;
        if (entry.isString()) {
            clip.path = entry.toString();
        } else if (projectVersion >= trimProjectVersion) {
            const auto fields = entry.toObject();
            if (fields.contains("cue")) {
                clip.cue = Rundown::cueFromJson(fields.value("cue").toObject());
                if (!clip.cue || projectVersion < rundownCueProjectVersion || fields.contains("path")) {
                    report(tr("Invalid rundown cue."));
                    return false;
                }
            } else {
                clip.path = fields.value("path").toString();
                clip.range = {fields.value("inMs").toInteger(-1), fields.value("outMs").toInteger(-2)};
            }
            if (projectVersion >= rundownProjectVersion)
                clip.id = fields.value("id").toString();
        }
        if (projectVersion < rundownProjectVersion)
            clip.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if ((!clip.cue && (clip.path.isEmpty() || !validClipRange(clip.range))) || clip.id.size() != 36
            || QUuid(clip.id).isNull() || clipIds.contains(clip.id)) {
            report(tr("Invalid project playlist entry."));
            return false;
        }
        clipIds.insert(clip.id);
        if (!clip.cue)
            clip.path = projectFolder.absoluteFilePath(clip.path);
        restoredPlaylist.append(std::move(clip));
    }
    QList<Rundown::Start> restoredStarts;
    bool restoredArmed = false;
    bool restoredHoldOnOpen = false;
    const auto fallbackValue = project.value("playlistFallbackId");
    const auto restoredFallback = fallbackValue.toString();
    if ((projectVersion == fallbackProjectVersion || (projectVersion > fallbackProjectVersion && !fallbackValue.isUndefined()))
        && (restoredFallback.size() != 36 || QUuid(restoredFallback).isNull())) {
        report(tr("Invalid playlist fallback."));
        return false;
    }
    if (!restoredFallback.isEmpty() && projectVersion < videoFallbackProjectVersion
        && std::any_of(restoredInputs.cbegin(), restoredInputs.cend(), [&restoredFallback](const auto &input) {
            return input->id == restoredFallback && input->canBePlaylistFallback() && !input->image;
        })) {
        report(tr("This project version does not support a video fallback."));
        return false;
    }
    if (projectVersion >= rundownProjectVersion) {
        const auto rundown = project.value("rundown").toObject();
        const auto starts = rundown.value("starts");
        const auto armed = rundown.value("armed");
        const auto holdOnOpen = rundown.value("holdOnOpen");
        if (!starts.isArray() || starts.toArray().size() > rundownStartLimit || !armed.isBool()
            || (!holdOnOpen.isUndefined() && (projectVersion < channelRecoveryProjectVersion || !holdOnOpen.isBool()))) {
            report(tr("Invalid saved rundown schedule."));
            return false;
        }
        QSet<QString> ids;
        for (const auto &value : starts.toArray()) {
            const auto start = Rundown::startFromJson(value.toObject());
            if (!start || ids.contains(start->id)) {
                report(tr("Invalid scheduled rundown start."));
                return false;
            }
            ids.insert(start->id);
            restoredStarts.append(*start);
        }
        restoredArmed = armed.toBool() && allowRundown && !recover
            && !url.toLocalFile().endsWith(QStringLiteral(".previous"));
        restoredHoldOnOpen = holdOnOpen.toBool();
    }
    SceneEntries restored{};
    const auto resolveLayer = [&](const QJsonValue &sceneIdentifier, const QJsonValue &inputIdentifier, int legacy) {
        if (sceneIdentifier.isUndefined())
            return sceneIndex(legacy) < 0 ? resolveSource(inputIdentifier, legacy) : -2;
        const QUuid id(sceneIdentifier.toString());
        if (id.isNull() || !inputIdentifier.isUndefined())
            return -2;
        const auto found = std::find_if(restored.begin(), restored.end(), [&id](const auto &scene) {
            return QUuid(scene.id) == id;
        });
        return found == restored.end() ? -2 : sceneSlots[found - restored.begin()];
    };
    const auto validLayerSource = [&](int source) {
        return source >= 0 && (source < sceneSource || sceneIndex(source) >= 0 || restoredSource(source));
    };
    const auto parseScene = [&](const QJsonObject &record, SceneEntry &entry) {
        if (record.contains("layerIds")) {
            const auto ids = record.value("layerIds").toArray(); QSet<QString> unique;
            if (ids.size() != sceneBranchCount) return false;
            for (int branch = 0; branch < sceneBranchCount; ++branch) {
                const auto id = ids[branch].toString();
                if (QUuid(id).isNull() || unique.contains(id)) return false;
                unique.insert(id); entry.layerIds[branch] = id;
            }
        }
        const auto sceneValue = record.value("scene");
        const auto savedScene = sceneValue.toObject();
        auto &restoredScene = entry.composition;
        if (!sceneValue.isUndefined()) {
            restoredScene = {resolveLayer(savedScene.value("backgroundSceneId"), savedScene.value("backgroundInputId"),
                                          savedScene.value("background").toInt(-1)),
                             resolveLayer(savedScene.value("insetSceneId"), savedScene.value("insetInputId"),
                                          savedScene.value("inset").toInt(-2)),
                             savedScene.value("size").toInt(-1), savedScene.value("horizontal").toInt(-1),
                             savedScene.value("vertical").toInt(-1), savedScene.value("opacity").toInt(-1)};
            if (!validLayerSource(restoredScene.background)
                || (restoredScene.inset != -1 && !validLayerSource(restoredScene.inset))
                || restoredScene.size < 10 || restoredScene.size > 65
                || restoredScene.horizontal < 0 || restoredScene.horizontal > 100
                || restoredScene.vertical < 0 || restoredScene.vertical > 100
                || restoredScene.opacity < 0 || restoredScene.opacity > 100) {
                return false;
            }
        }
        auto &restoredLayers = entry.layers;
        const auto extraLayers = record.value("extraLayers");
        const auto layerValues = extraLayers.toArray();
        if (!extraLayers.isUndefined() && (!extraLayers.isArray() || layerValues.size() != qsizetype(restoredLayers.size()))) {
            return false;
        }
        for (qsizetype i = 0; i < layerValues.size(); ++i) {
            const auto item = layerValues[i].toObject();
            Layer layer{resolveLayer(item.value("sceneId"), item.value("inputId"), item.value("source").toInt(-2)),
                        item.value("size").toInt(-1), item.value("x").toInt(-1), item.value("y").toInt(-1),
                        item.value("opacity").toInt(-1), item.value("visible").toBool()};
            if ((layer.source != -1 && !validLayerSource(layer.source))
                || layer.size < 10 || layer.size > 100 || layer.x < 0 || layer.x > 100
                || layer.y < 0 || layer.y > 100 || layer.opacity < 0 || layer.opacity > 100
                || !item.value("visible").isBool()) {
                return false;
            }
            restoredLayers[i] = layer;
        }
        const auto transformList = record.value("transforms");
        if (!transformList.isUndefined()) {
            const auto transforms = transformList.toArray();
            if (transforms.size() != sceneBranchCount)
                return false;
            for (int i = 0; i < sceneBranchCount; ++i) {
                const auto item = transforms.at(i).toObject();
                const LayerTransform transform{item.value("left").toInt(-1), item.value("top").toInt(-1),
                                               item.value("right").toInt(-1), item.value("bottom").toInt(-1),
                                               item.value("rotation").toInt(-1)};
                if (!transform.valid())
                    return false;
                entry.transforms[i] = transform;
            }
        }
        const auto savedColors = record.value("colors");
        if (projectVersion >= colorProjectVersion && !savedColors.isUndefined()) {
            const auto colors = savedColors.toArray();
            if (colors.size() != sceneBranchCount)
                return false;
            for (int index = 0; index < sceneBranchCount; ++index) {
                const auto fields = colors[index].toObject();
                const auto bypass = fields.value("bypass");
                const LayerColor color{fields.value("brightness").toInt(-101), fields.value("contrast").toInt(-1),
                                       fields.value("saturation").toInt(-1), fields.value("hue").toInt(-101), bypass.toBool(),
                    fields.value("lutPath").toString().isEmpty() ? QString{} : projectFolder.absoluteFilePath(fields.value("lutPath").toString()), fields.value("lutBypass").toBool()};
                if (!prepareLut(color.lutPath)) return false;
                if (!color.valid() || !bypass.isBool())
                    return false;
                entry.colors[index] = color;
            }
        }
        const auto savedChroma = record.value("chroma");
        if (projectVersion >= chromaProjectVersion && !savedChroma.isUndefined()) {
            const auto keys = savedChroma.toArray();
            if (keys.size() != sceneBranchCount)
                return false;
            for (int index = 0; index < sceneBranchCount; ++index) {
                const auto fields = keys[index].toObject();
                const LayerChroma key{fields.value("mode").toInt(-1), fields.value("angle").toInt(-1),
                                      fields.value("noiseRadius").toInt(2), fields.value("darkSensitivity").toInt(100),
                                      fields.value("lightSensitivity").toInt(100),
                                      fields.contains("despill") ? fields.value("despill").toInt(-1) : 0};
                if (!key.valid() || (key.mode == lumaKeyMode && projectVersion < lumaProjectVersion)
                    || (key.despill && projectVersion < despillProjectVersion))
                    return false;
                entry.chroma[index] = key;
            }
        }
        return true;
    };
    QList<int> restoredOrder;
    const auto collection = project.value("scenes");
    const auto sceneRecords = collection.toArray();
    if (collection.isUndefined()) {
        restored[0] = defaultScene(0);
        restored[1] = defaultScene(1);
        const auto second = project.value("secondScene");
        if (!parseScene(project, restored[0]) || (!second.isUndefined()
            && (!second.isObject() || !parseScene(second.toObject(), restored[1])))) {
            report(tr("Invalid scene configuration."));
            return false;
        }
        restoredOrder = {0, 1};
    } else {
        if (!collection.isArray() || (sceneRecords.isEmpty() && projectVersion < inputLifecycleProjectVersion) || sceneRecords.size() > sceneLimit()) {
            report(tr("Invalid scene collection."));
            return false;
        }
        QList<QUuid> sceneIds;
        for (const auto &record : sceneRecords) {
            const auto item = record.toObject();
            const int index = sceneIndex(item.value("slot").toInt(-1));
            const QUuid id(item.value("id").toString());
            const auto name = item.value("name").toString().trimmed();
            if (index < 0 || restoredOrder.contains(index) || id.isNull() || sceneIds.contains(id)
                || name.isEmpty() || name.size() > sceneNameLimit) {
                report(tr("Invalid scene configuration."));
                return false;
            }
            restored[index].id = id.toString(QUuid::WithoutBraces);
            restored[index].name = name;
            restoredOrder.append(index);
            sceneIds.append(id);
        }
        for (qsizetype row = 0; row < sceneRecords.size(); ++row) {
            if (!parseScene(sceneRecords[row].toObject(), restored[restoredOrder[row]])) {
                report(tr("Invalid scene configuration."));
                return false;
            }
        }
    }
    const auto restoredCanvases = project.value("inputCanvases").toObject().toVariantMap();
    if (projectVersion < canvasFinishProjectVersion && CanvasFinish::anyEnabled(restoredCanvases)) {
        report(tr("Input layer masks and borders require a newer project format."));
        return false;
    }
    if (projectVersion < inputCameraProjectVersion && usesInputCamera(restoredCanvases)) {
        report(tr("Virtual camera controls require a newer project format."));
        return false;
    }
    const auto canvasSourceValid = [&](int slot) {
        if (slot >= 0 && slot < sceneSource) return true;
        const int scene = sceneIndex(slot);
        if (scene >= 0) return !restored[scene].id.isEmpty();
        return std::any_of(restoredInputs.cbegin(), restoredInputs.cend(), [slot](const auto &input) {
            return input->slot == slot && !input->audioOnly;
        });
    };
    for (auto it = restoredCanvases.cbegin(); it != restoredCanvases.cend(); ++it) {
        const auto layers = it.value().toList();
        if (!canvasSourceValid(it.key().toInt()) || layers.isEmpty()
            || layers.first().toMap().value("source", -1).toInt() != it.key().toInt()
            || std::any_of(layers.cbegin(), layers.cend(), [&](const auto &entry) {
                return !canvasSourceValid(entry.toMap().value("source", -1).toInt());
            })) {
            report(tr("Invalid input layer source in the project."));
            return false;
        }
    }
    if (!validSceneGraph(restored) || !validInputGraph(restored, restoredCanvases)) {
        report(tr("The project contains a circular scene reference."));
        return false;
    }
    const auto previewSceneId = project.value("previewSceneId");
    if (!previewSceneId.isUndefined()) {
        const QUuid id(previewSceneId.toString());
        const auto chosen = std::find_if(restoredOrder.begin(), restoredOrder.end(), [&](int index) {
            return QUuid(restored[index].id) == id;
        });
        selection = chosen == restoredOrder.end() || !project.value("previewInputId").isUndefined()
            ? -1 : sceneSlots[*chosen];
    }
    const int previewScene = sceneIndex(selection);
    if (selection < 0 || (previewScene >= 0 && !restoredOrder.contains(previewScene))
        || (selection >= sourceCount && previewScene < 0 && !restoredSource(selection))) {
        report(tr("Invalid project preview source."));
        return false;
    }
    OverlayCues restoredOverlays{};
    if (!readOverlayChannels(project.value("overlays"), restoredOverlays, restoredInputs)) {
        report(tr("Invalid overlay configuration."));
        return false;
    }
    for (const auto &cue : restoredOverlays) {
        const int index = sceneIndex(cue.source);
        if (index >= 0 && restored[index].id.isEmpty()) return false;
    }
    std::array<OverlayChannel::Data, overlayCount> restoredData;
    const auto dataLinks = project.value("overlayData").toObject();
    for (int slot = 0; slot < overlayCount; ++slot) {
        const auto link = dataLinks.value(QString::number(slot)).toObject();
        if (restoredOverlays[slot].source >= 0)
            continue;
        auto &data = restoredData[slot];
        const auto path = link.value("file").toString();
        if (path.endsWith(".csv", Qt::CaseInsensitive) || path.endsWith(".json", Qt::CaseInsensitive)) {
            data.path = projectFolder.absoluteFilePath(path);
            data.csv = path.endsWith(".csv", Qt::CaseInsensitive);
        } else if (path.isEmpty() && !verified) {
            const auto format = link.value("format").toString();
            if (format == "json" || format == "csv") {
                data.url = overlayDataAddress(link.value("url").toString());
                data.csv = format == "csv";
                if (!data.url.isEmpty())
                    data.status = tr("Feed paused. Start it to fetch new titles.");
            }
        }
        if (data.linked()) {
            const auto headline = link.value("headlineField");
            const auto detail = link.value("detailField");
            if ((!headline.isUndefined() && !headline.isString()) || (!detail.isUndefined() && !detail.isString())
                || !validOverlayDataFields(headline.toString(data.headlineField), detail.toString(data.detailField), data.csv)) {
                data = {};
                continue;
            }
            data.headlineField = headline.toString(data.headlineField);
            data.detailField = detail.toString(data.detailField);
            data.followOnAir = link.value("followOnAir").toBool();
        }
    }
    stopAudioPlugin();
    emit projectOpening();
    setTelestratorLive(false);
    clearTelestrator();
    publicComments_.clear();
    recentPublicCommentKeys_.clear();
    emit publicCommentsChanged();
    resetOverlayChannels({});
    if (stingerPlaying_) finishTake();
    clearStinger();
    stopPlaylist();
    stopListening();
    closeGuestReturns();
    closeBusDeviceRoutes();
    builtInInputNames_ = std::move(restoredSourceNames);
    enabledBuiltInInputs_ = restoredBuiltIns;
    emit builtInInputNamesChanged();
    const auto multiview = project.value("multiviewSources").toArray();
    QStringList restoredMultiview;
    for (const auto &source : multiview)
        restoredMultiview.append(source.toString());
    setMultiviewSources({});
    setMultiviewSources(restoredMultiview);
    internalRoutes_ = std::move(restoredInternalRoutes);
    emit internalRoutesChanged();
    setMicrophone(false);
    auxiliaryExcludedSource_ = restoredExclusion;
    auxiliaryBusNames_ = restoredBusNames;
    emit audioBusNamesChanged();
    audioBusChannelMatrices_ = restoredBusChannelMatrices;
    for (int bus = 0; bus < int(audioBusChannelMatrices_.size()); ++bus)
        applyAudioBusChannelMatrix(bus);
    emit audioBusChannelMatricesChanged();
    clipAudio_ = restoredClip;
    masterMuted_ = restoredMasterMuted;
    masterProcessing_ = restoredProcessing;
    applyAudioProcessing(-100);
    setGain(restoredMaster);
    microphoneAudio_ = restoredMicrophone;
    applyInputAudio(clipSource);
    applyInputAudio(microphoneAudioSlot);
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        stopCameraAudio(slot);
        camera_[slot].audio = restoredCameraAudio[slot];
        applyInputAudio(firstCamera + slot);
    }
    blackedOut_ = false;
    blackoutFade_.invalidate();
    blackoutAmount_ = 0;
    auto *mix = element(pipeline_, "mix");
    setPadAlpha(mix, blackoutPad, 0);
    gst_object_unref(mix);
    auto *gain = element(pipeline_, "blackout_gain");
    g_object_set(gain, "volume", 1.0, nullptr);
    gst_object_unref(gain);
    configureTransitions(project.value("fadeMilliseconds").toInt(350),
                         project.value("blackoutAudio").toBool(true));
    setTransitionStyle(restoredStyle);
    setTransitionDirection(restoredDirection);
    if (!stingerFile.isEmpty()) {
        const auto path = projectFolder.absoluteFilePath(stingerFile);
        if (!prepareStinger(QUrl::fromLocalFile(path), stingerCut, stingerVolume)) {
            stingerPath_ = path; stingerCutMs_ = stingerCut; stingerVolume_ = stingerVolume;
            stingerState_ = "Error"; stingerError_ = tr("Stinger unavailable. Choose and prepare its file again.");
        }
    }
    setProgramAudioDelay(project.value("programAudioDelayMs").toInt());
    setAuxiliaryClip(project.value("auxiliaryClip").toBool(auxiliaryClip()));
    setAuxiliaryMic(project.value("auxiliaryMic").toBool(auxiliaryMic()));
    playlistMediaDurations_.clear();
    playlist_ = std::move(restoredPlaylist);
    playlistCueStates_.clear();
    playlistFallbackId_ = projectVersion >= fallbackProjectVersion ? restoredFallback : QString{};
    rundownStarts_ = std::move(restoredStarts);
    rundownArmed_ = restoredArmed;
    rundownHoldOnOpen_ = restoredHoldOnOpen;
    rundownHeld_ = restoredArmed && restoredHoldOnOpen;
    setPlaylistRestoreProgram(project.value("playlistRestoreProgram").toBool());
    setPlaylistRepeat(project.value("playlistRepeat").toBool());
    clipLoop_ = project.value("clipLoop").toBool();
    previewAudio_ = -1;
    const auto clipPath = project.value("clip").toString();
    const auto graphicPath = project.value("graphic").toString();
    const auto fullClip = projectFolder.absoluteFilePath(clipPath);
    const auto fullGraphic = projectFolder.absoluteFilePath(graphicPath);
    setTone(false);
    fadeTarget_ = blackSource;
    finishTake();
    select(0);
    if (!assignmentsField.isUndefined()) {
        for (int slot = 0; slot < int(camera_.size()); ++slot) {
            auto &camera = camera_[slot];
            const auto assignment = assignments[slot].toObject();
            const auto key = assignment.value("id").toString();
            if (!key.isEmpty() && camera.pipeline && camera.key == key)
                continue;
            release(camera.pipeline);
            camera.key = key;
            camera.name = assignment.value("name").toString();
            camera.issue.clear();
            camera.frames.store(0, std::memory_order_relaxed);
            camera.opening.invalidate();
            camera.sinceFrame.invalidate();
        }
        emit cameraInputsChanged();
        retryCameraConnections(true);
    }
    watchInput(-1);
    for (const auto &key : inputCanvases_.keys()) disconnectInputCanvas(key.toInt());
    inputCanvases_.clear();
    inputCameraMoves_.clear();
    clearMediaInputs();
    mediaInputs_ = std::move(restoredInputs);
    inputFraming_ = restoredFraming;
    overlayPreferences_ = restoredOverlayPreferences;
    emit overlayChannelsChanged();
    for (int slot = 0; slot < sceneSource; ++slot)
        applyInputFraming(slot);
    for (int slot : sceneSlots)
        applyInputFraming(slot);
    emit inputFramingChanged();
    for (auto &input : mediaInputs_) {
        if (input->id == playlistFallbackId_ && !input->image && input->canBePlaylistFallback())
            input->paused = true;
        if (!input->loaded) {
            input->state = mediaExists(*input) ? tr("In library") : tr("Missing");
        } else if (attachMediaInput(*input)) {
            openMediaInput(*input);
        } else {
            input->state = tr("Unavailable");
        }
    }
    emit mediaInputsChanged();
    emit auxiliaryExcludedSourceChanged();
    resetOverlayChannels(restoredOverlays);
    for (int slot = 0; slot < overlayCount; ++slot)
        overlays_[slot].data = std::move(restoredData[slot]);
    pollOverlayData();
    emit overlayChannelsChanged();
    for (int index = 0; index < int(scenes_.size()); ++index) {
        for (int branch = 0; branch < sceneBranchCount; ++branch)
            connectNestedScene(index, branch, blackSource);
    }
    scenes_ = restored;
    inputCanvases_ = restoredCanvases;
    refreshInputCanvases();
    emit inputCanvasesChanged();
    sceneHistory_ = {};
    isolated_ = {};
    sceneOrder_ = restoredOrder;
    sceneEditorIndex_ = previewScene >= 0 ? previewScene : sceneOrder_.isEmpty() ? 0 : sceneOrder_.front();
    for (int index = 0; index < int(scenes_.size()); ++index)
        applyScene(index);
    updateMediaMix(1);
    emit sceneCatalogChanged();
    emit sceneChanged();
    setOverlay(false);
    stopBrowser();
    overlayLoaded_ = false;
    emit graphicPreview({});
    overlayPath_ = fullGraphic;
    overlayState_ = tr("No graphic");
    release(clip_);
    clipPath_ = fullClip;
    sourceState_ = tr("No clip");
    if (!clipPath.isEmpty() && QFileInfo(fullClip).isFile())
        loadClip(QUrl::fromLocalFile(fullClip));
    else if (clipPath.isEmpty())
        clipPath_.clear();
    else
        sourceState_ = tr("Clip missing");
    if (!graphicPath.isEmpty() && QFileInfo(fullGraphic).isFile())
        loadOverlay(QUrl::fromLocalFile(fullGraphic));
    else if (graphicPath.isEmpty())
        overlayPath_.clear();
    else
        overlayState_ = tr("Graphic missing");
    // Loading the legacy clip may expose its tile; retain the saved catalog exactly.
    enabledBuiltInInputs_ = restoredBuiltIns;
    emit builtInInputNamesChanged();
    if (!mediaInput(selection) || mediaInput(selection)->bin)
        select(selection);
    projectUrl_ = recover ? QUrl{} : url;
    recoveredProject_ = recover;
    refreshRundownConfiguration();
    rundownSavedConfiguration_ = hasProject() ? rundownConfiguration_ : QByteArray{};
    rundownSavedProjectDigest_ = QCryptographicHash::hash(savedData, QCryptographicHash::Sha256);
    loadRundownExecution();
    emit projectChanged();
    if (sourceState_ == tr("Clip missing") || overlayState_ == tr("Graphic missing")
        || std::any_of(mediaInputs_.begin(), mediaInputs_.end(), [this](const auto &input) {
            return input->state == tr("Missing");
        }))
        report(tr("Project opened with missing media."));
    emit statusChanged();
    resetProgramLoudness();
    return true;
}

QVariantList Studio::checkMediaFiles() const
{
    QVariantList items;
    const auto inspect = [&items](const QString &role, const QString &path) {
        if (path.isEmpty())
            return;
        const QFileInfo file(path);
        items.append(QVariantMap{{"role", role}, {"name", file.fileName()},
                                 {"path", file.absoluteFilePath()},
                                 {"ready", file.isFile() && file.isReadable()}});
    };
    inspect(tr("Clip"), clipPath_);
    inspect(tr("Graphic"), overlayPath_);
    for (const auto &input : mediaInputs_) {
        if (mediaUrl(*input).isLocalFile())
            inspect(input->name, input->path);
    }
    for (int slot = 0; slot < overlayCount; ++slot)
        inspect(tr("Overlay %1 data").arg(slot + 1), overlays_[slot].data.path);
    for (qsizetype index = 0; index < playlist_.size(); ++index) {
        if (!playlist_[index].cue)
            inspect(tr("Playlist %1").arg(index + 1), playlist_[index].path);
    }
    return items;
}

void Studio::relinkMissingFiles(const QUrl &folder)
{
    if (!pipeline_ || !folder.isLocalFile() || !QFileInfo(folder.toLocalFile()).isDir()) {
        report(tr("Choose an existing folder for the missing media."));
        return;
    }
    const QDir directory(folder.toLocalFile());
    QHash<QString, QString> missingByName;
    QHash<QString, QString> replacements;
    const auto fileKey = [](const QString &name) {
#if defined(Q_OS_WIN)
        return name.toCaseFolded();
#else
        return name;
#endif
    };
    for (const auto &entry : checkMediaFiles()) {
        const auto item = entry.toMap();
        if (item.value("ready").toBool())
            continue;
        const auto path = QDir::cleanPath(item.value("path").toString());
        const auto name = item.value("name").toString();
        const auto key = fileKey(name);
        if (missingByName.contains(key) && missingByName.value(key) != path) {
            // A filename shared by different original paths needs a manual choice.
            replacements.remove(missingByName.value(key));
            missingByName[key].clear();
            continue;
        }
        missingByName.insert(key, path);
        const QFileInfo candidate(directory.filePath(name));
        if (candidate.isFile() && candidate.isReadable())
            replacements.insert(path, candidate.absoluteFilePath());
    }
    const auto replacementFor = [&replacements](const QString &path) {
        return path.isEmpty() ? QString{} : replacements.value(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    };
    int changed = 0;
    for (const auto &input : mediaInputs_) {
        if (input->screen || !mediaUrl(*input).isLocalFile())
            continue;
        const auto replacement = replacementFor(input->path);
        if (replacement.isEmpty())
            continue;
        relinkMediaInput(input->slot, QUrl::fromLocalFile(replacement));
        changed += input->path == replacement;
    }
    if (const auto replacement = replacementFor(clipPath_); !replacement.isEmpty()) {
        loadClip(QUrl::fromLocalFile(replacement));
        changed += clipPath_ == replacement;
    }
    if (const auto replacement = replacementFor(overlayPath_); !replacement.isEmpty()) {
        loadOverlay(QUrl::fromLocalFile(replacement));
        changed += overlayPath_ == replacement;
    }
    for (int slot = 0; slot < overlayCount; ++slot) {
        auto &channel = overlays_[slot];
        const auto replacement = replacementFor(channel.data.path);
        if (replacement.isEmpty())
            continue;
        const bool follow = channel.data.followOnAir;
        if (linkOverlayData(slot, channel.cue.layout, QUrl::fromLocalFile(replacement))) {
            followOverlayDataOnAir(slot, follow);
            ++changed;
        }
    }
    if (!playlistRunning_) {
        int updatedClips = 0;
        for (auto &entry : playlist_) {
            if (const auto replacement = replacementFor(entry.path); !replacement.isEmpty()) {
                entry.path = replacement;
                ++updatedClips;
            }
        }
        if (updatedClips)
            emit playlistChanged();
        changed += updatedClips;
    }
    report(changed ? tr("Relinked %n missing media reference(s).", nullptr, changed)
                   : tr("No missing references could be relinked from this folder."));
}

QStringList Studio::recordingProfiles() const
{
    QStringList labels;
    for (const auto &profile : ::recordingProfiles) {
        const auto resolution = tr("%1 × %2 · %3 fps").arg(profile.width).arg(profile.height).arg(videoRate_);
        const auto bitrate = QLocale().toString(profile.videoKbps / 1000.0, 'f', 1);
        labels.append(profile.mezzanine ? tr("Mezzanine %1p · %2 fps · %3 Mb/s").arg(profile.height).arg(videoRate_).arg(bitrate)
                                         : tr("%1 · %2 Mb/s").arg(resolution, bitrate));
    }
    return labels;
}

bool Studio::ndiAvailable() const
{
    return missingFactories({"ndisrc", "ndisrcdemux"}).isEmpty();
}

bool Studio::ndiOutputAvailable() const
{
    return missingFactories({"ndisinkcombiner", "ndisink"}).isEmpty();
}

QVariantList Studio::runtimeChecks() const
{
    QVariantList checks;
    const auto components = [&checks, this](const char *id, const QString &name, bool required,
                                            std::initializer_list<const char *> names) {
        const auto missing = missingFactories(names);
        const auto detail = missing.isEmpty() ? tr("Components detected") : tr("Missing %1").arg(missing.join(", "));
        checks.append(QVariantMap{{"id", QString::fromLatin1(id)}, {"name", name}, {"available", missing.isEmpty()},
                                  {"required", required}, {"detail", detail}});
    };
    components("studio", tr("Switcher and mixer"), true, studioFactories);
    components("recording", tr("H.264 / AAC recording"), true,
               {"x264enc", "h264parse", "avenc_aac", "aacparse", "splitmuxsink", "matroskamux"});
    components("rtmp", tr("RTMP output"), false, {"rtmp2sink", "flvmux"});
    components("rtmp-input", tr("RTMP input from an ingest service"), false, {"rtmp2src", "flvdemux"});
    components("srt", tr("SRT input and output"), false, {"srtsrc", "srtsink", "mpegtsmux", "tsdemux"});
    components("decklink", tr("DeckLink output plugins"), false, {"decklinkvideosink", "decklinkaudiosink"});
#if defined(Q_OS_LINUX)
    components("virtual-camera", tr("PipeWire virtual camera"), false, {"pipewiresink"});
#endif
    components("rtsp", tr("RTSP input"), false, {"rtspsrc", "rtpbin", "rtph264depay"});
    components("ndi-input", tr("NDI input plugins"), false, {"ndisrc", "ndisrcdemux"});
    components("ndi-output", tr("NDI output plugins"), false, {"ndisinkcombiner", "ndisink"});
#if defined(LIVEFORGE_NDI_TALLY)
    checks.append(QVariantMap{{"id", "ndi-tally"}, {"name", tr("Native NDI tally adapter")}, {"available", true},
                              {"required", false}, {"detail", tr("Built in. Requires the NDI runtime and input plugins.")}});
#else
    checks.append(QVariantMap{{"id", "ndi-tally"}, {"name", tr("Native NDI tally adapter")}, {"available", false},
                              {"required", false}, {"detail", tr("Requires a build with the NDI SDK headers.")}});
#endif
    components("http", tr("HTTP media input"), false, {"souphttpsrc"});
    components("hls", tr("HLS input"), false, {"souphttpsrc", "hlsdemux", "tsdemux"});
    components("mpeg-program-stream", tr("MPEG-2 / AC-3 file input"), false,
               {"mpegpsdemux", "mpegvideoparse", "avdec_mpeg2video", "avdec_ac3"});
    components("deinterlace", tr("Interlaced MPEG file input"), false, {"deinterlace"});
    components("chroma", tr("Scene chroma key"), false, {"alpha"});
    components("layer-shadow", tr("Input layer shadows"), false, {"videobox"});
    const bool omt = omtAvailable();
    checks.append(QVariantMap{{"id", "omt-input"}, {"name", tr("OMT input")}, {"available", omt}, {"required", false},
                              {"detail", omt ? tr("OMT receiver detected") : tr("Requires the optional OMT receiver")}});

    const bool screen = screenCaptureAvailable();
    checks.append(QVariantMap{{"id", "screen"}, {"name", tr("Screen and window capture")}, {"available", screen},
                              {"required", false}, {"detail", screen ? tr("Capture backend detected")
                                                                  : tr("Requires the capture backend and a desktop session")}});
    const bool browser = htmlAvailable();
    checks.append(QVariantMap{{"id", "browser"}, {"name", tr("Browser sources")}, {"available", browser},
                              {"required", false}, {"detail", browser ? tr("Browser worker detected")
                                                                    : tr("Browser worker dependencies unavailable")}});
    const bool pdf = pdfAvailable();
    checks.append(QVariantMap{{"id", "pdf"}, {"name", tr("PDF sources")}, {"available", pdf},
                              {"required", false}, {"detail", pdf ? tr("Qt PDF is available") : tr("Requires a build with Qt PDF")}});
    return checks;
}

void Studio::recordTo(const QUrl &url, int profile, int additionalAudioBuses)
{
    recordVideoTo(record_, url, {}, 0, {}, -1, profile, additionalAudioBuses);
}

QVariantMap Studio::recordingSegmentLimits() const
{
    return {{"seconds", segmentSeconds_}, {"mebibytes", segmentMebibytes_}};
}

bool Studio::configureRecordingSegments(int seconds, int mebibytes)
{
    if (seconds < 0 || mebibytes < 0 || (seconds == 0 && mebibytes == 0)) {
        report(tr("Set a time or size limit for recording segments."));
        return false;
    }
    segmentSeconds_ = seconds;
    segmentMebibytes_ = mebibytes;
    return true;
}

QVariantMap Studio::recordingStorage(const QUrl &folder, int recordings, int profile) const
{
    const QFileInfo directory(folder.toLocalFile());
    if (!folder.isLocalFile() || !directory.isDir())
        return {{"error", tr("Choose an existing recording folder.")}};
    const QStorageInfo storage(directory.absoluteFilePath());
    if (!storage.isValid() || !storage.isReady() || storage.bytesAvailable() < 0)
        return {{"error", tr("Free space for this folder could not be determined.")}};
    if (storage.isReadOnly() || !directory.isWritable())
        return {{"error", tr("The recording folder is read-only or unavailable for writing.")}};
    if (!validRecordingProfile(profile))
        return {{"error", tr("Choose a recording profile.")}};
    const auto &format = ::recordingProfiles[profile];
    const int audioBps = format.mezzanine ? mezzaninePcmBps : outputAudioBps;
    constexpr int storageMarginPercent = 10;
    const qint64 bytesPerHour = (qint64(format.videoKbps) * 1000 + audioBps) * 3600 / 8
                               * std::clamp(recordings, 1, recorderLimit()) * (100 + storageMarginPercent) / 100;
    const auto available = storage.bytesAvailable();
    const auto minutes = qint64(available / (bytesPerHour / 60.0));
    const QLocale locale;
    return {{"folder", QDir::toNativeSeparators(directory.absoluteFilePath())},
            {"bytesPerSecond", bytesPerHour / 3600}, {"writeRate", locale.formattedDataSize(bytesPerHour / 3600)},
            {"marginPercent", storageMarginPercent},
            {"available", locale.formattedDataSize(available)},
            {"perHour", locale.formattedDataSize(bytesPerHour)},
            {"hours", locale.toString(minutes / 60)}, {"minutes", locale.toString(minutes % 60)}};
}

void Studio::checkRecordingWrite(const QUrl &folder)
{
    if (recordingWriteCheck_.value("pending").toBool())
        return;
    recordingWriteCheck_ = {{"folder", folder}, {"pending", true}};
    recordingWriteProbe_.setFuture(QtConcurrent::run([folder]() -> QVariantMap {
        const QFileInfo directory(folder.toLocalFile());
        if (!folder.isLocalFile() || !directory.isDir())
            return {{"error", tr("Choose an existing recording folder.")}};

        QTemporaryFile sample(QDir(directory.absoluteFilePath()).filePath(".liveforge-write-XXXXXX"));
        if (!sample.open())
            return {{"error", tr("Could not create the write sample. %1").arg(sample.errorString())}};

        constexpr qint64 sampleBytes = 16 * 1024 * 1024;
        QList<quint32> data(sampleBytes / sizeof(quint32));
        QRandomGenerator::global()->fillRange(data.data(), data.size());
        QElapsedTimer elapsed;
        elapsed.start();
        if (sample.write(reinterpret_cast<const char *>(data.constData()), sampleBytes) != sampleBytes
            || !sample.flush())
            return {{"error", tr("Could not write the sample. %1").arg(sample.errorString())}};

#if defined(Q_OS_WIN)
        const bool synced = ::_commit(sample.handle()) == 0;
#else
        const bool synced = ::fsync(sample.handle()) == 0;
#endif
        if (!synced)
            return {{"error", tr("The destination could not confirm the sample write.")}};

        const double rate = sampleBytes * 1e9 / std::max<qint64>(1, elapsed.nsecsElapsed());
        return {{"bytesPerSecond", rate},
                {"rate", QLocale().formattedDataSize(qint64(rate))}};
    }));
    emit recordingWriteCheckChanged();
}

bool Studio::hasActiveMediaOutputs() const
{
    return record_.pipeline || backupRecord_.pipeline || isoActive() || activeRtmpDestinations()
        || activeSrtDestinations() || deckLinkOutput_ || ndiOutput_ || virtualCamera_;
}

int Studio::encoderPreflightLimit() const
{
    return LiveForgeMedia::encoderPreflightLimit;
}

void Studio::checkEncoders(int profile, int encoders)
{
    if (encoderPreflight_.value("pending").toBool() || hasActiveMediaOutputs())
        return;
    encoderPreflightCancelled_.store(false, std::memory_order_relaxed);
    encoderPreflight_ = {{"pending", true}, {"profile", profile}, {"encoders", encoders}};
    encoderPreflightProbe_.setFuture(QtConcurrent::run(
        [fps = videoRate_, profile, encoders, cancelled = &encoderPreflightCancelled_] {
            auto result = LiveForgeMedia::measureH264Encoding(fps, profile, encoders, cancelled);
            result.insert("profile", profile);
            result.insert("encoders", encoders);
            return result;
        }));
    emit encoderPreflightChanged();
}

void Studio::recordBackupTo(const QUrl &url, bool auxiliary, int profile)
{
    recordBackupBus(url, auxiliary ? 1 : 0, profile);
}

void Studio::recordIsoTo(const QUrl &url, int source, bool includeAudio, int profile, int additionalAudioBuses)
{
    if (source < clipSource || isoActive(source)) {
        report(tr("This source already has an active ISO, or cannot be recorded in isolation."));
        return;
    }
    const auto available = std::find_if(isolated_.begin(), isolated_.end(), [](const auto &output) {
        return !output.pipeline;
    });
    if (available == isolated_.end()) {
        report(tr("Stop an isolated recording before starting another."));
        return;
    }
    QString videoChannel;
    QString audioChannel;
    if (source == clipSource && clip_) {
        if (playlistRunning_) {
            report(tr("Stop the playlist before recording the clip slot in isolation."));
            return;
        }
        videoChannel = QStringLiteral("lf-clip-iso-v");
        audioChannel = QStringLiteral("lf-clip-iso-a");
    } else if (source >= firstCamera && source < sceneSource && camera_[source - firstCamera].pipeline) {
        const int camera = source - firstCamera;
        videoChannel = QStringLiteral("lf-camera-iso-%1").arg(camera);
        audioChannel = QStringLiteral("lf-camera-iso-audio-%1").arg(camera);
    } else {
        const auto [mediaVideo, mediaAudio] = mediaIsolationChannels(source);
        videoChannel = mediaVideo;
        audioChannel = mediaAudio;
    }
    if (videoChannel.isEmpty()) {
        report(tr("Load the selected video or camera before recording ISO."));
        return;
    }
    recordVideoTo(*available, url, videoChannel, 0, includeAudio ? audioChannel : QString{}, source, profile,
                  additionalAudioBuses);
}

bool Studio::isoActive(int source) const
{
    return std::any_of(isolated_.begin(), isolated_.end(), [source](const auto &output) {
        return output.pipeline && (source < 0 || output.source == source);
    });
}

QString Studio::isoState() const
{
    for (const auto &state : {tr("Recording"), tr("Starting"), tr("Finalizing"), tr("Error")}) {
        if (std::any_of(isolated_.begin(), isolated_.end(), [&state](const auto &output) {
            return output.state == state;
        }))
            return state;
    }
    return tr("Idle");
}

QVariantList Studio::isolatedRecordings() const
{
    QVariantList recordings;
    for (const auto &output : isolated_) {
        if (!output.pipeline)
            continue;
        auto path = output.location;
        path.chop(QStringLiteral("-%05d.mkv").size());
        path.replace(QStringLiteral("%%"), QStringLiteral("%"));
        recordings.append(QVariantMap{{"source", output.source}, {"audio", output.sourceAudio},
                                      {"audioTracks", int(output.timelineAudioTracks.size())},
                                      {"height", ::recordingProfiles[output.recordingProfile].height},
                                      {"state", output.state}, {"path", QDir::toNativeSeparators(path)}});
    }
    return recordings;
}

bool Studio::isRecordingPathInUse(const QString &location) const
{
    const auto usesLocation = [&location](const auto &output) {
        return output.pipeline && output.location.compare(location, Qt::CaseInsensitive) == 0;
    };
    return usesLocation(record_) || usesLocation(backupRecord_)
        || std::any_of(isolated_.begin(), isolated_.end(), usesLocation);
}

void Studio::recordBackupBus(const QUrl &url, int bus, int profile, int additionalAudioBuses)
{
    if (bus >= 0 && bus <= LiveForgeMedia::auxiliaryBusCount)
        recordVideoTo(backupRecord_, url, {}, bus, {}, -1, profile, additionalAudioBuses);
}

void Studio::recordVideoTo(Output &output, const QUrl &url, const QString &isoChannel, int audioBus,
                           const QString &isoAudioChannel, int source, int profile, int additionalAudioBuses)
{
    if (!pipeline_ || output.pipeline || !url.isLocalFile() || url.toLocalFile().isEmpty())
        return;
    if (!validRecordingProfile(profile)) {
        report(tr("Choose a recording profile."));
        return;
    }
    if (additionalAudioBuses < 0 || additionalAudioBuses >= (1 << (1 + LiveForgeMedia::auxiliaryBusCount))) {
        report(tr("Choose available audio buses for the recording."));
        return;
    }
    QFileInfo target(url.toLocalFile());
    const auto base = target.completeBaseName();
    const auto directoryPath = target.dir().canonicalPath();
    if (base.isEmpty() || directoryPath.isEmpty()) {
        report(tr("Choose an existing folder and an unused recording name."));
        return;
    }
    const QDir directory(directoryPath);
    const auto timelineFile = base + QStringLiteral(".timeline.json");
    if (directory.entryList({QStringLiteral("*.timeline.json")}, QDir::Files)
            .contains(timelineFile, Qt::CaseInsensitive)) {
        report(tr("Choose an unused recording name. A timeline already exists for this name."));
        return;
    }
    const auto existing = directory.entryList({"*.mkv"}, QDir::Files);
    for (const auto &name : existing) {
        if (name.startsWith(base + "-", Qt::CaseInsensitive)) {
            report(tr("Choose an existing folder and an unused recording name."));
            return;
        }
    }
    QString location = directory.absoluteFilePath(base);
    location.replace('%', QStringLiteral("%%"));
    location += QStringLiteral("-%05d.mkv");
    if (isRecordingPathInUse(location)) {
        report(tr("Choose a different name for each recording."));
        return;
    }
    output.location = location;
    output.source = source;
    output.sourceAudio = !isoAudioChannel.isEmpty();
    output.decoderTimestamps = false;
    output.isoHeldFrames = 0;
    output.clipIsoAudioMuted = true;
    output.audioBus = audioBus;
    output.additionalAudioBuses = isoChannel.isEmpty() ? additionalAudioBuses & ~(1 << audioBus) : additionalAudioBuses;
    output.recordingProfile = profile;
    output.videoStats = std::make_unique<RecordingVideoStats>(videoRate_);
    output.programVideoCounts.reset();
    output.timelinePath = directory.absoluteFilePath(timelineFile);
    output.timelineSource = source >= 0 ? inputName(source) : tr("Program");
    output.timelineOrigin = GST_CLOCK_TIME_NONE;
    output.timelineStop = GST_CLOCK_TIME_NONE;
    output.timelineSegments = {};
    output.timelineAudioTracks = {};
    const auto names = audioBusNames();
    const auto addBus = [&](int bus, const QString &codec) {
        output.timelineAudioTracks.append(QJsonObject{{"index", int(output.timelineAudioTracks.size())}, {"kind", "bus"},
                                                      {"bus", bus}, {"name", names[bus]}, {"codec", codec}});
    };
    const auto primaryCodec = ::recordingProfiles[profile].mezzanine ? QStringLiteral("pcm_s24le") : QStringLiteral("aac");
    if (isoChannel.isEmpty()) {
        addBus(audioBus, primaryCodec);
    } else if (output.sourceAudio) {
        const auto *input = mediaInput(source);
        const auto id = input ? input->id : QStringLiteral("builtin:%1").arg(source);
        output.timelineAudioTracks.append(QJsonObject{{"index", 0}, {"kind", "source"}, {"source_slot", source},
                                                      {"source_id", id}, {"name", output.timelineSource},
                                                      {"codec", primaryCodec}});
    }
    for (int bus = 0; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        if (output.additionalAudioBuses & (1 << bus))
            addBus(bus, QStringLiteral("pcm_s24le"));
    }
    output.recordingEos = false;
    output.segmentTime = quint64(segmentSeconds_) * GST_SECOND;
    output.segmentBytes = quint64(segmentMebibytes_) * 1024 * 1024;
    output.timelineWarning = false;
    startOutput(output, true, location, isoChannel, isoAudioChannel);
}

void Studio::startStream(const QString &server, const QString &key, bool reconnect, int audioBus)
{
    startRtmpDestination(0, server, key, reconnect, audioBus);
}

void Studio::streamTo(const QString &url, bool reconnect, int audioBus)
{
    startRtmpDestination(0, url, {}, reconnect, audioBus);
}

QVariantList Studio::rtmpDestinations() const
{
    QVariantList result;
    for (const auto &stream : streams_) {
        const auto &counts = stream.output.programVideoCounts;
        const auto frames = counts ? counts->acceptedByOutputInput.load(std::memory_order_relaxed) : 0;
        QVariantMap status{{"state", stream.output.state}, {"active", !stream.url.isEmpty()},
                           {"error", stream.error}, {"kbps", stream.kbps},
                           {"bytes", qint64(stream.bytes)}, {"queuedVideoFrames", qint64(frames)},
                           {"retryCount", stream.retryCount}};
        if (counts && stream.videoStats) {
            status.insert("encodedVideoFrames", qint64(counts->encodedAtTap.load(std::memory_order_relaxed)));
            status.insert("videoFramesAtMux", qint64(stream.videoStats->enteredMux.load(std::memory_order_relaxed)));
            status.insert("videoFramesFromMux", qint64(stream.videoStats->leftMux.load(std::memory_order_relaxed)));
        }
        result.append(status);
    }
    return result;
}

int Studio::activeRtmpDestinations() const
{
    return int(std::count_if(streams_.cbegin(), streams_.cend(), [](const auto &stream) {
        return !stream.url.isEmpty();
    }));
}

void Studio::startRtmpDestination(int index, const QString &server, const QString &key, bool reconnect, int audioBus)
{
    if (!pipeline_ || index < 0 || index >= int(streams_.size()))
        return;
    auto &stream = streams_[index];
    if (!stream.url.isEmpty())
        return;
    if (activeRtmpDestinations() + activeSrtDestinations() >= LiveForgeMedia::networkDestinationLimit) {
        stream.error = tr("Stop a network output before starting another. Up to five RTMP and SRT outputs can run together.");
        stream.output.state = tr("Error");
        report(stream.error);
        return;
    }
    QString url = server.trimmed();
    const auto trimmedKey = key.trimmed();
    if (!trimmedKey.isEmpty()) {
        while (url.endsWith('/'))
            url.chop(1);
        url += '/' + trimmedKey;
    }
    const QUrl target(url);
    if (!target.isValid() || (target.scheme() != "rtmp" && target.scheme() != "rtmps")
        || target.host().isEmpty() || target.path().isEmpty()) {
        stream.error = tr("Enter a valid RTMP or RTMPS server URL, including the application path (for example /live).\nAdd the stream key in its separate field, or use the complete publish URL.");
        stream.output.state = tr("Error");
        report(stream.error);
        return;
    }
    if (audioBus < 0 || audioBus > LiveForgeMedia::auxiliaryBusCount) {
        report(tr("Choose an available audio bus."));
        return;
    }
    stream.output.audioBus = audioBus;
    stream.url = url;
    stream.key = trimmedKey;
    stream.reconnect = reconnect;
    stream.retryCount = 0;
    stream.error.clear();
    stream.kbps = 0;
    stream.bytes = 0;
    stream.output.programVideoCounts.reset();
    startOutput(stream.output, false, stream.url);
}

bool Studio::srtAvailable() const
{
    for (const auto *factory : {"srtsink", "mpegtsmux"}) {
        auto *feature = gst_element_factory_find(factory);
        if (!feature)
            return false;
        gst_object_unref(feature);
    }
    return true;
}

int Studio::internalRouteIndex(const QString &key)
{
    for (int index = 0; index < LiveForgeMedia::internalRouteCount; ++index) {
        if (key == QStringLiteral("route:%1").arg(index + 1))
            return index;
    }
    return -1;
}

bool Studio::validInternalRoute(const InternalRoute &route)
{
    const auto &source = route.source;
    const bool builtin = source.size() == 9 && source.startsWith("builtin:")
        && source.back().unicode() >= u'0' && source.back().unicode() < u'0' + sceneSource;
    return route.name.size() <= 80 && !route.name.contains(QChar::Null) && !route.name.contains(u'\n')
        && !route.name.contains(u'\r') && route.audioBus >= 0 && route.audioBus <= LiveForgeMedia::auxiliaryBusCount
        && (source == "program" || source == "preview" || source == "multiview" || builtin || !QUuid(source).isNull());
}

QString Studio::internalRouteName(int index) const
{
    const auto &name = internalRoutes_[index].name;
    return name.isEmpty() ? tr("Route %1").arg(index + 1) : name;
}

bool Studio::internalRouteInUse(int index) const
{
    return (ndiOutput_ && ndiInternalRoute_ == index)
        || std::any_of(srtDestinations_.cbegin(), srtDestinations_.cend(), [index](const auto &destination) {
            return destination.output.pipeline && internalRouteIndex(destination.videoSource) == index;
        });
}

QString Studio::routedVideoName(const QString &source) const
{
    if (source == "program")
        return tr("Program");
    if (source == "preview")
        return tr("Preview");
    if (source == "multiview")
        return tr("Multiview");
    const int slot = routedVideoSlot(source);
    return slot >= 0 ? inputName(slot) : QString{};
}

QVariantList Studio::internalRoutes() const
{
    QVariantList routes;
    for (int index = 0; index < int(internalRoutes_.size()); ++index) {
        const auto &route = internalRoutes_[index];
        const auto picture = routedVideoName(route.source);
        routes.append(QVariantMap{{"key", QStringLiteral("route:%1").arg(index + 1)}, {"name", internalRouteName(index)},
                                  {"customName", route.name}, {"source", route.source}, {"picture", picture},
                                  {"audioBus", route.audioBus}, {"available", !picture.isEmpty()},
                                  {"publishing", internalRouteInUse(index)}});
    }
    return routes;
}

bool Studio::configureInternalRoute(int index, const QString &name, const QString &source, int audioBus)
{
    const InternalRoute route{name.trimmed(), source, audioBus};
    if (index < 0 || index >= int(internalRoutes_.size()) || !validInternalRoute(route))
        return false;
    if (internalRoutes_[index] == route)
        return true;
    if (internalRouteInUse(index)) {
        report(tr("Stop publishing this internal route before changing it."));
        return false;
    }
    internalRoutes_[index] = route;
    emit internalRoutesChanged();
    return true;
}

void Studio::sendSrt(const QString &url, bool listen)
{
    sendSrtMode(url, listen ? QStringLiteral("listener") : QString{});
}

void Studio::sendSrtMode(const QString &url, const QString &requestedMode, int audioBus)
{
    startSrtDestination(0, url, requestedMode, audioBus);
}

QVariantList Studio::srtDestinations() const
{
    QVariantList result;
    for (const auto &destination : srtDestinations_) {
        const auto &output = destination.output;
        const int route = internalRouteIndex(destination.videoSource);
        const auto pictureName = route >= 0 ? internalRouteName(route) : routedVideoName(destination.videoSource);
        const auto frames = output.programVideoCounts
            ? output.programVideoCounts->acceptedByOutputInput.load(std::memory_order_relaxed) : 0;
        result.append(QVariantMap{{"state", output.state}, {"active", output.pipeline != nullptr},
                                  {"closing", bool(destination.retiring)},
                                  {"endpoint", destination.endpoint}, {"mode", destination.mode},
                                  {"error", destination.error}, {"kbps", destination.kbps},
                                  {"bytes", qint64(destination.bytes)}, {"videoFrames", qint64(frames)},
                                  {"videoSource", destination.videoSource},
                                  {"videoName", pictureName},
                                  {"sharedVideoEncoder", destination.videoSource == "program" || route >= 0},
                                  {"audioBus", output.audioBus}, {"callers", destination.callers}});
    }
    return result;
}

int Studio::activeSrtDestinations() const
{
    return int(std::count_if(srtDestinations_.cbegin(), srtDestinations_.cend(), [](const auto &destination) {
        return destination.output.pipeline != nullptr;
    }));
}

int Studio::routedVideoSlot(const QString &source) const
{
    for (int slot = 0; slot < sceneSource; ++slot) {
        if (source == QStringLiteral("builtin:%1").arg(slot))
            return slot;
    }
    for (const int index : sceneOrder_) {
        if (scenes_[index].id == source)
            return sceneSlots[index];
    }
    for (const auto &input : mediaInputs_) {
        if (input->id == source && input->bin && !input->audioOnly)
            return input->slot;
    }
    return -1;
}

bool Studio::routedVideoUses(int source) const
{
    return std::any_of(routedVideoTaps_.cbegin(), routedVideoTaps_.cend(), [this, source](const auto &tap) {
        return tap.bin && tap.sourceSlot >= 0 && usesSource(tap.sourceSlot, source);
    });
}

void Studio::updateRoutedVideoTaps()
{
    const auto routed = [this](const QString &source) {
        return std::any_of(routedVideoTaps_.cbegin(), routedVideoTaps_.cend(), [&](const auto &tap) {
            return tap.bin && tap.source == source;
        });
    };
    if (multiviewOutput_ && !routed(QStringLiteral("multiview"))) {
        release(multiviewOutput_);
        multiviewOutputCells_.clear();
        multiviewOutputDirty_ = false;
    }
    auto *preview = element(pipeline_, "srt_preview_gate");
    g_object_set(preview, "drop", !multiviewOutput_ && !routed(QStringLiteral("preview")), nullptr);
    gst_object_unref(preview);
    auto *program = element(pipeline_, "srt_program_gate");
    g_object_set(program, "drop", !multiviewOutput_, nullptr);
    gst_object_unref(program);
    updateSceneActivity();
}

bool Studio::multiviewUses(int source) const
{
    return std::any_of(multiviewOutputCells_.cbegin(), multiviewOutputCells_.cend(), [this, source](const auto &cell) {
        return cell.slot >= 0 && usesSource(cell.slot, source);
    });
}

bool Studio::refreshMultiviewOutput()
{
    QList<MultiviewOutputCell> cells;
    if (multiviewSources_.isEmpty()) {
        for (int slot : enabledBuiltInInputs_)
            cells.append(MultiviewOutputCell{slot});
        for (int index : sceneOrder_)
            cells.append(MultiviewOutputCell{sceneSlots[index]});
        for (const auto &input : mediaInputs_) {
            if (input->loaded)
                cells.append(MultiviewOutputCell{input->bin && !input->audioOnly ? input->slot : -1});
        }
    } else {
        for (const auto &key : multiviewSources_)
            cells.append(MultiviewOutputCell{routedVideoSlot(key)});
    }
    for (auto &cell : cells) {
        if (cell.slot >= 0 && !ensureInputTap(cell.slot))
            cell.slot = -1;
        if (const auto *input = mediaInput(cell.slot))
            cell.alpha = input->hasAlpha();
    }
    const auto sameSource = [](const auto &first, const auto &second) {
        return first.slot == second.slot && first.alpha == second.alpha;
    };
    if (multiviewOutput_ && std::ranges::equal(multiviewOutputCells_, cells, sameSource))
        return true;

    constexpr int columns = 4;
    constexpr int columnWidth = 1920 / columns;
    const int rows = std::max(1, (int(cells.size()) + columns - 1) / columns);
    const int width = std::min(columnWidth, (540 / rows) * 16 / 9) & ~1;
    const int height = (width * 9 / 16) & ~1;
    const auto cellBounds = [&](int index) {
        return QRect((index % columns) * columnWidth + (columnWidth - width) / 2,
                     540 + (540 - rows * height) / 2 + (index / columns) * height, width, height);
    };

    if (multiviewOutput_ && multiviewOutputCells_.size() == cells.size()) {
        // Moving current pictures can keep the live compositor and its negotiated pads.
        auto previous = multiviewOutputCells_;
        for (auto &cell : cells) {
            const auto match = std::find_if(previous.cbegin(), previous.cend(), [&](const auto &candidate) {
                return sameSource(cell, candidate);
            });
            if (match == previous.cend())
                break;
            cell.pad = match->pad;
            previous.erase(match);
        }
        if (previous.isEmpty()) {
            auto *grid = element(multiviewOutput_, "grid");
            for (int index = 0; index < cells.size(); ++index) {
                if (cells[index].pad >= 0) {
                    const auto padName = QByteArray("sink_") + QByteArray::number(cells[index].pad);
                    auto *pad = gst_element_get_static_pad(grid, padName.constData());
                    const auto bounds = cellBounds(index);
                    g_object_set(pad, "xpos", bounds.x(), "ypos", bounds.y(), nullptr);
                    gst_object_unref(pad);
                }
            }
            gst_object_unref(grid);
            multiviewOutputCells_ = cells;
            return true;
        }
    }

    QString graph = QStringLiteral("compositor name=grid background=black force-live=true ignore-inactive-pads=true ");
    QString inputs;
    const auto addCell = [&](int pad, const QString &channel, const QRect &bounds, bool canHaveAlpha) {
        auto caps = LiveForgeMedia::videoCaps(videoRate_, bounds.width(), bounds.height());
        if (canHaveAlpha)
            caps.replace(QStringLiteral("format=I420"), QStringLiteral("format=A420"));
        graph += QStringLiteral("sink_%1::xpos=%2 sink_%1::ypos=%3 ")
                     .arg(pad).arg(bounds.x()).arg(bounds.y());
        // LiveForge's source pipelines already provide fallback pictures. Retain
        // the last composed source frame across a short rendering backlog.
        inputs += QStringLiteral("intervideosrc channel=%1 timeout=18446744073709551615 ! videoscale add-borders=true ! videoconvert "
                                 "! %2 ! grid.sink_%3 ")
                      .arg(channel, caps).arg(pad);
    };
    addCell(0, QStringLiteral("lf-srt-preview"), {0, 0, 960, 540}, false);
    addCell(1, QStringLiteral("lf-srt-program"), {960, 0, 960, 540}, false);
    for (int index = 0; index < cells.size(); ++index) {
        auto &cell = cells[index];
        if (cell.slot >= 0) {
            cell.pad = index + 2;
            addCell(cell.pad, QStringLiteral("lf-canvas-%1").arg(cell.slot), cellBounds(index), cell.alpha);
        }
    }
    // Blend the transparent cells onto the black canvas before converting to the encoder's I420.
    graph += QStringLiteral("! video/x-raw,format=A420 ! videoconvert ! %1 "
                            "! intervideosink channel=lf-srt-multiview sync=false async=false ")
                 .arg(LiveForgeMedia::videoCaps(videoRate_)) + inputs;
    GError *error = nullptr;
    auto *output = gst_parse_launch_full(graph.toUtf8().constData(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &error);
    if (!output || error) {
        qWarning().noquote() << (error ? QString::fromUtf8(error->message) : tr("Could not build Multiview output."));
        g_clear_error(&error);
        if (output)
            gst_object_unref(output);
        return false;
    }
    // The route readers keep their clocks and sockets while the cell layout changes.
    release(multiviewOutput_);
    multiviewOutput_ = output;
    multiviewOutputCells_ = cells;
    if (gst_element_set_state(output, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE) {
        updateSceneActivity();
        return true;
    }
    release(multiviewOutput_);
    multiviewOutputCells_.clear();
    return false;
}

void Studio::pollMultiviewOutput()
{
    if (!multiviewOutput_)
        return;
    bool failed = std::exchange(multiviewOutputDirty_, false) && !refreshMultiviewOutput();
    for (int count = 0; multiviewOutput_ && !failed && count < 128; ++count) {
        auto *item = message(multiviewOutput_);
        if (!item)
            break;
        if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_ERROR) {
            qWarning().noquote() << "Multiview output:" << diagnostic(item);
            failed = true;
        } else if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_EOS) {
            failed = true;
        }
        gst_message_unref(item);
    }
    if (!failed)
        return;
    for (int index = 0; index < int(routedVideoTaps_.size()); ++index) {
        if (routedVideoTaps_[index].source == "multiview")
            failRoutedVideoTap(index, tr("Could not render the Multiview output picture."));
    }
}

bool Studio::acquireRoutedVideoTap(int index, const QString &sourceKey, int sourceSlot)
{
    auto &route = routedVideoTaps_[index];
    if (route.bin) {
        if (route.source != sourceKey || route.sourceSlot != sourceSlot)
            return false;
        ++route.users;
        return true;
    }
    if (sourceSlot >= 0 && !ensureInputTap(sourceSlot))
        return false;
    const bool multiview = sourceKey == "multiview";
    if (multiview && !multiviewOutput_ && !refreshMultiviewOutput())
        return false;
    const auto channel = sourceSlot >= 0 ? QStringLiteral("lf-canvas-%1").arg(sourceSlot)
        : multiview ? QStringLiteral("lf-srt-multiview") : QStringLiteral("lf-srt-preview");
    // The taps mirror the live switcher, including its fallback pictures.
    // A delayed render should retain the last picture on the route.
    const auto graph = QStringLiteral(
        "intervideosrc name=srt_route_read channel=%1 timeout=18446744073709551615 ! videoconvert ! %2 "
        "! appsink name=srt_route_video sync=false async=false max-buffers=2 drop=true")
        .arg(channel, LiveForgeMedia::videoCaps(videoRate_));
    GError *error = nullptr;
    auto *tap = gst_parse_bin_from_description(graph.toUtf8().constData(), FALSE, &error);
    if (!tap || error || !gst_bin_add(GST_BIN(pipeline_), tap)) {
        g_clear_error(&error);
        if (tap)
            gst_object_unref(tap);
        updateRoutedVideoTaps();
        return false;
    }
    auto *sink = GST_APP_SINK(element(tap, "srt_route_video"));
    relay_.attachVideoRoute(index, sink);
    gst_object_unref(sink);
    auto *source = element(tap, "srt_route_read");
    auto *pad = gst_element_get_static_pad(source, "src");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, keepInterVideoTimestampsCurrent,
                      new InterVideoTiming{nullptr, GstClockTime(GST_SECOND) / videoRate_},
                      [](gpointer state) { delete static_cast<InterVideoTiming *>(state); });
    gst_object_unref(pad);
    gst_object_unref(source);
    route = {tap, sourceKey, sourceSlot, 1};
    updateRoutedVideoTaps();
    if (gst_element_sync_state_with_parent(tap))
        return true;
    releaseRoutedVideoTap(index);
    return false;
}

void Studio::releaseRoutedVideoTap(int index)
{
    auto &route = routedVideoTaps_[index];
    if (--route.users > 0)
        return;
    auto *tap = std::exchange(route, {}).bin;
    gst_element_set_state(tap, GST_STATE_NULL);
    gst_bin_remove(GST_BIN(pipeline_), tap);
    updateRoutedVideoTaps();
}

void Studio::failRoutedVideoTap(int index, const QString &reason)
{
    for (auto &destination : srtDestinations_) {
        if (destination.videoTap == index)
            srtFailed(destination, reason);
    }
    if (ndiVideoTap_ == index) {
        closeNdiOutput();
        report(reason);
        emit outputError();
    }
}

void Studio::startSrtDestination(int index, const QString &url, const QString &requestedMode, int audioBus,
                                 const QString &videoSource)
{
    if (!pipeline_ || index < 0 || index >= int(srtDestinations_.size()))
        return;
    auto &destination = srtDestinations_[index];
    if (destination.output.pipeline)
        return;
    if (destination.retiring && !destination.retiring->closed) {
        report(tr("Wait for this SRT output to close before restarting it."));
        return;
    }
    const auto reject = [&](const QString &reason) {
        destination.output.state = tr("Error");
        destination.error = reason;
        report(reason);
    };
    destination.endpoint.clear();
    destination.mode.clear();
    destination.output.programVideoCounts.reset();
    destination.statsMeasuredAt = -1;
    destination.transportBytes = 0;
    destination.bytes = 0;
    destination.kbps = 0;
    destination.callers = 0;
    if (activeRtmpDestinations() + activeSrtDestinations() >= LiveForgeMedia::networkDestinationLimit) {
        reject(tr("Stop a network output before starting another. Up to five RTMP and SRT outputs can run together."));
        return;
    }
    QUrl target(url.trimmed(), QUrl::StrictMode);
    QUrlQuery options(target);
    const auto modes = options.allQueryItemValues(QStringLiteral("mode"), QUrl::FullyDecoded);
    const QStringList allowedModes{"caller", "listener", "rendezvous"};
    const auto mode = requestedMode.isEmpty() ? (modes.isEmpty() ? QStringLiteral("caller") : modes.first())
                                               : requestedMode;
    if (!target.isValid() || target.scheme() != "srt" || target.host().isEmpty()
        || target.port() < 1 || !target.userInfo().isEmpty() || target.hasFragment()
        || (!target.path().isEmpty() && target.path() != "/")
        || modes.size() > 1 || !allowedModes.contains(mode)
        || (!modes.isEmpty() && modes.first() != mode)) {
        reject(tr("Enter an SRT URL with a host and port and a mode that matches the selected connection."));
        return;
    }
    if (mode == "rendezvous") {
        const auto ports = options.allQueryItemValues(QStringLiteral("localport"), QUrl::FullyDecoded);
        bool valid = false;
        const auto port = ports.value(0).toInt(&valid);
        if (ports.size() != 1 || !valid || port < 1 || port > 65535) {
            reject(tr("SRT rendezvous requires a localport between 1 and 65535 in the URL."));
            return;
        }
    }
    const int internalRoute = internalRouteIndex(videoSource);
    const auto picture = internalRoute >= 0 ? internalRoutes_[internalRoute].source : videoSource;
    if (internalRoute >= 0)
        audioBus = internalRoutes_[internalRoute].audioBus;
    if (audioBus < 0 || audioBus > LiveForgeMedia::auxiliaryBusCount) {
        reject(tr("Choose an available audio bus."));
        return;
    }
    int videoSlot = -1;
    if (picture != "program" && picture != "preview" && picture != "multiview") {
        videoSlot = routedVideoSlot(picture);
        if (videoSlot < 0) {
            reject(tr("Choose a route with an available video source."));
            return;
        }
    }
    destination.output.audioBus = audioBus;
    destination.videoSource = videoSource;
    destination.videoSlot = videoSlot;
    destination.mode = mode;
    destination.error.clear();
    destination.endpoint = target.adjusted(QUrl::RemoveQuery | QUrl::RemovePath).toDisplayString();
    options.removeAllQueryItems(QStringLiteral("mode"));
    options.addQueryItem(QStringLiteral("mode"), mode);
    target.setQuery(options);
    startOutput(destination.output, false, QString::fromUtf8(target.toEncoded()));
    if (internalRoute >= 0)
        emit internalRoutesChanged();
}

void Studio::startOutput(Output &output, bool recording, const QString &destination,
                         const QString &isoChannel, const QString &isoAudioChannel)
{
    encoderPreflightCancelled_.store(true, std::memory_order_relaxed);
    const int srtSlot = srtIndex(output);
    auto *srt = srtSlot >= 0 ? &srtDestinations_[srtSlot] : nullptr;
    const bool srtListener = srt && srt->mode == "listener";
    const int streamIndex = rtmpIndex(output);
    auto *stream = streamIndex >= 0 ? &streams_[streamIndex] : nullptr;
    const int route = programRoute(output);
    const auto &profile = ::recordingProfiles[output.recordingProfile];
    const bool pcm = recording && profile.mezzanine;
    bool overrideRtmpPacing = false;
    const int rtmpPacing = qEnvironmentVariableIntValue("LIVEFORGE_TEST_RTMP_VIDEO_PACED_AUDIO", &overrideRtmpPacing);
    const bool paceRtmpAudio = stream && (overrideRtmpPacing ? rtmpPacing == 1 : videoRate_ == 60);
    bool compareAac = false;
    const int sharedAacSetting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_SHARED_AAC", &compareAac);
    const bool sharedAac = route >= 0 && !pcm && (paceRtmpAudio || !compareAac || sharedAacSetting == 1);
    bool directClipIso = false;
    if (recording && route < 0 && output.source == clipSource && clip_ && !isoAudioChannel.isEmpty()
        && LiveForgeMedia::useDecoderClipIsoTimestamps()
        && GST_CLOCK_TIME_IS_VALID(gst_element_get_current_running_time(pipeline_)) && sourceState_ != tr("Clip ended")) {
        auto *decodedAudio = element(clip_, "clip_audio_decoded");
        auto *input = gst_element_get_static_pad(decodedAudio, "sink");
        GstState state, pending;
        gst_element_get_state(clip_, &state, &pending, 0);
        // A paused or video-only clip still needs a clocked picture and silent audio.
        const bool playing = pending == GST_STATE_PLAYING || (state == GST_STATE_PLAYING && pending == GST_STATE_VOID_PENDING);
        directClipIso = playing && gst_pad_is_linked(input);
        gst_object_unref(input);
        gst_object_unref(decodedAudio);
    }
    QString graph;
    if (route >= 0) {
        graph = QStringLiteral("appsrc name=program_video_in format=time is-live=true block=false emit-signals=false "
                               "max-bytes=0 ");
    } else {
        const auto *input = mediaInput(output.source);
        const bool nativeFileIso = input && input->nativeFileVideo;
        graph = directClipIso
            ? QStringLiteral("appsrc name=iso_video_in format=time is-live=true block=false emit-signals=false "
                             "max-bytes=0 max-buffers=8 leaky-type=downstream ! %1 ").arg(LiveForgeMedia::videoCaps(videoRate_))
            : QStringLiteral("intervideosrc name=iso_video_in channel=%1 ! %2 ")
                .arg(isoChannel, nativeFileIso ? LiveForgeMedia::nativeVideoCaps(videoRate_) : LiveForgeMedia::videoCaps(videoRate_));
        if (nativeFileIso) {
            graph += QStringLiteral("! videoscale add-borders=true ! %1 ").arg(LiveForgeMedia::videoCaps(videoRate_, profile.width, profile.height));
        } else if (profile.width != frameWidth || profile.height != frameHeight) {
            graph += QStringLiteral("! videoscale ! video/x-raw,width=%1,height=%2 ")
                         .arg(profile.width).arg(profile.height);
        }
        graph += QStringLiteral("! %1 ").arg(LiveForgeMedia::h264Encoder(videoRate_, profile));
    }
    graph += QStringLiteral("! h264parse name=output_video config-interval=-1 "
                            "! queue max-size-time=1000000000 ! %1 ")
                 .arg(srt ? QStringLiteral("mux.") : QStringLiteral("mux.video"));
    const bool primaryAudio = isoChannel.isEmpty() || !isoAudioChannel.isEmpty();
    if (primaryAudio) {
        if (isoChannel.isEmpty()) {
            // Recording can wait up to eight seconds for the opening video keyframe.
            // Keep its matching 10 ms audio buffers while the encoder starts.
            graph += QStringLiteral(
                "appsrc name=program_audio_in format=time is-live=true block=false emit-signals=false "
                "max-bytes=0 max-buffers=%1 leaky-type=downstream "
            ).arg(paceRtmpAudio ? 128 : sharedAac ? (recording ? 400 : 16) : (recording ? 800 : 32));
        } else if (directClipIso) {
            graph += QStringLiteral("appsrc name=iso_audio_in format=time is-live=true block=false emit-signals=false "
                                    "max-bytes=0 max-buffers=50 leaky-type=downstream ! audioconvert ");
        } else {
            graph += QStringLiteral(
                "interaudiosrc name=iso_audio_in channel=%1 latency-time=20000000 buffer-time=60000000 period-time=10000000 "
                "! audioconvert "
            ).arg(isoAudioChannel);
        }
        if (!sharedAac)
            graph += QStringLiteral("! %1,format=F32LE ").arg(audio);
        if (recording && route < 0 && output.source == clipSource && !directClipIso)
            graph += QStringLiteral("! volume name=clip_iso_audio_mute mute=true ");
        const auto aacMuxPad = srt ? QStringLiteral("mux.") : recording ? QStringLiteral("mux.audio_0") : QStringLiteral("mux.audio");
        if (sharedAac) {
            graph += QStringLiteral("! queue max-size-time=1000000000 ! %1 ").arg(aacMuxPad);
        } else if (pcm) {
            graph += QStringLiteral("! audioconvert ! audio/x-raw,format=S24LE "
                                    "! queue max-size-time=1000000000 ! mux.audio_0 ");
        } else {
            graph += QStringLiteral(
                "! audioconvert ! avenc_aac bitrate=%1 ! aacparse "
                "! queue max-size-time=1000000000 ! %2 "
            ).arg(QString::number(outputAudioBps), aacMuxPad);
        }
    }
    if (recording) {
        QString padMap = QStringLiteral("x-pad-map,video=video_0");
        int track = primaryAudio ? 1 : 0;
        if (primaryAudio)
            padMap += QStringLiteral(",audio_0=audio_0");
        for (int bus = 0; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
            if (!(output.additionalAudioBuses & (1 << bus)))
                continue;
            graph += QStringLiteral("appsrc name=record_audio_bus_%1 format=time is-live=true block=false emit-signals=false "
                                    "max-bytes=0 max-buffers=256 leaky-type=downstream caps=\"%3,format=F32LE\" "
                                    "! audioconvert ! audio/x-raw,format=S24LE ! queue max-size-time=1000000000 ! mux.audio_%2 ")
                         .arg(bus).arg(track).arg(QString::fromLatin1(audio));
            padMap += QStringLiteral(",audio_%1=audio_%1").arg(track++);
        }
        graph += QStringLiteral("splitmuxsink name=mux muxer-factory=matroskamux "
                                "async-finalize=true message-forward=true max-size-time=%1 max-size-bytes=%2")
            .arg(output.segmentTime).arg(output.segmentBytes);
        if (output.additionalAudioBuses)
            graph += QStringLiteral(" muxer-pad-map=\"%1\"").arg(padMap);
    } else if (srt) {
        graph += QStringLiteral("mpegtsmux name=mux alignment=7 "
                                "! srtsink name=destination sync=false async=false");
    } else {
        // Let the live mux wait for encoder jitter and discard frames that arrive behind the other track.
        graph += QStringLiteral("flvmux name=mux streamable=true latency=%1 skip-backwards-streams=true "
                                "! rtmp2sink name=destination timeout=5 sync=%2")
            .arg(paceRtmpAudio ? GST_SECOND : 450 * GST_MSECOND)
            .arg(paceRtmpAudio ? QStringLiteral("false") : QStringLiteral("true"));
    }
    QString error;
    output.pipeline = parse(graph, error);
    if (!output.pipeline) {
        if (stream) {
            stream->url.clear();
            stream->key.clear();
            stream->error = tr("Output unavailable. %1").arg(error);
        }
        if (srt)
            srt->error = tr("The SRT output components could not start.");
        output.state = tr("Error");
        report(tr("Output unavailable. %1").arg(error));
        emit outputError();
        return;
    }
    auto *sink = element(output.pipeline, recording ? "mux" : "destination");
    const auto address = destination.toUtf8();
    const bool configured = !srt || gst_uri_handler_set_uri(GST_URI_HANDLER(sink), address.constData(), nullptr);
    if (srtListener)
        g_object_set(sink, "wait-for-connection", FALSE, nullptr);
    if (!srt)
        g_object_set(sink, "location", address.constData(), nullptr);
    gst_object_unref(sink);
    if (!configured) {
        srtFailed(*srt);
        return;
    }
    if (recording) {
        const int testMessageLoss = qEnvironmentVariableIntValue("LIVEFORGE_TEST_RECORDING_MESSAGE_LOSS");
        if (testMessageLoss == 1 || testMessageLoss == 2) {
            auto *bus = gst_element_get_bus(output.pipeline);
            gst_bus_set_sync_handler(bus, +[](GstBus *, GstMessage *message, gpointer mode) {
                const auto *structure = gst_message_get_structure(message);
                const bool drop = GPOINTER_TO_INT(mode) == 1 ? GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS
                    : (structure && gst_structure_has_name(structure, "splitmuxsink-fragment-closed"));
                if (!drop)
                    return GST_BUS_PASS;
                gst_message_unref(message);
                return GST_BUS_DROP;
            }, GINT_TO_POINTER(testMessageLoss), nullptr);
            gst_object_unref(bus);
        }
        auto *parser = element(output.pipeline, "output_video");
        auto *pad = gst_element_get_static_pad(parser, "src");
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
            +[](GstPad *, GstPadProbeInfo *info, gpointer data) {
                auto &stats = *static_cast<RecordingVideoStats *>(data);
                stats.encodedFrames.fetch_add(1, std::memory_order_relaxed);
                const auto pts = GST_BUFFER_PTS(gst_pad_probe_info_get_buffer(info));
                if (GST_CLOCK_TIME_IS_VALID(pts) && GST_CLOCK_TIME_IS_VALID(stats.lastPts) && pts > stats.lastPts) {
                    const auto interval = gst_util_uint64_scale_round(pts - stats.lastPts, stats.fps, GST_SECOND);
                    if (interval > 1)
                        stats.estimatedMissingFrames.fetch_add(interval - 1, std::memory_order_relaxed);
                }
                if (GST_CLOCK_TIME_IS_VALID(pts))
                    stats.lastPts = pts;
                return GST_PAD_PROBE_OK;
            }, output.videoStats.get(), nullptr);
        gst_object_unref(pad);
        gst_object_unref(parser);
    }
    if (stream && qEnvironmentVariableIsSet("LIVEFORGE_TRACE_PRODUCTION_RTMP")) {
        qInfo() << "RTMP destination" << streamIndex + 1 << "paces audio to video:" << paceRtmpAudio;
        stream->videoStats = std::make_shared<RtmpVideoStats>();
        using StatsRef = std::shared_ptr<RtmpVideoStats>;
        const auto freeStats = +[](gpointer data) { delete static_cast<StatsRef *>(data); };
        auto *mux = element(output.pipeline, "mux");
        auto *input = gst_element_get_static_pad(mux, "video");
        auto *outputPad = gst_element_get_static_pad(mux, "src");
        gst_pad_add_probe(input, GST_PAD_PROBE_TYPE_BUFFER,
            +[](GstPad *, GstPadProbeInfo *, gpointer data) {
                (*static_cast<StatsRef *>(data))->enteredMux.fetch_add(1, std::memory_order_relaxed);
                return GST_PAD_PROBE_OK;
            }, new StatsRef(stream->videoStats), freeStats);
        gst_pad_add_probe(outputPad, GST_PAD_PROBE_TYPE_BUFFER,
            +[](GstPad *, GstPadProbeInfo *info, gpointer data) {
                auto *buffer = gst_pad_probe_info_get_buffer(info);
                // FLV tag header (11 bytes), video codec byte, then AVC packet type.
                // Count AVC data tags and exclude codec headers and end-of-sequence tags.
                std::array<guint8, 13> header{};
                if (gst_buffer_extract(buffer, 0, header.data(), header.size()) == header.size()
                    && header[0] == 9 && (header[11] & 0x0f) == 7 && header[12] == 1)
                    (*static_cast<StatsRef *>(data))->leftMux.fetch_add(1, std::memory_order_relaxed);
                return GST_PAD_PROBE_OK;
            }, new StatsRef(stream->videoStats), freeStats);
        gst_object_unref(input);
        gst_object_unref(outputPad);
        gst_object_unref(mux);
    }
    output.state = tr("Starting");
    GstClockTime isoBase = GST_CLOCK_TIME_NONE;
    if (recording && route < 0) {
        // An ISO samples the latest picture even when the source misses a turn.
        if (!directClipIso) {
            auto *source = element(output.pipeline, "iso_video_in");
            auto *pad = gst_element_get_static_pad(source, "src");
            gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, keepInterVideoTimestampsCurrent,
                              new InterVideoTiming{nullptr, GstClockTime(GST_SECOND) / videoRate_},
                              [](gpointer state) { delete static_cast<InterVideoTiming *>(state); });
            gst_object_unref(pad);
            gst_object_unref(source);
        }
        // ISO timestamps are relative to a fixed base on the engine clock.
        if (auto *clock = gst_element_get_clock(pipeline_)) {
            const auto now = gst_clock_get_time(clock);
            const auto base = gst_element_get_base_time(pipeline_);
            if (now >= base) {
                gst_pipeline_use_clock(GST_PIPELINE(output.pipeline), clock);
                gst_element_set_start_time(output.pipeline, GST_CLOCK_TIME_NONE);
                gst_element_set_base_time(output.pipeline, now);
                output.timelineOrigin = now - base;
                isoBase = now;
            }
            gst_object_unref(clock);
        }
    }
    if (route >= 0) {
        auto *videoIn = element(output.pipeline, "program_video_in");
        auto *audioIn = element(output.pipeline, "program_audio_in");
        auto *videoCaps = gst_caps_from_string(LiveForgeMedia::h264Caps);
        auto *audioCaps = gst_caps_from_string((QString::fromLatin1(audio) + ",format=F32LE").toLatin1().constData());
        gst_app_src_set_caps(GST_APP_SRC(videoIn), videoCaps);
        gst_app_src_set_caps(GST_APP_SRC(audioIn), audioCaps);
        gst_caps_unref(videoCaps);
        gst_caps_unref(audioCaps);
        gst_object_unref(videoIn);
        gst_object_unref(audioIn);
    }
    if (srt) {
        srt->progress.start();
        srt->statsCheck.invalidate();
        srt->transition = std::make_shared<SrtTransition>();
        if (srtListener) {
            auto *listener = element(output.pipeline, "destination");
            const auto destroyRef = +[](gpointer data, GClosure *) { delete static_cast<SrtTransitionRef *>(data); };
            g_signal_connect_data(listener, "caller-added", G_CALLBACK(+[](GstElement *, gint, gpointer, gpointer data) {
                (**static_cast<SrtTransitionRef *>(data)).callers.fetch_add(1, std::memory_order_relaxed);
            }), new SrtTransitionRef(srt->transition), destroyRef, G_CONNECT_DEFAULT);
            g_signal_connect_data(listener, "caller-removed", G_CALLBACK(+[](GstElement *, gint, gpointer, gpointer data) {
                (**static_cast<SrtTransitionRef *>(data)).callers.fetch_sub(1, std::memory_order_relaxed);
            }), new SrtTransitionRef(srt->transition), destroyRef, G_CONNECT_DEFAULT);
            gst_object_unref(listener);
        }
        gst_element_call_async(output.pipeline, +[](GstElement *element, gpointer data) {
            auto &transition = **static_cast<SrtTransitionRef *>(data);
            std::lock_guard lock(transition.mutex);
            if (transition.cancelled)
                return;
            if (gst_element_set_state(element, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
                auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_OPEN_WRITE,
                                                  "SRT sender could not start");
                gst_element_post_message(element, gst_message_new_error(GST_OBJECT(element), error, nullptr));
                g_error_free(error);
            } else {
                transition.started = true;
            }
        }, new SrtTransitionRef(srt->transition), +[](gpointer data) { delete static_cast<SrtTransitionRef *>(data); });
    } else if (gst_element_set_state(output.pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        if (stream) {
            streamFailed(*stream);
            return;
        }
        release(output.pipeline);
        output.state = tr("Error");
        report(tr("The output could not start."));
        emit outputError();
        return;
    }
    if (directClipIso && GST_CLOCK_TIME_IS_VALID(isoBase)) {
        // Use the paced decoder video before the isolated intervideo branch drops queued frames.
        output.isoSourceTracks[0] = std::make_shared<ClipIsoTrack>(
            GST_APP_SRC(element(output.pipeline, "iso_video_in")), isoBase, videoRate_);
        output.isoSourceTracks[1] = std::make_shared<ClipIsoTrack>(
            GST_APP_SRC(element(output.pipeline, "iso_audio_in")), isoBase, 0);
        output.isoSourceProbes[0] = forwardIsoSource(clip_, "clip_sink", output.isoSourceTracks[0]);
        output.isoSourceProbes[1] = forwardIsoSource(clip_, "clip_audio_iso", output.isoSourceTracks[1]);
        output.decoderTimestamps = output.isoSourceProbes[0].second && output.isoSourceProbes[1].second;
    }
    if (recording) {
        output.opening.start();
        if (route >= 0)
            output.timelineOrigin = gst_element_get_current_running_time(pipeline_);
        if (output.additionalAudioBuses) {
            if (!GST_CLOCK_TIME_IS_VALID(output.timelineOrigin)) {
                releaseOutput(output);
                output.state = tr("Error");
                report(tr("The recording could not synchronize its audio tracks with the studio clock."));
                emit outputError();
                return;
            }
            relay_.startRecordingAudio(recordingSlot(output), output.pipeline, output.timelineOrigin, route,
                                       output.additionalAudioBuses, GstClockTime(programAudioDelayMs_) * GST_MSECOND);
        }
    }
    if (route >= 0) {
        const auto now = recording ? output.timelineOrigin : gst_element_get_current_running_time(pipeline_);
        if (recording || stream || srt)
            output.programVideoCounts = std::make_shared<ProgramRelay::VideoCounts>();
        const auto audioDelay = GstClockTime(programAudioDelayMs_) * GST_MSECOND;
        const int internalRoute = srt ? internalRouteIndex(srt->videoSource) : -1;
        const auto picture = internalRoute >= 0 ? internalRoutes_[internalRoute].source
            : srt ? srt->videoSource : QStringLiteral("program");
        const int routedVideo = picture == "program" ? -1
            : internalRoute >= 0 ? LiveForgeMedia::srtDestinationCount + internalRoute : srtSlot;
        if (!relay_.start(route, output.pipeline, GST_CLOCK_TIME_IS_VALID(now) ? now : 0,
                          output.audioBus, output.recordingProfile, !srtListener, audioDelay, sharedAac,
                          paceRtmpAudio, output.programVideoCounts, routedVideo)) {
            releaseOutput(output);
            if (stream) {
                stream->url.clear();
                stream->key.clear();
                stream->error = tr("The Program encoder could not start.");
            }
            if (srt)
                srt->error = tr("The Program encoder could not start.");
            output.state = tr("Error");
            report(tr("The Program encoder could not start."));
            emit outputError();
            return;
        }
        if (routedVideo >= 0) {
            if (!acquireRoutedVideoTap(routedVideo, picture, srt->videoSlot)) {
                srtFailed(*srt, tr("The selected SRT video source could not start."));
                return;
            }
            srt->videoTap = routedVideo;
        }
    }
    if (stream) {
        stream->progress.start();
        stream->statsCheck.invalidate();
        stream->stable.invalidate();
        stream->bytes = 0;
    }
    if (!stream || stream->retryCount == 0)
        report({});
    else
        emit statusChanged();
}

int Studio::programRoute(const Output &output) const
{
    if (&output == &record_)
        return 0;
    if (&output == &backupRecord_)
        return 1;
    const int srtSlot = srtIndex(output);
    if (srtSlot >= 0)
        return 2 + srtSlot;
    const int streamIndex = rtmpIndex(output);
    return streamIndex >= 0 ? 2 + LiveForgeMedia::srtDestinationCount + streamIndex : -1;
}

int Studio::recordingSlot(const Output &output) const
{
    if (&output == &record_)
        return 0;
    if (&output == &backupRecord_)
        return 1;
    const auto slot = std::find_if(isolated_.cbegin(), isolated_.cend(), [&](const auto &candidate) {
        return &candidate == &output;
    });
    return slot == isolated_.cend() ? -1 : 2 + int(slot - isolated_.cbegin());
}

int Studio::rtmpIndex(const Output &output) const
{
    const auto stream = std::find_if(streams_.cbegin(), streams_.cend(), [&](const auto &candidate) {
        return &candidate.output == &output;
    });
    return stream == streams_.cend() ? -1 : int(stream - streams_.cbegin());
}

int Studio::srtIndex(const Output &output) const
{
    const auto destination = std::find_if(srtDestinations_.cbegin(), srtDestinations_.cend(), [&](const auto &candidate) {
        return &candidate.output == &output;
    });
    return destination == srtDestinations_.cend() ? -1 : int(destination - srtDestinations_.cbegin());
}

void Studio::releaseOutput(Output &output)
{
    output.opening.invalidate();
    if (output.additionalAudioBuses)
        relay_.stopRecordingAudio(recordingSlot(output), false);
    disconnectIsoSource(output.isoSourceProbes);
    if (output.isoSourceTracks[0])
        output.isoHeldFrames = output.isoSourceTracks[0]->heldFrames();
    output.isoSourceTracks = {};
    const int srtSlot = srtIndex(output);
    auto *srt = srtSlot >= 0 ? &srtDestinations_[srtSlot] : nullptr;
    const bool publishedRoute = srt && output.pipeline && internalRouteIndex(srt->videoSource) >= 0;
    if (srt && srt->videoTap >= 0)
        releaseRoutedVideoTap(std::exchange(srt->videoTap, -1));
    const auto route = programRoute(output);
    if (route >= 0)
        relay_.stop(route, false);
    if (srt && srt->transition) {
        srt->retiring = std::exchange(srt->transition, {});
        srt->retiring->cancelled = true;
        auto *pipeline = std::exchange(output.pipeline, nullptr);
        gst_element_call_async(pipeline, +[](GstElement *element, gpointer data) {
            auto &transition = **static_cast<SrtTransitionRef *>(data);
            std::lock_guard lock(transition.mutex);
            gst_element_set_state(element, GST_STATE_NULL);
            transition.closed = true;
        }, new SrtTransitionRef(srt->retiring),
           +[](gpointer data) { delete static_cast<SrtTransitionRef *>(data); });
        gst_object_unref(pipeline);
    } else if (rtmpIndex(output) >= 0) {
        if (auto *pipeline = std::exchange(output.pipeline, nullptr)) {
            // Socket shutdown can wait for the network timeout. Keep it off the control thread.
            gst_element_call_async(pipeline, +[](GstElement *element, gpointer) {
                gst_element_set_state(element, GST_STATE_NULL);
            }, nullptr, nullptr);
            gst_object_unref(pipeline);
        }
    } else {
        release(output.pipeline);
    }
    if (publishedRoute)
        emit internalRoutesChanged();
}

void Studio::stopOutput(Output &output)
{
    if (!output.pipeline || output.closing.isValid())
        return;
    output.opening.invalidate();
    output.closing.start();
    output.state = tr("Finalizing");
    if (pipeline_ && GST_CLOCK_TIME_IS_VALID(output.timelineOrigin)) {
        const auto now = gst_element_get_current_running_time(pipeline_);
        if (GST_CLOCK_TIME_IS_VALID(now) && now >= output.timelineOrigin)
            output.timelineStop = now - output.timelineOrigin;
    }
    const auto route = programRoute(output);
    if (output.additionalAudioBuses)
        relay_.stopRecordingAudio(recordingSlot(output), true);
    if (route >= 0) {
        relay_.stop(route, true);
    } else {
        if (output.isoSourceProbes.front().first) {
            disconnectIsoSource(output.isoSourceProbes);
            if (GST_CLOCK_TIME_IS_VALID(output.timelineStop)) {
                for (const auto &track : output.isoSourceTracks)
                    track->updateHold(output.timelineStop, true);
            }
            for (const auto *name : {"iso_video_in", "iso_audio_in"}) {
                auto *source = element(output.pipeline, name);
                gst_app_src_end_of_stream(GST_APP_SRC(source));
                gst_object_unref(source);
            }
        } else {
            gst_element_call_async(output.pipeline, +[](GstElement *pipeline, gpointer) {
                gst_element_send_event(pipeline, gst_event_new_eos());
            }, nullptr, nullptr);
        }
    }
    emit statusChanged();
}

void Studio::stopRecording()
{
    stopOutput(record_);
}

void Studio::stopBackupRecording()
{
    stopOutput(backupRecord_);
}

void Studio::stopIso(int source)
{
    for (auto &output : isolated_) {
        if (source < 0 || output.source == source)
            stopOutput(output);
    }
}

void Studio::stopStreaming()
{
    stopRtmpDestination(0);
}

void Studio::stopRtmpDestination(int index)
{
    if (index < 0 || index >= int(streams_.size()))
        return;
    auto &stream = streams_[index];
    if (stream.url.isEmpty() && !stream.output.pipeline)
        return;
    stream.url.clear();
    stream.retry.stop();
    stream.retryCount = 0;
    releaseOutput(stream.output);
    stream.kbps = 0;
    stream.key.clear();
    stream.output.state = tr("Idle");
    emit statusChanged();
}

void Studio::stopSrt()
{
    stopSrtDestination(0);
}

void Studio::stopSrtDestination(int index)
{
    if (index < 0 || index >= int(srtDestinations_.size()))
        return;
    auto &destination = srtDestinations_[index];
    if (!destination.output.pipeline)
        return;
    releaseOutput(destination.output);
    destination.output.state = tr("Stopping");
    destination.kbps = 0;
    destination.callers = 0;
    emit statusChanged();
}

void Studio::srtFailed(SrtDestination &destination, const QString &reason)
{
    releaseOutput(destination.output);
    destination.output.state = tr("Error");
    destination.kbps = 0;
    destination.callers = 0;
    destination.error = reason.isEmpty()
        ? tr("SRT stopped sending. Check the receiver, destination and connection settings.") : reason;
    report(destination.error);
    emit outputError();
}

void Studio::pollSrt(SrtDestination &destination)
{
    auto &output = destination.output;
    if (destination.retiring && destination.retiring->closed) {
        destination.retiring.reset();
        if (output.state == tr("Stopping"))
            output.state = tr("Idle");
        emit statusChanged();
    }
    if (!output.pipeline)
        return;
    while (auto *item = message(output.pipeline)) {
        const auto type = GST_MESSAGE_TYPE(item);
        gst_message_unref(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            srtFailed(destination);
            return;
        }
    }
    if (destination.statsCheck.isValid() && !destination.statsCheck.hasExpired(250))
        return;
    destination.statsCheck.start();
    auto &transition = *destination.transition;
    if (!transition.started) {
        if (destination.progress.hasExpired(8000))
            srtFailed(destination);
        return;
    }
    quint64 sent = 0;
    if (!transition.statsPending.load(std::memory_order_acquire)) {
        // The SRT stats getter takes the transport's socket lock. Consume the previous
        // sample before queuing the only outstanding read on a backend thread.
        const auto measuredAt = transition.statsMeasuredAt;
        if (measuredAt >= 0 && measuredAt != destination.statsMeasuredAt) {
            const auto bytes = transition.statsBytes;
            sent = bytes >= destination.transportBytes ? bytes - destination.transportBytes : bytes;
            destination.transportBytes = bytes;
            destination.bytes += sent;
            const auto elapsed = measuredAt - destination.statsMeasuredAt;
            if (destination.statsMeasuredAt >= 0 && elapsed > 0)
                destination.kbps = sent * 8.0 / elapsed;
            destination.statsMeasuredAt = measuredAt;
        }
        transition.statsPending.store(true, std::memory_order_relaxed);
        auto *sink = element(output.pipeline, "destination");
        gst_element_call_async(sink, +[](GstElement *element, gpointer data) {
            auto &transition = **static_cast<SrtTransitionRef *>(data);
            if (!transition.cancelled) {
                GstStructure *stats = nullptr;
                g_object_get(element, "stats", &stats, nullptr);
                if (stats) {
                    guint64 bytes = 0;
                    if (gst_structure_get_uint64(stats, "bytes-sent-total", &bytes)) {
                        QElapsedTimer clock;
                        clock.start();
                        transition.statsBytes = bytes;
                        transition.statsMeasuredAt = clock.msecsSinceReference();
                    }
                    gst_structure_free(stats);
                }
            }
            transition.statsPending.store(false, std::memory_order_release);
        }, new SrtTransitionRef(destination.transition), +[](gpointer data) { delete static_cast<SrtTransitionRef *>(data); });
        gst_object_unref(sink);
    }
    if (destination.mode == "listener") {
        destination.callers = std::max(0, transition.callers.load(std::memory_order_relaxed));
        relay_.setReceiverReady(programRoute(output), destination.callers > 0);
        output.state = destination.callers > 0 ? tr("Sending") : tr("Waiting");
        if (!destination.callers)
            destination.kbps = 0;
    } else if (sent > 0) {
        destination.progress.start();
        output.state = tr("Sending");
    } else if (destination.progress.hasExpired(8000)) {
        srtFailed(destination);
        return;
    }
    emit statusChanged();
}

void Studio::streamFailed(RtmpDestination &stream)
{
    releaseOutput(stream.output);
    stream.kbps = 0;
    if (stream.error.isEmpty())
        stream.error = tr("The server connection could not start. Check the server address, stream key and internet connection.");
    if (stream.reconnect && !stream.url.isEmpty() && stream.retryCount < maxStreamRetries) {
        const int delay = 1000 << stream.retryCount;
        ++stream.retryCount;
        stream.output.state = tr("Reconnecting");
        stream.retry.start(delay + QRandomGenerator::global()->bounded(delay / 5));
        emit statusChanged();
        return;
    }
    stream.url.clear();
    stream.key.clear();
    stream.output.state = tr("Error");
    report(stream.error);
    emit outputError();
}

void Studio::pollStream(RtmpDestination &stream)
{
    if (!stream.output.pipeline)
        return;
    while (auto *item = message(stream.output.pipeline)) {
        const auto type = GST_MESSAGE_TYPE(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            QString reason = type == GST_MESSAGE_ERROR ? diagnostic(item) : tr("The server closed the connection.");
            // Never expose a publish key in a notice, UI diagnostic or copied error.
            reason.replace(stream.url, QStringLiteral("[destination]"));
            const QUrl target(stream.url);
            for (const auto &secret : {stream.key, target.path(), target.fileName(), target.query(), target.password()}) {
                if (!secret.isEmpty()) {
                    reason.replace(secret, QStringLiteral("[hidden]"));
                    reason.replace(QString::fromLatin1(QUrl::toPercentEncoding(secret)), QStringLiteral("[hidden]"));
                }
            }
            stream.error = reason;
            gst_message_unref(item);
            streamFailed(stream);
            return;
        }
        gst_message_unref(item);
    }
    if (stream.statsCheck.isValid() && !stream.statsCheck.hasExpired(250))
        return;
    const auto elapsed = stream.statsCheck.isValid() ? stream.statsCheck.elapsed() : 250;
    stream.statsCheck.start();
    auto *destination = element(stream.output.pipeline, "destination");
    GstStructure *stats = nullptr;
    guint64 bytes = 0;
    g_object_get(destination, "stats", &stats, nullptr);
    if (stats) {
        gst_structure_get_uint64(stats, "out-bytes-total", &bytes);
        gst_structure_free(stats);
    }
    guint64 rendered = 0;
    if (auto *sinkStats = gst_base_sink_get_stats(GST_BASE_SINK(destination))) {
        gst_structure_get_uint64(sinkStats, "rendered", &rendered);
        gst_structure_free(sinkStats);
    }
    gst_object_unref(destination);
    if (bytes > stream.bytes) {
        stream.kbps = double(bytes - stream.bytes) * 8.0 / std::max<qint64>(1, elapsed);
        stream.bytes = bytes;
        stream.progress.start();
        if (stream.output.state == tr("Starting") && rendered > 0) {
            stream.output.state = tr("Sending");
            stream.stable.start();
            stream.error.clear();
        }
        emit statusChanged();
    } else if (stream.progress.hasExpired(8000)) {
        stream.error = tr("No data was sent for 8 seconds. The server may be unreachable or may have rejected the stream key. Check the receiver and network.");
        streamFailed(stream);
        return;
    }
    if (stream.retryCount > 0 && stream.stable.isValid() && stream.stable.hasExpired(15000)) {
        stream.retryCount = 0;
        emit statusChanged();
    }
}

void Studio::pollRecording(Output &output)
{
    while (output.pipeline) {
        auto *item = message(output.pipeline);
        if (!item)
            break;
        switch (GST_MESSAGE_TYPE(item)) {
        case GST_MESSAGE_ERROR: {
            const auto name = &output == &record_ ? tr("Recorder A")
                : (&output == &backupRecord_ ? tr("Recorder B") : tr("ISO"));
            const auto error = diagnostic(item);
            releaseOutput(output);
            output.closing.invalidate();
            output.state = tr("Error");
            writeRecordingTimeline(output, QStringLiteral("error"));
            report(tr("%1 could not continue. %2").arg(name, error));
            emit outputError();
            break;
        }
        case GST_MESSAGE_EOS:
            output.recordingEos = true;
            break;
        case GST_MESSAGE_ELEMENT: {
            const auto *structure = gst_message_get_structure(item);
            if (structure && gst_structure_has_name(structure, "splitmuxsink-fragment-opened")) {
                updateRecordingSegment(output, structure, true);
                if (output.state == tr("Starting")) {
                    output.opening.invalidate();
                    output.state = tr("Recording");
                    emit statusChanged();
                }
            } else if (structure && gst_structure_has_name(structure, "splitmuxsink-fragment-closed")) {
                updateRecordingSegment(output, structure, false);
            } else if (structure && gst_structure_has_name(structure, "GstBinForwarded")
                       && g_strcmp0(GST_OBJECT_NAME(GST_MESSAGE_SRC(item)), "mux") == 0) {
                // splitmuxsink consumes rollover EOS messages before forwarding
                // the final filesink EOS. Older async sinks can still be closing.
                const auto *wrapped = gst_structure_get_value(structure, "message");
                if (wrapped && G_VALUE_HOLDS(wrapped, GST_TYPE_MESSAGE)) {
                    const auto *forwarded = static_cast<const GstMessage *>(g_value_get_boxed(wrapped));
                    if (forwarded && GST_MESSAGE_TYPE(forwarded) == GST_MESSAGE_EOS)
                        output.recordingEos = true;
                }
            }
            break;
        }
        default:
            break;
        }
        gst_message_unref(item);
    }
    if (output.pipeline && output.recordingEos
        && std::all_of(output.timelineSegments.cbegin(), output.timelineSegments.cend(), [](const auto &entry) {
            const auto segment = entry.toObject();
            return segment.contains("start_ns") && segment.contains("end_ns") && segment.value("bytes").toInteger(0) > 0;
        })) {
        releaseOutput(output);
        output.closing.invalidate();
        output.state = tr("Idle");
        writeRecordingTimeline(output, QStringLiteral("closed"));
        emit statusChanged();
    }
    if (output.opening.isValid() && output.opening.hasExpired(8000)) {
        releaseOutput(output);
        output.state = tr("Error");
        writeRecordingTimeline(output, QStringLiteral("error"));
        report(tr("The recorder did not receive its input tracks in time."));
        emit outputError();
    }
    if (output.closing.isValid() && output.closing.hasExpired(8000)) {
        releaseOutput(output);
        output.closing.invalidate();
        output.state = tr("Error");
        writeRecordingTimeline(output, QStringLiteral("error"));
        report(tr("Recording finalization timed out. Check the last segment."));
        emit outputError();
    }
}

void Studio::updateRecordingSegment(Output &output, const GstStructure *message, bool opened)
{
    const auto *location = gst_structure_get_string(message, "location");
    guint64 runningTime = GST_CLOCK_TIME_NONE;
    if (!location || !gst_structure_get_uint64(message, "running-time", &runningTime)
        || !GST_CLOCK_TIME_IS_VALID(runningTime))
        return;
    const QFileInfo file(QString::fromUtf8(location));
    const auto filename = file.fileName();
    if (!opened && filename.endsWith(QLatin1String("-00000.mkv")) && runningTime > 500 * GST_MSECOND
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_RECORDING_STALE_CLOSE") == 1)
        runningTime -= 500 * GST_MSECOND;
    auto &segments = output.timelineSegments;
    qsizetype index = 0;
    while (index < segments.size() && segments.at(index).toObject().value("file").toString() != filename)
        ++index;
    auto segment = index < segments.size() ? segments.at(index).toObject() : QJsonObject{{"file", filename}};
    segment.insert(opened ? "start_ns" : "end_ns", qint64(runningTime));
    const auto startNs = segment.value("start_ns").toInteger(-1);
    if (startNs >= 0 && segment.value("end_ns").toInteger(-1) == startNs) {
        // A one-frame fragment has the same opening and closing PTS. Its
        // presentation interval still lasts for the duration of that frame.
        guint64 duration = GST_CLOCK_TIME_NONE;
        if (!gst_structure_get_uint64(message, "fragment-duration", &duration)
            || !GST_CLOCK_TIME_IS_VALID(duration) || duration == 0)
            duration = gst_util_uint64_scale_round(1, GST_SECOND, videoRate_);
        segment.insert("end_ns", startNs + qint64(duration));
    }
    if (opened && GST_CLOCK_TIME_IS_VALID(output.timelineOrigin)) {
        const auto epoch = QDateTime::fromString(recordingClockUtc_, Qt::ISODateWithMs);
        const auto start = epoch.addMSecs(qint64(output.timelineOrigin / GST_MSECOND + runningTime / GST_MSECOND));
        segment.insert("start_utc", start.toString(Qt::ISODateWithMs));
        segment.insert("utc_offset_seconds", start.toLocalTime().offsetFromUtc());
    } else if (!opened && file.isFile()) {
        segment.insert("bytes", file.size());
    }
    if (index == segments.size())
        segments.append(segment);
    else
        segments.replace(index, segment);
    writeRecordingTimeline(output, QStringLiteral("recording"));
}

void Studio::writeRecordingTimeline(Output &output, const QString &state)
{
    if (output.timelineSegments.isEmpty() || !GST_CLOCK_TIME_IS_VALID(output.timelineOrigin))
        return;
    auto segments = output.timelineSegments;
    const auto missingFrames = output.videoStats->estimatedMissingFrames.load(std::memory_order_relaxed);
    if (state == QStringLiteral("closed")) {
        // Older splitmuxsink versions can snapshot the close timestamp before
        // a queued GOP finishes. Use the next file's opening PTS as the
        // rollover boundary. Video gaps are counted separately from boundaries.
        for (qsizetype index = 0; index + 1 < segments.size(); ++index) {
            auto segment = segments.at(index).toObject();
            const auto nextStart = segments.at(index + 1).toObject().value("start_ns").toInteger(-1);
            const auto start = segment.value("start_ns").toInteger(-1);
            const auto end = segment.value("end_ns").toInteger(-1);
            if (start >= 0 && end >= 0 && nextStart > std::max(start, end)) {
                segment.insert("end_ns", nextStart);
                segments.replace(index, segment);
            }
        }
    }
    const auto audioRoute = output.source >= 0
        ? (output.sourceAudio ? QStringLiteral("source") : QStringLiteral("none"))
        : (output.audioBus > 0 ? QStringLiteral("aux%1").arg(output.audioBus) : QStringLiteral("program"));
    const auto &profile = ::recordingProfiles[output.recordingProfile];
    QJsonObject videoInfo{
        {"width", profile.width}, {"height", profile.height}, {"fps", videoRate_},
        {"kbps", profile.videoKbps},
        {"encoder", output.source >= 0 ? QStringLiteral("source") : QStringLiteral("shared_program")},
        {"encoded_frames", qint64(output.videoStats->encodedFrames.load(std::memory_order_relaxed))},
        {"estimated_missing_frames", qint64(missingFrames)},
    };
    if (profile.mezzanine)
        videoInfo.insert("intra_only", true);
    if (output.decoderTimestamps)
        videoInfo.insert("hold_frames_submitted", qint64(output.isoSourceTracks[0]
            ? output.isoSourceTracks[0]->heldFrames() : output.isoHeldFrames));
    if (const auto &counts = output.programVideoCounts) {
        videoInfo.insert("program_raw_at_tap", qint64(counts->rawAtTap.load(std::memory_order_relaxed)));
        videoInfo.insert("program_encoder_input_accepted", qint64(counts->acceptedByEncoderInput.load(std::memory_order_relaxed)));
        videoInfo.insert("program_encoded_at_tap", qint64(counts->encodedAtTap.load(std::memory_order_relaxed)));
        videoInfo.insert("program_output_input_accepted", qint64(counts->acceptedByOutputInput.load(std::memory_order_relaxed)));
    }
    const QJsonObject limits{{"time_ns", qint64(output.segmentTime)}, {"bytes", qint64(output.segmentBytes)}};
    QJsonObject metadata{{"version", 1}, {"clock_id", recordingClockId_},
                         {"clock_utc", recordingClockUtc_}, {"offset_ns", qint64(output.timelineOrigin)},
                         {"source", output.timelineSource}, {"source_slot", output.source}, {"audio", audioRoute},
                         {"audio_tracks", output.timelineAudioTracks}, {"state", state}, {"video", videoInfo},
                         {"segment_limits", limits}, {"segments", segments}};
    if (output.decoderTimestamps)
        metadata.insert("timestamp_source", QStringLiteral("decoder"));
    const auto lastSegment = segments.last().toObject();
    if (GST_CLOCK_TIME_IS_VALID(output.timelineStop)) {
        metadata.insert("requested_stop_ns", qint64(output.timelineStop));
        const auto videoEnd = lastSegment.value("end_ns").toInteger(-1);
        if (state == QStringLiteral("closed") && videoEnd >= 0)
            metadata.insert("video_tail_gap_ns", std::max(qint64(0), qint64(output.timelineStop) - videoEnd));
    }
    if (!writeProjectFile(output.timelinePath, QJsonDocument(metadata).toJson()) && !output.timelineWarning) {
        output.timelineWarning = true;
        report(tr("The recording timeline could not be saved. Check the destination folder."));
    }
}

void Studio::pollIsolatedRecordings()
{
    for (auto &output : isolated_) {
        if (output.pipeline && output.decoderTimestamps && !output.closing.isValid() && pipeline_) {
            const auto now = gst_element_get_current_running_time(pipeline_);
            if (GST_CLOCK_TIME_IS_VALID(now) && now >= output.timelineOrigin) {
                for (const auto &track : output.isoSourceTracks)
                    track->updateHold(now - output.timelineOrigin);
            }
        } else if (output.pipeline && output.source == clipSource && output.sourceAudio && !output.decoderTimestamps) {
            const bool muted = sourceState_ != tr("Clip playing");
            if (muted != output.clipIsoAudioMuted) {
                if (auto *gate = element(output.pipeline, "clip_iso_audio_mute")) {
                    g_object_set(gate, "mute", muted, nullptr);
                    gst_object_unref(gate);
                }
                output.clipIsoAudioMuted = muted;
            }
        }
        pollRecording(output);
    }
}

void Studio::setClipIsoHold(bool hold)
{
    if (!pipeline_)
        return;
    const auto now = gst_element_get_current_running_time(pipeline_);
    if (!GST_CLOCK_TIME_IS_VALID(now))
        return;
    for (auto &output : isolated_) {
        if (output.pipeline && output.decoderTimestamps && !output.closing.isValid() && now >= output.timelineOrigin) {
            for (const auto &track : output.isoSourceTracks)
                track->setHold(hold, now - output.timelineOrigin);
        }
    }
}

void Studio::pollCamera(int slot)
{
    auto &camera = camera_[slot];
    if (!camera.pipeline)
        return;
    while (auto *item = message(camera.pipeline)) {
        const auto type = GST_MESSAGE_TYPE(item);
        const auto error = type == GST_MESSAGE_ERROR ? diagnostic(item) : QString{};
        gst_message_unref(item);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            release(camera.pipeline);
            updateCameraAudio(slot);
            camera.opening.invalidate();
            lastCameraScan_.start();
            camera.issue = error.isEmpty() ? tr("The camera disconnected.") : error;
            report(camera.issue);
            emit cameraInputsChanged();
            return;
        }
    }
    const auto frames = cameraFrames(slot);
    if (frames != camera.observedFrames) {
        camera.observedFrames = frames;
        camera.sinceFrame.start();
        if (camera.opening.isValid()) {
            camera.opening.invalidate();
            if (!camera.issue.isEmpty() && notice_ == camera.issue)
                report({});
            camera.issue.clear();
            emit cameraInputsChanged();
        }
    } else if ((camera.opening.isValid() && camera.opening.hasExpired(7000))
               || (camera.sinceFrame.isValid() && camera.sinceFrame.hasExpired(3000))) {
        release(camera.pipeline);
        updateCameraAudio(slot);
        camera.opening.invalidate();
        camera.sinceFrame.invalidate();
        lastCameraScan_.start();
        camera.issue = tr("Video was lost from camera %1.").arg(camera.name);
        report(camera.issue);
        emit cameraInputsChanged();
    }
}

void Studio::setLoudnessTarget(int value)
{
    if (value < -36 || value > -8 || value == loudnessTarget_)
        return;
    loudnessTarget_ = value;
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge"));
    settings.setValue("audio/loudnessTarget", value);
    emit loudnessTargetsChanged();
}

void Studio::setTruePeakTarget(int value)
{
    if (value < -12 || value > 0 || value == truePeakTarget_)
        return;
    truePeakTarget_ = value;
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("LiveForge"), QStringLiteral("LiveForge"));
    settings.setValue("audio/truePeakTarget", value);
    emit loudnessTargetsChanged();
}

void Studio::resetProgramLoudness()
{
    relay_.resetLoudness();
    emit meterChanged();
}

void Studio::updateLevel(GstMessage *message, const GstStructure *data)
{
    const auto *peaks = gst_structure_get_value(data, "peak");
    if (!peaks || !G_VALUE_HOLDS(peaks, G_TYPE_BOXED))
        return;
    const auto *values = static_cast<GValueArray *>(g_value_get_boxed(peaks));
    if (!values || values->n_values == 0)
        return;
    double db = g_value_get_double(&values->values[0]);
    for (guint index = 1; index < values->n_values; ++index)
        db = std::max(db, g_value_get_double(&values->values[index]));
    const auto level = std::clamp((db + 60.0) / 60.0, 0.0, 1.0);
    auto *source = GST_MESSAGE_SRC(message);
    const auto *name = GST_OBJECT_NAME(source);
    if (g_strcmp0(name, "listen_level") == 0) {
        monitorPeak_ = level;
        emit monitorLevelChanged();
        return;
    }
    if (g_strcmp0(name, "master_meter") == 0) {
        peak_ = level;
    } else if (g_strcmp0(name, "clip_meter") == 0) {
        clipAudio_.peak = level;
    } else if (g_strcmp0(name, "mic_meter") == 0) {
        microphoneAudio_.peak = level;
    } else if (g_strcmp0(name, "camera_audio_meter_0") == 0) {
        camera_[0].audio.peak = level;
    } else if (g_strcmp0(name, "camera_audio_meter_1") == 0) {
        camera_[1].audio.peak = level;
    } else {
        const auto found = std::find_if(mediaInputs_.begin(), mediaInputs_.end(), [source](const auto &input) {
            return input->audioMeter && GST_OBJECT(input->audioMeter) == source;
        });
        if (found == mediaInputs_.end())
            return;
        (*found)->audio.peak = level;
    }
    emit meterChanged();
}

void Studio::pollClip()
{
    if (playlistCueClock_.isValid()) {
        pollPlaylistCue();
        return;
    }
    while (clip_) {
        auto *item = message(clip_);
        if (!item)
            break;
        if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_ERROR) {
            const auto why = diagnostic(item);
            if (playlistRunning_) {
                gst_message_unref(item);
                finishPlaylistClip(false);
                return;
            }
            setClipIsoHold(true);
            release(clip_);
            sourceState_ = tr("Clip error");
            if (program_ == clipSource && !transitioning()) {
                fadeTarget_ = blackSource;
                finishTake();
            }
            report(why);
        } else if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_ASYNC_DONE
                   && GST_MESSAGE_SRC(item) == GST_OBJECT(clip_) && pendingPlaylistSeek_) {
            const auto range = *std::exchange(pendingPlaylistSeek_, std::nullopt);
            if (!seekClip(clip_, range, playlistSeekSequence_)
                || gst_element_set_state(clip_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
                gst_message_unref(item);
                finishPlaylistClip(false);
                return;
            }
        } else if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_APPLICATION) {
            const auto *data = gst_message_get_structure(item);
            if (gst_structure_has_name(data, "liveforge-clip-ended")) {
                if (playlistRunning_) {
                    const bool completed = !playlistStarting_.isValid();
                    gst_message_unref(item);
                    finishPlaylistClip(completed);
                    if (completed)
                        emit onAirClipEnded(clipSource);
                    return;
                }
                sourceState_ = tr("Clip ended");
                if (clipLoop_ && !clipStopped_)
                    restartInput(clipSource);
                else
                    setClipIsoHold(true);
                if (sourceOnAir(clipSource, false))
                    emit onAirClipEnded(clipSource);
                emit statusChanged();
            } else if (playlistRunning_ && gst_structure_has_name(data, "liveforge-clip-frame")) {
                if (!checkpointPlaylistTake()) {
                    gst_message_unref(item);
                    endPlaylist(blackSource, false);
                    return;
                }
                playlistStarting_.invalidate();
                takePlaylistSource(clipSource);
                readPlayingDuration(clip_, playlist_.at(playlistIndex_));
                emit playlistChanged();
            }
        } else if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_EOS) {
            sourceState_ = tr("Clip ended");
            if (clipLoop_ && !clipStopped_ && !playlistRunning_)
                restartInput(clipSource);
            else
                setClipIsoHold(true);
            emit statusChanged();
        } else if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_STATE_CHANGED
                   && GST_MESSAGE_SRC(item) == GST_OBJECT(clip_)) {
            GstState current = GST_STATE_NULL;
            GstState pending = GST_STATE_VOID_PENDING;
            gst_message_parse_state_changed(item, nullptr, &current, &pending);
            if (pending == GST_STATE_VOID_PENDING && current >= GST_STATE_PAUSED) {
                sourceState_ = current == GST_STATE_PLAYING ? tr("Clip playing") : tr("Clip paused");
                emit statusChanged();
            }
        }
        gst_message_unref(item);
    }
    if (!clip_ || !playlistRunning_ || playlistStarting_.isValid())
        return;
    const auto *pictureTime = static_cast<const std::atomic<GstClockTime> *>(
        g_object_get_data(G_OBJECT(clip_), clipPictureTimeKey));
    const auto last = pictureTime->load(std::memory_order_relaxed);
    if (GST_CLOCK_TIME_IS_VALID(last) && gst_util_get_timestamp() - last >= playlistPictureTimeout) {
        qWarning().noquote() << "Playlist clip stopped delivering video:" << QFileInfo(playlist_[playlistIndex_].path).fileName();
        finishPlaylistClip(false);
    }
}

bool Studio::interruptPlaylistPictureForTest()
{
    if (!playlistRunning_ || !clip_ || playlistStarting_.isValid() || playlistCueClock_.isValid())
        return false;
    auto *output = element(clip_, "clip_video_output");
    auto *pad = gst_element_get_static_pad(output, "sink");
    gst_pad_add_probe(pad, GstPadProbeType(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM),
        +[](GstPad *, GstPadProbeInfo *info, gpointer) {
        if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER)
            return GST_PAD_PROBE_DROP;
        return GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_EOS ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
    }, nullptr, nullptr);
    gst_object_unref(pad);
    gst_object_unref(output);
    return true;
}

static QImage readVideoFrame(GstSample *sample)
{
    if (!sample)
        return {};
    QImage picture;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (gst_video_info_from_caps(&info, gst_sample_get_caps(sample))
        && gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ)) {
        const QImage image(static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)),
                           GST_VIDEO_FRAME_WIDTH(&frame), GST_VIDEO_FRAME_HEIGHT(&frame),
                           GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0), QImage::Format_RGB32);
        picture = image.copy();
        gst_video_frame_unmap(&frame);
    }
    gst_sample_unref(sample);
    return picture;
}

GstElement *Studio::thumbnailGate(int slot) const
{
    const auto *input = mediaInput(slot);
    auto *bin = input ? input->bin : pipeline_;
    const auto name = QByteArray("thumbnail_gate_") + QByteArray::number(slot);
    return bin ? element(bin, name.constData()) : nullptr;
}

bool Studio::thumbnailRunning(int slot) const
{
    auto *gate = thumbnailGate(slot);
    if (!gate)
        return false;
    gboolean closed = TRUE;
    g_object_get(gate, "drop", &closed, nullptr);
    gst_object_unref(gate);
    return !closed;
}

QImage Studio::inputThumbnail(int slot)
{
    if (!pipeline_ || slot < 0)
        return {};
    const auto *media = mediaInput(slot);
    auto *bin = media ? media->bin : pipeline_;
    if (!bin)
        return {};
    const auto suffix = QByteArray::number(slot);
    auto *sink = element(bin, ("thumbnail_" + suffix).constData());
    if (!sink)
        return {};
    if (auto *gate = thumbnailGate(slot)) {
        gboolean closed = FALSE;
        g_object_get(gate, "drop", &closed, nullptr);
        if (closed)
            g_object_set(gate, "drop", FALSE, nullptr);
        gst_object_unref(gate);
        thumbnailRequests_.insert(slot, QDeadlineTimer(1500));
    }
    auto picture = readVideoFrame(gst_base_sink_get_last_sample(GST_BASE_SINK(sink)));
    gst_object_unref(sink);
    return picture;
}

void Studio::closeIdleThumbnails()
{
    for (auto request = thumbnailRequests_.begin(); request != thumbnailRequests_.end();) {
        if (!request.value().hasExpired()) {
            ++request;
            continue;
        }
        if (auto *gate = thumbnailGate(request.key())) {
            g_object_set(gate, "drop", TRUE, nullptr);
            gst_object_unref(gate);
        }
        request = thumbnailRequests_.erase(request);
    }
}

void Studio::pullFrame(const char *name, bool program, bool fullResolution)
{
    auto *sink = element(pipeline_, name);
    const auto picture = readVideoFrame(gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 0));
    gst_object_unref(sink);
    if (picture.isNull())
        return;
    if (fullResolution) {
        if (program) emit programDisplayFrame(picture);
        else emit previewDisplayFrame(picture);
    }
    else
        emit monitorFrame(program, picture);
}

void Studio::tick()
{
    if (mattePreviewLayer_ >= 0 || mattePreviewRoute_ >= 0)
        updateLayerMattePreview();
    if (!pipeline_) {
        pollRecording(record_);
        pollRecording(backupRecord_);
        pollIsolatedRecordings();
        if (!record_.pipeline && !backupRecord_.pipeline && !isoActive())
            timer_.stop();
        return;
    }
    pollDeckLinkOutput();
    pollNdiOutput();
    pollVirtualCamera();
    updateInputCameraMoves();
    closeIdleThumbnails();
    if (std::exchange(telestratorDirty_, false)
        && !queueGraphic(pipeline_, "telestrator_image", telestratorCanvas_, videoRate_)) {
        setTelestratorLive(false);
        report(tr("The telestrator layer could not be updated."));
    }
    if (blackoutFade_.isValid()) {
        const auto progress = std::min(1.0, blackoutFade_.elapsed() / 350.0);
        blackoutAmount_ = blackoutStart_ + ((blackedOut_ ? 1.0 : 0.0) - blackoutStart_) * progress;
        auto *compositor = element(pipeline_, "mix");
        setPadAlpha(compositor, blackoutPad, blackoutAmount_);
        gst_object_unref(compositor);
        auto *gain = element(pipeline_, "blackout_gain");
        g_object_set(gain, "volume", blackoutAudio_ ? 1.0 - blackoutAmount_ : 1.0, nullptr);
        gst_object_unref(gain);
        if (progress >= 1)
            blackoutFade_.invalidate();
    }
    if (stingerPlaying_) tickStinger();
    else if (fade_.isValid()) {
        const double amount = double(fade_.elapsed()) / fadeDuration_;
        if (amount >= 1)
            finishTake();
        else if (mergeSingleScene_) {
            // The same visible sources remain on air until the final take.
            // Keep the existing mix and update only the animated scene geometry.
            mixAmount_ = amount;
            applyMergeGeometry();
        } else {
            updateMix(amount);
        }
    }
    pollMicrophone();
    pollMediaInputs();
    pollNextPlaylistClip();
    pollClip();
    if (playlistRunning_ && playlistStarting_.isValid() && playlistStarting_.hasExpired(7000))
        finishPlaylistClip(false);
    for (int slot = 0; slot < int(camera_.size()); ++slot) {
        pollCamera(slot);
        pollCameraAudio(slot);
    }
    retryCameraConnections();
    pollOverlayChannels();
    pollOverlayData();
    relay_.poll();
    pollRecording(record_);
    pollRecording(backupRecord_);
    pollIsolatedRecordings();
    for (auto &stream : streams_)
        pollStream(stream);
    pollMultiviewOutput();
    for (auto &destination : srtDestinations_)
        pollSrt(destination);
    pollMonitor();
    pollGuestReturns();
    pollBusDeviceRoutes();
    bool latencyChanged = false;
    // A project rebuild can post thousands of state/latency messages. Bound
    // this batch so QML timers and input events still get an event-loop turn.
    for (int handled = 0; handled < 256; ++handled) {
        auto *item = message(pipeline_);
        if (!item) break;
        if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_ERROR) {
            const auto routed = std::find_if(routedVideoTaps_.cbegin(), routedVideoTaps_.cend(), [item](const auto &tap) {
                auto *source = GST_MESSAGE_SRC(item);
                return tap.bin && source && (source == GST_OBJECT(tap.bin) || gst_object_has_as_ancestor(source, GST_OBJECT(tap.bin)));
            });
            if (routed != routedVideoTaps_.cend()) {
                const auto reason = diagnostic(item);
                gst_message_unref(item);
                failRoutedVideoTap(int(routed - routedVideoTaps_.cbegin()), reason);
                continue;
            }
            if (handleOverlayError(item)) {
                gst_message_unref(item);
                continue;
            }
            GST_DEBUG_BIN_TO_DOT_FILE_WITH_TS(GST_BIN(pipeline_), GST_DEBUG_GRAPH_SHOW_ALL, "studio-error");
            report(diagnostic(item));
            gst_message_unref(item);
            setMicrophone(false);
            for (int slot = 0; slot < int(camera_.size()); ++slot)
                stopCameraAudio(slot);
            for (int index = 0; index < int(streams_.size()); ++index)
                stopRtmpDestination(index);
            for (int index = 0; index < int(srtDestinations_.size()); ++index)
                stopSrtDestination(index);
            stopListening();
            closeGuestReturns();
            closeBusDeviceRoutes();
            closeDeckLinkOutput();
            closeNdiOutput();
            closeVirtualCamera();
            stopRecording();
            stopBackupRecording();
            stopIso();
            stopBrowser();
            setTelestratorLive(false);
            clearNextPlaylistClip();
            rundownTracking_ = false;
            rundownLock_.reset();
            // Wake queued downstream queries before removing the failed pipeline's links.
            gst_element_send_event(pipeline_, gst_event_new_flush_start());
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            resetOverlayChannels({});
            clearMediaInputs();
            clearNestedSceneLinks();
            closeStinger();
            clearBuiltInAudioProcessors();
            release(pipeline_);
            emit fatalError();
            return;
        }
        if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_LATENCY) latencyChanged = true;
        if (GST_MESSAGE_TYPE(item) == GST_MESSAGE_QOS && GST_MESSAGE_SRC(item)) {
            auto *messageSource = GST_MESSAGE_SRC(item);
            const auto *source = GST_OBJECT_NAME(messageSource);
            const bool mixer = g_strcmp0(source, "mix") == 0;
            const bool crop = !observedProgramCrop_.isEmpty() && observedProgramCrop_ == source;
            const bool canvasConvert = g_strcmp0(source, "canvas_convert") == 0;
            bool canvas = false;
            if (!observedProgramCanvas_.isEmpty() && (canvasConvert || g_strcmp0(source, "mixer") == 0)) {
                if (auto *owner = gst_object_get_parent(messageSource)) {
                    canvas = observedProgramCanvas_ == GST_OBJECT_NAME(owner);
                    gst_object_unref(owner);
                }
            }
            if (mixer || crop || canvas) {
                GstFormat format = GST_FORMAT_UNDEFINED;
                guint64 dropped = 0;
                gst_message_parse_qos_stats(item, &format, nullptr, &dropped);
                if (format == GST_FORMAT_BUFFERS && dropped != GST_BUFFER_OFFSET_NONE) {
                    if (mixer)
                        programMixerQosDrops_ = dropped;
                    else if (canvas && canvasConvert)
                        programCanvasConvertQosDrops_ = dropped;
                    else if (canvas)
                        programCanvasQosDrops_ = dropped;
                    else {
                        programCropQosDrops_ = dropped;
                        GstClockTime pts = GST_CLOCK_TIME_NONE;
                        gst_message_parse_qos(item, nullptr, nullptr, nullptr, &pts, nullptr);
                        qInfo() << "Production crop QoS" << "pts_ms"
                                << (GST_CLOCK_TIME_IS_VALID(pts) ? qint64(pts / GST_MSECOND) : -1)
                                << "dropped" << dropped;
                    }
                }
            }
        }
        const auto *data = gst_message_get_structure(item);
        if (data && gst_structure_has_name(data, "level"))
            updateLevel(item, data);
        gst_message_unref(item);
    }
    if (latencyChanged) gst_bin_recalculate_latency(GST_BIN(pipeline_));
    const bool monitorFeedsRequested = isSignalConnected(QMetaMethod::fromSignal(&Studio::monitorFrame));
    if (monitorFeedsRequested != monitorFeedsActive_) {
        for (const auto *name : {"preview_video_monitor_gate", "program_monitor_gate"}) {
            auto *gate = element(pipeline_, name);
            g_object_set(gate, "drop", !monitorFeedsRequested, nullptr);
            gst_object_unref(gate);
        }
        monitorFeedsActive_ = monitorFeedsRequested;
    }
    if (monitorFeedsActive_) {
        pullFrame("preview_video_view", false);
        pullFrame("program_view", true);
    }
    if (displayActive_)
        pullFrame("display_view", true, true);
    if (previewDisplayActive_)
        pullFrame("preview_display_view", false, true);
}
