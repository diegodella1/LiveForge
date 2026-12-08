#include "production_checks.h"
#include "core/ndi_runtime.h"
#include "core/studio.h"
#include "remote_control.h"
#include "ptz_control.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QNetworkAccessManager>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QUrlQuery>
#include <QWebSocket>
#include <QXmlStreamReader>
#include <QtEndian>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace {
bool wait(const std::function<bool()> &ready, int ms) {
    QElapsedTimer timer; timer.start();
    do { QCoreApplication::processEvents(); if (ready()) return true; QThread::msleep(10); } while (timer.elapsed() < ms);
    return ready();
}
void hold(int ms) { wait([] { return false; }, ms); }

void configureProfileTiles(Studio &studio, int background, int inset, int leftPage, int rightPage)
{
    studio.configureScene(background, inset, 45, 100, 0, 100);
    studio.configureLayer(0, leftPage, 45, 0, 100, 100, true);
    studio.configureLayer(1, rightPage, 45, 100, 100, 100, true);
}

std::vector<float> render(const QVariantMap &changes, double hz, double left, double right, const QString &file,
                          int matrix = AudioProcessing::identityMatrix) {
    GError *error = nullptr;
    auto *pipeline = gst_parse_launch("appsrc name=source format=time caps=\"audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved\" ! lfaudioprocessor name=processor ! appsink name=sink sync=false", &error);
    if (!pipeline || error) { if (error) g_error_free(error); if (pipeline) gst_object_unref(pipeline); return {}; }
    auto *processor = gst_bin_get_by_name(GST_BIN(pipeline), "processor");
    auto values = AudioProcessing::defaults();
    for (auto i = changes.cbegin(); i != changes.cend(); ++i) values[i.key()] = i.value();
    AudioProcessing::configure(processor, values);
    AudioProcessing::setChannelMatrix(processor, matrix);
    auto *source = gst_bin_get_by_name(GST_BIN(pipeline), "source");
    auto *sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    constexpr int frames = 96000;
    auto *buffer = gst_buffer_new_allocate(nullptr, frames * 2 * sizeof(float), nullptr);
    GstMapInfo map; gst_buffer_map(buffer, &map, GST_MAP_WRITE);
    auto *data = reinterpret_cast<float *>(map.data);
    for (int i = 0; i < frames; ++i) {
        const double sine = std::sin(2 * 3.14159265358979323846 * hz * i / 48000);
        data[2*i] = float(left * sine); data[2*i+1] = float(right * sine);
    }
    gst_buffer_unmap(buffer, &map);
    GST_BUFFER_PTS(buffer) = 0; GST_BUFFER_DURATION(buffer) = 2 * GST_SECOND;
    gst_app_src_push_buffer(GST_APP_SRC(source), buffer);
    gst_app_src_end_of_stream(GST_APP_SRC(source));
    std::vector<float> result;
    if (auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 5 * GST_SECOND)) {
        auto *output = gst_sample_get_buffer(sample);
        if (gst_buffer_map(output, &map, GST_MAP_READ)) {
            const auto *start = reinterpret_cast<const float *>(map.data);
            result.assign(start, start + map.size / sizeof(float));
            QFile saved(file); if (saved.open(QIODevice::WriteOnly)) saved.write(reinterpret_cast<const char *>(map.data), qint64(map.size));
            gst_buffer_unmap(output, &map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(source); gst_object_unref(sink); gst_object_unref(processor); gst_object_unref(pipeline);
    return result;
}
double peak(const std::vector<float> &v, int channel) {
    double p = 0;
    for (size_t i = 48000; i < v.size(); i += 2) p = std::max(p, double(std::abs(v[i + channel])));
    return p;
}
}

bool verifyScreenCapture(Studio &studio, const QString &recording)
{
    const auto step = [&studio](bool success, const char *label) {
        qInfo().noquote() << (success ? "PASS" : "FAIL") << label << studio.notice();
        return success;
    };
    const int slot = studio.nextMediaSlot();
    if (slot < 0 || !QDir{}.mkpath(QFileInfo(recording).absolutePath()))
        return false;
    auto source = std::make_unique<Studio::MediaInput>();
    source->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    source->slot = slot;
    source->name = QStringLiteral("Screen capture fixture");
    source->screen = true;
    auto &input = *source;
    studio.mediaInputs_.push_back(std::move(source));
    if (!step(studio.setMediaInputLoaded(slot, true), "load screen input"))
        return false;

    const auto startCapture = [&](const QString &pattern) {
        const auto graph = QStringLiteral("videotestsrc is-live=true pattern=%1 ! capsfilter caps=video/x-raw,width=640,height=360,framerate=24/1")
                               .arg(pattern);
        if (!studio.openScreenDecoder(input, graph))
            return false;
        studio.startScreenDecoder(input);
        return wait([&] { return input.state == QStringLiteral("Sharing screen"); }, 5000);
    };
    QColor preview, program;
    QObject observer;
    QObject::connect(&studio, &Studio::monitorFrame, &observer, [&](bool live, const QImage &frame) {
        if (!frame.isNull())
            (live ? program : preview) = frame.pixelColor(frame.width() / 2, frame.height() / 2);
    });
    if (!step(startCapture(QStringLiteral("blue")), "capture fixed 24 fps source"))
        return false;
    studio.select(slot);
    if (!step(wait([&] { return preview.blue() > 200 && preview.green() < 55; }, 5000), "screen picture in Preview"))
        return false;
    studio.take(false);
    if (!step(wait([&] { return program.blue() > 200 && program.green() < 55; }, 5000), "screen picture in Program"))
        return false;
    studio.recordTo(QUrl::fromLocalFile(QFileInfo(recording).absoluteFilePath()));
    if (!step(wait([&] { return studio.recordState() == QStringLiteral("Recording"); }, 5000), "start Program recording"))
        return false;

    hold(400);
    const auto id = input.id;
    auto *denied = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_NOT_AUTHORIZED,
                                       "Screen capture permission was revoked");
    gst_element_post_message(input.decoder, gst_message_new_error(GST_OBJECT(input.decoder), denied, nullptr));
    g_error_free(denied);
    const bool stopped = wait([&] {
        return !input.decoder && input.state == QStringLiteral("Choose screen") && input.loadError.contains(QStringLiteral("revoked"))
            && program.isValid() && std::max({program.red(), program.green(), program.blue()}) < 24;
    }, 5000);
    if (stopped)
        hold(400);
    const bool recovered = stopped && startCapture(QStringLiteral("green")) && wait([&] {
        return program.green() > 200 && program.blue() < 55;
    }, 5000);
    const bool sameRecording = studio.recordState() == QStringLiteral("Recording") && studio.program() == slot && input.id == id;
    if (recovered)
        hold(400);
    studio.stopRecording();
    const bool finalized = wait([&] { return studio.recordState() == QStringLiteral("Idle"); }, 7000);
    const bool lost = step(stopped, "screen loss shows a placeholder and allows capture selection");
    const bool resumed = step(recovered && sameRecording, "restore the same screen input during Program recording");
    return step(finalized, "finalize the recording") && lost && resumed;
}

bool verifyClipIsoTransport(Studio &studio, const QString &media, const QString &recording)
{
    constexpr int clip = 2;
    const auto transport = [&] { return studio.inputTransports().value(QString::number(clip)).toMap(); };
    const auto position = [&] { return transport().value("positionMs").toLongLong(); };
    const auto playing = [&] { return transport().value("playing").toBool(); };
    const auto step = [&studio](bool success, const char *description) {
        qInfo().noquote() << (success ? "PASS" : "FAIL") << description << studio.notice();
        return success;
    };
    studio.loadClip(QUrl::fromLocalFile(QFileInfo(media).absoluteFilePath()));
    if (!step(wait([&] { return playing() && position() >= 200; }, 6000), "clip playback"))
        return false;
    studio.recordIsoTo(QUrl::fromLocalFile(QFileInfo(recording).absoluteFilePath()), clip, true);
    if (!step(wait([&] { return studio.isoState() == "Recording"; }, 6000), "ISO starts with source audio requested"))
        return false;
    hold(550);
    studio.playInput(clip, false);
    if (!step(wait([&] { return !playing(); }, 3000), "clip pauses while recording"))
        return false;
    const auto pausedPosition = position();
    hold(700);
    if (!step(std::abs(position() - pausedPosition) <= 100, "pause holds clip position"))
        return false;
    studio.playInput(clip, true);
    if (!step(wait([&] { return playing() && position() >= 2000; }, 3500), "clip resumes"))
        return false;
    if (!step(studio.seekInput(clip, 4000) && wait([&] { return position() >= 4550; }, 3500), "clip seeks during ISO"))
        return false;
    studio.stopInput(clip);
    if (!step(wait([&] { return transport().value("stopped").toBool() && position() <= 100; }, 3500), "stop rewinds clip"))
        return false;
    hold(500);
    studio.playInput(clip, true);
    if (!step(wait([&] { const auto ms = position(); return playing() && ms >= 400 && ms < 1600; }, 3500),
              "clip replays after stop"))
        return false;
    studio.playInput(clip, false);
    if (!step(wait([&] { return !playing(); }, 3000), "clip pauses before closing ISO"))
        return false;
    studio.stopIso(clip);
    if (!step(wait([&] { return studio.isoState() == "Idle"; }, 6000), "ISO finalizes while clip is paused"))
        return false;
    const QFileInfo file(recording);
    studio.recordIsoTo(QUrl::fromLocalFile(file.absoluteDir().filePath(file.completeBaseName() + "-paused.mkv")), clip, true);
    if (!step(wait([&] { return studio.isoState() == "Recording"; }, 6000), "ISO starts on a paused clip"))
        return false;
    hold(650);
    const auto resumePosition = position();
    studio.playInput(clip, true);
    if (!step(wait([&] { return playing() && position() >= resumePosition + 500; }, 3500), "paused ISO continues after resuming"))
        return false;
    hold(300);
    studio.stopIso(clip);
    return step(wait([&] { return studio.isoState() == "Idle"; }, 6000), "paused ISO finalizes");
}

