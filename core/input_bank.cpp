#include "input_framing.h"
#include "studio.h"
#include <gst/base/gstaggregator.h>
#include <gst/base/gstbasesink.h>
#include <gst/base/gstbasesrc.h>
#include <gst/video/video.h>
#include "media_caps.h"
#include "video_delay.h"
#include <QSet>
#include <QUrlQuery>

#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QPainter>
#include <QUuid>
#if defined(LIVEFORGE_QT_PDF)
#include <QPdfDocument>
#include <QThreadPool>
#include <QtConcurrentRun>
#endif
#if defined(Q_OS_LINUX)
#include <QDBusConnection>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <dwmapi.h>
#endif
#include <algorithm>
#include <cmath>
#include <iterator>

namespace {

constexpr int networkRetryDelayMs = 3000;
constexpr GstClockTime networkStabilityPeriod = 5 * GST_SECOND;

QString channel(const QString &token, char track)
{
    return QStringLiteral("lf-input-%1-%2").arg(token).arg(QChar::fromLatin1(track));
}

void closeDecoder(GstElement *&decoder)
{
    if (!decoder)
        return;
    gst_element_set_state(decoder, GST_STATE_NULL);
    gst_object_unref(decoder);
    decoder = nullptr;
}

GstPadProbeReturn flattenPreviewAlpha(GstPad *pad, GstPadProbeInfo *probe, gpointer)
{
    auto *caps = gst_pad_get_current_caps(pad);
    if (!caps)
        return GST_PAD_PROBE_OK;
    GstVideoInfo video;
    const bool supported = gst_video_info_from_caps(&video, caps) && GST_VIDEO_INFO_FORMAT(&video) == GST_VIDEO_FORMAT_BGRA;
    gst_caps_unref(caps);
    if (!supported)
        return GST_PAD_PROBE_OK;

    auto *buffer = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(probe));
    GST_PAD_PROBE_INFO_DATA(probe) = buffer;
    GstVideoFrame frame;
    if (!buffer || !gst_video_frame_map(&frame, &video, buffer, GST_MAP_READWRITE))
        return GST_PAD_PROBE_DROP;

    // Preview's I420 conversion removes alpha. Blend against black first, as Program does.
    auto *row = static_cast<uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0));
    const int width = GST_VIDEO_FRAME_WIDTH(&frame);
    const int stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
    for (int y = 0; y < GST_VIDEO_FRAME_HEIGHT(&frame); ++y, row += stride) {
        auto *pixel = row;
        for (int x = 0; x < width; ++x, pixel += 4) {
            const int alpha = pixel[3];
            if (alpha == 255)
                continue;
            for (int channel = 0; channel < 3; ++channel)
                pixel[channel] = uchar((pixel[channel] * alpha + 127) / 255);
        }
    }
    gst_video_frame_unmap(&frame);
    return GST_PAD_PROBE_OK;
}

#if defined(Q_OS_WIN)
QString windowTargetId(HWND window)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return QStringLiteral("window:%1:%2").arg(reinterpret_cast<quintptr>(window)).arg(pid);
}

BOOL CALLBACK addDesktopWindow(HWND window, LPARAM list)
{
    if (!IsWindowVisible(window) || IsIconic(window) || GetWindow(window, GW_OWNER)
        || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return TRUE;
    wchar_t title[512];
    const int length = GetWindowTextW(window, title, int(std::size(title)));
    if (length > 0) {
        auto &targets = *reinterpret_cast<QVariantList *>(list);
        targets.append(QVariantMap{{"id", windowTargetId(window)},
                                   {"name", QObject::tr("Window · %1").arg(QString::fromWCharArray(title, length))}});
    }
    return TRUE;
}

BOOL CALLBACK addDesktopMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM list)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info)) {
        auto &targets = *reinterpret_cast<QVariantList *>(list);
        const auto &area = info.rcMonitor;
        targets.append(QVariantMap{
            {"id", QStringLiteral("monitor:%1").arg(reinterpret_cast<quintptr>(monitor))},
            {"name", QObject::tr("Display %1 · %2 × %3%4").arg(targets.size() + 1)
                         .arg(area.right - area.left).arg(area.bottom - area.top)
                         .arg(info.dwFlags & MONITORINFOF_PRIMARY ? QObject::tr(" · Primary") : QString{})}});
    }
    return TRUE;
}

QVariantList desktopTargets()
{
    QVariantList targets;
    EnumDisplayMonitors(nullptr, nullptr, addDesktopMonitor, reinterpret_cast<LPARAM>(&targets));
    auto *capture = gst_element_factory_make("d3d11screencapturesrc", nullptr);
    // MSYS2's MinGW build provides DXGI but not the optional WinRT/WGC backend.
    if (capture && g_object_class_find_property(G_OBJECT_GET_CLASS(capture), "window-handle"))
        EnumWindows(addDesktopWindow, reinterpret_cast<LPARAM>(&targets));
    if (capture)
        gst_object_unref(capture);
    return targets;
}
#endif
}

bool Studio::validMediaSlot(int slot)
{
    return slot >= firstMediaSlot && slot <= lastMediaSlot && sceneIndex(slot) < 0;
}

int Studio::nextMediaSlot() const
{
    std::array<bool, lastMediaSlot + 1> used{};
    for (int slot : sceneSlots)
        used[slot] = true;
    for (const auto &input : mediaInputs_)
        used[input->slot] = true;
    for (int slot = firstMediaSlot; slot <= lastMediaSlot; ++slot) {
        if (!used[slot])
            return slot;
    }
    return -1;
}

bool Studio::isImageFile(const QString &path)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "png" || suffix == "jpg" || suffix == "jpeg"
        || suffix == "webp" || suffix == "bmp" || isPdfFile(path);
}

bool Studio::isPdfFile(const QString &path)
{
    return QFileInfo(path).suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0;
}

bool Studio::pdfAvailable() const
{
#if defined(LIVEFORGE_QT_PDF)
    return true;
#else
    return false;
#endif
}

bool Studio::isHtmlFile(const QString &path)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "html" || suffix == "htm";
}

bool Studio::isAudioFile(const QString &path)
{
    const auto suffix = QFileInfo(path).suffix().toLower();
    return QStringList{"mp3", "wav", "flac", "aac", "m4a", "ogg", "opus", "aiff", "aif", "wma"}.contains(suffix);
}

int Studio::addAudioInput(const QUrl &url, bool load)
{
    if ((!url.isLocalFile() && !isNetworkStream(url)) || isImageFile(url.toLocalFile()) || isHtmlFile(url.toLocalFile()))
        return -1;
    const int slot = addMediaInput(url, false, !url.isLocalFile());
    auto *input = mediaInput(slot);
    if (!input)
        return -1;
    input->audioOnly = true;
    input->audio.follow = false;
    input->paused = !input->network;
    if (load)
        setMediaInputLoaded(slot, true);
    emit mediaInputsChanged();
    return slot;
}

int Studio::addAudioCapture(int device)
{
    QString name;
    if (device == 0)
        name = "default";
    else if (device == -1)
        name = "system";
    else if (device > 0 && device <= audioDevices_.size()) {
        auto *label = gst_device_get_display_name(audioDevices_[device - 1]);
        name = QString::fromUtf8(label);
        g_free(label);
    } else {
        return -1;
    }
    QUrl url;
    url.setScheme("audio-capture");
    url.setPath(name);
    const int slot = addMediaInput(url, false);
    if (auto *input = mediaInput(slot)) {
        input->name = device == 0 ? tr("Audio input") : device == -1 ? tr("System audio") : name.left(80);
        setMediaInputLoaded(slot, true);
        emit mediaInputsChanged();
    }
    return slot;
}

void Studio::browserInput(int slot, const QVariantMap &event)
{
    if (const auto *input = mediaInput(slot); input && input->browser)
        input->browser->input(event);
}

QImage Studio::browserFrame(int slot) const
{
    const auto *input = mediaInput(slot);
    return input ? input->browserFrame : QImage{};
}

void Studio::configureInputFraming(int slot, double zoom, double x, double y)
{
    if (!std::isfinite(zoom) || !std::isfinite(x) || !std::isfinite(y)
        || (slot < 0 || (slot >= firstMediaSlot && sceneIndex(slot) < 0 && !mediaInput(slot))))
        return;
    const auto feed = canvasFeed(slot);
    inputFraming_.insert(QString::number(slot), QVariantMap{
        {"zoom", std::clamp(zoom, 1.0, 4.0)}, {"x", std::clamp(x, -1.0, 1.0)}, {"y", std::clamp(y, -1.0, 1.0)}});
    applyInputFraming(slot);
    if (feed != canvasFeed(slot) && canvasReferences(slot))
        refreshInputCanvases();
    emit inputFramingChanged();
}

void Studio::applyInputFraming(int slot)
{
    if (!pipeline_)
        return;
    const auto *input = mediaInput(slot);
    if (input && !input->bin)
        return;
    const int scene = sceneIndex(slot);
    const auto name = input ? QByteArray("input_crop") : scene >= 0
        ? QByteArray("scene_video_") + QByteArray::number(scene) + "_crop"
        : QByteArray("source_crop_") + QByteArray::number(slot);
    auto *crop = gst_bin_get_by_name(GST_BIN(input ? input->bin : pipeline_), name.constData());
    if (!crop)
        return;
    const auto values = inputFraming_.value(QString::number(slot)).toMap();
    const auto zoom = values.value("zoom", 1.0).toDouble();
    const int width = int(1920 / zoom) & ~1;
    const int height = int(1080 / zoom) & ~1;
    const int left = int((1920 - width) * (values.value("x", 0.0).toDouble() + 1) / 2) & ~1;
    const int top = int((1080 - height) * (values.value("y", 0.0).toDouble() + 1) / 2) & ~1;
    InputFraming::setCrop(crop, left, top, width, height);
    gst_object_unref(crop);
}

bool Studio::isRemotePage(const QUrl &url)
{
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty()
        && url.userInfo().isEmpty() && (url.port() == -1 || url.port() == 443);
}

bool Studio::isNetworkStream(const QUrl &url)
{
    if (!url.isValid() || !url.userInfo().isEmpty() || url.hasFragment())
        return false;
    if (url.scheme() == "ndi") {
        if (!url.path().isEmpty() || (!url.host().isEmpty() && url.port() < 1))
            return false;
        if (!url.hasQuery())
            return !url.host().isEmpty();
        const auto names = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
        if (names.size() != 1 || names.first().first != "name")
            return false;
        const auto &name = names.first().second;
        return !name.trimmed().isEmpty() && name.size() <= 256 && !name.contains(QChar::Null);
    }
    if (url.host().isEmpty())
        return false;
    if (url.scheme() == "rtsp")
        return url.port(554) > 0 && !url.hasQuery();
    if (url.scheme() == "omt")
        return url.port() > 0 && url.path().isEmpty() && !url.hasQuery();
    if (url.scheme() == "http" || url.scheme() == "https")
        return url.port(url.scheme() == "https" ? 443 : 80) > 0;
    if (url.scheme() == "rtmp" || url.scheme() == "rtmps")
        return url.port(url.scheme() == "rtmps" ? 443 : 1935) > 0
            && url.path().split('/', Qt::SkipEmptyParts).size() >= 2;
    if (url.scheme() != "srt" || url.port() < 1 || !url.path().isEmpty())
        return false;
    const auto parameters = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
    QString mode = QStringLiteral("caller");
    QSet<QString> keys;
    for (const auto &[key, value] : parameters) {
        if (keys.contains(key))
            return false;
        keys.insert(key);
        if (key == "mode") {
            if (value != "caller" && value != "listener" && value != "rendezvous")
                return false;
            mode = value;
        } else if (key == "localport" || key == "latency") {
            bool valid = false;
            const auto number = value.toInt(&valid);
            if (!valid || number < 0 || (key == "localport" && (number == 0 || number > 65535)))
                return false;
        } else {
            return false;
        }
    }
    return mode != "rendezvous" || keys.contains(QStringLiteral("localport"));
}

bool Studio::setMediaLocation(MediaInput &input, const QUrl &url, bool explicitNetwork)
{
    if (!explicitNetwork && url.scheme() == "color") {
        const QColor color("#" + url.path());
        if (url.path().size() != 6 || !color.isValid() || !url.authority().isEmpty() || url.hasQuery() || url.hasFragment())
            return false;
        input.solidColor = color;
        input.image = true;
        input.path = "color:" + color.name().mid(1);
        return true;
    }
    if (!explicitNetwork && url.scheme() == "audio-capture" && !url.path().isEmpty()) {
        input.path = url.toString();
        input.audioDevice = url.path();
        input.audioOnly = true;
        input.audio.follow = false;
        return true;
    }
    const bool remote = !explicitNetwork && isRemotePage(url);
    const bool network = !remote && isNetworkStream(url);
    const QFileInfo file(url.toLocalFile());
    if ((explicitNetwork && !network)
        || (!remote && !network && (!url.isLocalFile() || !file.isFile() || !file.isReadable()))) {
        report(tr("Choose a readable local file, a public HTTPS page or a valid network stream address."));
        return false;
    }
    input.path = remote || network ? QString::fromUtf8(url.toEncoded()) : file.absoluteFilePath();
    input.network = network;
    input.web = remote || (!network && isHtmlFile(input.path));
    input.image = !network && !input.web && isImageFile(input.path);
    input.audioOnly = !network && !input.web && !input.image && isAudioFile(input.path);
    if (input.audioOnly)
        input.audio.follow = false;
    input.paused = input.audioOnly;
    return true;
}

