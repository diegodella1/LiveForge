#include "cube_lut.h"
#include <QFile>
#include <QRegularExpression>
#include <gst/video/gstvideofilter.h>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace ColorLut {
std::array<float, 3> Cube::sample(float r, float g, float b) const {
    const std::array<float, 3> input{r,g,b};
    std::array<int, 3> base; std::array<float, 3> fraction;
    for (int c = 0; c < 3; ++c) {
        const float point = std::clamp((input[c]-minimum[c])/(maximum[c]-minimum[c]), 0.f, 1.f) * (size-1);
        base[c] = std::min(int(point),size-2); fraction[c] = point - base[c];
    }
    std::array<float, 3> out{};
    for (int z = 0; z < 2; ++z) for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
        const auto &v = values[(base[2]+z)*size*size + (base[1]+y)*size + base[0]+x];
        const float weight = (x ? fraction[0] : 1-fraction[0]) * (y ? fraction[1] : 1-fraction[1]) * (z ? fraction[2] : 1-fraction[2]);
        for (int c = 0; c < 3; ++c) out[c] += weight * v[c];
    }
    return out;
}
std::shared_ptr<const Cube> load(const QString &path, QString &error) {
    QFile file(path);
    const auto fail = [&](const QString &reason) -> std::shared_ptr<const Cube> { error = reason; return {}; };
    if (!file.open(QIODevice::ReadOnly) || file.size() > 24*1024*1024) return fail("Cannot read LUT (maximum 24 MiB).");
    auto cube = std::make_shared<Cube>();
    bool domainMin = false, domainMax = false;
    int lineNumber = 0;
    while (!file.atEnd()) {
        ++lineNumber;
        const auto line = QString::fromUtf8(file.readLine()).section('#',0,0).trimmed();
        if (line.isEmpty()) continue;
        const auto fields = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (fields[0] == "TITLE") continue;
        if (fields[0] == "LUT_3D_SIZE") {
            bool ok = false; int size = fields.value(1).toInt(&ok);
            if (!ok || fields.size() != 2 || cube->size || size < 2 || size > 65 || !cube->values.empty())
                return fail("LUT_3D_SIZE must appear once, before data, and be between 2 and 65.");
            cube->size = size; cube->values.reserve(size*size*size); continue;
        }
        if (fields[0] == "DOMAIN_MIN" || fields[0] == "DOMAIN_MAX") {
            const bool isMin = fields[0] == "DOMAIN_MIN";
            if (fields.size() != 4 || !cube->values.empty() || (isMin ? domainMin : domainMax)) return fail("Invalid LUT domain header.");
            auto &domain = isMin ? cube->minimum : cube->maximum;
            for (int c = 0; c < 3; ++c) { bool ok; domain[c] = fields[c+1].toFloat(&ok); if (!ok || !std::isfinite(domain[c])) return fail("Invalid LUT domain number."); }
            (isMin ? domainMin : domainMax) = true; continue;
        }
        if (fields.size() != 3 || !cube->size || cube->values.size() >= size_t(cube->size*cube->size*cube->size))
            return fail(QStringLiteral("Unsupported header or unexpected LUT data at line %1. Use a 3D .cube file without a 1D shaper.").arg(lineNumber));
        std::array<float,3> value;
        for (int c = 0; c < 3; ++c) {
            bool ok; value[c] = fields[c].toFloat(&ok);
            if (!ok || !std::isfinite(value[c]) || std::abs(value[c]) > 65504) return fail("Invalid LUT sample.");
        }
        cube->values.push_back(value);
    }
    if (!cube->size || cube->values.size() != size_t(cube->size*cube->size*cube->size)) return fail("LUT has an incomplete sample table.");
    for (int c = 0; c < 3; ++c) if (cube->maximum[c] - cube->minimum[c] < 1e-6f) return fail("LUT domain maximum must exceed its minimum.");
    return cube;
}
}
using CubeRef = std::shared_ptr<const ColorLut::Cube>;
typedef struct { GstVideoFilter parent; std::atomic<CubeRef> *cube; } LiveForgeLut;
typedef struct { GstVideoFilterClass parent; } LiveForgeLutClass;
G_DEFINE_TYPE(LiveForgeLut, live_forge_lut, GST_TYPE_VIDEO_FILTER)
static GstFlowReturn lutFrame(GstVideoFilter *filter, GstVideoFrame *frame) {
    const auto cube = reinterpret_cast<LiveForgeLut *>(filter)->cube->load();
    if (!cube || GST_VIDEO_FRAME_FORMAT(frame) != GST_VIDEO_FORMAT_BGRA)
        return GST_FLOW_OK;
    auto *data = static_cast<guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(frame,0));
    const int stride = GST_VIDEO_FRAME_PLANE_STRIDE(frame,0);
    for (int y = 0; y < GST_VIDEO_FRAME_HEIGHT(frame); ++y) {
        auto *pixel = data + y*stride;
        for (int x = 0; x < GST_VIDEO_FRAME_WIDTH(frame); ++x, pixel += 4) {
            const auto rgb = cube->sample(pixel[2]/255.f, pixel[1]/255.f, pixel[0]/255.f);
            for (int c = 0; c < 3; ++c) pixel[2-c] = guint8(std::clamp(rgb[c],0.f,1.f)*255.f+.5f);
            // Straight alpha is retained exactly.
        }
    }
    return GST_FLOW_OK;
}
static GstCaps *lutCaps(GstBaseTransform *transform, GstPadDirection, GstCaps *caps, GstCaps *filter)
{
    // An inactive LUT leaves the native scene format in place. An active LUT
    // needs packed RGB and straight alpha for per-pixel grading.
    auto *supported = gst_caps_ref(caps);
    if (reinterpret_cast<LiveForgeLut *>(transform)->cube->load()) {
        auto *bgra = gst_caps_from_string("video/x-raw,format=BGRA");
        gst_caps_unref(supported);
        supported = gst_caps_intersect_full(caps, bgra, GST_CAPS_INTERSECT_FIRST);
        gst_caps_unref(bgra);
    }
    if (!filter)
        return supported;
    auto *filtered = gst_caps_intersect_full(filter, supported, GST_CAPS_INTERSECT_FIRST);
    gst_caps_unref(supported);
    return filtered;
}
static void lutFinalize(GObject *object) {
    delete reinterpret_cast<LiveForgeLut *>(object)->cube;
    G_OBJECT_CLASS(live_forge_lut_parent_class)->finalize(object);
}
static void live_forge_lut_class_init(LiveForgeLutClass *klass) {
    G_OBJECT_CLASS(klass)->finalize = lutFinalize;
    GST_BASE_TRANSFORM_CLASS(klass)->transform_caps = lutCaps;
    GST_VIDEO_FILTER_CLASS(klass)->transform_frame_ip = lutFrame;
    auto *caps = gst_caps_from_string(GST_VIDEO_CAPS_MAKE(GST_VIDEO_FORMATS_ALL));
    auto *element = GST_ELEMENT_CLASS(klass);
    for (auto direction : {GST_PAD_SINK, GST_PAD_SRC})
        gst_element_class_add_pad_template(element, gst_pad_template_new(direction == GST_PAD_SINK ? "sink" : "src", direction, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
    gst_element_class_set_static_metadata(element,"LiveForge 3D LUT","Filter/Effect/Video","Trilinear SDR .cube grading with alpha preservation","LiveForge contributors");
}
static void live_forge_lut_init(LiveForgeLut *self) {
    self->cube = new std::atomic<CubeRef>;
    gst_base_transform_set_in_place(GST_BASE_TRANSFORM(self), TRUE);
    gst_base_transform_set_passthrough(GST_BASE_TRANSFORM(self), TRUE);
}
namespace ColorLut {
bool registerElement() { return gst_element_register(nullptr,"lfcubelut",GST_RANK_NONE,live_forge_lut_get_type()); }
void configure(GstElement *element, CubeRef cube) {
    if (!element || !G_TYPE_CHECK_INSTANCE_TYPE(element, live_forge_lut_get_type()))
        return;
    auto *lut = reinterpret_cast<LiveForgeLut *>(element);
    const bool enabled = bool(cube);
    const auto previous = lut->cube->exchange(std::move(cube));
    if (enabled != bool(previous)) {
        auto *transform = GST_BASE_TRANSFORM(element);
        gst_base_transform_set_passthrough(transform, !enabled);
        gst_base_transform_reconfigure_src(transform);
        gst_base_transform_reconfigure_sink(transform);
    }
}
}
