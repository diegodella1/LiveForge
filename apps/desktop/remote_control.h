#pragma once

#include <QObject>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <memory>

class QTcpServer;
class QTcpSocket;
class QJsonObject;
class Studio;

class RemoteControl final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString token READ token NOTIFY changed)
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY changed)
    Q_PROPERTY(bool locked READ locked WRITE setLocked)
public:
    explicit RemoteControl(Studio &studio);
    ~RemoteControl() override;

    bool running() const;
    bool locked() const { return locked_; }
    void setLocked(bool locked);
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
    int sourceSlot(const QString &id) const;
    QByteArray state() const;
    bool performAction(const QJsonObject &command);
    bool drawTelestrator(const QJsonObject &command);
    bool startMacro(const QJsonObject &command);
    bool startScript(const QJsonObject &command);
    bool macroActive() const;
    void advanceMacro();
    void finishMacro(const QString &status);

    Studio &studio_;
    std::unique_ptr<QTcpServer> server_;
    QByteArray token_;
    QJsonArray macroSteps_;
    QTimer macroTimer_;
    QTimer scriptTimer_;
    QProcess scriptWorker_;
    QElapsedTimer macroElapsed_;
    QString macroState_ = QStringLiteral("idle");
    qsizetype macroStep_ = 0;
    int macroTimeoutMs_ = 0;
    bool network_ = false;
    bool locked_ = false;
};