QUrl Studio::mediaUrl(const MediaInput &input)
{
    if (input.solidColor.isValid() || !input.audioDevice.isEmpty() || input.network || (input.web && isRemotePage(QUrl(input.path))))
        return QUrl(input.path);
    return QUrl::fromLocalFile(input.path);
}

bool Studio::mediaExists(const MediaInput &input)
{
    if (input.screen || input.solidColor.isValid())
        return true;
    if (!mediaUrl(input).isLocalFile())
        return true;
    const QFileInfo file(input.path);
    return file.isFile() && file.isReadable();
}

bool Studio::sceneReferencesMedia(int slot) const
{
    return canvasReferences(slot) || std::any_of(scenes_.begin(), scenes_.end(), [slot](const auto &scene) { return scene.references(slot); });
}

bool Studio::mediaInputOnAir(const MediaInput &input) const
{
    const bool sendingAudio = input.decoder && input.hasAudio() && !input.paused && input.state != tr("Ended");
    return sourceOnAir(input.slot) || routedVideoUses(input.slot) || (sendingAudio && input.audio.program && !input.audio.follow
        && !input.audio.muted && input.audio.gain > 0.0)
        || (sendingAudio && auxiliaryOnAir(input.slot, input.audio));
}

Studio::MediaInput *Studio::mediaInput(int slot) const
{
    const auto found = std::find_if(mediaInputs_.begin(), mediaInputs_.end(),
                                    [slot](const auto &entry) { return entry->slot == slot; });
    return found == mediaInputs_.end() ? nullptr : found->get();
}

QString Studio::inputName(int slot) const
{
    const int scene = sceneIndex(slot);
    if (scene >= 0 && !scenes_[scene].id.isEmpty())
        return scenes_[scene].name;
    if (slot >= 0 && slot < int(builtInInputNames_.size()))
        return builtInInputNames().at(slot);
    const auto *input = mediaInput(slot);
    return input ? input->name : tr("Unavailable");
}

QVariantList Studio::mediaInputs() const
{
    return mediaInputsMatching({});
}

QVariantList Studio::mediaInputsMatching(const QString &query) const
{
    const auto name = query.trimmed();
    QVariantList result;
    for (const auto &input : mediaInputs_) {
        if (!name.isEmpty() && !input->name.contains(name, Qt::CaseInsensitive))
            continue;
        result.append(QVariantMap{{"slot", input->slot}, {"id", input->id}, {"name", input->name},
                                  {"color", input->solidColor.isValid() ? input->solidColor.name() : QString{}},
                                  {"state", input->state}, {"error", input->loadError},
                                  {"replacing", bool(input->replacement)}, {"path", input->path},
                                  {"image", input->image}, {"web", input->web}, {"screen", input->screen},
                                  {"playlistFallback", input->canBePlaylistFallback()},
                                  {"playlistFallbackReady", input->playlistFallbackReady()},
                                  {"localHtml", input->web && mediaUrl(*input).isLocalFile()},
                                  {"hasWebData", !input->webData.isEmpty() || !input->webDataFeed.url.isEmpty()},
                                  {"webDataStatus", input->webDataFeed.status},
                                  {"webDataPaused", !input->webDataFeed.url.isEmpty() && !input->webDataFeed.active},
                                  {"network", input->network}, {"networkRetryLimit", input->networkRetryLimit},
                                  {"networkRetries", input->networkRetries},
                                  {"canRetryNetwork", input->network && input->bin && !input->decoder && !input->replacement},
                                  {"receivedNetworkAudio", input->receivedNetworkAudio.load(std::memory_order_acquire)},
                                  {"audioOnly", input->audioOnly}, {"audioCapture", !input->audioDevice.isEmpty()},
                                  {"sequenceKind", input->sequenceKind},
                                  {"document", input->image && isPdfFile(input->path)},
                                  {"documentPage", input->documentPage}, {"documentPages", input->documentPages},
                                  {"documentRendering", bool(input->documentRender)},
                                  {"loaded", input->loaded},
                                  {"available", input->bin && input->decoder
                                       && (!input->network || input->state == tr("Receiving"))}});
    }
    return result;
}

QVariantMap Studio::inputVideoDelay(int slot) const
{
    const auto *input = mediaInput(slot);
    if (!input || !input->canDelayVideo())
        return {{"supported", false}};
    gboolean ready = FALSE;
    gboolean memoryLimited = FALSE;
    guint64 losses = 0;
    if (input->bin) {
        auto *delay = gst_bin_get_by_name(GST_BIN(input->bin), "input_video_delay");
        g_object_get(delay, "ready", &ready, "history-losses", &losses, "memory-limited", &memoryLimited, nullptr);
        gst_object_unref(delay);
    }
    return {{"supported", true}, {"delayMs", input->videoDelayMs}, {"limitMs", VideoDelay::maximumMilliseconds(input->hasAlpha())},
            {"ready", ready && input->receivedPicture.load(std::memory_order_acquire)},
            {"memoryLimited", bool(memoryLimited)}, {"historyLosses", qulonglong(losses)}};
}

void Studio::configureInputVideoDelay(int slot, int milliseconds)
{
    auto *input = mediaInput(slot);
    if (!input || !input->canDelayVideo() || milliseconds < 0 || milliseconds > VideoDelay::maximumMilliseconds(input->hasAlpha())
        || input->videoDelayMs == milliseconds)
        return;
    input->videoDelayMs = milliseconds;
    if (input->bin) {
        auto *delay = gst_bin_get_by_name(GST_BIN(input->bin), "input_video_delay");
        g_object_set(delay, "delay-ms", milliseconds, nullptr);
        gst_object_unref(delay);
    }
    emit mediaInputsChanged();
}

void Studio::resetInputVideoDelay(MediaInput &input)
{
    if (!input.bin || input.videoDelayMs == 0)
        return;
    auto *delay = gst_bin_get_by_name(GST_BIN(input.bin), "input_video_delay");
    VideoDelay::resetHistory(delay);
    gst_object_unref(delay);
}

bool Studio::attachMediaInput(MediaInput &input)
{
    const auto videoChannel = channel(input.channelToken, 'v');
    const auto audioChannel = channel(input.channelToken, 'a');
    input.clockedFileAudio = input.audioOnly && input.audioDevice.isEmpty() && mediaUrl(input).isLocalFile()
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_CLOCKED_FILE_AUDIO") == 1;
    const auto audioSource = input.clockedFileAudio
        ? QStringLiteral("appsrc name=input_audio_%1 is-live=true format=time block=false emit-signals=false "
                         "max-bytes=0 max-buffers=32 leaky-type=downstream ").arg(input.slot)
        : QStringLiteral("interaudiosrc name=input_audio_%1 channel=%2 latency-time=20000000 buffer-time=60000000 "
                         "period-time=10000000 ").arg(QString::number(input.slot), audioChannel);
    // Keep the audio sent ahead of its timestamp when the Aux 1 mixer briefly stalls.
    const auto auxQueueTime = input.clockedFileAudio ? QStringLiteral("600000000") : QStringLiteral("200000000");
    auto auxOutput = QStringLiteral("aux_out");
#if defined(Q_OS_WIN)
    // Use the existing Windows audio worker priority for this queue in paired trials.
    if (input.clockedFileAudio && qEnvironmentVariableIntValue("LIVEFORGE_TEST_AUX_QUEUE_PRIORITY") == 1)
        auxOutput = QStringLiteral("bank_audio_delivery_aux_%1").arg(input.slot);
#endif
    const auto auxQueue = QStringLiteral("queue name=%1 max-size-time=%2 leaky=downstream ").arg(auxOutput, auxQueueTime);
    const auto fullCaps = input.hasAlpha() ? LiveForgeMedia::alphaVideoCaps(videoRate_) : LiveForgeMedia::videoCaps(videoRate_);
    input.nativeFileVideo = useNativeFileVideo(input);
    input.fullVideoEnabled = true;
    auto pictureInput = fullCaps;
    if (input.nativeFileVideo) {
        pictureInput = LiveForgeMedia::nativeVideoCaps(videoRate_)
            + QStringLiteral(" ! valve name=file_full_video drop-mode=forward-sticky-events ! videoscale add-borders=true ! ") + fullCaps;
    }
    auto graph = QStringLiteral(
        "intervideosrc channel=%1 timeout=%5 ! %8 ! lfinputframing name=input_crop ! %2 "
        "! lfvideodelay name=input_video_delay ! tee name=canvas_raw_%6 canvas_raw_%6. ! queue max-size-buffers=2 leaky=downstream ! input-selector name=canvas_output_%6 sync-streams=false ! tee name=image allow-not-linked=true "
        "image. ! videocrop name=mix_crop_%6 ! queue name=main_out max-size-buffers=3 leaky=downstream "
        "image. %7! queue name=preview_out max-size-buffers=2 leaky=downstream "
        "%3"
        "! audioconvert ! %4,format=F32LE ! lfaudioprocessor name=input_processor ! level name=input_meter interval=100000000 ! tee name=audio_tap "
        "audio_tap. ! volume name=input_trim ! volume name=input_gain mute=true ! queue name=audio_out max-size-time=200000000 leaky=downstream "
        "audio_tap. ! volume name=auxiliary_gain mute=true ! %9"
    ).arg(videoChannel, fullCaps,
          audioSource, QString::fromLatin1(LiveForgeMedia::audio),
          input.network ? QStringLiteral("1000000000") : QStringLiteral("18446744073709551615"), QString::number(input.slot),
          input.hasAlpha() ? QStringLiteral("! queue max-size-buffers=2 leaky=downstream "
                                            "! valve name=preview_convert_gate drop=true drop-mode=forward-sticky-events ") : QString{}, pictureInput, auxQueue);
    graph += extraAuxiliaryBranches("audio_tap", "input_send", true);
    graph += thumbnailBranch(QStringLiteral("image"), QString::number(input.slot));

    QStringList outputs{"main_out", "preview_out"};
    QStringList targets{"mix", "preview"};
    QStringList gates{QString{}, QString{}};
    for (int scene = 0; scene < int(sceneSlots.size()); ++scene) {
        for (int branch = 0; branch < sceneBranchCount; ++branch) {
            const auto name = sceneInputName(scene, branch);
            const auto outlet = name + "_out";
            if (input.hasAlpha()) {
                const auto gate = outlet + "_gate";
                graph += QStringLiteral(
                    // Isolate each scene's transforms so a second scene cannot
                    // stall the shared image tee when Preview and Program both use it.
                    "image. ! valve name=%1 drop=true drop-mode=forward-sticky-events "
                    "! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
                    "! videocrop name=%2_crop ! videoflip name=%2_rotate ! videobalance name=%2_color ! videoconvert ! lfcubelut name=%2_lut ! videoconvert "
                    "! videoscale ! video/x-raw,width=1920,height=1080,pixel-aspect-ratio=1/1 "
                    "! identity name=%2 silent=true "
                ).arg(gate, outlet);
                targets.append(QStringLiteral("scene_mixer_%1").arg(scene));
                gates.append(gate);
            } else {
                graph += QStringLiteral("image. ! identity name=%1 silent=true ").arg(outlet);
                targets.append(name);
                gates.append(QString{});
            }
            outputs.append(outlet);
        }
    }
    outputs.append("audio_out");
    targets.append("audio_mix");
    gates.append(QString{});
    outputs.append(auxOutput);
    targets.append("aux_mix");
    gates.append(QString{});
    for (int bus = 2; bus <= LiveForgeMedia::auxiliaryBusCount; ++bus) {
        outputs.append(QStringLiteral("input_send_%1").arg(bus));
        targets.append(QStringLiteral("aux_mix_%1").arg(bus));
        gates.append(QString{});
    }

    GError *error = nullptr;
    auto *bin = gst_parse_bin_from_description(graph.toUtf8().constData(), FALSE, &error);
    if (error || !bin) {
        g_clear_error(&error);
        if (bin)
            gst_object_unref(bin);
        return false;
    }

    if (input.network && !input.audioOnly && qEnvironmentVariableIntValue("LIVEFORGE_TEST_RTMP_PICTURE_CLOCK") == 1) {
        const auto scheme = mediaUrl(input).scheme();
        if (scheme == "rtmp" || scheme == "rtmps") {
            // Keep a clock period between the intervideo handoff and the compositor's picture timestamp.
            auto *crop = gst_bin_get_by_name(GST_BIN(bin), "input_crop");
            auto *picture = gst_element_get_static_pad(crop, "src");
            gst_pad_set_offset(picture, gint64(gst_util_uint64_scale_round(1, GST_SECOND, videoRate_)));
            gst_object_unref(picture);
            gst_object_unref(crop);
        }
    }

    for (size_t i = 0; i < input.links.size(); ++i) {
        auto *queue = gst_bin_get_by_name(GST_BIN(bin), outputs[qsizetype(i)].toLatin1().constData());
        auto *source = gst_element_get_static_pad(queue, "src");
        auto *ghost = gst_ghost_pad_new(outputs[qsizetype(i)].toLatin1().constData(), source);
        gst_object_unref(source);
        gst_object_unref(queue);
        if (!ghost || !gst_element_add_pad(bin, ghost)) {
            if (ghost)
                gst_object_unref(ghost);
            gst_object_unref(bin);
            return false;
        }
    }
    if (!gst_bin_add(GST_BIN(pipeline_), bin)) {
        gst_object_unref(bin);
        return false;
    }
    input.bin = bin;
    if (input.hasAlpha()) {
        auto *gate = gst_bin_get_by_name(GST_BIN(bin), "preview_convert_gate");
        auto *out = gst_element_get_static_pad(gate, "src");
        gst_pad_add_probe(out, GST_PAD_PROBE_TYPE_BUFFER, flattenPreviewAlpha, nullptr, nullptr);
        gst_object_unref(out);
        gst_object_unref(gate);
    }
    auto *delay = gst_bin_get_by_name(GST_BIN(bin), "input_video_delay");
    g_object_set(delay, "delay-ms", input.videoDelayMs, nullptr);
    gst_object_unref(delay);
    input.audioProcessor = gst_bin_get_by_name(GST_BIN(bin), "input_processor");
    AudioProcessing::configure(input.audioProcessor, input.audio.processing);
    AudioProcessing::setChannelMatrix(input.audioProcessor, input.audio.channelMatrix);
    if (mediaInput(input.slot) == &input)
        applyInputFraming(input.slot);
    for (size_t i = 0; i < input.links.size(); ++i) {
        auto &link = input.links[i];
        link.target = gst_bin_get_by_name(GST_BIN(pipeline_), targets[qsizetype(i)].toLatin1().constData());
        auto *padTemplate = gst_element_class_get_pad_template(GST_ELEMENT_GET_CLASS(link.target), "sink_%u");
        link.pad = gst_element_request_pad(link.target, padTemplate, nullptr, nullptr);
        auto *source = gst_element_get_static_pad(bin, outputs[qsizetype(i)].toLatin1().constData());
        if (!gates[qsizetype(i)].isEmpty()) {
            // These software scene layers can allocate their own frames. A dormant
            // compositor can leave an allocation query queued across a scene change.
            gst_pad_add_probe(source, GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM,
                +[](GstPad *, GstPadProbeInfo *info, gpointer) {
                    return GST_QUERY_TYPE(GST_PAD_PROBE_INFO_QUERY(info)) == GST_QUERY_ALLOCATION
                        ? GST_PAD_PROBE_DROP : GST_PAD_PROBE_OK;
                }, nullptr, nullptr);
        }
        const bool linked = link.pad && gst_pad_link(source, link.pad) == GST_PAD_LINK_OK;
        gst_object_unref(source);
        if (!linked) {
            detachMediaInput(input);
            return false;
        }
        if (!gates[qsizetype(i)].isEmpty()) {
            link.gate = gst_bin_get_by_name(GST_BIN(bin), gates[qsizetype(i)].toLatin1().constData());
            g_object_set(link.pad, "alpha", 0.0, nullptr);
        }
    }
    g_object_set(input.links[0].pad, "alpha", 0.0, "zorder", guint(input.slot), nullptr);
    input.gain = gst_bin_get_by_name(GST_BIN(bin), "input_gain");
    input.audioTrim = gst_bin_get_by_name(GST_BIN(bin), "input_trim");
    input.audioMeter = gst_bin_get_by_name(GST_BIN(bin), "input_meter");
    input.auxiliaryGain = gst_bin_get_by_name(GST_BIN(bin), "auxiliary_gain");
    g_object_set(input.audioTrim, "volume", input.audio.gain, "mute", input.audio.muted, nullptr);
    applyAuxiliarySend(input.auxiliaryGain, input.slot, input.audio);
    applyExtraAuxiliarySends(bin, "input_send", input.slot, input.audio);
    if (!gst_element_sync_state_with_parent(bin)) {
        detachMediaInput(input);
        return false;
    }
    return true;
}

