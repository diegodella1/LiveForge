#include "studio.h"
#include "canvas_finish.h"
#include "media_caps.h"
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>
#include <gst/app/gstappsink.h>
#include <gst/base/gstbasetransform.h>
#include <gst/video/video.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
struct CanvasAlphaStrip {
    GstBaseTransform parent;
    GstVideoInfo alpha;
    GstVideoInfo opaque;
    bool reportedMode;
    bool pooledCopy;
};
struct CanvasAlphaStripClass { GstBaseTransformClass parent; };

G_DEFINE_TYPE(CanvasAlphaStrip, canvas_alpha_strip, GST_TYPE_BASE_TRANSFORM)

GstFlowReturn copyCanvasYuvPlanes(const CanvasAlphaStrip &strip, GstBuffer *input, GstBuffer *output)
{
    GstVideoFrame source;
    if (!gst_video_frame_map(&source, &strip.alpha, input, GST_MAP_READ))
        return GST_FLOW_ERROR;
    GstVideoFrame destination;
    if (!gst_video_frame_map(&destination, &strip.opaque, output, GST_MAP_WRITE)) {
        gst_video_frame_unmap(&source);
        return GST_FLOW_ERROR;
    }
    for (guint plane = 0; plane < 3; ++plane) {
        const auto *from = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&source, plane));
        auto *to = static_cast<guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&destination, plane));
        const auto width = GST_VIDEO_FRAME_COMP_WIDTH(&destination, plane);
        const auto height = GST_VIDEO_FRAME_COMP_HEIGHT(&destination, plane);
        for (gint row = 0; row < height; ++row)
            std::memcpy(to + row * GST_VIDEO_FRAME_PLANE_STRIDE(&destination, plane),
                        from + row * GST_VIDEO_FRAME_PLANE_STRIDE(&source, plane), width);
    }
    gst_video_frame_unmap(&destination);
    gst_video_frame_unmap(&source);
    return GST_FLOW_OK;
}

GstFlowReturn stripCanvasAlpha(GstBaseTransform *transform, GstBuffer *input, GstBuffer **output)
{
    auto *strip = reinterpret_cast<CanvasAlphaStrip *>(transform);
    if (strip->pooledCopy)
        return GST_BASE_TRANSFORM_CLASS(canvas_alpha_strip_parent_class)->prepare_output_buffer(transform, input, output);
    const auto *meta = gst_buffer_get_video_meta(input);
    bool sharedLayout = gst_buffer_get_size(input) >= strip->alpha.size
        && (!meta || (meta->format == GST_VIDEO_FORMAT_A420 && meta->n_planes == 4));
    for (guint plane = 0; plane < 3; ++plane) {
        const auto offset = meta ? meta->offset[plane] : strip->alpha.offset[plane];
        const auto stride = meta ? meta->stride[plane] : strip->alpha.stride[plane];
        sharedLayout = sharedLayout && offset == strip->opaque.offset[plane] && stride == strip->opaque.stride[plane];
    }
    if (sharedLayout) {
        *output = gst_buffer_copy_region(input, GST_BUFFER_COPY_MEMORY, 0, strip->opaque.size);
        if (*output) {
            // Keep the compositor from recycling its buffer while Program reads the shared planes.
            gst_buffer_add_parent_buffer_meta(*output, input);
            gst_buffer_copy_into(*output, input, GstBufferCopyFlags(GST_BUFFER_COPY_FLAGS | GST_BUFFER_COPY_TIMESTAMPS), 0, -1);
            if (!strip->reportedMode) {
                strip->reportedMode = true;
                qInfo() << "Canvas shares opaque YUV output planes";
            }
            return GST_FLOW_OK;
        }
    }

    // Nonstandard strides use a row copy into a canonical I420 buffer.
    auto *buffer = gst_buffer_new_allocate(nullptr, strip->opaque.size, nullptr);
    if (!buffer || copyCanvasYuvPlanes(*strip, input, buffer) != GST_FLOW_OK) {
        gst_clear_buffer(&buffer);
        return GST_FLOW_ERROR;
    }
    gst_buffer_copy_into(buffer, input, GstBufferCopyFlags(GST_BUFFER_COPY_FLAGS | GST_BUFFER_COPY_TIMESTAMPS), 0, -1);
    *output = buffer;
    return GST_FLOW_OK;
}

