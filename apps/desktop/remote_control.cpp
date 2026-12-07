#include "remote_control.h"
#include "core/studio.h"

#include <QFile>
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
constexpr qsizetype maxHeader = 8192;
constexpr qsizetype maxBody = 4096;

void reply(QTcpSocket &socket, const QByteArray &status, const QByteArray &type = "text/plain",
           const QByteArray &body = {})
{
    QByteArray response = "HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Type: " + type
        + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
          "Referrer-Policy: no-referrer\r\nPermissions-Policy: midi=(self)\r\n"
          "Content-Security-Policy: default-src 'none'; "
          "script-src 'self'; style-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'\r\n"
          "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
    socket.write(response);
    socket.disconnectFromHost();
}

void servePanelFile(QTcpSocket &socket, const QByteArray &path)
{
    const QString fileName = path == "/" ? QStringLiteral("index.html") : QString::fromLatin1(path.mid(1));
    QFile file(QStringLiteral(":/apps/desktop/remote/") + fileName);
    if (!file.open(QIODevice::ReadOnly)) {
        reply(socket, "404 Not Found");
        return;
    }
    const QByteArray type = path == "/" ? "text/html; charset=utf-8"
        : path == "/panel.js" ? "text/javascript; charset=utf-8" : "text/css; charset=utf-8";
    reply(socket, "200 OK", type, file.readAll());
}

bool matchesToken(const QByteArray &header, const QByteArray &token)
{
    const QByteArray expected = "Bearer " + token;
    if (header.size() != expected.size())
        return false;
    unsigned difference = 0;
    for (qsizetype index = 0; index < expected.size(); ++index)
        difference |= static_cast<unsigned char>(header[index] ^ expected[index]);
    return difference == 0;
}

QByteArray randomToken()
{
    QByteArray bytes;
    for (int index = 0; index < 8; ++index) {
        const quint32 value = QRandomGenerator::system()->generate();
        bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
    }
    return bytes.toHex();
}
}

RemoteControl::RemoteControl(Studio &studio) : studio_(studio)
{
    macroTimer_.setSingleShot(true);
    macroTimer_.setTimerType(Qt::PreciseTimer);
    connect(&macroTimer_, &QTimer::timeout, this, &RemoteControl::advanceMacro);
}
RemoteControl::~RemoteControl() = default;

bool RemoteControl::running() const { return server_ && server_->isListening(); }
QString RemoteControl::token() const { return QString::fromLatin1(token_); }

void RemoteControl::setLocked(bool locked)
{
    locked_ = locked;
    if (locked_ && !macroSteps_.isEmpty())
        finishMacro(QStringLiteral("cancelled"));
}

QStringList RemoteControl::addresses() const
{
    if (!running())
        return {};
    if (!network_)
        return {QStringLiteral("http://127.0.0.1:%1/").arg(server_->serverPort())};

    QStringList result;
    for (const auto &address : QNetworkInterface::allAddresses()) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback())
            result.append(QStringLiteral("https://%1:%2/").arg(address.toString()).arg(server_->serverPort()));
    }
    result.removeDuplicates();
    return result;
}

QString RemoteControl::start(int port, bool network, const QUrl &certificate, const QUrl &privateKey)
{
    if (running() || port < 1024 || port > 65535)
        return tr("Choose an unused port between 1024 and 65535.");
    std::unique_ptr<QTcpServer> listener;
    if (network) {
        if (!QSslSocket::supportsSsl() || !certificate.isLocalFile() || !privateKey.isLocalFile())
            return tr("LAN control requires TLS and a local certificate and private key.");
        const auto chain = QSslCertificate::fromPath(certificate.toLocalFile(), QSsl::Pem, QSslCertificate::PatternSyntax::FixedString);
        QFile keyFile(privateKey.toLocalFile());
        if (chain.isEmpty() || !keyFile.open(QIODevice::ReadOnly) || keyFile.size() > 65536)
            return tr("The certificate or key could not be opened.");
        const auto keyBytes = keyFile.readAll();
        auto key = QSslKey(keyBytes, QSsl::Rsa);
        if (key.isNull())
            key = QSslKey(keyBytes, QSsl::Ec);
        if (key.isNull())
            return tr("Choose a PEM RSA or EC private key.");
        auto configuration = QSslConfiguration::defaultConfiguration();
        configuration.setProtocol(QSsl::TlsV1_2OrLater);
        configuration.setLocalCertificateChain(chain);
        configuration.setPrivateKey(key);
        configuration.setPeerVerifyMode(QSslSocket::VerifyNone);
        auto sslServer = std::make_unique<QSslServer>();
        sslServer->setSslConfiguration(configuration);
        sslServer->setHandshakeTimeout(5000);
        listener = std::move(sslServer);
    } else {
        listener = std::make_unique<QTcpServer>();
    }
    listener->setMaxPendingConnections(16);
    if (!listener->listen(network ? QHostAddress::AnyIPv4 : QHostAddress::LocalHost, quint16(port)))
        return listener->errorString();
    token_ = randomToken();
    network_ = network;
    server_ = std::move(listener);
    connect(server_.get(), &QTcpServer::pendingConnectionAvailable, this, &RemoteControl::acceptConnections);
    emit changed();
    return {};
}

