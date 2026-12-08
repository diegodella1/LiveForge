#include "ptz_control.h"
#include "core/studio.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <optional>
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
constexpr int viscaJogMs = 600;
constexpr int viscaStopReplyMs = 350;
constexpr int viscaPresetCount = 16;
constexpr quint16 viscaCommand = 0x0100;
constexpr quint16 viscaInquiry = 0x0110;
constexpr quint16 viscaReply = 0x0111;
constexpr quint16 viscaControl = 0x0200;
constexpr quint16 viscaControlReply = 0x0201;
const auto viscaPanTiltStop = QByteArray::fromHex("8101060101010303ff");
const auto viscaZoomStop = QByteArray::fromHex("8101040700ff");

QByteArray viscaBytes(std::initializer_list<char> bytes)
{
    return QByteArray(bytes.begin(), qsizetype(bytes.size()));
}

std::optional<int> viscaPosition(QByteArrayView digits, bool signedValue)
{
    int value = 0;
    for (auto digit : digits) {
        if (quint8(digit) > 0x0f)
            return std::nullopt;
        value = value * 16 + digit;
    }
    const int limit = 1 << (digits.size() * 4);
    return signedValue && value >= limit / 2 ? value - limit : value;
}

bool element(const QXmlStreamReader &xml, const char *ns, const char *name)
{
    return xml.namespaceUri() == QLatin1String(ns) && xml.name() == QLatin1String(name);
}

