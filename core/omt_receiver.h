#pragma once

#include <QByteArray>
#include <QObject>
#include <QUrl>
#include <gst/gst.h>
#include <array>

class QProcess;

class OmtReceiver : public QObject
{
    Q_OBJECT

public:
    ~OmtReceiver() override;
    static bool available();
    void start(const QUrl &address, GstElement *decoder);

signals:
    void failed(const QString &reason);

private:
    void readFrames();
    void stop();
    void fail(const QString &reason);

    QProcess *process_ = nullptr;
    GstElement *decoder_ = nullptr;
    QByteArray bytes_;
    std::array<int, 4> videoFormat_{};
    std::array<int, 2> audioFormat_{};
    GstClockTime clockOrigin_ = GST_CLOCK_TIME_NONE;
    quint64 sourceOrigin_ = 0;
};
