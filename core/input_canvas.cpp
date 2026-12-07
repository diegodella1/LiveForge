#include "studio.h"
#include "canvas_finish.h"
#include "media_caps.h"
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <algorithm>
#include <cmath>

namespace {
QByteArray name(const char *prefix, int slot) { return QByteArray(prefix) + QByteArray::number(slot); }
QVariantMap defaults(int source) {
    return {{"source", source}, {"x", 0.0}, {"y", 0.0}, {"scale", 100.0}, {"opacity", 100.0},
            {"left", 0.0}, {"right", 0.0}, {"top", 0.0}, {"bottom", 0.0}, {"visible", true},
            {"cornerRadius", 0.0}, {"borderWidth", 0.0}, {"borderColor", "#ffffff"},
            {"shadowOpacity", 0.0}, {"shadowX", 3.0}, {"shadowY", 3.0}};
}
GstElement *find(GstElement *owner, const QByteArray &key) {
    return owner ? gst_bin_get_by_name(GST_BIN(owner), key.constData()) : nullptr;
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
        for (const auto &entry : layers) {
            const auto layer = entry.toMap();
            for (const auto *key : {"x", "y", "scale", "opacity", "left", "right", "top", "bottom"}) {
                const double v = layer.value(key, defaults(slot).value(key)).toDouble();
                if (!std::isfinite(v) || v < (QByteArray(key) == "x" || QByteArray(key) == "y" ? -200 : 0) || v > 400) return false;
            }
            if (layer.value("scale", 100).toDouble() < 1 || layer.value("opacity", 100).toDouble() > 100
                || layer.value("left").toDouble() + layer.value("right").toDouble() > 95
                || layer.value("top").toDouble() + layer.value("bottom").toDouble() > 95
                || !CanvasFinish::fromLayer(layer).valid()) return false;
        }
    }
    return true;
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
        if (supported.contains(it.key())) layer.insert(it.key(), it.value());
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
    disconnectInputCanvas(slot); inputCanvases_.remove(QString::number(slot));
    emit inputCanvasesChanged(); updateSceneActivity(); updateMix(mixAmount_);
}

