#pragma once
#include <QImage>
#include <QString>
#include <QByteArray>
#include <QList>
#include <atomic>
#include <memory>

struct StingerAsset {
    QList<QImage> frames;
    QByteArray audio;
    QString error;
    int durationMs = 0;
    qint64 bytes = 0;
};
// Predecode off the UI thread. Native dimensions and straight alpha are retained;
// video is normalized to 30 fps and audio to interleaved stereo float at 48 kHz.
std::shared_ptr<const StingerAsset> decodeStinger(const QString &path, const std::shared_ptr<std::atomic_bool> &cancel);
