#include "studio.h"
#include <QFileInfo>
#include <QDateTime>
#include <QtConcurrent/QtConcurrentRun>
#include <gst/pbutils/pbutils.h>
#include <algorithm>

namespace {
constexpr int clipSource = 2;
QString durationKey(const QString &path) {
    const QFileInfo file(path);
    return path + '|' + QString::number(file.size()) + '|' + QString::number(file.lastModified().toMSecsSinceEpoch());
}
qint64 positionMs(GstElement *decoder)
{
    gint64 value = 0;
    return decoder && gst_element_query_position(decoder, GST_FORMAT_TIME, &value) ? value / GST_MSECOND : 0;
}
qint64 durationMs(GstElement *decoder)
{
    gint64 value = 0;
    return decoder && gst_element_query_duration(decoder, GST_FORMAT_TIME, &value) && value > 0 ? value / GST_MSECOND : -1;
}

bool seekSourcePicture(GstElement *decoder, const char *sinkName, qint64 milliseconds, GstSeekFlags flags)
{
    // Sending the seek through the picture sink also works when the audio branch is unlinked.
    auto *picture = gst_bin_get_by_name(GST_BIN(decoder), sinkName);
    if (!picture)
        return false;
    const bool sought = gst_element_seek_simple(picture, GST_FORMAT_TIME, flags, milliseconds * GST_MSECOND);
    gst_object_unref(picture);
    return sought;
}
}

void Studio::probeNextInputDuration()
{
    if (!inputDurationPath_.isEmpty()) return;
    QStringList paths;
    if (!clipPath_.isEmpty()) paths.append(clipPath_);
    for (const auto &input : mediaInputs_) {
        if (input->hasTransport() && !input->image) {
            if (input->files.isEmpty()) paths.append(input->path);
            else paths.append(input->files);
        }
    }
    for (const auto &path : paths) {
        if (inputDurations_.contains(durationKey(path)) || !QFileInfo(path).isFile()) continue;
        inputDurationPath_ = durationKey(path);
        inputDurationProbe_.setFuture(QtConcurrent::run([path]() -> qint64 {
            auto *discoverer = gst_discoverer_new(3 * GST_SECOND, nullptr);
            if (!discoverer) return -1;
            auto *info = gst_discoverer_discover_uri(discoverer, QUrl::fromLocalFile(path).toEncoded().constData(), nullptr);
            qint64 result = -1;
            if (info) {
                const auto duration = gst_discoverer_info_get_duration(info);
                if (gst_discoverer_info_get_result(info) == GST_DISCOVERER_OK && GST_CLOCK_TIME_IS_VALID(duration) && duration > 0)
                    result = qint64(duration / GST_MSECOND);
                else
                    qWarning() << "Input duration discovery failed" << QFileInfo(path).fileName() << int(gst_discoverer_info_get_result(info));
                gst_discoverer_info_unref(info);
            }
            g_object_unref(discoverer);
            return result;
        }));
        return;
    }
}

bool Studio::seekInput(int slot, qint64 milliseconds)
{
    auto *input = mediaInput(slot);
    if (slot == clipSource && (!clip_ || playlistRunning_)) return false;
    if (slot != clipSource && (!input || !input->loaded || !input->hasTransport() || input->replacement)) return false;
    if (input && input->image) {
        const int length = input->imageSeconds.value(input->itemIndex, 5) * 1000;
        if (input->state == tr("Ended")) input->paused = true;
        input->stopped = false;
        input->state = input->paused ? tr("Paused") : tr("Playing");
        input->slideRemainingMs = length - int(std::clamp<qint64>(milliseconds, 0, length - 1));
        if (!input->paused) input->slideTimer.start();
        else input->slideTimer.invalidate();
        emit transportChanged();
        return true;
    }
    auto *decoder = input ? input->decoder : clip_;
    const auto duration = durationMs(decoder);
    if (duration <= 0) return false;
    const auto position = std::clamp<qint64>(milliseconds, 0, std::max<qint64>(0, duration - 1));
    const bool sought = seekSourcePicture(decoder, input ? "picture" : "clip_sink", position,
                                          GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE));
    if (!sought) {
        report(tr("This source does not support seeking."));
        return false;
    }
    if (input) {
        input->audioLoopSegment = false;
        input->audioLoopSegmentDone = false;
        resetInputVideoDelay(*input);
        input->stopped = false;
        if (input->state == tr("Ended")) { input->paused = true; gst_element_set_state(decoder, GST_STATE_PAUSED); input->state = tr("Paused"); }
    } else clipStopped_ = false;
    emit mediaInputsChanged();
    return true;
}

