#include "browser_renderer.h"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

BrowserRenderer::BrowserRenderer(QObject *parent) : QObject(parent)
{
    watchdog_.setSingleShot(true);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        fail(tr("The browser stopped returning frames."));
    });
}

BrowserRenderer::~BrowserRenderer()
{
    stop();
}

bool BrowserRenderer::available()
{
#if defined(Q_OS_LINUX)
    return !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()
        && (!QStandardPaths::findExecutable(QStringLiteral("chromium")).isEmpty()
            || !QStandardPaths::findExecutable(QStringLiteral("google-chrome")).isEmpty());
#else
    return false;
#endif
}

void BrowserRenderer::start(const QUrl &page)
{
    stop();
    QFile script(QStringLiteral(":/workers/browser/render.py"));
    if (!available() || !script.open(QIODevice::ReadOnly)) {
        emit failed(tr("Browser sources require Chromium and Python 3 on Linux."));
        return;
    }

    process_ = new QProcess(QCoreApplication::instance());
    QProcessEnvironment environment;
    const auto system = QProcessEnvironment::systemEnvironment();
    for (const auto &key : {QStringLiteral("PATH"), QStringLiteral("LANG"), QStringLiteral("LC_ALL"),
                            QStringLiteral("HOME"), QStringLiteral("XDG_RUNTIME_DIR")}) {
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
    watchdog_.start(12000);
    process_->start(QStandardPaths::findExecutable(QStringLiteral("python3")),
        {QStringLiteral("-c"), QString::fromUtf8(script.readAll()), page.isLocalFile() ? page.toLocalFile() : QString::fromUtf8(page.toEncoded())});
}

void BrowserRenderer::stop(bool wait)
{
    watchdog_.stop();
    data_.clear();
    if (!process_)
        return;
    auto *process = process_;
    process_ = nullptr;
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    if (!wait)
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->terminate();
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

void BrowserRenderer::fail(const QString &reason)
{
    stop();
    emit failed(reason);
}

void BrowserRenderer::readFrames()
{
    data_ += process_->readAllStandardOutput();
    constexpr auto limit = 8 * 1024 * 1024;
    const auto end = data_.lastIndexOf('\n');
    if (end < 0) {
        if (data_.size() > limit)
            fail(tr("The browser exceeded the frame size limit."));
        return;
    }
    const auto start = end == 0 ? 0 : data_.lastIndexOf('\n', end - 1) + 1;
    if (end - start > limit) {
        fail(tr("The browser exceeded the frame size limit."));
        return;
    }
    const auto image = QImage::fromData(QByteArray::fromBase64(data_.sliced(start, end - start)), "PNG");
    data_.remove(0, end + 1);
    if (image.size() != QSize(960, 540)) {
        fail(tr("The browser returned an invalid frame."));
        return;
    }
    watchdog_.start(6000);
    emit frameReady(image);
}
