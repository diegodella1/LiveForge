#pragma once

#include <QByteArray>
#include <QFutureWatcher>
#include <QImage>
#include <QVariantMap>
#include <QObject>
#include <QTimer>
#include <QUrl>

class QProcess;

class BrowserRenderer final : public QObject {
    Q_OBJECT
public:
    explicit BrowserRenderer(QObject *parent = nullptr);
    ~BrowserRenderer() override;

    static bool available();
    static void finishRetiredWorkers();
    static constexpr QSize frameSize{960, 540};
    static constexpr int graphicsDataLimit = 64 * 1024;
    void start(const QUrl &page, const QByteArray &graphicsData = {});
    void updateGraphicsData(const QByteArray &graphicsData);
    void stop(bool wait = false);
    void input(const QVariantMap &event);

signals:
    void started(qint64 processId);
    void frameReady(const QImage &frame);
    void failed(const QString &reason);

private:
    void readFrames();
    void decodeLatestFrame();
    void fail(const QString &reason);

    QProcess *process_ = nullptr;
    QByteArray data_;
    QByteArray pendingFrame_;
    QFutureWatcher<QImage> decoder_;
    quint64 generation_ = 0;
    quint64 decodingGeneration_ = 0;
    bool decoding_ = false;
    QByteArray graphicsData_;
    QTimer watchdog_;
};
