#include "screen_portal.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QUuid>
#include <utility>

namespace {
const auto service = QStringLiteral("org.freedesktop.portal.Desktop");
const auto desktop = QStringLiteral("/org/freedesktop/portal/desktop");
const auto screenCast = QStringLiteral("org.freedesktop.portal.ScreenCast");
const auto requestInterface = QStringLiteral("org.freedesktop.portal.Request");
const auto sessionInterface = QStringLiteral("org.freedesktop.portal.Session");

QString token()
{
    return QStringLiteral("lf_") + QUuid::createUuid().toString(QUuid::Id128);
}

void closePortalObject(const QString &path, const QString &interface)
{
    if (!path.isEmpty()) {
        auto call = QDBusMessage::createMethodCall(service, path, interface, "Close");
        QDBusConnection::sessionBus().asyncCall(call);
    }
}
}

ScreenPortal::ScreenPortal(QObject *parent) : QObject(parent)
{
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] {
        fail(tr("The desktop did not finish opening screen capture."));
    });
}

ScreenPortal::~ScreenPortal()
{
    close();
}

void ScreenPortal::start(bool cursor)
{
    if (step_ != Step::Idle)
        return;
    cursor_ = cursor;
    request(Step::Create, "CreateSession", {}, {{"session_handle_token", token()}});
}

void ScreenPortal::close()
{
    deadline_.stop();
    auto bus = QDBusConnection::sessionBus();
    const auto request = std::exchange(requestPath_, {});
    const auto session = std::exchange(sessionPath_, {});
    step_ = Step::Idle;
    remote_ = {};
    if (!request.isEmpty()) {
        bus.disconnect(service, request, requestInterface, "Response", this, SLOT(response(uint,QVariantMap)));
        closePortalObject(request, requestInterface);
    }
    if (!session.isEmpty()) {
        bus.disconnect(service, session, sessionInterface, "Closed", this, SLOT(closed()));
        closePortalObject(session, sessionInterface);
    }
}

void ScreenPortal::request(Step step, const QString &method, QVariantList arguments, QVariantMap options)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        fail(tr("Screen capture requires an active desktop session."));
        return;
    }
    auto sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    const auto handle = token();
    const auto path = desktop + "/request/" + sender + '/' + handle;
    options.insert("handle_token", handle);
    arguments.append(options);
    if (!bus.connect(service, path, requestInterface, "Response", this, SLOT(response(uint,QVariantMap)))) {
        fail(tr("Could not connect to the desktop screen capture portal."));
        return;
    }
    step_ = step;
    requestPath_ = path;
    deadline_.start(step == Step::Start ? 120000 : 15000);
    auto call = QDBusMessage::createMethodCall(service, desktop, screenCast, method);
    call.setArguments(arguments);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 15000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, path](auto *finished) {
        const QDBusPendingReply<QDBusObjectPath> reply(*finished);
        finished->deleteLater();
        if (requestPath_ == path && (reply.isError() || reply.value().path() != path))
            fail(tr("The desktop screen capture portal is unavailable."));
    });
}

void ScreenPortal::response(uint status, const QVariantMap &results)
{
    deadline_.stop();
    const auto path = std::exchange(requestPath_, {});
    QDBusConnection::sessionBus().disconnect(service, path, requestInterface, "Response",
                                             this, SLOT(response(uint,QVariantMap)));
    if (status != 0) {
        fail(status == 1 ? tr("Screen selection cancelled.") : tr("The desktop declined screen capture."));
        return;
    }
    if (step_ == Step::Create) {
        const auto handle = results.value("session_handle");
        sessionPath_ = handle.canConvert<QDBusObjectPath>() ? handle.value<QDBusObjectPath>().path()
                                                           : handle.toString();
        if (!sessionPath_.startsWith(desktop + "/session/")) {
            sessionPath_.clear();
            fail(tr("The desktop returned an invalid screen capture session."));
            return;
        }
        QDBusConnection::sessionBus().connect(service, sessionPath_, sessionInterface, "Closed",
                                              this, SLOT(closed()));
        request(Step::Select, "SelectSources", {QVariant::fromValue(QDBusObjectPath(sessionPath_))},
                {{"types", 3u}, {"multiple", false}, {"cursor_mode", cursor_ ? 2u : 1u}});
    } else if (step_ == Step::Select) {
        request(Step::Start, "Start", {QVariant::fromValue(QDBusObjectPath(sessionPath_)), QString{}});
    } else if (step_ == Step::Start) {
        openRemote(results);
    }
}

void ScreenPortal::openRemote(const QVariantMap &results)
{
    const auto streamValue = results.value("streams");
    if (streamValue.metaType() != QMetaType::fromType<QDBusArgument>()) {
        fail(tr("The desktop returned no screen capture stream."));
        return;
    }
    const auto streams = streamValue.value<QDBusArgument>();
    streams.beginArray();
    if (streams.atEnd()) {
        streams.endArray();
        fail(tr("The desktop returned no screen capture stream."));
        return;
    }
    uint node = 0;
    QVariantMap properties;
    streams.beginStructure();
    streams >> node >> properties;
    streams.endStructure();
    streams.endArray();
    const auto serial = properties.value("pipewire-serial").toString();
    const auto session = sessionPath_;
    step_ = Step::Open;
    deadline_.start(15000);
    auto call = QDBusMessage::createMethodCall(service, desktop, screenCast, "OpenPipeWireRemote");
    call << QVariant::fromValue(QDBusObjectPath(session)) << QVariantMap{};
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 15000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, session, node, serial](auto *finished) {
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply(*finished);
        finished->deleteLater();
        if (step_ != Step::Open || sessionPath_ != session)
            return;
        deadline_.stop();
        if (reply.isError() || !reply.value().isValid()) {
            fail(tr("The desktop did not provide a PipeWire connection."));
            return;
        }
        remote_ = reply.value();
        step_ = Step::Capturing;
        emit ready(remote_.fileDescriptor(), node, serial);
    });
}

void ScreenPortal::closed()
{
    fail(tr("The desktop ended screen sharing."));
}

void ScreenPortal::fail(const QString &reason)
{
    // Consumers stop their GStreamer pipeline before close() releases the descriptor.
    emit stopped(reason);
    close();
}