void Studio::openMediaInput(MediaInput &input)
{
    resetInputVideoDelay(input);
    input.documentRender.reset();
    input.documentPages = 0;
    input.slideTimer.invalidate();
    input.browser.reset();
    input.omt.reset();
    closeDecoder(input.browserAudio);
    closeDecoder(input.decoder);
    input.audioLoopPreroll = false;
    input.audioLoopSegment = false;
    input.audioLoopSegmentDone = false;
    input.receivedPicture.store(false, std::memory_order_relaxed);
    input.lastNetworkPicture.store(0, std::memory_order_relaxed);
    input.receivedNetworkAudio.store(false, std::memory_order_relaxed);
    input.networkReceivingSince = 0;
    input.networkTimer.invalidate();
    input.loadError.clear();
    if (input.screen) {
        input.state = tr("Choose screen");
        return;
    }
    if (!mediaExists(input)) {
        input.state = tr("Missing");
        return;
    }
    if (input.web) {
        openWebInput(input);
        return;
    }
    if (input.network)
        input.paused = false;
    if (input.image) {
        openImageInput(input);
        return;
    }
    const auto url = mediaUrl(input);
    bool overrideAudioLoop = false;
    const int audioLoopMode = qEnvironmentVariableIntValue("LIVEFORGE_TEST_AUDIO_FILE_SEGMENTS", &overrideAudioLoop);
    const auto extension = QFileInfo(url.toLocalFile()).suffix().toLower();
    // The WAV loop can reuse the decoder on both target runtimes.
    const bool useAudioSegments = overrideAudioLoop ? audioLoopMode == 1 : extension == "wav";
    input.audioLoopPreroll = input.audioOnly && url.isLocalFile() && input.files.isEmpty()
        && useAudioSegments;
    if (url.scheme() == "omt") {
        openOmtInput(input);
        return;
    }
    const bool ndi = input.network && url.scheme() == "ndi";
    if (ndi && !ndiAvailable()) {
        input.state = tr("Disconnected");
        input.loadError = tr("NDI input requires the optional GStreamer NDI plugin and NDI runtime.");
        report(input.loadError);
        return;
    }
    const bool rtmp = input.network && (url.scheme() == "rtmp" || url.scheme() == "rtmps");
    // An RTMP playback endpoint is already a live stream. The URI decoder's
    // automatic network buffering can wait indefinitely on a low-bitrate feed.
    const auto decoder = QString::fromLatin1(rtmp ? LiveForgeMedia::rtmpDecoder : LiveForgeMedia::decoder);
    const auto audioSink = QByteArray("bank_audio_out_") + QByteArray::number(input.slot);
    const auto audioDelivery = QStringLiteral("bank_audio_delivery_%1").arg(input.slot);
    const auto pictureChannel = channel(input.channelToken, 'v');
    input.nativeFileVideo = useNativeFileVideo(input);
    const auto pictureCaps = input.nativeFileVideo ? LiveForgeMedia::nativeVideoCaps(videoRate_)
                                                  : LiveForgeMedia::videoCaps(videoRate_);
    QString videoOutput = input.nativeFileVideo ? QString{} : QStringLiteral("videoscale add-borders=true ! ");
    // A byte-limited queue can hold nearly a second of small frames. Bound the
    // clocked picture branch so the parallel ISO queue keeps those frames in order.
    const auto pictureQueue = input.nativeFileVideo ? QStringLiteral("queue max-size-buffers=2") : QStringLiteral("queue");
    videoOutput += QStringLiteral(
        "videorate ! %1 ! tee name=video_output "
        "video_output. ! %3 ! intervideosink name=picture channel=%2 "
        "video_output. ! queue max-size-buffers=4 leaky=downstream ! intervideosink channel=%2-iso async=false ")
        .arg(pictureCaps, pictureChannel, pictureQueue);
    if (url.isLocalFile() && !input.audioOnly && useCompactFileCanvas()) {
        const auto compactOutput = QStringLiteral(
            "videoscale add-borders=true ! videorate ! %1 ! intervideosink %3channel=%2 async=false ")
            .arg(LiveForgeMedia::videoCaps(videoRate_, compactFileCanvasSize.width(), compactFileCanvasSize.height()),
                 input.compactFileCanvasChannel());
        if (omitFullFileTransportForProductionTest_) {
            // The reference Production fixture uses these clips only as canvas layers.
            // Keep the picture sink for availability and end-of-file detection.
            videoOutput = QStringLiteral("identity name=compact_file_pixels ! ")
                + compactOutput.arg(QStringLiteral("name=picture "));
        } else {
            videoOutput = QStringLiteral("tee name=compact_file_pixels "
                "compact_file_pixels. ! queue max-size-buffers=%1 max-size-bytes=0 max-size-time=0 leaky=downstream ! ")
                .arg(input.nativeFileVideo ? 8 : 2) + compactOutput.arg(QString{})
                + QStringLiteral("compact_file_pixels. ! %1 ! ").arg(pictureQueue) + videoOutput;
        }
    }
    const auto ndiDecoder = QStringLiteral("ndisrc name=ndi_input ! ndisrcdemux name=decoder ");
    const auto videoPad = ndi ? QStringLiteral("decoder.video") : QStringLiteral("decoder.");
    const auto audioPad = ndi ? QStringLiteral("decoder.audio") : QStringLiteral("decoder.");
    const auto audioOutput = QStringLiteral(
        "! audio/x-raw ! audioconvert ! audioresample ! %1 %2! tee name=audio_output "
        "audio_output. ! queue name=%5 ! interaudiosink name=%3 channel=%4 async=false "
        "audio_output. ! queue ! interaudiosink channel=%4-iso async=false"
    ).arg(QString::fromLatin1(LiveForgeMedia::audio), sourceAudioPeriodStage(), QString::fromLatin1(audioSink),
          channel(input.channelToken, 'a'), audioDelivery);
    auto graph = (ndi ? ndiDecoder : decoder + QStringLiteral(" name=decoder caps=\"video/x-raw; audio/x-raw\" "))
        + QStringLiteral("%1 ! queue ! video/x-raw ! videoconvert ! %2%3%4 ! queue ")
              .arg(videoPad, QString::fromLatin1(mpegDeinterlacingStage(url)), videoOutput, audioPad) + audioOutput;

    if (input.audioOnly) {
        const auto audioDecoder = ndi ? ndiDecoder : decoder + QStringLiteral(" name=decoder caps=audio/x-raw ");
        const auto source = input.audioDevice.isEmpty() ? audioDecoder + audioPad + QStringLiteral(" ! queue name=") + audioDelivery
                                                        : QStringLiteral("identity name=capture_in");
        const auto async = input.audioLoopPreroll ? QStringLiteral("true") : QStringLiteral("false");
        const auto sink = input.clockedFileAudio
            ? QStringLiteral("fakesink name=picture sync=true signal-handoffs=true async=%1 ts-offset=-120000000").arg(async)
            : QStringLiteral("interaudiosink name=picture channel=%1 async=%2").arg(channel(input.channelToken, 'a'), async);
        graph = QStringLiteral(
            "%1 ! audioconvert name=audio_convert ! audioresample ! %2 %3! %4")
            .arg(source, QString::fromLatin1(LiveForgeMedia::audio), url.isLocalFile() ? sourceAudioPeriodStage() : QString{}, sink);
    }

    GError *error = nullptr;
    input.decoder = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error || !input.decoder) {
        input.loadError = error ? QString::fromUtf8(error->message) : tr("Could not create the video decoder.");
        g_clear_error(&error);
        closeDecoder(input.decoder);
        input.state = tr("Error");
        report(input.loadError);
        return;
    }
#if defined(Q_OS_WIN)
    bool overrideAudioPriority = false;
    const int audioPriority = qEnvironmentVariableIntValue("LIVEFORGE_TEST_BANK_AUDIO_PRIORITY", &overrideAudioPriority);
    const bool prioritizeAudio = overrideAudioPriority ? audioPriority == 1 : input.audioOnly && url.isLocalFile();
    if (prioritizeAudio)
        configureAudioDeliveryPriority(input.decoder);
