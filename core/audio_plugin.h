#pragma once

#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>
#include <cstdint>
#include <memory>

class QUrl;
struct _GstElement;

namespace PluginAudio {
class Transport {
public:
    explicit Transport(int socket);
    ~Transport();
    Transport(const Transport &) = delete;
    Transport &operator=(const Transport &) = delete;

    void process(float *audio, size_t frames);
    int socket() const { return socket_; }

private:
    int socket_;
    uint32_t sequence_ = 0;
    bool waitingForReply_ = false;
};

class Host : public QObject {
    Q_OBJECT
public:
    explicit Host(QObject *parent = nullptr);
    ~Host() override;
    bool available() const;
    void start(const QUrl &bundle, const QString &uri, _GstElement *processor);
    void stop();
    QString status() const { return status_; }
signals:
    void changed();

private:
    QString executable() const;
    void readReady();
    void closeWorkerSocket();
    void resetLink();
    void setStatus(const QString &status);

    QProcess process_;
    QTimer startup_;
    std::unique_ptr<QSocketNotifier> notifier_;
    std::shared_ptr<Transport> transport_;
    _GstElement *processor_ = nullptr;
    int childSocket_ = -1;
    QString status_;
};
}
