#include "studio.h"

#include <QCoreApplication>
#include <QThread>
#include <algorithm>
#include <cstdlib>
#include <gst/audio/audio.h>
#include <gst/video/video.h>

namespace {
struct DeckLinkDevice {
    QString name;
    gint64 id;
};

QString videoOutputCaps(int fps)
{
    return QStringLiteral("video/x-raw,format=UYVY,width=1920,height=1080,framerate=%1/1,"
                          "interlace-mode=progressive,colorimetry=bt709").arg(fps);
}

QList<DeckLinkDevice> discoverOutputs(int fps)
{
    auto *provider = gst_device_provider_factory_get_by_name("decklinkdeviceprovider");
    if (!provider)
        return {};

    QList<DeckLinkDevice> outputs;
    auto *wanted = gst_caps_from_string(videoOutputCaps(fps).toUtf8().constData());
    auto *devices = gst_device_provider_get_devices(provider);
    for (auto *entry = devices; entry; entry = entry->next) {
        auto *device = GST_DEVICE(entry->data);
        if (!gst_device_has_classes(device, "Video/Sink"))
            continue;
        auto *supported = gst_device_get_caps(device);
        const bool compatible = supported && gst_caps_can_intersect(supported, wanted);
        if (supported)
            gst_caps_unref(supported);
        if (!compatible)
            continue;

        // The provider assigns the sink's persistent ID, including an ID of zero.
        auto *sink = gst_device_create_element(device, nullptr);
        if (!sink)
            continue;
        gint64 id = -1;
        g_object_get(sink, "persistent-id", &id, nullptr);
        gst_object_unref(sink);
        if (id < 0)
            continue;
        auto *name = gst_device_get_display_name(device);
        outputs.append({QString::fromUtf8(name), id});
        g_free(name);
    }
    g_list_free_full(devices, gst_object_unref);
    gst_caps_unref(wanted);
    gst_object_unref(provider);
    return outputs;
}
}

// Consumes the two sink references. Both branches use the Program timeline.
static GstElement *createDeckLinkPipeline(int fps, GstElement *videoSink, GstElement *audioSink)
{
    const auto graph = QStringLiteral(
        "appsrc name=decklink_video_in is-live=true format=time block=false "
        "max-buffers=4 max-bytes=0 leaky-type=downstream caps=\"%1\" "
        "! videoconvert ! capsfilter name=decklink_video_caps caps=\"%2\" "
        "appsrc name=decklink_audio_in is-live=true format=time block=false "
        "max-buffers=32 max-bytes=0 leaky-type=downstream caps=\"%3,format=F32LE\" "
        "! audioconvert ! capsfilter name=decklink_audio_caps caps=\"%3,format=S16LE\"")
        .arg(LiveForgeMedia::videoCaps(fps), videoOutputCaps(fps), QString::fromLatin1(LiveForgeMedia::audio));
    auto *pipeline = gst_parse_launch_full(graph.toUtf8().constData(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, nullptr);
    if (!pipeline) {
        gst_object_unref(videoSink);
        gst_object_unref(audioSink);
        return nullptr;
    }
    gst_bin_add_many(GST_BIN(pipeline), videoSink, audioSink, nullptr);
    auto *videoCaps = gst_bin_get_by_name(GST_BIN(pipeline), "decklink_video_caps");
    auto *audioCaps = gst_bin_get_by_name(GST_BIN(pipeline), "decklink_audio_caps");
    const bool linked = gst_element_link(videoCaps, videoSink) && gst_element_link(audioCaps, audioSink);
    gst_object_unref(videoCaps);
    gst_object_unref(audioCaps);
    if (!linked) {
        gst_object_unref(pipeline);
        return nullptr;
    }
    return pipeline;
}

QVariantList Studio::deckLinkOutputs() const
{
    QVariantList result;
    for (const auto &device : discoverOutputs(videoRate_))
        result.append(QVariantMap{{"label", device.name}, {"id", QString::number(device.id)}});
    return result;
}

void Studio::startDeckLinkOutput(const QString &deviceId)
{
    if (!pipeline_ || deckLinkOutput_)
        return;

    bool valid = false;
    const gint64 id = deviceId.toLongLong(&valid);
    if (!valid)
        return;
    const auto devices = discoverOutputs(videoRate_);
    const auto selected = std::find_if(devices.cbegin(), devices.cend(),
                                       [id](const auto &device) { return device.id == id; });
    if (selected == devices.cend()) {
        report(tr("The selected DeckLink output is unavailable at 1080p%1.").arg(videoRate_));
        return;
    }
    auto *videoSink = gst_element_factory_make("decklinkvideosink", nullptr);
    auto *audioSink = gst_element_factory_make("decklinkaudiosink", nullptr);
    if (!videoSink || !audioSink) {
        if (videoSink)
            gst_object_unref(videoSink);
        if (audioSink)
            gst_object_unref(audioSink);
        report(tr("The DeckLink video and audio plugins are required."));
        return;
    }
    const auto mode = QByteArray("1080p") + QByteArray::number(videoRate_);
    gst_util_set_object_arg(G_OBJECT(videoSink), "mode", mode.constData());
    gst_util_set_object_arg(G_OBJECT(videoSink), "video-format", "8bit-yuv");
    g_object_set(videoSink, "persistent-id", id, nullptr);
    g_object_set(audioSink, "persistent-id", id, nullptr);
    startDeckLinkPipeline(createDeckLinkPipeline(videoRate_, videoSink, audioSink), selected->name);
}

void Studio::startDeckLinkPipeline(GstElement *pipeline, const QString &name)
{
    if (!pipeline) {
        report(tr("The DeckLink output pipeline could not be created."));
        return;
    }
    deckLinkOutput_ = pipeline;
    deckLinkOutputName_ = name;
    deckLinkOutputState_ = tr("Starting");
    deckLinkOpening_.start();
    const auto state = gst_element_set_state(pipeline, GST_STATE_PLAYING);
    if (state == GST_STATE_CHANGE_FAILURE) {
        pollDeckLinkOutput();
        if (deckLinkOutput_) {
            closeDeckLinkOutput();
            report(tr("The DeckLink output could not start."));
        }
        return;
    }
    auto *video = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(pipeline), "decklink_video_in"));
    auto *audio = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(pipeline), "decklink_audio_in"));
    const auto now = gst_element_get_current_running_time(pipeline_);
    relay_.startRaw(ProgramRelay::RawDestination::DeckLink, video, audio, GST_CLOCK_TIME_IS_VALID(now) ? now : 0,
                    GstClockTime(programAudioDelayMs_) * GST_MSECOND);
    gst_object_unref(video);
    gst_object_unref(audio);
    report(tr("Starting DeckLink output on %1.").arg(name));
}