QByteArray httpDigestAuthorization(const QByteArray &header, const QUrl &endpoint,
                                   const QString &username, const QString &password)
{
    if (header.size() > 4096 || header.left(7).toLower() != "digest ")
        return {};
    static const QRegularExpression parameter(
        QStringLiteral(R"regex(\s*([A-Za-z][A-Za-z0-9_-]*)\s*=\s*(?:"((?:[^"\\\r\n]|\\["\\])*)"|([^,\s"\r\n]+))\s*(?:,|$))regex"));
    static const QRegularExpression escaped(QStringLiteral(R"regex(\\(["\\]))regex"));
    const auto challenge = QString::fromLatin1(header.mid(7)).trimmed();
    QHash<QString, QByteArray> fields;
    for (qsizetype offset = 0; offset < challenge.size();) {
        const auto match = parameter.match(challenge, offset, QRegularExpression::NormalMatch,
                                           QRegularExpression::AnchorAtOffsetMatchOption);
        const auto name = match.captured(1).toLower();
        if (!match.hasMatch() || fields.contains(name))
            return {};
        const auto value = match.capturedStart(2) >= 0 ? match.captured(2).replace(escaped, QStringLiteral("\\1"))
                                                       : match.captured(3);
        if (std::any_of(value.cbegin(), value.cend(), [](QChar ch) {
                return ch.unicode() < 32 || ch.unicode() == 127;
            }))
            return {};
        fields.insert(name, value.toLatin1());
        offset = match.capturedEnd();
    }
    const auto realm = fields.value("realm");
    const auto nonce = fields.value("nonce");
    const auto algorithm = fields.value("algorithm", "MD5").toUpper();
    const auto charset = fields.value("charset").toLower();
    if (realm.isEmpty() || nonce.isEmpty() || (algorithm != "MD5" && algorithm != "SHA-256")
        || (!charset.isEmpty() && charset != "utf-8") || fields.value("userhash").toLower() == "true")
        return {};
    const auto qop = fields.value("qop");
    bool hasAuth = false;
    for (const auto &option : qop.split(','))
        hasAuth |= option.trimmed().toLower() == "auth";
    if (fields.contains("qop") && !hasAuth)
        return {};
    const auto user = charset == "utf-8" ? username.toUtf8() : username.toLatin1();
    const auto secret = charset == "utf-8" ? password.toUtf8() : password.toLatin1();
    if (std::any_of(user.cbegin(), user.cend(), [](char byte) { return quint8(byte) < 32 || byte == 127; }))
        return {};
    const auto hash = [algorithm](const QByteArray &value) {
        return QCryptographicHash::hash(value, algorithm == "SHA-256" ? QCryptographicHash::Sha256
                                                                    : QCryptographicHash::Md5).toHex();
    };
    const auto quoted = [](QByteArray value) {
        return '"' + value.replace("\\", "\\\\").replace("\"", "\\\"") + '"';
    };
    QByteArray uri = endpoint.path(QUrl::FullyEncoded).toLatin1();
    if (endpoint.hasQuery())
        uri += '?' + endpoint.query(QUrl::FullyEncoded).toLatin1();
    const auto cnonce = QUuid::createUuid().toRfc4122().toHex();
    const auto ha1 = hash(user + ':' + realm + ':' + secret);
    const auto ha2 = hash("POST:" + uri);
    const auto digest = hash(hasAuth ? ha1 + ':' + nonce + ":00000001:" + cnonce + ":auth:" + ha2
                                     : ha1 + ':' + nonce + ':' + ha2);
    QByteArray result = "Digest username=" + quoted(user) + ", realm=" + quoted(realm) + ", nonce=" + quoted(nonce)
        + ", uri=" + quoted(uri) + ", algorithm=" + algorithm + ", response=" + quoted(digest);
    if (hasAuth)
        result += ", qop=auth, nc=00000001, cnonce=" + quoted(cnonce);
    if (fields.contains("opaque"))
        result += ", opaque=" + quoted(fields.value("opaque"));
    return result;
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
    connect(&requestDeadline_, &QTimer::timeout, this, [this] {
        if (reply_)
            reply_->abort();
        else if (viscaOperation_ != Visca::Idle)
            finishVisca(false);
    });
    connect(&viscaSocket_, &QUdpSocket::readyRead, this, &PtzControl::receiveVisca);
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
    if (usingVisca() && viscaMotionIssued_) {
        const auto sendStop = [this](const QByteArray &payload) {
            ++viscaSequence_;
            writeVisca(viscaCommand, payload);
        };
        if (motion_ == Motion::Preset && viscaMotionSocket_)
            sendStop(viscaBytes({char(0x81), char(0x20 | viscaMotionSocket_), char(0xff)}));
        sendStop(viscaPanTiltStop);
        sendStop(viscaZoomStop);
    }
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
            {"visca", usingVisca()}, {"address", camera.endpoint.host()}, {"port", usingVisca() ? camera.endpoint.port() : 52381},
            {"hasPassword", !camera.password.isEmpty()}, {"httpDigest", camera.httpDigest}, {"inhibit", camera.inhibit}};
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
    clearVisca();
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
        if (usingVisca())
            refreshPresets();
    }
    return true;
}

bool PtzControl::configure(const QUrl &endpoint, const QString &profile, const QString &username,
                           const QString &password, bool inhibit, bool httpDigest)
{
    if (busy() || moving() || resetPending_ || sourceSlot() < 0)
        return false;
    if (!endpoint.isValid() || (endpoint.scheme() != "http" && endpoint.scheme() != "https")
        || endpoint.host().isEmpty() || endpoint.path().isEmpty() || !endpoint.userInfo().isEmpty()
        || endpoint.hasFragment() || endpoint.toEncoded().size() > 2048 || profile.trimmed().isEmpty()
        || profile.size() > 64 || username.size() > 128 || password.size() > 512
        || (httpDigest && username.isEmpty())) {
        setMessage(tr("Enter a PTZ service URL and a valid ONVIF profile token."));
        return false;
    }
    const auto previous = cameras_.value(selected_);
    const bool sameDevice = previous.endpoint == endpoint && previous.profile == profile
        && previous.username == username && previous.httpDigest == httpDigest;
    const auto secret = username.isEmpty() ? QString{} : password.isEmpty() && sameDevice ? previous.password : password;
    cameras_.insert(selected_, {endpoint, profile, username, secret, inhibit, httpDigest});
    clearSelection();
    return true;
}