bool verifyNdiTally(Studio &studio)
{
#if defined(LIVEFORGE_NDI_TALLY)
    QLibrary library;
    const auto *api = LiveForgeMedia::loadNdiRuntime(library);
    if (!api || !api->send_create || !api->send_destroy || !api->send_get_source_name
        || !api->send_send_video_v2 || !api->send_send_audio_v2 || !api->send_get_tally) {
        qWarning("NDI tally requires a separately installed NDI runtime with sender and receiver support.");
        return false;
    }
    if (!studio.ndiAvailable()) {
        qWarning("NDI tally requires the optional GStreamer NDI input plugin.");
        return false;
    }
    const auto name = QStringLiteral("LiveForge tally check %1").arg(QUuid::createUuid().toString(QUuid::Id128)).toUtf8();
    const NDIlib_send_create_t settings{name.constData(), nullptr, false, false};
    const auto sender = api->send_create(&settings);
    if (!sender) {
        qWarning("Could not create the synthetic NDI sender.");
        return false;
    }
    const auto destroy = qScopeGuard([&] { api->send_destroy(sender); });
    const auto *source = api->send_get_source_name(sender);
    if (!source || !source->p_ndi_name) {
        qWarning("The synthetic NDI sender did not report its name.");
        return false;
    }

    const QColor expected(36, 205, 77);
    QImage picture(320, 180, QImage::Format_RGB32);
    picture.fill(expected);
    NDIlib_video_frame_v2_t frame{};
    frame.xres = picture.width();
    frame.yres = picture.height();
    frame.FourCC = NDIlib_FourCC_type_BGRX;
    frame.frame_rate_N = 30;
    frame.frame_rate_D = 1;
    frame.frame_format_type = NDIlib_frame_format_type_progressive;
    frame.picture_aspect_ratio = 16.0f / 9.0f;
    frame.p_data = picture.bits();
    frame.line_stride_in_bytes = int(picture.bytesPerLine());
    constexpr int audioFrames = 48000 / 30;
    std::array<float, audioFrames * 2> silence{};
    NDIlib_audio_frame_v2_t audio{};
    audio.sample_rate = 48000;
    audio.no_channels = 2;
    audio.no_samples = audioFrames;
    audio.p_data = silence.data();
    audio.channel_stride_in_bytes = audioFrames * int(sizeof(float));
    QTimer frames;
    QObject::connect(&frames, &QTimer::timeout, &frames, [&] {
        api->send_send_video_v2(sender, &frame);
        api->send_send_audio_v2(sender, &audio);
    });
    frames.start(33);

    QUrl address;
    address.setScheme(QStringLiteral("ndi"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("name"), QString::fromLatin1(QUrl::toPercentEncoding(QString::fromUtf8(source->p_ndi_name))));
    address.setQuery(query);
    const int parked = studio.preview();
    const int originalProgram = studio.program();
    const int input = studio.addNetworkInput(address, true);
    if (input < 0) {
        qWarning().noquote() << "Could not open the synthetic NDI source." << studio.notice();
        return false;
    }
    const auto remove = qScopeGuard([&] {
        if (studio.program() == input) {
            studio.select(originalProgram);
            studio.take();
        }
        studio.select(parked);
        studio.removeMediaInput(input);
    });
    NDIlib_tally_t tally{};
    const auto waitTally = [&](bool program, bool preview) {
        if (wait([&] {
                api->send_get_tally(sender, &tally, 0);
                return tally.on_program == program && tally.on_preview == preview;
            }, 12000))
            return true;
        qWarning() << "NDI sender tally expected" << program << preview
                   << "but received" << tally.on_program << tally.on_preview;
        return false;
    };
    studio.select(input);
    const auto receiving = [&] {
        for (const auto &entry : studio.mediaInputs()) {
            const auto row = entry.toMap();
            if (row.value("slot").toInt() == input)
                return row.value("available").toBool();
        }
        return false;
    };
    if (!wait(receiving, 18000)) {
        qWarning().noquote() << "The synthetic NDI source did not deliver video." << studio.notice();
        return false;
    }
    if (!waitTally(false, true))
        return false;

    bool receivedProgram = false;
    QObject observer;
    QObject::connect(&studio, &Studio::monitorFrame, &observer, [&](bool program, const QImage &image) {
        if (program && !image.isNull()) {
            const auto pixel = image.pixelColor(image.rect().center());
            receivedProgram |= std::abs(pixel.red() - expected.red()) < 25 && std::abs(pixel.green() - expected.green()) < 25
                && std::abs(pixel.blue() - expected.blue()) < 25;
        }
    });
    studio.take();
    if (!waitTally(true, false) || !wait([&] { return receivedProgram; }, 5000)) {
        qWarning("The NDI source did not reach Program with the expected tally and picture.");
        return false;
    }
    studio.select(input);
    if (!waitTally(true, true))
        return false;
    studio.select(originalProgram);
    studio.take();
    if (!waitTally(false, true))
        return false;
    studio.select(parked);
    if (!waitTally(false, false))
        return false;
    qInfo("PASS real NDI sender received Preview, Program, both and off; Program showed the synthetic video.");
    return true;
#else
    Q_UNUSED(studio);
    qWarning("Configure with LIVEFORGE_NDI_SDK_INCLUDE_DIR to enable the NDI tally test.");
    return false;
#endif
}

bool verifyTitleDataFeed(Studio &studio)
{
    QByteArray body = R"({"headline":"<b>Scores</b>","detail":"Stand by"})";
    QByteArray response = "200 OK";
    bool stall = false;
    int requests = 0;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost))
        return false;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray{}]() mutable {
                request += socket->readAll();
                if (!request.contains("\r\n\r\n"))
                    return;
                ++requests;
                if (stall)
                    return;
                socket->write("HTTP/1.1 " + response + "\r\nConnection: close\r\nLocation: /unexpected\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });
    const auto channel = [&] { return studio.overlayChannels().first().toMap(); };
    const auto address = QStringLiteral("http://127.0.0.1:%1/title").arg(server.serverPort());
    const auto waitForTitle = [&](const QString &title) {
        return wait([&] { return channel().value("headline") == title && channel().value("dataStatus") == "Data ready"; }, 4500);
    };
    if (studio.linkOverlayDataFeed(0, 0, "file:///etc/passwd", false)
        || studio.linkOverlayDataFeed(0, 0, "http://reader:password@localhost/title", false)
        || !studio.linkOverlayDataFeed(0, 0, address, false) || !waitForTitle("<b>Scores</b>"))
        return false;
    studio.takeOverlayChannel(0);
    if (!wait([&] { return channel().value("liveName") == "<b>Scores</b>"; }, 3500))
        return false;
    studio.followOverlayDataOnAir(0, true);
    body = R"({"headline":"Live score","detail":"2–1"})";
    if (!waitForTitle("Live score") || !wait([&] { return channel().value("liveName") == "Live score"; }, 3500))
        return false;
    const auto failurePreservesTitle = [&] {
        return wait([&] { return channel().value("dataStatus") == "Data unavailable or invalid"; }, 6500)
            && channel().value("liveName") == "Live score" && channel().value("headline") == "Live score";
    };
    body = R"({"headline":5})";
    if (!failurePreservesTitle())
        return false;
    body = R"({"headline":"Reconnected"})";
    if (!waitForTitle("Reconnected"))
        return false;
    studio.followOverlayDataOnAir(0, false);
    body = QByteArray(65537, 'x');
    if (!wait([&] { return channel().value("dataStatus") == "Data unavailable or invalid"; }, 4500)
        || channel().value("headline") != "Reconnected")
        return false;
    body = R"({"headline":"Before timeout"})";
    if (!waitForTitle("Before timeout"))
        return false;
    stall = true;
    if (!wait([&] { return channel().value("dataStatus") == "Data unavailable or invalid"; }, 6500)
        || channel().value("headline") != "Before timeout")
        return false;
    stall = false;
    response = "302 Found";
    body = R"({"headline":"Unapproved destination"})";
    const int beforeRedirect = requests;
    if (!wait([&] { return requests > beforeRedirect; }, 4500))
        return false;
    hold(300);
    if (requests != beforeRedirect + 1 || channel().value("headline") != "Before timeout")
        return false;

    response = "200 OK";
    body = "headline,detail\n\"Final, confirmed\",Guest\n";
    if (!studio.linkOverlayDataFeed(0, 0, address, true) || !waitForTitle("Final, confirmed"))
        return false;
    const QTemporaryDir directory;
    if (!directory.isValid())
        return false;
    const auto file = QUrl::fromLocalFile(directory.filePath("test.lfproject"));
    studio.saveProject(file);
    studio.openProject(file);
    const int beforeResume = requests;
    hold(2500);
    if (!studio.hasProject() || requests != beforeResume || channel().value("dataFetching").toBool()
        || channel().value("dataUrl") != address || channel().value("headline") != "Final, confirmed")
        return false;
    body = "headline,detail\nUpdated,Guest\n";
    studio.startOverlayDataFeed(0);
    if (!waitForTitle("Updated"))
        return false;
    const QDir parent(directory.path());
    studio.exportPortableProject(QUrl::fromLocalFile(parent.absolutePath()), {});
    if (!wait([&] { return !parent.entryList({"LiveForge-Project-*"}, QDir::Dirs).isEmpty(); }, 5000))
        return false;
    const auto exported = parent.entryList({"LiveForge-Project-*"}, QDir::Dirs).first();
    QFile portable(parent.filePath(exported + "/project.lfproject"));
    if (!portable.open(QIODevice::ReadOnly) || portable.readAll().contains(address.toUtf8()))
        return false;
    studio.unlinkOverlayData(0);
    const int afterUnlink = requests;
    hold(2500);
    if (requests != afterUnlink || !channel().value("dataUrl").toString().isEmpty()
        || channel().value("headline") != "Updated")
        return false;
    qInfo("PASS HTTP title feed literal JSON and CSV, live update, last valid data, response limit, timeout, redirect, reconnect, paused project restore and portable export");

    const auto home = QStringLiteral("/game/teams/0/name~1short~0live");
    const auto score = QStringLiteral("/game/teams/0/score");
    body = R"({"game":{"teams":[{"name/short~live":"North","score":3}]}})";
    if (!studio.linkOverlayDataFeed(0, 0, address, false, home, score) || !waitForTitle("North")
        || channel().value("detail") != "3" || studio.linkOverlayDataFeed(0, 0, address, false, "/game/~2", {}))
        return false;
    body = R"({"game":{"teams":[{"score":4}]}})";
    if (!wait([&] { return channel().value("dataStatus") == "Data unavailable or invalid"; }, 4500)
        || channel().value("headline") != "North" || channel().value("detail") != "3")
        return false;
    studio.saveProject(file);
    studio.openProject(file);
    if (channel().value("dataHeadlineField") != home || channel().value("dataDetailField") != score
        || channel().value("dataFetching").toBool() || channel().value("headline") != "North")
        return false;
    body = R"({"game":{"teams":[{"name/short~live":"<b>South</b>","score":5}]}})";
    studio.startOverlayDataFeed(0);
    if (!waitForTitle("<b>South</b>") || channel().value("detail") != "5")
        return false;

    const auto csvPath = directory.filePath("score.csv");
    const auto csvUrl = QUrl::fromLocalFile(csvPath);
    const auto writeCsv = [&](const QByteArray &contents) {
        QFile csv(csvPath);
        return csv.open(QIODevice::WriteOnly) && csv.write(contents) == contents.size();
    };
    if (!writeCsv("score,venue,team\n5,Studio,\"South, United\"\n")
        || !studio.linkOverlayData(0, 0, csvUrl, "team", "score")
        || channel().value("headline") != "South, United" || channel().value("detail") != "5")
        return false;
    studio.saveProject(file);
    studio.openProject(file);
    if (channel().value("dataHeadlineField") != "team" || channel().value("dataDetailField") != "score"
        || !writeCsv("score,team,team\n6,North,East\n")
        || !wait([&] { return channel().value("dataStatus") == "Data unavailable or invalid"; }, 2500)
        || channel().value("headline") != "South, United" || channel().value("detail") != "5")
        return false;
    if (!writeCsv("team,score\nEast,6\n") || !waitForTitle("East") || channel().value("detail") != "6"
        || !studio.linkOverlayData(0, 0, csvUrl, "team", {}) || !channel().value("detail").toString().isEmpty())
        return false;
    qInfo("PASS title field mapping for nested JSON, escaped keys, numbers, quoted CSV, last valid titles and project restore");
    return true;
}

static bool verifyOnvifPtz(Studio &studio)
{
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost))
        return false;
    struct Request {
        QString action;
        QString profile;
        QString username;
        QString created;
        QByteArray nonce;
        QByteArray digest;
        QString token;
        QString presetName;
        QString timeout;
        double pan = 0;
        double tilt = 0;
        double zoom = 0;
    };
    QList<Request> commands;
    QByteArray challenge;
    QByteArray challengeAlgorithm;
    int challenges = 0;
    int acceptedDigests = 0;
    bool badDigest = false;
    const QByteArray digestUser("camera user");
    const QByteArray digestPassword("camera fixture password");
    const QByteArray digestRealm("LiveForge test, PTZ");
    const QByteArray digestNonce("b245c1f0c943866d001337a6");
    const QByteArray digestUri("/ptz?profile=x%20y");
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray{}]() mutable {
            request += socket->readAll();
            const auto headerEnd = request.indexOf("\r\n\r\n");
            if (headerEnd < 0)
                return;
            int length = 0;
            QByteArray authorization;
            for (const auto &line : request.first(headerEnd).split('\n')) {
                if (line.toLower().startsWith("content-length:"))
                    length = line.mid(15).trimmed().toInt();
                if (line.toLower().startsWith("authorization:"))
                    authorization = line.mid(14).trimmed();
            }
            if (length <= 0 || request.size() < headerEnd + 4 + length)
                return;
            if (!challenge.isEmpty()) {
                badDigest |= request.mid(headerEnd + 4, length).contains("UsernameToken");
                if (authorization.isEmpty()) {
                    ++challenges;
                    socket->write("HTTP/1.1 401 Unauthorized\r\nConnection: close\r\nContent-Length: 0\r\n"
                                  "WWW-Authenticate: " + challenge + "\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                const auto hash = [&](const QByteArray &bytes) {
                    return QCryptographicHash::hash(bytes, challengeAlgorithm == "SHA-256"
                        ? QCryptographicHash::Sha256 : QCryptographicHash::Md5).toHex();
                };
                const auto field = [&](const QByteArray &key) {
                    const auto start = authorization.indexOf(key + "=\"");
                    return start < 0 ? QByteArray{} : authorization.mid(start + key.size() + 2).split('"').front();
                };
                const auto cnonce = field("cnonce");
                const auto ha1 = hash(digestUser + ':' + digestRealm + ':' + digestPassword);
                const auto ha2 = hash("POST:" + digestUri);
                const auto expected = hash(ha1 + ':' + digestNonce + ":00000001:" + cnonce + ":auth:" + ha2);
                if (authorization.startsWith("Digest ") && !challengeAlgorithm.isEmpty() && cnonce.size() == 32
                    && field("username") == digestUser && field("realm") == digestRealm && field("nonce") == digestNonce
                    && field("uri") == digestUri && field("response") == expected
                    && authorization.contains("qop=auth, nc=00000001")) {
                    ++acceptedDigests;
                } else {
                    badDigest = true;
                    socket->write("HTTP/1.1 403 Forbidden\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
            }
            Request command;
            QXmlStreamReader xml(request.mid(headerEnd + 4, length));
            while (!xml.atEnd()) {
                xml.readNext();
                if (!xml.isStartElement())
                    continue;
                const auto name = xml.name();
                if (name == u"Username") command.username = xml.readElementText();
                else if (name == u"Created") command.created = xml.readElementText();
                else if (name == u"Nonce") command.nonce = QByteArray::fromBase64(xml.readElementText().toLatin1());
                else if (name == u"Password") command.digest = QByteArray::fromBase64(xml.readElementText().toLatin1());
                else if (name == u"ProfileToken") command.profile = xml.readElementText();
                else if (name == u"PresetToken") command.token = xml.readElementText();
                else if (name == u"PresetName") command.presetName = xml.readElementText();
                else if (name == u"Timeout") command.timeout = xml.readElementText();
                else if (name == u"PanTilt" && xml.attributes().hasAttribute("x")) {
                    command.pan = xml.attributes().value("x").toDouble();
                    command.tilt = xml.attributes().value("y").toDouble();
                } else if (name == u"Zoom" && xml.attributes().hasAttribute("x")) {
                    command.zoom = xml.attributes().value("x").toDouble();
                } else if (command.action.isEmpty() && xml.namespaceUri() == u"http://www.onvif.org/ver20/ptz/wsdl") {
                    command.action = name.toString();
                }
            }
            commands.append(command);
            QByteArray fields;
            if (command.action == "GetPresets")
                fields = "<p:Preset token=\"wide&amp;top\"><t:Name>Wide shot</t:Name></p:Preset>";
            else if (command.action == "GetStatus")
                fields = "<p:PTZStatus><t:Position><t:PanTilt x=\"0.5\" y=\"-0.2\"/><t:Zoom x=\"0.3\"/>"
                         "</t:Position><t:MoveStatus><t:PanTilt>IDLE</t:PanTilt><t:Zoom>IDLE</t:Zoom></t:MoveStatus></p:PTZStatus>";
            else if (command.action == "SetPreset")
                fields = "<p:PresetToken>new-profile-preset</p:PresetToken>";
            const auto response = command.action.toLatin1() + "Response";
            const QByteArray body = "<s:Envelope xmlns:s=\"http://www.w3.org/2003/05/soap-envelope\" "
                "xmlns:p=\"http://www.onvif.org/ver20/ptz/wsdl\" xmlns:t=\"http://www.onvif.org/ver10/schema\">"
                "<s:Body><p:" + response + '>' + fields + "</p:" + response + "></s:Body></s:Envelope>";
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/soap+xml\r\nConnection: close\r\n"
                          "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });

    PtzControl control(studio);
    const auto source = control.sources().value(0).toMap();
    const auto id = source.value("id").toString();
    const int slot = source.value("slot").toInt();
    const QUrl endpoint(QStringLiteral("http://127.0.0.1:%1/ptz").arg(server.serverPort()));
    const QString token = QStringLiteral("fixture&profile");
    const QString username = QStringLiteral("operator<&>");
    const QString password = QStringLiteral("fixture-pass");
    const auto settled = [&] { return wait([&] { return !control.busy(); }, 3000); };
    if (!control.selectSource(id) || !control.configure(endpoint, token, username, password, true)
        || !control.refreshPosition() || !settled() || commands.size() != 1
        || control.position().value("pan").toDouble() != 0.5 || control.position().value("zoom").toDouble() != 0.3)
        return false;
    const auto position = commands.first();
    if (position.action != "GetStatus" || position.profile != token || position.username != username
        || position.nonce.size() != 16 || !QDateTime::fromString(position.created, Qt::ISODateWithMs).isValid()
        || position.digest != QCryptographicHash::hash(position.nonce + position.created.toUtf8() + password.toUtf8(), QCryptographicHash::Sha1)
        || !control.refreshPresets() || !settled() || commands.size() != 2 || commands.last().nonce == position.nonce)
        return false;
    if (!control.storePreset(QStringLiteral("Ready & centered")) || !settled() || commands.size() != 4
        || commands[2].action != "SetPreset" || commands[2].presetName != "Ready & centered"
        || commands.last().action != "GetPresets" || !control.prepareRecall(QStringLiteral("wide&top"))
        || commands.size() != 4 || control.pendingPreset() != "Wide shot")
        return false;
    studio.select(slot);
    studio.take(0);
    if (!control.blocked() || control.confirmRecall() || control.jog(.25, 0, 0) || commands.size() != 4)
        return false;
    studio.select(1);
    studio.take(0);
    if (!control.jog(.25, -.3, 0))
        return false;
    studio.select(slot);
    studio.take(0);
    if (!wait([&] { return !control.moving() && !control.busy() && commands.size() >= 6; }, 3000)
        || commands.size() != 6 || commands[4].action != "ContinuousMove" || commands[4].timeout != "PT1S"
        || commands[4].pan != .25 || commands[4].tilt != -.3 || commands[5].action != "Stop")
        return false;
    if (!control.configure(endpoint, token, username, {}, false) || control.blocked()
        || !control.jog(0, 0, .4) || !settled() || commands.last().action != "ContinuousMove"
        || commands.last().zoom != .4 || commands.last().timeout != "PT1S")
        return false;
    control.stop();
    if (!settled() || commands.last().action != "Stop" || !control.refreshPresets() || !settled()
        || !control.prepareRecall(QStringLiteral("wide&top"))
        || !control.confirmRecall() || !settled() || commands.last().action != "GotoPreset" || commands.last().token != "wide&top")
        return false;
    control.stop();
    if (!settled() || control.moving() || commands.last().action != "Stop")
        return false;
    qInfo("PASS ONVIF UsernameToken, camera position, bounded motion, preset confirmation and on-air stop");
    const auto digestEndpoint = endpoint.resolved(QUrl::fromEncoded(digestUri));
    if (!control.configure(digestEndpoint, token, QString::fromLatin1(digestUser), QString::fromLatin1(digestPassword),
                           true, true))
        return false;
    for (const auto *algorithm : {"SHA-256", "MD5"}) {
        challengeAlgorithm = algorithm;
        challenge = "Digest realm=\"" + digestRealm + "\", nonce=\"" + digestNonce
            + "\", algorithm=" + challengeAlgorithm + ", qop=\"auth-int, auth\"";
        if (!control.refreshPosition() || !settled() || !control.message().isEmpty()
            || control.position().value("pan").toDouble() != .5)
            return false;
    }
    challengeAlgorithm.clear();
    challenge = "Basic realm=\"Rejected\"";
    if (!control.refreshPresets() || !settled() || control.message().isEmpty()
        || badDigest || acceptedDigests != 2 || challenges != 3)
        return false;
    qInfo("PASS ONVIF HTTP Digest SHA-256 and MD5 without sending credentials to a Basic challenge");
    return true;
}

static bool verifyViscaPtz(Studio &studio)
{
    QUdpSocket camera;
    if (!camera.bind(QHostAddress(QHostAddress::LocalHost), 0))
        return false;

    const auto reset = QByteArray::fromHex("01");
    const auto panTiltInquiry = QByteArray::fromHex("81090612ff");
    const auto zoomInquiry = QByteArray::fromHex("81090447ff");
    const auto panTiltJog = QByteArray::fromHex("8101060106080202ff");
    const auto zoomJog = QByteArray::fromHex("8101040723ff");
    const auto panTiltStop = QByteArray::fromHex("8101060101010303ff");
    const auto zoomStop = QByteArray::fromHex("8101040700ff");
    const auto store = QByteArray::fromHex("8101043f0102ff");
    const auto recall = QByteArray::fromHex("8101043f0202ff");
    const auto cancel = QByteArray::fromHex("8121ff");
    QList<QByteArray> commands;
    bool packetError = false;
    bool dropZoomStop = true;
    bool holdRecall = false;
    quint32 previous = 0;
    QObject::connect(&camera, &QUdpSocket::readyRead, &camera, [&] {
        while (camera.hasPendingDatagrams()) {
            const auto request = camera.receiveDatagram();
            const auto frame = request.data();
            if (frame.size() < 9 || qFromBigEndian<quint16>(frame.constData() + 2) != frame.size() - 8) {
                packetError = true;
                continue;
            }
            const auto payload = frame.mid(8);
            const auto type = qFromBigEndian<quint16>(frame.constData());
            const auto sequence = qFromBigEndian<quint32>(frame.constData() + 4);
            commands.append(payload);
            if (payload == reset) {
                packetError |= type != 0x0200;
                previous = sequence;
            } else {
                packetError |= sequence != previous + 1
                    || type != (payload == panTiltInquiry || payload == zoomInquiry ? 0x0110 : 0x0100);
                previous = sequence;
            }
            const auto reply = [&](quint16 responseType, const QByteArray &bytes) {
                auto header = frame.left(8);
                qToBigEndian(responseType, header.data());
                qToBigEndian(quint16(bytes.size()), header.data() + 2);
                camera.writeDatagram(header + bytes, request.senderAddress(), request.senderPort());
            };
            if (payload == reset) {
                reply(0x0201, reset);
            } else if (payload == panTiltInquiry) {
                reply(0x0111, QByteArray::fromHex("90500f0f0f0f0f00000102ff"));
            } else if (payload == zoomInquiry) {
                reply(0x0111, QByteArray::fromHex("905000010203ff"));
            } else if (payload == cancel) {
                reply(0x0111, QByteArray::fromHex("906104ff"));
            } else if (payload == zoomStop && std::exchange(dropZoomStop, false)) {
                continue;
            } else {
                reply(0x0111, QByteArray::fromHex("9041ff"));
                if (payload != recall || !holdRecall)
                    reply(0x0111, QByteArray::fromHex("9051ff"));
            }
        }
    });

    PtzControl control(studio);
    const auto source = control.sources().value(0).toMap();
    const auto id = source.value("id").toString();
    const int slot = source.value("slot").toInt();
    const auto take = [&](int input) {
        studio.select(input);
        studio.take(0);
    };
    const auto settled = [&] { return wait([&] { return !control.busy() && !control.moving(); }, 3500); };
    const auto failed = [&] (const char *step) {
        qWarning() << "VISCA check failed at" << step << control.message() << commands;
        return false;
    };
    take(1);
    if (!control.selectSource(id) || !control.configureVisca("127.0.0.1", camera.localPort(), true)
        || !control.refreshPosition() || !settled() || commands != QList<QByteArray>{reset, panTiltInquiry, zoomInquiry}
        || control.position().value("pan").toInt() != -1 || control.position().value("tilt").toInt() != 18
        || control.position().value("zoom").toInt() != 291 || control.presets().size() != 16)
        return failed("position inquiry");
    if (control.storePreset("17") || !control.storePreset("3") || !settled() || commands.last() != store
        || !control.prepareRecall("3"))
        return failed("preset storage");
    take(slot);
    if (!control.blocked() || control.confirmRecall() || control.jog(.25, 0, 0) || commands.last() != store)
        return failed("Program inhibit");
    take(1);
    if (!control.jog(.25, -.33, 0) || !wait([&] { return commands.last() == panTiltJog; }, 1000))
        return failed("pan/tilt jog");
    take(slot);
    if (!settled() || commands.last() != panTiltStop)
        return failed("Program pan/tilt Stop");
    take(1);
    if (!control.jog(0, 0, .4) || !settled() || !commands.contains(zoomJog) || commands.count(zoomStop) != 2)
        return failed("timed zoom Stop retry");
    if (!control.prepareRecall("3") || !control.confirmRecall() || !settled() || commands.last() != recall)
        return failed("preset recall");
    holdRecall = true;
    const int count = commands.size();
    if (!control.prepareRecall("3") || !control.confirmRecall()
        || !wait([&] { return commands.size() > count; }, 1000) || !control.moving())
        return failed("pending recall");
    take(slot);
    if (!settled() || commands.mid(count) != QList<QByteArray>{recall, cancel, panTiltStop, zoomStop} || packetError)
        return failed("Program preset cancel");
    qInfo("PASS VISCA UDP framing, camera position, jog, lost Stop retry, numbered presets and on-air cancel");
    return true;
}

bool verifyRemoteControls(Studio &studio)
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost))
        return false;
    const auto port = probe.serverPort();
    probe.close();
    RemoteControl service(studio);
    if (const auto error = service.start(port, false, {}, {}); !error.isEmpty()) {
        qWarning().noquote() << error;
        return false;
    }
    QNetworkAccessManager client;
    client.setProxy(QNetworkProxy::NoProxy);
    const QUrl base(service.addresses().front());
    const auto request = [&](const QByteArray &body, bool authorized, int expected,
                             const char *field = nullptr, const QJsonValue &value = {}, const char *path = nullptr,
                             bool reportMismatch = true, QJsonObject *snapshot = nullptr) {
        QNetworkRequest message(base.resolved(QUrl(path ? path : body.isEmpty() ? "v1/state" : "v1/action")));
        message.setTransferTimeout(3000);
        message.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        if (authorized)
            message.setRawHeader("Authorization", "Bearer " + service.token().toLatin1());
        auto *reply = body.isEmpty() ? client.get(message) : client.post(message, body);
        const bool finished = wait([&] { return reply->isFinished(); }, 4000);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto response = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        if (snapshot)
            *snapshot = response;
        if (!finished || status != expected || (field && response.value(QLatin1String(field)) != value)) {
            if (reportMismatch)
                qWarning() << "Remote control response" << status << "expected" << expected << "field" << field;
            return false;
        }
        return true;
    };
    studio.select(0);
    if (studio.program() != 0)
        studio.take(0);
    if (!wait([&] { return studio.program() == 0 && !studio.transitioning(); }, 3000))
        return false;
    {
        auto eventUrl = base.resolved(QUrl(QStringLiteral("v1/events")));
        eventUrl.setScheme(QStringLiteral("ws"));
        const auto origin = base.adjusted(QUrl::RemovePath).toString();
        QWebSocket rejected(QStringLiteral("https://example.invalid"));
        rejected.setProxy(QNetworkProxy::NoProxy);
        bool crossOriginRefused = false;
        QObject::connect(&rejected, &QWebSocket::stateChanged, &rejected, [&](auto state) {
            crossOriginRefused = state == QAbstractSocket::UnconnectedState;
        });
        rejected.open(eventUrl);
        if (!wait([&] { return crossOriginRefused; }, 3000) || rejected.isValid()) {
            qWarning("Cross-origin WebSocket connection was not refused");
            return false;
        }

        QWebSocket subscription(origin), unauthenticated(origin);
        subscription.setProxy(QNetworkProxy::NoProxy);
        unauthenticated.setProxy(QNetworkProxy::NoProxy);
        QJsonObject snapshot;
        int unauthorizedMessages = 0;
        QObject::connect(&unauthenticated, &QWebSocket::textMessageReceived, &unauthenticated,
                         [&](const QString &) { ++unauthorizedMessages; });
        QObject::connect(&subscription, &QWebSocket::textMessageReceived, &subscription, [&](const QString &message) {
            const auto event = QJsonDocument::fromJson(message.toUtf8()).object();
            if (event.value("version") == 1 && event.value("event") == QStringLiteral("state"))
                snapshot = event.value("state").toObject();
        });
        subscription.open(eventUrl);
        unauthenticated.open(eventUrl);
        if (!wait([&] { return subscription.isValid() && unauthenticated.isValid(); }, 3000)) {
            qWarning("WebSocket event upgrade failed");
            return false;
        }
        subscription.sendTextMessage(service.token());
        if (!wait([&] { return snapshot.value("program") == 0 && snapshot.value("version") == 1; }, 3000)) {
            qWarning("WebSocket did not deliver the initial snapshot");
            return false;
        }
        studio.select(1);
        service.setLocked(true);
        if (!wait([&] {
            return snapshot.value("preview") == 1 && snapshot.value("locked").toBool()
                && snapshot.value("videoTally").toObject().value("1").toObject().value("preview").toBool();
        }, 3000) || unauthorizedMessages != 0) {
            qWarning("WebSocket did not isolate or publish Preview tally and lock");
            return false;
        }
        unauthenticated.sendTextMessage(QStringLiteral("incorrect code"));
        subscription.close();
        if (!wait([&] { return !subscription.isValid() && !unauthenticated.isValid(); }, 3000)
            || unauthenticated.closeCode() != QWebSocketProtocol::CloseCodePolicyViolated || unauthorizedMessages != 0)
            return false;

        studio.select(0);
        service.setLocked(false);
        snapshot = {};
        subscription.open(eventUrl);
        if (!wait([&] { return subscription.isValid(); }, 3000))
            return false;
        subscription.sendTextMessage(service.token());
        if (!wait([&] { return snapshot.value("preview") == 0 && snapshot.value("locked") == false; }, 3000)) {
            qWarning("WebSocket did not refresh its snapshot after reconnecting");
            return false;
        }
        qInfo("PASS authenticated WebSocket state, tally, origin isolation and reconnect snapshot");
    }
    if (!request({}, false, 401) || !request({}, true, 200, "program", 0)
        || !request(R"({"action":"preview","id":"builtin:1"})", true, 200, "preview", 1)
        || !request(R"({"action":"cut"})", true, 200)
        || !wait([&] { return studio.program() == 1 && !studio.transitioning(); }, 3000)
        || !request({}, true, 200, "program", 1)
        || !request(R"({"action":"preview","id":"builtin:0"})", true, 200, "preview", 0)
        || !request(R"({"action":"fade"})", true, 200)
        || !wait([&] { return studio.program() == 0 && !studio.transitioning(); }, 3000)
        || !request(R"({"action":"blackout","enabled":true})", true, 200, "blackedOut", true)
        || !request(R"({"action":"blackout","enabled":false})", true, 200, "blackedOut", false))
        return false;
    service.setProperty("locked", true);
    if (!request(R"({"action":"preview","id":"builtin:1"})", true, 409, "locked", true))
        return false;
    service.setProperty("locked", false);

    const QByteArray macro = R"({"action":"startMacro","timeoutMs":5000,"steps":[{"action":"preview","id":"builtin:1"},{"action":"pause","milliseconds":20},{"action":"cut","id":"builtin:1"},{"action":"waitForProgram","id":"builtin:1"}]})";
    const QByteArray pausedMacro = R"({"action":"startMacro","timeoutMs":3000,"steps":[{"action":"pause","milliseconds":1000},{"action":"blackout","enabled":true}]})";
    if (!request(macro, false, 401) || !request(macro, true, 200, "macroState", "running")
        || !wait([&] { return studio.program() == 1 && !studio.transitioning(); }, 3000))
        return false;
    hold(75);
    if (!request({}, true, 200, "macroState", "completed")
        || !request(pausedMacro, true, 200, "macroState", "running")
        || !request(pausedMacro, true, 409, "macroState", "running")
        || !request(R"({"action":"cancelMacro"})", true, 200, "macroState", "cancelled")
        || !request(pausedMacro, true, 200, "macroState", "running"))
        return false;
    service.setProperty("locked", true);
    if (!request({}, true, 200, "macroState", "cancelled"))
        return false;
    service.setProperty("locked", false);
    if (!request(R"({"action":"startMacro","timeoutMs":120,"steps":[{"action":"waitForProgram","id":"builtin:0"},{"action":"blackout","enabled":true}]})",
                 true, 200, "macroState", "running"))
        return false;
    hold(180);
    if (!request({}, true, 200, "macroState", "timedOut")
        || !request(R"({"action":"startMacro","timeoutMs":500,"steps":[{"action":"cut","id":"builtin:1"},{"action":"blackout","enabled":true}]})",
                    true, 200, "macroState", "running"))
        return false;
    hold(75);
    if (!request({}, true, 200, "macroState", "failed")
        || !request(R"({"action":"startMacro","timeoutMs":500,"steps":[{"action":"blackout","enabled":true},{"action":"nextClip"}]})",
                    true, 409, "macroState", "failed"))
        return false;
    hold(850);
    if (studio.program() != 1 || studio.blackedOut())
        return false;
    studio.select(0);
    studio.take(0);
    if (!wait([&] { return studio.program() == 0 && !studio.transitioning(); }, 3000))
        return false;
    qInfo("PASS remote macro validation, pause, Program condition, timeout and cancellation");

    const auto macroStateIs = [&](const QString &expected) {
        const bool reached = wait([&] { return request({}, true, 200, "macroState", expected, nullptr, false); }, 4000);
        if (!reached)
            qWarning() << "Remote script did not reach" << expected;
        return reached;
    };
    const QByteArray script = R"({"action":"startScript","timeoutMs":3000,"script":[
        {"if":{"program":"builtin:0"},"then":[
            {"if":{"blackedOut":false},"then":[{"action":"preview","id":"builtin:1"},{"action":"cut","id":"builtin:1"}]}
        ],"else":[{"action":"blackout","enabled":true}]}]})";
    if (!request(script, false, 401))
        return false;
    service.setLocked(true);
    if (!request(script, true, 409, "locked", true))
        return false;
    service.setLocked(false);
    if (!request(script, true, 202) || !macroStateIs("completed") || studio.program() != 1 || studio.blackedOut())
        return false;

    const QByteArray invalidScript = R"({"action":"startScript","timeoutMs":3000,"script":[
        {"if":{"program":"builtin:1"},"then":[{"action":"blackout","enabled":true}],
        "else":[{"action":"nextClip","id":"builtin:0"}]}]})";
    const QByteArray noOpScript = R"({"action":"startScript","timeoutMs":3000,"script":[
        {"if":{"program":"builtin:0"},"then":[{"action":"blackout","enabled":true}]}]})";
    if (!request(invalidScript, true, 202) || !macroStateIs("failed") || studio.blackedOut()
        || !request(noOpScript, true, 202) || !macroStateIs("completed") || studio.blackedOut())
        return false;

    const QByteArray scriptWithPause = R"({"action":"startScript","timeoutMs":3000,"script":[
        {"action":"preview","id":"builtin:0"},{"action":"pause","milliseconds":500},
        {"action":"blackout","enabled":true}]})";
    if (!request(scriptWithPause, true, 202) || !wait([&] { return studio.preview() == 0; }, 3000)
        || !request(pausedMacro, true, 409))
        return false;
    service.setLocked(true);
    if (!macroStateIs("cancelled"))
        return false;
    service.setLocked(false);
    hold(600);
    const QByteArray waitingScript = R"({"action":"startScript","timeoutMs":150,"script":[
        {"action":"waitForProgram","id":"builtin:0"},{"action":"blackout","enabled":true}]})";
    if (studio.blackedOut() || !request(waitingScript, true, 202) || !macroStateIs("timedOut") || studio.blackedOut())
        return false;
    qInfo("PASS isolated remote scripts, nested conditions, validation, lock cancellation and deadline");
    studio.select(0);
    studio.take(0);
    if (!wait([&] { return studio.program() == 0 && !studio.transitioning(); }, 3000))
        return false;

    const QByteArray stroke = R"({"action":"drawTelestrator","points":[[0.25,0.5],[0.75,0.5]],"thickness":24,"color":"#00ff00"})";
    const QByteArray clear = R"({"action":"clearTelestrator"})";
    if (!request(stroke, true, 409, "telestratorLive", false))
        return false;
    studio.select(1);
    studio.take(0);
    studio.setTelestratorLive(true);
    QImage picture;
    QObject::connect(&studio, &Studio::monitorFrame, &service, [&](bool program, const QImage &frame) {
        if (program)
            picture = frame;
    });
    const auto pixel = [&](double x, bool visible) {
        if (picture.isNull())
            return false;
        const auto color = picture.pixelColor(int(picture.width() * x), picture.height() / 2);
        return color.red() < 25 && color.blue() < 25 && (visible ? color.green() > 170 : color.green() < 25);
    };
    if (!wait([&] { return pixel(0.5, false); }, 4000) || !request(stroke, false, 401)
        || !request(stroke, true, 200, "telestratorLive", true)
        || !wait([&] { return pixel(0.5, true) && pixel(0.65, true); }, 4000)
        || !request(R"({"action":"drawTelestrator","points":[[0.5,0.5],[1.1,0.5]],"thickness":60,"erase":true})", true, 409)
        || !request(R"({"action":"drawTelestrator","points":[[0.5,0.5]],"thickness":60,"erase":true})", true, 200)
        || !wait([&] { return pixel(0.5, false) && pixel(0.65, true); }, 4000))
        return false;
    service.setProperty("locked", true);
    if (!request(clear, true, 409, "locked", true) || !pixel(0.65, true))
        return false;
    service.setProperty("locked", false);
    if (!request(clear, true, 200) || !wait([&] { return pixel(0.65, false); }, 4000))
        return false;
    studio.setTelestratorLive(false);
    qInfo("PASS authenticated controls and operator lock, including remote drawing, erasing and clearing in Program");
    const auto comment = [&](const QByteArray &body, bool authorized, int expected) {
        return request(body, authorized, expected, nullptr, {}, "v1/comments");
    };
    const QByteArray incoming = R"({"provider":"Test feed","id":"1","author":"Viewer","text":"Hello from the show."})";
    if (!comment(incoming, false, 401) || !comment(incoming, true, 202) || !comment(incoming, true, 202)
        || studio.publicComments().size() != 1 || !comment(R"({"provider":"Test feed","id":"invalid"})", true, 409))
        return false;
    const QByteArray discarded = R"({"provider":"Test feed","id":"2","author":"Another viewer","text":"Second message."})";
    service.setProperty("locked", true);
    if (!comment(discarded, true, 409))
        return false;
    service.setProperty("locked", false);
    if (!comment(discarded, true, 202) || studio.publicComments().size() != 2)
        return false;
    const auto key = studio.publicComments().first().toMap().value("key").toString();
    studio.removePublicComment(studio.publicComments().last().toMap().value("key").toString());
    if (studio.publicComments().size() != 1 || studio.approvePublicComment(key, -1)
        || !studio.approvePublicComment(key, 0) || !studio.publicComments().isEmpty())
        return false;
    const auto title = studio.overlayChannels().first().toMap();
    if (title.value("headline").toString() != "Viewer" || title.value("detail").toString() != "Hello from the show."
        || title.value("live").toBool() || title.value("pending").toBool())
        return false;
    const auto hasCommentOnProgram = [&] {
        if (picture.isNull())
            return false;
        const auto accent = picture.pixelColor(105 * picture.width() / 1920, 900 * picture.height() / 1080);
        return accent.green() > 100 && accent.blue() > 80;
    };
    if (hasCommentOnProgram())
        return false;
    studio.takeOverlayChannel(0);
    if (!wait(hasCommentOnProgram, 5000))
        return false;
    studio.hideOverlayChannel(0);
    if (!wait([&] { return !hasCommentOnProgram(); }, 5000))
        return false;
    qInfo("PASS authenticated public comments, deduplication, operator approval and overlay take");

    const auto arm = [&](const QString &id, const QJsonObject &event, const QJsonArray &steps,
                         bool authorized = true, int status = 200) {
        return request(QJsonDocument(QJsonObject{{"action", "armMacroTrigger"}, {"id", id}, {"event", event},
            {"steps", steps}, {"timeoutMs", 4000}, {"debounceMs", 5000}}).toJson(QJsonDocument::Compact),
            authorized, status);
    };
    const auto remove = [&](const QString &id) {
        return request(QJsonDocument(QJsonObject{{"action", "removeMacroTrigger"}, {"id", id}})
            .toJson(QJsonDocument::Compact), true, 200);
    };
    const auto checkTrigger = [&](const QString &id, int count, const QString &result, bool armed = true) {
        QJsonObject state;
        if (!request({}, true, 200, nullptr, {}, nullptr, true, &state))
            return false;
        for (const auto &value : state.value("macroTriggers").toArray()) {
            const auto trigger = value.toObject();
            if (trigger.value("id") == id && trigger.value("runCount") == count
                && trigger.value("result") == result && trigger.value("armed") == armed)
                return true;
        }
        qWarning() << "Unexpected macro trigger state" << id << state.value("macroTriggers");
        return false;
    };
    const QJsonArray unblack{QJsonObject{{"action", "blackout"}, {"enabled", false}}};
    const QJsonArray black{QJsonObject{{"action", "blackout"}, {"enabled", true}}};
    const QJsonObject blackoutOn{{"type", "blackoutChanged"}, {"enabled", true}};
    const QJsonObject blackoutOff{{"type", "blackoutChanged"}, {"enabled", false}};
    if (!arm("unblack", blackoutOn, unblack, false, 401)
        || !arm("unblack", {{"type", "unknown"}}, unblack, true, 409)
        || !arm("unblack", blackoutOn, unblack)
        || !arm("feedback", blackoutOff, black))
        return false;
    studio.toggleBlackout();
    if (!wait([&] { return !studio.blackedOut(); }, 3000) || !macroStateIs("completed")
        || !checkTrigger("unblack", 1, "started") || !checkTrigger("feedback", 0, "waiting"))
        return false;
    studio.toggleBlackout();
    if (!checkTrigger("unblack", 1, "debounced") || !studio.blackedOut()
        || !remove("unblack") || !remove("feedback"))
        return false;
    studio.toggleBlackout();

    studio.select(0);
    studio.take(0);
    studio.configureTransitions(250, true);
    const QJsonArray fadeToBars{QJsonObject{{"action", "preview"}, {"id", "builtin:0"}},
                               QJsonObject{{"action", "fade"}, {"id", "builtin:0"}}};
    if (!arm("program", {{"type", "programChanged"}, {"id", "builtin:1"}}, fadeToBars)
        || !arm("transition", {{"type", "transitionCompleted"}, {"id", "builtin:0"}}, black))
        return false;
    studio.select(1);
    studio.take(0);
    if (!wait([&] { return studio.program() == 0 && !studio.transitioning(); }, 3000)
        || !checkTrigger("program", 1, "started") || !checkTrigger("transition", 0, "waiting")
        || !remove("program"))
        return false;
    studio.select(1);
    studio.take(0);
    studio.select(0);
    studio.take(250);
    if (!wait([&] { return studio.blackedOut(); }, 3000) || !macroStateIs("completed")
        || !checkTrigger("transition", 1, "started") || !remove("transition"))
        return false;

    const auto due = QDateTime::currentDateTimeUtc().addMSecs(750).toString(Qt::ISODateWithMs);
    const QJsonObject time{{"type", "time"}, {"utc", due}};
    if (!arm("one-shot", time, unblack) || !arm("same-time", time, black)
        || !wait([&] { return !studio.blackedOut(); }, 3000) || !macroStateIs("completed")
        || !checkTrigger("one-shot", 1, "started", false) || !checkTrigger("same-time", 0, "busy", false))
        return false;

    const QTemporaryDir triggers;
    if (!triggers.isValid())
        return false;
    const auto clipPath = triggers.filePath("clip.mkv");
    GError *fixtureError = nullptr;
    auto *fixture = gst_parse_launch("videotestsrc num-buffers=45 ! video/x-raw,format=I420,width=320,height=180,framerate=30/1 "
        "! x264enc tune=zerolatency speed-preset=ultrafast ! matroskamux ! filesink name=file", &fixtureError);
    if (!fixture || fixtureError) {
        if (fixtureError)
            qWarning() << fixtureError->message;
        g_clear_error(&fixtureError);
        if (fixture)
            gst_object_unref(fixture);
        return false;
    }
    auto *sink = gst_bin_get_by_name(GST_BIN(fixture), "file");
    g_object_set(sink, "location", clipPath.toUtf8().constData(), nullptr);
    gst_object_unref(sink);
    auto *bus = gst_element_get_bus(fixture);
    gst_element_set_state(fixture, GST_STATE_PLAYING);
    auto *completion = gst_bus_timed_pop_filtered(bus, 3 * GST_SECOND, GstMessageType(GST_MESSAGE_EOS | GST_MESSAGE_ERROR));
    const bool wroteClip = completion && GST_MESSAGE_TYPE(completion) == GST_MESSAGE_EOS;
    if (completion)
        gst_message_unref(completion);
    gst_object_unref(bus);
    gst_element_set_state(fixture, GST_STATE_NULL);
    gst_object_unref(fixture);
    if (!wroteClip || !arm("clip", {{"type", "clipEnd"}, {"id", "builtin:2"}}, black))
        return false;
    const auto clip = QUrl::fromLocalFile(clipPath);
    studio.appendPlaylist({clip, clip});
    studio.startPlaylist(0);
    if (!wait([&] { return studio.playlistRunning() && studio.program() == 2; }, 3000))
        return false;
    studio.nextPlaylistClip();
    if (!checkTrigger("clip", 0, "waiting") || !wait([&] { return !studio.playlistRunning() && studio.blackedOut(); }, 4500)
        || !macroStateIs("completed") || !checkTrigger("clip", 1, "started"))
        return false;

    const auto project = QUrl::fromLocalFile(triggers.filePath("triggers.lfproject"));
    studio.saveProject(project);
    if (!checkTrigger("clip", 1, "started"))
        return false;
    studio.openProject(project);
    if (!request({}, true, 200, "macroTriggers", QJsonArray{}))
        return false;
    qInfo("PASS macro trigger authorization, clip end, transitions, state changes, one-shot time, debounce and recursion protection");
    return verifyOnvifPtz(studio) && verifyViscaPtz(studio);
}