bool Studio::ensureInputTap(int slot) {
    auto *owner = canvasOwner(slot);
    if (!owner) return false;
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

bool Studio::useNativeBrowserCanvas(int slot) const
{
    if (qEnvironmentVariableIntValue("LIVEFORGE_TEST_NATIVE_BROWSER_CANVAS") != 1)
        return false;
    const auto *input = mediaInput(slot);
    const auto key = QString::number(slot);
    return input && input->web && input->decoder && !input->videoDelayMs
        && !inputCanvases_.contains(key) && !inputFraming_.contains(key);
}

void Studio::refreshInputCanvases() {
    if (!pipeline_) return;
    for (auto it = inputCanvases_.cbegin(); it != inputCanvases_.cend(); ++it) {
        for (const auto &entry : it.value().toList().mid(1)) {
            const int source = entry.toMap().value("source").toInt();
            if (!useNativeBrowserCanvas(source))
                ensureInputTap(source);
        }
        applyInputCanvas(it.key().toInt());
    }
    if (inputViewerSlot_ >= 0) ensureInputTap(inputViewerSlot_);
}

void Studio::applyInputCanvas(int slot) {
    auto *owner = canvasOwner(slot);
    if (!owner) return;
    const auto layers = inputCanvases_.value(QString::number(slot)).toList();
    if (layers.isEmpty()) return;
    QString structure;
    QList<bool> nativeLayers;
    QList<CanvasFinish> finishes;
    for (const auto &entry : layers) {
        const auto layer = entry.toMap();
        const int source = layer.value("source").toInt();
        const bool native = !nativeLayers.isEmpty() && useNativeBrowserCanvas(source);
        nativeLayers.append(native);
        finishes.append(CanvasFinish::fromLayer(layer));
        structure += QString::number(source) + (native ? mediaInput(source)->nativeBrowserCanvasChannel() : QString{})
            + (finishes.back().enabled() ? "f" : "") + (finishes.back().shadowOpacity > 0 ? "s," : ",");
    }
    auto *canvas = find(owner, name("canvas_mix_", slot));
    if (canvas && canvasStructures_.value(slot) != structure) { gst_object_unref(canvas); disconnectInputCanvas(slot); canvas = nullptr; }
    const bool newCanvas = !canvas;
    if (newCanvas) {
        const auto nativeCount = std::count(nativeLayers.cbegin(), nativeLayers.cend(), true);
        if (nativeCount)
            qInfo() << "Canvas browser layers at capture resolution:" << nativeCount;
        const auto finishStage = [&finishes](int index) {
            if (!finishes[index].enabled())
                return QString{};
            auto stage = QStringLiteral(" ! videoscale add-borders=false ! capsfilter name=finish_size_%1").arg(index);
            if (finishes[index].shadowOpacity > 0)
                stage += QStringLiteral(" ! videobox name=shadow_%1 border-alpha=0 ! video/x-raw,format=BGRA").arg(index);
            return stage;
        };
        QString graph = QStringLiteral("queue name=base_queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
            "! videoconvert ! video/x-raw,format=BGRA ! videocrop name=crop_0%1 ! mixer.sink_0 ").arg(finishStage(0));
        const auto alphaCaps = LiveForgeMedia::alphaVideoCaps(videoRate_);
        for (int i = 1; i < layers.size(); ++i) {
            const int source = layers[i].toMap().value("source").toInt();
            const auto *input = mediaInput(source);
            const auto feed = nativeLayers[i] ? input->nativeBrowserCanvasChannel() : QStringLiteral("lf-canvas-%1").arg(source);
            const auto inputCaps = nativeLayers[i]
                ? LiveForgeMedia::alphaVideoCaps(videoRate_, BrowserRenderer::frameSize.width(), BrowserRenderer::frameSize.height())
                : input && input->hasAlpha() ? alphaCaps : LiveForgeMedia::videoCaps(videoRate_);
            graph += QStringLiteral("intervideosrc channel=%1 timeout=1000000000 ! %3 ! videoconvert ! %4 ! videocrop name=crop_%2%5 "
                                    " ! queue name=cv%6_l%2 max-size-buffers=2 max-size-time=0 max-size-bytes=0 leaky=downstream ! mixer.sink_%2 ")
                .arg(feed).arg(i).arg(inputCaps, nativeLayers[i] ? inputCaps : alphaCaps).arg(finishStage(i)).arg(slot);
        }
        graph += QStringLiteral("compositor name=mixer background=transparent force-live=true ignore-inactive-pads=true ! %1 ! videoconvert ! %2 ! identity name=canvas_end")
            .arg(alphaCaps, mediaInput(slot) && mediaInput(slot)->hasAlpha() ? alphaCaps : LiveForgeMedia::videoCaps(videoRate_));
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
            && g_object_class_find_property(G_OBJECT_GET_CLASS(mixer), "max-threads"))
            g_object_set(mixer, "max-threads", guint(workers), nullptr);
    }
    for (int i = 0; i < layers.size(); ++i) {
        const auto v = layers[i].toMap();
        const double scale = v.value("scale", 100).toDouble() / 100;
        const int l = std::lround(v.value("left").toDouble() * 19.2), r = std::lround(v.value("right").toDouble() * 19.2);
        const int t = std::lround(v.value("top").toDouble() * 10.8), b = std::lround(v.value("bottom").toDouble() * 10.8);
        const double cropX = nativeLayers[i] ? BrowserRenderer::frameSize.width() / 1920.0 : 1.0;
        const double cropY = nativeLayers[i] ? BrowserRenderer::frameSize.height() / 1080.0 : 1.0;
        const int left = int(std::lround(l * cropX)), right = int(std::lround(r * cropX));
        const int top = int(std::lround(t * cropY)), bottom = int(std::lround(b * cropY));
        auto *crop = find(canvas, name("crop_", i));
        g_object_set(crop, "left", left, "right", right, "top", top, "bottom", bottom, nullptr);
        const auto &finish = finishes[i];
        const int displayWidth = std::max(1, int(std::lround((1920-l-r)*scale)));
        const int displayHeight = std::max(1, int(std::lround((1080-t-b)*scale)));
        QMargins displayMargins;
        if (finish.enabled()) {
            const int sourceWidth = nativeLayers[i] ? BrowserRenderer::frameSize.width() : 1920;
            const int sourceHeight = nativeLayers[i] ? BrowserRenderer::frameSize.height() : 1080;
            // Paint at the cropped display size where possible. The mixer can
            // still upscale a layer without allocating a larger paint buffer.
            const int width = std::min(displayWidth, sourceWidth - left - right);
            const int height = std::min(displayHeight, sourceHeight - top - bottom);
            auto *size = find(canvas, name("finish_size_", i));
            const auto capsText = LiveForgeMedia::alphaVideoCaps(videoRate_, width, height).toUtf8();
            auto *caps = gst_caps_from_string(capsText.constData());
            g_object_set(size, "caps", caps, nullptr);
            gst_caps_unref(caps);
            if (finish.shadowOpacity > 0) {
                const auto margins = finish.shadowMargins(width, height);
                auto *shadow = find(canvas, name("shadow_", i));
                g_object_set(shadow, "left", -margins.left(), "right", -margins.right(),
                    "top", -margins.top(), "bottom", -margins.bottom(), nullptr);
                finish.apply(shadow, margins);
                gst_object_unref(shadow);
                const double scaleX = double(displayWidth) / width;
                const double scaleY = double(displayHeight) / height;
                displayMargins = {int(std::lround(margins.left() * scaleX)), int(std::lround(margins.top() * scaleY)),
                    int(std::lround(margins.right() * scaleX)), int(std::lround(margins.bottom() * scaleY))};
            } else {
                finish.apply(size);
            }
            gst_object_unref(size);
        }
        gst_object_unref(crop);
        auto *pad = gst_element_get_static_pad(mixer, name("sink_", i).constData());
        g_object_set(pad, "xpos", int(std::lround(v.value("x").toDouble() * 19.2 + l * scale)) - displayMargins.left(),
            "ypos", int(std::lround(v.value("y").toDouble() * 10.8 + t * scale)) - displayMargins.top(),
            "width", displayWidth + displayMargins.left() + displayMargins.right(),
            "height", displayHeight + displayMargins.top() + displayMargins.bottom(),
            "alpha", v.value("visible", true).toBool() ? v.value("opacity", 100).toDouble()/100 : 0.0, "zorder", guint(i), nullptr);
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
    gst_object_unref(canvas);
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
