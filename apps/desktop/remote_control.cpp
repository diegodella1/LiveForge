#include "remote_control.h"
#include "automation_script.h"
#include "core/studio.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr qsizetype maxHeader = 8192;
constexpr qsizetype maxBody = 4096;
constexpr qsizetype maxEventPeers = 8;
constexpr qint64 maxEventBacklog = 256 * 1024;
constexpr qsizetype maxMacroTriggers = 16;
constexpr int defaultTriggerDebounceMs = 250;
constexpr int triggerClockPollMs = 1000;
constexpr int triggerLatenessMs = 2000;

int macroTimeout(const QJsonObject &command)
{
    const int timeout = command.value("timeoutMs").toInt(-1);
    return timeout >= 100 && timeout <= 30000 ? timeout : -1;
}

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

RemoteControl::RemoteControl(Studio &studio) : studio_(studio),
    eventServer_(std::make_unique<QWebSocketServer>(QStringLiteral("LiveForge"), QWebSocketServer::NonSecureMode))
{
    connect(eventServer_.get(), &QWebSocketServer::newConnection, this, &RemoteControl::acceptEventConnections);
    eventTimer_.setSingleShot(true);
    eventTimer_.setInterval(50);
    connect(&eventTimer_, &QTimer::timeout, this, &RemoteControl::publishEventSnapshot);
    for (auto signal : {&Studio::selectionChanged, &Studio::videoTallyChanged, &Studio::statusChanged,
                        &Studio::builtInInputNamesChanged, &Studio::mediaInputsChanged, &Studio::sceneCatalogChanged,
                        &Studio::playlistChanged, &Studio::rundownChanged, &Studio::telestratorLiveChanged})
        connect(&studio_, signal, this, &RemoteControl::queueEventSnapshot);

    macroTimer_.setSingleShot(true);
    macroTimer_.setTimerType(Qt::PreciseTimer);
    connect(&macroTimer_, &QTimer::timeout, this, &RemoteControl::advanceMacro);
    macroTriggerTimer_.setSingleShot(true);
    macroTriggerTimer_.setTimerType(Qt::PreciseTimer);
    connect(&macroTriggerTimer_, &QTimer::timeout, this, &RemoteControl::pollMacroTriggerTimes);
    connect(&studio_, &Studio::projectOpening, this, [this] {
        if (macroActive() && !macroTriggerId_.isEmpty())
            finishMacro(QStringLiteral("cancelled"));
        clearMacroTriggers();
    });
    connect(&studio_, &Studio::programTakeCompleted, this, [this](bool transition) {
        const bool fromMacro = std::exchange(macroTransitionPending_, false);
        if (fromMacro || macroActive() || macroTriggers_.isEmpty())
            return;
        const auto source = sourceId(studio_.program());
        if (transition)
            runMacroTriggers(QStringLiteral("transitionCompleted"), source);
        runMacroTriggers(QStringLiteral("programChanged"), source);
    });
    connect(&studio_, &Studio::onAirClipEnded, this, [this](int slot) {
        if (!macroTriggers_.isEmpty())
            runMacroTriggers(QStringLiteral("clipEnd"), sourceId(slot));
    });
    connect(&studio_, &Studio::blackoutChanged, this, [this](bool enabled) {
        runMacroTriggers(QStringLiteral("blackoutChanged"), enabled);
    });

    // The worker needs the executable and its libraries, but does not need the
    // studio environment or access tokens. Qt retains the Windows system paths.
    QProcessEnvironment environment;
    environment.insert("LANG", "C");
    scriptWorker_.setProcessEnvironment(environment);
    scriptWorker_.setStandardErrorFile(QProcess::nullDevice());
    scriptTimer_.setSingleShot(true);
    scriptTimer_.setTimerType(Qt::PreciseTimer);
    connect(&scriptTimer_, &QTimer::timeout, this, [this] { finishMacro(QStringLiteral("timedOut")); });
    connect(&scriptWorker_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (macroState_ == "compiling" && (error == QProcess::FailedToStart || error == QProcess::WriteError))
            finishMacro(QStringLiteral("failed"));
    });
    connect(&scriptWorker_, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        const auto payload = scriptWorker_.readAllStandardOutput();
        if (macroState_ != "compiling")
            return;
        if (macroElapsed_.elapsed() >= std::min(macroTimeoutMs_, LiveForgeAutomation::workerTimeoutMs)) {
            finishMacro(QStringLiteral("timedOut"));
            return;
        }
        if (status != QProcess::NormalExit || exitCode != 0 || payload.size() > LiveForgeAutomation::workerMessageLimit) {
            finishMacro(QStringLiteral("failed"));
            return;
        }
        const auto plan = QJsonDocument::fromJson(payload);
        if (!plan.isArray() || !LiveForgeAutomation::validMacroSteps(plan.array())) {
            finishMacro(QStringLiteral("failed"));
            return;
        }
        scriptTimer_.stop();
        macroSteps_ = plan.array();
        if (macroSteps_.isEmpty()) {
            finishMacro(QStringLiteral("completed"));
            return;
        }
        macroState_ = QStringLiteral("running");
        queueEventSnapshot();
        macroTimer_.start(0);
    });
}