bool verifyVideoDelay(Studio &studio, const QString &media, const QString &project)
{
    // A pixel contains its source frame index, independent of the presentation clock.
    auto *pipeline = gst_parse_launch("appsrc name=source is-live=true format=time "
        "caps=video/x-raw,format=GRAY8,width=4,height=4,framerate=20/1 ! lfvideodelay delay-ms=150 "
        "! appsink name=result sync=false async=false", nullptr);
    if (!pipeline)
        return false;
    auto *source = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(pipeline), "source"));
    auto *sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline), "result"));
    bool passed = gst_element_set_state(pipeline, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE;
    const auto push = [&](guint64 index, bool discontinuity = false) {
        auto *buffer = gst_buffer_new_allocate(nullptr, 16, nullptr);
        gst_buffer_memset(buffer, 0, guint8(index), 16);
        GST_BUFFER_PTS(buffer) = index * 50 * GST_MSECOND;
        GST_BUFFER_DURATION(buffer) = 50 * GST_MSECOND;
        if (discontinuity)
            GST_BUFFER_FLAG_SET(buffer, GST_BUFFER_FLAG_DISCONT);
        return gst_app_src_push_buffer(source, buffer) == GST_FLOW_OK;
    };
    const auto read = [&](guint64 pts, guint8 value) {
        auto *sample = gst_app_sink_try_pull_sample(sink, GST_SECOND);
        if (!sample)
            return false;
        auto *buffer = gst_sample_get_buffer(sample);
        guint8 actual = 0;
        const bool valid = gst_buffer_extract(buffer, 0, &actual, 1) == 1 && actual == value
            && GST_BUFFER_PTS(buffer) == pts * GST_MSECOND;
        gst_sample_unref(sample);
        return valid;
    };
    passed = passed && push(0) && push(1) && push(2) && push(3) && read(150, 0)
        && push(5, true) && push(6) && push(7) && push(8) && read(400, 5);
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(source);
    gst_object_unref(sink);
    gst_object_unref(pipeline);
    if (!passed) {
        qWarning("Video delay did not retain the expected picture on the output timeline");
        return false;
    }

    const auto clip = QUrl::fromLocalFile(QFileInfo(media).absoluteFilePath());
    const int slot = studio.addMediaInput(clip);
    if (slot < 0)
        return false;
    studio.configureInputVideoDelay(slot, 200);
    const auto ready = [&] { return studio.inputVideoDelay(slot).value("ready").toBool(); };
    const auto losses = [&] { return studio.inputVideoDelay(slot).value("historyLosses").toULongLong(); };
    if (!wait(ready, 6000)) {
        qWarning().noquote() << "Input video delay did not buffer the source" << studio.inputVideoDelay(slot) << studio.notice();
        return false;
    }
    const auto beforeSeek = losses();
    if (!studio.seekInput(slot, 250) || !wait([&] { return ready() && losses() > beforeSeek; }, 5000)) {
        qWarning().noquote() << "Input video delay did not recover from a seek" << studio.inputVideoDelay(slot) << studio.notice();
        return false;
    }
    const auto path = QUrl::fromLocalFile(QFileInfo(project).absoluteFilePath());
    studio.appendPlaylist({clip});
    const auto playlist = studio.playlistNames();
    studio.saveProject(path);
    studio.configureInputVideoDelay(slot, 0);
    studio.removePlaylistClip(0);
    studio.openProject(path);
    if (playlist.isEmpty() || studio.playlistNames() != playlist
        || studio.inputVideoDelay(slot).value("delayMs").toInt() != 200 || !wait(ready, 6000)) {
        qWarning().noquote() << "Input video delay did not restore from its project" << studio.inputVideoDelay(slot) << studio.notice();
        return false;
    }
    qInfo("PASS delayed pixels and timestamps, seek and project restoration");
    return true;
}

