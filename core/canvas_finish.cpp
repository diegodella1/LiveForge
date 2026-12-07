#include "canvas_finish.h"

#include <gst/video/video.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>

namespace {
constexpr char stateKey[] = "liveforge-canvas-finish";

struct PaintState {
    std::mutex mutex;
    CanvasFinish settings;
    gulong probe = 0;
};

int roundedInset(int row, int height, int radius)
{
    const double offset = radius - (std::min(row, height - 1 - row) + 0.5);
    if (offset <= 0)
        return 0;
    return int(std::ceil(radius - std::sqrt(double(radius) * radius - offset * offset) - 0.5));
}

GstPadProbeReturn paint(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    auto *state = static_cast<PaintState *>(data);
    CanvasFinish settings;
    {
        std::lock_guard lock(state->mutex);
        settings = state->settings;
    }
    auto *caps = gst_pad_get_current_caps(pad);
    GstVideoInfo video{};
    const bool compatible = caps && gst_video_info_from_caps(&video, caps)
        && GST_VIDEO_INFO_FORMAT(&video) == GST_VIDEO_FORMAT_BGRA;
    if (caps)
        gst_caps_unref(caps);
    if (!compatible)
        return GST_PAD_PROBE_OK;
    const int width = GST_VIDEO_INFO_WIDTH(&video);
    const int height = GST_VIDEO_INFO_HEIGHT(&video);
    const int shortSide = std::min(width, height);
    const int radius = int(std::lround(shortSide * settings.radius / 100));
    const int border = int(std::lround(shortSide * settings.border / 100));
    if (!radius && !border)
        return GST_PAD_PROBE_OK;

    auto *buffer = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(info));
    GST_PAD_PROBE_INFO_DATA(info) = buffer;
    if (!buffer)
        return GST_PAD_PROBE_DROP;
    GstVideoFrame frame{};
    if (!gst_video_frame_map(&frame, &video, buffer, GST_MAP_WRITE))
        return GST_PAD_PROBE_OK;
    const auto color = settings.color.toRgb();
    const std::array<uchar, 4> bgra{uchar(color.blue()), uchar(color.green()), uchar(color.red()), uchar(color.alpha())};
    auto *row = static_cast<uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0));
    for (int y = 0; y < height; ++y, row += GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0)) {
        const int left = roundedInset(y, height, radius);
        const int right = width - left;
        std::memset(row, 0, left * 4);
        std::memset(row + right * 4, 0, (width - right) * 4);
        if (!border)
            continue;
        const auto fill = [&](int first, int last) {
            for (int x = first; x < last; ++x)
                std::memcpy(row + x * 4, bgra.data(), bgra.size());
        };
        if (y < border || y >= height - border) {
            fill(left, right);
        } else {
            const int inset = border + roundedInset(y - border, height - 2 * border, std::max(0, radius - border));
            fill(left, std::clamp(inset, left, right));
            fill(std::clamp(width - inset, left, right), right);
        }
    }
    gst_video_frame_unmap(&frame);
    return GST_PAD_PROBE_OK;
}
}

CanvasFinish CanvasFinish::fromLayer(const QVariantMap &layer)
{
    const auto amount = [&layer](const char *key) {
        bool ok = false;
        const double value = layer.value(QString::fromLatin1(key), 0).toDouble(&ok);
        return ok ? value : std::numeric_limits<double>::quiet_NaN();
    };
    return {amount("cornerRadius"), amount("borderWidth"), QColor(layer.value("borderColor", "#ffffff").toString())};
}

bool CanvasFinish::anyEnabled(const QVariantMap &canvases)
{
    for (const auto &canvas : canvases)
        for (const auto &layer : canvas.toList())
            if (fromLayer(layer.toMap()).enabled())
                return true;
    return false;
}

bool CanvasFinish::valid() const
{
    return radius >= 0 && radius <= 50 && border >= 0 && border <= 20 && color.isValid();
}

bool CanvasFinish::enabled() const
{
    return radius > 0 || border > 0;
}

void CanvasFinish::apply(GstElement *crop) const
{
    auto *pad = gst_element_get_static_pad(crop, "src");
    auto *object = G_OBJECT(pad);
    auto *state = static_cast<PaintState *>(g_object_get_data(object, stateKey));
    if (enabled()) {
        if (state) {
            std::lock_guard lock(state->mutex);
            state->settings = *this;
        } else {
            state = new PaintState{{}, *this};
            state->probe = gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, paint, state,
                [](gpointer value) { delete static_cast<PaintState *>(value); });
            g_object_set_data(object, stateKey, state);
        }
    } else if (state) {
        g_object_set_data(object, stateKey, nullptr);
        gst_pad_remove_probe(pad, state->probe);
    }
    gst_object_unref(pad);
}