RemoteControl::~RemoteControl()
{
    closeEvents();
    scriptWorker_.disconnect(this);
    if (scriptWorker_.state() != QProcess::NotRunning)
        scriptWorker_.kill();
}

bool RemoteControl::running() const { return server_ && server_->isListening(); }
QString RemoteControl::token() const { return QString::fromLatin1(token_); }

void RemoteControl::setLocked(bool locked)
{
    if (locked_ == locked)
        return;
    locked_ = locked;
    if (locked_ && macroActive())
        finishMacro(QStringLiteral("cancelled"));
    queueEventSnapshot();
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
    if (macroActive())
        finishMacro(QStringLiteral("cancelled"));
    clearMacroTriggers();
    server_.reset();
    closeEvents();
    token_.clear();
    emit changed();
}

void RemoteControl::acceptConnections()
{
    while (auto *socket = server_->nextPendingConnection()) {
        connect(socket, &QTcpSocket::disconnected, this, [socket] { socket->deleteLater(); });
        if (server_->findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly).size() > 16) {
            socket->abort();
            continue;
        }
        socket->setReadBufferSize(maxHeader + maxBody + 1);
        auto *deadline = new QTimer(socket);
        deadline->setSingleShot(true);
        connect(deadline, &QTimer::timeout, socket, &QTcpSocket::abort);
        deadline->start(5000);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, deadline] { readRequest(*socket, *deadline); });
        if (socket->bytesAvailable())
            QMetaObject::invokeMethod(socket, "readyRead", Qt::QueuedConnection);
    }
}

void RemoteControl::readRequest(QTcpSocket &socket, QTimer &deadline)
{
    if (socket.state() != QAbstractSocket::ConnectedState)
        return;
    if (socket.property("responded").toBool())
        return;
    // Preserve the upgrade request in the socket for Qt's WebSocket parser.
    const auto request = socket.peek(maxHeader + maxBody + 1);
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
    if (path == "/v1/events") {
        if (first[0] != "GET" || first[2] != "HTTP/1.1" || length != 0
            || headers.value("upgrade").toLower() != "websocket" || headers.value("host").isEmpty()) {
            respond("400 Bad Request");
            return;
        }
        const QByteArray scheme = network_ ? "https://" : "http://";
        const auto origin = QUrl::fromEncoded(headers.value("origin"), QUrl::StrictMode);
        const auto expectedOrigin = QUrl::fromEncoded(scheme + headers.value("host"), QUrl::StrictMode);
        if (headers.contains("origin") && (!origin.isValid() || origin != expectedOrigin)) {
            respond("403 Forbidden");
            return;
        }
        if (eventPeers_.size() >= maxEventPeers) {
            respond("503 Service Unavailable");
            return;
        }
        deadline.stop();
        socket.disconnect(this);
        eventServer_->handleConnection(&socket);
        return;
    }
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
        } else if (action == "startScript") {
            ok = startScript(command);
        } else if (action == "armMacroTrigger") {
            ok = armMacroTrigger(command);
        } else if (action == "removeMacroTrigger") {
            ok = removeMacroTrigger(command);
        } else if (action == "cancelMacro") {
            ok = command.size() == 1 && macroActive();
            if (ok)
                finishMacro(QStringLiteral("cancelled"));
        } else {
            ok = performAction(command);
        }
        if (!ok) {
            respond("409 Conflict", "application/json", state());
            return;
        }
        respond(action == "startScript" ? "202 Accepted" : "200 OK", "application/json", state());
    } else {
        respond("404 Not Found");
    }
}

