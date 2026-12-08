#include "studio.h"

GstElement *Studio::audioProcessor(int slot) const
{
    if (!pipeline_) return nullptr;
    if (const auto *input = mediaInput(slot))
        return input->bin ? gst_bin_get_by_name(GST_BIN(input->bin), "input_processor") : nullptr;
    QByteArray name;
    if (slot == -100) name = "master_processor";
    else if (slot == microphoneAudioSlot) name = "mic_processor";
    else if (slot == 2) name = "clip_processor";
    else if (slot == 3 || slot == 4) name = "camera_processor_" + QByteArray::number(slot - 3);
    return name.isEmpty() ? nullptr : gst_bin_get_by_name(GST_BIN(pipeline_), name.constData());
}

void Studio::applyAudioProcessing(int slot)
{
    auto *element = audioProcessor(slot);
    if (!element) return;
    const auto *input = inputAudio(slot);
    if (slot == -100) AudioProcessing::configure(element, masterProcessing_);
    else if (input) {
        AudioProcessing::configure(element, input->processing);
        AudioProcessing::setChannelMatrix(element, input->channelMatrix);
    }
    gst_object_unref(element);
}

bool Studio::configureAudioProcessing(int slot, const QVariantMap &changes)
{
    auto *input = inputAudio(slot);
    if (slot != -100 && !input) return false;
    auto &settings = slot == -100 ? masterProcessing_ : input->processing;
    auto proposed = settings;
    for (auto i = changes.cbegin(); i != changes.cend(); ++i) proposed[i.key()] = i.value();
    if (!AudioProcessing::validate(proposed)) {
        report(tr("Invalid audio processing settings.")); return false;
    }
    settings = proposed;
    applyAudioProcessing(slot);
    emit audioSettingsChanged();
    return true;
}

void Studio::setInputChannelRoute(int slot, int route, bool enabled)
{
    auto *input = inputAudio(slot);
    if (!input || route < 0 || route >= 4)
        return;
    const int bit = 1 << route;
    const int next = enabled ? input->channelMatrix | bit : input->channelMatrix & ~bit;
    if (next == input->channelMatrix)
        return;
    input->channelMatrix = next;
    applyAudioProcessing(slot);
    emit audioSettingsChanged();
}

QVariantList Studio::audioBusChannelMatrices() const
{
    QVariantList values;
    for (const int matrix : audioBusChannelMatrices_)
        values.append(matrix);
    return values;
}

GstElement *Studio::audioBusProcessor(int bus) const
{
    if (!pipeline_ || bus < 0 || bus >= int(audioBusChannelMatrices_.size()))
        return nullptr;
    const auto name = bus == 0 ? QByteArray("program_channel_map") : QByteArray("aux_channel_map_") + QByteArray::number(bus);
    return gst_bin_get_by_name(GST_BIN(pipeline_), name.constData());
}

void Studio::applyAudioBusChannelMatrix(int bus)
{
    if (auto *processor = audioBusProcessor(bus)) {
        AudioProcessing::setChannelMatrix(processor, audioBusChannelMatrices_[bus]);
        gst_object_unref(processor);
    }
}

void Studio::setAudioBusChannelRoute(int bus, int route, bool enabled)
{
    if (bus < 0 || bus >= int(audioBusChannelMatrices_.size()) || route < 0 || route >= 4)
        return;
    auto &matrix = audioBusChannelMatrices_[bus];
    const int bit = 1 << route;
    const int next = enabled ? matrix | bit : matrix & ~bit;
    if (next == matrix)
        return;
    matrix = next;
    applyAudioBusChannelMatrix(bus);
    emit audioBusChannelMatricesChanged();
}

QVariantMap Studio::audioProcessingReduction() const
{
    QVariantMap result;
    auto channels = audioChannels();
    channels.append(QVariantMap{{"slot", -100}});
    for (const auto &channel : channels) {
        const int slot = channel.toMap().value("slot").toInt();
        auto *element = audioProcessor(slot);
        if (!element) continue;
        result[QString::number(slot)] = AudioProcessing::reduction(element);
        gst_object_unref(element);
    }
    return result;
}

bool Studio::audioPluginAvailable() const
{
#if defined(Q_OS_LINUX)
    return audioPlugin_.available();
#else
    return false;
#endif
}

QString Studio::audioPluginStatus() const
{
#if defined(Q_OS_LINUX)
    return audioPlugin_.status();
#else
    return {};
#endif
}

void Studio::startAudioPlugin(const QUrl &bundle, const QString &uri)
{
#if defined(Q_OS_LINUX)
    auto *element = audioProcessor(-100);
    audioPlugin_.start(bundle, uri.trimmed(), element);
    if (element)
        gst_object_unref(element);
#else
    Q_UNUSED(bundle);
    Q_UNUSED(uri);
#endif
}

void Studio::stopAudioPlugin()
{
#if defined(Q_OS_LINUX)
    audioPlugin_.stop();
#endif
}