bool verifyPdfInput(Studio &studio, const QString &directory)
{
    if (!studio.pdfAvailable()) {
        qWarning("This LiveForge build has no Qt PDF support");
        return false;
    }
    if (!QDir().mkpath(directory)) {
        qWarning().noquote() << "Could not create PDF test directory" << directory;
        return false;
    }
    const QDir result(directory);
    const auto file = result.absoluteFilePath("slides.pdf");
    {
        QPdfWriter writer(file);
        writer.setPageSize(QPageSize(QSizeF(160, 90), QPageSize::Millimeter));
        writer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
        QPainter painter(&writer);
        if (!painter.isActive()) {
            qWarning().noquote() << "Could not write the PDF fixture" << file;
            return false;
        }
        painter.fillRect(painter.viewport(), Qt::red);
        if (!writer.newPage()) {
            qWarning().noquote() << "Could not write the second page of" << file;
            return false;
        }
        painter.fillRect(painter.viewport(), Qt::blue);
    }
    const int slot = studio.addMediaInput(QUrl::fromLocalFile(file));
    if (slot < 0) {
        qWarning().noquote() << "Could not add the PDF fixture:" << studio.notice();
        return false;
    }
    const auto pageVisible = [&](int index, QColor expected) {
        const auto sources = studio.mediaInputs();
        if (sources.size() != 1)
            return false;
        const auto source = sources.constFirst().toMap();
        if (source.value("documentPages").toInt() != 2 || source.value("documentPage").toInt() != index)
            return false;
        const auto image = studio.inputThumbnail(slot);
        if (image.isNull())
            return false;
        const auto pixel = image.pixelColor(image.width() / 2, image.height() / 2);
        return std::abs(expected.red() - pixel.red()) < 30 && std::abs(expected.blue() - pixel.blue()) < 30 && pixel.green() < 30;
    };
    if (!wait([&] { return pageVisible(0, Qt::red); }, 6000)) {
        qWarning().noquote() << "The first PDF page did not reach the input" << studio.mediaInputs() << studio.notice();
        return false;
    }
    studio.selectDocumentPage(slot, 1);
    if (!wait([&] { return pageVisible(1, Qt::blue); }, 6000)) {
        qWarning().noquote() << "The next PDF page did not reach the input" << studio.mediaInputs() << studio.notice();
        return false;
    }
    const auto project = QUrl::fromLocalFile(result.absoluteFilePath("slides.lfproject"));
    studio.saveProject(project);
    studio.selectDocumentPage(slot, 0);
    if (!wait([&] { return pageVisible(0, Qt::red); }, 6000)) {
        qWarning().noquote() << "The first PDF page did not return" << studio.mediaInputs() << studio.notice();
        return false;
    }
    studio.openProject(project);
    if (!wait([&] { return pageVisible(1, Qt::blue); }, 6000)) {
        qWarning().noquote() << "The saved PDF page did not return" << studio.mediaInputs() << studio.notice();
        return false;
    }
    studio.relinkMediaInput(slot, QUrl::fromLocalFile(file));
    if (!wait([&] { return pageVisible(1, Qt::blue); }, 6000)) {
        qWarning().noquote() << "Relinking the PDF did not preserve its page" << studio.mediaInputs() << studio.notice();
        return false;
    }
    qInfo("PASS native PDF page change, project restoration and relinking");
    return true;
}