bool PtzControl::configureVisca(const QString &address, int port, bool inhibit)
{
    if (busy() || moving() || resetPending_ || sourceSlot() < 0)
        return false;
    const QHostAddress camera(address.trimmed());
    if (camera.protocol() != QAbstractSocket::IPv4Protocol || camera.isMulticast()
        || camera == QHostAddress::AnyIPv4 || camera == QHostAddress::Broadcast || port < 1 || port > 65535) {
        setMessage(tr("Enter the camera's unicast IPv4 address and UDP port."));
        return false;
    }
    QUrl endpoint;
    endpoint.setScheme(QStringLiteral("visca"));
    endpoint.setHost(camera.toString());
    endpoint.setPort(port);
    cameras_.insert(selected_, {endpoint, {}, {}, {}, inhibit});
    clearSelection();
    refreshPresets();
    return true;
}

bool PtzControl::usingVisca() const
{
    return cameras_.value(selected_).endpoint.scheme() == "visca";
}

bool PtzControl::canMove() const
{
    return configured() && !busy() && !moving() && !blocked() && !resetPending_;
}

bool PtzControl::refreshPosition()
{
    if (!configured())
        return false;
    if (usingVisca())
        return !moving() && sendVisca(Visca::PanTiltPosition, QByteArray::fromHex("81090612ff"));
    return send(QStringLiteral("GetStatus"));
}

bool PtzControl::refreshPresets()
{
    if (!configured())
        return false;
    if (!usingVisca())
        return send(QStringLiteral("GetPresets"));
    // VISCA exposes numbered slots, including slots that have never been stored.
    if (presets_.isEmpty())
        for (int number = 1; number <= viscaPresetCount; ++number)
            presets_.append(QVariantMap{{"id", QString::number(number)}, {"name", tr("Slot %1").arg(number)}});

    emit changed();
    return true;
}