void canvas_alpha_strip_class_init(CanvasAlphaStripClass *klass)
{
    static GstStaticPadTemplate sink = GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
        GST_STATIC_CAPS(GST_VIDEO_CAPS_MAKE("A420")));
    static GstStaticPadTemplate src = GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS,
        GST_STATIC_CAPS(GST_VIDEO_CAPS_MAKE("I420")));
    auto *element = GST_ELEMENT_CLASS(klass);
    gst_element_class_add_static_pad_template(element, &sink);
    gst_element_class_add_static_pad_template(element, &src);
    gst_element_class_set_static_metadata(element, "LiveForge canvas alpha strip", "Filter/Video",
        "Shares the YUV planes of a canvas rendered over an opaque backdrop", "LiveForge");
    auto *transform = GST_BASE_TRANSFORM_CLASS(klass);
    transform->transform_caps = +[](GstBaseTransform *, GstPadDirection direction, GstCaps *caps, GstCaps *filter) {
        GstCaps *output;
        if (gst_caps_is_any(caps)) {
            output = gst_static_caps_get(direction == GST_PAD_SINK ? &src.static_caps : &sink.static_caps);
        } else {
            output = gst_caps_copy(caps);
            for (guint i = 0; i < gst_caps_get_size(output); ++i)
                gst_structure_set(gst_caps_get_structure(output, i), "format", G_TYPE_STRING,
                    direction == GST_PAD_SINK ? "I420" : "A420", nullptr);
        }
        if (!filter)
            return output;
        auto *filtered = gst_caps_intersect_full(filter, output, GST_CAPS_INTERSECT_FIRST);
        gst_caps_unref(output);
        return filtered;
    };
    transform->set_caps = +[](GstBaseTransform *element, GstCaps *in, GstCaps *out) -> gboolean {
        auto *strip = reinterpret_cast<CanvasAlphaStrip *>(element);
        return gst_video_info_from_caps(&strip->alpha, in) && gst_video_info_from_caps(&strip->opaque, out)
            && strip->alpha.width == strip->opaque.width && strip->alpha.height == strip->opaque.height;
    };
    transform->get_unit_size = +[](GstBaseTransform *, GstCaps *caps, gsize *size) -> gboolean {
        GstVideoInfo info;
        if (!gst_video_info_from_caps(&info, caps))
            return FALSE;
        *size = info.size;
        return TRUE;
    };
    transform->decide_allocation = +[](GstBaseTransform *element, GstQuery *query) -> gboolean {
        const auto *strip = reinterpret_cast<const CanvasAlphaStrip *>(element);
        if (strip->pooledCopy && gst_query_get_n_allocation_pools(query) == 0) {
            GstCaps *caps = nullptr;
            gst_query_parse_allocation(query, &caps, nullptr);
            if (!caps)
                return FALSE;
            auto *pool = gst_video_buffer_pool_new();
            auto *config = gst_buffer_pool_get_config(pool);
            const auto size = guint(strip->opaque.size);
            gst_buffer_pool_config_set_params(config, caps, size, 0, 0);
            const bool configured = gst_buffer_pool_set_config(pool, config);
            if (configured)
                gst_query_add_allocation_pool(query, pool, size, 0, 0);
            gst_object_unref(pool);
            if (!configured)
                return FALSE;
        }
        return GST_BASE_TRANSFORM_CLASS(canvas_alpha_strip_parent_class)->decide_allocation(element, query);
    };
    transform->prepare_output_buffer = stripCanvasAlpha;
    transform->transform = +[](GstBaseTransform *element, GstBuffer *input, GstBuffer *output) {
        auto &strip = *reinterpret_cast<CanvasAlphaStrip *>(element);
        if (!strip.pooledCopy)
            return GST_FLOW_OK;
        if (!strip.reportedMode) {
            strip.reportedMode = true;
            qInfo() << "Canvas alpha strip copies YUV into reusable output buffers";
        }
        return copyCanvasYuvPlanes(strip, input, output);
    };
}

void canvas_alpha_strip_init(CanvasAlphaStrip *strip)
{
    strip->reportedMode = false;
    strip->pooledCopy = qEnvironmentVariableIntValue("LIVEFORGE_TEST_POOL_CANVAS_YUV") == 1;
    gst_base_transform_set_in_place(GST_BASE_TRANSFORM(strip), FALSE);
    gst_base_transform_set_qos_enabled(GST_BASE_TRANSFORM(strip), TRUE);
}

QByteArray name(const char *prefix, int slot) { return QByteArray(prefix) + QByteArray::number(slot); }
QVariantMap defaults(int source) {
    return {{"source", source}, {"x", 0.0}, {"y", 0.0}, {"scale", 100.0}, {"opacity", 100.0},
            {"left", 0.0}, {"right", 0.0}, {"top", 0.0}, {"bottom", 0.0}, {"visible", true},
            {"cornerRadius", 0.0}, {"borderWidth", 0.0}, {"borderColor", "#ffffff"},
            {"shadowOpacity", 0.0}, {"shadowX", 3.0}, {"shadowY", 3.0}, {"depth", 0.0}};
}
constexpr std::array cameraOptions{
    "cameraPanX", "cameraPanY", "cameraZoom", "cameraDurationMs"
};
constexpr std::array cameraDefaults{0.0, 0.0, 100.0, 1000.0};
constexpr std::array cameraMinimum{-50.0, -50.0, 100.0, 250.0};
constexpr std::array cameraMaximum{50.0, 50.0, 160.0, 10000.0};

bool boundedOption(const QVariantMap &layer, const char *key, double minimum, double maximum)
{
    if (!layer.contains(key))
        return true;
    bool ok = false;
    const double value = layer.value(key).toDouble(&ok);
    return ok && value >= minimum && value <= maximum;
}
GstElement *find(GstElement *owner, const QByteArray &key) {
    return owner ? gst_bin_get_by_name(GST_BIN(owner), key.constData()) : nullptr;
}

QSize canvasScaleSize(QSize source, double scale)
{
    const int width = int(std::ceil(1920 * scale));
    const int height = int(std::ceil(1080 * scale));
    // Choose a size tier above the displayed rectangle so small edits do not renegotiate.
    while (source.width() / 2 >= width && source.height() / 2 >= height)
        source = QSize((source.width() / 2 + 1) & ~1, (source.height() / 2 + 1) & ~1);
    return source;
}

void unlinkRequested(GstElement *bin, const char *padName) {
    auto *pad = gst_element_get_static_pad(bin, padName);
    if (!pad) return;
    if (auto *peer = gst_pad_get_peer(pad)) {
        auto *owner = gst_pad_get_parent_element(peer);
        if (GST_PAD_DIRECTION(pad) == GST_PAD_SINK) gst_pad_unlink(peer, pad);
        else gst_pad_unlink(pad, peer);
        if (owner) { gst_element_release_request_pad(owner, peer); gst_object_unref(owner); }
        gst_object_unref(peer);
    }
    gst_object_unref(pad);
}
}