bool verifyBankSync(Studio &studio, const QString &file, const QString &recording, const QString &iso,
                    int seconds, bool useCanvas, bool useAux)
{
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()); };
    const int media = studio.addMediaInput(local(file));
    if (media < 0)
        return false;
    int target = media;
    if (useCanvas) {
        target = 0;
        const QVariantList layers{QVariantMap{{"source", target}, {"opacity", 0.0}},
                                  QVariantMap{{"source", media}}};
        if (!studio.setInputCanvasLayers(target, layers))
            return false;
    }
    studio.select(target);
    if (studio.preview() != target)
        return false;
    if (useAux) {
        studio.setProgramSend(media, false);
        studio.setBusSend(media, 1, true);
        studio.recordBackupBus(local(recording), 1, 0);
    } else {
        studio.recordTo(local(recording));
    }
    const auto recordState = [&] { return useAux ? studio.backupRecordState() : studio.recordState(); };
    if (!wait([&] { return recordState() == "Recording"; }, 8500))
        return false;
    studio.take(0);
    if (studio.program() != target)
        return false;
    const bool traceFlash = useCanvas && qEnvironmentVariableIsSet("LIVEFORGE_TRACE_PRODUCTION_FLASH");
    if (traceFlash) {
        studio.observeProgramFrames();
        studio.observeProductionFlash(media, target, 1.0);
    }
    if (!iso.isEmpty()) {
        const auto isoFile = local(iso);
        if (!wait([&] {
                // Taking a media input can restart its decoder. ISO needs its first decoded picture.
                studio.recordIsoTo(isoFile, media, true);
                return studio.isoState() == "Starting" || studio.isoState() == "Recording";
            }, 2500)) {
            qWarning().noquote() << "Bank sync ISO did not start:" << studio.notice();
            return false;
        }
    }
    hold(seconds * 1000);
    if (traceFlash)
        qInfo() << "Program frame counters" << studio.programFrameStats();
    const bool complete = recordState() == "Recording" && (iso.isEmpty() || studio.isoState() == "Recording");
    if (useAux)
        studio.stopBackupRecording();
    else
        studio.stopRecording();
    if (!iso.isEmpty())
        studio.stopIso(media);
    return wait([&] { return recordState() == "Idle" && (iso.isEmpty() || studio.isoState() == "Idle"); }, 15000)
        && complete;
}

bool verifyBaseProfile(Studio &studio, const QStringList &videos, const QStringList &pages,
                       const QString &recording, const QUrl &receiver, int seconds)
{
    if (videos.size() != 2 || pages.size() != 2 || recording.isEmpty() || seconds < 10 || seconds > 7200
        || !receiver.isValid() || receiver.scheme() != "rtmp" || receiver.host() != "127.0.0.1"
        || !receiver.userInfo().isEmpty() || !studio.htmlAvailable()) {
        qWarning("Base profile requires two videos, two local HTML sources, a loopback RTMP receiver and Chromium");
        return false;
    }
    const int background = studio.addMediaInput(QUrl::fromLocalFile(videos[0]));
    const int inset = studio.addMediaInput(QUrl::fromLocalFile(videos[1]));
    const int leftPage = studio.addMediaInput(QUrl::fromLocalFile(pages[0]));
    const int rightPage = studio.addMediaInput(QUrl::fromLocalFile(pages[1]));
    if (std::min({background, inset, leftPage, rightPage}) < 0) {
        qWarning().noquote() << "Base profile could not load the four sources:" << studio.notice();
        return false;
    }

    QElapsedTimer visible;
    const auto picture = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&visible](bool program, const QImage &image) {
            if (!program || image.isNull()) return;
            const auto sample = [&image](int x, int y) { return image.pixelColor(x * image.width() / 4, y * image.height() / 4); };
            const auto red = sample(1, 1), green = sample(3, 1), blue = sample(1, 3), yellow = sample(3, 3);
            if (red.red() > 160 && red.green() < 80 && red.blue() < 80
                && green.green() > 160 && green.red() < 80 && green.blue() < 80
                && blue.blue() > 160 && blue.red() < 80 && blue.green() < 80
                && yellow.red() > 160 && yellow.green() > 160 && yellow.blue() < 80)
                visible.start();
        });
    studio.editScene(0);
    configureProfileTiles(studio, background, inset, leftPage, rightPage);
    studio.take();
    if (!wait([&] { return visible.isValid(); }, 20000)) {
        QObject::disconnect(picture);
        qWarning().noquote() << "Base profile did not see all four sources in Program:" << studio.notice();
        return false;
    }
    studio.recordTo(QUrl::fromLocalFile(recording));
    studio.streamTo(receiver.toString(), false);
    const auto healthy = [&] {
        return studio.recordState() == "Recording" && studio.streamState() == "Sending"
            && !visible.hasExpired(2500);
    };
    const bool started = wait(healthy, 15000);
    bool completed = false;
    if (started) {
        QEventLoop run;
        QTimer monitor;
        monitor.setInterval(250);
        QObject::connect(&monitor, &QTimer::timeout, &run, [&] { if (!healthy()) run.quit(); });
        QTimer::singleShot(seconds * 1000, Qt::PreciseTimer, &run, [&] { completed = healthy(); run.quit(); });
        monitor.start();
        run.exec();
    }
    if (!completed)
        qWarning().noquote() << "Base profile interrupted:" << studio.recordState() << studio.streamState() << studio.notice();
    QObject::disconnect(picture);
    studio.stopStreaming();
    studio.stopRecording();
    return wait([&] { return studio.recordState() == "Idle" && studio.streamState() == "Idle"; }, 15000)
        && completed;
}

