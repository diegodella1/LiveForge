#pragma once

#include <QObject>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <memory>

class QTcpServer;
class QTcpSocket;
class QWebSocket;
class QWebSocketServer;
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
    void readRequest(QTcpSocket &socket, QTimer &deadline);
    void acceptEventConnections();
    void queueEventSnapshot();
    void publishEventSnapshot();
    void closeEvents();
    QJsonArray inputs() const;
    int sourceSlot(const QString &id) const;
    QString sourceId(int slot) const;
    QByteArray state() const;
    bool performAction(const QJsonObject &command);
    bool drawTelestrator(const QJsonObject &command);
    bool startMacro(const QJsonObject &command);
    bool beginMacro(const QJsonArray &steps, int timeout, const QString &triggerId = {});
    bool startScript(const QJsonObject &command);
    bool macroActive() const;
    void advanceMacro();
    void finishMacro(const QString &status);
    struct MacroTrigger {
        QString id;
        QJsonObject event;
        QJsonArray steps;
        int timeoutMs;
        int debounceMs;
        qint64 dueUtcMs;
        QElapsedTimer lastRun;
        int runCount = 0;
        QString result;
        bool armed = true;
    };
    bool armMacroTrigger(const QJsonObject &command);
    bool removeMacroTrigger(const QJsonObject &command);
    void clearMacroTriggers();
    QJsonArray macroTriggerState() const;
    void runMacroTriggers(const QString &kind, const QJsonValue &value);
    void runMacroTrigger(MacroTrigger &trigger);
    void pollMacroTriggerTimes();
    void scheduleMacroTriggerTimes();

    Studio &studio_;
    std::unique_ptr<QTcpServer> server_;
    std::unique_ptr<QWebSocketServer> eventServer_;
    // An empty value denotes a peer that has not authenticated yet.
    QHash<QWebSocket *, QByteArray> eventPeers_;
    QTimer eventTimer_;
    QByteArray token_;
    QJsonArray macroSteps_;
    QTimer macroTimer_;
    QTimer scriptTimer_;
    QProcess scriptWorker_;
    QElapsedTimer macroElapsed_;
    QString macroState_ = QStringLiteral("idle");
    QString macroTriggerId_;
    qsizetype macroStep_ = 0;
    int macroTimeoutMs_ = 0;
    QList<MacroTrigger> macroTriggers_;
    QTimer macroTriggerTimer_;
    bool macroTransitionPending_ = false;
    bool network_ = false;
    bool locked_ = false;
};