QVariantMap Studio::inputTransports() const
{
    if (transportCacheClock_.isValid() && !transportCacheClock_.hasExpired(100)) return transportCache_;
    QVariantMap result;
    result.insert(QString::number(clipSource), QVariantMap{
        {"available", clip_ && !playlistRunning_}, {"playing", sourceState_ == tr("Clip playing")},
        {"stopped", clipStopped_}, {"loop", clipLoop_}, {"count", 1}, {"index", 0}, {"positionMs", positionMs(clip_)},
        {"durationMs", std::max(durationMs(clip_), inputDurations_.value(durationKey(clipPath_), -1))}});
    for (const auto &input : mediaInputs_) {
        QVariantList items;
        for (int i = 0; i < input->files.size(); ++i)
            items.append(QVariantMap{{"name", QFileInfo(input->files[i]).fileName()}, {"path", input->files[i]},
                                      {"seconds", input->imageSeconds.value(i, 5)},
                                      {"durationMs", input->image ? input->imageSeconds.value(i, 5) * 1000 : inputDurations_.value(durationKey(input->files[i]), -1)}});
        result.insert(QString::number(input->slot), QVariantMap{
            {"available", input->loaded && input->hasTransport() && !input->replacement},
            {"playing", !input->paused && (input->state == tr("Playing") || input->state == tr("Ready"))},
            {"stopped", input->stopped}, {"loop", input->loop},
            {"count", std::max(1, int(input->files.size()))}, {"index", input->itemIndex},
            {"kind", input->sequenceKind}, {"items", items}});
        auto values = result.value(QString::number(input->slot)).toMap();
        values.insert("positionMs", input->hasTransport() && !input->image ? positionMs(input->decoder) : 0);
        const qint64 length = input->image && !input->files.isEmpty() ? input->imageSeconds.value(input->itemIndex, 5) * 1000
            : input->hasTransport() ? std::max(durationMs(input->decoder), inputDurations_.value(durationKey(input->path), -1)) : -1;
        values.insert("durationMs", length);
        if (input->image && length > 0) {
            const qint64 remaining = input->slideRemainingMs > 0 ? input->slideRemainingMs : length;
            values.insert("positionMs", input->state == tr("Ended") ? length : input->stopped ? 0 :
                std::clamp<qint64>(length - remaining + (input->slideTimer.isValid() ? input->slideTimer.elapsed() : 0), 0, length));
        }
        result.insert(QString::number(input->slot), values);
    }
    transportCache_ = result; transportCacheClock_.start();
    return result;
}

int Studio::addSequenceInput(const QString &kind, const QList<QUrl> &files)
{
    if (files.isEmpty() || files.size() > 256 || (kind != "images" && kind != "audio" && kind != "video"))
        return -1;
    for (const auto &url : files) {
        const QFileInfo file(url.toLocalFile());
        if (!url.isLocalFile() || !file.isFile() || !file.isReadable()
            || (kind == "images" ? !isImageFile(file.filePath()) : isImageFile(file.filePath()) || isHtmlFile(file.filePath()))) {
            report(tr("Choose readable files of the same type for this list."));
            return -1;
        }
    }
    const int slot = addMediaInput(files.constFirst(), false);
    auto *input = mediaInput(slot);
    if (!input)
        return -1;
    input->sequenceKind = kind;
    input->name = kind == "images" ? tr("Image list") : kind == "audio" ? tr("Audio playlist") : tr("Video playlist");
    input->image = kind == "images";
    input->audioOnly = kind == "audio";
    input->audio.follow = !input->audioOnly;
    input->paused = true;
    input->stopped = true;
    for (const auto &url : files) {
        input->files.append(QFileInfo(url.toLocalFile()).absoluteFilePath());
        input->imageSeconds.append(5);
    }
    setMediaInputLoaded(slot, true);
    emit mediaInputsChanged();
    return slot;
}

