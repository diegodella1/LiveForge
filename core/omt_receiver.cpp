#include "omt_receiver.h"
#include "workers/omt/frame.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QtEndian>
#include <gst/app/gstappsrc.h>
#include <algorithm>
#include <cstring>

namespace {
QString receiverPath()
{
    const auto name = QStringLiteral("liveforge-omt-receive");
    const auto sibling = QStandardPaths::findExecutable(name, {QCoreApplication::applicationDirPath()});
    return sibling.isEmpty() ? QStandardPaths::findExecutable(name) : sibling;
}
}

OmtReceiver::~OmtReceiver()
{
    stop();
}

bool OmtReceiver::available()
{
    return !receiverPath().isEmpty();
}

void OmtReceiver::start(const QUrl &address, GstElement *decoder)
{
    const auto executable = receiverPath();
    decoder_ = decoder;
    process_ = new QProcess(QCoreApplication::instance());
    const auto system = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment environment;
    for (const auto *key : {"PATH", "LD_LIBRARY_PATH", "LANG", "LC_ALL", "HOME", "OMT_STORAGE_PATH",
                            "DBUS_SYSTEM_BUS_ADDRESS", "SystemRoot", "WINDIR", "TEMP", "TMP", "USERPROFILE",
                            "LOCALAPPDATA", "APPDATA", "ProgramData"}) {
        if (system.contains(QString::fromLatin1(key)))
            environment.insert(QString::fromLatin1(key), system.value(QString::fromLatin1(key)));
    }
#if defined(Q_OS_LINUX)
    auto libraryPath = QFileInfo(executable).absolutePath();
    const auto additionalLibraries = system.value(QStringLiteral("LD_LIBRARY_PATH"));
    if (!additionalLibraries.isEmpty())
        libraryPath += QDir::listSeparator() + additionalLibraries;
    environment.insert(QStringLiteral("LD_LIBRARY_PATH"), libraryPath);
#endif
    process_->setProcessEnvironment(environment);
    connect(process_, &QProcess::readyReadStandardOutput, this, &OmtReceiver::readFrames);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(tr("The OMT receiver could not start. Check its runtime libraries."));
    });
    connect(process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        const auto detail = QString::fromUtf8(process_->readAllStandardError().trimmed().left(300));
        fail(detail.isEmpty() ? tr("The OMT receiver stopped.") : detail);
    });
    process_->start(executable, {QString::fromUtf8(address.toEncoded())});
    if (process_)
        process_->closeWriteChannel();
}

void OmtReceiver::stop()
{
    if (!process_)
        return;
    auto *process = process_;
    process_ = nullptr;
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    process->kill();
}

void OmtReceiver::fail(const QString &reason)
{
    stop();
    emit failed(reason);
}