GstElement *Studio::canvasOwner(int slot) const {
    const auto *input = mediaInput(slot);
    return input ? input->bin : slot >= 0 && (slot < 5 || sceneIndex(slot) >= 0) ? pipeline_ : nullptr;
}

bool Studio::validInputGraph(const SceneEntries &scenes, const QVariantMap &canvases) const {
    QSet<int> active, done;
    const auto visit = [&](const auto &self, int slot) -> bool {
        if (active.contains(slot)) return false;
        if (done.contains(slot)) return true;
        active.insert(slot);
        const int scene = sceneIndex(slot);
        if (scene >= 0 && !scenes[scene].id.isEmpty()) {
            for (int i = 0; i < sceneBranchCount; ++i) {
                int child = scenes[scene].layerAt(i).source;
                if (child >= 0 && !self(self, child)) return false;
            }
        }
        const auto layers = canvases.value(QString::number(slot)).toList();
        for (int i = 1; i < layers.size(); ++i)
            if (!self(self, layers[i].toMap().value("source", -1).toInt())) return false;
        active.remove(slot); done.insert(slot); return true;
    };
    for (int slot : sceneSlots) if (!visit(visit, slot)) return false;
    for (auto it = canvases.cbegin(); it != canvases.cend(); ++it) {
        bool ok = false; const int slot = it.key().toInt(&ok);
        const auto layers = it.value().toList();
        if (!ok || layers.isEmpty() || layers.size() > 11 || !visit(visit, slot)) return false;
        for (qsizetype index = 0; index < layers.size(); ++index) {
            const auto layer = layers[index].toMap();
            for (const auto *key : {"x", "y", "scale", "opacity", "left", "right", "top", "bottom"}) {
                const double v = layer.value(key, defaults(slot).value(key)).toDouble();
                if (!std::isfinite(v) || v < (QByteArray(key) == "x" || QByteArray(key) == "y" ? -200 : 0) || v > 400) return false;
            }
            if (layer.value("scale", 100).toDouble() < 1 || layer.value("opacity", 100).toDouble() > 100
                || layer.value("left").toDouble() + layer.value("right").toDouble() > 95
                || layer.value("top").toDouble() + layer.value("bottom").toDouble() > 95
                || !CanvasFinish::fromLayer(layer).valid() || !boundedOption(layer, "depth", 0, 100)) return false;
            for (size_t option = 0; option < cameraOptions.size(); ++option) {
                const auto *key = cameraOptions[option];
                if ((index != 0 && layer.contains(key))
                    || !boundedOption(layer, key, cameraMinimum[option], cameraMaximum[option])) return false;
            }
        }
    }
    return true;
}

bool Studio::usesInputCamera(const QVariantMap &canvases)
{
    for (const auto &canvas : canvases) {
        const auto layers = canvas.toList();
        for (const auto &entry : layers)
            if (entry.toMap().value("depth").toDouble() != 0)
                return true;
        if (layers.isEmpty())
            continue;
        const auto base = layers.first().toMap();
        for (size_t i = 0; i < cameraOptions.size(); ++i)
            if (base.value(cameraOptions[i], cameraDefaults[i]).toDouble() != cameraDefaults[i])
                return true;
    }
    return false;
}

bool Studio::canvasReferences(int slot) const {
    for (auto it = inputCanvases_.cbegin(); it != inputCanvases_.cend(); ++it) {
        const auto layers = it.value().toList();
        for (int i = 1; i < layers.size(); ++i)
            if (layers[i].toMap().value("source").toInt() == slot) return true;
    }
    return false;
}

bool Studio::editInputLayer(int slot, int index, const QVariantMap &changes) {
    if (!canvasOwner(slot) || (mediaInput(slot) && mediaInput(slot)->audioOnly)) return false;
    auto layers = inputCanvases_.value(QString::number(slot)).toList();
    if (layers.isEmpty()) layers.append(defaults(slot));
    if (index == -1) {
        if (layers.size() >= 11) { report(tr("Each input supports up to 10 overlay layers.")); return false; }
        index = int(layers.size()); layers.append(defaults(changes.value("source", -1).toInt()));
    }
    if (index < 0 || index >= layers.size()) return false;
    auto layer = layers[index].toMap();
    const auto supported = defaults(slot);
    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
        if (supported.contains(it.key()) || (index == 0 && std::any_of(cameraOptions.begin(), cameraOptions.end(),
                [&](const char *key) { return it.key() == QLatin1String(key); })))
            layer.insert(it.key(), it.value());
    const int source = index == 0 ? slot : layer.value("source", -1).toInt();
    if (!sceneSourceAvailable(source) || (mediaInput(source) && mediaInput(source)->audioOnly)) {
        report(tr("Choose a loaded visual input for this layer.")); return false;
    }
    layer.insert("source", source); layers[index] = layer;
    return updateInputCanvasLayers(slot, layers);
}

bool Studio::setInputCanvasLayers(int slot, const QVariantList &layers)
{
    if (!canvasOwner(slot) || layers.isEmpty() || layers.first().toMap().value("source", -1).toInt() != slot)
        return false;
    for (const auto &entry : layers) {
        const int source = entry.toMap().value("source", -1).toInt();
        const auto *input = mediaInput(source);
        if (!sceneSourceAvailable(source) || (input && input->audioOnly)) {
            report(tr("Choose a loaded visual input for this layer."));
            return false;
        }
    }
    return updateInputCanvasLayers(slot, layers);
}

