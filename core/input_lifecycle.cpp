#include "studio.h"

#include <algorithm>

QVariantList Studio::enabledBuiltInInputs() const
{
    QVariantList result;
    for (int slot : enabledBuiltInInputs_) result.append(slot);
    return result;
}

bool Studio::addBuiltInInput(int slot)
{
    if (slot < 0 || slot >= int(builtInInputNames_.size())) return false;
    if (!enabledBuiltInInputs_.contains(slot)) {
        enabledBuiltInInputs_.append(slot);
        std::sort(enabledBuiltInInputs_.begin(), enabledBuiltInInputs_.end());
        emit builtInInputNamesChanged();
    }
    return true;
}

int Studio::addColorInput(const QColor &color)
{
    if (!color.isValid() || color.alpha() != 255) {
        report(tr("Choose an opaque background color."));
        return -1;
    }
    const int slot = addMediaInput(QUrl("color:" + color.name().mid(1)));
    if (slot >= 0) renameMediaInput(slot, tr("Color %1").arg(color.name()));
    return slot;
}

bool Studio::setInputColor(int slot, const QColor &color)
{
    auto *input = mediaInput(slot);
    if (!input || !input->solidColor.isValid() || !color.isValid() || color.alpha() != 255)
        return false;
    if (input->loaded) {
        QImage frame(1920, 1080, QImage::Format_ARGB32);
        frame.fill(color);
        if (!publishStill(*input, frame, false)) {
            report(tr("Could not update the color source."));
            return false;
        }
    }
    input->solidColor = color;
    input->path = "color:" + color.name().mid(1);
    emit mediaInputsChanged();
    return true;
}

bool Studio::closeInput(int slot)
{
    auto *input = mediaInput(slot);
    const int scene = sceneIndex(slot);
    const bool builtIn = enabledBuiltInInputs_.contains(slot);
    if (!pipeline_ || (!input && !builtIn && (scene < 0 || scenes_[scene].id.isEmpty()))) return false;
    // Do all guards before changing selection, references or device state.
    if (transitioning() || playlistRunning_) {
        report(tr("Finish the transition or stop the playlist before closing an input."));
        return false;
    }
    if (routedVideoUses(slot) || std::any_of(isolated_.cbegin(), isolated_.cend(), [this, slot](const auto &output) {
            return output.pipeline && usesSource(output.source, slot);
        })) {
        report(tr("Stop the ISO recording or direct output using this input before closing it."));
        return false;
    }
    const QString key = input ? input->id : scene >= 0 ? scenes_[scene].id : QStringLiteral("builtin:%1").arg(slot);
    const int oldPreview = preview_;
    const bool previewUsesInput = usesSource(preview_, slot);
    for (int channel = 0; channel < overlayCount; ++channel) {
        auto &overlay = overlays_[channel];
        if ((overlay.live && usesSource(overlay.live->cue.source, slot))
            || (overlay.pending && usesSource(overlay.pending->cue.source, slot)))
            hideOverlayChannel(channel);
        if (overlay.cue.source == slot) clearOverlayChannel(channel);
    }
    if (overlayPreview_ && usesSource(overlayPreview_->cue.source, slot)) clearOverlayPreview();
    if (usesSource(program_, slot) && program_ != 1) {
        select(1);
        take();
    }
    if (previewUsesInput || preview_ == slot) select(1);
    else if (preview_ != oldPreview) select(oldPreview);
    if (previewAudio_ == slot) { previewAudio_ = -1; emit selectionChanged(); }
    if (inputViewerSlot_ == slot) watchInput(-1);
    configureInputAudio(slot, 0, true, true);

    // Detach references before destroying any source pipeline.
    resetInputCanvas(slot);
    for (auto it = inputCanvases_.begin(); it != inputCanvases_.end(); ++it) {
        auto layers = it.value().toList();
        for (qsizetype i = layers.size() - 1; i > 0; --i)
            if (layers[i].toMap().value("source", -1).toInt() == slot) layers.removeAt(i);
        it.value() = layers;
    }
    for (int index : sceneOrder_) {
        auto &entry = scenes_[index];
        if (!entry.references(slot)) continue;
        if (entry.composition.background == slot) entry.composition.background = 1;
        if (entry.composition.inset == slot) entry.composition.inset = -1;
        for (auto &layer : entry.layers)
            if (layer.source == slot) { layer.source = -1; layer.visible = false; }
        applyScene(index);
    }
    refreshInputCanvases();
    emit inputCanvasesChanged();
    discardSceneHistoryForSource(slot);
    emit sceneChanged();
    if (playlistFallbackId_ == key) setPlaylistFallbackId({});
    for (qsizetype index = playlist_.size() - 1; index >= 0; --index)
        if (playlist_[index].cue && playlist_[index].cue->target == key) removePlaylistClip(int(index));
    auto multiview = multiviewSources_;
    multiview.removeAll(key);
    setMultiviewSources(multiview);
    overlayPreferences_.remove(key);
    // Saved direct routes must not reconnect to a later source reusing this slot.
    for (auto &route : internalRoutes_)
        if (route.source == key) route = {};
    emit internalRoutesChanged();
    if (input) {
        input->paused = true;
        removeMediaInput(slot);
        if (mediaInput(slot)) return false;
    } else if (scene >= 0) {
        removeScene(slot);
        if (!scenes_[scene].id.isEmpty()) return false;
        inputFraming_.remove(QString::number(slot));
        applyInputFraming(slot);
        emit inputFramingChanged();
    } else {
        if (slot == 2) {
            if (clip_) { gst_element_set_state(clip_, GST_STATE_NULL); gst_clear_object(&clip_); }
            clipPath_.clear();
            clipLoop_ = false;
            clipStopped_ = false;
            sourceState_ = tr("No clip");
            clipAudio_ = {};
            applyInputAudio(slot);
            emit statusChanged();
        } else if (slot == 3 || slot == 4) {
            stopCameraAudio(slot - 3);
            clearCamera(slot - 3);
            camera_[slot - 3].soundId.clear();
            camera_[slot - 3].soundName.clear();
            camera_[slot - 3].audio = {};
        }
        enabledBuiltInInputs_.removeAll(slot);
        builtInInputNames_[slot].clear();
        inputFraming_.remove(QString::number(slot));
        applyInputFraming(slot);
        emit inputFramingChanged();
        emit builtInInputNamesChanged();
    }
    updateMix(1);
    emit audioSettingsChanged();
    emit audioChannelsChanged();
    emit overlayChannelsChanged();
    report({});
    return true;
}