void OmtReceiver::readFrames()
{
    bytes_ += process_->readAllStandardOutput();
    while (bytes_.size() >= OmtWire::headerSize) {
        const auto word = [this](int index) { return qFromLittleEndian<quint32>(bytes_.constData() + index * 4); };
        const auto size = word(2);
        if (word(0) != OmtWire::magic || size == 0 || size > OmtWire::maxPayload) {
            fail(tr("The OMT receiver returned an invalid frame header."));
            return;
        }
        const auto total = qsizetype(OmtWire::headerSize) + size;
        if (bytes_.size() < total)
            return;
        const auto *payload = bytes_.constData() + OmtWire::headerSize;
        const auto stamp = qFromLittleEndian<qint64>(bytes_.constData() + 32);
        const auto kind = word(1);
        const auto first = word(3);
        const auto second = word(4);
        const auto third = word(5);
        GstBuffer *buffer = nullptr;
        GstCaps *caps = nullptr;
        GstClockTime duration = GST_CLOCK_TIME_NONE;
        if (kind == OmtWire::video && first > 0 && first <= 8192 && first % 2 == 0
            && second > 0 && third >= first * 2 && size / third >= second
            && word(6) > 0 && word(6) <= 1000000 && word(7) > 0 && word(7) <= 1000000) {
            const std::array<int, 4> format{int(first), int(second), int(word(6)), int(word(7))};
            if (format != videoFormat_) {
                videoFormat_ = format;
                caps = gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "UYVY",
                    "width", G_TYPE_INT, format[0], "height", G_TYPE_INT, format[1],
                    "framerate", GST_TYPE_FRACTION, format[2], format[3], nullptr);
            }
            const auto rowSize = first * 2;
            buffer = gst_buffer_new_allocate(nullptr, rowSize * second, nullptr);
            GstMapInfo map{};
            if (buffer && gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
                for (quint32 row = 0; row < second; ++row)
                    std::memcpy(map.data + row * rowSize, payload + row * third, rowSize);
                gst_buffer_unmap(buffer, &map);
            } else if (buffer) {
                gst_buffer_unref(buffer);
                buffer = nullptr;
            }
            duration = gst_util_uint64_scale(GST_SECOND, quint64(format[3]), quint64(format[2]));
        } else if (kind == OmtWire::audio && first >= 8000 && first <= 384000
                   && second > 0 && second <= 32 && third > 0 && size / (second * 4) >= third) {
            const int channels = int(std::min(second, 2u));
            const std::array<int, 2> format{int(first), channels};
            if (format != audioFormat_) {
                audioFormat_ = format;
                caps = gst_caps_new_simple("audio/x-raw", "format", G_TYPE_STRING, "F32LE",
                    "layout", G_TYPE_STRING, "interleaved", "rate", G_TYPE_INT, format[0],
                    "channels", G_TYPE_INT, format[1], nullptr);
            }
            buffer = gst_buffer_new_allocate(nullptr, third * unsigned(channels) * 4, nullptr);
            GstMapInfo map{};
            if (buffer && gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
                for (quint32 sample = 0; sample < third; ++sample) {
                    for (int channel = 0; channel < channels; ++channel)
                        std::memcpy(map.data + (sample * unsigned(channels) + unsigned(channel)) * 4,
                                    payload + (unsigned(channel) * third + sample) * 4, 4);
                }
                gst_buffer_unmap(buffer, &map);
            } else if (buffer) {
                gst_buffer_unref(buffer);
                buffer = nullptr;
            }
            duration = gst_util_uint64_scale(third, GST_SECOND, first);
        }
        bytes_.remove(0, total);
        if (buffer) {
            GstClockTime now = gst_element_get_current_running_time(decoder_);
            if (!GST_CLOCK_TIME_IS_VALID(now))
                now = 0;
            const auto source = quint64(std::max<qint64>(stamp, 0));
            GstClockTime pts = now;
            if (GST_CLOCK_TIME_IS_VALID(clockOrigin_) && source >= sourceOrigin_
                && source - sourceOrigin_ < (GST_CLOCK_TIME_NONE - clockOrigin_) / 100) {
                pts = clockOrigin_ + (source - sourceOrigin_) * 100;
            }
            const auto drift = pts > now ? pts - now : now - pts;
            if (!GST_CLOCK_TIME_IS_VALID(clockOrigin_) || stamp <= 0 || drift > 2 * GST_SECOND) {
                clockOrigin_ = now;
                sourceOrigin_ = source;
                pts = now;
            }
            GST_BUFFER_PTS(buffer) = pts;
            GST_BUFFER_DURATION(buffer) = duration;
            auto *input = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(decoder_),
                kind == OmtWire::video ? "omt_video" : "omt_audio"));
            if (caps)
                gst_app_src_set_caps(input, caps);
            gst_app_src_push_buffer(input, buffer);
            gst_object_unref(input);
        }
        if (caps) {
            gst_caps_unref(caps);
            if (!buffer) {
                fail(tr("Could not allocate a frame for the new OMT format."));
                return;
            }
        }
    }
}