bool Studio::updateInputCanvasLayers(int slot, const QVariantList &layers)
{
    auto proposed = inputCanvases_; proposed.insert(QString::number(slot), layers);
    if (!validInputGraph(scenes_, proposed)) { report(tr("Invalid transform or circular input/scene reference.")); return false; }
    const auto previous = inputCanvases_;
    inputCanvases_ = proposed;
    refreshInputCanvases();
    auto *connected = find(canvasOwner(slot), name("canvas_mix_", slot));
    if (!connected) { inputCanvases_ = previous; refreshInputCanvases(); return false; }
    gst_object_unref(connected);
    emit inputCanvasesChanged();
    updateSceneActivity(); updateMix(mixAmount_);
    return true;
}

void Studio::removeInputLayer(int slot, int index) {
    auto layers = inputCanvases_.value(QString::number(slot)).toList();
    if (index < 1 || index >= layers.size()) return;
    layers.removeAt(index); inputCanvases_.insert(QString::number(slot), layers);
    refreshInputCanvases(); emit inputCanvasesChanged(); updateSceneActivity(); updateMix(mixAmount_);
}
void Studio::resetInputCanvas(int slot) {
    const auto feed = canvasFeed(slot);
    disconnectInputCanvas(slot); inputCanvases_.remove(QString::number(slot));
    inputCameraMoves_.remove(slot);
    if (feed != canvasFeed(slot) && canvasReferences(slot))
        refreshInputCanvases();
    emit inputCanvasesChanged(); updateSceneActivity(); updateMix(mixAmount_);
}

bool Studio::ensureInputTap(int slot) {
    auto *owner = canvasOwner(slot);
    if (!owner) return false;
    if (auto *input = mediaInput(slot))
        setFullVideoEnabled(*input, true);
    if (auto *existing = find(owner, name("canvas_tap_", slot))) { gst_object_unref(existing); return true; }
    const auto teeName = mediaInput(slot) ? QByteArray("image") : sceneIndex(slot) >= 0
        ? name("scene_video_", sceneIndex(slot)) : name("s", slot);
    auto *tee = find(owner, teeName);
    if (!tee) return false;
    const auto graph = QStringLiteral("queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ! intervideosink channel=lf-canvas-%1 sync=false async=false").arg(slot).toUtf8();
    GError *error = nullptr;
    auto *tap = gst_parse_bin_from_description(graph.constData(), TRUE, &error);
    if (error) { g_error_free(error); if (tap) gst_object_unref(tap); gst_object_unref(tee); return false; }
    gst_object_set_name(GST_OBJECT(tap), name("canvas_tap_", slot).constData());
    gst_bin_add(GST_BIN(owner), tap);
    // Activate before linking: a live tee pushing into an inactive pad can stop
    // the producer with GST_FLOW_FLUSHING, freezing the entire input.
    const bool ok = gst_element_sync_state_with_parent(tap) && gst_element_link(tee, tap);
    gst_object_unref(tee);
    if (!ok) { unlinkRequested(tap, "sink"); gst_element_set_state(tap, GST_STATE_NULL); gst_bin_remove(GST_BIN(owner), tap); }
    return ok;
}

void Studio::disconnectInputCanvas(int slot) {
    canvasGeometry_.remove(slot);
    canvasFullVideoSources_.remove(slot);
    auto *owner = canvasOwner(slot);
    auto *canvas = find(owner, name("canvas_mix_", slot));
    if (!canvas) return;
    if (auto *selector = find(owner, name("canvas_output_", slot))) {
        auto *pad = gst_element_get_static_pad(selector, "sink_0");
        g_object_set(selector, "active-pad", pad, nullptr);
        gst_object_unref(pad); gst_object_unref(selector);
    }
    unlinkRequested(canvas, "sink");
    gst_element_set_state(canvas, GST_STATE_NULL);
    unlinkRequested(canvas, "src");
    gst_bin_remove(GST_BIN(owner), canvas); gst_object_unref(canvas);
    canvasStructures_.remove(slot);
}

bool Studio::useNativeBrowserCanvas()
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_NATIVE_BROWSER_CANVAS", &overridden);
    return !overridden || setting == 1;
}

bool Studio::useCompactBrowserCanvas()
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_COMPACT_BROWSER_CANVAS", &overridden);
    return useNativeBrowserCanvas() && (!overridden || setting == 1);
}

bool Studio::usePlanarCanvas() const
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_A420", &overridden);
    return overridden ? setting == 1 : videoRate_ == 60;
}

bool Studio::registerCanvasAlphaStrip()
{
    static const bool registered = gst_element_register(nullptr, "lfcanvasalphastrip", GST_RANK_NONE,
                                                          canvas_alpha_strip_get_type());
    return registered;
}

bool Studio::usePlanarCompactBrowserCanvas() const
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_COMPACT_BROWSER_A420", &overridden);
    return overridden ? setting == 1 : usePlanarCanvas();
}

Studio::CanvasFeed Studio::canvasFeed(int slot) const
{
    const auto *input = mediaInput(slot);
    const auto key = QString::number(slot);
    if (!input || input->videoDelayMs || inputCanvases_.contains(key))
        return CanvasFeed::Standard;
    if (inputFraming_.value(key).toMap().value("zoom", 1.0).toDouble() != 1.0)
        return CanvasFeed::Standard;
    if (input->web)
        return useNativeBrowserCanvas() ? CanvasFeed::Browser : CanvasFeed::Standard;
    if (input->decoder && !input->hasAlpha()) {
        if (auto *compact = find(input->decoder, "compact_file_pixels")) {
            gst_object_unref(compact);
            return CanvasFeed::File;
        }
    }
    return CanvasFeed::Standard;
}

