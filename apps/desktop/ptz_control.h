#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QVariant>
#include <functional>

class QXmlStreamReader;
class QXmlStreamWriter;
class QNetworkReply;
class Studio;

class PtzControl final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QString sourceId READ sourceId NOTIFY changed)
    Q_PROPERTY(QVariantMap settings READ settings NOTIFY changed)
    Q_PROPERTY(bool configured READ configured NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool moving READ moving NOTIFY changed)
    Q_PROPERTY(bool blocked READ blocked NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantMap position READ position NOTIFY changed)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY changed)
    Q_PROPERTY(QString pendingPreset READ pendingPreset NOTIFY changed)
public:
    explicit PtzControl(Studio &studio);
    ~PtzControl() override;

    QVariantList sources() const;
    QString sourceId() const { return selected_; }
    QVariantMap settings() const;
    bool configured() const { return cameras_.contains(selected_) && sourceSlot() >= 0; }
    bool busy() const { return reply_ || viscaOperation_ != Visca::Idle; }
    bool moving() const { return motion_ != Motion::Idle; }
    bool blocked() const;
    QString message() const { return message_; }
    QVariantMap position() const { return position_; }
    QVariantList presets() const { return presets_; }
    QString pendingPreset() const;

    Q_INVOKABLE bool selectSource(const QString &id);
    Q_INVOKABLE bool configure(const QUrl &endpoint, const QString &profile, const QString &username,
                               const QString &password, bool inhibit, bool httpDigest = false);
    Q_INVOKABLE bool configureVisca(const QString &address, int port, bool inhibit);
    Q_INVOKABLE bool refreshPosition();
    Q_INVOKABLE bool refreshPresets();
    Q_INVOKABLE bool jog(double pan, double tilt, double zoom);
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool storePreset(const QString &name);
    Q_INVOKABLE bool prepareRecall(const QString &token);
    Q_INVOKABLE bool confirmRecall();
    Q_INVOKABLE void cancelRecall();

signals:
    void sourcesChanged();
    void changed();

private:
    struct Camera {
        QUrl endpoint;
        QString profile, username, password;
        bool inhibit = true;
        bool httpDigest = false;
    };
    enum class Motion { Idle, Jog, Preset };
    enum class Visca { Idle, PanTiltPosition, ZoomPosition, PanTiltJog, ZoomJog, Store, Recall, Cancel, PanTiltStop, ZoomStop };
    bool usingVisca() const;
    bool sendVisca(Visca operation, const QByteArray &payload);
    bool writeVisca(quint16 type, const QByteArray &payload);
    void receiveVisca();
    void finishVisca(bool ok);
    void stopVisca();
    void clearVisca();
    int sourceSlot() const;
    void reconcileSource();
    void resetProject();
    bool canMove() const;
    bool send(const QString &operation, const std::function<void(QXmlStreamWriter &)> &fields = {});
    void postOnvif(const QString &operation, const QByteArray &authorization = {});
    void consumeReply();
    void finishRequest(const QString &operation);
    bool decodeResponse(const QString &operation);
    static QVariantMap readPosition(QXmlStreamReader &xml);
    static QVariantList readPresets(QXmlStreamReader &xml);
    void finishMotion();
    void clearSelection();
    void setMessage(const QString &message);

    Studio &studio_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QByteArray response_, onvifPayload_;
    bool onvifAuthAttempted_ = false;
    QUdpSocket viscaSocket_;
    QByteArray viscaPayload_;
    Visca viscaOperation_ = Visca::Idle;
    quint32 viscaSequence_ = 0;
    int viscaMotionSocket_ = 0;
    bool viscaMotionIssued_ = false;
    bool viscaResetting_ = false;
    bool viscaReady_ = false;
    bool viscaRetriedStop_ = false;
    bool viscaStopFailed_ = false;
    bool viscaZoomJog_ = false;
    QTimer requestDeadline_, moveDeadline_, statusPoll_;
    QElapsedTimer motionElapsed_;
    QHash<QString, Camera> cameras_;
    QString selected_, pendingToken_, message_;
    QVariantMap position_;
    QVariantList presets_;
    Motion motion_ = Motion::Idle;
    bool stopPending_ = false;
    bool stopInFlight_ = false;
    bool resetPending_ = false;
    bool deviceIdle_ = false;
};
