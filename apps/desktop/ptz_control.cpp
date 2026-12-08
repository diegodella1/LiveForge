#include "ptz_control.h"
#include "core/studio.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr auto soapNamespace = "http://www.w3.org/2003/05/soap-envelope";
constexpr auto ptzNamespace = "http://www.onvif.org/ver20/ptz/wsdl";
constexpr auto typeNamespace = "http://www.onvif.org/ver10/schema";
constexpr auto securityNamespace = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd";
constexpr auto utilityNamespace = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd";
constexpr auto passwordDigestType = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest";
constexpr auto base64Type = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary";
constexpr qsizetype responseLimit = 128 * 1024;
constexpr int jogDeadlineMs = 1200;
constexpr int presetDeadlineMs = 20000;

bool element(const QXmlStreamReader &xml, const char *ns, const char *name)
{
    return xml.namespaceUri() == QLatin1String(ns) && xml.name() == QLatin1String(name);
}

void writeUsernameToken(QXmlStreamWriter &xml, const QString &user, const QString &password)
{
    const auto nonce = QUuid::createUuid().toRfc4122();
    const auto created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const auto digest = QCryptographicHash::hash(nonce + created.toUtf8() + password.toUtf8(), QCryptographicHash::Sha1);
    xml.writeStartElement("s:Header");
    xml.writeStartElement("wsse:Security");
    xml.writeNamespace(QLatin1String(securityNamespace), "wsse");
    xml.writeNamespace(QLatin1String(utilityNamespace), "wsu");
    xml.writeStartElement("wsse:UsernameToken");
    xml.writeTextElement("wsse:Username", user);
    xml.writeStartElement("wsse:Password");
    xml.writeAttribute("Type", QLatin1String(passwordDigestType));
    xml.writeCharacters(QString::fromLatin1(digest.toBase64()));
    xml.writeEndElement();
    xml.writeStartElement("wsse:Nonce");
    xml.writeAttribute("EncodingType", QLatin1String(base64Type));
    xml.writeCharacters(QString::fromLatin1(nonce.toBase64()));
    xml.writeEndElement();
    xml.writeTextElement("wsu:Created", created);
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndElement();
}
}

PtzControl::PtzControl(Studio &studio) : studio_(studio)
{
    network_.setProxy(QNetworkProxy::NoProxy);
    requestDeadline_.setSingleShot(true);
    connect(&requestDeadline_, &QTimer::timeout, this, [this] { if (reply_) reply_->abort(); });
    moveDeadline_.setSingleShot(true);
    connect(&moveDeadline_, &QTimer::timeout, this, &PtzControl::stop);
    statusPoll_.setSingleShot(true);
    statusPoll_.setInterval(500);
    connect(&statusPoll_, &QTimer::timeout, this, [this] {
        if (motion_ == Motion::Preset && !refreshPosition())
            statusPoll_.start();
    });
    for (auto signal : {&Studio::cameraInputsChanged, &Studio::mediaInputsChanged, &Studio::builtInInputNamesChanged}) {
        connect(&studio_, signal, this, [this] {
            emit sourcesChanged();
            reconcileSource();
        });
    }
    connect(&studio_, &Studio::videoTallyChanged, this, &PtzControl::reconcileSource);
    connect(&studio_, &Studio::projectOpening, this, &PtzControl::resetProject);
}

PtzControl::~PtzControl()
{
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
    }
}

QVariantList PtzControl::sources() const
{
    QVariantList result;
    const auto available = studio_.cameraInputs();
    const auto assignments = studio_.cameraAssignments();
    for (qsizetype index = 0; index < available.size(); ++index) {
        const int slot = available[index].toMap().value("slot").toInt();
        const auto device = assignments[index].toMap().value("videoId").toString();
        result.append(QVariantMap{{"slot", slot}, {"name", studio_.inputName(slot)},
            {"id", QStringLiteral("camera:%1:%2").arg(slot).arg(device)}});
    }
    for (const auto &entry : studio_.mediaInputs()) {
        const auto input = entry.toMap();
        if (!input.value("network").toBool() || input.value("audioOnly").toBool())
            continue;
        const auto path = input.value("path").toString().toUtf8();
        const auto identity = QCryptographicHash::hash(path, QCryptographicHash::Sha256).toHex();
        result.append(QVariantMap{{"slot", input.value("slot")}, {"name", input.value("name")},
            {"id", input.value("id").toString() + u':' + QString::fromLatin1(identity)}});
    }
    return result;
}

int PtzControl::sourceSlot() const
{
    for (const auto &source : sources()) {
        const auto value = source.toMap();
        if (value.value("id") == selected_)
            return value.value("slot").toInt();
    }
    return -1;
}