void Studio::refreshInputCanvases() {
    if (!pipeline_) return;
    for (auto it = inputCanvases_.cbegin(); it != inputCanvases_.cend(); ++it)
        applyInputCanvas(it.key().toInt());
    if (inputViewerSlot_ >= 0) ensureInputTap(inputViewerSlot_);
}

void Studio::applyInputCanvas(int slot) {
    auto *owner = canvasOwner(slot);
    if (!owner) return;
    const auto layers = inputCanvases_.value(QString::number(slot)).toList();
    if (layers.isEmpty()) return;
    const bool prescale = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_PRESCALE") == 1;
    const bool compactBrowserFeed = useCompactBrowserCanvas();
    bool planarCanvas = !prescale && usePlanarCanvas();
    const auto camera = inputCameraMoves_.value(slot);
    const double maxCameraZoom = std::max({100.0, camera.pose.zoom, camera.to.zoom,
        layers.first().toMap().value("cameraZoom", 100).toDouble()});
    QString structure;
    QList<CanvasFeed> feeds;
    QList<int> fullVideoSources;
    QStringList feedChannels;
    QList<QSize> feedSizes;
    QList<CanvasFinish> finishes;
    QList<bool> scaleLayers;
    for (const auto &entry : layers) {
        const auto layer = entry.toMap();
        const int source = layer.value("source").toInt();
        const bool overlay = !feeds.isEmpty();
        const auto finish = CanvasFinish::fromLayer(layer);
        const bool crop = layer.value("left").toDouble() || layer.value("right").toDouble()
            || layer.value("top").toDouble() || layer.value("bottom").toDouble();
        auto feed = overlay ? canvasFeed(source) : CanvasFeed::Standard;
        const double parallax = 0.5 + layer.value("depth").toDouble() / 100;
        const double scale = layer.value("scale", 100).toDouble() / 100;
        const double zoomedScale = scale * (1 + (maxCameraZoom / 100 - 1) * parallax);
        const auto fits = [zoomedScale](QSize size) {
            return 1920 * zoomedScale <= size.width() && 1080 * zoomedScale <= size.height();
        };
        // Crop and finishing effects use the full-resolution pixel grid.
        if (finish.enabled() || crop || (feed == CanvasFeed::File && !fits(compactFileCanvasSize)))
            feed = CanvasFeed::Standard;
        else if (feed == CanvasFeed::Browser && compactBrowserFeed && fits(compactBrowserCanvasSize))
            feed = CanvasFeed::CompactBrowser;
        if (overlay && feed == CanvasFeed::Standard) {
            ensureInputTap(source);
            fullVideoSources.append(source);
        }
        const auto *input = mediaInput(source);
        planarCanvas = planarCanvas && !crop && !finish.enabled();
        QSize size(1920, 1080);
        QString channel;
        switch (feed) {
        case CanvasFeed::Standard:
            channel = QStringLiteral("lf-canvas-%1").arg(source);
            break;
        case CanvasFeed::Browser:
            channel = input->nativeBrowserCanvasChannel();
            size = BrowserRenderer::frameSize;
            break;
        case CanvasFeed::CompactBrowser:
            channel = input->compactBrowserCanvasChannel();
            size = compactBrowserCanvasSize;
            break;
        case CanvasFeed::File:
            channel = input->compactFileCanvasChannel();
            size = compactFileCanvasSize;
            break;
        }
        feeds.append(feed);
        feedSizes.append(size);
        feedChannels.append(channel);
        finishes.append(finish);
        // Crop and finishing effects use the original pixel grid.
        scaleLayers.append(prescale && overlay && !crop && !finish.enabled());
        structure += channel + (finish.shadowOpacity > 0 ? "s" : "") + (scaleLayers.back() ? "p," : ",");
    }
    if (planarCanvas)
        structure += "A420";
    auto *canvas = find(owner, name("canvas_mix_", slot));
    if (canvas && canvasStructures_.value(slot) != structure) { gst_object_unref(canvas); disconnectInputCanvas(slot); canvas = nullptr; }
    const bool newCanvas = !canvas;
    if (newCanvas) {
        const auto browserCount = feeds.count(CanvasFeed::Browser);
        if (browserCount)
            qInfo() << "Canvas browser layers at capture resolution:" << browserCount;
        const auto compactBrowserCount = feeds.count(CanvasFeed::CompactBrowser);
        if (compactBrowserCount)
            qInfo() << "Canvas browser layers at 480x270:" << compactBrowserCount;
        const auto fileCount = feeds.count(CanvasFeed::File);
        if (fileCount)
            qInfo() << "Canvas file layers at 640x360:" << fileCount;
        const auto shadowBox = [&finishes](int index) {
            return finishes[index].shadowOpacity > 0
                ? QStringLiteral(" ! videobox name=shadow_%1 border-alpha=0 ! video/x-raw,format=BGRA").arg(index) : QString{};
        };
        const auto alphaCaps = LiveForgeMedia::alphaVideoCaps(videoRate_);
        const auto outputCaps = LiveForgeMedia::videoCaps(videoRate_);
        const auto mixCaps = planarCanvas ? LiveForgeMedia::planarAlphaVideoCaps(videoRate_) : alphaCaps;
        const auto *canvasInput = mediaInput(slot);
        const bool keepsAlpha = canvasInput && canvasInput->hasAlpha();
        // Let the compositor add an opaque alpha plane for YUV base video.
        const auto baseCaps = planarCanvas && !keepsAlpha ? outputCaps : alphaCaps;
        if (planarCanvas)
            qInfo() << "Canvas mixes layers in A420";
        QString graph = QStringLiteral("queue name=base_queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
            "! valve name=base_gate drop-mode=transform-to-gap "
            "! videoconvert ! %1 ! videocrop name=crop_0%2 ! mixer.sink_0 ").arg(baseCaps, shadowBox(0));
        QString canvasConverter = QStringLiteral("videoconvert");
        if (planarCanvas && !keepsAlpha && (qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_SHARE_YUV") == 1
            || qEnvironmentVariableIntValue("LIVEFORGE_TEST_POOL_CANVAS_YUV") == 1)
            && registerCanvasAlphaStrip())
            canvasConverter = QStringLiteral("lfcanvasalphastrip");
        const bool queueBeforeConversion = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_EARLY_QUEUE") == 1;
        const bool planarBrowserFeed = usePlanarCompactBrowserCanvas();
        if (planarBrowserFeed && compactBrowserCount)
            qInfo() << "Canvas reads compact browser layers in A420";
        for (int i = 1; i < layers.size(); ++i) {
            const int source = layers[i].toMap().value("source").toInt();
            const auto *input = mediaInput(source);
            const auto size = feedSizes[i];
            const auto layerCaps = LiveForgeMedia::alphaVideoCaps(videoRate_, size.width(), size.height());
            const auto inputCaps = planarBrowserFeed && feeds[i] == CanvasFeed::CompactBrowser
                ? LiveForgeMedia::planarAlphaVideoCaps(videoRate_, size.width(), size.height())
                : input && input->hasAlpha() ? layerCaps
                : LiveForgeMedia::videoCaps(videoRate_, size.width(), size.height());
            const auto queue = QStringLiteral(" ! queue name=cv%1_l%2 max-size-buffers=2 max-size-time=0 max-size-bytes=0 leaky=downstream")
                .arg(slot).arg(i);
            const auto scaleStage = scaleLayers[i]
                ? QStringLiteral(" ! videoscale add-borders=false qos=false ! capsfilter name=prescale_%1 caps-change-mode=delayed").arg(i)
                : QString{};
            // Like the direct file input, keep the last frame when playback pauses.
            const auto timeout = feeds[i] == CanvasFeed::File ? QStringLiteral("18446744073709551615")
                                                            : QStringLiteral("1000000000");
            const auto conversion = planarCanvas ? QString{} : QStringLiteral(" ! videoconvert ! %1")
                .arg(scaleLayers[i] ? QStringLiteral("video/x-raw,format=BGRA") : layerCaps);
            graph += QStringLiteral("intervideosrc channel=%1 timeout=%2 ! %3%4%5 "
                                    "! videocrop name=crop_%6%7%8 ! mixer.sink_%6 ")
                .arg(feedChannels[i], timeout, inputCaps, (queueBeforeConversion ? queue : QString{}) + scaleStage, conversion)
                .arg(i).arg(shadowBox(i), queueBeforeConversion ? QString{} : queue);
        }
        const auto outputQueue = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_OUTPUT_QUEUE") == 1
            ? QStringLiteral("! queue name=canvas_output_queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream ")
            : QString{};
        const auto conversionQos = qEnvironmentVariableIntValue("LIVEFORGE_TEST_CANVAS_CONVERT_QOS_OFF") == 1
            ? QStringLiteral("qos=false ") : QString{};
        // Matte opaque output before dropping alpha so cutouts retain the black canvas background.
        const auto background = keepsAlpha ? QStringLiteral("transparent") : QStringLiteral("black");
        // A canvas can be attached to an already running Studio. Start with the
        // first input timestamp so it does not render from the start of the show.
        graph += QStringLiteral("compositor name=mixer background=%1 force-live=true start-time-selection=first ignore-inactive-pads=true "
                                "! %2 %3! %4 name=canvas_convert %5! %6 ! identity name=canvas_end")
            .arg(background, mixCaps, outputQueue, canvasConverter, conversionQos, keepsAlpha ? alphaCaps : outputCaps);
        GError *error = nullptr;
        canvas = gst_parse_bin_from_description(graph.toUtf8().constData(), TRUE, &error);
        if (error || !canvas) {
            report(tr("Could not create input layers: %1").arg(error ? QString::fromUtf8(error->message) : tr("Unknown media error")));
            if (error) g_error_free(error); if (canvas) gst_object_unref(canvas); return;
        }
    }
    auto *mixer = find(canvas, "mixer");
    if (newCanvas) {
        const int workers = qEnvironmentVariableIntValue("LIVEFORGE_CANVAS_BLEND_THREADS");
        if (workers > 0 && workers <= 64
            && g_object_class_find_property(G_OBJECT_GET_CLASS(mixer), "max-threads")) {
            g_object_set(mixer, "max-threads", guint(workers), nullptr);
            qInfo() << "Canvas compositor workers:" << workers;
        }
    }
    QList<CanvasLayerGeometry> geometry;
    const auto pose = camera.pose;
    for (int i = 0; i < layers.size(); ++i) {
        const auto v = layers[i].toMap();
        const double scale = v.value("scale", 100).toDouble() / 100;
        const int l = std::lround(v.value("left").toDouble() * 19.2), r = std::lround(v.value("right").toDouble() * 19.2);
        const int t = std::lround(v.value("top").toDouble() * 10.8), b = std::lround(v.value("bottom").toDouble() * 10.8);
        const auto &finish = finishes[i];
        if (scaleLayers[i]) {
            const double parallax = 0.5 + v.value("depth").toDouble() / 100;
            const auto size = canvasScaleSize(feedSizes[i], scale * (1 + (maxCameraZoom / 100 - 1) * parallax));
            auto *filter = find(canvas, name("prescale_", i));
            GstCaps *before = nullptr;
            g_object_get(filter, "caps", &before, nullptr);
            auto *after = gst_caps_new_simple("video/x-raw", "width", G_TYPE_INT, size.width(),
                "height", G_TYPE_INT, size.height(), "pixel-aspect-ratio", GST_TYPE_FRACTION, 1, 1, nullptr);
            if (!before || !gst_caps_is_equal(before, after))
                g_object_set(filter, "caps", after, nullptr);
            gst_clear_caps(&before);
            gst_caps_unref(after);
            gst_object_unref(filter);
        }
        const double cropX = feedSizes[i].width() / 1920.0;
        const double cropY = feedSizes[i].height() / 1080.0;
        const int left = int(std::lround(l * cropX)), right = int(std::lround(r * cropX));
        const int top = int(std::lround(t * cropY)), bottom = int(std::lround(b * cropY));
        auto *crop = find(canvas, name("crop_", i));
        g_object_set(crop, "left", left, "right", right, "top", top, "bottom", bottom, nullptr);
        QMargins margins;
        if (finish.shadowOpacity > 0) {
            const int sourceWidth = feedSizes[i].width();
            const int sourceHeight = feedSizes[i].height();
            margins = finish.shadowMargins(sourceWidth - left - right, sourceHeight - top - bottom);
            auto *shadow = find(canvas, name("shadow_", i));
            g_object_set(shadow, "left", -margins.left(), "right", -margins.right(),
                "top", -margins.top(), "bottom", -margins.bottom(), nullptr);
            finish.apply(shadow, margins);
            gst_object_unref(shadow);
        } else {
            finish.apply(crop);
        }
        gst_object_unref(crop);
        auto *pad = gst_element_get_static_pad(mixer, name("sink_", i).constData());
        const int marginLeft = int(std::lround(margins.left() / cropX * scale));
        const int marginRight = int(std::lround(margins.right() / cropX * scale));
        const int marginTop = int(std::lround(margins.top() / cropY * scale));
        const int marginBottom = int(std::lround(margins.bottom() / cropY * scale));
        geometry.append({double(std::lround(v.value("x").toDouble() * 19.2 + l * scale) - marginLeft),
            double(std::lround(v.value("y").toDouble() * 10.8 + t * scale) - marginTop),
            double(std::max(1, int(std::lround((1920-l-r)*scale))) + marginLeft + marginRight),
            double(std::max(1, int(std::lround((1080-t-b)*scale))) + marginTop + marginBottom), v.value("depth").toDouble()});
        placeCanvasLayer(pad, geometry.back(), pose);
        const auto *input = mediaInput(v.value("source").toInt());
        const bool visible = v.value("visible", true).toBool()
            && (!input || !input->web || (input->decoder && !input->browserFrame.isNull()));
        const double opacity = visible ? v.value("opacity", 100).toDouble() / 100 : 0.0;
        g_object_set(pad, "alpha", opacity, "zorder", guint(i), nullptr);
        if (i == 0) {
            // A transparent base still clocks the canvas, but its pixels are unused.
            auto *gate = find(canvas, "base_gate");
            g_object_set(gate, "drop", opacity == 0.0, nullptr);
            gst_object_unref(gate);
        }
        gst_object_unref(pad);
    }
    gst_object_unref(mixer);
    if (newCanvas) {
        // Negotiate the first frame using the saved crop and layer dimensions.
        gst_object_set_name(GST_OBJECT(canvas), name("canvas_mix_", slot).constData());
        if (!gst_bin_add(GST_BIN(owner), canvas)) {
            gst_object_unref(canvas);
            report(tr("Could not add the input compositor."));
            return;
        }
        gst_object_ref(canvas);
        auto *raw = find(owner, name("canvas_raw_", slot));
        if (raw) {
            auto *input = gst_element_get_static_pad(raw, "sink");
            if (!g_object_get_data(G_OBJECT(input), "liveforge-canvas-fixed-caps")) {
                // Upstream already produces fixed-size studio frames. A canvas
                // crop or shadow can renegotiate within the canvas independently.
                gst_pad_add_probe(input, GST_PAD_PROBE_TYPE_EVENT_UPSTREAM,
                    +[](GstPad *pad, GstPadProbeInfo *info, gpointer) {
                        return GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_RECONFIGURE
                            && gst_pad_has_current_caps(pad) ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
                    }, nullptr, nullptr);
                g_object_set_data(G_OBJECT(input), "liveforge-canvas-fixed-caps", GINT_TO_POINTER(1));
            }
            gst_object_unref(input);
        }
        auto *selector = find(owner, name("canvas_output_", slot));
        auto *out = selector ? gst_element_request_pad_simple(selector, "sink_%u") : nullptr;
        auto *src = gst_element_get_static_pad(canvas, "src");
        const bool ok = raw && out && gst_pad_link(src, out) == GST_PAD_LINK_OK
            && gst_element_sync_state_with_parent(canvas) && gst_element_link(raw, canvas);
        if (ok) {
            g_object_set(selector, "active-pad", out, nullptr);
            canvasStructures_.insert(slot, structure);
        } else if (out && !gst_pad_is_linked(out)) {
            gst_element_release_request_pad(selector, out);
        }
        if (src) gst_object_unref(src);
        if (out) gst_object_unref(out);
        if (raw) gst_object_unref(raw);
        if (selector) gst_object_unref(selector);
        if (!ok) {
            disconnectInputCanvas(slot);
            report(tr("Could not connect the input compositor."));
        }
    }
    if (!newCanvas || canvasStructures_.contains(slot)) {
        canvasGeometry_.insert(slot, geometry);
        canvasFullVideoSources_.insert(slot, fullVideoSources);
    }
    gst_object_unref(canvas);
}