void RemoteControl::acceptEventConnections()
{
    while (auto *peer = eventServer_->nextPendingConnection()) {
        if (!running() || eventPeers_.size() >= maxEventPeers) {
            peer->close(QWebSocketProtocol::CloseCodePolicyViolated);
            peer->deleteLater();
            continue;
        }
        peer->setParent(this);
        peer->setMaxAllowedIncomingFrameSize(128);
        peer->setMaxAllowedIncomingMessageSize(128);
        eventPeers_.insert(peer, {});
        connect(peer, &QWebSocket::disconnected, this, [this, peer] {
            eventPeers_.remove(peer);
            peer->deleteLater();
        });
        connect(peer, &QWebSocket::binaryMessageReceived, this, [peer] {
            peer->close(QWebSocketProtocol::CloseCodePolicyViolated);
        });
        connect(peer, &QWebSocket::textMessageReceived, this, [this, peer](const QString &message) {
            auto last = eventPeers_.find(peer);
            if (last == eventPeers_.end() || !last->isEmpty() || !matchesToken("Bearer " + message.toLatin1(), token_)) {
                peer->close(QWebSocketProtocol::CloseCodePolicyViolated);
                return;
            }
            *last = state();
            peer->sendTextMessage(QString::fromUtf8("{\"version\":1,\"event\":\"state\",\"state\":" + *last + '}'));
        });
        QTimer::singleShot(5000, peer, [this, peer] {
            if (eventPeers_.contains(peer) && eventPeers_.value(peer).isEmpty())
                peer->close(QWebSocketProtocol::CloseCodePolicyViolated);
        });
    }
}

void RemoteControl::queueEventSnapshot()
{
    if (!eventPeers_.isEmpty() && !eventTimer_.isActive())
        eventTimer_.start();
}

void RemoteControl::publishEventSnapshot()
{
    const auto current = state();
    const auto message = QString::fromUtf8("{\"version\":1,\"event\":\"state\",\"state\":" + current + '}');
    for (auto *peer : eventPeers_.keys()) {
        auto last = eventPeers_.find(peer);
        if (last == eventPeers_.end() || last->isEmpty() || *last == current)
            continue;
        if (peer->bytesToWrite() > maxEventBacklog) {
            peer->abort();
            continue;
        }
        *last = current;
        peer->sendTextMessage(message);
    }
}

void RemoteControl::closeEvents()
{
    eventTimer_.stop();
    for (auto *peer : eventPeers_.keys()) {
        peer->disconnect(this);
        peer->close(QWebSocketProtocol::CloseCodeGoingAway);
        peer->deleteLater();
    }
    eventPeers_.clear();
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
        {"ndi", studio_.ndiOutputState()},
        {"playlistRunning", studio_.playlistRunning()}, {"scheduleArmed", studio_.rundownArmed()},
        {"scheduleHeld", studio_.rundownHeld()}, {"locked", locked_},
        {"macroState", macroState_}, {"macroStep", int(macroStep_)}, {"macroTriggerId", macroTriggerId_},
        {"macroTriggers", macroTriggerState()}}).toJson(QJsonDocument::Compact);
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

QString RemoteControl::sourceId(int slot) const
{
    for (const auto &value : inputs()) {
        const auto input = value.toObject();
        if (input.value("slot").toInt(-1) == slot)
            return input.value("id").toString();
    }
    return {};
}

bool RemoteControl::startMacro(const QJsonObject &command)
{
    const auto steps = command.value("steps").toArray();
    const int timeout = macroTimeout(command);
    if (command.size() != 3 || timeout < 0 || steps.isEmpty() || !LiveForgeAutomation::validMacroSteps(steps))
        return false;
    return beginMacro(steps, timeout);
}

