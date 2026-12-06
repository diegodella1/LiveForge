#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <memory>

class QTcpServer;
class QTcpSocket;
class QJsonArray;
class QJsonObject;
class Studio;

class RemoteControl final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString token READ token NOTIFY changed)
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY changed)
    Q_PROPERTY(bool locked MEMBER locked_)
public:
    explicit RemoteControl(Studio &studio);
    ~RemoteControl() override;

    bool running() const;
    QString token() const;
    QStringList addresses() const;
    Q_INVOKABLE QString start(int port, bool network, const QUrl &certificate, const QUrl &privateKey);
    Q_INVOKABLE void stop();

signals:
    void changed();

private:
    void acceptConnections();
    void readRequest(QTcpSocket &socket, QByteArray &request);
    QJsonArray inputs() const;
    QByteArray state() const;
    bool performAction(const QByteArray &body);
    bool drawTelestrator(const QJsonObject &command);

    Studio &studio_;
    std::unique_ptr<QTcpServer> server_;
    QByteArray token_;
    bool network_ = false;
    bool locked_ = false;
};