void Studio::placeCanvasLayer(GstPad *pad, const CanvasLayerGeometry &layer, const InputCameraPose &pose)
{
    const double parallax = 0.5 + layer.depth / 100;
    const double zoom = 1 + (pose.zoom / 100 - 1) * parallax;
    g_object_set(pad, "xpos", int(std::lround(960 + (layer.x - 960) * zoom - pose.x * 19.2 * parallax)),
        "ypos", int(std::lround(540 + (layer.y - 540) * zoom - pose.y * 10.8 * parallax)),
        "width", std::max(1, int(std::lround(layer.width * zoom))),
        "height", std::max(1, int(std::lround(layer.height * zoom))), nullptr);
}

bool Studio::moveInputCamera(int slot, bool toTarget)
{
    if (!canvasGeometry_.contains(slot))
        return false;
    const auto base = inputCanvases_.value(QString::number(slot)).toList().first().toMap();
    auto &move = inputCameraMoves_[slot];
    move.from = move.pose;
    move.to = toTarget ? InputCameraPose{base.value("cameraPanX", 0).toDouble(),
        base.value("cameraPanY", 0).toDouble(), base.value("cameraZoom", 100).toDouble()} : InputCameraPose{};
    move.duration = base.value("cameraDurationMs", 1000).toInt();
    move.clock.start();
    return true;
}

