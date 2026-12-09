#include "input_framing.h"
#include <initializer_list>
#include <gst/video/gstvideofilter.h>
#include <gst/video/video-converter.h>

namespace {
struct Crop {
    int left, top, width, height;
    bool operator==(const Crop &) const = default;
};
struct Framing {
    GstVideoFilter parent;
    Crop requested, active;
    GstVideoConverter *converter;
};
struct FramingClass { GstVideoFilterClass parent; };
G_DEFINE_TYPE(Framing, framing, GST_TYPE_VIDEO_FILTER)

void resetConverter(Framing *self)
{
    g_clear_pointer(&self->converter, gst_video_converter_free);
}

GstFlowReturn render(GstVideoFilter *filter, GstVideoFrame *input, GstVideoFrame *output)
{
    auto *self = reinterpret_cast<Framing *>(filter);
    GST_OBJECT_LOCK(self);
    const Crop crop = self->requested;
    GST_OBJECT_UNLOCK(self);
    if (crop.width == GST_VIDEO_FRAME_WIDTH(input) && crop.height == GST_VIDEO_FRAME_HEIGHT(input))
        return gst_video_frame_copy(output, input) ? GST_FLOW_OK : GST_FLOW_ERROR;
    if (!self->converter || !(self->active == crop)) {
        resetConverter(self);
        auto *config = gst_structure_new("framing", GST_VIDEO_CONVERTER_OPT_SRC_X, G_TYPE_INT, crop.left,
            GST_VIDEO_CONVERTER_OPT_SRC_Y, G_TYPE_INT, crop.top, GST_VIDEO_CONVERTER_OPT_SRC_WIDTH, G_TYPE_INT, crop.width,
            GST_VIDEO_CONVERTER_OPT_SRC_HEIGHT, G_TYPE_INT, crop.height, nullptr);
        self->converter = gst_video_converter_new(&filter->in_info, &filter->out_info, config);
        if (!self->converter) return GST_FLOW_ERROR;
        self->active = crop;
    }
    gst_video_converter_frame(self->converter, input, output);
    return GST_FLOW_OK;
}

void framing_class_init(FramingClass *klass)
{
    auto *filter = GST_VIDEO_FILTER_CLASS(klass);
    filter->transform_frame = render;
    filter->set_info = +[](GstVideoFilter *filter, GstCaps *, GstVideoInfo *, GstCaps *, GstVideoInfo *) -> gboolean {
        resetConverter(reinterpret_cast<Framing *>(filter));
        return TRUE;
    };
    G_OBJECT_CLASS(klass)->finalize = +[](GObject *object) {
        resetConverter(reinterpret_cast<Framing *>(object));
        G_OBJECT_CLASS(framing_parent_class)->finalize(object);
    };
    auto *element = GST_ELEMENT_CLASS(klass);
    auto *caps = gst_caps_from_string("video/x-raw,format=(string){I420,BGRA},width=1920,height=1080");
    for (auto direction : {GST_PAD_SRC, GST_PAD_SINK})
        gst_element_class_add_pad_template(element, gst_pad_template_new(direction == GST_PAD_SRC ? "src" : "sink",
            direction, GST_PAD_ALWAYS, caps));
    gst_caps_unref(caps);
    gst_element_class_set_static_metadata(element, "LiveForge input framing", "Filter/Video",
        "Apply pan and zoom without changing the negotiated frame size", "LiveForge contributors");
}

void framing_init(Framing *self)
{
    self->requested = {0, 0, 1920, 1080};
    gst_base_transform_set_passthrough(GST_BASE_TRANSFORM(self), TRUE);
}
}

bool InputFraming::registerElement()
{
    return gst_element_register(nullptr, "lfinputframing", GST_RANK_NONE, framing_get_type());
}

void InputFraming::setCrop(GstElement *element, int left, int top, int width, int height)
{
    auto *self = reinterpret_cast<Framing *>(element);
    GST_OBJECT_LOCK(self);
    self->requested = {left, top, width, height};
    GST_OBJECT_UNLOCK(self);
    gst_base_transform_set_passthrough(GST_BASE_TRANSFORM(self), width == 1920 && height == 1080);
}
