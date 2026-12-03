#pragma once

#include <QByteArray>
#include <QImage>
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
    void start(const QUrl &page);
    void stop(bool wait = false);

signals:
    void frameReady(const QImage &frame);
    void failed(const QString &reason);

private:
    void readFrames();
    void fail(const QString &reason);

    QProcess *process_ = nullptr;
    QByteArray data_;
    QTimer watchdog_;
};