#endif
    if (!input.audioDevice.isEmpty()) {
        GstElement *capture = nullptr;
        if (input.audioDevice == "default" || input.audioDevice == "system") {
#if defined(Q_OS_WIN)
            capture = gst_element_factory_make("wasapi2src", nullptr);
            if (capture && input.audioDevice == "system")
                g_object_set(capture, "loopback", TRUE, nullptr);
#elif defined(Q_OS_LINUX)
            capture = gst_element_factory_make("pulsesrc", nullptr);
#endif
        } else {
            cameraAudioDevices();
            for (auto *device : audioDevices_) {
                auto *label = gst_device_get_display_name(device);
                const bool matches = input.audioDevice == QString::fromUtf8(label);
                g_free(label);
                if (matches) {
                    capture = gst_device_create_element(device, nullptr);
                    break;
                }
            }
        }
        auto *target = gst_bin_get_by_name(GST_BIN(input.decoder), "capture_in");
        const bool added = capture && gst_bin_add(GST_BIN(input.decoder), capture);
        const bool linked = added && gst_element_link(capture, target);
        gst_object_unref(target);
        if (!linked) {
            if (capture && !added)
                gst_object_unref(capture);
            closeDecoder(input.decoder);
            input.state = tr("Error");
            input.loadError = tr("The selected audio device is unavailable.");
            report(input.loadError);
            return;
        }
    }
    auto *reader = gst_bin_get_by_name(GST_BIN(input.decoder), "decoder");
    const int videoDecoderWorkers = qEnvironmentVariableIntValue("LIVEFORGE_TEST_FILE_DECODER_THREADS");
    if (input.nativeFileVideo && videoDecoderWorkers > 0 && videoDecoderWorkers <= 8) {
        g_signal_connect(input.decoder, "deep-element-added", G_CALLBACK(+[](GstBin *, GstBin *, GstElement *child, gpointer data) {
            auto *factory = gst_element_get_factory(child);
            if (!factory || qstrcmp(GST_OBJECT_NAME(factory), "avdec_h264") != 0)
                return;
            const int workers = GPOINTER_TO_INT(data);
            g_object_set(child, "max-threads", workers, nullptr);
            qInfo() << "Local H.264 decoder workers:" << workers;
        }), GINT_TO_POINTER(videoDecoderWorkers));
    }
    if (input.network && url.scheme() == "rtsp") {
        g_signal_connect(reader, "source-setup", G_CALLBACK(+[](GstElement *, GstElement *source, gpointer) {
            gst_util_set_object_arg(G_OBJECT(source), "protocols", "tcp");
            g_object_set(source, "tcp-timeout", guint64{4000000}, "latency", guint{300}, nullptr);
        }), nullptr);
    }
    const auto uri = url.toEncoded();
    if (ndi) {
        auto *source = gst_bin_get_by_name(GST_BIN(input.decoder), "ndi_input");
        const auto name = QUrlQuery(url).queryItemValue(QStringLiteral("name"), QUrl::FullyDecoded).toUtf8();
        const auto address = url.authority(QUrl::FullyEncoded).toUtf8();
        if (!name.isEmpty())
            g_object_set(source, "ndi-name", name.constData(), nullptr);
        if (!address.isEmpty())
            g_object_set(source, "url-address", address.constData(), nullptr);
        if (input.audioOnly)
            g_object_set(source, "bandwidth", 10, nullptr);
        gst_object_unref(source);
    } else if (rtmp) {
        auto *source = gst_bin_get_by_name(GST_BIN(input.decoder), "rtmp_input");
        gst_base_src_set_live(GST_BASE_SRC(source), TRUE);
        g_object_set(source, "location", uri.constData(), nullptr);
        gst_object_unref(source);
    } else if (reader) {
        g_object_set(reader, "uri", uri.constData(), nullptr);
    }
    if (reader)
        gst_object_unref(reader);
    auto *picture = gst_bin_get_by_name(GST_BIN(input.decoder), "picture");
    auto *pad = gst_element_get_static_pad(picture, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
        +[](GstPad *sourcePad, GstPadProbeInfo *info, gpointer) {
            if (GST_EVENT_TYPE(gst_pad_probe_info_get_event(info)) == GST_EVENT_EOS) {
                auto *sink = gst_pad_get_parent_element(sourcePad);
                if (sink) {
                    gst_element_post_message(sink, gst_message_new_application(
                        GST_OBJECT(sink), gst_structure_new_empty("liveforge-bank-ended")));
                    gst_object_unref(sink);
                }
            }
            return GST_PAD_PROBE_OK;
        }, nullptr, nullptr);
    gst_object_unref(pad);
    gst_object_unref(picture);
    if (input.clockedFileAudio)
        connectClockedFileAudio(input);
    watchMediaPicture(input);
    input.state = input.network ? tr("Connecting") : tr("Loading");
    if (input.network) {
        if (auto *sound = gst_bin_get_by_name(GST_BIN(input.decoder), audioSink.constData())) {
            auto *soundPad = gst_element_get_static_pad(sound, "sink");
            gst_pad_add_probe(soundPad, GST_PAD_PROBE_TYPE_BUFFER,
                +[](GstPad *, GstPadProbeInfo *, gpointer data) {
                    static_cast<std::atomic_bool *>(data)->store(true, std::memory_order_release);
                    return GST_PAD_PROBE_REMOVE;
                }, &input.receivedNetworkAudio, nullptr);
            gst_object_unref(soundPad);
            gst_object_unref(sound);
        }
        input.networkTimer.start();
    }
    const auto state = input.paused || input.audioLoopPreroll ? GST_STATE_PAUSED : GST_STATE_PLAYING;
    if (gst_element_set_state(input.decoder, state) == GST_STATE_CHANGE_FAILURE) {
        if (ndi) {
            auto *bus = gst_element_get_bus(input.decoder);
            auto *message = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
            GError *error = nullptr;
            if (message) {
                gst_message_parse_error(message, &error, nullptr);
                gst_message_unref(message);
            }
            gst_object_unref(bus);
            input.loadError = error ? QString::fromUtf8(error->message) : tr("Could not start the NDI source.");
            g_clear_error(&error);
            report(input.loadError);
        }
        closeDecoder(input.decoder);
        input.state = tr("Error");
    }
}

std::pair<QString, QString> Studio::mediaIsolationChannels(int slot) const
{
    const auto *input = mediaInput(slot);
    if (!input || input->web || input->audioOnly || !input->hasAudio() || !input->bin || !input->decoder || input->replacement
        || !input->receivedPicture.load(std::memory_order_acquire))
        return {};
    const auto suffix = QStringLiteral("-iso");
    return {channel(input->channelToken, 'v') + suffix, channel(input->channelToken, 'a') + suffix};
}

void Studio::watchMediaPicture(MediaInput &input)
{
    auto *sink = gst_bin_get_by_name(GST_BIN(input.decoder), "picture");
    auto *pad = gst_element_get_static_pad(sink, "sink");
    if (input.network) {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
            +[](GstPad *, GstPadProbeInfo *, gpointer data) {
                auto &network = *static_cast<MediaInput *>(data);
                network.lastNetworkPicture.store(gst_util_get_timestamp(), std::memory_order_release);
                network.receivedPicture.store(true, std::memory_order_release);
                return GST_PAD_PROBE_OK;
            }, &input, nullptr);
    } else {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER,
            +[](GstPad *, GstPadProbeInfo *, gpointer data) {
                static_cast<std::atomic_bool *>(data)->store(true, std::memory_order_release);
                return GST_PAD_PROBE_REMOVE;
            }, &input.receivedPicture, nullptr);
    }
    gst_object_unref(pad);
    gst_object_unref(sink);
}

void Studio::openImageInput(MediaInput &input)
{
    input.state = tr("Error");
    if (input.solidColor.isValid()) {
        QImage image(1920, 1080, QImage::Format_ARGB32);
        image.fill(input.solidColor);
        if (!startStillDecoder(input, true) || !publishStill(input, image, false)) {
            closeDecoder(input.decoder);
            input.loadError = tr("Could not start the color source.");
        }
        return;
    }
    if (isPdfFile(input.path)) {
#if defined(LIVEFORGE_QT_PDF)
        if (startStillDecoder(input, true))
            renderDocumentPage(input, input.documentPage);
#else
        input.loadError = tr("PDF sources require a LiveForge build with Qt PDF.");
#endif
        return;
    }
    QImageReader reader(input.path);
    reader.setAutoTransform(true);
    const auto image = reader.read();
    if (!image.isNull() && startStillDecoder(input, false) && !publishStill(input, image, true)) {
        closeDecoder(input.decoder);
        input.state = tr("Error");
    }
}

bool Studio::startStillDecoder(MediaInput &input, bool replaceable)
{
    const auto graph = QStringLiteral(
        "appsrc name=still format=time caps=video/x-raw,format=BGRA,width=1920,height=1080,framerate=0/1,pixel-aspect-ratio=1/1 "
        "! imagefreeze is-live=true allow-replace=%3 ! %1 ! intervideosink name=picture channel=%2"
    ).arg(LiveForgeMedia::alphaVideoCaps(videoRate_), channel(input.channelToken, 'v'),
          replaceable ? QStringLiteral("true") : QStringLiteral("false"));
    GError *error = nullptr;
    input.decoder = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error || !input.decoder) {
        g_clear_error(&error);
        closeDecoder(input.decoder);
        return false;
    }
    watchMediaPicture(input);
    if (gst_element_set_state(input.decoder, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        closeDecoder(input.decoder);
        return false;
    }
    input.state = tr("Loading");
    return true;
}

bool Studio::publishStill(MediaInput &input, const QImage &image, bool complete)
{
    QImage canvas(1920, 1080, QImage::Format_ARGB32);
    if (image.isNull() || canvas.isNull() || !input.decoder)
        return false;
    canvas.fill(Qt::transparent);
    const auto size = image.size().scaled(canvas.size(), Qt::KeepAspectRatio);
    const QPoint center((canvas.width() - size.width()) / 2, (canvas.height() - size.height()) / 2);
    {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRect(center, size), image);
    }
    auto *buffer = gst_buffer_new_allocate(nullptr, canvas.sizeInBytes(), nullptr);
    if (!buffer)
        return false;
    gst_buffer_fill(buffer, 0, canvas.constBits(), canvas.sizeInBytes());
    GST_BUFFER_PTS(buffer) = 0;
    GST_BUFFER_DURATION(buffer) = GST_SECOND / videoRate_;
    auto *source = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(input.decoder), "still"));
    const auto flow = gst_app_src_push_buffer(source, buffer);
    if (complete)
        gst_app_src_end_of_stream(source);
    gst_object_unref(source);
    return flow == GST_FLOW_OK;
}

void Studio::selectDocumentPage(int slot, int page)
{
    auto *input = mediaInput(slot);
    if (!input || !input->loaded || input->replacement || !input->decoder || input->documentRender
        || page < 0 || page >= input->documentPages || page == input->documentPage)
        return;
    renderDocumentPage(*input, page);
}

void Studio::renderDocumentPage(MediaInput &input, int page)
{
#if defined(LIVEFORGE_QT_PDF)
    input.documentRender = std::make_unique<QFutureWatcher<RenderedDocumentPage>>();
    auto *watcher = input.documentRender.get();
    connect(watcher, &QFutureWatcher<RenderedDocumentPage>::finished, this, [this, &input, watcher, page] {
        const auto result = watcher->result();
        input.documentRender.release()->deleteLater();
        if (publishStill(input, result.image, false)) {
            input.documentPage = std::clamp(page, 0, result.pages - 1);
            input.documentPages = result.pages;
            input.loadError.clear();
            input.state = tr("Ready");
        } else {
            input.loadError = tr("The PDF page could not be opened. Check that the file is readable and unlocked.");
            if (!input.documentPages) {
                closeDecoder(input.decoder);
                input.state = tr("Error");
            }
            report(input.loadError);
        }
        emit mediaInputsChanged();
    });
    static QThreadPool renderer;
    renderer.setMaxThreadCount(1);
    watcher->setFuture(QtConcurrent::run(&renderer, [path = input.path, page] {
        QPdfDocument document(nullptr);
        if (document.load(path) != QPdfDocument::Error::None || document.pageCount() <= 0)
            return RenderedDocumentPage{};
        const int index = std::clamp(page, 0, document.pageCount() - 1);
        auto points = document.pagePointSize(index);
        if (!std::isfinite(points.width()) || !std::isfinite(points.height()) || points.isEmpty())
            return RenderedDocumentPage{};
        points.scale(QSizeF(1920, 1080), Qt::KeepAspectRatio);
        const QSize pixels(std::max(1, qRound(points.width())), std::max(1, qRound(points.height())));
        return RenderedDocumentPage{document.render(index, pixels), document.pageCount()};
    }));
    emit mediaInputsChanged();
#else
    Q_UNUSED(input);
    Q_UNUSED(page);
#endif
}

