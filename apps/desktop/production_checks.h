#pragma once
#include <QString>
#include <QStringList>
class Studio;
bool verifyProductionAudio(Studio &studio, const QString &directory, const QString &media);
bool verifyProductionComposition(Studio &studio, const QString &directory);
bool verifyAudioRoutes(Studio &studio, const QString &directory, const QStringList &media);