bool verifyProductionProfile(Studio &studio, const QStringList &videos, const QStringList &pages,
                             const QString &recording, const QString &backup, const QUrl &primaryRtmp,
                             const QUrl &secondaryRtmp, const QUrl &srt, int seconds)
{
    const auto loopback = [](const QUrl &url, const QString &scheme) {
        return url.isValid() && url.scheme() == scheme && url.host() == "127.0.0.1" && url.port() > 0
            && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment();
    };
    if (videos.size() != 4 || pages.size() != 4 || recording.isEmpty() || backup.isEmpty() || recording == backup
        || seconds < 10 || seconds > 8 * 3600 || !studio.htmlAvailable() || !studio.srtAvailable()
        || !loopback(primaryRtmp, "rtmp") || !loopback(secondaryRtmp, "rtmp") || primaryRtmp == secondaryRtmp
        || !loopback(srt, "srt")) {
        qWarning("Production requires four videos, four HTML pages, two recordings, two loopback RTMP receivers and a loopback SRT receiver");
        return false;
    }
    const bool compactFileOnly = qEnvironmentVariableIntValue("LIVEFORGE_TEST_COMPACT_FILE_CANVAS") == 1
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_COMPACT_FILE_ONLY") == 1;
    const bool nativeBrowserOnly = qEnvironmentVariableIntValue("LIVEFORGE_TEST_NATIVE_BROWSER_CANVAS") == 1
        && qEnvironmentVariableIntValue("LIVEFORGE_TEST_NATIVE_BROWSER_ONLY") == 1;
    studio.configureProductionTestTransports(compactFileOnly, nativeBrowserOnly);
    if (compactFileOnly)
        qInfo("Production file overlays use only the compact feed");
    if (nativeBrowserOnly)
        qInfo("Production HTML overlays use only the capture-resolution feed");
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    std::array<int, 4> clips, graphics;
    for (int i = 0; i < 4; ++i) {
        clips[i] = studio.addMediaInput(local(videos[i]));
        graphics[i] = studio.addMediaInput(local(pages[i]));
        if (clips[i] < 0 || graphics[i] < 0) {
            qWarning().noquote() << "Production could not load the sources:" << studio.notice();
            return false;
        }
    }
    if (!wait([&] {
        return std::all_of(graphics.cbegin(), graphics.cend(), [&](int slot) {
            return !studio.browserFrame(slot).isNull();
        });
    }, 20000)) {
        qWarning() << "Production browser sources did not deliver their first frames" << studio.mediaInputs();
        return false;
    }
    constexpr int productionCanvas = 0;
    constexpr double tileScale = 22.5;
    studio.select(1);
    studio.take();
    QVariantList layers{QVariantMap{{"source", productionCanvas}, {"opacity", 0.0}}};
    const std::array tileSources{clips[0], clips[1], graphics[0], graphics[1],
                                 clips[2], clips[3], graphics[2], graphics[3]};
    for (size_t i = 0; i < tileSources.size(); ++i) {
        const double quadrant = i >= 4 ? 50.0 : 0.0;
        const double x = quadrant + (i % 2 == 1 ? 27.5 : 0.0);
        const double y = quadrant + (i % 4 >= 2 ? 27.5 : 0.0);
        layers.append(QVariantMap{{"source", tileSources[i]}, {"scale", tileScale}, {"x", x}, {"y", y}});
    }
    if (!studio.setInputCanvasLayers(productionCanvas, layers)) {
        qWarning() << "Production could not assemble the eight-source canvas" << studio.notice();
        return false;
    }
    studio.select(productionCanvas);
    studio.observeProgramFrames();

    // Four tiles occupy each diagonal quadrant of the 640 × 360 monitor.
    const std::array colors{QColor(Qt::red), QColor(Qt::green), QColor(Qt::blue), QColor(Qt::yellow),
                            QColor(Qt::magenta), QColor(Qt::cyan), QColor(255, 128, 0), QColor(128, 0, 255)};
    const std::array centers{QPoint(80, 45), QPoint(240, 45), QPoint(80, 135), QPoint(240, 135),
                             QPoint(400, 225), QPoint(560, 225), QPoint(400, 315), QPoint(560, 315)};
    const std::array markerOrigins{QPoint(0, 99), QPoint(176, 99), QPoint(320, 279), QPoint(496, 279)};
    const std::array markerTiles{2u, 3u, 6u, 7u};
    const auto markerPosition = [](const QImage &image, QPoint origin) {
        if (image.isNull())
            return -1;
        for (int x = 0; x < 144; ++x) {
            for (int y = 2; y <= 8; ++y) {
                const auto color = image.pixelColor((origin.x() + x) * image.width() / 640,
                                                   (origin.y() + y) * image.height() / 360);
                if (std::min({color.red(), color.green(), color.blue()}) > 210)
                    return x;
            }
        }
        return -1;
    };
    constexpr int maxStillMs = 12000;
    QElapsedTimer visible, sampled;
    std::array<QElapsedTimer, 4> motion;
    std::array<QColor, 8> lastColors;
    std::array<int, 4> markerPositions{-1, -1, -1, -1};
    std::array<int, 4> pageMarkerMin{960, 960, 960, 960};
    std::array<int, 4> pageMarkerMax{-1, -1, -1, -1};
    std::array<int, 4> pageMarkerPositions{-1, -1, -1, -1};
    std::array<QElapsedTimer, 4> pageMotionAge;
    bool monitorProgram = false;
    QImage lastMonitorFrame;
    int sampledFrames = 0;
    int colorMismatchSamples = 0;
    int loggedColorChanges = 0;
    unsigned previousColorMismatch = 0;
    const auto picture = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&](bool program, const QImage &image) {
            if (program != monitorProgram || image.isNull() || (sampled.isValid() && !sampled.hasExpired(125)))
                return;
            sampled.start();
            ++sampledFrames;
            lastMonitorFrame = image;
            for (size_t i = 0; i < graphics.size(); ++i) {
                const auto page = studio.browserFrame(graphics[i]);
                for (int x = 0; x < page.width(); ++x) {
                    const auto color = page.pixel(x, page.height() / 24);
                    if (std::min({qRed(color), qGreen(color), qBlue(color)}) <= 210)
                        continue;
                    pageMarkerMin[i] = std::min(pageMarkerMin[i], x);
                    pageMarkerMax[i] = std::max(pageMarkerMax[i], x);
                    if (pageMarkerPositions[i] < 0) {
                        pageMarkerPositions[i] = x;
                    } else if (std::abs(x - pageMarkerPositions[i]) >= page.width() / 20) {
                        pageMarkerPositions[i] = x;
                        pageMotionAge[i].start();
                    }
                    break;
                }
            }
            const auto pixel = [&](int x, int y) {
                return image.pixelColor(x * image.width() / 640, y * image.height() / 360);
            };
            unsigned colorMismatch = 0;
            for (size_t i = 0; i < colors.size(); ++i) {
                const auto color = pixel(centers[i].x(), centers[i].y());
                lastColors[i] = color;
                const auto &expected = colors[i];
                if (std::max({std::abs(color.red() - expected.red()), std::abs(color.green() - expected.green()),
                              std::abs(color.blue() - expected.blue())}) >= 65)
                    colorMismatch |= 1u << i;
            }
            if (monitorProgram && visible.isValid()) {
                if (colorMismatch)
                    ++colorMismatchSamples;
                if (colorMismatch != previousColorMismatch && loggedColorChanges < 24) {
                    QStringList programColors, browserColors;
                    for (const auto &color : lastColors)
                        programColors.append(color.name());
                    for (const auto slot : graphics) {
                        const auto browser = studio.browserFrame(slot);
                        browserColors.append(browser.isNull() ? QStringLiteral("unavailable")
                            : browser.pixelColor(browser.width() / 2, browser.height() / 2).name());
                    }
                    qInfo().noquote() << "Production color change at monitor sample" << sampledFrames
                        << "mismatched tiles" << colorMismatch << "Program colors" << programColors
                        << "browser frame centers" << browserColors;
                    ++loggedColorChanges;
                }
                previousColorMismatch = colorMismatch;
            }
            if (!colorMismatch)
                visible.start();
            for (size_t i = 0; i < markerOrigins.size(); ++i) {
                if (colorMismatch & (1u << markerTiles[i]))
                    continue;
                const int left = markerPosition(image, markerOrigins[i]);
                if (left < 0)
                    continue;
                if (markerPositions[i] < 0)
                    markerPositions[i] = left;
                else if (std::abs(left - markerPositions[i]) >= 8) {
                    markerPositions[i] = left;
                    motion[i].start();
                }
            }
        });
    const auto colorsReady = [&] { return visible.isValid() && !visible.hasExpired(2500); };
    const auto pictureReady = [&] {
        return colorsReady()
            && std::all_of(motion.cbegin(), motion.cend(), [=](const auto &timer) {
                return timer.isValid() && !timer.hasExpired(maxStillMs);
            });
    };
    const auto logStatus = [&](const char *stage) {
        const auto destinations = studio.rtmpDestinations();
        QStringList actual;
        for (const auto &color : lastColors)
            actual.append(color.isValid() ? color.name() : QStringLiteral("unavailable"));
        QVariantList motionAge;
        for (const auto &timer : motion)
            motionAge.append(timer.isValid() ? timer.elapsed() : -1);
        QVariantList pageMotion;
        QVariantList sourceMotionAge;
        for (size_t i = 0; i < graphics.size(); ++i)
            pageMotion.append(pageMarkerMax[i] < 0 ? -1 : pageMarkerMax[i] - pageMarkerMin[i]);
        for (const auto &timer : pageMotionAge)
            sourceMotionAge.append(timer.isValid() ? timer.elapsed() : -1);
        qInfo().noquote() << stage << "sampled frames" << sampledFrames << "last frame age (ms)"
            << (sampled.isValid() ? sampled.elapsed() : -1) << "tile colors" << actual
            << "color age (ms)" << (visible.isValid() ? visible.elapsed() : -1) << "color-mismatch samples" << colorMismatchSamples
            << "browser marker positions" << markerPositions[0] << markerPositions[1]
            << markerPositions[2] << markerPositions[3]
            << "source browser marker spans" << pageMotion << "source motion ages (ms)" << sourceMotionAge
            << "browser motion ages (ms)" << motionAge << "recorders" << studio.recordState() << studio.backupRecordState()
            << "RTMP" << studio.streamState() << destinations.value(1).toMap().value("state").toString()
            << "SRT" << studio.srtState() << "Program frame counters" << studio.programFrameStats() << studio.notice();
        for (qsizetype index = 0; index < 2; ++index) {
            const auto destination = destinations.value(index).toMap();
            if (!destination.contains("videoFramesFromMux"))
                continue;
            qInfo() << "RTMP" << index + 1 << "video frames (encoded, queued, at mux, from mux)"
                    << destination.value("encodedVideoFrames").toLongLong()
                    << destination.value("queuedVideoFrames").toLongLong()
                    << destination.value("videoFramesAtMux").toLongLong()
                    << destination.value("videoFramesFromMux").toLongLong();
        }
    };
    const auto logCanvasMotion = [&] {
        // The source thumbnail samples the composed canvas before the Program mixer.
        std::array<std::array<int, 4>, 2> minimum, maximum;
        for (auto &positions : minimum) positions.fill(144);
        for (auto &positions : maximum) positions.fill(-1);
        QImage canvas;
        for (int sample = 0; sample < 24; ++sample) {
            hold(125);
            canvas = studio.inputThumbnail(productionCanvas);
            const std::array frames{canvas, lastMonitorFrame};
            for (size_t stage = 0; stage < frames.size(); ++stage) {
                for (size_t i = 0; i < markerOrigins.size(); ++i) {
                    const int position = markerPosition(frames[stage], markerOrigins[i]);
                    if (position < 0) continue;
                    minimum[stage][i] = std::min(minimum[stage][i], position);
                    maximum[stage][i] = std::max(maximum[stage][i], position);
                }
            }
        }
        for (size_t stage = 0; stage < maximum.size(); ++stage) {
            QList<int> spans;
            for (size_t i = 0; i < markerOrigins.size(); ++i)
                spans.append(maximum[stage][i] < 0 ? -1 : maximum[stage][i] - minimum[stage][i]);
            const char *stageName = stage == 0 ? "Canvas" : monitorProgram ? "Program" : "Preview";
            qInfo() << stageName << "marker spans at 640 pixels, blue/yellow/orange/purple" << spans;
        }
        canvas.save(QFileInfo(recording).dir().filePath("production-canvas.png"));
    };
    const bool shortCapture = seconds <= 60;
    const bool previewReady = wait([&] { return studio.preview() == productionCanvas && pictureReady(); }, 30000);
    // After a complete picture has been observed, keep the short capture for diagnostics.
    // The readiness checks still determine whether the rehearsal passed.
    const bool previewObserved = previewReady
        || (shortCapture && studio.preview() == productionCanvas && visible.isValid());
    if (previewObserved) {
        logStatus(previewReady ? "Production sources prewarmed in Preview"
                               : "Production Preview picture check failed before Take");
        if (!previewReady)
            lastMonitorFrame.save(QFileInfo(recording).dir().filePath("production-preview.png"));
        visible.invalidate();
        sampled.invalidate();
        for (auto &timer : motion)
            timer.invalidate();
        markerPositions.fill(-1);
        lastColors = {};
        lastMonitorFrame = {};
        sampledFrames = 0;
        monitorProgram = true;
        QElapsedTimer takeTime;
        takeTime.start();
        studio.take();
        qInfo() << "Production Take returned in ms" << takeTime.elapsed();
        if (qEnvironmentVariableIsSet("LIVEFORGE_TRACE_PRODUCTION_FLASH"))
            studio.observeProductionFlash(clips.front(), productionCanvas, tileScale / 100);
    }
    const bool programReady = previewObserved
        && wait([&] { return studio.program() == productionCanvas && pictureReady(); }, 18000);
    const bool programObserved = programReady
        || (previewObserved && shortCapture && studio.program() == productionCanvas && visible.isValid());
    if (!programObserved) {
        logStatus(previewObserved ? "Production Program picture did not start" : "Production Preview picture did not start");
        studio.dumpProductionGraphs();
        lastMonitorFrame.save(QFileInfo(recording).dir().filePath(previewObserved ? "production-program.png" : "production-preview.png"));
        logCanvasMotion();
        for (const auto &source : studio.mediaInputs()) {
            const auto input = source.toMap();
            qInfo().noquote() << input.value("name").toString() << input.value("state").toString()
                              << input.value("error").toString();
        }
        const int source = graphics.front();
        studio.watchInput(source);
        std::array<int, 3> minimum{1000, 1000, 1000};
        std::array<int, 3> maximum{-1, -1, -1};
        for (int sample = 0; sample < 32; ++sample) {
            hold(125);
            const std::array frames{studio.browserFrame(source), studio.inputThumbnail(source), studio.inputFrame(source)};
            for (size_t i = 0; i < frames.size(); ++i) {
                const auto &frame = frames[i];
                for (int x = 0; x < frame.width(); ++x) {
                    const auto color = frame.pixel(x, frame.height() / 24);
                    if (std::min({qRed(color), qGreen(color), qBlue(color)}) <= 210)
                        continue;
                    const int position = x * 1000 / frame.width();
                    minimum[i] = std::min(minimum[i], position);
                    maximum[i] = std::max(maximum[i], position);
                    break;
                }
            }
        }
        studio.watchInput(-1);
        QList<double> spans;
        for (size_t i = 0; i < maximum.size(); ++i)
            spans.append(maximum[i] < 0 ? -1 : (maximum[i] - minimum[i]) / 10.0);
        qInfo() << "Blue marker spans (% of width), browser, thumbnail, canvas feed" << spans;
        QObject::disconnect(picture);
        return false;
    }
    logStatus(programReady ? "Production sources visible and animated in Program"
                           : "Production Program picture check failed before recording");
    studio.recordTo(local(recording));
    studio.recordBackupTo(local(backup));
    studio.startRtmpDestination(0, primaryRtmp.toString(), {}, false);
    studio.startRtmpDestination(1, secondaryRtmp.toString(), {}, false);
    studio.sendSrt(srt.toString());
    const auto outputsActive = [&] {
        return studio.recordState() == "Recording" && studio.backupRecordState() == "Recording"
            && studio.streamState() == "Sending" && studio.rtmpDestinations().value(1).toMap().value("state").toString() == "Sending"
            && studio.srtState() == "Sending";
    };
    bool completed = false;
    bool pictureFailed = !previewReady || !programReady;
    QImage failedPicture = programReady ? QImage{} : lastMonitorFrame;
    if (wait(outputsActive, 20000)) {
        logStatus("Production overlap started");
        QEventLoop run;
        QTimer watchdog, checkpoint;
        watchdog.setInterval(250);
        checkpoint.setInterval(60000);
        const auto checkPicture = [&] {
            if (!pictureFailed && !pictureReady()) {
                pictureFailed = true;
                logStatus("Production picture check failed");
                failedPicture = lastMonitorFrame;
            }
        };
        QObject::connect(&watchdog, &QTimer::timeout, &run, [&] {
            checkPicture();
            // Preserve the rest of a short capture for cadence and A/V analysis.
            if (!outputsActive() || (pictureFailed && !shortCapture))
                run.quit();
        });
        QObject::connect(&checkpoint, &QTimer::timeout, &run, [&] { logStatus("Production overlap checkpoint"); });
        QTimer::singleShot(seconds * 1000, Qt::PreciseTimer, &run, [&] {
            checkPicture();
            completed = outputsActive();
            run.quit();
        });
        watchdog.start();
        checkpoint.start();
        run.exec();
    }
    logStatus(completed ? "Production overlap completed" : "Production overlap interrupted");
    if (!completed || pictureFailed) {
        const auto &image = failedPicture.isNull() ? lastMonitorFrame : failedPicture;
        image.save(QFileInfo(recording).dir().filePath("production-program.png"));
        logCanvasMotion();
    }
    QObject::disconnect(picture);
    studio.stopRtmpDestination(0);
    studio.stopRtmpDestination(1);
    studio.stopSrt();
    studio.stopRecording();
    studio.stopBackupRecording();
    const bool recordersClosed = wait([&] { return studio.recordState() == "Idle" && studio.backupRecordState() == "Idle"; }, 15000);
    // DOT serialization blocks the event loop that delivers new Chromium frames.
    studio.dumpProductionGraphs();
    return recordersClosed && completed && !pictureFailed;
}

bool verifyProductionAudio(Studio &studio, const QString &directory, const QString &media) {
    QDir().mkpath(directory); QDir out(directory);
    const auto check = [](bool ok, const char *name) { qInfo("%s %s", ok ? "PASS" : "FAIL", name); return ok; };
    LoudnessMeter meter;
    std::vector<float> stereo(48000 * 2);
    const auto tone = [&](double frequency, double phase, double amplitude) {
        for (size_t frame = 0; frame < stereo.size() / 2; ++frame) {
            const float sample = float(amplitude * std::sin(2.0 * std::acos(-1.0) * frequency * frame / 48000 + phase));
            stereo[2 * frame] = stereo[2 * frame + 1] = sample;
        }
    };
    tone(997, 0, 0.1);
    for (int second = 0; second < 4; ++second) meter.add(stereo.data(), stereo.size() / 2);
    const auto steady = meter.values();
    std::fill(stereo.begin(), stereo.end(), 0.0f);
    for (int second = 0; second < 8; ++second) meter.add(stereo.data(), stereo.size() / 2);
    const auto gated = meter.values();
    if (!check(std::abs(steady.value("integrated").toDouble() + 20.0) < 0.2
        && std::abs(steady.value("shortTerm").toDouble() + 20.0) < 0.2
        && std::abs(gated.value("integrated").toDouble() + 20.0) < 0.4
        && !gated.contains("shortTerm"), "Program loudness windows and silence gate")) return false;
    meter.reset();
    if (!check(meter.values().isEmpty(), "loudness reset")) return false;
    tone(12000, std::acos(-1.0) / 4, 0.8);
    meter.add(stereo.data(), stereo.size() / 2);
    if (!check(meter.values().value("truePeak", -100.0).toDouble() > -3.0
        && meter.values().value("truePeak", 100.0).toDouble() < -1.0, "inter-sample true peak")) return false;

    auto dry = render({}, 1000, .8, .2, out.filePath("bypass.f32"));
    auto eq = render({{"bypass", false}, {"eqEnabled", true}, {"eq2Db", -12.0}}, 1000, .8, .2, out.filePath("eq.f32"));
    auto comp = render({{"bypass", false}, {"compressorEnabled", true}, {"thresholdDb", -24.0}, {"ratio", 4.0}}, 1000, .8, .2, out.filePath("compressor.f32"));
    auto limit = render({{"bypass", false}, {"limiterEnabled", true}, {"ceilingDb", -6.0}}, 1000, 1.8, .45, out.filePath("limiter.f32"));
    auto gate = render({{"bypass", false}, {"gateEnabled", true}, {"gateThresholdDb", -20.0}}, 1000, .01, .0025, out.filePath("gate.f32"));
    auto bypass = render({{"bypass", true}, {"eqEnabled", true}, {"eq2Db", -12.0}, {"compressorEnabled", true}, {"limiterEnabled", true}}, 1000, .8, .2, out.filePath("bypass-all.f32"));
    if (!check(dry.size() == 192000 && peak(dry,0) > .79 && dry == bypass, "bit-exact initial bypass")) return false;
    const auto leftOnly = render({}, 1000, .8, .2, out.filePath("left-to-both.f32"), 5);
    const auto swap = render({}, 1000, .8, .2, out.filePath("swap.f32"), 6);
    const auto sum = render({}, 1000, .8, .2, out.filePath("sum-to-left.f32"), 3);
    if (!check(leftOnly.size() == dry.size() && swap.size() == dry.size() && sum.size() == dry.size()
        && std::abs(peak(leftOnly, 0) - .8) < .001 && std::abs(peak(leftOnly, 1) - .8) < .001
        && std::abs(peak(swap, 0) - .2) < .001 && std::abs(peak(swap, 1) - .8) < .001
        && std::abs(peak(sum, 0) - .5) < .001 && peak(sum, 1) == 0.0, "stereo channel matrix")) return false;
    if (!check(std::abs(20*std::log10(peak(eq,0)/peak(dry,0)) + 12) < .15, "parametric EQ center response")) return false;
    const double expected = -24 + (20*std::log10(.8) + 24) / 4;
    if (!check(std::abs(20*std::log10(peak(comp,0)) - expected) < 1.1 && std::abs(peak(comp,0)/peak(comp,1)-4) < .001, "compressor transfer and linked stereo")) return false;
    if (!check(limit.size() == dry.size() && *std::max_element(limit.begin(),limit.end()) <= std::pow(10,-6.0/20)+1e-6 && peak(limit,0) > .45, "limiter sample ceiling including attack")) return false;
    if (!check(gate.size() == dry.size() && peak(gate,0) < .0001, "gate attenuates quiet input")) return false;
    const int slot = studio.addAudioInput(QUrl::fromLocalFile(media));
    if (!check(slot >= 0, "audio source created")) return false;
    studio.configureInputAudio(slot, 1, false, false); studio.setInputLoop(slot, true); studio.playInput(slot, true);
    if (!check(wait([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > .01; }, 6000), "audio source receiving")) return false;
    const auto project = QUrl::fromLocalFile(out.filePath("processing.lfproject"));
    const auto original = studio.audioSettings();
    if (!check(!studio.configureAudioProcessing(slot, {{"ratio", 0}}) && !studio.configureAudioProcessing(slot, {{"eq2Hz", 24000}})
        && !studio.configureAudioProcessing(slot, {{"bypass", "false"}}) && studio.audioSettings() == original, "invalid changes rejected atomically")) return false;
    studio.configureAudioProcessing(slot, {{"bypass", false}, {"eqEnabled", true}, {"eq2Hz", 1000.0}, {"eq2Db", -12.0}});
    studio.configureAudioProcessing(-100, {{"bypass", false}, {"limiterEnabled", true}, {"ceilingDb", -12.0}});
    studio.saveProject(project);
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", true}});
    studio.openProject(project);
    if (!check(!studio.audioSettings().value(QString::number(slot)).toMap().value("processing").toMap().value("bypass").toBool()
        && studio.audioSettings().value("-100").toMap().value("processing").toMap().value("ceilingDb").toDouble() == -12, "source/master project restore")) return false;
    // A real Program recording verifies graph insertion and live changes across routes.
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", true}});
    studio.playInput(slot, true); hold(800);
    studio.recordTo(QUrl::fromLocalFile(out.filePath("processed-program.mkv")));
    if (!wait([&] { return studio.recordState() == "Recording"; }, 5000)) return false;
    hold(2000);
    studio.configureAudioProcessing(slot, {{"bypass", false}}); hold(2000);
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", false}, {"ceilingDb", -24.0}}); hold(2000);
    studio.configureAudioProcessing(-100, {{"bypass", true}}); hold(2000);
    studio.stopRecording();
    if (!wait([&] { return studio.recordState() == "Idle"; }, 8000)) return false;
    const auto liveMeter = studio.programLoudness();
    if (!check(liveMeter.contains("shortTerm") && liveMeter.contains("integrated")
               && liveMeter.value("truePeak", -100.0).toDouble() > -12.0, "meter receives the live Program mix"))
        return false;
    qInfo("PASS production audio graph and persistence; analyze processed-program-00000.mkv");
    return true;
}