void Studio::configureProductionTestTransports(bool omitFullFileTransport, bool omitFullBrowserTransport)
{
    omitFullFileTransportForProductionTest_ = omitFullFileTransport;
    omitFullBrowserTransportForProductionTest_ = omitFullBrowserTransport;
}

bool Studio::useCompactFileCanvas()
{
    bool overridden = false;
    const int setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_COMPACT_FILE_CANVAS", &overridden);
    return !overridden || setting == 1;
}

bool Studio::useNativeFileVideo(const MediaInput &input) const
{
    return !input.hasAlpha() && !input.screen && !input.network && !input.audioOnly && mediaUrl(input).isLocalFile()
        && useCompactFileCanvas() && !omitFullFileTransportForProductionTest_
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_ALWAYS_FULL_FILE_VIDEO") != 1;
}

bool Studio::needsFullVideo(const MediaInput &input) const
{
    const int slot = input.slot;
    if (!input.receivedPicture.load(std::memory_order_acquire) || !canvasReferences(slot)
        || slot == preview_ || slot == program_ || (transitioning() && slot == fadeTarget_)
        || slot == inputViewerSlot_ || input.videoDelayMs || inputCanvases_.contains(QString::number(slot))
        || thumbnailRequests_.contains(slot) || overlayReferences(slot) || overlayInputLive(slot, true)
        || routedVideoUses(slot) || multiviewUses(slot))
        return true;
    if (std::any_of(scenes_.cbegin(), scenes_.cend(), [slot](const auto &scene) {
        return !scene.id.isEmpty() && scene.references(slot);
    }))
        return true;
    return std::any_of(canvasFullVideoSources_.cbegin(), canvasFullVideoSources_.cend(), [slot](const auto &sources) {
        return sources.contains(slot);
    });
}

void Studio::setFullVideoEnabled(MediaInput &input, bool enabled)
{
    if (input.fullVideoEnabled == enabled)
        return;
    auto *owner = input.web ? input.decoder : input.nativeFileVideo ? input.bin : nullptr;
    if (!owner)
        return;
    if (auto *gate = gst_bin_get_by_name(GST_BIN(owner), input.web ? "browser_full_video" : "file_full_video")) {
        g_object_set(gate, "drop", !enabled, nullptr);
        gst_object_unref(gate);
        input.fullVideoEnabled = enabled;
        if (qEnvironmentVariableIsSet(input.web ? "LIVEFORGE_TRACE_BROWSER_FULL_VIDEO" : "LIVEFORGE_TRACE_FILE_FULL_VIDEO"))
            qInfo().noquote() << (input.web ? "Browser" : "File") << "full-size video"
                              << (enabled ? "enabled" : "idle") << "for input" << input.slot;
    }
}

void Studio::openWebInput(MediaInput &input)
{
    input.state = tr("Error");
    input.browserFrame = {};
    input.fullVideoEnabled = true;
    if (!htmlAvailable()) {
        input.loadError = tr("Browser sources require Edge or Chrome/Chromium and the Python browser runtime.");
        if (input.bin)
            report(input.loadError);
        return;
    }
    auto graph = QStringLiteral(
        "appsrc name=web_frame format=time is-live=true do-timestamp=true max-bytes=0 max-buffers=2 leaky-type=downstream "
        "! %1").arg(LiveForgeMedia::alphaVideoCaps(videoRate_, BrowserRenderer::frameSize.width(), BrowserRenderer::frameSize.height()));
    const bool nativeFeed = useNativeBrowserCanvas();
    const bool compactFeed = useCompactBrowserCanvas();
    const bool fullVideoOnDemand = nativeFeed && !omitFullBrowserTransportForProductionTest_
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_ALWAYS_FULL_BROWSER_VIDEO") != 1;
    if (nativeFeed && (compactFeed || !omitFullBrowserTransportForProductionTest_)) {
        const auto branch = QStringLiteral(
            "browser_pixels. ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream");
        graph += QStringLiteral(" ! tee name=browser_pixels ");
        if (!omitFullBrowserTransportForProductionTest_) {
            graph += branch + QStringLiteral(" ! intervideosink channel=%1 sync=false async=false ")
                .arg(input.nativeBrowserCanvasChannel());
        }
        if (compactFeed) {
            // Resize each captured browser frame before intervideosrc repeats it at the engine rate.
            const int width = compactBrowserCanvasSize.width();
            const int height = compactBrowserCanvasSize.height();
            const auto caps = LiveForgeMedia::alphaVideoCaps(videoRate_, width, height);
            const auto planarConversion = usePlanarCompactBrowserCanvas()
                ? QStringLiteral(" ! videoconvert ! ") + LiveForgeMedia::planarAlphaVideoCaps(videoRate_, width, height)
                : QString{};
            graph += branch + QStringLiteral(" ! videoscale ! %1%2 ! intervideosink channel=%3 sync=false async=false ")
                .arg(caps, planarConversion, input.compactBrowserCanvasChannel());
        }
        graph += branch;
    }
    if (nativeFeed && omitFullBrowserTransportForProductionTest_) {
        graph += QStringLiteral(" ! intervideosink name=picture channel=%1 sync=false async=false")
            .arg(input.nativeBrowserCanvasChannel());
    } else {
        if (fullVideoOnDemand)
            graph += QStringLiteral(" ! valve name=browser_full_video drop-mode=forward-sticky-events");
        graph += QStringLiteral(" ! videoscale ! %1 ! intervideosink name=picture channel=%2 sync=false async=false")
            .arg(LiveForgeMedia::alphaVideoCaps(videoRate_), channel(input.channelToken, 'v'));
    }
    GError *error = nullptr;
    input.decoder = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error || !input.decoder) {
        g_clear_error(&error);
        closeDecoder(input.decoder);
        return;
    }
    watchMediaPicture(input);
    if (gst_element_set_state(input.decoder, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        closeDecoder(input.decoder);
        return;
    }
    input.state = tr("Loading");
    input.browser = std::make_unique<BrowserRenderer>();
#if defined(Q_OS_WIN)
    connect(input.browser.get(), &BrowserRenderer::started, this, [this, &input](qint64 pid) {
        auto *capture = gst_element_factory_make("wasapi2src", nullptr);
        const bool supported = capture && g_object_class_find_property(G_OBJECT_GET_CLASS(capture), "loopback-target-pid");
        if (capture)
            gst_object_unref(capture);
        if (!supported)
            return;
        const auto graph = QStringLiteral(
            "wasapi2src loopback=true loopback-mode=include-process-tree loopback-target-pid=%1 "
            "! audioconvert ! audioresample ! %2 ! interaudiosink channel=%3 sync=false async=false")
            .arg(pid).arg(QString::fromLatin1(LiveForgeMedia::audio), channel(input.channelToken, 'a'));
        GError *error = nullptr;
        input.browserAudio = gst_parse_launch(graph.toUtf8().constData(), &error);
        if (error || !input.browserAudio || gst_element_set_state(input.browserAudio, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            closeDecoder(input.browserAudio);
            g_clear_error(&error);
            report(tr("The page is visible, but isolated browser audio is unavailable on this Windows version."));
        }
        emit audioChannelsChanged();
    });
#endif
    connect(input.browser.get(), &BrowserRenderer::failed, this, [this, &input](const QString &reason) {
        closeDecoder(input.browserAudio);
        closeDecoder(input.decoder);
        input.browserFrame = {};
        input.state = tr("Error");
        input.loadError = reason;
        if (input.bin) {
            for (int index = 0; index < int(scenes_.size()); ++index) {
                if (scenes_[index].references(input.slot))
                    applyScene(index, true);
            }
            updateSceneActivity(true);
            report(tr("Browser input %1 failed. %2").arg(input.name, reason));
            emit mediaInputsChanged();
        }
    });
    connect(input.browser.get(), &BrowserRenderer::frameReady, this, [this, &input, fullVideoOnDemand](const QImage &image) {
        input.browserFrame = image;
        if (!input.decoder)
            return;
        if (fullVideoOnDemand)
            setFullVideoEnabled(input, needsFullVideo(input));
        auto canvas = std::make_unique<QImage>(image);
        auto *buffer = gst_buffer_new_wrapped_full(GST_MEMORY_FLAG_READONLY,
            const_cast<uchar *>(canvas->constBits()), canvas->sizeInBytes(), 0, canvas->sizeInBytes(),
            canvas.get(), [](gpointer picture) { delete static_cast<QImage *>(picture); });
        if (!buffer)
            return;
        canvas.release();
        GST_BUFFER_DURATION(buffer) = GST_SECOND / videoRate_;
        auto *source = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(input.decoder), "web_frame"));
        const auto status = gst_app_src_push_buffer(source, buffer);
        gst_object_unref(source);
        if (status == GST_FLOW_OK && input.state != tr("Ready")) {
            input.state = tr("Ready");
            if (input.bin) {
                for (int index = 0; index < int(scenes_.size()); ++index) {
                    if (scenes_[index].references(input.slot))
                        applyScene(index, true);
                }
                emit mediaInputsChanged();
            }
        }
    });
    input.browser->start(mediaUrl(input), input.webData.isEmpty() && !input.webDataFeed.url.isEmpty()
                         ? QByteArrayLiteral("{}") : input.webData);
}

bool Studio::omtAvailable() const
{
    return OmtReceiver::available();
}

void Studio::openOmtInput(MediaInput &input)
{
    input.state = tr("Error");
    if (!omtAvailable()) {
        input.loadError = tr("OMT input requires the LiveForge OMT receiver and its SDK libraries.");
        if (input.bin)
            report(input.loadError);
        return;
    }
    const auto graph = QStringLiteral(
        "appsrc name=omt_video format=time is-live=true max-bytes=0 max-buffers=3 leaky-type=downstream "
        "! videoconvert ! videoscale add-borders=true ! videorate ! %1 ! tee name=omt_picture "
        "omt_picture. ! queue max-size-buffers=3 leaky=downstream ! intervideosink name=picture channel=%2 sync=false async=false "
        "omt_picture. ! queue max-size-buffers=3 leaky=downstream ! intervideosink channel=%2-iso sync=false async=false "
        "appsrc name=omt_audio format=time is-live=true max-bytes=0 max-buffers=8 leaky-type=downstream "
        "! audioconvert ! audioresample ! %3 ! tee name=omt_sound "
        "omt_sound. ! queue ! interaudiosink name=omt_audio_out channel=%4 sync=false async=false "
        "omt_sound. ! queue ! interaudiosink channel=%4-iso sync=false async=false")
        .arg(LiveForgeMedia::videoCaps(videoRate_), channel(input.channelToken, 'v'),
             QString::fromLatin1(LiveForgeMedia::audio), channel(input.channelToken, 'a'));
    GError *error = nullptr;
    input.decoder = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (error || !input.decoder) {
        input.loadError = error ? QString::fromUtf8(error->message) : tr("Could not create the OMT input pipeline.");
        g_clear_error(&error);
        closeDecoder(input.decoder);
        return;
    }
    watchMediaPicture(input);
    auto *sound = gst_bin_get_by_name(GST_BIN(input.decoder), "omt_audio_out");
    auto *pad = gst_element_get_static_pad(sound, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *, gpointer data) {
        auto &source = *static_cast<MediaInput *>(data);
        source.receivedNetworkAudio.store(true, std::memory_order_release);
        if (source.audioOnly)
            source.lastNetworkPicture.store(gst_util_get_timestamp(), std::memory_order_release);
        return source.audioOnly ? GST_PAD_PROBE_OK : GST_PAD_PROBE_REMOVE;
    }, &input, nullptr);
    gst_object_unref(pad);
    gst_object_unref(sound);
    if (gst_element_set_state(input.decoder, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        input.loadError = tr("Could not start the OMT input pipeline.");
        closeDecoder(input.decoder);
        return;
    }
    input.omt = std::make_unique<OmtReceiver>();
    connect(input.omt.get(), &OmtReceiver::failed, this, [this, &input](const QString &reason) {
        input.state = tr("Error");
        input.loadError = reason;
        if (input.bin) {
            report(reason);
            emit mediaInputsChanged();
        }
    });
    input.state = tr("Connecting");
    input.networkTimer.start();
    input.omt->start(mediaUrl(input), input.decoder);
}