bool RemoteControl::beginMacro(const QJsonArray &steps, int timeout, const QString &triggerId)
{
    if (locked_ || macroActive())
        return false;
    macroSteps_ = steps;
    macroTimeoutMs_ = timeout;
    macroStep_ = 0;
    macroTriggerId_ = triggerId;
    macroState_ = QStringLiteral("running");
    macroElapsed_.start();
    macroTimer_.start(0);
    queueEventSnapshot();
    return true;
}

bool RemoteControl::armMacroTrigger(const QJsonObject &command)
{
    const auto id = command.value("id").toString();
    const auto event = command.value("event").toObject();
    const auto kind = event.value("type").toString();
    const auto steps = command.value("steps").toArray();
    const int timeout = macroTimeout(command);
    const auto debounce = command.value("debounceMs");
    const int debounceMs = debounce.isUndefined() ? defaultTriggerDebounceMs : debounce.toInt(-1);
    static const QRegularExpression validId(QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9_-]{1,64}")));
    if (locked_ || !validId.match(id).hasMatch() || command.size() != (debounce.isUndefined() ? 5 : 6)
        || timeout < 0 || debounceMs < 100 || debounceMs > 60000
        || steps.isEmpty() || !LiveForgeAutomation::validMacroSteps(steps))
        return false;

    qint64 dueUtcMs = 0;
    if (kind == "time") {
        const auto utc = event.value("utc").toString();
        const auto due = QDateTime::fromString(utc, Qt::ISODateWithMs);
        if (event.size() != 2 || !utc.endsWith(u'Z') || !due.isValid() || due <= QDateTime::currentDateTimeUtc())
            return false;
        dueUtcMs = due.toMSecsSinceEpoch();
    } else if (kind == "blackoutChanged") {
        if (event.size() != 2 || !event.value("enabled").isBool())
            return false;
    } else if (kind == "clipEnd" || kind == "transitionCompleted" || kind == "programChanged") {
        if (event.size() != 1 && (event.size() != 2 || sourceSlot(event.value("id").toString()) < 0))
            return false;
    } else {
        return false;
    }

    auto existing = std::find_if(macroTriggers_.begin(), macroTriggers_.end(),
                                 [&id](const auto &trigger) { return trigger.id == id; });
    MacroTrigger trigger{id, event, steps, timeout, debounceMs, dueUtcMs, {}, 0, QStringLiteral("waiting")};
    if (existing != macroTriggers_.end()) {
        *existing = std::move(trigger);
    } else {
        if (macroTriggers_.size() == maxMacroTriggers)
            return false;
        macroTriggers_.append(std::move(trigger));
    }
    scheduleMacroTriggerTimes();
    queueEventSnapshot();
    return true;
}

bool RemoteControl::removeMacroTrigger(const QJsonObject &command)
{
    if (locked_ || command.size() != 2)
        return false;
    const auto id = command.value("id").toString();
    if (!macroTriggers_.removeIf([&id](const auto &trigger) { return trigger.id == id; }))
        return false;
    scheduleMacroTriggerTimes();
    queueEventSnapshot();
    return true;
}

void RemoteControl::clearMacroTriggers()
{
    if (macroTriggers_.isEmpty())
        return;
    macroTriggerTimer_.stop();
    macroTriggers_.clear();
    queueEventSnapshot();
}

QJsonArray RemoteControl::macroTriggerState() const
{
    QJsonArray result;
    for (const auto &trigger : macroTriggers_) {
        result.append(QJsonObject{{"id", trigger.id}, {"event", trigger.event}, {"armed", trigger.armed},
            {"debounceMs", trigger.debounceMs}, {"runCount", trigger.runCount}, {"result", trigger.result}});
    }
    return result;
}

