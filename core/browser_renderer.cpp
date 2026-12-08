#include "browser_renderer.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

void BrowserRenderer::input(const QVariantMap &event)
{
    if (process_ && process_->state() == QProcess::Running && event.value("type") != "graphicsData")
        process_->write(QJsonDocument(QJsonObject::fromVariantMap(event)).toJson(QJsonDocument::Compact) + '\n');
}

void BrowserRenderer::updateGraphicsData(const QByteArray &graphicsData)
{
    if (graphicsData_.isEmpty() || graphicsData == graphicsData_ || graphicsData.size() > graphicsDataLimit
        || !QJsonDocument::fromJson(graphicsData).isObject())
        return;
    graphicsData_ = graphicsData;
    if (process_ && process_->state() == QProcess::Running)
        process_->write("{\"type\":\"graphicsData\",\"data\":" + graphicsData_ + "}\n");
}

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <utility>

namespace {
constexpr auto retiredBrowserWorker = "liveforge_retired_browser_worker";

QString browserExecutable()
{
#if defined(Q_OS_WIN)
    for (const auto &root : {qEnvironmentVariable("ProgramFiles(x86)"), qEnvironmentVariable("ProgramFiles"),
                             qEnvironmentVariable("LOCALAPPDATA")}) {
        for (const auto &name : {QStringLiteral("Microsoft/Edge/Application/msedge.exe"),
                                 QStringLiteral("Google/Chrome/Application/chrome.exe")}) {
            const auto path = QDir(root).filePath(name);
            if (!root.isEmpty() && QFileInfo::exists(path))
                return path;
        }
    }
#endif
    for (const auto &name : {QStringLiteral("chromium"), QStringLiteral("google-chrome"),
                             QStringLiteral("msedge"), QStringLiteral("chrome")}) {
        const auto path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty())
            return path;
    }
    return {};
}

QString pythonExecutable()
{
#if defined(Q_OS_WIN)
    const auto bundled = QCoreApplication::applicationDirPath() + QStringLiteral("/python.exe");
    if (QFileInfo::exists(bundled))
        return bundled;
#endif
    for (const auto &name : {QStringLiteral("python3"), QStringLiteral("python")}) {
        const auto path = QStandardPaths::findExecutable(name);
        if (!path.isEmpty())
            return path;
    }
    return {};
}
}

BrowserRenderer::BrowserRenderer(QObject *parent) : QObject(parent)
{
    watchdog_.setSingleShot(true);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        fail(tr("The browser stopped returning frames."));
    });
    connect(&decoder_, &QFutureWatcher<QImage>::finished, this, [this] {
        const auto image = decoder_.result();
        decoding_ = false;
        if (decodingGeneration_ != generation_) {
            decodeLatestFrame();
            return;
        }
        if (image.size() != frameSize) {
            fail(tr("The browser returned an invalid frame."));
            return;
        }
        watchdog_.start(6000);
        decodeLatestFrame();
        emit frameReady(image);
    });
}

BrowserRenderer::~BrowserRenderer()
{
    stop();
}

bool BrowserRenderer::available()
{
    return !pythonExecutable().isEmpty() && !browserExecutable().isEmpty();
}

void BrowserRenderer::start(const QUrl &page, const QByteArray &graphicsData)
{
    stop();
    QFile script(QStringLiteral(":/workers/browser/render.py"));
    if (!available() || !script.open(QIODevice::ReadOnly)) {
        emit failed(tr("Browser sources require Edge or Chrome/Chromium and the Python browser runtime."));
        return;
    }

    process_ = new QProcess(QCoreApplication::instance());
    QProcessEnvironment environment;
    const auto system = QProcessEnvironment::systemEnvironment();
    for (const auto &key : {QStringLiteral("PATH"), QStringLiteral("LANG"), QStringLiteral("LC_ALL"),
                            QStringLiteral("HOME"), QStringLiteral("XDG_RUNTIME_DIR"),
                            QStringLiteral("SystemRoot"), QStringLiteral("WINDIR"),
                            QStringLiteral("TEMP"), QStringLiteral("TMP"), QStringLiteral("USERPROFILE"),
                            QStringLiteral("LOCALAPPDATA"), QStringLiteral("APPDATA")}) {
        if (system.contains(key))
            environment.insert(key, system.value(key));
    }
    process_->setProcessEnvironment(environment);
    connect(process_, &QProcess::readyReadStandardOutput, this, &BrowserRenderer::readFrames);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        fail(tr("The browser renderer could not start or stopped unexpectedly."));
    });
    connect(process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        const auto error = QString::fromUtf8(process_->readAllStandardError().trimmed().left(300));
        fail(error.isEmpty() ? tr("The browser renderer stopped.") : error);
    });
    watchdog_.start(30000);
    QStringList arguments{QStringLiteral("-X"), QStringLiteral("utf8"), QStringLiteral("-u"),
                          QStringLiteral("-c"), QString::fromUtf8(script.readAll()),
                          page.isLocalFile() ? page.toLocalFile() : QString::fromUtf8(page.toEncoded()), browserExecutable()};
    if (page.isLocalFile() && !graphicsData.isEmpty()) {
        graphicsData_ = graphicsData;
        arguments.append(QStringLiteral("--graphics-data"));
        auto *process = process_;
        connect(process, &QProcess::started, this, [this, process] { process->write(graphicsData_ + '\n'); });
    }
    process_->start(pythonExecutable(), arguments);
}