void Studio::stopDeckLinkOutput()
{
    if (!deckLinkOutput_)
        return;
    closeDeckLinkOutput();
    report(tr("DeckLink output stopped."));
}

void Studio::closeDeckLinkOutput()
{
    if (!deckLinkOutput_)
        return;
    relay_.stopRaw(ProgramRelay::RawDestination::DeckLink);
    gst_element_set_state(deckLinkOutput_, GST_STATE_NULL);
    gst_object_unref(deckLinkOutput_);
    deckLinkOutput_ = nullptr;
    deckLinkOpening_.invalidate();
    deckLinkOutputName_.clear();
    deckLinkOutputState_.clear();
    emit statusChanged();
}

void Studio::pollDeckLinkOutput()
{
    if (!deckLinkOutput_)
        return;
    auto *bus = gst_element_get_bus(deckLinkOutput_);
    while (auto *message = gst_bus_pop(bus)) {
        const auto type = GST_MESSAGE_TYPE(message);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            GError *error = nullptr;
            if (type == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &error, nullptr);
            const auto reason = error ? QString::fromUtf8(error->message) : tr("The output ended.");
            g_clear_error(&error);
            gst_message_unref(message);
            gst_object_unref(bus);
            closeDeckLinkOutput();
            report(tr("DeckLink output stopped. %1").arg(reason));
            return;
        }
        if (type == GST_MESSAGE_LATENCY)
            gst_bin_recalculate_latency(GST_BIN(deckLinkOutput_));
        gst_message_unref(message);
    }
    gst_object_unref(bus);
    if (!deckLinkOpening_.isValid())
        return;
    GstState state = GST_STATE_NULL;
    gst_element_get_state(deckLinkOutput_, &state, nullptr, 0);
    if (state == GST_STATE_PLAYING) {
        deckLinkOpening_.invalidate();
        deckLinkOutputState_ = tr("On");
        report(tr("DeckLink output active on %1.").arg(deckLinkOutputName_));
    } else if (deckLinkOpening_.elapsed() >= 5000) {
        closeDeckLinkOutput();
        report(tr("The DeckLink output timed out while starting."));
    }
}

