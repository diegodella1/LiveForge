#include "audio_plugin.h"
#include "audio_processor.h"
#include "workers/audio/protocol.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace PluginAudio {
Transport::Transport(int socket) : socket_(socket) {}
Transport::~Transport() { close(socket_); }

void Transport::process(float *audio, size_t frames)
{
    if (!frames || frames > maxFrames)
        return;

    Block block;
    // Keep at most one block in flight. An overdue result belongs to a dry block
    // that has already played, so discard it before submitting current audio.
    if (waitingForReply_) {
        if (recv(socket_, &block, sizeof(block), MSG_DONTWAIT | MSG_TRUNC) <= 0)
            return;
        waitingForReply_ = false;
    }

    using namespace std::chrono;
    const auto deadline = steady_clock::now() + milliseconds(2);
    if (++sequence_ == 0)
        ++sequence_;
    block.sequence = sequence_;
    block.frames = frames;
    std::copy_n(audio, 2 * frames, block.stereo.data());
    const auto size = blockSize(frames);
    if (send(socket_, &block, size, MSG_DONTWAIT | MSG_NOSIGNAL) != ssize_t(size))
        return;
    waitingForReply_ = true;
    const auto left = duration_cast<nanoseconds>(deadline - steady_clock::now()).count();
    if (left <= 0)
        return;
    const timespec timeout{0, static_cast<long>(left)};
    pollfd descriptor{socket_, POLLIN, 0};
    if (ppoll(&descriptor, 1, &timeout, nullptr) <= 0 || !(descriptor.revents & POLLIN))
        return;
    const auto received = recv(socket_, &block, sizeof(block), MSG_DONTWAIT | MSG_TRUNC);
    if (received <= 0)
        return;
    waitingForReply_ = false;
    if (received == ssize_t(size) && block.sequence == sequence_ && block.frames == frames
        && steady_clock::now() < deadline
        && std::all_of(block.stereo.begin(), block.stereo.begin() + 2 * frames, [](float value) {
               return std::isfinite(value);
           }))
        std::copy_n(block.stereo.data(), 2 * frames, audio);
}

Host::Host(QObject *parent) : QObject(parent), status_(tr("Off"))
{
    process_.setStandardOutputFile(QProcess::nullDevice());
    process_.setStandardErrorFile(QProcess::nullDevice());
    startup_.setSingleShot(true);
    connect(&startup_, &QTimer::timeout, this, [this] {
        resetLink();
        process_.kill();
        setStatus(tr("Plugin timed out during startup. Audio bypassed."));
    });
    connect(&process_, &QProcess::started, this, &Host::closeWorkerSocket);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            resetLink();
            setStatus(tr("Plugin worker could not start. Audio bypassed."));
        }
    });
    connect(&process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        if (processor_) {
            resetLink();
            setStatus(tr("Plugin worker exited. Audio bypassed."));
        }
    });
}

Host::~Host() { stop(); }

QString Host::executable() const
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/liveforge-lv2");
}

bool Host::available() const { return QFileInfo(executable()).isExecutable(); }

void Host::start(const QUrl &bundle, const QString &uri, GstElement *processor)
{
    const QFileInfo path(bundle.toLocalFile());
    const QUrl identifier(uri, QUrl::StrictMode);
    if (!available() || !processor || !bundle.isLocalFile() || !path.isDir() || path.suffix() != "lv2"
        || !identifier.isValid() || identifier.isRelative() || uri.size() > 2048) {
        setStatus(tr("Choose a local .lv2 bundle and enter its exact plugin URI."));
        return;
    }

    stop();
    if (process_.state() != QProcess::NotRunning) {
        setStatus(tr("Previous plugin worker is still stopping. Audio bypassed."));
        return;
    }
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) {
        setStatus(tr("Could not open the plugin audio connection."));
        return;
    }
    if (sockets[1] <= STDERR_FILENO) {
        const int inherited = fcntl(sockets[1], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
        close(sockets[1]);
        if (inherited < 0) {
            close(sockets[0]);
            setStatus(tr("Could not set up the plugin worker socket."));
            return;
        }
        sockets[1] = inherited;
    }
    transport_ = std::make_shared<Transport>(sockets[0]);
    childSocket_ = sockets[1];
    processor_ = GST_ELEMENT(gst_object_ref(processor));
    notifier_ = std::make_unique<QSocketNotifier>(sockets[0], QSocketNotifier::Read, this);
    connect(notifier_.get(), &QSocketNotifier::activated, this, &Host::readReady);
    const auto parentPid = getpid();
    process_.setChildProcessModifier([socket = childSocket_, parentPid] {
        if (dup2(socket, STDIN_FILENO) < 0 || prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parentPid)
            _exit(126);
    });
    process_.setProgram(executable());
    process_.setArguments({path.absoluteFilePath() + '/', uri});
    setStatus(tr("Loading plugin…"));
    startup_.start(3000);
    process_.start(QIODevice::ReadOnly);
}

void Host::readReady()
{
    uint8_t message = 0;
    const auto size = recv(transport_->socket(), &message, sizeof(message), MSG_DONTWAIT | MSG_TRUNC);
    if (size == sizeof(message) && message == ready) {
        notifier_->setEnabled(false);
        startup_.stop();
        AudioProcessing::setPlugin(processor_, transport_);
        setStatus(tr("Plugin active"));
        return;
    }
    resetLink();
    process_.kill();
    setStatus(tr("Plugin could not load or is incompatible. Audio bypassed."));
}

void Host::closeWorkerSocket()
{
    if (childSocket_ >= 0) {
        close(childSocket_);
        childSocket_ = -1;
    }
}

void Host::resetLink()
{
    startup_.stop();
    if (notifier_) {
        notifier_->setEnabled(false);
        notifier_.release()->deleteLater();
    }
    if (processor_) {
        AudioProcessing::setPlugin(processor_, {});
        gst_object_unref(processor_);
        processor_ = nullptr;
    }
    transport_.reset();
    closeWorkerSocket();
}

void Host::stop()
{
    resetLink();
    if (process_.state() != QProcess::NotRunning) {
        process_.kill();
        process_.waitForFinished(100);
    }
    setStatus(tr("Off"));
}

void Host::setStatus(const QString &status)
{
    if (status != status_) {
        status_ = status;
        emit changed();
    }
}
}
