#include "encoder_preflight.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QObject>
#include <QScopeGuard>
#include <algorithm>
#include <gst/gst.h>

QVariantMap LiveForgeMedia::measureH264Encoding(int fps, int profile, int encoders,
                                               const std::atomic_bool *cancelled)
{
    if ((fps != 30 && fps != 60) || profile < 0 || profile >= int(recordingProfiles.size())
        || encoders < 1 || encoders > encoderPreflightLimit)
        return {{"error", QObject::tr("Choose a recording profile and a supported encoder count.")}};

    const auto &format = recordingProfiles[profile];
    const auto inputCaps = videoCaps(fps);
    const auto scale = format.width == recordingProfiles.front().width ? QString{}
        : QStringLiteral("! videoscale ! %1 ").arg(videoCaps(fps, format.width, format.height));
    const int framesPerEncoder = fps * 2;
    QString graph;
    for (int index = 0; index < encoders; ++index) {
        const auto encoder = h264Encoder(fps, format, QStringLiteral("encoder_%1").arg(index));
        graph += QStringLiteral("videotestsrc num-buffers=%1 ! %2 %3! %4 "
            "! h264parse ! %5 ! fakesink name=encoded_%6 signal-handoffs=true sync=false async=false ")
            .arg(framesPerEncoder).arg(inputCaps, scale, encoder, QString::fromLatin1(h264Caps)).arg(index);
    }

    std::array<std::atomic_int, encoderPreflightLimit> frames{};
    GError *parseError = nullptr;
    auto *pipeline = gst_parse_launch(graph.toUtf8().constData(), &parseError);
    const auto release = qScopeGuard([&] {
        g_clear_error(&parseError);
        if (pipeline) {
            gst_element_set_state(pipeline, GST_STATE_NULL);
            gst_object_unref(pipeline);
        }
    });
    if (parseError || !pipeline)
        return {{"error", QObject::tr("Could not open the H.264 encoder and parser for the sample.")}};

    for (int index = 0; index < encoders; ++index) {
        const auto name = QByteArray("encoded_") + QByteArray::number(index);
        auto *sink = gst_bin_get_by_name(GST_BIN(pipeline), name.constData());
        g_signal_connect(sink, "handoff", G_CALLBACK(+[](GstElement *, GstBuffer *, GstPad *, gpointer data) {
            static_cast<std::atomic_int *>(data)->fetch_add(1, std::memory_order_relaxed);
        }), &frames[index]);
        gst_object_unref(sink);
    }

    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return {{"cancelled", true}, {"error", QObject::tr("The encoder check was cancelled.")}};
    QElapsedTimer timer;
    timer.start();
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
        return {{"error", QObject::tr("Could not start the encoder sample.")}};

    auto *bus = gst_element_get_bus(pipeline);
    const auto unrefBus = qScopeGuard([bus] { gst_object_unref(bus); });
    const QDeadlineTimer deadline(12000);
    bool finished = false;
    while ((!cancelled || !cancelled->load(std::memory_order_relaxed)) && !deadline.hasExpired()) {
        auto *message = gst_bus_timed_pop_filtered(bus, 50 * GST_MSECOND,
                                                   GstMessageType(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
        if (!message)
            continue;
        finished = GST_MESSAGE_TYPE(message) == GST_MESSAGE_EOS;
        gst_message_unref(message);
        if (!finished)
            return {{"error", QObject::tr("An encoder stopped during the sample.")}};
        break;
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
        return {{"cancelled", true}, {"error", QObject::tr("The encoder check was cancelled.")}};

    const double seconds = std::max(timer.nsecsElapsed() / 1e9, .001);
    QVariantList frameCounts;
    int slowest = framesPerEncoder;
    for (int index = 0; index < encoders; ++index) {
        const int count = frames[index].load(std::memory_order_relaxed);
        frameCounts.append(count);
        slowest = std::min(slowest, count);
    }
    const double slowestFps = slowest / seconds;
    return {{"profile", profile}, {"encoders", encoders}, {"targetFps", fps}, {"frames", frameCounts},
            {"elapsedSeconds", seconds}, {"slowestFps", slowestFps}, {"finished", finished},
            {"meetsTarget", finished && slowest == framesPerEncoder && slowestFps >= fps}};
}