bool verifyDeckLinkOutput(Studio &studio)
{
    const auto devices = studio.deckLinkOutputs();
    studio.startDeckLinkOutput(QStringLiteral("-1"));
    if (studio.deckLinkOutput_ || !studio.notice().contains(QStringLiteral("1080p")))
        return false;

    auto *video = gst_element_factory_make("appsink", "decklink_test_video");
    auto *audio = gst_element_factory_make("appsink", "decklink_test_audio");
    for (auto *sink : {video, audio})
        g_object_set(sink, "async", FALSE, "sync", FALSE, "max-buffers", guint(8), "drop", TRUE, nullptr);
    auto *output = createDeckLinkPipeline(studio.videoRate_, video, audio);
    if (!output)
        return false;
    gst_object_ref(video);
    gst_object_ref(audio);

    studio.setTone(true);
    studio.select(0);
    studio.take(false);
    studio.startDeckLinkPipeline(output, QStringLiteral("software receiver"));

    QElapsedTimer timeout;
    timeout.start();
    GstClockTime videoPts = GST_CLOCK_TIME_NONE;
    GstClockTime audioPts = GST_CLOCK_TIME_NONE;
    bool sameTimeline = false;
    while (studio.deckLinkOutput_ && !sameTimeline && timeout.elapsed() < 4000) {
        QCoreApplication::processEvents();
        if (auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(video), 10 * GST_MSECOND)) {
            GstVideoInfo format;
            GstVideoFrame frame;
            auto *buffer = gst_sample_get_buffer(sample);
            if (gst_video_info_from_caps(&format, gst_sample_get_caps(sample))
                && GST_VIDEO_INFO_FORMAT(&format) == GST_VIDEO_FORMAT_UYVY
                && GST_VIDEO_INFO_WIDTH(&format) == 1920 && GST_VIDEO_INFO_HEIGHT(&format) == 1080
                && GST_VIDEO_INFO_FPS_N(&format) == studio.videoRate_ && GST_VIDEO_INFO_FPS_D(&format) == 1
                && gst_video_frame_map(&frame, &format, buffer, GST_MAP_READ)) {
                const auto *row = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0))
                                  + 100 * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
                if (int(row[2 * 120 + 1]) - int(row[2 * 1800 + 1]) > 100)
                    videoPts = GST_BUFFER_PTS(buffer);
                gst_video_frame_unmap(&frame);
            }
            gst_sample_unref(sample);
        }
        if (auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(audio), 10 * GST_MSECOND)) {
            GstAudioInfo format;
            GstMapInfo map{};
            auto *buffer = gst_sample_get_buffer(sample);
            if (gst_audio_info_from_caps(&format, gst_sample_get_caps(sample))
                && GST_AUDIO_INFO_FORMAT(&format) == GST_AUDIO_FORMAT_S16LE
                && GST_AUDIO_INFO_CHANNELS(&format) == 2 && GST_AUDIO_INFO_RATE(&format) == 48000
                && gst_buffer_map(buffer, &map, GST_MAP_READ)) {
                for (gsize offset = 0; offset + 4 <= map.size; offset += 4) {
                    const auto left = qint16(GST_READ_UINT16_LE(map.data + offset));
                    const auto right = qint16(GST_READ_UINT16_LE(map.data + offset + 2));
                    if (std::abs(int(left)) > 100 && std::abs(int(right)) > 100) {
                        audioPts = GST_BUFFER_PTS(buffer);
                        break;
                    }
                }
                gst_buffer_unmap(buffer, &map);
            }
            gst_sample_unref(sample);
        }
        sameTimeline = GST_CLOCK_TIME_IS_VALID(videoPts) && GST_CLOCK_TIME_IS_VALID(audioPts)
                       && std::max(videoPts, audioPts) - std::min(videoPts, audioPts) <= 100 * GST_MSECOND;
    }

    if (studio.deckLinkOutput_) {
        auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_WRITE, "simulated output fault");
        gst_element_post_message(audio, gst_message_new_error(GST_OBJECT(audio), error, nullptr));
        g_error_free(error);
        timeout.restart();
        while (studio.deckLinkOutput_ && timeout.elapsed() < 1000) {
            QCoreApplication::processEvents();
            QThread::msleep(10);
        }
    }
    gst_object_unref(video);
    gst_object_unref(audio);
    const auto rendered = [&studio] { return studio.programFrameStats().value("tap_rendered").toULongLong(); };
    const auto before = rendered();
    timeout.restart();
    while (studio.pipeline_ && rendered() == before && timeout.elapsed() < 1000) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    const bool isolated = !studio.deckLinkOutput_ && rendered() > before
                          && studio.notice().contains(QStringLiteral("simulated output fault"));
    studio.stopDeckLinkOutput();
    qInfo("DeckLink software verification: 1080p%d, %lld detected devices, audio/video=%s, failure isolation=%s",
          studio.videoRate_, static_cast<long long>(devices.size()), sameTimeline ? "pass" : "fail",
          isolated ? "pass" : "fail");
    return sameTimeline && isolated;
}