bool Studio::inputCameraAtHome(int slot) const
{
    const auto move = inputCameraMoves_.constFind(slot);
    return move == inputCameraMoves_.cend()
        || (!move->clock.isValid() && move->pose.x == 0 && move->pose.y == 0 && move->pose.zoom == 100);
}

void Studio::updateInputCameraMoves()
{
    for (auto it = inputCameraMoves_.begin(); it != inputCameraMoves_.end(); ++it) {
        auto &move = it.value();
        if (!move.clock.isValid())
            continue;
        const double progress = std::min(1.0, double(move.clock.elapsed()) / move.duration);
        const double eased = progress * progress * (3 - 2 * progress);
        move.pose = {std::lerp(move.from.x, move.to.x, eased), std::lerp(move.from.y, move.to.y, eased),
            std::lerp(move.from.zoom, move.to.zoom, eased)};
        if (progress == 1)
            move.clock.invalidate();
        const auto geometry = canvasGeometry_.constFind(it.key());
        if (geometry == canvasGeometry_.cend())
            continue;
        auto *canvas = find(canvasOwner(it.key()), name("canvas_mix_", it.key()));
        auto *mixer = find(canvas, "mixer");
        if (mixer) {
            for (int i = 0; i < geometry->size(); ++i) {
                auto *pad = gst_element_get_static_pad(mixer, name("sink_", i).constData());
                placeCanvasLayer(pad, geometry->at(i), move.pose);
                gst_object_unref(pad);
            }
            gst_object_unref(mixer);
        }
        if (canvas)
            gst_object_unref(canvas);
    }
}