QVariantMap PtzControl::settings() const
{
    const auto &camera = cameras_.value(selected_);
    return {{"endpoint", camera.endpoint.toString()}, {"profile", camera.profile}, {"username", camera.username},
            {"hasPassword", !camera.password.isEmpty()}, {"inhibit", camera.inhibit}};
}

bool PtzControl::blocked() const
{
    const int slot = selected_.isEmpty() ? -1 : sourceSlot();
    return slot >= 0 && cameras_.value(selected_).inhibit
        && studio_.videoTally().value(QString::number(slot)).toMap().value("program").toBool();
}

void PtzControl::reconcileSource()
{
    if (selected_.isEmpty())
        return;
    if (sourceSlot() < 0 || blocked()) {
        pendingToken_.clear();
        if (moving())
            stop();
    }
    emit changed();
}

void PtzControl::resetProject()
{
    pendingToken_.clear();
    resetPending_ = true;
    if (moving()) {
        stop();
    } else if (reply_) {
        reply_->abort();
    } else {
        clearSelection();
    }
}

void PtzControl::clearSelection()
{
    if (resetPending_) {
        cameras_.clear();
        selected_.clear();
        resetPending_ = false;
    }
    position_.clear();
    presets_.clear();
    pendingToken_.clear();
    message_.clear();
    emit changed();
}

bool PtzControl::selectSource(const QString &id)
{
    if (busy() || moving() || resetPending_)
        return false;
    const auto entries = sources();
    if (std::none_of(entries.cbegin(), entries.cend(), [&id](const auto &source) { return source.toMap().value("id") == id; }))
        return false;
    if (selected_ != id) {
        selected_ = id;
        clearSelection();
    }
    return true;
}

bool PtzControl::configure(const QUrl &endpoint, const QString &profile, const QString &username,
                           const QString &password, bool inhibit)
{
    if (busy() || moving() || resetPending_ || sourceSlot() < 0)
        return false;
    if (!endpoint.isValid() || (endpoint.scheme() != "http" && endpoint.scheme() != "https")
        || endpoint.host().isEmpty() || endpoint.path().isEmpty() || !endpoint.userInfo().isEmpty()
        || endpoint.hasFragment() || endpoint.toEncoded().size() > 2048 || profile.trimmed().isEmpty()
        || profile.size() > 64 || username.size() > 128 || password.size() > 512) {
        setMessage(tr("Enter a PTZ service URL and a valid ONVIF profile token."));
        return false;
    }
    const auto previous = cameras_.value(selected_);
    const bool sameDevice = previous.endpoint == endpoint && previous.profile == profile && previous.username == username;
    const auto secret = username.isEmpty() ? QString{} : password.isEmpty() && sameDevice ? previous.password : password;
    cameras_.insert(selected_, {endpoint, profile, username, secret, inhibit});
    clearSelection();
    return true;
}

bool PtzControl::canMove() const
{
    return configured() && !busy() && !moving() && !blocked() && !resetPending_;
}

bool PtzControl::refreshPosition()
{
    return configured() && send(QStringLiteral("GetStatus"));
}

bool PtzControl::refreshPresets()
{
    return configured() && send(QStringLiteral("GetPresets"));
}

bool PtzControl::jog(double pan, double tilt, double zoom)
{
    const auto valid = [](double speed) { return std::isfinite(speed) && speed >= -1.0 && speed <= 1.0; };
    if (!canMove() || !valid(pan) || !valid(tilt) || !valid(zoom) || (pan == 0.0 && tilt == 0.0 && zoom == 0.0))
        return false;
    motion_ = Motion::Jog;
    const bool issued = send(QStringLiteral("ContinuousMove"), [=](QXmlStreamWriter &xml) {
        xml.writeStartElement("tptz:Velocity");
        if (pan != 0 || tilt != 0) {
            xml.writeEmptyElement("tt:PanTilt");
            xml.writeAttribute("x", QString::number(pan, 'f', 4));
            xml.writeAttribute("y", QString::number(tilt, 'f', 4));
        }
        if (zoom != 0) {
            xml.writeEmptyElement("tt:Zoom");
            xml.writeAttribute("x", QString::number(zoom, 'f', 4));
        }
        xml.writeEndElement();
        xml.writeTextElement("tptz:Timeout", "PT1S");
    });
    if (issued)
        moveDeadline_.start(jogDeadlineMs);
    else
        finishMotion();
    return issued;
}

