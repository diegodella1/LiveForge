#include "guest_return.h"
#include "media_caps.h"

#include <QFile>
#include <gst/app/gstappsrc.h>

GuestReturn::~GuestReturn()
{
    stop();
}

bool GuestReturn::start(GstDevice *device, const QString &probePath)
{
    stop();
    auto *output = device ? gst_device_create_element(device, nullptr)
                          : gst_element_factory_make("filesink", nullptr);
    if (!output || (!device && probePath.isEmpty())) {
        if (output)
            gst_object_unref(output);
        state_ = State::Error;
        return false;
    }
    if (!device)
        g_object_set(output, "location", QFile::encodeName(probePath).constData(), nullptr);
    for (const auto *property : {"sync", "async"}) {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(output), property))
            g_object_set(output, property, FALSE, nullptr);
    }

    GError *error = nullptr;
    pipeline_ = gst_parse_launch(qPrintable(QStringLiteral(
        "audiomixer name=mix force-live=true ignore-inactive-pads=true min-upstream-latency=30000000 "
        "! audioconvert ! %1,format=S16LE ! level name=return_level interval=100000000 "
        "! audioconvert ! audioresample name=return_output "
        "audiotestsrc is-live=true wave=silence samplesperbuffer=480 ! %1,format=S16LE ! mix."
    ).arg(LiveForgeMedia::audio)), &error);
    if (error || !pipeline_ || !gst_bin_add(GST_BIN(pipeline_), output)) {
        g_clear_error(&error);
        gst_object_unref(output);
        stop(State::Error);
        return false;
    }
    mixer_ = gst_bin_get_by_name(GST_BIN(pipeline_), "mix");
    auto *converter = gst_bin_get_by_name(GST_BIN(pipeline_), "return_output");
    const bool linked = mixer_ && converter && gst_element_link(converter, output);
    if (converter)
        gst_object_unref(converter);
    if (device) {
        // Retimestamp the forwarded inputs with a clock that runs independently of playback.
        // A device clock tied to rendered samples can leave the live mixer feeding silence.
        auto *clock = gst_system_clock_obtain();
        gst_pipeline_use_clock(GST_PIPELINE(pipeline_), clock);
        gst_object_unref(clock);
    }
    if (!linked || gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        stop(State::Error);
        return false;
    }
    opening_.start();
    state_ = State::Starting;
    return true;
}

void GuestReturn::stop(State state)
{
    if (pipeline_) {
        gst_element_set_state(pipeline_, GST_STATE_NULL);
        for (auto &input : inputs_)
            removeInput(input);
        inputs_.clear();
        if (mixer_)
            gst_object_unref(mixer_);
        gst_object_unref(pipeline_);
    }
    pipeline_ = nullptr;
    mixer_ = nullptr;
    opening_.invalidate();
    state_ = state;
}

void GuestReturn::removeInput(Input &input)
{
    if (input.probe)
        gst_pad_remove_probe(input.tap, input.probe);
    gst_element_set_state(input.source, GST_STATE_NULL);
    gst_element_set_state(input.converter, GST_STATE_NULL);
    if (input.mixerPad) {
        gst_element_release_request_pad(mixer_, input.mixerPad);
        gst_object_unref(input.mixerPad);
    }
    gst_bin_remove_many(GST_BIN(pipeline_), input.source, input.converter, nullptr);
    gst_object_unref(input.tap);
}

bool GuestReturn::addInput(int slot, GstPad *tap)
{
    auto *source = gst_element_factory_make("appsrc", nullptr);
    auto *converter = gst_element_factory_make("audioconvert", nullptr);
    if (!source || !converter) {
        if (source)
            gst_object_unref(source);
        if (converter)
            gst_object_unref(converter);
        gst_object_unref(tap);
        return false;
    }
    g_object_set(source, "format", GST_FORMAT_TIME, "is-live", TRUE, "do-timestamp", TRUE,
                 "block", FALSE, "emit-signals", FALSE, "min-latency", gint64(0),
                 "max-bytes", guint64(0), "max-buffers", guint64(10),
                 "leaky-type", GST_APP_LEAKY_TYPE_DOWNSTREAM, nullptr);
    gst_bin_add_many(GST_BIN(pipeline_), source, converter, nullptr);
    Input input{source, converter, gst_element_request_pad_simple(mixer_, "sink_%u"), tap};
    auto *converted = gst_element_get_static_pad(converter, "src");
    const bool linked = input.mixerPad && gst_element_link(source, converter)
                     && gst_pad_link(converted, input.mixerPad) == GST_PAD_LINK_OK;
    gst_object_unref(converted);
    if (!linked || !gst_element_sync_state_with_parent(converter) || !gst_element_sync_state_with_parent(source)) {
        removeInput(input);
        return false;
    }
    input.probe = gst_pad_add_probe(tap, GST_PAD_PROBE_TYPE_BUFFER,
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
        }, gst_object_ref(source), +[](gpointer data) { gst_object_unref(data); });
    inputs_.insert(slot, input);
    return true;
}

void GuestReturn::updateSources(const QMap<int, GstElement *> &sources)
{
    if (!pipeline_)
        return;
    for (auto it = inputs_.begin(); it != inputs_.end();) {
        auto *parent = gst_pad_get_parent_element(it->tap);
        const bool sameSource = parent && parent == sources.value(it.key());
        if (parent)
            gst_object_unref(parent);
        if (sameSource) {
            ++it;
        } else {
            removeInput(it.value());
            it = inputs_.erase(it);
        }
    }
    for (auto it = sources.cbegin(); it != sources.cend(); ++it) {
        if (inputs_.contains(it.key()))
            continue;
        auto *tap = gst_element_get_static_pad(it.value(), "src");
        if (!tap || !addInput(it.key(), tap)) {
            stop(State::Error);
            break;
        }
    }
}

bool GuestReturn::poll()
{
    if (!pipeline_)
        return false;
    const auto previous = state_;
    auto *bus = gst_element_get_bus(pipeline_);
    bool failed = false;
    while (auto *message = gst_bus_pop(bus)) {
        const auto type = GST_MESSAGE_TYPE(message);
        const auto *details = gst_message_get_structure(message);
        if (type == GST_MESSAGE_LATENCY)
            gst_bin_recalculate_latency(GST_BIN(pipeline_));
        if (state_ == State::Starting && details && gst_structure_has_name(details, "level")) {
            state_ = State::Sending;
            opening_.invalidate();
        }
        failed = type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS;
        gst_message_unref(message);
        if (failed)
            break;
    }
    gst_object_unref(bus);
    if (failed || (opening_.isValid() && opening_.hasExpired(5000)))
        stop(State::Error);
    return previous != state_;
}
