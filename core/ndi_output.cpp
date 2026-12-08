#include "studio.h"

#include <utility>

void Studio::startNdiOutput(const QString &name, int audioBus, int internalRoute)
{
    if (!pipeline_ || ndiOutput_)
        return;
    const auto senderName = name.trimmed();
    if (senderName.isEmpty() || senderName.size() > 80 || senderName.contains(QChar::Null)
        || senderName.contains(u'\r') || senderName.contains(u'\n')) {
        report(tr("Enter a single-line NDI sender name of up to 80 characters."));
        return;
    }
    if (internalRoute < -1 || internalRoute >= int(internalRoutes_.size())) {
        report(tr("Choose an available internal route."));
        return;
    }
    const auto picture = internalRoute >= 0 ? internalRoutes_[internalRoute].source : QStringLiteral("program");
    if (internalRoute >= 0)
        audioBus = internalRoutes_[internalRoute].audioBus;
    const int videoSlot = routedVideoSlot(picture);
    if (picture != "program" && picture != "preview" && picture != "multiview" && videoSlot < 0) {
        report(tr("Choose an internal route with an available video source."));
        return;
    }
    if (audioBus < 0 || audioBus > LiveForgeMedia::auxiliaryBusCount) {
        report(tr("Choose an available audio bus."));
        return;
    }
    if (!ndiOutputAvailable()) {
        report(tr("NDI output requires the optional GStreamer NDI output plugins and NDI runtime."));
        return;
    }

    const auto graph = QStringLiteral(
        "appsrc name=ndi_video_in is-live=true format=time block=false "
        "max-buffers=4 max-bytes=0 leaky-type=downstream caps=\"%1\" ! combine.video "
        "appsrc name=ndi_audio_in is-live=true format=time block=false "
        "max-buffers=32 max-bytes=0 leaky-type=downstream caps=\"%2,format=F32LE\" ! combine.audio "
        "ndisinkcombiner name=combine ! ndisink name=sender async=false")
        .arg(LiveForgeMedia::videoCaps(videoRate_), QString::fromLatin1(LiveForgeMedia::audio));
    GError *error = nullptr;
    ndiOutput_ = gst_parse_launch_full(graph.toUtf8().constData(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &error);
    if (!ndiOutput_) {
        const auto detail = error ? QString::fromUtf8(error->message) : QString{};
        g_clear_error(&error);
        report(tr("The NDI output pipeline could not be created. %1").arg(detail));
        return;
    }
    auto *sender = gst_bin_get_by_name(GST_BIN(ndiOutput_), "sender");
    g_object_set(sender, "ndi-name", senderName.toUtf8().constData(), nullptr);
    gst_object_unref(sender);
    const int tap = picture == "program" ? -1 : LiveForgeMedia::srtDestinationCount + internalRoute;
    if (tap >= 0 && !acquireRoutedVideoTap(tap, picture, videoSlot)) {
        closeNdiOutput();
        report(tr("The selected NDI video source could not start."));
        return;
    }
    ndiInternalRoute_ = internalRoute;
    ndiVideoTap_ = tap;
    ndiOutputName_ = senderName;
    ndiOutputState_ = tr("Starting");
    ndiOpening_.start();

    if (gst_element_set_state(ndiOutput_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        pollNdiOutput();
        if (ndiOutput_) {
            closeNdiOutput();
            report(tr("The NDI output could not start."));
        }
        return;
    }
    auto *video = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(ndiOutput_), "ndi_video_in"));
    auto *audio = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(ndiOutput_), "ndi_audio_in"));
    const auto now = gst_element_get_current_running_time(pipeline_);
    const auto audioDelay = audioBus == 0 ? GstClockTime(programAudioDelayMs_) * GST_MSECOND : 0;
    relay_.startRaw(ProgramRelay::RawDestination::Ndi, video, audio, GST_CLOCK_TIME_IS_VALID(now) ? now : 0,
                    audioDelay, audioBus, ndiVideoTap_);
    gst_object_unref(video);
    gst_object_unref(audio);
    report(tr("Starting NDI output %1.").arg(senderName));
    if (ndiInternalRoute_ >= 0)
        emit internalRoutesChanged();
}

void Studio::stopNdiOutput()
{
    if (!ndiOutput_)
        return;
    closeNdiOutput();
    report(tr("NDI output stopped."));
}

void Studio::closeNdiOutput()
{
    if (!ndiOutput_)
        return;
    relay_.stopRaw(ProgramRelay::RawDestination::Ndi);
    if (ndiVideoTap_ >= 0)
        releaseRoutedVideoTap(std::exchange(ndiVideoTap_, -1));
    gst_element_set_state(ndiOutput_, GST_STATE_NULL);
    gst_object_unref(ndiOutput_);
    ndiOutput_ = nullptr;
    ndiOpening_.invalidate();
    ndiOutputName_.clear();
    ndiOutputState_.clear();
    if (std::exchange(ndiInternalRoute_, -1) >= 0)
        emit internalRoutesChanged();
    emit statusChanged();
}

void Studio::pollNdiOutput()
{
    if (!ndiOutput_)
        return;
    auto *bus = gst_element_get_bus(ndiOutput_);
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
            closeNdiOutput();
            report(tr("NDI output stopped. %1").arg(reason));
            return;
        }
        if (type == GST_MESSAGE_LATENCY)
            gst_bin_recalculate_latency(GST_BIN(ndiOutput_));
        gst_message_unref(message);
    }
    gst_object_unref(bus);
    if (!ndiOpening_.isValid())
        return;
    GstState state = GST_STATE_NULL;
    gst_element_get_state(ndiOutput_, &state, nullptr, 0);
    if (state == GST_STATE_PLAYING) {
        ndiOpening_.invalidate();
        ndiOutputState_ = tr("On");
        report(tr("NDI output active on %1.").arg(ndiOutputName_));
    } else if (ndiOpening_.elapsed() >= 5000) {
        closeNdiOutput();
        report(tr("The NDI output timed out while starting."));
    }
}
