#pragma once
#include <QString>
#include <QStringList>
class QUrl;
class Studio;
bool verifyBankSync(Studio &studio, const QString &file, const QString &recording, const QString &iso,
                    int seconds, bool useCanvas, bool useAux);
bool verifyBaseProfile(Studio &studio, const QStringList &videos, const QStringList &pages,
                       const QString &recording, const QUrl &receiver, int seconds);
bool verifyProductionProfile(Studio &studio, const QStringList &videos, const QStringList &pages,
                             const QString &recording, const QString &backup, const QUrl &primaryRtmp,
                             const QUrl &secondaryRtmp, const QUrl &srt, int seconds);
bool verifyInputOverlays(Studio &studio, const QString &directory, const QString &media);
bool verifyStinger(Studio &studio, const QString &directory, const QString &media);
bool verifyMotionTransitions(Studio &studio, const QString &directory);
bool verifyProductionAudio(Studio &studio, const QString &directory, const QString &media);
bool verifyProductionComposition(Studio &studio, const QString &directory);
bool verifyAudioRoutes(Studio &studio, const QString &directory, const QStringList &media);
bool verifyRemoteControls(Studio &studio);
bool verifyTitleDataFeed(Studio &studio);
bool verifyNdiTally(Studio &studio);
bool verifyDeckLinkOutput(Studio &studio);
bool verifyScreenCapture(Studio &studio, const QString &recording);
bool verifyVideoDelay(Studio &studio, const QString &media, const QString &project);
bool verifyPdfInput(Studio &studio, const QString &directory);
bool verifyClipIsoTransport(Studio &studio, const QString &media, const QString &recording);
