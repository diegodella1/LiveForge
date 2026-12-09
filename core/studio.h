#pragma once

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <QColor>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPair>
#include <QPointF>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVariantMap>
#include <QVariantList>
#include <gst/gst.h>
#include "browser_renderer.h"
#include "omt_receiver.h"
#include "ndi_tally.h"
#include "audio_processor.h"
#include "stinger.h"
#include "cube_lut.h"
#include "guest_return.h"
#include "program_relay.h"
#include "rundown.h"
#if defined(Q_OS_LINUX)
#include "screen_portal.h"
#include "audio_plugin.h"
#endif

class QJsonValue;
class QDir;
class QLockFile;
class QNetworkAccessManager;
class QNetworkReply;
class ClipIsoTrack;

class Studio final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int preview READ preview NOTIFY selectionChanged)
    Q_PROPERTY(int previewAudio READ previewAudio NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap inputTransports READ inputTransports NOTIFY transportChanged)
    Q_PROPERTY(int program READ program NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap videoTally READ videoTally NOTIFY videoTallyChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(bool hasProject READ hasProject NOTIFY projectChanged)
    Q_PROPERTY(bool recoveryAvailable READ recoveryAvailable NOTIFY recoveryChanged)
    Q_PROPERTY(bool htmlAvailable READ htmlAvailable CONSTANT)
    Q_PROPERTY(bool pdfAvailable READ pdfAvailable CONSTANT)
    Q_PROPERTY(bool omtAvailable READ omtAvailable CONSTANT)
    Q_PROPERTY(bool ndiAvailable READ ndiAvailable CONSTANT)
    Q_PROPERTY(bool ndiOutputAvailable READ ndiOutputAvailable CONSTANT)
    Q_PROPERTY(QString ndiOutputState READ ndiOutputState NOTIFY statusChanged)
    Q_PROPERTY(bool screenCaptureAvailable READ screenCaptureAvailable CONSTANT)
    Q_PROPERTY(int fadeMilliseconds READ fadeMilliseconds NOTIFY statusChanged)
    Q_PROPERTY(QString transitionStyle READ transitionStyle WRITE setTransitionStyle NOTIFY statusChanged)
    Q_PROPERTY(QString transitionDirection READ transitionDirection WRITE setTransitionDirection NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap stinger READ stinger NOTIFY statusChanged)
    Q_PROPERTY(int programAudioDelay READ programAudioDelay WRITE setProgramAudioDelay NOTIFY statusChanged)
    Q_PROPERTY(QString deckLinkOutputState READ deckLinkOutputState NOTIFY statusChanged)
    Q_PROPERTY(bool virtualCameraAvailable READ virtualCameraAvailable CONSTANT)
    Q_PROPERTY(bool virtualCameraActive READ virtualCameraActive NOTIFY statusChanged)
    Q_PROPERTY(bool blackoutAudio READ blackoutAudio NOTIFY statusChanged)
    Q_PROPERTY(bool blackedOut READ blackedOut NOTIFY statusChanged)
    Q_PROPERTY(QVariantList mediaInputs READ mediaInputs NOTIFY mediaInputsChanged)
    Q_PROPERTY(QVariantList cameraInputs READ cameraInputs NOTIFY cameraInputsChanged)
    Q_PROPERTY(QVariantList audioChannels READ audioChannels NOTIFY audioChannelsChanged)
    Q_PROPERTY(QStringList audioBusNames READ audioBusNames NOTIFY audioBusNamesChanged)
    Q_PROPERTY(QVariantList audioBusChannelMatrices READ audioBusChannelMatrices NOTIFY audioBusChannelMatricesChanged)
    Q_PROPERTY(QVariantList busDeviceRoutes READ busDeviceRoutes NOTIFY busDeviceRoutesChanged)
    Q_PROPERTY(QVariantMap audioSettings READ audioSettings NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool audioPluginAvailable READ audioPluginAvailable CONSTANT)
    Q_PROPERTY(QString audioPluginStatus READ audioPluginStatus NOTIFY audioPluginChanged)
    Q_PROPERTY(QVariantMap audioProcessingReduction READ audioProcessingReduction NOTIFY meterChanged)
    Q_PROPERTY(double masterGain READ masterGain WRITE setGain NOTIFY audioSettingsChanged)
    Q_PROPERTY(bool masterMuted READ masterMuted WRITE setMasterMuted NOTIFY audioSettingsChanged)
    Q_PROPERTY(QVariantMap inputFraming READ inputFraming NOTIFY inputFramingChanged)
    Q_PROPERTY(QVariantMap inputCanvases READ inputCanvases NOTIFY inputCanvasesChanged)
    Q_PROPERTY(int loadedInputLimit READ loadedInputLimit CONSTANT)
    Q_PROPERTY(QVariantMap audioLevels READ audioLevels NOTIFY meterChanged)
    Q_PROPERTY(QVariantList extraLayers READ extraLayers NOTIFY sceneChanged)
    Q_PROPERTY(QVariantList layerTransforms READ layerTransforms NOTIFY sceneChanged)
    Q_PROPERTY(QVariantList layerColors READ layerColors NOTIFY sceneChanged)
    Q_PROPERTY(QVariantList layerChroma READ layerChroma NOTIFY sceneChanged)
    Q_PROPERTY(bool chromaAvailable READ chromaAvailable CONSTANT)
    Q_PROPERTY(QVariantMap scene READ scene NOTIFY sceneChanged)
    Q_PROPERTY(int sceneEditorIndex READ sceneEditorIndex NOTIFY sceneChanged)
    Q_PROPERTY(int sceneEditorSlot READ sceneEditorSlot NOTIFY sceneChanged)
    Q_PROPERTY(QVariantList sceneCatalog READ sceneCatalog NOTIFY sceneCatalogChanged)
    Q_PROPERTY(QStringList builtInInputNames READ builtInInputNames NOTIFY builtInInputNamesChanged)
    Q_PROPERTY(QVariantList enabledBuiltInInputs READ enabledBuiltInInputs NOTIFY builtInInputNamesChanged)
    Q_PROPERTY(QStringList multiviewSources READ multiviewSources WRITE setMultiviewSources NOTIFY multiviewSourcesChanged)
    Q_PROPERTY(QVariantList internalRoutes READ internalRoutes NOTIFY internalRoutesChanged)
    Q_PROPERTY(QVariantList savedSceneLayouts READ savedSceneLayouts NOTIFY savedSceneLayoutsChanged)
    Q_PROPERTY(QVariantList nestedSceneSources READ nestedSceneSources NOTIFY sceneChanged)
    Q_PROPERTY(int sceneLimit READ sceneLimit CONSTANT)
    Q_PROPERTY(bool sceneEditable READ sceneEditable NOTIFY selectionChanged)
    Q_PROPERTY(bool sceneCanUndo READ sceneCanUndo NOTIFY sceneChanged)
    Q_PROPERTY(bool sceneCanRedo READ sceneCanRedo NOTIFY sceneChanged)
    Q_PROPERTY(bool transitioning READ transitioning NOTIFY selectionChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY statusChanged)
    Q_PROPERTY(QString backupRecordState READ backupRecordState NOTIFY statusChanged)
    Q_PROPERTY(QString recordState READ recordState NOTIFY statusChanged)
    Q_PROPERTY(QString microphoneState READ microphoneState NOTIFY statusChanged)
    Q_PROPERTY(QString monitorState READ monitorState NOTIFY monitorChanged)
    Q_PROPERTY(int monitorSource READ monitorSource NOTIFY monitorChanged)
    Q_PROPERTY(bool monitorAfterFader READ monitorAfterFader NOTIFY monitorChanged)
    Q_PROPERTY(bool monitorAuxiliary READ monitorAuxiliary NOTIFY monitorChanged)
    Q_PROPERTY(qreal monitorPeak READ monitorPeak NOTIFY monitorLevelChanged)
    Q_PROPERTY(double monitorVolume READ monitorVolume NOTIFY monitorChanged)
    Q_PROPERTY(QString monitorOutputName READ monitorOutputName NOTIFY monitorChanged)
    Q_PROPERTY(QVariantList guestReturns READ guestReturns NOTIFY guestReturnsChanged)
    Q_PROPERTY(QString isoState READ isoState NOTIFY statusChanged)
    Q_PROPERTY(QVariantList isolatedRecordings READ isolatedRecordings NOTIFY statusChanged)
    Q_PROPERTY(int recorderLimit READ recorderLimit CONSTANT)
    Q_PROPERTY(QStringList recordingProfiles READ recordingProfiles CONSTANT)
    Q_PROPERTY(QVariantMap recordingWriteCheck READ recordingWriteCheck NOTIFY recordingWriteCheckChanged)
    Q_PROPERTY(bool hasActiveMediaOutputs READ hasActiveMediaOutputs NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap encoderPreflight READ encoderPreflight NOTIFY encoderPreflightChanged)
    Q_PROPERTY(int encoderPreflightLimit READ encoderPreflightLimit CONSTANT)
    Q_PROPERTY(QString streamState READ streamState NOTIFY statusChanged)
    Q_PROPERTY(QString streamError READ streamError NOTIFY statusChanged)
    Q_PROPERTY(double streamKbps READ streamKbps NOTIFY statusChanged)
    Q_PROPERTY(qint64 streamBytes READ streamBytes NOTIFY statusChanged)
    Q_PROPERTY(QString srtState READ srtState NOTIFY statusChanged)
    Q_PROPERTY(QVariantList srtDestinations READ srtDestinations NOTIFY statusChanged)
    Q_PROPERTY(int activeSrtDestinations READ activeSrtDestinations NOTIFY statusChanged)
    Q_PROPERTY(int srtDestinationLimit READ srtDestinationLimit CONSTANT)
    Q_PROPERTY(bool srtAvailable READ srtAvailable CONSTANT)
    Q_PROPERTY(bool streaming READ streaming NOTIFY statusChanged)
    Q_PROPERTY(int streamRetryCount READ streamRetryCount NOTIFY statusChanged)
    Q_PROPERTY(QVariantList rtmpDestinations READ rtmpDestinations NOTIFY statusChanged)
    Q_PROPERTY(int activeRtmpDestinations READ activeRtmpDestinations NOTIFY statusChanged)
    Q_PROPERTY(int rtmpDestinationLimit READ rtmpDestinationLimit CONSTANT)
    Q_PROPERTY(QString sourceState READ sourceState NOTIFY statusChanged)
    Q_PROPERTY(QString overlayState READ overlayState NOTIFY statusChanged)
    Q_PROPERTY(QVariantList overlayChannels READ overlayChannels NOTIFY overlayChannelsChanged)
    Q_PROPERTY(QVariantList publicComments READ publicComments NOTIFY publicCommentsChanged)
    Q_PROPERTY(QVariantMap inputOverlayChannels READ inputOverlayChannels NOTIFY overlayChannelsChanged)
    Q_PROPERTY(bool telestratorLive READ telestratorLive NOTIFY telestratorLiveChanged)
    Q_PROPERTY(bool auxiliaryClip READ auxiliaryClip WRITE setAuxiliaryClip NOTIFY statusChanged)
    Q_PROPERTY(bool auxiliaryMic READ auxiliaryMic WRITE setAuxiliaryMic NOTIFY statusChanged)
    Q_PROPERTY(int auxiliaryExcludedSource READ auxiliaryExcludedSource NOTIFY auxiliaryExcludedSourceChanged)
    Q_PROPERTY(qreal peak READ peak NOTIFY meterChanged)
    Q_PROPERTY(QVariantMap programLoudness READ programLoudness NOTIFY meterChanged)
    Q_PROPERTY(int loudnessTarget READ loudnessTarget WRITE setLoudnessTarget NOTIFY loudnessTargetsChanged)
    Q_PROPERTY(int truePeakTarget READ truePeakTarget WRITE setTruePeakTarget NOTIFY loudnessTargetsChanged)
    Q_PROPERTY(QStringList playlistNames READ playlistNames NOTIFY playlistChanged)
    Q_PROPERTY(QVariantList playlistCueStates READ playlistCueStates NOTIFY playlistChanged)
    Q_PROPERTY(QVariantList playlistDurations READ playlistDurations NOTIFY playlistDurationsChanged)
    Q_PROPERTY(int playlistIndex READ playlistIndex NOTIFY playlistChanged)
    Q_PROPERTY(int nextPlaylistIndex READ nextPlaylistIndex NOTIFY playlistChanged)
    Q_PROPERTY(QString nextPlaylistStatus READ nextPlaylistStatus NOTIFY nextPlaylistStatusChanged)
    Q_PROPERTY(bool playlistRunning READ playlistRunning NOTIFY playlistChanged)
    Q_PROPERTY(bool playlistRepeat READ playlistRepeat WRITE setPlaylistRepeat NOTIFY playlistChanged)
    Q_PROPERTY(bool playlistRestoreProgram READ playlistRestoreProgram WRITE setPlaylistRestoreProgram NOTIFY playlistChanged)
    Q_PROPERTY(QString playlistFallbackId READ playlistFallbackId WRITE setPlaylistFallbackId NOTIFY playlistChanged)
    Q_PROPERTY(QVariantList rundownStarts READ rundownStarts NOTIFY rundownChanged)
    Q_PROPERTY(bool rundownArmed READ rundownArmed WRITE setRundownArmed NOTIFY rundownChanged)
    Q_PROPERTY(bool rundownHeld READ rundownHeld WRITE setRundownHeld NOTIFY rundownChanged)
    Q_PROPERTY(bool rundownHoldOnOpen READ rundownHoldOnOpen WRITE setRundownHoldOnOpen NOTIFY rundownChanged)
    Q_PROPERTY(bool rundownSaved READ rundownSaved NOTIFY rundownChanged)
    Q_PROPERTY(QString rundownStatus READ rundownStatus NOTIFY rundownChanged)
    Q_PROPERTY(bool tone READ tone NOTIFY statusChanged)
public:
    explicit Studio(QObject *parent = nullptr, LiveForgeMedia::FrameRate rate = LiveForgeMedia::FrameRate::Fps30, bool demoInputs = false);
    ~Studio() override;
    bool start();
    void observeProgramFrames();
    void observeProductionFlash(int sourceSlot, int canvasSlot, double tileScale);
    void dumpProductionGraphs() const;
    QVariantMap programFrameStats() const;
    int preview() const { return preview_; }
    int program() const { return program_; }
    QString projectName() const;
    bool hasProject() const { return !projectUrl_.isEmpty(); }
    bool recoveryAvailable() const { return recoveryPending_; }
    void enableProjectRecovery();
    void autosaveProject();
    QVariantList mediaInputs() const;
    Q_INVOKABLE QVariantList mediaInputsMatching(const QString &query) const;
    QVariantList cameraInputs() const;
    QVariantList audioChannels() const;
    QStringList audioBusNames() const;
    QVariantList audioBusChannelMatrices() const;
    QVariantList busDeviceRoutes() const;
    QVariantMap audioSettings() const;
    QVariantMap audioProcessingReduction() const;
    bool audioPluginAvailable() const;
    QString audioPluginStatus() const;
    Q_INVOKABLE void startAudioPlugin(const QUrl &bundle, const QString &uri);
    Q_INVOKABLE void stopAudioPlugin();
    Q_INVOKABLE bool configureAudioProcessing(int slot, const QVariantMap &changes);
    QVariantMap audioLevels() const;
    Q_INVOKABLE QString inputName(int slot) const;
    QVariantMap scene() const;
    QVariantList extraLayers() const;
    QVariantList layerTransforms() const;
    QVariantList layerColors() const;
    Q_INVOKABLE bool configureLayerLut(int layer, const QUrl &file, bool bypass = false);
    Q_INVOKABLE bool bypassLayerLut(int layer, bool bypass);
    QVariantList layerChroma() const;
    bool chromaAvailable() const { return chromaAvailable_; }
    bool sceneEditable() const;
    int sceneEditorIndex() const { return sceneEditorIndex_; }
    int sceneEditorSlot() const { return sceneSlots[sceneEditorIndex_]; }
    int sceneLimit() const { return int(sceneSlots.size()); }
    QVariantList sceneCatalog() const;
    QVariantList nestedSceneSources() const;
    bool transitioning() const { return fade_.isValid() || manualFade_; }
    bool htmlAvailable() const;
    bool pdfAvailable() const;
    bool omtAvailable() const;
    bool ndiAvailable() const;
    int fadeMilliseconds() const { return configuredFadeMilliseconds_; }
    bool blackoutAudio() const { return blackoutAudio_; }
    bool blackedOut() const { return blackedOut_; }
    QString notice() const { return notice_; }
    QString backupRecordState() const { return backupRecord_.state; }
    QString recordState() const { return record_.state; }
    QString microphoneState() const { return micState_; }
    QString monitorState() const { return monitorState_; }
    int monitorSource() const { return monitorSource_; }
    bool monitorAfterFader() const { return monitorAfterFader_; }
    bool monitorAuxiliary() const { return monitorSource_ <= auxiliaryMonitorSlot && monitorSource_ > auxiliaryMonitorSlot - LiveForgeMedia::auxiliaryBusCount; }
    qreal monitorPeak() const { return monitorPeak_; }
    double monitorVolume() const { return monitorVolume_; }
    QString monitorOutputName() const;
    QVariantList guestReturns() const;
    QString isoState() const;
    QVariantList isolatedRecordings() const;
    int recorderLimit() const { return int(isolated_.size()) + 2; }
    QStringList recordingProfiles() const;
    QString streamState() const { return streams_.front().output.state; }
    QString streamError() const { return streams_.front().error; }
    double streamKbps() const { return streams_.front().kbps; }
    qint64 streamBytes() const { return qint64(streams_.front().bytes); }
    QString srtState() const { return srtDestinations_.front().output.state; }
    QVariantList srtDestinations() const;
    int activeSrtDestinations() const;
    int srtDestinationLimit() const { return LiveForgeMedia::srtDestinationCount; }
    bool srtAvailable() const;
    bool streaming() const { return !streams_.front().url.isEmpty(); }
    int streamRetryCount() const { return streams_.front().retryCount; }
    QVariantList rtmpDestinations() const;
    int activeRtmpDestinations() const;
    int rtmpDestinationLimit() const { return LiveForgeMedia::rtmpDestinationCount; }
    QString sourceState() const { return sourceState_; }
    QString overlayState() const { return overlayState_; }
    QVariantList overlayChannels() const;
    QVariantMap inputOverlayChannels() const;
    QVariantMap videoTally() const;
    Q_INVOKABLE bool assignInputOverlay(int source, int channel);
    Q_INVOKABLE void cueInputOverlay(int source, int slot);
    Q_INVOKABLE void toggleOverlayChannel(int slot);
    Q_INVOKABLE bool toggleInputOverlay(int source, int channel = -1);
    bool auxiliaryClip() const { return clipAudio_.auxiliary; }
    bool auxiliaryMic() const { return microphoneAudio_.auxiliary; }
    int auxiliaryExcludedSource() const { return auxiliaryExcludedSource_; }
    void setAuxiliaryClip(bool enabled);
    void setAuxiliaryMic(bool enabled);
    qreal peak() const { return peak_; }
    QStringList playlistNames() const;
    QVariantList playlistCueStates() const;
    Q_INVOKABLE QVariantMap playlistCue(int index) const;
    Q_INVOKABLE bool setPlaylistCue(int index, const QVariantMap &settings);
    Q_INVOKABLE QVariantList rundownCueTargets(bool audio) const;
    QVariantList playlistDurations() const;
    int playlistIndex() const { return playlistIndex_; }
    int nextPlaylistIndex() const;
    QString nextPlaylistStatus() const;
    bool playlistRunning() const { return playlistRunning_; }
    bool playlistRepeat() const { return playlistRepeat_; }
    void setPlaylistRepeat(bool repeat);
    bool playlistRestoreProgram() const { return playlistRestoreProgram_; }
    QString playlistFallbackId() const { return playlistFallbackId_; }
    void setPlaylistFallbackId(const QString &id);
    void setPlaylistRestoreProgram(bool restore);
    QVariantList rundownStarts() const;
    bool rundownArmed() const { return rundownArmed_; }
    bool rundownHeld() const { return rundownHeld_; }
    bool rundownHoldOnOpen() const { return rundownHoldOnOpen_; }
    bool rundownSaved() const { return !rundownOutdated_ && !rundownSavedConfiguration_.isEmpty()
        && rundownSavedConfiguration_ == rundownConfiguration_; }
    QString rundownStatus() const;
    void setRundownArmed(bool armed);
    void setRundownHeld(bool held);
    void setRundownHoldOnOpen(bool hold);
    bool tone() const { return tone_; }
    unsigned cameraFrames(int slot = 0) const
    {
        return camera_[slot].frames.load(std::memory_order_relaxed);
    }
    bool requestCameraProbeInterruption(int slot);

    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void take(int milliseconds = 0);
    Q_INVOKABLE void moveTBar(double position);
    Q_INVOKABLE void editScene(int index);
    Q_INVOKABLE int createScene(int copySlot = -1);
    Q_INVOKABLE void renameScene(int slot, const QString &name);
    Q_INVOKABLE void moveScene(int slot, int steps);
    Q_INVOKABLE void removeScene(int slot);
    Q_INVOKABLE void configureLayer(int row, int source, int size, int x, int y, int opacity, bool visible);
    Q_INVOKABLE void transformLayer(int layer, int left, int top, int right, int bottom, int rotation);
    Q_INVOKABLE void adjustLayerColor(int layer, int brightness, int contrast, int saturation, int hue, bool bypass);
    Q_INVOKABLE void adjustLayerChroma(int layer, int mode, int angle);
    Q_INVOKABLE void tuneLayerChroma(int layer, int noiseRadius, int darkSensitivity, int lightSensitivity);
    Q_INVOKABLE void setLayerDespill(int layer, int amount);
    Q_INVOKABLE void setLayerMattePreview(int layer);
    Q_INVOKABLE void swapLayers();
    Q_INVOKABLE void beginSceneEdit();
    Q_INVOKABLE void endSceneEdit();
    Q_INVOKABLE void undoSceneEdit();
    Q_INVOKABLE void redoSceneEdit();
    bool sceneCanUndo() const;
    bool sceneCanRedo() const;
    Q_INVOKABLE void configureScene(int background, int inset, int size, int horizontal, int vertical, int opacity);
    Q_INVOKABLE bool applyScenePreset(int slot, int preset, int first, int second, int third = -1);
    Q_INVOKABLE bool saveSceneLayout(int slot, const QString &name);
    Q_INVOKABLE bool applySavedSceneLayout(int slot, int index, const QVariantList &sources);
    Q_INVOKABLE void toggleBlackout();
    Q_INVOKABLE void configureTransitions(int milliseconds, bool fadeProgramAudio);
    QString transitionStyle() const { return transitionStyle_; }
    QVariantMap stinger() const;
    Q_INVOKABLE bool prepareStinger(const QUrl &file, int cutMilliseconds, double volume = 1.0);
    Q_INVOKABLE bool configureStinger(int cutMilliseconds, double volume) { return prepareStinger(QUrl::fromLocalFile(stingerPath_), cutMilliseconds, volume); }
    Q_INVOKABLE void clearStinger();
    void setTransitionStyle(const QString &style);
    QString transitionDirection() const { return transitionDirection_; }
    void setTransitionDirection(const QString &direction);
    int programAudioDelay() const { return programAudioDelayMs_; }
    void setProgramAudioDelay(int milliseconds);
    Q_INVOKABLE int addMediaInput(const QUrl &url, bool load = true);
    Q_INVOKABLE int addNetworkInput(const QUrl &url, bool load = true);
    Q_INVOKABLE bool startNdiDiscovery();
    Q_INVOKABLE QVariantList ndiSources() const;
    Q_INVOKABLE void setNetworkRetryLimit(int slot, int limit);
    Q_INVOKABLE void retryNetworkInput(int slot);
    Q_INVOKABLE int addScreenInput(bool cursor = true);
    Q_INVOKABLE void shareScreenInput(int slot);
    Q_INVOKABLE void shareDesktopTarget(const QString &inputId, const QString &targetId);
    Q_INVOKABLE void stopScreenInput(int slot);
    bool screenCaptureAvailable() const;
    Q_INVOKABLE bool acceptsWebAddress(const QUrl &url) const { return isRemotePage(url); }
    Q_INVOKABLE bool acceptsNetworkAddress(const QUrl &url) const { return isNetworkStream(url); }
    Q_INVOKABLE bool canEditScene(int slot) const;
    Q_INVOKABLE void reloadWebInput(int slot);
    Q_INVOKABLE bool loadWebInputData(const QString &id, const QUrl &file);
    Q_INVOKABLE bool linkWebInputData(const QString &id, const QString &address, bool csv, const QString &mapping = {});
    Q_INVOKABLE void startWebInputData(int slot);
    Q_INVOKABLE bool setMediaInputLoaded(int slot, bool load);
    Q_INVOKABLE int duplicateMediaInput(int slot);
    Q_INVOKABLE void relinkMediaInput(int slot, const QUrl &url);
    Q_INVOKABLE bool changeMediaSource(const QString &id, const QUrl &url);
    Q_INVOKABLE void renameMediaInput(int slot, const QString &name);
    Q_INVOKABLE void selectDocumentPage(int slot, int page);
    Q_INVOKABLE void moveMediaInput(int slot, int steps);
    Q_INVOKABLE void removeMediaInput(int slot);
    Q_INVOKABLE int addColorInput(const QColor &color);
    Q_INVOKABLE bool setInputColor(int slot, const QColor &color);
    Q_INVOKABLE bool closeInput(int slot);
    Q_INVOKABLE bool addBuiltInInput(int slot);
    QVariantList enabledBuiltInInputs() const;
    Q_INVOKABLE void playMediaInput(int slot, bool play);
    int previewAudio() const { return previewAudio_; }
    QVariantMap inputTransports() const;
    Q_INVOKABLE void playInput(int slot, bool play);
    Q_INVOKABLE void stopInput(int slot);
    Q_INVOKABLE void setInputLoop(int slot, bool loop);
    Q_INVOKABLE void stepInput(int slot, int direction);
    Q_INVOKABLE void seekInputItem(int slot, int index);
    Q_INVOKABLE bool seekInput(int slot, qint64 milliseconds);
    Q_INVOKABLE void setImageSeconds(int slot, int index, int seconds);
    Q_INVOKABLE int addSequenceInput(const QString &kind, const QList<QUrl> &files);
    Q_INVOKABLE void appendSequenceFiles(int slot, const QList<QUrl> &files);
    Q_INVOKABLE void moveSequenceItem(int slot, int index, int direction);
    Q_INVOKABLE void removeSequenceItem(int slot, int index);
    Q_INVOKABLE void loadClip(const QUrl &url);
    Q_INVOKABLE void playClip(bool play);
    Q_INVOKABLE void appendPlaylist(const QList<QUrl> &urls);
    Q_INVOKABLE QVariantMap playlistRange(int index) const;
    Q_INVOKABLE bool setPlaylistRange(int index, qint64 inMs, qint64 outMs);
    Q_INVOKABLE QString addRundownStart(int index, const QString &local, const QString &zone,
                                         int occurrence, bool hard, int graceSeconds, const QString &id = {});
    Q_INVOKABLE void removeRundownStart(const QString &id);
    Q_INVOKABLE QString rundownDefaultZone() const;
    Q_INVOKABLE void movePlaylistClip(int from, int to);
    Q_INVOKABLE void removePlaylistClip(int index);
    Q_INVOKABLE QVariantList rehearsePlaylist(int index) const;
    Q_INVOKABLE QVariantList rehearseRundown() const;
    Q_INVOKABLE void startPlaylist(int index = 0);
    Q_INVOKABLE void nextPlaylistClip();
    Q_INVOKABLE void stopPlaylist();
    Q_INVOKABLE QStringList cameras();
    Q_INVOKABLE QStringList cameraAudioDevices();
    QVariantList cameraAssignments() const;
    QString cameraAssignmentsIssue(const QVariantList &assignments);
    QStringList restoreCameraAssignments(const QVariantList &assignments);
    Q_INVOKABLE bool assignCameraAudio(int slot, int device);
    unsigned cameraAudioBuffers(int slot) const { return camera_.at(slot).soundBuffers.load(std::memory_order_relaxed); }
    Q_INVOKABLE bool loadCamera(int index, int slot = 0);
    Q_INVOKABLE void clearCamera(int slot);
    Q_INVOKABLE void loadOverlay(const QUrl &url);
    Q_INVOKABLE void setOverlay(bool visible);
    bool telestratorLive() const { return telestratorLive_; }
    Q_INVOKABLE void setTelestratorLive(bool live);
    Q_INVOKABLE void drawTelestratorStroke(QPointF from, QPointF to, qreal thickness, const QColor &color, bool erase);
    Q_INVOKABLE void clearTelestrator();
    Q_INVOKABLE bool prepareTitle(int slot, int layout, const QString &headline, const QString &detail);
    QVariantList publicComments() const { return publicComments_; }
    bool queuePublicComment(const QJsonObject &comment);
    Q_INVOKABLE bool approvePublicComment(const QString &key, int overlay);
    Q_INVOKABLE void removePublicComment(const QString &key);
    Q_INVOKABLE bool linkOverlayData(int slot, int layout, const QUrl &file,
                                     const QString &headlineField = QStringLiteral("headline"),
                                     const QString &detailField = QStringLiteral("detail"));
    Q_INVOKABLE bool linkOverlayDataFeed(int slot, int layout, const QString &address, bool csv,
                                         const QString &headlineField = QStringLiteral("headline"),
                                         const QString &detailField = QStringLiteral("detail"));
    Q_INVOKABLE void startOverlayDataFeed(int slot);
    Q_INVOKABLE void unlinkOverlayData(int slot);
    Q_INVOKABLE void followOverlayDataOnAir(int slot, bool follow);
    Q_INVOKABLE bool prepareOverlayInput(int slot, int source, int layout);
    Q_INVOKABLE void previewOverlay(int slot);
    Q_INVOKABLE void clearOverlayPreview();
    Q_INVOKABLE void takeOverlayChannel(int slot);
    Q_INVOKABLE void hideOverlayChannel(int slot);
    Q_INVOKABLE void clearOverlayChannel(int slot);
    Q_INVOKABLE void setTone(bool enabled);
    Q_INVOKABLE void setProgramDisplayActive(bool active);
    Q_INVOKABLE void setPreviewDisplayActive(bool active);
    Q_INVOKABLE void setGain(double gain);
    double masterGain() const { return masterGain_; }
    bool masterMuted() const { return masterMuted_; }
    void setMasterMuted(bool muted);
    int loadedInputLimit() const { return maxLoadedMedia; }
    QVariantMap inputFraming() const { return inputFraming_; }
    QVariantMap inputCanvases() const { return inputCanvases_; }
    Q_INVOKABLE bool editInputLayer(int slot, int index, const QVariantMap &changes);
    Q_INVOKABLE bool moveInputCamera(int slot, bool toTarget);
    Q_INVOKABLE bool inputCameraAtHome(int slot) const;
    bool setInputCanvasLayers(int slot, const QVariantList &layers);
    void configureProductionTestTransports(bool omitFullFileTransport, bool omitFullBrowserTransport);
    Q_INVOKABLE void removeInputLayer(int slot, int index);
    Q_INVOKABLE void resetInputCanvas(int slot);
    Q_INVOKABLE void watchInput(int slot);
    QImage inputFrame(int slot);
    Q_INVOKABLE void configureInputFraming(int slot, double zoom, double x, double y);
    Q_INVOKABLE QVariantMap inputVideoDelay(int slot) const;
    Q_INVOKABLE void configureInputVideoDelay(int slot, int milliseconds);
    Q_INVOKABLE int addAudioInput(const QUrl &url, bool load = true);
    Q_INVOKABLE int addAudioCapture(int device);
    Q_INVOKABLE void browserInput(int slot, const QVariantMap &event);
    QImage browserFrame(int slot) const;
    bool interruptPlaylistPictureForTest();
    Q_INVOKABLE void setMicrophone(bool enabled);
    Q_INVOKABLE void setMicrophoneGain(double gain);
    Q_INVOKABLE void configureInputAudio(int slot, double gain, bool muted, bool follow);
    QVariantMap programLoudness() const { return relay_.loudness(); }
    int loudnessTarget() const { return loudnessTarget_; }
    int truePeakTarget() const { return truePeakTarget_; }
    void setLoudnessTarget(int value);
    void setTruePeakTarget(int value);
    Q_INVOKABLE void resetProgramLoudness();
    Q_INVOKABLE void setProgramSend(int slot, bool enabled);
    Q_INVOKABLE void setAuxiliarySend(int slot, bool enabled);
    Q_INVOKABLE void setBusSend(int slot, int bus, bool enabled);
    Q_INVOKABLE void listenToBus(int bus);
    Q_INVOKABLE void renameAudioBus(int bus, const QString &name);
    Q_INVOKABLE QStringList busOutputDevices();
    Q_INVOKABLE void startBusDeviceRoute(int bus, int device);
    Q_INVOKABLE void stopBusDeviceRoute(int bus);
    bool probeBusDeviceRoute(int bus, const QString &path);
    Q_INVOKABLE void recordBackupBus(const QUrl &url, int bus, int profile, int additionalAudioBuses = 0);
    Q_INVOKABLE void setAuxiliaryPreFader(int slot, bool enabled);
    Q_INVOKABLE void setBusPreFader(int slot, int bus, bool enabled);
    Q_INVOKABLE void setBusLevel(int slot, int bus, double level);
    Q_INVOKABLE void setInputChannelRoute(int slot, int route, bool enabled);
    Q_INVOKABLE void setAudioBusChannelRoute(int bus, int route, bool enabled);
    Q_INVOKABLE void setAuxiliaryExcludedSource(int slot);
    Q_INVOKABLE void listenTo(int slot, bool afterFader = false);
    Q_INVOKABLE void listenToAuxiliary();
    Q_INVOKABLE void stopListening();
    Q_INVOKABLE void setMonitorVolume(double gain);
    Q_INVOKABLE QStringList monitorOutputs();
    Q_INVOKABLE void selectMonitorOutput(int index);
    QString deckLinkOutputState() const { return deckLinkOutputState_; }
    Q_INVOKABLE QVariantList deckLinkOutputs() const;
    Q_INVOKABLE void startDeckLinkOutput(const QString &deviceId);
    Q_INVOKABLE void stopDeckLinkOutput();
    bool ndiOutputAvailable() const;
    QString ndiOutputState() const { return ndiOutputState_; }
    Q_INVOKABLE void startNdiOutput(const QString &name, int audioBus, int internalRoute = -1);
    Q_INVOKABLE void stopNdiOutput();
    bool virtualCameraAvailable() const;
    bool virtualCameraActive() const { return virtualCamera_ != nullptr; }
    Q_INVOKABLE void startVirtualCamera();
    Q_INVOKABLE void stopVirtualCamera();
    QVariantMap monitorDeviceAssignment() const;
    QString monitorDeviceAssignmentIssue(const QVariantMap &assignment) const;
    QString restoreMonitorDeviceAssignment(const QVariantMap &assignment);
    Q_INVOKABLE QStringList guestReturnOutputs();
    Q_INVOKABLE void startGuestReturn(int route, int exclude, int device, int shareAudio = noAuxiliaryExclusion);
    Q_INVOKABLE bool setGuestReturnShareAudio(int route, int shareAudio = noAuxiliaryExclusion);
    Q_INVOKABLE void stopGuestReturn(int route);
    bool probeGuestReturn(int route, int exclude, const QString &path, int shareAudio = noAuxiliaryExclusion);
    bool probeMonitor(int slot, bool afterFader = false);
    bool probeAuxiliaryMonitor();
    Q_INVOKABLE void recordTo(const QUrl &url, int profile = 0, int additionalAudioBuses = 0);
    Q_INVOKABLE void recordBackupTo(const QUrl &url, bool auxiliary = false, int profile = 0);
    Q_INVOKABLE void recordIsoTo(const QUrl &url, int source, bool includeAudio = false, int profile = 0,
                                 int additionalAudioBuses = 0);
    Q_INVOKABLE QVariantMap recordingSegmentLimits() const;
    Q_INVOKABLE bool configureRecordingSegments(int seconds, int mebibytes);
    Q_INVOKABLE void stopIso(int source = -1);
    Q_INVOKABLE void streamTo(const QString &url, bool reconnect = true, int audioBus = 0);
    Q_INVOKABLE void startStream(const QString &server, const QString &key, bool reconnect = true, int audioBus = 0);
    Q_INVOKABLE void startRtmpDestination(int index, const QString &server, const QString &key,
                                         bool reconnect = true, int audioBus = 0);
    Q_INVOKABLE void stopRtmpDestination(int index);
    Q_INVOKABLE void sendSrt(const QString &url, bool listen = false);
    Q_INVOKABLE void sendSrtMode(const QString &url, const QString &mode, int audioBus = 0);
    Q_INVOKABLE void stopSrt();
    Q_INVOKABLE void startSrtDestination(int index, const QString &url, const QString &mode, int audioBus,
                                         const QString &videoSource = QStringLiteral("program"));
    Q_INVOKABLE void stopSrtDestination(int index);
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void stopBackupRecording();
    Q_INVOKABLE void stopStreaming();
    Q_INVOKABLE void saveProject(const QUrl &url);
    Q_INVOKABLE QStringList portableProjectAssets() const;
    Q_INVOKABLE void exportPortableProject(const QUrl &parent, const QStringList &selectedAssets);
    Q_INVOKABLE void openPortableProject(const QUrl &directory);
    Q_INVOKABLE void saveCurrentProject();
    Q_INVOKABLE void openPreviousProject();
    Q_INVOKABLE void openProject(const QUrl &url);
    Q_INVOKABLE void restoreProjectDraft();
    Q_INVOKABLE void discardProjectDraft();
    Q_INVOKABLE bool projectHasChanges() const;
    Q_INVOKABLE QVariantList checkMediaFiles() const;
    Q_INVOKABLE void relinkMissingFiles(const QUrl &folder);
    Q_INVOKABLE QVariantMap recordingStorage(const QUrl &folder, int recordings, int profile = 0) const;
    QVariantMap recordingWriteCheck() const { return recordingWriteCheck_; }
    Q_INVOKABLE void checkRecordingWrite(const QUrl &folder);
    bool hasActiveMediaOutputs() const;
    int encoderPreflightLimit() const;
    QVariantMap encoderPreflight() const { return encoderPreflight_; }
    Q_INVOKABLE void checkEncoders(int profile, int encoders);
    Q_INVOKABLE QVariantList runtimeChecks() const;
    Q_INVOKABLE void renameBuiltInInput(int slot, const QString &name);
    QStringList builtInInputNames() const;
    QStringList multiviewSources() const { return multiviewSources_; }
    void setMultiviewSources(const QStringList &sources);
    QVariantList internalRoutes() const;
    Q_INVOKABLE bool configureInternalRoute(int index, const QString &name, const QString &source, int audioBus);
    QVariantList savedSceneLayouts() const { return savedSceneLayouts_; }
    QImage inputThumbnail(int slot);
    bool thumbnailRunning(int slot) const;

signals:
    void selectionChanged();
    void videoTallyChanged();
    void projectChanged();
    void projectOpening();
    void audioPluginChanged();
    void programTakeCompleted(bool transition);
    void blackoutChanged(bool enabled);
    void onAirClipEnded(int source);
    void recoveryChanged();
    void sceneChanged();
    void sceneCatalogChanged();
    void builtInInputNamesChanged();
    void multiviewSourcesChanged();
    void internalRoutesChanged();
    void savedSceneLayoutsChanged();
    void mediaInputsChanged();
    void desktopTargetRequested(const QString &inputId, const QVariantList &targets);
    void cameraInputsChanged();
    void audioChannelsChanged();
    void audioBusNamesChanged();
    void audioBusChannelMatricesChanged();
    void loudnessTargetsChanged();
    void busDeviceRoutesChanged();
    void statusChanged();
    void meterChanged();
    void recordingWriteCheckChanged();
    void encoderPreflightChanged();
    void audioSettingsChanged();
    void inputFramingChanged();
    void inputCanvasesChanged();
    void transportChanged();
    void auxiliaryExcludedSourceChanged();
    void monitorChanged();
    void monitorLevelChanged();
    void guestReturnsChanged();
    void playlistChanged();
    void rundownChanged();
    void playlistDurationsChanged();
    void nextPlaylistStatusChanged();
    void monitorFrame(bool program, const QImage &frame);
    void layerMatteFrame(const QImage &frame);
    void graphicPreview(const QImage &frame);
    void telestratorLiveChanged();
    void channelOverlayPreview(const QImage &frame);
    void overlayChannelsChanged();
    void publicCommentsChanged();
    void programDisplayFrame(const QImage &frame);
    void previewDisplayFrame(const QImage &frame);
    void fatalError();
    void outputError();

private:
    struct Scene {
        int background = 0;
        int inset = -1;
        int size = 34;
        int horizontal = 94;
        int vertical = 92;
        int opacity = 100;
        bool operator==(const Scene &) const = default;
    };

    struct Layer {
        int source = -1;
        int size = 30;
        int x = 5;
        int y = 5;
        int opacity = 100;
        bool visible = true;
        bool operator==(const Layer &) const = default;
    };

    static constexpr int sceneBranchCount = 4;
    struct LayerTransform {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
        int rotation = 0;
        bool valid() const;
        QVariantMap values() const;
        bool operator==(const LayerTransform &) const = default;
    };

    struct LayerColor {
        int brightness = 0;
        int contrast = 100;
        int saturation = 100;
        int hue = 0;
        bool bypass = false;
        QString lutPath;
        bool lutBypass = false;
        bool valid() const;
        QVariantMap values() const;
        bool operator==(const LayerColor &) const = default;
    };

    struct LayerChroma {
        int mode = 0;
        int angle = 20;
        int noiseRadius = 2;
        int darkSensitivity = 100;
        int lightSensitivity = 100;
        int despill = 0;
        bool valid() const
        {
            return mode >= 0 && mode <= 3 && angle >= 0 && angle <= 90
                && noiseRadius >= 0 && noiseRadius <= 64
                && darkSensitivity >= 0 && darkSensitivity <= 128
                && lightSensitivity >= 0 && lightSensitivity <= 128 && despill >= 0 && despill <= 100;
        }
        QVariantMap values() const;
        bool operator==(const LayerChroma &) const = default;
    };

    struct SceneLayout {
        std::array<QString, sceneBranchCount> layerIds{QUuid::createUuid().toString(QUuid::WithoutBraces), QUuid::createUuid().toString(QUuid::WithoutBraces), QUuid::createUuid().toString(QUuid::WithoutBraces), QUuid::createUuid().toString(QUuid::WithoutBraces)};
        Scene composition;
        std::array<Layer, 2> layers{};
        std::array<LayerTransform, sceneBranchCount> transforms{};
        std::array<LayerColor, sceneBranchCount> colors{};
        std::array<LayerChroma, sceneBranchCount> chroma{};
        bool references(int source) const;
        Layer layerAt(int branch) const;
        bool operator==(const SceneLayout &) const = default;
    };

    struct SceneHistory {
        QList<SceneLayout> undo;
        QList<SceneLayout> redo;
    };

    struct SceneEntry : SceneLayout {
        QString id;
        QString name;
        bool active = false;
    };

    // Keep legacy A/B slots. Additional slots sit above the media library range.
    static constexpr std::array<int, 6> sceneSlots{5, 12, 73, 74, 75, 76};
    using SceneEntries = std::array<SceneEntry, sceneSlots.size()>;
    static bool validSceneGraph(const SceneEntries &scenes);
    static constexpr int sceneNameLimit = 80;
    static SceneEntry defaultScene(int index);
    static QString sceneInputName(int scene, int branch);
    static int sceneIndex(int slot);
    static QVariantMap sceneValues(const Scene &scene);
    static QVariantList layerValues(const std::array<Layer, 2> &layers);

    struct InputLink {
        GstElement *target = nullptr;
        GstPad *pad = nullptr;
        GstElement *gate = nullptr;
    };

    struct OverlayCue {
        int source = -1;
        int layout = 0;
        QString headline;
        QString detail;
        bool empty() const { return source < 0 && headline.isEmpty(); }
        bool operator==(const OverlayCue &) const = default;
    };

    struct OverlayFeed {
        OverlayCue cue;
        GstElement *bin = nullptr;
        GstPad *pad = nullptr;
        GstElement *previewSink = nullptr;
        QElapsedTimer opening;
        std::atomic_bool picture{false};
    };

    struct OverlayChannel {
        OverlayCue cue;
        std::unique_ptr<OverlayFeed> live;
        std::unique_ptr<OverlayFeed> pending;
        struct Data {
            QString path;
            QString headlineField = QStringLiteral("headline");
            QString detailField = QStringLiteral("detail");
            QString status;
            std::optional<QByteArray> snapshot;
            bool followOnAir = false;
            QUrl url;
            bool csv = false;
            bool fetching = false;
            QNetworkReply *reply = nullptr;
            QElapsedTimer lastRequest;
            bool linked() const { return !path.isEmpty() || !url.isEmpty(); }
        } data;
    };
    static constexpr int overlayCount = 8;
    using OverlayCues = std::array<OverlayCue, overlayCount>;
    struct MediaInput;
    bool overlaySlot(int slot) const;
    QString overlayPreferenceKey(int source) const;
    QVariantMap overlayPreferences_;
    QVariantList publicComments_;
    QStringList recentPublicCommentKeys_;
    QString overlayInputChannel(int slot) const;
    bool overlayInputReady(int slot) const;
    bool overlayInputLive(int slot, bool includePreparing) const;
    bool overlayReferences(int slot) const;
    std::unique_ptr<OverlayFeed> openOverlayFeed(int slot, const OverlayCue &cue, bool preview);
    void closeOverlayFeed(std::unique_ptr<OverlayFeed> &feed);
    bool stageOverlayChannel(int slot);
    void pollOverlayChannels();
    void pollOverlayData();
    void clearOverlayData(int slot);
    void requestOverlayData(int slot);
    void updateOverlayData(int slot, const QByteArray &bytes);
    QNetworkReply *requestGraphicsData(const QUrl &url, bool csv);
    static QByteArray readGraphicsDataReply(QNetworkReply *reply);
    void pollWebInputData();
    void updateWebInputData(MediaInput &input, const QByteArray &bytes);
    static QUrl overlayDataAddress(const QString &address);
    static bool validOverlayDataFields(const QString &headline, const QString &detail, bool csv);
    static bool validWebDataFields(const QJsonObject &fields, bool csv);
    QNetworkAccessManager *overlayDataNetwork_ = nullptr;
    QElapsedTimer overlayDataPoll_;
    void resetOverlayChannels(const OverlayCues &cues);
    bool handleOverlayError(GstMessage *message);
    QJsonValue saveOverlayChannels() const;
    static bool readOverlayChannels(const QJsonValue &value, OverlayCues &cues,
                                    const std::vector<std::unique_ptr<MediaInput>> &inputs);

    struct AuxiliaryRoute {
        bool preFader = false;
        double level = 1.0;
    };

    struct InputAudio {
        double gain = 1.0;
        bool muted = false;
        bool follow = true;
        double peak = 0.0;
        bool auxiliary = false;
        QVariantMap processing = AudioProcessing::defaults();
        bool program = true;

        int channelMatrix = AudioProcessing::identityMatrix;
        int extraAuxiliarySends = 0;
        std::array<AuxiliaryRoute, LiveForgeMedia::auxiliaryBusCount> auxiliaryRoutes{};
    };

    static constexpr int microphoneAudioSlot = -1;
    static constexpr int noAuxiliaryExclusion = -2;
    static constexpr int auxiliaryMonitorSlot = -3;
    int auxiliaryExcludedSource_ = noAuxiliaryExclusion;
    std::array<QString, LiveForgeMedia::auxiliaryBusCount> auxiliaryBusNames_{};
    std::array<int, LiveForgeMedia::auxiliaryBusCount + 1> audioBusChannelMatrices_ = [] {
        std::array<int, LiveForgeMedia::auxiliaryBusCount + 1> matrices;
        matrices.fill(AudioProcessing::identityMatrix);
        return matrices;
    }();
    static QVariantMap audioValues(const InputAudio &settings);
    static bool readAudioValues(const QJsonValue &value, InputAudio &settings, int projectVersion);
    InputAudio *inputAudio(int slot);
    bool sendsAuxiliary(int slot, const InputAudio &settings, int bus = 1) const;
    double auxiliarySendGain(int slot, const InputAudio &settings, int bus) const;
    bool auxiliaryOnAir(int slot, const InputAudio &settings) const;
    void applyAuxiliarySend(GstElement *send, int slot, const InputAudio &settings, int bus = 1) const;
    void applyExtraAuxiliarySends(GstElement *bin, const QByteArray &prefix, int slot, const InputAudio &settings) const;
    static QString extraAuxiliaryBranches(const QString &tap, const QString &prefix, bool inMediaBin = false);
    void applyInputAudio(int slot);
    GstElement *audioProcessor(int slot) const;
    void cacheBuiltInAudioProcessors();
    void clearBuiltInAudioProcessors();
    void applyAudioProcessing(int slot);
    GstElement *audioBusProcessor(int bus) const;
    void applyAudioBusChannelMatrix(int bus);
#if defined(Q_OS_LINUX)
    PluginAudio::Host audioPlugin_;
#endif
    QVariantMap masterProcessing_ = AudioProcessing::defaults();
    QHash<int, GstElement *> builtInAudioProcessors_;
    double audioFollowGain(int slot, bool follow, double amount) const;
    void updateLevel(GstMessage *message, const GstStructure *data);
    bool startGuestReturn(int route, int exclude, GstDevice *device, const QString &probePath, int shareAudio);
    void closeGuestReturns();
    void refreshGuestReturns();
    void pollGuestReturns();
    struct GuestRoute {
        struct Exclusion {
            int slot = noAuxiliaryExclusion;
            QString mediaId;
        };
        GuestReturn output;
        Exclusion guest;
        Exclusion shareAudio;
        QString deviceName;
    };
    bool assignGuestReturnShareAudio(GuestRoute &route, int guest, int shareAudio);
    std::array<GuestRoute, 4> guestRoutes_;
    QList<GstDevice *> guestOutputs_;
    struct BusDeviceRoute {
        GuestReturn output;
        QString deviceName;
    };
    std::array<BusDeviceRoute, 1 + LiveForgeMedia::auxiliaryBusCount> busOutputs_;
    QList<GstDevice *> busDevices_;
    bool startBusDeviceRoute(int bus, GstDevice *device, const QString &probePath);
    void closeBusDeviceRoutes();
    void pollBusDeviceRoutes();

    struct RenderedDocumentPage {
        QImage image;
        int pages = 0;
    };

    static constexpr int maxNetworkRetryLimit = 3;
    struct MediaInput {
        int slot = -1;
        QString id;
        QString name;
        QString path;
        QString state;
        QString loadError;
        const QString channelToken = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QString nativeBrowserCanvasChannel() const { return QStringLiteral("lf-web-canvas-%1").arg(channelToken); }
        QString compactBrowserCanvasChannel() const { return QStringLiteral("lf-web-tile-%1").arg(channelToken); }
        QString compactFileCanvasChannel() const { return QStringLiteral("lf-file-canvas-%1").arg(channelToken); }
        std::atomic_bool receivedPicture{false};
        std::atomic<GstClockTime> lastNetworkPicture{0};
        std::atomic_bool receivedNetworkAudio{false};
        bool image = false;
        QColor solidColor;
        int documentPage = 0;
        int documentPages = 0;
        std::unique_ptr<QFutureWatcher<RenderedDocumentPage>> documentRender;
        bool audioOnly = false;
        QString audioDevice;
        QImage browserFrame;
        QByteArray webData;
        struct DataFeed {
            QUrl url;
            QJsonObject fields;
            bool csv = false;
            bool active = false;
            QString status;
            QNetworkReply *reply = nullptr;
            QElapsedTimer lastRequest;
        } webDataFeed;
        bool fullVideoEnabled = true;
        bool nativeFileVideo = false;
        bool web = false;
        bool network = false;
        int networkRetryLimit = -1;
        qint64 networkRetries = 0;
        GstClockTime networkReceivingSince = 0;
        QElapsedTimer networkTimer;
        bool networkRetriesRemaining() const { return networkRetryLimit < 0 || networkRetries < networkRetryLimit; }
        bool hasAlpha() const { return image || web; }
        bool canDelayVideo() const { return !image && !audioOnly; }
        bool canBePlaylistFallback() const {
            return image || (!web && !screen && !network && !audioOnly && audioDevice.isEmpty() && files.isEmpty());
        }
        bool playlistFallbackReady() const {
            return bin && decoder && receivedPicture.load(std::memory_order_acquire);
        }
        int videoDelayMs = 0;
        bool screen = false;
        bool screenCursor = true;
        bool hasAudio() const { return browserAudio || (!hasAlpha() && !screen); }
        QElapsedTimer screenOpening;
#if defined(Q_OS_LINUX)
        std::unique_ptr<ScreenPortal> portal;
#endif
        bool loaded = false;
        bool loop = false;
        bool paused = false;
        bool stopped = false;
        bool audioLoopPreroll = false;
        bool audioLoopSegment = false;
        bool audioLoopSegmentDone = false;
        bool clockedFileAudio = false;
        QString sequenceKind;
        QStringList files;
        QList<int> imageSeconds;
        int itemIndex = 0;
        QElapsedTimer slideTimer;
        int slideRemainingMs = 0;
        bool hasTransport() const { return !web && !screen && !network && audioDevice.isEmpty() && (!image || !files.isEmpty()); }
        GstElement *bin = nullptr;
        GstElement *decoder = nullptr;
        GstElement *browserAudio = nullptr;
        GstElement *gain = nullptr;
        GstElement *audioTrim = nullptr;
        GstElement *audioMeter = nullptr;
        GstElement *audioProcessor = nullptr;
        GstElement *auxiliaryGain = nullptr;
        InputAudio audio;
        std::unique_ptr<BrowserRenderer> browser;
        std::unique_ptr<OmtReceiver> omt;
        std::unique_ptr<MediaInput> replacement;
        QElapsedTimer replacementStarted;
        // Program, Preview, the scene branches, then Program and Aux audio.
        std::array<InputLink, 3 + LiveForgeMedia::auxiliaryBusCount + sceneSlots.size() * sceneBranchCount> links{};
    };

    static constexpr int firstMediaSlot = 8;
    static constexpr int maxLoadedMedia = 16;
    double masterGain_ = 1.0;
    int previewAudio_ = -1;
    bool clipLoop_ = false;
    bool clipStopped_ = false;
    void restartInput(int slot);
    void cueProgramInputs(int target);
    void finishMediaItem(MediaInput &input);
    bool masterMuted_ = false;
    QVariantMap inputFraming_;
    QVariantMap inputCanvases_;
    QHash<int, QString> canvasStructures_;
    QHash<int, QList<int>> canvasFullVideoSources_;
    struct InputCameraPose {
        double x = 0;
        double y = 0;
        double zoom = 100;
    };
    struct InputCameraMove {
        InputCameraPose from;
        InputCameraPose to;
        InputCameraPose pose;
        QElapsedTimer clock;
        int duration = 0;
    };
    struct CanvasLayerGeometry {
        double x;
        double y;
        double width;
        double height;
        double depth;
    };
    QHash<int, InputCameraMove> inputCameraMoves_;
    QHash<int, QList<CanvasLayerGeometry>> canvasGeometry_;
    GstElement *inputViewer_ = nullptr;
    int inputViewerSlot_ = -1;
    GstElement *canvasOwner(int slot) const;
    enum class CanvasFeed { Standard, Browser, CompactBrowser, File };
    static constexpr QSize compactBrowserCanvasSize{480, 270};
    static constexpr QSize compactFileCanvasSize{640, 360};
    bool omitFullFileTransportForProductionTest_ = false;
    bool omitFullBrowserTransportForProductionTest_ = false;
    bool clockedClipProgramAudio_ = false;
    static bool useNativeBrowserCanvas();
    static bool useCompactBrowserCanvas();
    static bool registerCanvasAlphaStrip();
    bool usePlanarCanvas() const;
    bool usePlanarCompactBrowserCanvas() const;
    static bool useCompactFileCanvas();
    bool useNativeFileVideo(const MediaInput &input) const;
    bool needsFullVideo(const MediaInput &input) const;
    void setFullVideoEnabled(MediaInput &input, bool enabled);
    CanvasFeed canvasFeed(int slot) const;
    bool ensureInputTap(int slot);
    void refreshInputCanvases();
    void applyInputCanvas(int slot);
    static void placeCanvasLayer(GstPad *pad, const CanvasLayerGeometry &layer, const InputCameraPose &pose);
    void updateInputCameraMoves();
    static bool usesInputCamera(const QVariantMap &canvases);
    bool updateInputCanvasLayers(int slot, const QVariantList &layers);
    void disconnectInputCanvas(int slot);
    bool canvasReferences(int slot) const;
    bool validInputGraph(const SceneEntries &scenes, const QVariantMap &canvases) const;
    void applyInputFraming(int slot);
    static bool isAudioFile(const QString &path);
    static constexpr int mediaLibraryLimit = 1000;
    // Slot 5 precedes the library and the other five scene slots are reserved within it.
    static constexpr int lastMediaSlot = firstMediaSlot + mediaLibraryLimit + int(sceneSlots.size()) - 2;
    static bool validMediaSlot(int slot);
    int nextMediaSlot() const;
    static bool isImageFile(const QString &path);
    static bool isPdfFile(const QString &path);
    static bool isHtmlFile(const QString &path);
    static bool isRemotePage(const QUrl &url);
    static bool isNetworkStream(const QUrl &url);
    const char *mpegDeinterlacingStage(const QUrl &url) const;
    static QString sourceAudioPeriodStage();
    void connectClockedFileAudio(MediaInput &input);
    static void configureAudioDeliveryPriority(GstElement *decoder);
    bool setMediaLocation(MediaInput &input, const QUrl &url, bool explicitNetwork);
    int addMediaInput(const QUrl &url, bool load, bool explicitNetwork);
    static QUrl mediaUrl(const MediaInput &input);
    static bool mediaExists(const MediaInput &input);
    bool sceneReferencesMedia(int slot) const;
    bool mediaInputOnAir(const MediaInput &input) const;
    MediaInput *mediaInput(int slot) const;
    bool attachMediaInput(MediaInput &input);
    void detachMediaInput(MediaInput &input);
    void openMediaInput(MediaInput &input);
    void scheduleNetworkRetry(MediaInput &input);
    void resetInputVideoDelay(MediaInput &input);
    void openImageInput(MediaInput &input);
    bool startStillDecoder(MediaInput &input, bool replaceable);
    bool publishStill(MediaInput &input, const QImage &image, bool complete);
    void renderDocumentPage(MediaInput &input, int page);
    void openWebInput(MediaInput &input);
    bool stageMediaReplacement(const QString &id, const QUrl &url, const QByteArray &webData,
                               const QUrl &feed = {}, bool csv = false, bool active = false,
                               const QJsonObject &fields = {});
    void openOmtInput(MediaInput &input);
    bool openScreenDecoder(MediaInput &input, const QString &source);
    void startScreenDecoder(MediaInput &input);
    void stopScreenInput(MediaInput &input);
    static void watchMediaPicture(MediaInput &input);
    bool pollMediaInput(MediaInput &input);
    std::pair<QString, QString> mediaIsolationChannels(int slot) const;
    void pollMediaInputs();
    void clearMediaInputs();
    void updateMediaMix(double amount);

    struct RecordingVideoStats {
        explicit RecordingVideoStats(int fps) : fps(fps) {}
        const int fps;
        std::atomic<quint64> encodedFrames{0};
        std::atomic<quint64> estimatedMissingFrames{0};
        GstClockTime lastPts = GST_CLOCK_TIME_NONE;
    };

    struct RtmpVideoStats {
        std::atomic<quint64> enteredMux{0};
        std::atomic<quint64> leftMux{0};
    };

    struct Output {
        GstElement *pipeline = nullptr;
        std::array<std::pair<GstPad *, gulong>, 2> isoSourceProbes{};
        std::array<std::shared_ptr<ClipIsoTrack>, 2> isoSourceTracks{};
        quint64 isoHeldFrames = 0;
        QString state = QStringLiteral("Idle");
        QElapsedTimer closing;
        QString location;
        QElapsedTimer opening;
        int source = -1;
        bool sourceAudio = false;
        bool decoderTimestamps = false;
        bool clipIsoAudioMuted = true;
        int audioBus = 0;
        int additionalAudioBuses = 0;
        int recordingProfile = 0;
        std::unique_ptr<RecordingVideoStats> videoStats;
        std::shared_ptr<ProgramRelay::VideoCounts> programVideoCounts;
        QString timelinePath;
        QString timelineSource;
        GstClockTime timelineOrigin = GST_CLOCK_TIME_NONE;
        GstClockTime timelineStop = GST_CLOCK_TIME_NONE;
        QJsonArray timelineSegments;
        QJsonArray timelineAudioTracks;
        quint64 segmentTime = 0;
        quint64 segmentBytes = 0;
        bool timelineWarning = false;
        bool recordingEos = false;
    };

    struct RtmpDestination {
        Output output;
        std::shared_ptr<RtmpVideoStats> videoStats;
        QString url;
        QString error;
        QString key;
        double kbps = 0;
        bool reconnect = true;
        int retryCount = 0;
        QTimer retry;
        QElapsedTimer progress;
        QElapsedTimer statsCheck;
        QElapsedTimer stable;
        quint64 bytes = 0;
    };

    struct SrtTransition {
        std::mutex mutex;
        std::atomic_bool cancelled{false};
        std::atomic_bool started{false};
        std::atomic_bool closed{false};
        std::atomic_int callers{0};
        std::atomic_bool statsPending{false};
        quint64 statsBytes = 0;
        qint64 statsMeasuredAt = -1;
    };
    using SrtTransitionRef = std::shared_ptr<SrtTransition>;

    struct SrtDestination {
        Output output;
        int videoTap = -1;
        QString videoSource = QStringLiteral("program");
        int videoSlot = -1;
        SrtTransitionRef transition;
        SrtTransitionRef retiring;
        QString endpoint;
        QString mode;
        QString error;
        QElapsedTimer progress;
        QElapsedTimer statsCheck;
        qint64 statsMeasuredAt = -1;
        quint64 transportBytes = 0;
        quint64 bytes = 0;
        double kbps = 0;
        int callers = 0;
    };

    struct InternalRoute {
        QString name;
        QString source = QStringLiteral("program");
        int audioBus = 0;
        bool operator==(const InternalRoute &) const = default;
    };
    struct RoutedVideoTap {
        GstElement *bin = nullptr;
        QString source;
        int sourceSlot = -1;
        int users = 0;
    };

    void tick();
    void closeIdleThumbnails();
    GstElement *thumbnailGate(int slot) const;
    QByteArray serializeProject(const QDir *projectFolder = nullptr, bool disarmRundown = false,
                                const std::function<QString(const QString &)> &mapAsset = {}) const;
    bool readProject(const QUrl &url, bool recover, bool allowRundown = true, const QByteArray *verified = nullptr);
    void resetProjectBaseline();
    void updateMix(double amount);
    void updateTransitionPad(GstPad *pad, int source, double amount);
    void report(const QString &notice);
    void recordVideoTo(Output &output, const QUrl &url, const QString &isoChannel = {},
                       int audioBus = 0, const QString &isoAudioChannel = {}, int source = -1, int profile = 0,
                       int additionalAudioBuses = 0);
    void startOutput(Output &output, bool recording, const QString &destination,
                     const QString &isoChannel = {}, const QString &isoAudioChannel = {});
    void pollRecording(Output &output);
    void updateRecordingSegment(Output &output, const GstStructure *message, bool opened);
    void writeRecordingTimeline(Output &output, const QString &state);
    void pollIsolatedRecordings();
    void setClipIsoHold(bool hold);
    bool isoActive(int source = -1) const;
    bool isRecordingPathInUse(const QString &location) const;
    void pollStream(RtmpDestination &stream);
    void pollSrt(SrtDestination &destination);
    void srtFailed(SrtDestination &destination, const QString &reason = {});
    int routedVideoSlot(const QString &source) const;
    static int internalRouteIndex(const QString &key);
    static bool validInternalRoute(const InternalRoute &route);
    QString internalRouteName(int index) const;
    bool internalRouteInUse(int index) const;
    QString routedVideoName(const QString &source) const;
    bool acquireRoutedVideoTap(int index, const QString &source, int sourceSlot);
    void releaseRoutedVideoTap(int index);
    void failRoutedVideoTap(int index, const QString &reason);
    void updateRoutedVideoTaps();
    bool routedVideoUses(int source) const;
    bool refreshMultiviewOutput();
    void pollMultiviewOutput();
    bool multiviewUses(int source) const;
    void streamFailed(RtmpDestination &stream);
    void pollClip();
    void pollCamera(int slot);
    void pollCameraAudio(int slot);
    void updateCameraAudio(int slot);
    void stopCameraAudio(int slot);
    bool checkCameraEdit(int slot);
    bool connectCamera(GstDevice *device, int slot, const QString &key);
    void retryCameraConnections(bool immediately = false);
    void pollMicrophone();
    void pollMonitor();
    void startDeckLinkPipeline(GstElement *pipeline, const QString &name);
    void closeDeckLinkOutput();
    void pollDeckLinkOutput();
    void closeNdiOutput();
    void pollNdiOutput();
    void updateNdiTally();
    friend bool verifyNdiOutput(Studio &studio, const QString &name, const QUrl &recording, const QUrl &auxiliary,
                               bool internalRoute);
    friend bool verifySrtRoutes(Studio &studio, const QStringList &ports, const QString &recording,
                               const QStringList &tones, bool routedVideo, bool internalRoutes);
    void closeVirtualCamera();
    void pollVirtualCamera();
    friend bool verifyDeckLinkOutput(Studio &studio);
    friend bool verifyScreenCapture(Studio &studio, const QString &recording);
    bool startMonitor(int slot, bool afterFader, bool probe);
    GstElement *monitorTap(int slot, bool afterFader) const;
    void closeMonitor(const QString &state);
    void pullFrame(const char *name, bool program, bool fullResolution = false);
    static QString thumbnailBranch(const QString &tee, const QString &suffix);
    void finishTake();
    bool applyScene(int index, bool geometryOnly = false);
    void applyMergeGeometry();
    bool connectNestedScene(int scene, int branch, int source);
    void disconnectNestedScene(int scene, int branch);
    void clearNestedSceneLinks();
    bool sceneSourceAvailable(int slot) const;
    bool sceneContainsSource(int input, int source, bool visibleOnly) const;
    bool applySceneEdit(const SceneLayout &layout);
    void rememberSceneEdit(const SceneLayout &before);
    void restoreSceneEdit(bool redo);
    void discardSceneHistoryForSource(int source);
    void updateSceneActivity(bool refresh = false);
    bool usesSource(int input, int source) const;
    bool sourceOnAir(int source, bool includePreparingOverlays = true) const;
    struct ClipRange {
        qint64 inMs = 0;
        qint64 outMs = -1;
        bool trimmed() const { return inMs > 0 || outMs >= 0; }
        bool operator==(const ClipRange &) const = default;
    };
    struct PlaylistEntry {
        QString path;
        ClipRange range;
        QString id;
        std::optional<Rundown::Cue> cue;
        bool operator==(const PlaylistEntry &) const = default;
    };
    static bool validClipRange(const ClipRange &range);
    qint64 playlistDuration(const PlaylistEntry &entry) const;
    void probeNextPlaylistDuration();
    void readPlayingDuration(GstElement *clip, const PlaylistEntry &entry);
    GstElement *makeClip(const QUrl &url, int lane, bool trimmed, bool standby,
                         std::atomic<guint32> &sequence);
    static bool seekClip(GstElement *clip, const ClipRange &range, std::atomic<guint32> &sequence);
    void openClip(const QUrl &url);
    bool canEditPlaylistClip(int index) const;
    void advancePlaylist();
    bool beginTake(int target, int milliseconds, const QString &style);
    QString playlistCueName(const PlaylistEntry &entry) const;
    int rundownCueTarget(const QString &id, bool audio) const;
    bool playlistCueAvailable(const Rundown::Cue &cue) const;
    bool runPlaylistCue(const Rundown::Cue &cue);
    void pollPlaylistCue();
    void cancelPlaylistCue();
    void setPlaylistCueState(const PlaylistEntry &entry, const QString &state);
    void finishPlaylistClip(bool success, bool skipped = false);
    void beginPlaylist(int index);
    void endPlaylist(int source, bool clearCheckpoint = true);
    const MediaInput *playlistFallback() const;
    int playlistFallbackSource() const;
    int startPlaylistFallback();
    QString playlistSourceIdentity(int slot) const;
    static constexpr int rundownStartLimit = 64;
    bool rundownCanTake() const;
    int rundownClipIndex(const QString &id) const;
    void refreshRundownConfiguration();
    void loadRundownExecution();
    bool lockRundownExecution();
    bool saveRundownExecution(const Rundown::Execution &next);
    bool checkpointPlaylistTake(bool resumeCurrent = false);
    void pollRundown(const QDateTime &now);
    friend bool verifyRundownClockJump(Studio &studio, const QUrl &project);
    void prepareScheduledCue(const QDateTime &now);
    void prepareNextPlaylistClip();
    void preparePlaylistClip(int index);
    void pollNextPlaylistClip();
    void clearNextPlaylistClip();
    void selectClipLane(int lane);
    void takePlaylistSource(int index);
    bool pushGraphic(const QImage &image);
    int layerMatteRoute() const;
    void updateLayerMattePreview();
    void captureLayerMatte(GstPad *pad, GstBuffer *buffer, int route);
    void startBrowser(const QString &path);
    void stopBrowser();
    void browserFailed(const QString &reason);
    void stopOutput(Output &output);
    void releaseOutput(Output &output);
    int programRoute(const Output &output) const;
    int recordingSlot(const Output &output) const;
    int rtmpIndex(const Output &output) const;
    int srtIndex(const Output &output) const;
    bool joinSource(GstElement *&source, const QString &description,
                    GstDevice *device, int cameraSlot);

    QTimer timer_;
    QImage telestratorCanvas_;
    bool telestratorLive_ = false;
    bool telestratorDirty_ = false;
    const int videoRate_;
    ProgramRelay relay_;
    GstElement *deckLinkOutput_ = nullptr;
    QString deckLinkOutputName_;
    QString deckLinkOutputState_;
    QElapsedTimer deckLinkOpening_;
    GstElement *ndiOutput_ = nullptr;
    int ndiInternalRoute_ = -1;
    int ndiVideoTap_ = -1;
    QString ndiOutputName_;
    QString ndiOutputState_;
    QElapsedTimer ndiOpening_;
    GstElement *virtualCamera_ = nullptr;
    int loudnessTarget_ = -23;
    int truePeakTarget_ = -1;
    SceneEntries scenes_{};
    QHash<QString, std::shared_ptr<const ColorLut::Cube>> lutCache_;
    bool prepareLut(const QString &path);
    struct NestedSceneLink {
        GstPad *output = nullptr;
        int source = -1;
    };
    std::array<std::array<NestedSceneLink, sceneBranchCount>, sceneSlots.size()> nestedSceneLinks_{};
    QList<int> sceneOrder_;
    std::array<SceneHistory, sceneSlots.size()> sceneHistory_{};
    std::optional<SceneLayout> sceneEditStart_;
    int sceneEditorIndex_ = 0;
    std::vector<std::unique_ptr<MediaInput>> mediaInputs_;
    std::array<QString, 5> builtInInputNames_;
    QList<int> enabledBuiltInInputs_{1};
    QStringList multiviewSources_;
    std::array<InternalRoute, LiveForgeMedia::internalRouteCount> internalRoutes_{};
    std::array<RoutedVideoTap, LiveForgeMedia::routedPictureCount> routedVideoTaps_{};
    struct MultiviewOutputCell {
        int slot = -1;
        int pad = -1;
        bool alpha = false;
    };
    GstElement *multiviewOutput_ = nullptr;
    QList<MultiviewOutputCell> multiviewOutputCells_;
    bool multiviewOutputDirty_ = false;
    QVariantList savedSceneLayouts_;
    QElapsedTimer fade_;
    double mixAmount_ = 1.0;
    QElapsedTimer blackoutFade_;
    double blackoutStart_ = 0;
    double blackoutAmount_ = 0;
    bool blackedOut_ = false;
    bool blackoutAudio_ = true;
    int configuredFadeMilliseconds_ = 350;
    QString transitionStyle_ = QStringLiteral("fade");
    QString activeTransitionStyle_;
    QString transitionDirection_ = QStringLiteral("left");
    std::shared_ptr<const StingerAsset> stingerAsset_;
    std::shared_ptr<std::atomic_bool> stingerCancel_;
    QFutureWatcher<std::shared_ptr<const StingerAsset>> stingerLoader_;
    QString stingerPath_, stingerState_ = QStringLiteral("Empty"), stingerError_;
    int stingerCutMs_ = 500, stingerFrame_ = 0;
    qint64 stingerAudioFrame_ = 0;
    double stingerVolume_ = 1;
    bool stingerPlaying_ = false, stingerCut_ = false;
    GstClockTime stingerOrigin_ = 0;
    GstElement *stingerBin_ = nullptr, *stingerVideo_ = nullptr, *stingerAudio_ = nullptr;
    GstPad *stingerVideoPad_ = nullptr, *stingerAudioPad_ = nullptr;
    bool attachStinger();
    void closeStinger();
    bool startStinger();
    void tickStinger();
    GstClockTime engineTime() const;
    bool mergeActive_ = false;
    bool mergeSingleScene_ = false;
    int programAudioDelayMs_ = 0;
    bool manualFade_ = false;
    int fadeDuration_ = 0;
    int fadeTarget_ = 0;
    int preview_ = 1;
    int program_ = 1;
    bool tone_ = false;
    bool displayActive_ = false;
    bool previewDisplayActive_ = false;
    bool monitorFeedsActive_ = false;
    QHash<int, QDeadlineTimer> thumbnailRequests_;
    std::atomic<quint64> mixedProgramFrames_{0};
    QHash<QString, std::shared_ptr<std::atomic<quint64>>> productionStageFrames_;
    quint64 programMixerQosDrops_ = 0;
    QByteArray observedProgramCrop_;
    quint64 programCropQosDrops_ = 0;
    QByteArray observedProgramCanvas_;
    quint64 programCanvasQosDrops_ = 0;
    quint64 programCanvasConvertQosDrops_ = 0;
    qreal peak_ = 0;
    QString notice_;
    static constexpr qint64 projectSizeLimit = 4 * 1024 * 1024;
    QUrl projectUrl_;
    QByteArray savedProject_;
    QByteArray lastDraft_;
    QString recoveryPath_;
    std::unique_ptr<QLockFile> recoveryLock_;
    QTimer recoveryTimer_;
    bool recoveryPending_ = false;
    bool recoveryFailed_ = false;
    bool recoveredProject_ = false;
    bool trackProjectChanges_ = false;
    QString sourceState_ = QStringLiteral("No clip");
    QString overlayState_ = QStringLiteral("No graphic");
    QString clipPath_;
    QString overlayPath_;
    bool overlayLoaded_ = false;
    BrowserRenderer browser_;
    std::array<OverlayChannel, overlayCount> overlays_{};
    std::unique_ptr<OverlayFeed> overlayPreview_;
    int overlayPreviewSlot_ = -1;
    GstElement *pipeline_ = nullptr;
    GstElement *clip_ = nullptr;
    GstElement *mic_ = nullptr;
    GstElement *monitor_ = nullptr;
    GstPad *monitorPad_ = nullptr;
    gulong monitorProbeId_ = 0;
    int monitorSource_ = -2;
    bool monitorAfterFader_ = false;
    QString monitorState_ = QStringLiteral("Idle");
    qreal monitorPeak_ = 0;
    double monitorVolume_ = 0.4;
    QElapsedTimer monitorOpening_;
    QList<GstDevice *> monitorOutputs_;
    GstDevice *monitorOutput_ = nullptr;
    QString monitorOutputName_;
    QElapsedTimer micStarting_;
    QString micState_ = QStringLiteral("Idle");
    InputAudio clipAudio_;
    InputAudio microphoneAudio_{1.0, false, false, 0.0};
    std::atomic_uint micBuffers_{0};
    QElapsedTimer playlistStarting_;
    QElapsedTimer playlistCueClock_;
    QHash<QString, QString> playlistCueStates_;
    OverlayCue playlistOverlay_;
    QList<PlaylistEntry> playlist_;
    QHash<QString, qint64> playlistMediaDurations_;
    QFutureWatcher<qint64> playlistDurationProbe_;
    QTimer transportTimer_;
    mutable QElapsedTimer transportCacheClock_;
    mutable QVariantMap transportCache_;
    QFutureWatcher<qint64> inputDurationProbe_;
    QVariantMap recordingWriteCheck_;
    QFutureWatcher<QVariantMap> recordingWriteProbe_;
    QVariantMap encoderPreflight_;
    std::atomic_bool encoderPreflightCancelled_{false};
    QFutureWatcher<QVariantMap> encoderPreflightProbe_;
    QFutureWatcher<QString> portableProjectExport_;
    QFutureWatcher<QPair<QUrl, QByteArray>> portableProjectOpen_;
    QByteArray portableProjectOpenBaseline_;
    QUrl portableProjectOpenSource_;
    QString inputDurationPath_;
    QHash<QString, qint64> inputDurations_;
    void probeNextInputDuration();
    QString playlistDurationPath_;
    std::optional<ClipRange> pendingPlaylistSeek_;
    std::atomic<guint32> playlistSeekSequence_{GST_SEQNUM_INVALID};
    enum class PreloadState { Idle, Preparing, Ready, Unavailable };
    struct PlaylistPreload {
        GstElement *pipeline = nullptr;
        PlaylistEntry entry;
        QElapsedTimer started;
        std::atomic<guint32> seekSequence{GST_SEQNUM_INVALID};
        int index = -1;
        bool needsSeek = false;
        bool hasFrame = false;
        bool prerolled = false;
        PreloadState state = PreloadState::Idle;
    } preload_;
    int clipLane_ = 0;
    int playlistIndex_ = -1;
    int playlistFailures_ = 0;
    int playlistSkipped_ = 0;
    bool playlistRunning_ = false;
    bool playlistRepeat_ = false;
    bool playlistRestoreProgram_ = false;
    bool chromaAvailable_ = false;
    bool deinterlaceAvailable_ = false;
    std::array<std::array<std::atomic_uint, sceneBranchCount>, sceneSlots.size()> layerKeyEffects_{};
    int mattePreviewLayer_ = -1;
    int mattePreviewRoute_ = -1;
    quint64 mattePreviewSequence_ = 0;
    quint64 mattePreviewTicket_ = 0;
    std::atomic<quint64> matteCaptureRequest_{0};
    QElapsedTimer mattePreviewInterval_;
    std::atomic_bool clipClockCorrection_{true};
    QString playlistFallbackId_;
    int playlistPreviousSource_ = -1;
    QString playlistPreviousIdentity_;
    QList<Rundown::Start> rundownStarts_;
    Rundown::Execution rundownExecution_;
    std::unique_ptr<QLockFile> rundownLock_;
    QTimer rundownTimer_;
    QByteArray rundownConfiguration_;
    QByteArray rundownSavedConfiguration_;
    QByteArray rundownSavedProjectDigest_;
    QString rundownExecutionPath_;
    QString rundownFailure_;
    QString rundownPreloadId_;
    bool rundownArmed_ = false;
    bool rundownHoldOnOpen_ = false;
    bool rundownHeld_ = false;
    bool rundownResume_ = false;
    bool rundownTracking_ = false;
    bool rundownOutdated_ = false;
    struct CameraInput {
        GstElement *pipeline = nullptr;
        QString name;
        QString key;
        QString issue;
        QElapsedTimer opening;
        QElapsedTimer sinceFrame;
        unsigned observedFrames = 0;
        std::atomic_uint frames{0};
        GstElement *sound = nullptr;
        QString soundName;
        QString soundId;
        InputAudio audio;
        std::atomic_uint soundBuffers{0};
    };
    std::array<CameraInput, 2> camera_{};
    QElapsedTimer lastCameraScan_;
    Output record_;
    Output backupRecord_;
    std::array<Output, LiveForgeMedia::isolatedRecorderCount> isolated_{};
    QString recordingClockId_;
    QString recordingClockUtc_;
    int segmentSeconds_ = 60;
    int segmentMebibytes_ = 0;
    std::array<RtmpDestination, LiveForgeMedia::rtmpDestinationCount> streams_;
    std::array<SrtDestination, LiveForgeMedia::srtDestinationCount> srtDestinations_;
    QList<GstDevice *> devices_;
    QList<GstDevice *> audioDevices_;
    GstDeviceProvider *ndiDiscovery_ = nullptr;
    NdiTally ndiTally_;
};
