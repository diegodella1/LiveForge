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
    QMargins margins;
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
    QMargins margins;
    {
        std::lock_guard lock(state->mutex);
        settings = state->settings;
        margins = state->margins;
    }
    auto *caps = gst_pad_get_current_caps(pad);
    GstVideoInfo video{};
    const bool compatible = caps && gst_video_info_from_caps(&video, caps)
        && GST_VIDEO_INFO_FORMAT(&video) == GST_VIDEO_FORMAT_BGRA;
    if (caps)
        gst_caps_unref(caps);
    if (!compatible)
        return GST_PAD_PROBE_OK;
    const int pitchedWidth = GST_VIDEO_INFO_WIDTH(&video);
    const int pitchedHeight = GST_VIDEO_INFO_HEIGHT(&video);
    const int width = pitchedWidth - margins.left() - margins.right();
    const int height = pitchedHeight - margins.top() - margins.bottom();
    if (width <= 0 || height <= 0)
        return GST_PAD_PROBE_OK;
    const int shortSide = std::min(width, height);
    const int radius = int(std::lround(shortSide * settings.radius / 100));
    const int border = int(std::lround(shortSide * settings.border / 100));
    if (!radius && !border && settings.shadowOpacity == 0)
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
    const auto stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
    auto *pixels = static_cast<uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0));
    auto *row = pixels + qsizetype(margins.top()) * stride + margins.left() * 4;
    for (int y = 0; y < height; ++y, row += stride) {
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
    const int shadowAlpha = int(std::lround(settings.shadowOpacity * 255 / 100));
    if (shadowAlpha) {
        // The padded layer includes both the original image and its shifted silhouette.
        auto *shadowRow = pixels + qsizetype(margins.bottom()) * stride + margins.right() * 4;
        for (int y = 0; y < height; ++y, shadowRow += stride) {
            const int inset = roundedInset(y, height, radius);
            for (int x = inset; x < width - inset; ++x) {
                auto *pixel = shadowRow + x * 4;
                const int foreground = pixel[3];
                const int combined = foreground + ((255 - foreground) * shadowAlpha + 127) / 255;
                if (combined == foreground)
                    continue;
                for (int c = 0; c < 3; ++c)
                    pixel[c] = uchar((pixel[c] * foreground + combined / 2) / combined);
                pixel[3] = uchar(combined);
            }
        }
    }
    gst_video_frame_unmap(&frame);
    return GST_PAD_PROBE_OK;
}
}

CanvasFinish CanvasFinish::fromLayer(const QVariantMap &layer)
{
    const auto amount = [&layer](const char *key, double fallback = 0) {
        bool ok = false;
        const double value = layer.value(QString::fromLatin1(key), fallback).toDouble(&ok);
        return ok ? value : std::numeric_limits<double>::quiet_NaN();
    };
    return {amount("cornerRadius"), amount("borderWidth"), QColor(layer.value("borderColor", "#ffffff").toString()),
        amount("shadowOpacity"), amount("shadowX", 3), amount("shadowY", 3)};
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
    return radius >= 0 && radius <= 50 && border >= 0 && border <= 20 && color.isValid()
        && shadowOpacity >= 0 && shadowOpacity <= 100 && shadowX >= -20 && shadowX <= 20
        && shadowY >= -20 && shadowY <= 20;
}

bool CanvasFinish::enabled() const
{
    return radius > 0 || border > 0 || shadowOpacity > 0;
}

QMargins CanvasFinish::shadowMargins(int width, int height) const
{
    const auto shortSide = std::min(width, height);
    const int x = int(std::lround(shortSide * shadowX / 100));
    const int y = int(std::lround(shortSide * shadowY / 100));
    return {std::max(0, -x), std::max(0, -y), std::max(0, x), std::max(0, y)};
}

void CanvasFinish::apply(GstElement *picture, const QMargins &margins) const
{
    auto *pad = gst_element_get_static_pad(picture, "src");
    auto *object = G_OBJECT(pad);
    auto *state = static_cast<PaintState *>(g_object_get_data(object, stateKey));
    if (enabled()) {
        if (state) {
            std::lock_guard lock(state->mutex);
            state->settings = *this;
            state->margins = margins;
        } else {
            state = new PaintState{{}, *this, margins};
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