void Studio::detachMediaInput(MediaInput &input)
{
    input.documentRender.reset();
    input.documentPages = 0;
    if (input.replacement) {
        detachMediaInput(*input.replacement);
        input.replacement.reset();
    }
    input.browser.reset();
    input.omt.reset();
    closeDecoder(input.browserAudio);
    closeDecoder(input.decoder);
#if defined(Q_OS_LINUX)
    input.portal.reset();
#endif
    if (!input.bin)
        return;
    // Wake queued mixer queries before waiting for the old input's filter pads to stop.
    for (const auto &link : input.links) {
        if (link.pad && GST_IS_AGGREGATOR(link.target))
            gst_pad_send_event(link.pad, gst_event_new_flush_start());
    }
    gst_element_set_state(input.bin, GST_STATE_NULL);
    for (auto &link : input.links) {
        if (link.pad) {
            if (auto *source = gst_pad_get_peer(link.pad)) {
                gst_pad_unlink(source, link.pad);
                gst_object_unref(source);
            }
            gst_element_release_request_pad(link.target, link.pad);
            gst_object_unref(link.pad);
        }
        if (link.target)
            gst_object_unref(link.target);
        if (link.gate)
            gst_object_unref(link.gate);
        link = {};
    }
    if (input.gain)
        gst_object_unref(input.gain);
    if (input.audioTrim)
        gst_object_unref(input.audioTrim);
    if (input.audioMeter)
        gst_object_unref(input.audioMeter);
    gst_clear_object(&input.audioProcessor);
    if (input.auxiliaryGain)
        gst_object_unref(input.auxiliaryGain);
    gst_bin_remove(GST_BIN(pipeline_), input.bin);
    input.gain = nullptr;
    input.audioTrim = nullptr;
    input.audioMeter = nullptr;
    input.auxiliaryGain = nullptr;
    input.audio.peak = 0.0;
    input.bin = nullptr;
}

bool Studio::screenCaptureAvailable() const
{
#if defined(Q_OS_LINUX)
    if (!QDBusConnection::sessionBus().isConnected())
        return false;
    const char *factory = "pipewiresrc";
#elif defined(Q_OS_WIN)
    const char *factory = "d3d11screencapturesrc";
#else
    const char *factory = nullptr;
#endif
    auto *capture = factory ? gst_element_factory_find(factory) : nullptr;
    if (!capture)
        return false;
    gst_object_unref(capture);
    return true;
}

int Studio::addScreenInput(bool cursor)
{
    if (!pipeline_ || !screenCaptureAvailable()) {
        report(tr("The screen capture backend is unavailable."));
        return -1;
    }
    const int slot = nextMediaSlot();
    if (slot < 0) {
        report(tr("The project media library is full."));
        return -1;
    }
    auto input = std::make_unique<MediaInput>();
    input->slot = slot;
    input->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    input->name = tr("Screen share");
    input->screen = true;
    input->screenCursor = cursor;
    mediaInputs_.push_back(std::move(input));
    if (!setMediaInputLoaded(slot, true)) {
        mediaInputs_.pop_back();
        return -1;
    }
    shareScreenInput(slot);
    return slot;
}

void Studio::shareScreenInput(int slot)
{
    auto *input = mediaInput(slot);
    if (!input || !input->screen || input->decoder || input->state == tr("Selecting screen"))
        return;
    if (!screenCaptureAvailable()) {
        report(tr("The screen capture backend is unavailable."));
        return;
    }
    if (!input->loaded && !setMediaInputLoaded(slot, true))
        return;
#if defined(Q_OS_LINUX)
    input->portal = std::make_unique<ScreenPortal>();
    auto *portal = input->portal.get();
    connect(portal, &ScreenPortal::stopped, this, [this, input](const QString &reason) {
        stopScreenInput(*input);
        input->loadError = reason;
        report(reason);
        emit mediaInputsChanged();
    });
    connect(portal, &ScreenPortal::ready, this, [this, input](int fd, uint node, const QString &serial) {
        if (!openScreenDecoder(*input, QStringLiteral("pipewiresrc name=capture keepalive-time=100 provide-clock=false")))
            return;
        auto *capture = gst_bin_get_by_name(GST_BIN(input->decoder), "capture");
        g_object_set(capture, "fd", fd, nullptr);
        if (!serial.isEmpty() && g_object_class_find_property(G_OBJECT_GET_CLASS(capture), "target-object"))
            g_object_set(capture, "target-object", serial.toLatin1().constData(), nullptr);
        else
            g_object_set(capture, "path", QByteArray::number(node).constData(), nullptr);
        gst_object_unref(capture);
        startScreenDecoder(*input);
    });
    input->state = tr("Selecting screen");
    emit mediaInputsChanged();
    portal->start(input->screenCursor);
#elif defined(Q_OS_WIN)
    const auto targets = desktopTargets();
    if (targets.isEmpty())
        report(tr("No display or window is available to share."));
    else
        emit desktopTargetRequested(input->id, targets);
#endif
}

void Studio::shareDesktopTarget(const QString &inputId, const QString &targetId)
{
#if defined(Q_OS_WIN)
    const auto entry = std::find_if(mediaInputs_.begin(), mediaInputs_.end(), [&inputId](const auto &input) {
        return input->id == inputId;
    });
    if (entry == mediaInputs_.end())
        return;
    auto &input = **entry;
    if (!input.screen || !input.loaded || input.decoder)
        return;
    const auto targets = desktopTargets();
    if (std::none_of(targets.begin(), targets.end(), [&targetId](const QVariant &target) {
            return target.toMap().value("id").toString() == targetId;
        })) {
        report(tr("That display or window is no longer available. Open the picker again."));
        return;
    }
    const bool window = targetId.startsWith(QStringLiteral("window:"));
    auto source = QStringLiteral("d3d11screencapturesrc name=capture show-cursor=%1 %2=%3")
        .arg(input.screenCursor ? QStringLiteral("true") : QStringLiteral("false"),
             window ? QStringLiteral("window-handle") : QStringLiteral("monitor-handle"),
             targetId.section(':', 1, 1));
    if (window)
        source += QStringLiteral(" capture-api=wgc show-border=true");
    if (openScreenDecoder(input, source))
        startScreenDecoder(input);
#else
    Q_UNUSED(inputId);
    Q_UNUSED(targetId);
#endif
}

bool Studio::openScreenDecoder(MediaInput &input, const QString &source)
{
    // Capture devices can have a fixed or variable frame rate. Normalize the
    // pictures after capture, where the driver does not have to match Program.
    const auto graph = QStringLiteral(
        "%1 ! video/x-raw ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream "
        "! videoconvert ! videoscale add-borders=true ! videorate ! %2 "
        "! intervideosink name=picture channel=%3 sync=false async=false"
    ).arg(source, LiveForgeMedia::videoCaps(videoRate_), channel(input.channelToken, 'v'));
    input.loadError.clear();
    GError *error = nullptr;
    input.decoder = gst_parse_launch(graph.toUtf8().constData(), &error);
    if (!error && input.decoder)
        return true;
    const auto detail = error ? QString::fromUtf8(error->message) : QString{};
    g_clear_error(&error);
    stopScreenInput(input);
    input.loadError = tr("Could not open screen capture. %1").arg(detail);
    report(input.loadError);
    emit mediaInputsChanged();
    return false;
}

