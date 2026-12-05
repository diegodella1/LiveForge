#pragma once
#include <QString>
#include <QStringList>
class Studio;
bool verifyInputOverlays(Studio &studio, const QString &directory, const QString &media);
bool verifyStinger(Studio &studio, const QString &directory, const QString &media);
bool verifyMotionTransitions(Studio &studio, const QString &directory);
bool verifyProductionAudio(Studio &studio, const QString &directory, const QString &media);
bool verifyProductionComposition(Studio &studio, const QString &directory);
bool verifyAudioRoutes(Studio &studio, const QString &directory, const QStringList &media);
