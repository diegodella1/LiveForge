#pragma once

#include <QDBusUnixFileDescriptor>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class ScreenPortal final : public QObject {
    Q_OBJECT

public:
    explicit ScreenPortal(QObject *parent = nullptr);
    ~ScreenPortal() override;
    void start(bool cursor);
    void close();

signals:
    void ready(int fd, uint node, const QString &serial);
    void stopped(const QString &reason);

private slots:
    void response(uint status, const QVariantMap &results);
    void closed();

private:
    enum class Step { Idle, Create, Select, Start, Open, Capturing };
    void request(Step step, const QString &method, QVariantList arguments, QVariantMap options = {});
    void openRemote(const QVariantMap &results);
    void fail(const QString &reason);

    Step step_ = Step::Idle;
    QString requestPath_;
    QString sessionPath_;
    QDBusUnixFileDescriptor remote_;
    QTimer deadline_;
    bool cursor_ = true;
};