void Studio::startScreenDecoder(MediaInput &input)
{
    input.receivedPicture.store(false, std::memory_order_relaxed);
    watchMediaPicture(input);
    if (gst_element_set_state(input.decoder, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        stopScreenInput(input);
        input.loadError = tr("Could not start screen capture.");
        report(input.loadError);
    } else {
        input.screenOpening.start();
        input.state = tr("Opening screen");
    }
    emit mediaInputsChanged();
}

void Studio::stopScreenInput(MediaInput &input)
{
    closeDecoder(input.decoder);
#if defined(Q_OS_LINUX)
    if (input.portal)
        input.portal->close();
#endif
    input.screenOpening.invalidate();
    input.state = tr("Choose screen");
}

void Studio::stopScreenInput(int slot)
{
    if (auto *input = mediaInput(slot); input && input->screen) {
        stopScreenInput(*input);
        report({});
        emit mediaInputsChanged();
    }
}

void Studio::clearMediaInputs()
{
    for (auto &input : mediaInputs_)
        detachMediaInput(*input);
    mediaInputs_.clear();
    ndiTally_.update({});
}

int Studio::addMediaInput(const QUrl &url, bool load)
{
    return addMediaInput(url, load, false);
}

int Studio::addNetworkInput(const QUrl &url, bool load)
{
    return addMediaInput(url, load, true);
}

bool Studio::startNdiDiscovery()
{
    if (ndiDiscovery_)
        return true;
    if (!ndiAvailable())
        return false;
    auto *provider = gst_device_provider_factory_get_by_name("ndideviceprovider");
    if (!provider)
        return false;
    if (!gst_device_provider_start(provider)) {
        gst_object_unref(provider);
        return false;
    }
    // Poll the device list directly. Discovery changes do not need a second queue of bus messages.
    auto *bus = gst_device_provider_get_bus(provider);
    gst_bus_set_flushing(bus, TRUE);
    gst_object_unref(bus);
    ndiDiscovery_ = provider;
    return true;
}

QVariantList Studio::ndiSources() const
{
    if (!ndiDiscovery_)
        return {};
    QMap<QString, QVariantMap> sources;
    auto *devices = gst_device_provider_get_devices(ndiDiscovery_);
    for (auto *item = devices; item; item = item->next) {
        auto *display = gst_device_get_display_name(GST_DEVICE(item->data));
        const auto name = QString::fromUtf8(display);
        g_free(display);
        QUrl url;
        url.setScheme(QStringLiteral("ndi"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("name"), QString::fromLatin1(QUrl::toPercentEncoding(name)));
        url.setQuery(query);
        if (isNetworkStream(url))
            sources.insert(name, {{"name", name}, {"url", QString::fromUtf8(url.toEncoded())}});
    }
    g_list_free_full(devices, gst_object_unref);
    QVariantList result;
    for (const auto &source : sources)
        result.append(source);
    return result;
}

int Studio::addMediaInput(const QUrl &url, bool load, bool explicitNetwork)
{
    if (!pipeline_)
        return -1;
    const int slot = nextMediaSlot();
    if (slot < 0) {
        report(tr("The project media library is full."));
        return -1;
    }
    auto input = std::make_unique<MediaInput>();
    if (!setMediaLocation(*input, url, explicitNetwork))
        return -1;
    input->slot = slot;
    input->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    input->state = tr("In library");
    input->name = (url.isLocalFile() ? QFileInfo(input->path).completeBaseName() : url.host()).left(80);
    if (url.scheme() == "ndi") {
        const auto name = QUrlQuery(url).queryItemValue(QStringLiteral("name"), QUrl::FullyDecoded);
        if (!name.isEmpty())
            input->name = name.left(80);
    }
    if (input->name.isEmpty())
        input->name = tr("Media %1").arg(slot - firstMediaSlot + 1);
    mediaInputs_.push_back(std::move(input));
    if (load) {
        if (setMediaInputLoaded(slot, true))
            return slot;
        mediaInputs_.pop_back();
        return -1;
    }
    emit mediaInputsChanged();
    return slot;
}

bool Studio::setMediaInputLoaded(int slot, bool load)
{
    auto *input = mediaInput(slot);
    if (!pipeline_ || !input)
        return false;
    if (input->loaded == load)
        return true;
    if (load) {
        if (std::count_if(mediaInputs_.begin(), mediaInputs_.end(), [](const auto &entry) {
            return entry->loaded;
        }) >= maxLoadedMedia) {
            report(tr("%1 sources are already loaded. Unload one first.").arg(maxLoadedMedia));
            return false;
        }
        if (!attachMediaInput(*input)) {
            report(tr("Could not load the media source."));
            return false;
        }
        report({});
        input->networkRetries = 0;
        openMediaInput(*input);
        updateMediaMix(mixAmount_);
    } else {
        if (isoActive(slot)) {
            report(tr("Stop the source ISO before unloading it."));
            return false;
        }
        if (routedVideoUses(slot)) {
            report(tr("Stop the output using this source before unloading it."));
            return false;
        }
        if (mediaInputOnAir(*input) || sceneReferencesMedia(slot)) {
                report(tr("Remove the source from Program, recording audio and scenes before unloading it."));
            return false;
        }
        if (preview_ == slot)
            select(1);
        if (previewAudio_ == slot) {
            previewAudio_ = -1;
            emit selectionChanged();
        }
        discardSceneHistoryForSource(slot);
        detachMediaInput(*input);
        input->state = mediaExists(*input) ? tr("In library") : tr("Missing");
        report({});
    }
    input->loaded = load;
    emit mediaInputsChanged();
    return true;
}

void Studio::setNetworkRetryLimit(int slot, int limit)
{
    auto *input = mediaInput(slot);
    if (!input || !input->network || input->replacement || limit < -1 || limit > maxNetworkRetryLimit
        || input->networkRetryLimit == limit)
        return;
    input->networkRetryLimit = limit;
    if (input->bin && !input->decoder)
        scheduleNetworkRetry(*input);
    emit mediaInputsChanged();
}

void Studio::retryNetworkInput(int slot)
{
    auto *input = mediaInput(slot);
    if (!input || !input->network || !input->bin || input->decoder || input->replacement)
        return;
    input->networkRetries = 0;
    openMediaInput(*input);
    if (!transitioning())
        updateMediaMix(1);
    emit mediaInputsChanged();
}

int Studio::duplicateMediaInput(int slot)
{
    const auto *input = mediaInput(slot);
    if (!input || input->screen)
        return -1;
    const auto name = input->name.left(72) + tr(" copy");
    const auto audio = input->audio;
    const int duplicate = addMediaInput(mediaUrl(*input), false, input->network);
    if (duplicate >= 0) {
        auto *copy = mediaInput(duplicate);
        copy->audio = audio;
        copy->audio.peak = 0.0;
        copy->audioOnly = input->audioOnly;
        copy->loop = input->loop;
        copy->videoDelayMs = input->videoDelayMs;
        copy->documentPage = input->documentPage;
        copy->webData = input->webData;
        copy->webDataFeed.url = input->webDataFeed.url;
        copy->webDataFeed.fields = input->webDataFeed.fields;
        copy->webDataFeed.csv = input->webDataFeed.csv;
        copy->webDataFeed.active = copy->webDataFeed.url.isLocalFile();
        copy->networkRetryLimit = input->networkRetryLimit;
        copy->files = input->files;
        copy->imageSeconds = input->imageSeconds;
        copy->sequenceKind = input->sequenceKind;
        copy->itemIndex = input->itemIndex;
        copy->paused = true;
        renameMediaInput(duplicate, name);
    }
    return duplicate;
}

void Studio::relinkMediaInput(int slot, const QUrl &url)
{
    auto *input = mediaInput(slot);
    const QFileInfo file(url.toLocalFile());
    const bool remote = isRemotePage(url);
    if (!input || input->screen || input->network || !pipeline_
        || (!remote && (!url.isLocalFile() || !file.isFile() || !file.isReadable())))
        return;
    if (isoActive(slot)) {
        report(tr("Stop the source ISO before relinking it."));
        return;
    }
    if (input->replacement) {
        report(tr("A replacement is already being prepared."));
        return;
    }
    if (mediaInputOnAir(*input)) {
        report(tr("Take the input off Program before relinking it."));
        return;
    }
    const bool web = remote || isHtmlFile(file.filePath());
    if (input->web != web || (!web && input->image != isImageFile(file.filePath()))) {
        report(tr("Choose another source of the same type."));
        return;
    }
    if (input->loaded && !input->bin) {
        if (!attachMediaInput(*input)) {
            report(tr("Could not attach the media input."));
            return;
        }
        for (int index = 0; index < int(scenes_.size()); ++index) {
            if (scenes_[index].references(slot))
                applyScene(index);
        }
    }
    if (!isPdfFile(input->path) || !isPdfFile(file.filePath()))
        input->documentPage = 0;
    if (input->web && url != mediaUrl(*input)) {
        input->webData.clear();
        input->webDataFeed = {};
    }
    input->path = remote ? QString::fromUtf8(url.toEncoded()) : file.absoluteFilePath();
    report({});
    if (input->loaded) {
        openMediaInput(*input);
        updateSceneActivity(true);
    } else {
        input->state = tr("In library");
    }
    emit mediaInputsChanged();
}

bool Studio::changeMediaSource(const QString &id, const QUrl &url)
{
    return stageMediaReplacement(id, url, {});
}

bool Studio::stageMediaReplacement(const QString &id, const QUrl &url, const QByteArray &webData,
                                   const QUrl &feed, bool csv, bool active, const QJsonObject &fields)
{
    const auto found = std::find_if(mediaInputs_.begin(), mediaInputs_.end(),
                                    [&id](const auto &entry) { return entry->id == id; });
    if (!pipeline_ || found == mediaInputs_.end()) {
        report(tr("The input is no longer in this project."));
        return false;
    }
    auto &input = **found;
    if (input.solidColor.isValid() || url.scheme() == "color") {
        report(tr("Use Change color to edit a solid color input."));
        return false;
    }
    if (isoActive(input.slot)) {
        report(tr("Stop the source ISO before changing its media."));
        return false;
    }
    if (mediaInputOnAir(input)) {
        report(tr("Take the input off Program before changing its source."));
        return false;
    }
    if (input.replacement) {
        report(tr("A replacement is already being prepared."));
        return false;
    }

    auto next = std::make_unique<MediaInput>();
    if (!setMediaLocation(*next, url, input.network && isNetworkStream(url)))
        return false;
    next->webData = webData;
    next->webDataFeed.url = feed;
    next->webDataFeed.fields = fields;
    next->webDataFeed.csv = csv;
    next->webDataFeed.active = active;
    if (!feed.isEmpty())
        next->webDataFeed.status = active ? tr("Waiting for graphics data") : tr("Graphics data feed paused");
    next->slot = input.slot;
    next->id = input.id;
    next->name = input.name;
    next->loaded = input.loaded;
    if (next->network && input.network)
        next->networkRetryLimit = input.networkRetryLimit;
    if (input.audioOnly && !next->web && !next->image)
        next->audioOnly = true;
    if (next->canDelayVideo())
        next->videoDelayMs = std::min(input.videoDelayMs, VideoDelay::maximumMilliseconds(next->hasAlpha()));
    next->audio = input.audio;
    next->audio.peak = 0.0;
    if (next->audioOnly)
        next->audio.follow = false;
    if (!next->loaded) {
        next->state = tr("In library");
        *found = std::move(next);
    } else {
        openMediaInput(*next);
        if (!next->decoder || next->state == tr("Error")) {
            report(next->loadError.isEmpty() ? tr("The replacement source could not open.") : next->loadError);
            detachMediaInput(*next);
            return false;
        }
        input.replacementStarted.start();
        input.replacement = std::move(next);
    }
    report({});
    emit mediaInputsChanged();
    return true;
}

bool Studio::loadWebInputData(const QString &id, const QUrl &file)
{
    const auto found = std::find_if(mediaInputs_.cbegin(), mediaInputs_.cend(),
                                    [&id](const auto &input) { return input->id == id; });
    if (found == mediaInputs_.cend() || !(*found)->web || !mediaUrl(**found).isLocalFile()) {
        report(tr("Choose a local HTML source."));
        return false;
    }
    const auto page = mediaUrl(**found);
    if (file.isEmpty())
        return stageMediaReplacement(id, page, {});

    QFile data(file.toLocalFile());
    if (!file.isLocalFile() || !QFileInfo(data).isFile() || !data.open(QIODevice::ReadOnly)) {
        report(tr("Could not read the graphics data file."));
        return false;
    }
    const auto raw = data.read(BrowserRenderer::graphicsDataLimit + 1);
    const auto document = QJsonDocument::fromJson(raw);
    if (raw.size() > BrowserRenderer::graphicsDataLimit || !document.isObject()) {
        report(tr("Choose a JSON object no larger than 64 KiB."));
        return false;
    }
    const auto compact = document.toJson(QJsonDocument::Compact);
    if (compact.size() > BrowserRenderer::graphicsDataLimit) {
        report(tr("Choose a JSON object no larger than 64 KiB."));
        return false;
    }
    return stageMediaReplacement(id, page, compact);
}

bool Studio::linkWebInputData(const QString &id, const QString &address, bool csv, const QString &mapping)
{
    const auto found = std::find_if(mediaInputs_.cbegin(), mediaInputs_.cend(),
                                    [&id](const auto &input) { return input->id == id; });
    if (found == mediaInputs_.cend() || !(*found)->web || !mediaUrl(**found).isLocalFile()) {
        report(tr("Choose a local HTML source."));
        return false;
    }
    const QUrl entered(address);
    const auto feed = entered.isLocalFile() && QFileInfo(entered.toLocalFile()).isFile()
        ? QUrl::fromLocalFile(QFileInfo(entered.toLocalFile()).absoluteFilePath()) : overlayDataAddress(address);
    if (feed.isEmpty()) {
        report(tr("Choose a data file or enter an HTTP or HTTPS feed address."));
        return false;
    }
    QJsonObject fields;
    if (!mapping.trimmed().isEmpty()) {
        const auto document = QJsonDocument::fromJson(mapping.toUtf8());
        fields = document.object();
        if (mapping.size() > 16384 || !document.isObject() || !validWebDataFields(fields, csv)) {
            report(tr("Enter a JSON object that maps graphics keys to feed fields."));
            return false;
        }
    }
    return stageMediaReplacement(id, mediaUrl(**found), (*found)->webData, feed, csv, true, fields);
}

void Studio::startWebInputData(int slot)
{
    auto *input = mediaInput(slot);
    if (!input || input->webDataFeed.url.isEmpty() || input->webDataFeed.active)
        return;
    input->webDataFeed.active = true;
    input->webDataFeed.status = tr("Waiting for graphics data");
    emit mediaInputsChanged();
}

void Studio::reloadWebInput(int slot)
{
    const auto *input = mediaInput(slot);
    if (!input || !input->web || !input->loaded)
        return;
    const auto page = mediaUrl(*input);
    if (page.isLocalFile())
        stageMediaReplacement(input->id, page, input->webData, input->webDataFeed.url,
                              input->webDataFeed.csv, input->webDataFeed.active, input->webDataFeed.fields);
    else
        relinkMediaInput(slot, page);
}

void Studio::renameMediaInput(int slot, const QString &name)
{
    auto *input = mediaInput(slot);
    const auto value = name.trimmed();
    if (!input || value.isEmpty() || value.size() > 80 || input->name == value)
        return;
    input->name = value;
    emit mediaInputsChanged();
    if (std::any_of(guestRoutes_.cbegin(), guestRoutes_.cend(),
                    [slot](const auto &route) { return route.guest.slot == slot; }))
        emit guestReturnsChanged();
}

void Studio::moveMediaInput(int slot, int steps)
{
    if (steps != -1 && steps != 1)
        return;
    for (size_t i = 0; i < mediaInputs_.size(); ++i) {
        if (mediaInputs_[i]->slot != slot)
            continue;
        const auto target = qsizetype(i) + steps;
        if (target >= 0 && target < qsizetype(mediaInputs_.size())) {
            std::swap(mediaInputs_[i], mediaInputs_[target]);
            emit mediaInputsChanged();
        }
        return;
    }
}

void Studio::removeMediaInput(int slot)
{
    const auto found = std::find_if(mediaInputs_.begin(), mediaInputs_.end(),
                                   [slot](const auto &input) { return input->slot == slot; });
    if (found == mediaInputs_.end())
        return;
    if (isoActive(slot)) {
        report(tr("Stop the source ISO before deleting it."));
        return;
    }
    if (routedVideoUses(slot)) {
        report(tr("Stop the output using this source before deleting it."));
        return;
    }
    if (mediaInputOnAir(**found) || sceneReferencesMedia(slot) || overlayReferences(slot)) {
        report(tr("Take this source off Program, mute its independent audio and remove scene/overlay references before deleting it."));
        return;
    }
    if (preview_ == slot)
        select(1);
    if (previewAudio_ == slot) {
        previewAudio_ = -1;
        emit selectionChanged();
    }
    discardSceneHistoryForSource(slot);
    detachMediaInput(**found);
    overlayPreferences_.remove((*found)->id);
    mediaInputs_.erase(found);
    inputCanvases_.remove(QString::number(slot));
    canvasStructures_.remove(slot);
    canvasFullVideoSources_.remove(slot);
    canvasGeometry_.remove(slot);
    inputCameraMoves_.remove(slot);
    emit inputCanvasesChanged();
    inputFraming_.remove(QString::number(slot));
    emit inputFramingChanged();
    if (auxiliaryExcludedSource_ == slot)
        setAuxiliaryExcludedSource(noAuxiliaryExclusion);
    report({});
    emit mediaInputsChanged();
}

void Studio::playMediaInput(int slot, bool play)
{
    auto *input = mediaInput(slot);
    if (!input || !input->bin || !input->hasAudio() || input->web || input->network)
        return;
    input->paused = !play;
    input->stopped = false;
    if (play && (!input->decoder || input->state == tr("Ended"))) {
        openMediaInput(*input);
        if (!transitioning())
            updateMediaMix(1);
        emit mediaInputsChanged();
    } else if (input->decoder && (!play || !input->audioLoopPreroll)) {
        gst_element_set_state(input->decoder, play ? GST_STATE_PLAYING : GST_STATE_PAUSED);
    }
}

void Studio::scheduleNetworkRetry(MediaInput &input)
{
    if (input.networkRetriesRemaining()) {
        input.networkTimer.start();
        input.state = tr("Reconnecting");
    } else {
        input.networkTimer.invalidate();
        input.state = tr("Disconnected");
    }
}

bool Studio::pollMediaInput(MediaInput &input)
{
    if (input.browserAudio) {
        auto *audioBus = gst_element_get_bus(input.browserAudio);
        bool failed = false;
        while (auto *event = gst_bus_pop(audioBus)) {
            failed |= GST_MESSAGE_TYPE(event) == GST_MESSAGE_ERROR;
            gst_message_unref(event);
        }
        gst_object_unref(audioBus);
        if (failed) {
            closeDecoder(input.browserAudio);
            report(tr("Browser audio could not start. The page remains available without audio."));
            emit audioChannelsChanged();
        }
    }
    const auto previous = input.state;
    const auto previousRetries = input.networkRetries;
    if (input.network && !input.decoder && input.bin) {
        if (input.state == tr("Error")) {
            scheduleNetworkRetry(input);
        } else if (input.state == tr("Reconnecting") && input.networkTimer.hasExpired(networkRetryDelayMs)) {
            ++input.networkRetries;
            openMediaInput(input);
            if (!transitioning())
                updateMediaMix(1);
        }
        return previous != input.state || previousRetries != input.networkRetries;
    }
    if (!input.decoder)
        return false;
    auto *bus = gst_element_get_bus(input.decoder);
    bool networkLatencyChanged = false;
    while (auto *message = gst_bus_pop(bus)) {
        const auto type = GST_MESSAGE_TYPE(message);
        networkLatencyChanged |= type == GST_MESSAGE_LATENCY;
        if (input.screen && (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS)) {
            GError *error = nullptr;
            if (type == GST_MESSAGE_ERROR)
                gst_message_parse_error(message, &error, nullptr);
            const auto detail = error ? QString::fromUtf8(error->message) : tr("The capture source stopped.");
            g_clear_error(&error);
            gst_message_unref(message);
            stopScreenInput(input);
            input.loadError = detail;
            report(tr("Screen capture ended. %1").arg(detail));
            break;
        }
        if (type == GST_MESSAGE_ERROR) {
            GError *error = nullptr;
            gst_message_parse_error(message, &error, nullptr);
            if (error)
                input.loadError = QString::fromUtf8(error->message);
            g_clear_error(&error);
            gst_message_unref(message);
            input.state = tr("Error");
            if (input.bin)
                report(tr("Input %1: %2").arg(input.name, input.loadError));
            input.browser.reset();
            input.omt.reset();
            closeDecoder(input.decoder);
            if (input.web)
                input.browserFrame = {};
            if (input.gain)
                g_object_set(input.gain, "mute", TRUE, nullptr);
            break;
        }
        if (type == GST_MESSAGE_SEGMENT_DONE && input.audioLoopSegment) {
            input.audioLoopSegmentDone = true;
        } else if (type == GST_MESSAGE_EOS || (type == GST_MESSAGE_APPLICATION
            && gst_structure_has_name(gst_message_get_structure(message), "liveforge-bank-ended"))) {
            input.state = tr("Ended");
        } else if (!input.web && !input.screen && !input.network && type == GST_MESSAGE_STATE_CHANGED
                   && GST_MESSAGE_SRC(message) == GST_OBJECT(input.decoder)) {
            GstState state;
            GstState pending;
            gst_message_parse_state_changed(message, nullptr, &state, &pending);
            if (pending == GST_STATE_VOID_PENDING && state >= GST_STATE_PAUSED) {
                if (input.stopped)
                    input.state = tr("Stopped");
                else if (input.paused)
                    input.state = tr("Paused");
                else
                    input.state = state == GST_STATE_PLAYING ? (input.image ? tr("Ready") : tr("Playing")) : tr("Paused");
            }
        }
        gst_message_unref(message);
    }
    gst_object_unref(bus);
    // The decoder has its own clocked sinks and bus. A reconnect can negotiate
    // the video and audio paths at different times and change their latency.
    if (input.network && input.decoder && networkLatencyChanged)
        gst_bin_recalculate_latency(GST_BIN(input.decoder));
    if (input.decoder && !input.paused && input.audioLoopPreroll) {
        GstState state;
        if (gst_element_get_state(input.decoder, &state, nullptr, 0) == GST_STATE_CHANGE_SUCCESS
            && state == GST_STATE_PAUSED) {
            input.audioLoopPreroll = false;
            gint64 position = 0;
            gst_element_query_position(input.decoder, GST_FORMAT_TIME, &position);
            input.audioLoopSegment = input.loop && gst_element_seek(input.decoder, 1., GST_FORMAT_TIME,
                GstSeekFlags(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE | GST_SEEK_FLAG_SEGMENT),
                GST_SEEK_TYPE_SET, std::max<gint64>(0, position), GST_SEEK_TYPE_NONE, -1);
            gst_element_set_state(input.decoder, GST_STATE_PLAYING);
        }
    }
    if (input.decoder && !input.paused && input.audioLoopSegmentDone) {
        GstState state;
        if (gst_element_get_state(input.decoder, &state, nullptr, 0) == GST_STATE_CHANGE_SUCCESS
            && state == GST_STATE_PLAYING) {
            input.audioLoopSegmentDone = false;
            gint64 position = 0;
            if (!input.loop)
                gst_element_query_duration(input.decoder, GST_FORMAT_TIME, &position);
            // The demuxer finishes before the sink plays the queued tail. Keep it for the next seek.
            const auto flags = input.loop ? GstSeekFlags(GST_SEEK_FLAG_ACCURATE | GST_SEEK_FLAG_SEGMENT)
                                          : GST_SEEK_FLAG_ACCURATE;
            const bool sought = position >= 0 && (input.loop || position > 0)
                && gst_element_seek(input.decoder, 1., GST_FORMAT_TIME, flags,
                    GST_SEEK_TYPE_SET, position, GST_SEEK_TYPE_NONE, -1);
            input.audioLoopSegment = sought && input.loop;
            if (!sought)
                input.state = tr("Ended");
        }
    }
    if (input.hasTransport() && !input.paused && input.state == tr("Ended") && previous != tr("Ended")) {
        const bool onAir = !input.image && sourceOnAir(input.slot, false);
        finishMediaItem(input);
        if (onAir)
            emit onAirClipEnded(input.slot);
    }
    if (input.image && !input.files.isEmpty() && !input.paused && input.slideTimer.isValid()
        && input.slideTimer.elapsed() >= input.slideRemainingMs)
        finishMediaItem(input);
    if (input.network) {
        const auto last = input.lastNetworkPicture.load(std::memory_order_acquire);
        const auto frameAge = last ? gst_util_get_timestamp() - last : GST_CLOCK_TIME_NONE;
        const auto pictureStats = [&input] {
            auto *picture = gst_bin_get_by_name(GST_BIN(input.decoder), "picture");
            auto *stats = gst_base_sink_get_stats(GST_BASE_SINK(picture));
            guint64 rendered = 0, dropped = 0;
            gst_structure_get_uint64(stats, "rendered", &rendered);
            gst_structure_get_uint64(stats, "dropped", &dropped);
            gst_structure_free(stats);
            gst_object_unref(picture);
            return std::pair{rendered, dropped};
        };
        static const bool requireRtmpPicture = [] {
            bool overridden = false;
            const auto setting = qEnvironmentVariableIntValue("LIVEFORGE_TEST_RTMP_RENDERED_READY", &overridden);
            if (overridden)
                return setting == 1;
#if defined(Q_OS_WIN)
            return true;
#else
            return false;
#endif
        }();
        bool waitingForRtmpPicture = false;
        if (requireRtmpPicture && last && input.decoder && input.state == tr("Connecting")) {
            const auto scheme = mediaUrl(input).scheme();
            // A preroll buffer can reach a clocked sink without being presented.
            if (scheme == "rtmp" || scheme == "rtmps")
                waitingForRtmpPicture = pictureStats().first == 0;
        }
        static const bool traceRtmpPicture = qEnvironmentVariableIntValue("LIVEFORGE_TRACE_RTMP_PICTURE") == 1;
        if (traceRtmpPicture && input.decoder && input.networkTimer.isValid()) {
            const auto bucket = guint(input.networkTimer.elapsed() / 500) + 1;
            constexpr auto traceKey = "liveforge-rtmp-picture-trace-bucket";
            if (bucket != GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(input.decoder), traceKey))) {
                g_object_set_data(G_OBJECT(input.decoder), traceKey, GUINT_TO_POINTER(bucket));
                if (auto *source = gst_bin_get_by_name(GST_BIN(input.decoder), "rtmp_input")) {
                    GstStructure *transport = nullptr;
                    guint64 bytes = 0;
                    g_object_get(source, "stats", &transport, nullptr);
                    if (transport) {
                        gst_structure_get_uint64(transport, "in-bytes-total", &bytes);
                        gst_structure_free(transport);
                    }
                    const auto [rendered, dropped] = pictureStats();
                    const auto age = last ? qint64(frameAge / GST_MSECOND) : -1;
                    qInfo() << "RTMP input picture" << (bucket - 1) * 500 << "ms, bytes" << bytes
                            << "rendered" << rendered << "dropped" << dropped << "last buffer age" << age;
                    gst_object_unref(source);
                }
            }
        }
        const bool startupExpired = (!last || waitingForRtmpPicture) && input.networkTimer.hasExpired(12000);
        const bool stalled = last && frameAge > (waitingForRtmpPicture ? GST_SECOND : 5 * GST_SECOND);
        if (input.bin && (input.state == tr("Error") || input.state == tr("Ended") || startupExpired || stalled)) {
            input.omt.reset();
            closeDecoder(input.decoder);
            input.receivedNetworkAudio.store(false, std::memory_order_relaxed);
            scheduleNetworkRetry(input);
            if (!transitioning())
                updateMediaMix(1);
        } else if (input.decoder && last && !waitingForRtmpPicture && input.state == tr("Connecting")) {
            input.state = tr("Receiving");
            input.networkReceivingSince = last;
        } else if (input.networkRetries > 0 && input.networkReceivingSince
                   && last - input.networkReceivingSince >= networkStabilityPeriod) {
            input.networkRetries = 0;
        }
    }
    if (input.screen && input.screenOpening.isValid()) {
        if (input.receivedPicture.load(std::memory_order_acquire)) {
            input.screenOpening.invalidate();
            input.state = tr("Sharing screen");
            report({});
        } else if (input.screenOpening.hasExpired(12000)) {
            stopScreenInput(input);
            report(tr("The shared screen did not return a picture."));
        }
    }
    return previous != input.state || previousRetries != input.networkRetries;
}