void Studio::playClip(bool play)
{
    if (!clip_ || playlistRunning_)
        return;
    clipStopped_ = false;
    if (play && sourceState_ == tr("Clip ended"))
        seekSourcePicture(clip_, "clip_sink", 0, GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT));
    setClipIsoHold(!play);
    gst_element_set_state(clip_, play ? GST_STATE_PLAYING : GST_STATE_PAUSED);
}

void Studio::playInput(int slot, bool play)
{
    if (slot == clipSource) {
        clipStopped_ = false;
        playClip(play);
        emit transportChanged();
        return;
    }
    auto *input = mediaInput(slot);
    if (!input || !input->hasTransport() || !input->loaded || input->replacement)
        return;
    if (!play && input->slideTimer.isValid()) {
        input->slideRemainingMs = std::max(1, input->slideRemainingMs - int(input->slideTimer.elapsed()));
        input->slideTimer.invalidate();
    }
    input->paused = !play;
    input->stopped = false;
    if (play && input->state == tr("Ended")) {
        input->itemIndex = 0;
        if (!input->files.isEmpty())
            input->path = input->files.constFirst();
        openMediaInput(*input);
    } else if (input->image) {
        input->state = play ? tr("Playing") : tr("Paused");
    } else {
        playMediaInput(slot, play);
    }
    if (play && input->image && !input->files.isEmpty()) {
        if (input->slideRemainingMs <= 0)
            input->slideRemainingMs = input->imageSeconds.value(input->itemIndex, 5) * 1000;
        input->slideTimer.start();
        input->state = tr("Playing");
    }
    emit mediaInputsChanged();
}

void Studio::appendSequenceFiles(int slot, const QList<QUrl> &files)
{
    auto *input = mediaInput(slot);
    if (!input || input->sequenceKind.isEmpty() || input->files.size() + files.size() > 256)
        return;
    for (const auto &url : files) {
        const QFileInfo file(url.toLocalFile());
        if (!url.isLocalFile() || !file.isFile() || !file.isReadable()
            || (input->image ? !isImageFile(file.filePath()) : isImageFile(file.filePath()) || isHtmlFile(file.filePath()))) {
            report(tr("Choose readable files of the same type for this list."));
            return;
        }
    }
    for (const auto &url : files) {
        input->files.append(QFileInfo(url.toLocalFile()).absoluteFilePath());
        input->imageSeconds.append(5);
    }
    emit mediaInputsChanged();
}

void Studio::moveSequenceItem(int slot, int index, int direction)
{
    auto *input = mediaInput(slot);
    const int next = index + (direction < 0 ? -1 : 1);
    if (!input || index < 0 || index >= input->files.size() || next < 0 || next >= input->files.size())
        return;
    input->files.move(index, next);
    input->imageSeconds.move(index, next);
    if (input->itemIndex == index)
        input->itemIndex = next;
    else if (input->itemIndex == next)
        input->itemIndex = index;
    emit mediaInputsChanged();
}

void Studio::removeSequenceItem(int slot, int index)
{
    auto *input = mediaInput(slot);
    if (!input || input->files.size() < 2 || index < 0 || index >= input->files.size())
        return;
    const bool current = index == input->itemIndex;
    input->files.removeAt(index);
    input->imageSeconds.removeAt(index);
    if (index < input->itemIndex || input->itemIndex >= input->files.size())
        --input->itemIndex;
    if (current) {
        input->path = input->files[input->itemIndex];
        if (input->loaded)
            seekInputItem(slot, input->itemIndex);
    }
    emit mediaInputsChanged();
}

void Studio::stopInput(int slot)
{
    if (slot == clipSource) {
        if (!clip_ || playlistRunning_)
            return;
        setClipIsoHold(true);
        gst_element_set_state(clip_, GST_STATE_PAUSED);
        seekSourcePicture(clip_, "clip_sink", 0, GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE));
        clipStopped_ = true;
        sourceState_ = tr("Clip paused");
        emit statusChanged();
        return;
    }
    auto *input = mediaInput(slot);
    if (!input || !input->hasTransport() || !input->loaded || input->replacement)
        return;
    input->paused = true;
    input->stopped = true;
    input->slideTimer.invalidate();
    input->slideRemainingMs = 0;
    input->itemIndex = 0;
    if (!input->files.isEmpty())
        input->path = input->files.constFirst();
    openMediaInput(*input);
    input->state = tr("Stopped");
    updateMediaMix(mixAmount_);
    emit mediaInputsChanged();
}