bool verifyProductionComposition(Studio &studio, const QString &directory) {
    QDir().mkpath(directory); QDir out(directory);
    const auto check = [](bool ok, const char *name) { qInfo("%s %s", ok ? "PASS" : "FAIL", name); return ok; };
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    QFile file(out.filePath("swap.cube")); if (!file.open(QIODevice::WriteOnly)) return false;
    file.write("TITLE \"Red blue swap\"\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n");
    for (int b = 0; b < 2; ++b) for (int g = 0; g < 2; ++g) for (int r = 0; r < 2; ++r)
        file.write(QStringLiteral("%1 %2 %3\n").arg(b).arg(g).arg(r).toUtf8());
    file.close(); QString error; const auto cube = ColorLut::load(file.fileName(), error);
    if (!check(cube && std::abs(cube->sample(.2f,.4f,.6f)[0]-.6f)<1e-5f && std::abs(cube->sample(.2f,.4f,.6f)[2]-.2f)<1e-5f, "LUT axis order and trilinear interpolation")) return false;
    QFile bad(out.filePath("invalid.cube")); if (!bad.open(QIODevice::WriteOnly)) return false; bad.write("LUT_3D_SIZE 999\n0 0 0\n"); bad.close();
    if (!check(!ColorLut::load(bad.fileName(),error), "invalid LUT rejected")) return false;
    // Send an alpha gradient through the real GstVideoFilter, preserving stride and alpha.
    auto *pipeline = gst_parse_launch("appsrc name=source format=time caps=\"video/x-raw,format=BGRA,width=64,height=32,framerate=30/1\" ! lfcubelut name=lut ! appsink name=sink sync=false",nullptr);
    if (!pipeline) return false;
    auto *source = gst_bin_get_by_name(GST_BIN(pipeline),"source"), *sink = gst_bin_get_by_name(GST_BIN(pipeline),"sink"), *lut = gst_bin_get_by_name(GST_BIN(pipeline),"lut");
    ColorLut::configure(lut,cube); gst_element_set_state(pipeline,GST_STATE_PLAYING);
    auto *buffer = gst_buffer_new_allocate(nullptr,64*32*4,nullptr); GstMapInfo map;
    gst_buffer_map(buffer,&map,GST_MAP_WRITE);
    for (int i = 0; i < 64 * 32; ++i) {
        const int color = i / 4;
        map.data[4 * i] = guint8(color * 13);
        map.data[4 * i + 1] = guint8(color * 71);
        map.data[4 * i + 2] = guint8(color * 29);
        map.data[4 * i + 3] = guint8(i);
    }
    gst_buffer_unmap(buffer,&map); GST_BUFFER_PTS(buffer)=0; GST_BUFFER_DURATION(buffer)=GST_SECOND/30;
    gst_app_src_push_buffer(GST_APP_SRC(source),buffer); gst_app_src_end_of_stream(GST_APP_SRC(source));
    bool alpha = false;
    if (auto *sample=gst_app_sink_try_pull_sample(GST_APP_SINK(sink),3*GST_SECOND)) {
        if (gst_buffer_map(gst_sample_get_buffer(sample),&map,GST_MAP_READ)) {
            alpha=map.size==64*32*4;
            for (int i = 0; i < 64 * 32 && alpha; ++i) {
                const int color = i / 4;
                alpha = map.data[4 * i] == guint8(color * 29) && map.data[4 * i + 1] == guint8(color * 71)
                    && map.data[4 * i + 2] == guint8(color * 13) && map.data[4 * i + 3] == guint8(i);
            }
            gst_buffer_unmap(gst_sample_get_buffer(sample),&map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline,GST_STATE_NULL); gst_object_unref(source); gst_object_unref(sink); gst_object_unref(lut); gst_object_unref(pipeline);
    if (!check(alpha,"LUT output pixels and exact alpha preservation")) return false;
    QImage red(640,360,QImage::Format_ARGB32); red.fill(Qt::red); red.save(out.filePath("red.png"));
    const int image=studio.addMediaInput(local(out.filePath("red.png")));
    if (image<0) return false;
    studio.editScene(0); studio.configureScene(image,-1,40,0,0,100);
    QImage preview, program;
    auto connection=QObject::connect(&studio,&Studio::monitorFrame,&studio,[&](bool live,const QImage &frame){ (live?program:preview)=frame; });
    struct Disconnect { QMetaObject::Connection c; ~Disconnect(){QObject::disconnect(c);} } cleanup{connection};
    const auto blue=[](const QImage &frame){ if(frame.isNull()) return false; auto p=frame.pixelColor(frame.width()/2,frame.height()/2); return p.blue()>200 && p.red()<30; };
    const auto center = [&] {
        return preview.isNull() ? QColor{} : preview.pixelColor(preview.width() / 2, preview.height() / 2);
    };
    const bool ungraded = wait([&] { const auto pixel = center(); return pixel.red() > 200 && pixel.blue() < 30; }, 6000);
    if (!check(ungraded, "ungraded image in scene Preview")) {
        qWarning() << "Ungraded Preview" << studio.notice() << studio.preview() << studio.sceneEditorSlot()
                   << studio.mediaInputs() << center();
        return false;
    }
    if (!check(studio.configureLayerLut(0, local(file.fileName())) && wait([&] { return blue(preview); }, 6000),
               "scene LUT in Preview")) {
        qWarning() << "Graded Preview" << studio.notice() << studio.preview() << studio.sceneEditorSlot()
                   << studio.layerColors().value(0).toMap().value("lutPath") << studio.mediaInputs() << center();
        return false;
    }
    if (!check(!studio.configureLayerLut(0,local(bad.fileName())) && studio.layerColors()[0].toMap().value("lutPath").toString()==QFileInfo(file).absoluteFilePath(),"invalid LUT keeps previous grade")) return false;
    studio.configureLayerLut(0,local(file.fileName()),true); hold(250); studio.undoSceneEdit();
    if (!check(!studio.layerColors()[0].toMap().value("lutBypass").toBool(),"LUT undo")) return false;
    const auto project=local(out.filePath("lut.lfproject")); studio.saveProject(project);
    studio.configureLayerLut(0,{},false); studio.openProject(project);
    if (!check(wait([&] { return blue(preview) && !studio.layerColors()[0].toMap().value("lutPath").toString().isEmpty(); }, 6000),
               "relative LUT path and project restore")) {
        qWarning() << "Restored scene LUT" << studio.notice() << studio.preview() << studio.sceneEditorSlot()
                   << studio.layerColors().value(0).toMap().value("lutPath") << studio.mediaInputs()
                   << (preview.isNull() ? QColor{} : preview.pixelColor(preview.width() / 2, preview.height() / 2));
        return false;
    }
    studio.recordTo(local(out.filePath("graded-program.mkv")));
    if (!wait([&]{return studio.recordState()=="Recording";},5000)) return false;
    studio.take();
    if (!check(!studio.configureLayerLut(0,{},false) && wait([&]{return blue(program);},6000),"LUT output and on-air edit protection")) return false;
    hold(1600); studio.stopRecording();
    if (!wait([&]{return studio.recordState()=="Idle";},8000)) return false;
    studio.select(1); studio.take(); studio.editScene(0);
    studio.configureLayerLut(0,{},false); studio.configureScene(1,image,30,0,50,100);
    const int original=studio.sceneEditorSlot();
    const int target=studio.createScene(original);
    if (target<0) return false;
    studio.configureScene(1,image,30,100,50,100);
    studio.setTransitionStyle("merge"); studio.select(original); studio.take();
    studio.select(target);
    studio.recordTo(local(out.filePath("merge-program.mkv")));
    if (!wait([&]{return studio.recordState()=="Recording";},5000)) return false;
    const auto redAt = [&](double x) {
        if (program.isNull()) return false;
        const auto pixel = program.pixelColor(int(x * program.width()), program.height() / 2);
        return pixel.red() > 200 && pixel.blue() < 30;
    };
    if (!check(wait([&] {
        return studio.program() == original && redAt(.15) && !redAt(.5) && !preview.isNull()
            && preview.pixelColor(int(preview.width() * .85), preview.height() / 2).red() > 200;
    }, 5000), "merge starts with the two scene positions visible")) {
        preview.save(out.filePath("merge-preview-failure.png"));
        program.save(out.filePath("merge-program-failure.png"));
        qWarning() << "Merge prerequisites" << original << target << studio.program() << studio.preview()
                   << studio.scene() << studio.mediaInputs() << studio.notice();
        return false;
    }
    studio.take(2000);
    int midpointRed = 0;
    if (!check(wait([&] {
        if (studio.transitioning() && !program.isNull())
            midpointRed = std::max(midpointRed, program.pixelColor(program.width() / 2, program.height() / 2).red());
        return studio.transitioning() && redAt(.5);
    }, 2000), "merge moves corresponding layer through center")) {
        qWarning() << "Merge center maximum red" << midpointRed << studio.program() << studio.preview() << studio.notice();
        return false;
    }
    studio.take(); // Repeated TAKE must not disturb the transition.
    if (!check(studio.transitioning(),"repeated TAKE ignored during merge")) return false;
    if (!check(wait([&]{return !studio.transitioning();},3000) && studio.program()==target && studio.preview()==original,"merge completion swaps Preview and Program")) return false;
    hold(800); studio.stopRecording();
    if (!wait([&]{return studio.recordState()=="Idle";},8000)) return false;
    studio.saveProject(local(out.filePath("merge.lfproject")));
    studio.setTransitionStyle("fade"); studio.openProject(local(out.filePath("merge.lfproject")));
    if (!check(studio.transitionStyle()=="merge","merge preference and layer identities persist")) return false;
    return true;
}

bool verifyInputOverlays(Studio &studio, const QString &directory, const QString &media) {
    QDir().mkpath(directory); const QDir out(directory);
    const auto local=[](const QString &p){return QUrl::fromLocalFile(p);};
    const auto check=[](bool ok,const char *step){qInfo("%s %s",ok?"PASS":"FAIL",step);return ok;};
    QImage green(640,360,QImage::Format_ARGB32); green.fill(Qt::transparent);
    for(int y=30;y<100;++y) for(int x=30;x<140;++x) green.setPixelColor(x,y,Qt::green);
    green.save(out.filePath("corner.png"));
    const int graphic=studio.addMediaInput(local(out.filePath("corner.png")));
    const int video=studio.addMediaInput(local(media));
    if(graphic<0 || video<0) return false;
    studio.setInputLoop(video,true); studio.configureInputAudio(video,1,false,true);
    QImage program;
    auto connection=QObject::connect(&studio,&Studio::monitorFrame,&studio,[&](bool live,const QImage &frame){if(live) program=frame;});
    struct Disconnect {QMetaObject::Connection c; ~Disconnect(){QObject::disconnect(c);}} cleanup{connection};
    const auto pixel=[&](double x,double y){return program.isNull()?QColor{}:program.pixelColor(int(x*program.width()),int(y*program.height()));};
    studio.select(1); studio.take(); studio.select(0);
    if(!check(wait([&]{return studio.audioLevels().value(QString::number(video)).toDouble()>.05;},6000),"overlay video/audio ready")) return false;
    if(!check(studio.toggleInputOverlay(video,0) && wait([&]{return studio.overlayChannels()[0].toMap().value("liveSource").toInt()==video && pixel(.5,.5).red()>180;},5000),"input overlay reaches Program")) return false;
    if(!check(studio.program()==1 && studio.preview()==0,"overlay preserves Preview and Program selections")) return false;
    if(!check(studio.toggleInputOverlay(graphic,7) && wait([&]{return pixel(.1,.15).green()>200 && pixel(.5,.5).red()>180;},5000),"eight-channel stack preserves transparent pixels")) return false;
    if(!check(studio.assignInputOverlay(graphic,3) && !studio.assignInputOverlay(graphic,8),"preferred channel and invalid channel")) return false;
    const auto phase=[&](const QString &name) {
        studio.recordTo(local(out.filePath(name+".mkv")));
        if(!wait([&]{return studio.recordState()=="Recording";},6000)) return false;
        hold(1500); studio.stopRecording(); return wait([&]{return studio.recordState()=="Idle";},7000);
    };
    if(!phase("single")) return false;
    if(!check(studio.toggleInputOverlay(video,1) && wait([&]{return studio.overlayChannels()[1].toMap().value("liveSource").toInt()==video;},5000),"same input on two overlay channels")) return false;
    if(!phase("shared")) return false;
    studio.toggleInputOverlay(video,0); studio.toggleInputOverlay(video,1);
    if(!check(wait([&]{return pixel(.5,.5).red()<20 && pixel(.1,.15).green()>200;},5000),"removing a channel preserves the other overlay")) return false;
    if(!phase("hidden")) return false;
    studio.editScene(0); studio.configureScene(video,-1,40,0,0,100);
    const int scene=studio.sceneEditorSlot(); studio.select(0);
    if(!check(studio.toggleInputOverlay(scene,2) && wait([&]{return pixel(.5,.5).red()>180;},5000),"off-air scene activates as an overlay")) return false;
    studio.editScene(0);
    if(!check(!studio.sceneEditable(),"on-air overlay scene editing is protected")) return false;
    const auto project=local(out.filePath("overlay-inputs.lfproject")); studio.saveProject(project); studio.openProject(project);
    const auto restoredChannels=studio.overlayChannels();
    if(!check(studio.inputOverlayChannels().value(QString::number(graphic)).toInt()==3
        && std::none_of(restoredChannels.cbegin(),restoredChannels.cend(),[](const auto &v){return v.toMap().value("live").toBool();}),"preferred channel restores with outputs off")) return false;
    if(!check(studio.toggleInputOverlay(graphic) && wait([&]{return studio.overlayChannels()[3].toMap().value("liveSource").toInt()==graphic;},5000),"preferred overlay take after restore")) return false;
    studio.hideOverlayChannel(3); studio.toggleInputOverlay(graphic,4); studio.toggleInputOverlay(graphic,4); hold(300);
    return check(!studio.overlayChannels()[4].toMap().value("pending").toBool() && !studio.overlayChannels()[4].toMap().value("live").toBool(),"second press cancels a pending take");
}

bool verifyStinger(Studio &studio, const QString &directory, const QString &media) {
    QDir().mkpath(directory); const QDir out(directory);
    const auto local=[](const QString &p){return QUrl::fromLocalFile(p);};
    const auto check=[](bool ok,const char *step){qInfo("%s %s",ok?"PASS":"FAIL",step);return ok;};
    QImage still(640,360,QImage::Format_ARGB32);still.fill(Qt::red);still.save(out.filePath("red.png"));
    still.fill(Qt::blue);still.save(out.filePath("blue.png"));
    const int red=studio.addMediaInput(local(out.filePath("red.png"))),blue=studio.addMediaInput(local(out.filePath("blue.png")));
    if(red<0 || blue<0) return false;
    QImage program;auto connection=QObject::connect(&studio,&Studio::monitorFrame,&studio,[&](bool live,const QImage &frame){if(live) program=frame;});
    struct Disconnect {QMetaObject::Connection c;~Disconnect(){QObject::disconnect(c);}} cleanup{connection};
    const auto pixel=[&](double x,double y){return program.isNull()?QColor{}:program.pixelColor(int(program.width()*x),int(program.height()*y));};
    studio.select(red);studio.take();studio.select(blue);studio.setTransitionStyle("stinger");
    studio.take(500);
    if(!check(!studio.transitioning() && studio.program()==red,"unprepared stinger cannot TAKE")) return false;
    if(!check(studio.prepareStinger(local(media),1000,.5) && wait([&]{return studio.stinger().value("state").toString()!="Preparing";},32000)
        && studio.stinger().value("ready").toBool(),"stinger predecoded with bounded cache")) {qWarning()<<studio.stinger();return false;}
    const auto project=local(out.filePath("stinger.lfproject"));studio.saveProject(project);
    studio.recordTo(local(out.filePath("stinger-program.mkv")));
    if(!wait([&]{return studio.recordState()=="Recording";},6000)) return false;
    hold(600);studio.take(500);hold(800);
    if(!check(studio.transitioning() && pixel(.5,.5).green()>180 && pixel(.95,.95).red()>180,"stinger alpha and old picture before cut")) return false;
    studio.take();
    if(!check(studio.transitioning(),"repeated TAKE does not interrupt stinger")) return false;
    hold(550);
    if(!check(pixel(.5,.5).green()>180 && pixel(.95,.95).blue()>180,"stinger switches under animation at cut point")) return false;
    if(!check(wait([&]{return !studio.transitioning() && pixel(.5,.5).blue()>180;},4000)
        && studio.program()==blue && studio.preview()==red,"stinger completes Preview/Program swap")) return false;
    // Leave enough recorded silence for the 3.25–3.40 s audio verification window.
    hold(950);studio.stopRecording();if(!wait([&]{return studio.recordState()=="Idle";},7000))return false;
    studio.take(500);
    if(!check(wait([&]{return !studio.transitioning() && pixel(.5,.5).red()>180;},4000),"prepared stinger can be reused")) return false;
    studio.openProject(project);
    if(!check(studio.transitionStyle()=="stinger" && wait([&]{return studio.stinger().value("ready").toBool();},32000)
        && studio.stinger().value("cutMs").toInt()==1000 && studio.stinger().value("volume").toDouble()==.5,"stinger path timing and volume restore and prewarm"))return false;
    studio.clearStinger();return check(!studio.stinger().value("ready").toBool(),"stinger clear releases readiness");
}

bool verifyMotionTransitions(Studio &studio, const QString &directory) {
    QDir().mkpath(directory); const QDir out(directory);
    const auto local=[](const QString &p){return QUrl::fromLocalFile(p);};
    QImage image(640,360,QImage::Format_ARGB32);image.fill(Qt::red);image.save(out.filePath("red.png"));
    image.fill(Qt::blue);for(int y=0;y<360;++y)for(int x=0;x<320;++x)image.setPixelColor(x,y,Qt::green);image.save(out.filePath("split.png"));
    const int red=studio.addMediaInput(local(out.filePath("red.png"))),split=studio.addMediaInput(local(out.filePath("split.png")));
    if(red<0 || split<0)return false;
    QImage program, preview;
    const auto connection = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&](bool live, const QImage &frame) { (live ? program : preview) = frame; });
    struct Disconnect {QMetaObject::Connection c;~Disconnect(){QObject::disconnect(c);}} cleanup{connection};
    const auto pixel=[&](double x,double y){return program.isNull()?QColor{}:program.pixelColor(int(program.width()*x),int(program.height()*y));};
    for(const auto *style:{"slide","wipe","zoom","fly"}) {
        for(const auto *direction:{"left","right","up","down"}) {
            if(QByteArray(style)=="zoom" && QByteArray(direction)!="left")continue;
            studio.select(red);studio.take();if(!wait([&]{return pixel(.5,.5).red()>200;},5000))return false;
            preview = {};
            studio.select(split);
            if (!wait([&] {
                return !preview.isNull()
                    && preview.pixelColor(preview.width() / 4, preview.height() / 2).green() > 180
                    && preview.pixelColor(preview.width() * 3 / 4, preview.height() / 2).blue() > 180;
            }, 5000)) {
                qWarning("Split source did not reach Preview for %s %s", style, direction);
                return false;
            }
            studio.setTransitionStyle(style);studio.setTransitionDirection(direction);studio.take(1400);hold(620);
            const QByteArray motion(style), travel(direction);
            // Preview and Program monitors skip frames. Check for an actual mixed frame near midpoint.
            const bool visible = wait([&] {
                if (!studio.transitioning())
                    return false;
                if (motion == "slide" || motion == "wipe") {
                    if (travel == "left")
                        return pixel(.25, .5).red() > 180 && (motion == "slide" ? pixel(.75, .5).green() : pixel(.75, .5).blue()) > 180;
                    if (travel == "right")
                        return pixel(.75, .5).red() > 180 && (motion == "slide" ? pixel(.25, .5).blue() : pixel(.25, .5).green()) > 180;
                    if (travel == "up")
                        return pixel(.75, .25).red() > 180 && pixel(.75, .75).blue() > 180;
                    return pixel(.75, .75).red() > 180 && pixel(.75, .25).blue() > 180;
                }
                if (motion == "zoom")
                    return pixel(.05, .05).red() > 180 && pixel(.4, .5).green() > 70 && pixel(.6, .5).blue() > 70;
                const double x = travel == "left" ? .9 : travel == "right" ? .1 : .5;
                const double y = travel == "up" ? .9 : travel == "down" ? .1 : .5;
                const auto incoming = pixel(x, y);
                return (incoming.green() > 50 || incoming.blue() > 50) && pixel(1 - x, 1 - y).red() > 180;
            }, 250);
            program.save(out.filePath(QStringLiteral("%1-%2.png").arg(style,direction)));
            if(!visible){qWarning("FAIL %s %s midpoint",style,direction);return false;}
            studio.take();
            if(!studio.transitioning() || !wait([&]{return !studio.transitioning() && pixel(.25,.5).green()>180 && pixel(.75,.5).blue()>180;},3000))return false;
            if(studio.program()!=split || studio.preview()!=red)return false;
            qInfo("PASS %s %s midpoint, completion and swap",style,direction);
        }
    }
    const auto project=local(out.filePath("motion.lfproject"));studio.saveProject(project);studio.openProject(project);
    return studio.transitionStyle()=="fly" && studio.transitionDirection()=="down";
}