void Studio::pollMediaInputs()
{
    for (auto &entry : mediaInputs_) {
        const bool changed = pollMediaInput(*entry);
        if (entry->nativeFileVideo && entry->bin && entry->decoder)
            setFullVideoEnabled(*entry, needsFullVideo(*entry));
        if (!entry->replacement) {
            if (changed)
                emit mediaInputsChanged();
            continue;
        }
        auto &next = *entry->replacement;
        pollMediaInput(next);
        QString rejection;
        if (mediaInputOnAir(*entry)) {
            rejection = tr("The input was taken to Program before the replacement was ready.");
        } else if (!next.decoder || next.state == tr("Error")) {
            rejection = next.loadError.isEmpty() ? tr("The replacement source could not open.") : next.loadError;
        } else if (!next.receivedPicture.load(std::memory_order_acquire)) {
            if (!entry->replacementStarted.hasExpired(12000))
                continue;
            rejection = tr("The replacement source did not return a picture.");
        } else {
            next.audio = entry->audio;
            next.audio.peak = 0.0;
            next.audio.follow = !next.audioOnly && next.audio.follow;
            if (!attachMediaInput(next))
                rejection = tr("Could not attach the replacement source.");
        }
        if (!rejection.isEmpty()) {
            detachMediaInput(next);
            entry->replacement.reset();
            report(rejection);
            emit mediaInputsChanged();
            continue;
        }

        const auto slot = entry->slot;
        auto previous = std::move(entry);
        entry = std::move(previous->replacement);
        applyInputFraming(slot);
        entry->name = previous->name;
        for (int index = 0; index < int(scenes_.size()); ++index) {
            if (scenes_[index].references(slot))
                applyScene(index);
        }
        if (preview_ == slot)
            select(slot);
        detachMediaInput(*previous);
        if (!transitioning())
            updateMediaMix(1);
        report({});
        emit mediaInputsChanged();
    }
}

void Studio::updateMediaMix(double amount)
{
    for (auto &input : mediaInputs_) {
        if (!input->bin)
            continue;
        const int slot = input->slot;
        const auto gain = audioFollowGain(slot, input->audio.follow, amount);
        updateTransitionPad(input->links[0].pad, slot, amount);
        g_object_set(input->gain, "mute", !input->decoder || !input->audio.program || gain == 0.0, "volume", gain, nullptr);
    }
}