void Studio::setInputLoop(int slot, bool loop)
{
    if (slot == clipSource) {
        clipLoop_ = loop;
        emit statusChanged();
    } else if (auto *input = mediaInput(slot); input && input->hasTransport()) {
        input->loop = loop;
        emit mediaInputsChanged();
    }
}

void Studio::seekInputItem(int slot, int index)
{
    auto *input = mediaInput(slot);
    if (!input || !input->loaded || input->replacement || index < 0 || index >= input->files.size())
        return;
    input->itemIndex = index;
    input->path = input->files[index];
    input->stopped = false;
    input->slideTimer.invalidate();
    input->slideRemainingMs = 0;
    openMediaInput(*input);
    if (input->image && !input->paused) {
        input->slideRemainingMs = input->imageSeconds.value(index, 5) * 1000;
        input->slideTimer.start();
        input->state = tr("Playing");
    }
    updateMediaMix(mixAmount_);
    emit mediaInputsChanged();
}

void Studio::stepInput(int slot, int direction)
{
    const auto *input = mediaInput(slot);
    if (!input || input->files.isEmpty())
        return;
    int next = input->itemIndex + (direction < 0 ? -1 : 1);
    if (input->loop)
        next = (next + input->files.size()) % input->files.size();
    seekInputItem(slot, next);
}

void Studio::setImageSeconds(int slot, int index, int seconds)
{
    auto *input = mediaInput(slot);
    if (!input || input->sequenceKind != "images" || index < 0 || index >= input->imageSeconds.size())
        return;
    input->imageSeconds[index] = std::clamp(seconds, 1, 3600);
    if (index == input->itemIndex) {
        input->slideRemainingMs = input->imageSeconds[index] * 1000;
        if (input->slideTimer.isValid())
            input->slideTimer.restart();
    }
    emit mediaInputsChanged();
}

void Studio::restartInput(int slot)
{
    if (slot == clipSource) {
        if (!clip_ || playlistRunning_)
            return;
        clipStopped_ = false;
        // A flushing seek resets running time. Transition through PAUSED so
        // the clip sinks receive a new base time before rendering again.
        gst_element_set_state(clip_, GST_STATE_PAUSED);
        seekSourcePicture(clip_, "clip_sink", 0, GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE));
        setClipIsoHold(false);
        gst_element_set_state(clip_, GST_STATE_PLAYING);
        sourceState_ = tr("Clip playing");
        emit statusChanged();
        return;
    }
    auto *input = mediaInput(slot);
    if (!input || !input->hasTransport() || !input->loaded)
        return;
    input->paused = false;
    input->stopped = false;
    input->slideRemainingMs = 0;
    if (input->image) {
        playInput(slot, true);
    } else {
        openMediaInput(*input);
        updateMediaMix(mixAmount_);
        emit mediaInputsChanged();
    }
}

void Studio::cueProgramInputs(int target)
{
    // Keep the current playhead when another output is already recording the source.
    const auto needsCue = [this, target](int source) {
        return usesSource(target, source) && !usesSource(program_, source) && !isoActive(source);
    };
    if (needsCue(clipSource))
        restartInput(clipSource);
    for (const auto &input : mediaInputs_)
        if (needsCue(input->slot))
            restartInput(input->slot);
}

void Studio::finishMediaItem(MediaInput &input)
{
    if (!input.files.isEmpty() && input.itemIndex + 1 < input.files.size()) {
        seekInputItem(input.slot, input.itemIndex + 1);
    } else if (input.loop) {
        if (!input.files.isEmpty())
            seekInputItem(input.slot, 0);
        else
            restartInput(input.slot);
    } else {
        input.state = tr("Ended");
        input.slideTimer.invalidate();
        input.slideRemainingMs = 0;
        emit mediaInputsChanged();
    }
}
