#include "studio.h"

bool Studio::virtualCameraAvailable() const
{
#if defined(Q_OS_LINUX)
    auto *factory = gst_element_factory_find("pipewiresink");
    if (!factory)
        return false;
    gst_object_unref(factory);
    return true;
#else
    return false;
#endif
}

void Studio::startVirtualCamera()
{
    if (!pipeline_ || virtualCamera_ || !virtualCameraAvailable())
        return;

    const auto graph = QStringLiteral(
        "appsrc name=virtual_camera_in is-live=true format=time block=false "
        "max-buffers=4 max-bytes=0 leaky-type=downstream caps=\"%1\" "
        "! videorate drop-only=true ! videoscale ! %2 "
        "! pipewiresink name=virtual_camera_sink mode=provide async=false enable-last-sample=false")
        .arg(LiveForgeMedia::videoCaps(videoRate_), LiveForgeMedia::videoCaps(30, 1280, 720));
    GError *error = nullptr;
    virtualCamera_ = gst_parse_launch_full(graph.toUtf8().constData(), nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &error);
    if (!virtualCamera_) {
        const auto detail = error ? QString::fromUtf8(error->message) : QString{};
        g_clear_error(&error);
        report(tr("Could not create the virtual camera. %1").arg(detail));
        return;
    }
    auto *sink = gst_bin_get_by_name(GST_BIN(virtualCamera_), "virtual_camera_sink");
    auto *properties = gst_structure_new("props", "media.class", G_TYPE_STRING, "Video/Source",
        "media.role", G_TYPE_STRING, "Camera", "node.virtual", G_TYPE_BOOLEAN, TRUE,
        "node.name", G_TYPE_STRING, "liveforge-camera", "node.description", G_TYPE_STRING, "LiveForge Camera", nullptr);
    g_object_set(sink, "stream-properties", properties, nullptr);
    // Keep scaling on GStreamer's pool. Late-joining receivers must be able to recycle PipeWire's buffers.
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(sink), "use-bufferpool"))
        g_object_set(sink, "use-bufferpool", FALSE, nullptr);
    gst_structure_free(properties);
    gst_object_unref(sink);
    if (gst_element_set_state(virtualCamera_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        pollVirtualCamera();
        if (virtualCamera_) {
            closeVirtualCamera();
            report(tr("Could not start the virtual camera."));
        }
        return;
    }
    auto *input = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(virtualCamera_), "virtual_camera_in"));
    const auto now = gst_element_get_current_running_time(pipeline_);
    relay_.startRaw(ProgramRelay::RawDestination::VirtualCamera, input, nullptr,
                    GST_CLOCK_TIME_IS_VALID(now) ? now : 0, 0);
    gst_object_unref(input);
    report(tr("Virtual camera started. Select LiveForge Camera in the receiving application."));
}

void Studio::stopVirtualCamera()
{
    if (!virtualCamera_)
        return;
    closeVirtualCamera();
    report(tr("Virtual camera stopped."));
}

void Studio::closeVirtualCamera()
{
    if (!virtualCamera_)
        return;
    relay_.stopRaw(ProgramRelay::RawDestination::VirtualCamera);
    gst_element_set_state(virtualCamera_, GST_STATE_NULL);
    gst_object_unref(virtualCamera_);
    virtualCamera_ = nullptr;
    emit statusChanged();
}

void Studio::pollVirtualCamera()
{
    if (!virtualCamera_)
        return;
    auto *bus = gst_element_get_bus(virtualCamera_);
    while (auto *message = gst_bus_pop(bus)) {
        const auto type = GST_MESSAGE_TYPE(message);
        if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) {
            GError *error = nullptr;
            if (type == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &error, nullptr);
            const auto detail = error ? QString::fromUtf8(error->message) : tr("The output ended.");
            g_clear_error(&error);
            gst_message_unref(message);
            gst_object_unref(bus);
            closeVirtualCamera();
            report(tr("Virtual camera stopped. %1").arg(detail));
            return;
        }
        if (type == GST_MESSAGE_LATENCY)
            gst_bin_recalculate_latency(GST_BIN(virtualCamera_));
        gst_message_unref(message);
    }
    gst_object_unref(bus);
}