void PtzControl::stop()
{
    if (!cameras_.contains(selected_))
        return;
    if (busy()) {
        if (!stopInFlight_)
            stopPending_ = true;
        return;
    }
    stopPending_ = false;
    moveDeadline_.stop();
    statusPoll_.stop();
    send(QStringLiteral("Stop"), [](QXmlStreamWriter &xml) {
        xml.writeTextElement("tptz:PanTilt", "true");
        xml.writeTextElement("tptz:Zoom", "true");
    });
}

bool PtzControl::storePreset(const QString &name)
{
    const auto label = name.trimmed();
    return configured() && !moving() && !label.isEmpty() && label.size() <= 64
        && send(QStringLiteral("SetPreset"), [&label](QXmlStreamWriter &xml) { xml.writeTextElement("tptz:PresetName", label); });
}

QString PtzControl::pendingPreset() const
{
    for (const auto &value : presets_) {
        const auto preset = value.toMap();
        if (preset.value("id") == pendingToken_)
            return preset.value("name").toString();
    }
    return {};
}

bool PtzControl::prepareRecall(const QString &token)
{
    if (!canMove() || token.isEmpty())
        return false;
    pendingToken_ = token;
    if (pendingPreset().isEmpty()) {
        pendingToken_.clear();
        return false;
    }
    emit changed();
    return true;
}

bool PtzControl::confirmRecall()
{
    const bool authorized = canMove() && !pendingPreset().isEmpty();
    const auto token = std::exchange(pendingToken_, {});
    if (!authorized) {
        emit changed();
        return false;
    }
    motion_ = Motion::Preset;
    motionElapsed_.start();
    const bool issued = send(QStringLiteral("GotoPreset"), [&token](QXmlStreamWriter &xml) {
        xml.writeTextElement("tptz:PresetToken", token);
    });
    if (issued)
        moveDeadline_.start(presetDeadlineMs);
    else
        finishMotion();
    return issued;
}

void PtzControl::cancelRecall()
{
    if (!pendingToken_.isEmpty()) {
        pendingToken_.clear();
        emit changed();
    }
}

bool PtzControl::send(const QString &operation, const std::function<void(QXmlStreamWriter &)> &fields)
{
    const auto camera = cameras_.constFind(selected_);
    if (reply_ || camera == cameras_.cend())
        return false;
    QByteArray payload;
    QXmlStreamWriter xml(&payload);
    xml.writeStartDocument();
    xml.writeStartElement("s:Envelope");
    xml.writeNamespace(QLatin1String(soapNamespace), "s");
    xml.writeNamespace(QLatin1String(ptzNamespace), "tptz");
    xml.writeNamespace(QLatin1String(typeNamespace), "tt");
    if (!camera->username.isEmpty())
        writeUsernameToken(xml, camera->username, camera->password);
    xml.writeStartElement("s:Body");
    xml.writeStartElement(QStringLiteral("tptz:") + operation);
    xml.writeTextElement("tptz:ProfileToken", camera->profile);
    if (fields)
        fields(xml);
    xml.writeEndDocument();

    response_.clear();
    QNetworkRequest request(camera->endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Content-Type", "application/soap+xml; charset=utf-8; action=\""
                         + QByteArray(ptzNamespace) + '/' + operation.toLatin1() + '"');
    stopInFlight_ = operation == "Stop";
    reply_ = network_.post(request, payload);
    reply_->setReadBufferSize(responseLimit + 1);
    connect(reply_, &QIODevice::readyRead, this, &PtzControl::consumeReply);
    connect(reply_, &QNetworkReply::finished, this, [this, operation] { finishRequest(operation); });
    requestDeadline_.start(2000);
    emit changed();
    return true;
}

void PtzControl::consumeReply()
{
    response_ += reply_->read(responseLimit + 1 - response_.size());
    if (response_.size() > responseLimit)
        reply_->abort();
}

void PtzControl::finishRequest(const QString &operation)
{
    requestDeadline_.stop();
    auto *reply = std::exchange(reply_, nullptr);
    stopInFlight_ = false;
    if (response_.size() <= responseLimit)
        response_ += reply->read(responseLimit + 1 - response_.size());
    const bool ok = reply->error() == QNetworkReply::NoError && response_.size() <= responseLimit && decodeResponse(operation);
    reply->deleteLater();
    if (!ok) {
        setMessage(operation == "Stop" ? tr("Camera stop could not be confirmed.")
                                        : tr("The ONVIF camera did not confirm %1.").arg(operation));
        if (operation == "ContinuousMove" || operation == "GotoPreset")
            stopPending_ = true;
    } else {
        message_.clear();
    }
    if (operation == "Stop" && ok)
        finishMotion();
    if (stopPending_) {
        stop();
        return;
    }
    if (resetPending_) {
        const auto stopFailure = operation == "Stop" && !ok ? message_ : QString{};
        finishMotion();
        clearSelection();
        if (!stopFailure.isEmpty())
            setMessage(stopFailure);
        return;
    }
    if (operation == "SetPreset" && ok) {
        refreshPresets();
    } else if (motion_ == Motion::Preset) {
        if (operation == "GetStatus" && ok && deviceIdle_ && motionElapsed_.hasExpired(jogDeadlineMs))
            finishMotion();
        else if (operation != "Stop")
            statusPoll_.start();
    }
    emit changed();
}