void Studio::watchInput(int slot) {
    if (inputViewer_ && slot == inputViewerSlot_) return;
    if (inputViewer_) { gst_element_set_state(inputViewer_, GST_STATE_NULL); gst_object_unref(inputViewer_); inputViewer_ = nullptr; }
    inputViewerSlot_ = -1;
    if (slot < 0 || !ensureInputTap(slot)) { updateSceneActivity(); return; }
    const auto graph = QStringLiteral("intervideosrc channel=lf-canvas-%1 ! videoconvert ! %2 ! appsink name=view sync=false async=false max-buffers=1 drop=true")
        .arg(slot).arg(LiveForgeMedia::alphaVideoCaps(videoRate_));
    GError *error = nullptr;
    inputViewer_ = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error) { g_error_free(error); if (inputViewer_) gst_object_unref(inputViewer_); inputViewer_ = nullptr; return; }
    inputViewerSlot_ = slot; updateSceneActivity(); gst_element_set_state(inputViewer_, GST_STATE_PLAYING);
}

QImage Studio::inputFrame(int slot) {
    if (!inputViewer_ || slot != inputViewerSlot_) return {};
    auto *sink = find(inputViewer_, "view");
    auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 0); gst_object_unref(sink);
    if (!sample) return {};
    QImage result; GstVideoInfo info; GstVideoFrame frame;
    if (gst_video_info_from_caps(&info, gst_sample_get_caps(sample)) &&
        gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ)) {
        result = QImage(static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame,0)), GST_VIDEO_INFO_WIDTH(&info), GST_VIDEO_INFO_HEIGHT(&info), GST_VIDEO_FRAME_PLANE_STRIDE(&frame,0), QImage::Format_ARGB32).copy();
        gst_video_frame_unmap(&frame);
    }
    gst_sample_unref(sample); return result;
}