void BrowserRenderer::stop(bool wait)
{
    watchdog_.stop();
    graphicsData_.clear();
    data_.clear();
    pendingFrame_.clear();
    ++generation_;
    if (!process_)
        return;
    auto *process = process_;
    process_ = nullptr;
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    if (!wait) {
        process->setObjectName(QString::fromLatin1(retiredBrowserWorker));
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    }
#if defined(Q_OS_WIN)
    process->write("quit\n");
    process->closeWriteChannel();
#else
    process->terminate();
#endif
    if (wait) {
        if (!process->waitForFinished(2500)) {
            process->kill();
            process->waitForFinished(1000);
        }
        delete process;
        return;
    }
    QTimer::singleShot(2500, process, [process] { process->kill(); });
}

void BrowserRenderer::finishRetiredWorkers()
{
    const auto workers = QCoreApplication::instance()->findChildren<QProcess *>(
        QString::fromLatin1(retiredBrowserWorker), Qt::FindDirectChildrenOnly);
    QDeadlineTimer gracefulStop(2500);
    for (auto *worker : workers) {
        if (worker->state() != QProcess::NotRunning && !worker->waitForFinished(int(gracefulStop.remainingTime())))
            worker->kill();
    }
    QDeadlineTimer forcedStop(1000);
    for (auto *worker : workers) {
        if (worker->state() != QProcess::NotRunning)
            worker->waitForFinished(int(forcedStop.remainingTime()));
    }
}

void BrowserRenderer::fail(const QString &reason)
{
    stop();
    emit failed(reason);
}

void BrowserRenderer::readFrames()
{
    data_ += process_->readAllStandardOutput();
    constexpr auto limit = 8 * 1024 * 1024;
    qsizetype consumed = 0;
    qsizetype latestStart = 0;
    qsizetype latestLength = 0;
    QList<qint64> startedProcesses;
    // A delayed read may contain several complete frames. Only the newest frame needs a copy.
    for (auto end = data_.indexOf('\n'); end >= 0; end = data_.indexOf('\n', consumed)) {
        const auto length = end - consumed;
        if (length > limit) {
            fail(tr("The browser exceeded the frame size limit."));
            return;
        }
        if (length && data_.at(consumed) == '{') {
            const auto event = QJsonDocument::fromJson(QByteArray::fromRawData(data_.constData() + consumed, length)).object();
            if (event.value("event") == "browser-started")
                startedProcesses.append(event.value("pid").toInteger());
        } else if (length) {
            latestStart = consumed;
            latestLength = length;
        }
        consumed = end + 1;
    }
    if (data_.size() - consumed > limit) {
        fail(tr("The browser exceeded the frame size limit."));
        return;
    }
    if (!consumed)
        return;
    auto latest = data_.mid(latestStart, latestLength);
    data_.remove(0, consumed);
    const auto generation = generation_;
    for (const auto pid : startedProcesses) {
        emit started(pid);
        if (generation_ != generation)
            return;
    }
    if (latest.isEmpty())
        return;
    pendingFrame_ = std::move(latest);
    decodeLatestFrame();
}

void BrowserRenderer::decodeLatestFrame()
{
    // Keep one decode in flight and retain only the newest pending frame.
    if (decoding_ || pendingFrame_.isEmpty())
        return;
    decoding_ = true;
    decodingGeneration_ = generation_;
    decoder_.setFuture(QtConcurrent::run([encoded = std::exchange(pendingFrame_, {})] {
        return QImage::fromData(QByteArray::fromBase64(encoded), "PNG").convertToFormat(QImage::Format_ARGB32);
    }));
}