bool PtzControl::decodeResponse(const QString &operation)
{
    QXmlStreamReader xml(response_);
    if (response_.contains("<!DOCTYPE") || !xml.readNextStartElement() || !element(xml, soapNamespace, "Envelope"))
        return false;
    while (xml.readNextStartElement() && !element(xml, soapNamespace, "Body"))
        xml.skipCurrentElement();
    if (!xml.isStartElement() || !element(xml, soapNamespace, "Body") || !xml.readNextStartElement()
        || xml.namespaceUri() != QLatin1String(ptzNamespace) || xml.name() != operation + QStringLiteral("Response"))
        return false;
    const bool status = operation == "GetStatus";
    const bool getPresets = operation == "GetPresets";
    auto position = status ? readPosition(xml) : QVariantMap{};
    auto presets = getPresets ? readPresets(xml) : QVariantList{};
    if (!status && !getPresets)
        xml.skipCurrentElement();
    while (!xml.atEnd())
        xml.readNext();
    if (xml.hasError())
        return false;
    if (status) {
        const auto panTilt = position.value("panTiltState").toString();
        const auto zoom = position.value("zoomState").toString();
        deviceIdle_ = (panTilt == "IDLE" || zoom == "IDLE")
            && (panTilt.isEmpty() || panTilt == "IDLE") && (zoom.isEmpty() || zoom == "IDLE");
        position_ = std::move(position);
    } else if (getPresets) {
        presets_ = std::move(presets);
    }
    return true;
}

QVariantMap PtzControl::readPosition(QXmlStreamReader &xml)
{
    QVariantMap next;
    QString panTiltState, zoomState;
    while (xml.readNextStartElement()) {
        if (!element(xml, ptzNamespace, "PTZStatus")) {
            xml.skipCurrentElement();
            continue;
        }
        while (xml.readNextStartElement()) {
            if (element(xml, typeNamespace, "Position")) {
                while (xml.readNextStartElement()) {
                    const auto coordinate = [&](const QString &name, const char *axis) {
                        bool valid = false;
                        const auto value = xml.attributes().value(QLatin1String(axis)).toDouble(&valid);
                        if (valid && std::isfinite(value))
                            next.insert(name, value);
                    };
                    if (element(xml, typeNamespace, "PanTilt")) {
                        coordinate(QStringLiteral("pan"), "x");
                        coordinate(QStringLiteral("tilt"), "y");
                    } else if (element(xml, typeNamespace, "Zoom")) {
                        coordinate(QStringLiteral("zoom"), "x");
                    }
                    xml.skipCurrentElement();
                }
            } else if (element(xml, typeNamespace, "MoveStatus")) {
                while (xml.readNextStartElement()) {
                    if (element(xml, typeNamespace, "PanTilt"))
                        panTiltState = xml.readElementText();
                    else if (element(xml, typeNamespace, "Zoom"))
                        zoomState = xml.readElementText();
                    else
                        xml.skipCurrentElement();
                }
            } else {
                xml.skipCurrentElement();
            }
        }
    }
    if (!panTiltState.isEmpty())
        next.insert("panTiltState", panTiltState);
    if (!zoomState.isEmpty())
        next.insert("zoomState", zoomState);
    return next;
}

QVariantList PtzControl::readPresets(QXmlStreamReader &xml)
{
    QVariantList next;
    while (xml.readNextStartElement()) {
        if (!element(xml, ptzNamespace, "Preset")) {
            xml.skipCurrentElement();
            continue;
        }
        const auto token = xml.attributes().value("token").toString();
        QString name;
        while (xml.readNextStartElement()) {
            if (element(xml, typeNamespace, "Name"))
                name = xml.readElementText();
            else
                xml.skipCurrentElement();
        }
        if (!token.isEmpty() && token.size() <= 64 && next.size() < 128)
            next.append(QVariantMap{{"id", token}, {"name", name.isEmpty() ? token : name.left(128)}});
    }
    return next;
}

void PtzControl::finishMotion()
{
    moveDeadline_.stop();
    statusPoll_.stop();
    motion_ = Motion::Idle;
    emit changed();
}

void PtzControl::setMessage(const QString &message)
{
    message_ = message;
    emit changed();
}