void RemoteControl::stop()
{
    if (!server_)
        return;
    if (!macroSteps_.isEmpty())
        finishMacro(QStringLiteral("cancelled"));
    server_.reset();
    token_.clear();
    emit changed();
}

void RemoteControl::acceptConnections()
{
    while (auto *socket = server_->nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        if (server_->findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly).size() > 16) {
            socket->abort();
            continue;
        }
        socket->setReadBufferSize(maxHeader + maxBody + 1);
        QTimer::singleShot(5000, socket, &QTcpSocket::abort);
        const auto read = [this, socket, request = QByteArray{}]() mutable {
            readRequest(*socket, request);
        };
        connect(socket, &QTcpSocket::readyRead, this, read);
        if (socket->bytesAvailable())
            QMetaObject::invokeMethod(socket, "readyRead", Qt::QueuedConnection);
    }
}

void RemoteControl::readRequest(QTcpSocket &socket, QByteArray &request)
{
    if (socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (socket.property("responded").toBool())
        return;
    request += socket.readAll();
    const auto end = request.indexOf("\r\n\r\n");
    const auto respond = [&](const QByteArray &status, const QByteArray &type = "text/plain",
                             const QByteArray &body = QByteArray{}) {
        socket.setProperty("responded", true);
        reply(socket, status, type, body);
    };
    if (request.size() > maxHeader + maxBody || end > maxHeader || (end < 0 && request.size() > maxHeader)) {
        respond("413 Content Too Large");
        return;
    }
    if (end < 0)
        return;

    const auto lines = request.left(end).split('\n');
    const auto first = lines.first().trimmed().split(' ');
    if (first.size() != 3 || (first[2] != "HTTP/1.1" && first[2] != "HTTP/1.0")) {
        respond("400 Bad Request");
        return;
    }
    QHash<QByteArray, QByteArray> headers;
    for (qsizetype index = 1; index < lines.size(); ++index) {
        const auto split = lines[index].indexOf(':');
        const auto name = lines[index].left(split).toLower();
        if (split < 1 || name.trimmed() != name || headers.contains(name)) {
            respond("400 Bad Request");
            return;
        }
        headers.insert(name, lines[index].mid(split + 1).trimmed());
    }
    bool lengthValid = false;
    const auto length = headers.value("content-length", "0").toInt(&lengthValid);
    if (!lengthValid || length < 0 || length > maxBody || headers.contains("transfer-encoding")) {
        respond("400 Bad Request");
        return;
    }

    if (request.size() < end + 4 + length)
        return;
    if (request.size() != end + 4 + length) {
        respond("400 Bad Request");
        return;
    }
    const auto &path = first[1];
    if (first[0] == "GET" && (path == "/" || path == "/panel.js" || path == "/panel.css")) {
        socket.setProperty("responded", true);
        servePanelFile(socket, path);
        return;
    }
    if (!matchesToken(headers.value("authorization"), token_)) {
        respond("401 Unauthorized");
        return;
    }
    if (first[0] == "GET" && path == "/v1/state") {
        respond("200 OK", "application/json", state());
    } else if (first[0] == "POST" && (path == "/v1/action" || path == "/v1/comments")) {
        if (headers.value("content-type").split(';').value(0).trimmed() != "application/json") {
            respond("415 Unsupported Media Type");
            return;
        }
        const auto body = request.mid(end + 4, length);
        if (path == "/v1/comments") {
            if (!locked_ && studio_.queuePublicComment(QJsonDocument::fromJson(body).object()))
                respond("202 Accepted");
            else
                respond("409 Conflict");
            return;
        }
        const auto command = QJsonDocument::fromJson(body).object();
        const auto action = command.value("action").toString();
        bool ok = false;
        if (action == "startMacro") {
            ok = startMacro(command);
        } else if (action == "cancelMacro") {
            ok = command.size() == 1 && !macroSteps_.isEmpty();
            if (ok)
                finishMacro(QStringLiteral("cancelled"));
        } else {
            ok = performAction(command);
        }
        if (!ok) {
            respond("409 Conflict", "application/json", state());
            return;
        }
        respond("200 OK", "application/json", state());
    } else {
        respond("404 Not Found");
    }
}

QJsonArray RemoteControl::inputs() const
{
    QJsonArray inputs;
    const auto append = [&inputs](int slot, const QString &name, const QString &id) {
        inputs.append(QJsonObject{{"slot", slot}, {"name", name}, {"id", id}});
    };
    const auto builtIn = studio_.builtInInputNames();
    for (int slot = 0; slot < builtIn.size(); ++slot)
        append(slot, builtIn[slot], QStringLiteral("builtin:%1").arg(slot));
    const auto scenes = studio_.sceneCatalog();
    for (const auto &source : scenes + studio_.mediaInputs()) {
        const auto entry = source.toMap();
        if (entry.value("isScene").toBool() || entry.value("available").toBool())
            append(entry.value("slot").toInt(), entry.value("name").toString(), entry.value("id").toString());
    }
    return inputs;
}

QByteArray RemoteControl::state() const
{
    return QJsonDocument(QJsonObject{{"version", 1}, {"inputs", inputs()},
        {"preview", studio_.preview()}, {"program", studio_.program()},
        {"videoTally", QJsonObject::fromVariantMap(studio_.videoTally())},
        {"previewName", studio_.inputName(studio_.preview())}, {"programName", studio_.inputName(studio_.program())},
        {"transitioning", studio_.transitioning()}, {"blackedOut", studio_.blackedOut()},
        {"telestratorLive", studio_.telestratorLive()},
        {"record", studio_.recordState()}, {"rtmp", studio_.streamState()}, {"srt", studio_.srtState()},
        {"playlistRunning", studio_.playlistRunning()}, {"scheduleArmed", studio_.rundownArmed()},
        {"scheduleHeld", studio_.rundownHeld()}, {"locked", locked_},
        {"macroState", macroState_}, {"macroStep", int(macroStep_)}}).toJson(QJsonDocument::Compact);
}

int RemoteControl::sourceSlot(const QString &id) const
{
    if (id.isEmpty())
        return -1;
    for (const auto &entry : inputs()) {
        const auto source = entry.toObject();
        if (source.value("id").toString() == id)
            return source.value("slot").toInt(-1);
    }
    return -1;
}

bool RemoteControl::startMacro(const QJsonObject &command)
{
    const auto steps = command.value("steps").toArray();
    const int timeout = command.value("timeoutMs").toInt(-1);
    if (locked_ || !macroSteps_.isEmpty() || command.size() != 3
        || steps.isEmpty() || steps.size() > 32 || timeout < 100 || timeout > 30000)
        return false;
    for (const auto &value : steps) {
        const auto step = value.toObject();
        const auto action = step.value("action").toString();
        const auto id = step.value("id").toString();
        const int delay = step.value("milliseconds").toInt(-1);
        const bool sourceAction = action == "preview" || action == "cut" || action == "fade" || action == "waitForProgram";
        const bool valid = step.size() == 2 && ((action == "pause" && delay >= 1 && delay <= 5000)
            || (sourceAction && !id.isEmpty() && id.size() <= 128)
            || (action == "blackout" && step.value("enabled").isBool()));
        if (!valid)
            return false;
    }
    macroSteps_ = steps;
    macroTimeoutMs_ = timeout;
    macroStep_ = 0;
    macroState_ = QStringLiteral("running");
    macroElapsed_.start();
    macroTimer_.start(0);
    return true;
}

void RemoteControl::finishMacro(const QString &status)
{
    macroTimer_.stop();
    macroSteps_ = {};
    macroState_ = status;
}

void RemoteControl::advanceMacro()
{
    if (macroSteps_.isEmpty())
        return;
    if (locked_) {
        finishMacro(QStringLiteral("cancelled"));
        return;
    }
    const auto remaining = macroTimeoutMs_ - macroElapsed_.elapsed();
    if (remaining <= 0) {
        finishMacro(QStringLiteral("timedOut"));
        return;
    }
    if (macroStep_ == macroSteps_.size()) {
        finishMacro(QStringLiteral("completed"));
        return;
    }
    const auto step = macroSteps_.at(macroStep_).toObject();
    const auto action = step.value("action").toString();
    int delay = 0;
    if (action == "pause") {
        delay = step.value("milliseconds").toInt();
    } else if (action == "waitForProgram") {
        const int slot = sourceSlot(step.value("id").toString());
        if (slot < 0 || studio_.transitioning() || slot != studio_.program()) {
            macroTimer_.start(int(std::min<qint64>(remaining, 25)));
            return;
        }
    } else {
        const bool take = action == "cut" || action == "fade";
        const int target = take ? sourceSlot(step.value("id").toString()) : -1;
        const bool allowed = !take || (target >= 0 && target == studio_.preview());
        const bool performed = allowed && performAction(step);
        const bool tookTarget = !take || studio_.program() == target || (action == "fade" && studio_.transitioning());
        if (macroSteps_.isEmpty())
            return;
        if (!performed || !tookTarget) {
            finishMacro(QStringLiteral("failed"));
            return;
        }
    }
    ++macroStep_;
    macroTimer_.start(int(std::min<qint64>(remaining, delay)));
}

bool RemoteControl::performAction(const QJsonObject &command)
{
    if (locked_)
        return false;
    const auto action = command.value("action").toString();
    if (action == "drawTelestrator")
        return drawTelestrator(command);
    if (action == "preview") {
        if (studio_.transitioning())
            return false;
        const int slot = sourceSlot(command.value("id").toString());
        if (slot < 0)
            return false;
        studio_.select(slot);
        return studio_.preview() == slot;
    }
    if (action == "cut" || action == "fade") {
        if (studio_.transitioning() || studio_.playlistRunning() || studio_.preview() == studio_.program())
            return false;
        studio_.take(action == "cut" ? 0 : studio_.fadeMilliseconds());
    } else if (action == "blackout" && command.value("enabled").isBool()) {
        if (studio_.blackedOut() != command.value("enabled").toBool())
            studio_.toggleBlackout();
    } else if (action == "nextClip" && studio_.playlistRunning() && studio_.nextPlaylistIndex() >= 0
               && studio_.nextPlaylistIndex() != studio_.playlistIndex()) {
        studio_.nextPlaylistClip();
    } else if (action == "scheduleHeld" && studio_.rundownArmed() && command.value("enabled").isBool()) {
        studio_.setRundownHeld(command.value("enabled").toBool());
    } else if (action == "clearTelestrator" && studio_.telestratorLive()) {
        studio_.clearTelestrator();
    } else {
        return false;
    }
    return true;
}

bool RemoteControl::drawTelestrator(const QJsonObject &command)
{
    const auto points = command.value("points").toArray();
    const auto thickness = command.value("thickness").toDouble();
    const auto eraseValue = command.value("erase");
    const bool erase = eraseValue.toBool();
    const auto colorName = command.value("color").toString();
    const QColor color = erase ? QColor(Qt::black) : QColor(colorName);
    if (!studio_.telestratorLive() || points.isEmpty() || points.size() > 64
        || !std::isfinite(thickness) || thickness < 2 || thickness > 80
        || (!eraseValue.isUndefined() && !eraseValue.isBool())
        || (!erase && (colorName.size() != 7 || !colorName.startsWith('#') || !color.isValid())))
        return false;

    QList<QPointF> stroke;
    stroke.reserve(points.size());
    for (const auto &value : points) {
        const auto pair = value.toArray();
        if (pair.size() != 2)
            return false;
        const auto x = pair.at(0).toDouble(-1);
        const auto y = pair.at(1).toDouble(-1);
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || x > 1 || y < 0 || y > 1)
            return false;
        stroke.append(QPointF(x, y));
    }
    if (stroke.size() == 1)
        studio_.drawTelestratorStroke(stroke.front(), stroke.front(), thickness, color, erase);
    for (qsizetype i = 1; i < stroke.size(); ++i)
        studio_.drawTelestratorStroke(stroke.at(i - 1), stroke.at(i), thickness, color, erase);
    return true;
}