bool PtzControl::jog(double pan, double tilt, double zoom)
{
    const auto valid = [](double speed) { return std::isfinite(speed) && speed >= -1.0 && speed <= 1.0; };
    if (!canMove() || !valid(pan) || !valid(tilt) || !valid(zoom) || (pan == 0.0 && tilt == 0.0 && zoom == 0.0))
        return false;
    if (usingVisca()) {
        if (zoom != 0 && (pan != 0 || tilt != 0))
            return false;
        viscaZoomJog_ = zoom != 0;
        motion_ = Motion::Jog;
        const auto speed = [](double axis) { return char(std::max(1, qRound(std::abs(axis) * 24))); };
        const bool issued = viscaZoomJog_
            ? sendVisca(Visca::ZoomJog, viscaBytes({char(0x81), 1, 4, 7,
                        char((zoom > 0 ? 0x20 : 0x30) | qRound(7 * std::abs(zoom))), char(0xff)}))
            : sendVisca(Visca::PanTiltJog, viscaBytes({char(0x81), 1, 6, 1, speed(pan), speed(tilt),
                        char(pan < 0 ? 1 : pan > 0 ? 2 : 3), char(tilt > 0 ? 1 : tilt < 0 ? 2 : 3), char(0xff)}));
        if (!issued)
            finishMotion();
        return issued;
    }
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
    if (usingVisca()) {
        stopVisca();
        return;
    }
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
    if (usingVisca()) {
        bool valid = false;
        const int slot = label.toInt(&valid);
        return configured() && !moving() && valid && slot >= 1 && slot <= viscaPresetCount
            && sendVisca(Visca::Store, viscaBytes({char(0x81), 1, 4, 0x3f, 1, char(slot - 1), char(0xff)}));
    }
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
    if (usingVisca()) {
        const bool issued = sendVisca(Visca::Recall,
            viscaBytes({char(0x81), 1, 4, 0x3f, 2, char(token.toInt() - 1), char(0xff)}));
        if (!issued)
            finishMotion();
        return issued;
    }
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

void PtzControl::clearVisca()
{
    stopPending_ = false;
    if (viscaOperation_ != Visca::Idle)
        requestDeadline_.stop();
    viscaOperation_ = Visca::Idle;
    viscaReady_ = false;
    viscaResetting_ = false;
    viscaSocket_.close();
    viscaSequence_ = 0;
}

bool PtzControl::writeVisca(quint16 type, const QByteArray &payload)
{
    const auto endpoint = cameras_.value(selected_).endpoint;
    QByteArray frame(8, '\0');
    qToBigEndian(type, frame.data());
    qToBigEndian(quint16(payload.size()), frame.data() + 2);
    qToBigEndian(viscaSequence_, frame.data() + 4);
    frame += payload;
    return viscaSocket_.writeDatagram(frame, QHostAddress(endpoint.host()), quint16(endpoint.port())) == frame.size();
}

bool PtzControl::sendVisca(Visca operation, const QByteArray &payload)
{
    if (busy())
        return false;
    viscaOperation_ = operation;
    viscaPayload_ = payload;
    if (!viscaReady_) {
        if (viscaSocket_.state() == QAbstractSocket::UnconnectedState && !viscaSocket_.bind(QHostAddress(QHostAddress::AnyIPv4), 0)) {
            viscaOperation_ = Visca::Idle;
            setMessage(tr("The VISCA camera connection could not be opened."));
            return false;
        }
        viscaResetting_ = true;
        viscaSequence_ = 0;
        if (writeVisca(viscaControl, QByteArray(1, '\x01'))) {
            requestDeadline_.start(800);
            emit changed();
            return true;
        }
        viscaResetting_ = false;
        viscaOperation_ = Visca::Idle;
        setMessage(tr("The VISCA camera connection could not be opened."));
        return false;
    }

    ++viscaSequence_;
    const bool inquiry = operation == Visca::PanTiltPosition || operation == Visca::ZoomPosition;
    if (!writeVisca(inquiry ? viscaInquiry : viscaCommand, payload)) {
        viscaOperation_ = Visca::Idle;
        setMessage(tr("The VISCA camera command could not be sent."));
        return false;
    }

    switch (operation) {
    case Visca::Recall:
        viscaMotionIssued_ = true;
        motionElapsed_.start();
        moveDeadline_.start(presetDeadlineMs);
        requestDeadline_.start(presetDeadlineMs);
        break;
    case Visca::PanTiltJog:
    case Visca::ZoomJog:
        viscaMotionIssued_ = true;
        moveDeadline_.start(viscaJogMs);
        requestDeadline_.start(viscaJogMs);
        break;
    case Visca::Cancel:
    case Visca::PanTiltStop:
    case Visca::ZoomStop:
        requestDeadline_.start(viscaStopReplyMs);
        break;
    default:
        requestDeadline_.start(1200);
        break;
    }
    emit changed();
    return true;
}

void PtzControl::receiveVisca()
{
    while (viscaSocket_.hasPendingDatagrams()) {
        const auto datagram = viscaSocket_.receiveDatagram(25);
        if (viscaOperation_ == Visca::Idle)
            continue;
        const auto endpoint = cameras_.value(selected_).endpoint;
        if (datagram.senderAddress() != QHostAddress(endpoint.host()) || datagram.senderPort() != endpoint.port())
            continue;
        const auto frame = datagram.data();
        if (frame.size() < 9 || frame.size() > 24 || qFromBigEndian<quint16>(frame.constData() + 2) != frame.size() - 8
            || qFromBigEndian<quint32>(frame.constData() + 4) != viscaSequence_)
            continue;
        const quint16 type = qFromBigEndian<quint16>(frame.constData());
        const QByteArrayView payload(frame.constData() + 8, frame.size() - 8);
        if (viscaResetting_) {
            if (type != viscaControlReply || payload != QByteArrayView("\x01", 1))
                continue;
            viscaResetting_ = false;
            viscaReady_ = true;
            requestDeadline_.stop();
            const auto operation = std::exchange(viscaOperation_, Visca::Idle);
            const auto request = viscaPayload_;
            if (!sendVisca(operation, request) && moving())
                finishMotion();
            continue;
        }
        if (type == viscaControl && payload == QByteArrayView("\x0f\x01", 2)) {
            // A socket or camera restart can invalidate the sequence. Stop retries use a new handshake.
            viscaReady_ = false;
            finishVisca(false);
            continue;
        }
        if (type != viscaReply || payload.size() < 3 || quint8(payload[0]) != 0x90 || quint8(payload.back()) != 0xff)
            continue;

        const int response = quint8(payload[1]);
        const int kind = response & 0xf0;
        if (kind == 0x40 && payload.size() == 3) {
            if (viscaOperation_ == Visca::Recall) {
                viscaMotionSocket_ = response & 0x0f;
                if (stopPending_)
                    stopVisca();
            }
            continue;
        }
        if (kind == 0x60 && payload.size() == 4) {
            const bool canceled = viscaOperation_ == Visca::Cancel && (response & 0x0f) == viscaMotionSocket_
                && quint8(payload[2]) == 0x04;
            finishVisca(canceled);
            continue;
        }
        if (viscaOperation_ == Visca::PanTiltPosition && response == 0x50
            && (payload.size() == 11 || payload.size() == 12)) {
            const auto pan = viscaPosition(payload.sliced(2, payload.size() - 7), true);
            const auto tilt = viscaPosition(payload.sliced(payload.size() - 5, 4), true);
            if (pan && tilt) {
                position_.insert("pan", *pan);
                position_.insert("tilt", *tilt);
                position_.remove("zoom");
                finishVisca(true);
            }
        } else if (viscaOperation_ == Visca::ZoomPosition && response == 0x50 && payload.size() == 7) {
            if (const auto zoom = viscaPosition(payload.sliced(2, 4), false)) {
                position_.insert("zoom", *zoom);
                finishVisca(true);
            }
        } else if (kind == 0x50 && payload.size() == 3 && (response & 0x0f)
                   && viscaOperation_ != Visca::PanTiltPosition && viscaOperation_ != Visca::ZoomPosition) {
            finishVisca(true);
        }
    }
}

void PtzControl::stopVisca()
{
    const bool stopping = viscaOperation_ == Visca::Cancel || viscaOperation_ == Visca::PanTiltStop
        || viscaOperation_ == Visca::ZoomStop;
    if (!moving() || stopping)
        return;
    if (viscaResetting_ && !viscaMotionIssued_) {
        clearVisca();
        finishMotion();
        if (resetPending_)
            clearSelection();
        return;
    }
    // Give the recall ACK time to identify its camera socket. A known socket can be canceled.
    if (viscaOperation_ == Visca::Recall && !viscaMotionSocket_ && !motionElapsed_.hasExpired(viscaStopReplyMs)) {
        stopPending_ = true;
        moveDeadline_.start(std::max(1, viscaStopReplyMs - int(motionElapsed_.elapsed())));
        return;
    }
    stopPending_ = false;
    moveDeadline_.stop();
    requestDeadline_.stop();
    viscaOperation_ = Visca::Idle;
    viscaRetriedStop_ = false;
    viscaStopFailed_ = motion_ == Motion::Preset && !viscaMotionSocket_;
    if (motion_ == Motion::Preset && viscaMotionSocket_) {
        if (sendVisca(Visca::Cancel, viscaBytes({char(0x81), char(0x20 | viscaMotionSocket_), char(0xff)})))
            return;
        viscaStopFailed_ = true;
    }
    const auto operation = motion_ == Motion::Jog && viscaZoomJog_ ? Visca::ZoomStop : Visca::PanTiltStop;
    if (!sendVisca(operation, operation == Visca::ZoomStop ? viscaZoomStop : viscaPanTiltStop)) {
        viscaOperation_ = operation;
        finishVisca(false);
    }
}

void PtzControl::finishVisca(bool ok)
{
    requestDeadline_.stop();
    const auto operation = std::exchange(viscaOperation_, Visca::Idle);
    const bool stopping = operation == Visca::Cancel || operation == Visca::PanTiltStop || operation == Visca::ZoomStop;
    const bool awaitingReset = std::exchange(viscaResetting_, false);
    if (stopping) {
        const auto previous = viscaPayload_;
        if (!ok && !std::exchange(viscaRetriedStop_, true) && sendVisca(operation, previous))
            return;
        viscaStopFailed_ |= !ok;
        viscaRetriedStop_ = false;
        const auto next = operation == Visca::Cancel ? Visca::PanTiltStop
            : (operation == Visca::PanTiltStop && motion_ == Motion::Preset ? Visca::ZoomStop : Visca::Idle);
        if (next != Visca::Idle) {
            if (sendVisca(next, next == Visca::ZoomStop ? viscaZoomStop : viscaPanTiltStop))
                return;
            viscaStopFailed_ = true;
        }
        if (!viscaStopFailed_)
            finishMotion();
        if (resetPending_) {
            finishMotion();
            clearSelection();
        }
        setMessage(viscaStopFailed_ ? tr("Camera stop could not be confirmed.") : QString{});
        return;
    }
    if (awaitingReset || !ok) {
        setMessage(tr("The VISCA camera did not confirm the request."));
        if (moving()) {
            if (viscaMotionIssued_)
                stopVisca();
            else
                finishMotion();
        }
    } else {
        message_.clear();
        if (operation == Visca::PanTiltPosition && sendVisca(Visca::ZoomPosition, QByteArray::fromHex("81090447ff")))
            return;
        if (operation == Visca::Recall) {
            stopPending_ = false;
            finishMotion();
        }
    }
    if (resetPending_)
        clearSelection();
    emit changed();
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
    if (!camera->httpDigest && !camera->username.isEmpty())
        writeUsernameToken(xml, camera->username, camera->password);
    xml.writeStartElement("s:Body");
    xml.writeStartElement(QStringLiteral("tptz:") + operation);
    xml.writeTextElement("tptz:ProfileToken", camera->profile);
    if (fields)
        fields(xml);
    xml.writeEndDocument();

    onvifPayload_ = std::move(payload);
    onvifAuthAttempted_ = false;
    postOnvif(operation);
    return true;
}

void PtzControl::postOnvif(const QString &operation, const QByteArray &authorization)
{
    response_.clear();
    QNetworkRequest request(cameras_.value(selected_).endpoint);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    if (!authorization.isEmpty())
        request.setRawHeader("Authorization", authorization);
    request.setRawHeader("Content-Type", "application/soap+xml; charset=utf-8; action=\""
                         + QByteArray(ptzNamespace) + '/' + operation.toLatin1() + '"');
    stopInFlight_ = operation == "Stop";
    reply_ = network_.post(request, onvifPayload_);
    reply_->setReadBufferSize(responseLimit + 1);
    connect(reply_, &QIODevice::readyRead, this, &PtzControl::consumeReply);
    connect(reply_, &QNetworkReply::finished, this, [this, operation] { finishRequest(operation); });
    requestDeadline_.start(2000);
    emit changed();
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
    const auto camera = cameras_.value(selected_);
    const bool movement = operation == "ContinuousMove" || operation == "GotoPreset";
    if (camera.httpDigest && !onvifAuthAttempted_ && (!resetPending_ || operation == "Stop")
        && (!movement || (!stopPending_ && !blocked()))
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
        for (const auto &[name, value] : reply->rawHeaderPairs()) {
            if (name.toLower() != "www-authenticate")
                continue;
            const auto authorization = httpDigestAuthorization(value, camera.endpoint, camera.username, camera.password);
            if (!authorization.isEmpty()) {
                reply->deleteLater();
                onvifAuthAttempted_ = true;
                postOnvif(operation, authorization);
                return;
            }
        }
    }
    onvifPayload_.clear();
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
    viscaMotionSocket_ = 0;
    viscaMotionIssued_ = false;
    emit changed();
}

void PtzControl::setMessage(const QString &message)
{
    message_ = message;
    emit changed();
}