void RemoteControl::runMacroTriggers(const QString &kind, const QJsonValue &value)
{
    // Synchronous changes caused by a macro cannot start further macros.
    if (macroActive())
        return;
    const auto field = kind == "blackoutChanged" ? QStringLiteral("enabled") : QStringLiteral("id");
    for (auto &trigger : macroTriggers_) {
        const auto expected = trigger.event.value(field);
        if (trigger.armed && trigger.event.value("type") == kind && (expected.isUndefined() || expected == value))
            runMacroTrigger(trigger);
    }
}

void RemoteControl::runMacroTrigger(MacroTrigger &trigger)
{
    if (trigger.lastRun.isValid() && !trigger.lastRun.hasExpired(trigger.debounceMs)) {
        trigger.result = QStringLiteral("debounced");
    } else if (beginMacro(trigger.steps, trigger.timeoutMs, trigger.id)) {
        trigger.lastRun.start();
        ++trigger.runCount;
        trigger.result = QStringLiteral("started");
    } else {
        trigger.result = locked_ ? QStringLiteral("locked") : QStringLiteral("busy");
    }
    queueEventSnapshot();
}

void RemoteControl::pollMacroTriggerTimes()
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for (auto &trigger : macroTriggers_) {
        if (!trigger.armed || !trigger.dueUtcMs || trigger.dueUtcMs > now)
            continue;
        // Consume once, including when a clock jump or another macro makes it late.
        trigger.armed = false;
        if (now - trigger.dueUtcMs > triggerLatenessMs) {
            trigger.result = QStringLiteral("expired");
            queueEventSnapshot();
        } else {
            runMacroTrigger(trigger);
        }
    }
    scheduleMacroTriggerTimes();
}

void RemoteControl::scheduleMacroTriggerTimes()
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    qint64 delay = triggerClockPollMs;
    bool pending = false;
    for (const auto &trigger : macroTriggers_) {
        if (trigger.armed && trigger.dueUtcMs) {
            delay = std::min(delay, trigger.dueUtcMs - now);
            pending = true;
        }
    }
    if (pending)
        macroTriggerTimer_.start(int(std::max<qint64>(0, delay)));
    else
        macroTriggerTimer_.stop();
}

bool RemoteControl::startScript(const QJsonObject &command)
{
    const auto script = command.value("script").toArray();
    const int timeout = macroTimeout(command);
    if (locked_ || macroActive() || scriptWorker_.state() != QProcess::NotRunning
        || command.size() != 3 || timeout < 0 || script.isEmpty())
        return false;

    const auto payload = QJsonDocument(QJsonObject{{"script", script}, {"program", sourceId(studio_.program())},
        {"blackedOut", studio_.blackedOut()}}).toJson(QJsonDocument::Compact);
    if (payload.size() > LiveForgeAutomation::workerMessageLimit)
        return false;

    macroStep_ = 0;
    macroTriggerId_.clear();
    macroState_ = QStringLiteral("compiling");
    macroTimeoutMs_ = timeout;
    macroElapsed_.start();
    scriptTimer_.start(std::min(timeout, LiveForgeAutomation::workerTimeoutMs));
    scriptWorker_.start(QCoreApplication::applicationFilePath(), {LiveForgeAutomation::workerArgument});
    if (scriptWorker_.write(payload) != payload.size())
        finishMacro(QStringLiteral("failed"));
    scriptWorker_.closeWriteChannel();
    queueEventSnapshot();
    return true;
}

bool RemoteControl::macroActive() const
{
    return macroState_ == "compiling" || !macroSteps_.isEmpty();
}

void RemoteControl::finishMacro(const QString &status)
{
    const bool compiling = macroState_ == "compiling";
    macroState_ = status;
    macroTimer_.stop();
    scriptTimer_.stop();
    macroSteps_ = {};
    if (compiling && scriptWorker_.state() != QProcess::NotRunning)
        scriptWorker_.kill();
    queueEventSnapshot();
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
        if (performed && action == "fade" && studio_.transitioning())
            macroTransitionPending_ = true;
        const bool tookTarget = !take || studio_.program() == target || (action == "fade" && studio_.transitioning());
        if (macroSteps_.isEmpty())
            return;
        if (!performed || !tookTarget) {
            finishMacro(QStringLiteral("failed"));
            return;
        }
    }
    ++macroStep_;
    queueEventSnapshot();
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