bool verifyAudioRoutes(Studio &studio, const QString &directory, const QStringList &media) {
    if (media.size()!=2) return false;
    QDir().mkpath(directory); QDir out(directory);
    const auto check=[](bool ok,const char *step){qInfo("%s %s",ok?"PASS":"FAIL",step);return ok;};
    const int first=studio.addMediaInput(QUrl::fromLocalFile(media[0]));
    const int second=studio.addMediaInput(QUrl::fromLocalFile(media[1]));
    if (first<0 || second<0) return false;
    qInfo() << "Audio routing fixture slots" << first << second;
    studio.setInputLoop(first,true); studio.setInputLoop(second,true);
    studio.configureInputAudio(second,.5,false,false);
    studio.setAuxiliarySend(first,true); studio.setAuxiliarySend(second,true); studio.setAuxiliaryExcludedSource(first);
    const auto project=QUrl::fromLocalFile(out.filePath("mix.liveforge"));
    studio.setBusSend(first, 7, true);
    studio.setBusPreFader(first, 7, true);
    studio.setBusLevel(first, 7, 0.6);
    studio.renameAudioBus(7, QStringLiteral("Production return"));
    studio.setProgramSend(second, false);
    studio.setAuxiliaryPreFader(second, true);
    studio.setInputChannelRoute(second, 2, true);
    studio.setInputChannelRoute(second, 3, false);
    studio.setAudioBusChannelRoute(0, 3, false);
    studio.setAudioBusChannelRoute(7, 0, false);
    studio.saveProject(project);
    studio.setAudioBusChannelRoute(0, 3, true);
    studio.setAudioBusChannelRoute(7, 0, true);
    studio.setProgramSend(second, true);
    studio.setAuxiliaryPreFader(second, false);
    studio.setInputChannelRoute(second, 2, false);
    studio.setInputChannelRoute(second, 3, true);
    studio.setBusSend(first, 7, false);
    studio.setBusPreFader(first, 7, false);
    studio.setBusLevel(first, 7, 1.0);
    studio.renameAudioBus(7, {});
    studio.openProject(project);
    const auto aux7 = studio.audioSettings().value(QString::number(first)).toMap()
                          .value("auxiliaryRoutes").toList().value(6).toMap();
    if (!check(aux7.value("preFader").toBool() && aux7.value("level").toDouble() == 0.6,
               "Aux 7 tap and level restored")) return false;
    const auto restored = studio.audioSettings().value(QString::number(second)).toMap();
    if (!check(restored.value("auxiliary").toBool() && !restored.value("program", true).toBool()
               && restored.value("auxiliaryPreFader").toBool() && restored.value("channelMatrix").toInt() == 5,
               "pre-fader Aux-only send and channel matrix survive project restore")) return false;
    studio.setProgramSend(second, true);
    studio.setAuxiliaryPreFader(second, false);
    studio.setInputChannelRoute(second, 2, false);
    studio.setInputChannelRoute(second, 3, true);
    if (!check(studio.auxiliaryExcludedSource()==first && studio.audioSettings().value(QString::number(second)).toMap().value("gain").toDouble()==.5,"audio routing project restore")) return false;
    studio.select(first); studio.take();
    if (!check(wait([&]{return studio.audioLevels().value(QString::number(first)).toDouble()>.2 && studio.audioLevels().value(QString::number(second)).toDouble()>.2;},6000),"both source meters")) return false;
    if (!check(studio.audioBusNames().value(7) == QStringLiteral("Production return"), "Aux 7 name restored")) return false;
    const auto busMatrices = studio.audioBusChannelMatrices();
    if (!check(busMatrices.value(0).toInt() == 1 && busMatrices.value(1).toInt() == AudioProcessing::identityMatrix
               && busMatrices.value(7).toInt() == 8, "independent Program and Aux 7 channel matrices restored"))
        return false;
    const auto recordPhase=[&](int phase, int bus = 1){
        studio.recordTo(QUrl::fromLocalFile(out.filePath(QStringLiteral("mix-%1.mkv").arg(phase))));
        studio.recordBackupBus(QUrl::fromLocalFile(out.filePath(QStringLiteral("aux-%1.mkv").arg(phase))), bus, 0);
        if (!wait([&]{return studio.recordState()=="Recording" && studio.backupRecordState()=="Recording";},7000)) return false;
        hold(1500); studio.stopRecording(); studio.stopBackupRecording();
        return wait([&]{return studio.recordState()=="Idle" && studio.backupRecordState()=="Idle";},9000);
    };
    if (!check(recordPhase(7, 7), "Program and Aux 7 recorded with different channel matrices")) return false;
    studio.setAudioBusChannelRoute(0, 3, true);
    if (!check(recordPhase(0),"Program and Aux baseline")) return false;
    studio.setAuxiliaryPreFader(second, true);
    studio.configureInputAudio(second,.5,true,false);
    if (!check(studio.probeMonitor(second) && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.3;},3000),"PFL hears muted source")) return false;
    if (!check(studio.probeMonitor(second,true) && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()<.01;},3000),"AFL respects mute")) return false;
    if (!check(recordPhase(1),"muted Program and Aux")) return false;
    studio.setAuxiliaryPreFader(second, false);
    studio.configureInputAudio(first,.25,false,true); studio.configureInputAudio(second,.5,false,false);
    if (!check(wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.3;},3000),"AFL follows unmute")) return false;
    if (!check(studio.probeAuxiliaryMonitor() && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.2;},3000),"Aux monitor")) return false;
    studio.stopListening();
    if (!check(recordPhase(2),"changed fader levels")) return false;
    studio.select(1); studio.take();
    if (!check(recordPhase(3),"Follow video cut")) return false;
    studio.setProgramSend(second, false);
    if (!check(recordPhase(4), "Aux-only input while Program records")) return false;
    studio.setAuxiliaryPreFader(second, true);
    studio.configureInputAudio(second, 0.0, false, false);
    studio.setInputChannelRoute(second, 3, false);
    if (!check(recordPhase(5), "pre-fader Aux 1 sends only left audio at zero source fader")) return false;
    if (!check(recordPhase(6, 7), "Recorder B takes restored pre-fader Aux 7 route at independent level"))
        return false;
    const auto auxOne = out.filePath("device-aux1.pcm");
    const auto auxSeven = out.filePath("device-aux7.pcm");
    if (!check(studio.probeBusDeviceRoute(1, auxOne) && studio.probeBusDeviceRoute(7, auxSeven)
               && !studio.probeBusDeviceRoute(0, auxOne), "separate bus outputs with duplicate-device rejection"))
        return false;
    constexpr qint64 halfSecond = 48000 * 2 * sizeof(qint16) / 2;
    if (!check(wait([&] { return QFileInfo(auxOne).size() >= 2 * halfSecond
                               && QFileInfo(auxSeven).size() >= 2 * halfSecond; }, 4000), "both bus device taps deliver PCM"))
        return false;
    studio.stopBusDeviceRoute(1);
    const auto stoppedAt = QFileInfo(auxOne).size();
    const auto continuingAt = QFileInfo(auxSeven).size();
    const bool independent = wait([&] { return QFileInfo(auxSeven).size() >= continuingAt + halfSecond; }, 3000)
        && QFileInfo(auxOne).size() == stoppedAt;
    studio.stopBusDeviceRoute(7);
    return check(independent, "stopping one bus output keeps the other running");
}
