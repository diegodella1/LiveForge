#include "core/input_framing.h"
#include "automation_script.h"
#include "about_info.h"
#include "production_checks.h"
#include "core/encoder_preflight.h"
#include "core/media_caps.h"
#include "core/portable_project.h"
#include "core/studio.h"
#include "core/video_delay.h"
#include "keyboard_bindings.h"
#include "remote_control.h"
#include "ptz_control.h"

#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QBackingStore>
#include <QScreen>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QPainter>
#include <QFileInfo>
#include <QSettings>
#include <QKeyEvent>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>

class StartupScreen : public QWindow {
    QBackingStore backing_{this};
    QString stage_ = QStringLiteral("Loading media components…");
public:
    StartupScreen() {
        setFlags(Qt::SplashScreen); setTitle(QStringLiteral("LiveForge · Loading")); resize(520, 260);
        const auto area = QGuiApplication::primaryScreen()->availableGeometry();
        setPosition(area.center() - QPoint(width()/2, height()/2)); show();
    }
    void paint() {
        if (!isExposed()) return;
        backing_.resize(size()); backing_.beginPaint(QRect(QPoint(), size()));
        QPainter p(backing_.paintDevice()); p.fillRect(0, 0, width(), height(), QColor("#141c18"));
        p.setPen(QColor("#a6e8ca")); QFont font = p.font(); font.setPixelSize(38); font.setBold(true); p.setFont(font);
        p.drawText(QRect(24, 40, width()-48, 70), Qt::AlignCenter, QStringLiteral("LiveForge"));
        font.setPixelSize(14); font.setBold(false); p.setFont(font); p.setPen(QColor("#e0e7e2"));
        p.drawText(QRect(24, 122, width()-48, 60), Qt::AlignCenter, stage_);
        p.fillRect(60, 210, width()-120, 3, QColor("#a6e8ca")); p.end();
        backing_.endPaint(); backing_.flush(QRect(QPoint(), size()));
    }
    void stage(const QString &text) { stage_ = text; QCoreApplication::processEvents(); paint(); }
    void exposeEvent(QExposeEvent *) override { paint(); }
};

class VideoMonitor : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(bool program READ program WRITE setProgram NOTIFY programChanged)
    Q_PROPERTY(bool fullResolution MEMBER fullResolution_)
    Q_PROPERTY(bool thumbnail MEMBER thumbnail_)
    Q_PROPERTY(bool showTransparency MEMBER showTransparency_)
    Q_PROPERTY(bool matte MEMBER matte_)
    Q_PROPERTY(Scope scope READ scope WRITE setScope NOTIFY scopeChanged)
    Q_PROPERTY(bool hasPicture READ hasPicture NOTIFY pictureChanged)
public:
    enum Scope { Picture, Histogram, Waveform, Vectorscope };
    Q_ENUM(Scope)
    explicit VideoMonitor(QQuickItem *parent = nullptr) : QQuickPaintedItem(parent) {}

    bool showTransparency_ = false;

    bool hasPicture() const { return !image_.isNull(); }
    bool program() const { return program_; }
    Scope scope() const { return scope_; }

    void setProgram(bool program)
    {
        if (program_ == program)
            return;
        program_ = program;
        if (scope_ != Picture)
            resetScope();
        emit programChanged();
    }

    void setScope(Scope scope)
    {
        if (scope_ == scope)
            return;
        scope_ = scope;
        resetScope();
        emit scopeChanged();
    }

    Q_INVOKABLE void refreshThumbnail(int slot)
    {
        if (!studio_ || !thumbnail_)
            return;
        auto picture = studio_->inputThumbnail(slot);
        if (picture.isNull())
            return;
        const bool first = image_.isNull();
        image_ = std::move(picture);
        if (first)
            emit pictureChanged();
        update();
    }

    Q_INVOKABLE void clearThumbnail()
    {
        if (!thumbnail_ || image_.isNull())
            return;
        image_ = {};
        emit pictureChanged();
        update();
    }

    Q_INVOKABLE void refreshInput(int slot)
    {
        if (!studio_ || !thumbnail_) return;
        auto picture = studio_->inputFrame(slot);
        if (picture.isNull()) return;
        image_ = std::move(picture); emit pictureChanged(); update();
    }

    Q_INVOKABLE void refreshBrowser(int slot)
    {
        if (!studio_ || !thumbnail_)
            return;
        image_ = studio_->browserFrame(slot);
        emit pictureChanged();
        update();
    }

signals:
    void pictureChanged();
    void programChanged();
    void scopeChanged();

public:

    void componentComplete() override
    {
        QQuickPaintedItem::componentComplete();
        auto *studio = qobject_cast<Studio *>(qmlContext(this)->contextProperty("studio").value<QObject *>());
        studio_ = studio;
        if (studio && matte_) {
            connect(studio, &Studio::layerMatteFrame, this, [this](const QImage &image) {
                const bool availabilityChanged = image_.isNull() != image.isNull();
                image_ = image;
                if (availabilityChanged)
                    emit pictureChanged();
                update();
            });
            return;
        }
        if (thumbnail_)
            return;
        if (studio) {
            if (fullResolution_) {
                connect(studio, &Studio::programDisplayFrame, this, [this](const QImage &image) {
                    if (program_) { image_ = image; update(); }
                });
                connect(studio, &Studio::previewDisplayFrame, this, [this](const QImage &image) {
                    if (!program_) { image_ = image; update(); }
                });
            } else {
                connect(studio, &Studio::monitorFrame, this, [this](bool program, const QImage &image) {
                    if (program == program_) {
                        if (scope_ != Picture)
                            updateScope(image);
                        else {
                            image_ = image;
                            update();
                        }
                    }
                });
            }
            if (!program_ && scope_ == Picture) {
                connect(studio, &Studio::graphicPreview, this, [this](const QImage &image) {
                    graphic_ = image;
                    update();
                });
                connect(studio, &Studio::channelOverlayPreview, this, [this](const QImage &image) {
                    channelOverlay_ = image;
                    update();
                });
            }
        }
    }

    void paint(QPainter *painter) override
    {
        painter->fillRect(boundingRect(), QColor("#101216"));
        if (scope_ == Histogram) {
            const qreal barWidth = width() / histogramBins_.size();
            painter->setPen(QColor("#343d36"));
            for (int mark = 1; mark < 4; ++mark) {
                const qreal x = width() * mark / 4;
                painter->drawLine(QPointF(x, 0), QPointF(x, height()));
            }
            const int peak = *std::max_element(histogramBins_.cbegin(), histogramBins_.cend());
            if (peak > 0) {
                for (std::size_t index = 0; index < histogramBins_.size(); ++index) {
                    const auto barHeight = height() * histogramBins_[index] / peak;
                    painter->fillRect(QRectF(index * barWidth, height() - barHeight,
                                             qMax(1.0, barWidth - 1), barHeight), QColor("#a6e8ca"));
                }
            }
            return;
        }
        if (scope_ != Picture) {
            paintScope(painter);
            return;
        }
        if (!image_.isNull()) {
            const auto size = QSizeF(image_.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio);
            const QRectF area((width() - size.width()) / 2, (height() - size.height()) / 2,
                              size.width(), size.height());
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            if (showTransparency_) {
                static const QBrush checker([] {
                    QImage tile(24, 24, QImage::Format_RGB32);
                    tile.fill(QColor("#404448"));
                    QPainter pattern(&tile);
                    pattern.fillRect(0, 0, 12, 12, QColor("#323539"));
                    pattern.fillRect(12, 12, 12, 12, QColor("#323539"));
                    pattern.end();
                    return tile;
                }());
                painter->fillRect(area, checker);
            }
            painter->drawImage(area, image_);
            if (!graphic_.isNull())
                painter->drawImage(area, graphic_);
            if (!channelOverlay_.isNull())
                painter->drawImage(area, channelOverlay_);
        }
    }

private:
    void resetScope()
    {
        scopeSample_.invalidate();
        histogramBins_.fill(0);
        scopeTrace_ = {};
        update();
    }

    static double luma(QRgb pixel)
    {
        return 0.2126 * qRed(pixel) + 0.7152 * qGreen(pixel) + 0.0722 * qBlue(pixel);
    }

    static QPoint chroma(QRgb pixel, double y, int grid)
    {
        const double cb = (qBlue(pixel) - y) / (1.8556 * 255);
        const double cr = (qRed(pixel) - y) / (1.5748 * 255);
        return {qRound((0.5 + cb) * (grid - 1)), qRound((0.5 - cr) * (grid - 1))};
    }

    void updateScope(const QImage &image)
    {
        if (image.isNull() || (scopeSample_.isValid() && !scopeSample_.hasExpired(200)))
            return;
        scopeSample_.start();
        histogramBins_.fill(0);
        const int columns = qMin(image.width(), 192);
        const int rows = qMin(image.height(), 108);
        const bool vector = scope_ == Vectorscope;
        if (scope_ != Histogram) {
            scopeTrace_ = QImage(vector ? vectorGrid : columns, vector ? vectorGrid : 128, QImage::Format_ARGB32);
            scopeTrace_.fill(Qt::transparent);
        }
        for (int rowIndex = 0; rowIndex < rows; ++rowIndex) {
            const int y = rowIndex * image.height() / rows;
            const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int column = 0; column < columns; ++column) {
                const auto pixel = row[column * image.width() / columns];
                const auto level = luma(pixel);
                if (scope_ == Histogram) {
                    ++histogramBins_[qRound(level) / 4];
                } else {
                    const auto point = vector ? chroma(pixel, level, vectorGrid)
                                              : QPoint(column, 127 - qRound(level * 127 / 255));
                    auto *trace = reinterpret_cast<QRgb *>(scopeTrace_.scanLine(point.y()));
                    const int alpha = qAlpha(trace[point.x()]);
                    trace[point.x()] = qRgba(166, 232, 202, alpha ? qMin(255, alpha + 8) : 96);
                }
            }
        }
        update();
    }

    void paintScope(QPainter *painter) const
    {
        if (scope_ == Vectorscope) {
            const qreal side = qMin(width() - 36, height() - 20);
            if (side <= 0)
                return;
            const QRectF plot((width() - side) / 2, (height() - side) / 2, side, side);
            const auto center = plot.center();
            painter->setPen(QColor("#343d36"));
            painter->drawEllipse(plot);
            painter->drawLine(QPointF(plot.left(), center.y()), QPointF(plot.right(), center.y()));
            painter->drawLine(QPointF(center.x(), plot.top()), QPointF(center.x(), plot.bottom()));
            painter->drawImage(plot, scopeTrace_);
            painter->setPen(QColor("#b7c5be"));
            painter->drawText(QPointF(plot.right() + 4, center.y() + 4), QStringLiteral("Cb"));
            painter->drawText(QPointF(center.x() + 4, plot.top() + 4), QStringLiteral("Cr"));
            return;
        }
        const QRectF plot = boundingRect().adjusted(35, 10, -8, -10);
        for (int mark = 0; mark <= 4; ++mark) {
            const auto y = plot.top() + plot.height() * mark / 4;
            painter->setPen(QColor("#343d36"));
            painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter->setPen(QColor("#b7c5be"));
            painter->drawText(QRectF(0, y - 8, 30, 16), Qt::AlignRight | Qt::AlignVCenter,
                              QString::number(100 - mark * 25));
        }
        painter->drawImage(plot, scopeTrace_);
    }

    static constexpr int vectorGrid = 144;
    bool program_ = false;
    bool fullResolution_ = false;
    bool thumbnail_ = false;
    bool matte_ = false;
    Scope scope_ = Picture;
    std::array<int, 64> histogramBins_{};
    QImage scopeTrace_;
    QElapsedTimer scopeSample_;
    Studio *studio_ = nullptr;
    QImage image_;
    QImage graphic_;
    QImage channelOverlay_;
};

static bool waitFor(const auto &condition, int timeout)
{
    QEventLoop loop;
    QTimer check;
    check.setInterval(25);
    QObject::connect(&check, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    if (!condition()) {
        check.start();
        loop.exec();
    }
    return condition();
}

bool verifyNdiOutput(Studio &studio, const QString &name, const QUrl &recording, const QUrl &auxiliary,
                     bool internalRoute)
{
    if (!studio.ndiOutputAvailable() || !recording.isLocalFile())
        return false;
    int bus = 0;
    if (!auxiliary.isEmpty()) {
        bus = LiveForgeMedia::auxiliaryBusCount;
        const auto source = studio.addAudioInput(auxiliary);
        if (source < 0)
            return false;
        studio.setProgramSend(source, false);
        studio.setBusSend(source, bus, true);
        studio.playMediaInput(source, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(source)).toDouble() > 0.02; }, 5000))
            return false;
    }
    studio.setTone(true);
    studio.select(0);
    studio.take(false);
    const QTemporaryDir fixtures;
    const int route = internalRoute ? 2 : -1;
    if (internalRoute) {
        QImage picture(640, 360, QImage::Format_RGB32);
        picture.fill(Qt::green);
        const auto file = fixtures.filePath("ndi-route.png");
        const int input = fixtures.isValid() && picture.save(file) ? studio.addMediaInput(QUrl::fromLocalFile(file)) : -1;
        if (input < 0 || !studio.configureInternalRoute(route, "Rehearsal NDI", studio.mediaInput(input)->id, bus))
            return false;
    }
    studio.recordTo(recording);
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 5000))
        return false;
    studio.startNdiOutput(name, internalRoute ? 0 : bus, route);
    if (!waitFor([&] { return studio.ndiOutput_ && !studio.ndiOpening_.isValid(); }, 6000))
        return false;
    if (internalRoute && (!studio.internalRouteInUse(route)
        || studio.configureInternalRoute(route, "", QStringLiteral("program"), 0)))
        return false;
    waitFor([] { return false; }, 2200);
    if (!studio.ndiOutput_)
        return false;

    auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_WRITE, "simulated NDI output fault");
    gst_element_post_message(studio.ndiOutput_, gst_message_new_error(GST_OBJECT(studio.ndiOutput_), error, nullptr));
    g_error_free(error);
    if (!waitFor([&] { return studio.ndiOutputState().isEmpty(); }, 2000)
        || !studio.notice().contains(QLatin1String("simulated NDI output fault")) || studio.recordState() != "Recording")
        return false;
    if (internalRoute && (studio.internalRouteInUse(route)
        || !studio.configureInternalRoute(route, "", QStringLiteral("program"), 0)))
        return false;
    waitFor([] { return false; }, 1800);
    studio.stopRecording();
    if (!waitFor([&] { return studio.recordState() == "Idle"; }, 6000))
        return false;
    qInfo("PASS NDI output start, selectable audio bus and failure isolation during Program recording");
    return true;
}

static bool probeAudioPlugin(Studio &studio, const QUrl &bundle, const QUrl &recording)
{
    if (!studio.audioPluginAvailable() || !recording.isLocalFile())
        return false;
    studio.setTone(true);
    studio.recordTo(recording);
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4500))
        return false;
    waitFor([] { return false; }, 1400);

    const auto uri = QStringLiteral("urn:liveforge:test:stereo-gain");
    studio.startAudioPlugin(bundle, uri);
    if (!waitFor([&] { return studio.audioPluginStatus() == "Plugin active"; }, 4000)) {
        qWarning().noquote() << studio.audioPluginStatus();
        return false;
    }
    std::puts("LV2_ACTIVE");
    std::fflush(stdout);
    if (!waitFor([&] { return studio.audioPluginStatus().contains("exited"); }, 12000)
        || studio.recordState() != "Recording")
        return false;
    waitFor([] { return false; }, 1400);

    studio.startAudioPlugin(bundle, uri);
    if (!waitFor([&] { return studio.audioPluginStatus() == "Plugin active"; }, 4000))
        return false;
    waitFor([] { return false; }, 1400);
    studio.stopAudioPlugin();
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 6000);
}

static bool probeStudioProfile(Studio &studio)
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return false;
    const auto path = dir.filePath("studio.lfprofile");
    const auto url = QUrl::fromLocalFile(path);
    KeyboardBindings bindings(studio);
    if (!bindings.assign(2, Qt::Key_F9, Qt::NoModifier).isEmpty()
        || !bindings.writeStudioProfile(url).isEmpty() || !bindings.restoreDefaults().isEmpty()
        || !bindings.readStudioProfile(url).isEmpty())
        return false;
    const auto configured = bindings.actions();
    if (configured[2].toMap().value("sequence").toString() != "F9")
        return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    auto profile = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    auto write = [&] {
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        const auto bytes = QJsonDocument(profile).toJson();
        const bool written = file.write(bytes) == bytes.size() && file.flush();
        file.close();
        return written;
    };
    const auto originalAssignments = studio.cameraAssignments();
    auto cameras = profile.value("cameras").toArray();
    auto unavailable = cameras[0].toObject();
    unavailable.insert("videoId", "fixture:unavailable-camera");
    unavailable.insert("videoName", "Fixture missing camera");
    cameras[0] = unavailable;
    profile.insert("cameras", cameras);
    profile.insert("monitor", QJsonObject{{"id", "fixture:unavailable-monitor"}, {"name", "Fixture missing monitor"}});
    profile.insert("shortcuts", QJsonObject{{"fade", "F10"}});
    profile.insert("version", 999);
    if (!write() || bindings.readStudioProfile(url).isEmpty() || bindings.actions() != configured
        || studio.cameraAssignments() != originalAssignments)
        return false;

    profile.insert("version", 1);
    if (!write())
        return false;
    const auto issue = bindings.readStudioProfile(url);
    const auto restored = bindings.actions();
    return issue.contains("Fixture missing camera") && issue.contains("Fixture missing monitor")
        && studio.cameraAssignments()[0].toMap().value("videoId").toString() == "fixture:unavailable-camera"
        && restored[1].toMap().value("sequence").toString() == "F10"
        && restored[2].toMap().value("sequence").toString().isEmpty();
}

static bool openPortableFixture(Studio &studio, const QDir &folder)
{
    studio.openPortableProject(QUrl::fromLocalFile(folder.absolutePath()));
    if (!waitFor([&] { return studio.projectName() == QStringLiteral("project"); }, 5000))
        return false;
    const auto assets = studio.portableProjectAssets();
    const auto media = studio.mediaInputs();
    const auto missing = std::count_if(media.cbegin(), media.cend(), [](const QVariant &entry) {
        return entry.toMap().value("state").toString() == QStringLiteral("Missing");
    });
    return media.size() == 3 && missing == 2 && assets.size() == 1 && !studio.rundownArmed()
        && QFileInfo(assets.first()).fileName().endsWith(QStringLiteral("-included.png"))
        && QFileInfo(assets.first()).canonicalPath() == QFileInfo(folder.filePath(QStringLiteral("assets"))).canonicalFilePath();
}

static bool probePortableProject(Studio &studio, const QString &fixtureDirectory)
{
    const auto fail = [](const char *check) {
        std::fprintf(stderr, "Portable project check failed: %s\n", check);
        return false;
    };
    QTemporaryDir workspace;
    if (!workspace.isValid())
        return fail("create fixture directory");
    QDir directory(workspace.path());
    const auto sourceProject = QUrl::fromLocalFile(directory.filePath(QStringLiteral("source.lfproject")));
    studio.saveProject(sourceProject);
    if (!studio.hasProject())
        return fail("save the source project");
    const auto included = directory.filePath(QStringLiteral("included.png"));
    const auto omitted = directory.filePath(QStringLiteral("omitted.png"));
    QImage slate(24, 24, QImage::Format_ARGB32);
    slate.fill(Qt::blue);
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    if (!slate.save(included) || !slate.save(omitted)
        || studio.addMediaInput(local(included), false) < 0 || studio.addMediaInput(local(omitted), false) < 0
        || studio.addNetworkInput(QUrl(QStringLiteral("https://example.invalid/live.m3u8?token=fixture-private")), false) < 0)
        return fail("prepare local and remote media inputs");
    const auto originalProject = studio.projectName();
    if (studio.portableProjectAssets().size() != 2)
        return fail("list the local assets");
    studio.setRundownArmed(true);
    studio.exportPortableProject(local(directory.absolutePath()), {included});
    QStringList packages;
    if (!waitFor([&] {
            packages = directory.entryList({QStringLiteral("LiveForge-Project-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
            return packages.size() == 1;
        }, 5000) || studio.projectName() != originalProject || !studio.rundownArmed()
        || !directory.rename(packages.first(), QStringLiteral("relocated")))
        return fail("export and relocate the folder without changing the original");

    const QDir relocated(directory.filePath(QStringLiteral("relocated")));
    QFile manifestFile(relocated.filePath(QStringLiteral("manifest.json")));
    QFile portableProject(relocated.filePath(QStringLiteral("project.lfproject")));
    if (!manifestFile.open(QIODevice::ReadOnly) || !portableProject.open(QIODevice::ReadOnly))
        return fail("read the relocated manifest and project");
    const auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    const auto projectBytes = portableProject.readAll();
    portableProject.close();
    const auto armed = QJsonDocument::fromJson(projectBytes).object().value("rundown").toObject().value("armed");
    const auto assets = manifest.value("assets").toArray();
    if (assets.size() != 1 || manifest.value("omittedAssets").toArray().size() != 2
        || armed != QJsonValue(false) || projectBytes.contains("fixture-private") || projectBytes.contains("example.invalid"))
        return fail("export only selected assets, remove the URL, and disarm the schedule");
    const auto copied = assets.first().toObject();
    QFile bundledAsset(relocated.filePath(copied.value("path").toString()));
    if (!bundledAsset.open(QIODevice::ReadOnly)
        || QCryptographicHash::hash(bundledAsset.readAll(), QCryptographicHash::Sha256).toHex() != copied.value("sha256").toString().toLatin1())
        return fail("check the selected asset hash");
    bundledAsset.close();
    if (!openPortableFixture(studio, relocated))
        return fail("restore the moved media, placeholders and disarmed schedule");

    if (!fixtureDirectory.isEmpty()) {
        const QDir fixture(fixtureDirectory);
        if (!fixture.mkpath(QStringLiteral("assets")))
            return fail("create the cross-platform fixture directory");
        for (const auto &name : {QStringLiteral("manifest.json"), QStringLiteral("project.lfproject"), copied.value("path").toString()}) {
            if (!QFile::copy(relocated.filePath(name), fixture.filePath(name)))
                return fail("save the cross-platform fixture");
        }
    }

    // An escaping asset path cannot use the hash of a matching file outside the package.
    manifestFile.close();
    auto escapingAsset = copied;
    escapingAsset.insert("path", "../included.png");
    auto changedManifest = manifest;
    changedManifest.insert("assets", QJsonArray{escapingAsset});
    const auto replaceManifest = [&](const QJsonObject &value) {
        if (!manifestFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        const auto bytes = QJsonDocument(value).toJson();
        const bool written = manifestFile.write(bytes) == bytes.size();
        manifestFile.close();
        return written;
    };
    if (!replaceManifest(changedManifest) || !PortableProject::validate(local(relocated.absolutePath()), 4 * 1024 * 1024).first.isEmpty()
        || !replaceManifest(manifest))
        return fail("reject a path outside the portable project");
    if (!bundledAsset.open(QIODevice::ReadWrite) || bundledAsset.write("X", 1) != 1)
        return fail("alter the copied fixture");
    bundledAsset.close();
    return PortableProject::validate(local(relocated.absolutePath()), 4 * 1024 * 1024).first.isEmpty()
        || fail("reject an asset with a different hash");
}

static QQuickItem *findVisualItem(QQuickItem *root, const QString &name)
{
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *item = findVisualItem(child, name))
            return item;
    }
    return nullptr;
}

static bool probeMediaCatalog(Studio &studio, const QUrl &fixture, const QUrl &project)
{
    constexpr int entryCount = 1000;
    QElapsedTimer elapsed;
    elapsed.start();
    int last = -1;
    for (int i = 0; i < entryCount; ++i) {
        last = studio.addMediaInput(fixture, false);
        if (last < 0) {
            qWarning() << "Catalog stopped after" << i << "entries" << studio.notice();
            return false;
        }
    }
    const auto importMs = elapsed.restart();
    if (studio.addMediaInput(fixture, false) >= 0)
        return false;
    studio.renameMediaInput(last, QStringLiteral("Last catalog entry"));
    const auto id = studio.mediaInputs().last().toMap().value("id");
    if (!studio.setMediaInputLoaded(last, true))
        return false;
    studio.saveProject(project);
    const auto bytes = QFileInfo(project.toLocalFile()).size();
    if (bytes <= 0)
        return false;
    studio.removeMediaInput(last);
    elapsed.restart();
    studio.openProject(project);
    const auto reopenMs = elapsed.elapsed();
    const auto restored = studio.mediaInputs();
    if (restored.size() != entryCount)
        return false;
    const auto active = std::count_if(restored.cbegin(), restored.cend(), [](const auto &entry) {
        return entry.toMap().value("loaded").toBool();
    });
    const auto lastEntry = restored.last().toMap();
    if (active != 1 || lastEntry.value("id") != id || lastEntry.value("slot").toInt() != last
        || lastEntry.value("name").toString() != "Last catalog entry"
        || !waitFor([&] { return !studio.inputThumbnail(last).isNull(); }, 5000)) {
        qWarning() << "Catalog reload failed" << active << lastEntry << studio.notice();
        return false;
    }
    if (!studio.thumbnailRunning(last) || !waitFor([&] { return !studio.thumbnailRunning(last); }, 3500)
        || !waitFor([&] { return !studio.inputThumbnail(last).isNull() && studio.thumbnailRunning(last); }, 1000)) {
        qWarning() << "Catalog thumbnail did not suspend and resume on demand";
        return false;
    }
    qInfo() << "PASS catalog thumbnail suspends and resumes on demand";
    qInfo() << "PASS media catalog" << restored.size() << "entries" << active << "loaded"
            << "import ms" << importMs << "reopen ms" << reopenMs << "project bytes" << bytes;
    return true;
}

static QQuickItem *inputSettingsButton(QObject *root, int slot)
{
    auto *window = qobject_cast<QQuickWindow *>(root);
    QQuickItem *button = nullptr;
    if (window)
        waitFor([&] {
            button = findVisualItem(window->contentItem(), QStringLiteral("liveforgeTileSettings") + QString::number(slot));
            return button && button->isVisible();
        }, 2000);
    return button;
}

static bool probeInputTiles(Studio &studio, QQuickWindow &window, const QString &imagePath)
{
    qInfo("Input desk: opening fixture");
    const auto fail = [&](const char *step) {
        std::fprintf(stderr, "Input desk check failed at %s.\n", step);
        window.grabWindow().save(QFileInfo(imagePath).dir().filePath("failed-input-desk.png"));
        return false;
    };
    window.resize(1366, 768);
    const int slot = studio.addMediaInput(QUrl::fromLocalFile(imagePath));
    if (slot < 0)
        return fail("media import");
    qInfo("Input desk: checking tabs");
    auto *root = window.contentItem();
    const auto suffix = QString::number(slot);
    const auto find = [root](const QString &name) { return findVisualItem(root, name); };
    const auto picture = [&](const QString &key) {
        const auto *item = find(QStringLiteral("liveforgeInputThumbnail") + key);
        return item && item->property("hasPicture").toBool();
    };
    auto *tabs = find(QStringLiteral("liveforgeInputTabs"));
    if (!tabs || !tabs->setProperty("currentIndex", 4)
        || !waitFor([&] { return find(QStringLiteral("liveforgeInputTile5"))
                             && !find(QStringLiteral("liveforgeInputTile0")); }, 2000)
        || !tabs->setProperty("currentIndex", 0))
        return fail("input tabs");
    qInfo("Input desk: checking thumbnails");
    const int program = studio.program();
    auto *menu = window.findChild<QObject *>(QStringLiteral("liveforgeInputActions"));
    auto *dialog = window.findChild<QObject *>(QStringLiteral("liveforgeRenameInput"));
    auto *name = window.findChild<QObject *>(QStringLiteral("liveforgeInputNameField"));
    QQuickItem *renameAction = nullptr;
    if (!menu || !dialog || !name || !waitFor([&] { return picture("0") && picture(suffix); }, 5000))
        return fail("thumbnail frames");
    const int originalPreview = studio.preview();
    for (int source : {0, 1, slot}) {
        auto *button = inputSettingsButton(&window, source);
        if (!button || !QMetaObject::invokeMethod(button, "clicked")
            || !menu->property("visible").toBool() || menu->property("slot").toInt() != source
            || studio.preview() != originalPreview || studio.program() != program
            || !QMetaObject::invokeMethod(menu, "close"))
            return fail("per-input settings preserve selection, including test sources");
    }
    qInfo("Input desk: checking overlay controls");
    auto *tile = find(QStringLiteral("liveforgeInputTile") + suffix);
    auto *settings = find(QStringLiteral("liveforgeTileSettings") + suffix);
    auto *overlay = find(QStringLiteral("liveforgeInputOverlay") + suffix + "_2");
    const int previousPreview = studio.preview();
    if (!tile || !overlay || !QMetaObject::invokeMethod(overlay, "clicked")
        || !studio.overlayChannels()[2].toMap().value("previewing").toBool()
        || studio.overlayChannels()[2].toMap().value("source").toInt() != slot
        || studio.overlayChannels()[2].toMap().value("live").toBool()
        || studio.overlayChannels()[2].toMap().value("pending").toBool()
        || !overlay->property("cued").toBool()
        || studio.program() != program || studio.preview() != previousPreview
        || tile->property("onProgram").toBool())
        return fail("input overlay button prepares without taking");
    tile->forceActiveFocus();
    QKeyEvent overlayKey(QEvent::KeyPress, Qt::Key_3, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &overlayKey);
    if (studio.overlayChannels()[2].toMap().value("previewing").toBool()
        || studio.overlayChannels()[2].toMap().value("live").toBool()
        || studio.overlayChannels()[2].toMap().value("pending").toBool()
        || !overlay->property("cued").toBool()
        || studio.inputOverlayChannels().value(suffix).toInt() != 2 || tile->property("onProgram").toBool())
        return fail("focused input overlay number key only changes Preview");
    auto *overlayTake = find(QStringLiteral("liveforgeOverlayTake2"));
    auto *preferred = find(QStringLiteral("liveforgeInputOverlayPreferred") + suffix);
    if (!overlayTake || !preferred || !QMetaObject::invokeMethod(preferred, "clicked")
        || !studio.overlayChannels()[2].toMap().value("previewing").toBool()
        || studio.overlayChannels()[2].toMap().value("live").toBool()
        || !QMetaObject::invokeMethod(overlayTake, "clicked")
        || !waitFor([&] { return studio.overlayChannels()[2].toMap().value("liveSource").toInt() == slot; }, 4000)
        || studio.overlayChannels()[2].toMap().value("previewing").toBool()
        || studio.program() != program || studio.preview() != previousPreview)
        return fail("overlay cue and central take");
    if (!QMetaObject::invokeMethod(overlay, "clicked")
        || studio.overlayChannels()[2].toMap().value("liveSource").toInt() != slot)
        return fail("clicking an on-air input does not remove its overlay");
    auto *replacement = find(QStringLiteral("liveforgeInputOverlay0_2"));
    if (!replacement || !QMetaObject::invokeMethod(replacement, "clicked")
        || studio.overlayChannels()[2].toMap().value("source").toInt() != 0
        || studio.overlayChannels()[2].toMap().value("liveSource").toInt() != slot
        || studio.overlayChannels()[2].toMap().value("pending").toBool()
        || !QMetaObject::invokeMethod(overlayTake, "clicked")
        || !waitFor([&] { return studio.overlayChannels()[2].toMap().value("liveSource").toInt() == 0; }, 4000)
        || !QMetaObject::invokeMethod(overlayTake, "clicked")
        || studio.overlayChannels()[2].toMap().value("live").toBool()
        || studio.program() != program || studio.preview() != previousPreview)
        return fail("prepared replacement stays off air until central take; central remove");
    qInfo("Source overlay tally: PASS");
    qInfo("Input desk: checking rename and persistence");
    if (!tile || !settings || !QMetaObject::invokeMethod(tile, "clicked") || studio.preview() != slot
        || !QMetaObject::invokeMethod(settings, "clicked")
        || !QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, renameAction), Q_ARG(int, 1))
        || !renameAction || renameAction->property("text").toString() != "Rename input…"
        || !QMetaObject::invokeMethod(menu, "close") || !QMetaObject::invokeMethod(renameAction, "triggered")
        || !dialog->property("visible").toBool() || !name->setProperty("text", "Studio slate")
        || !QMetaObject::invokeMethod(dialog, "accept"))
        return fail("rename dialog");
    QTemporaryDir files;
    if (!files.isValid() || studio.program() != program)
        return fail("temporary project");
    studio.renameBuiltInInput(3, QStringLiteral("Wide camera"));
    const auto inputId = studio.mediaInputs().value(0).toMap().value("id").toString();
    const QStringList feeds{inputId, QStringLiteral("builtin:0")};
    studio.setMultiviewSources(feeds);
    studio.setProgramAudioDelay(48);
    const auto file = QUrl::fromLocalFile(files.filePath(QStringLiteral("tiles.lfproject")));
    studio.saveProject(file);
    studio.renameBuiltInInput(3, QStringLiteral("Temporary name"));
    studio.setMultiviewSources({});
    studio.setProgramAudioDelay(0);
    studio.openProject(file);
    const auto saved = studio.mediaInputs().value(0).toMap();
    if (saved.value("name").toString() != "Studio slate" || studio.builtInInputNames().at(3) != "Wide camera"
        || studio.multiviewSources() != feeds || studio.programAudioDelay() != 48)
        return fail("project recall");
    qInfo("Input desk: checking layouts");
    auto *layouts = window.findChild<QObject *>(QStringLiteral("liveforgeSceneLayouts"));
    auto *sourceB = window.findChild<QObject *>(QStringLiteral("liveforgeLayoutSourceB"));
    if (!layouts || !sourceB || !QMetaObject::invokeMethod(&window, "openSceneLayouts", Q_ARG(int, 0))
        || !layouts->property("visible").toBool() || !layouts->setProperty("preset", 2)
        || !sourceB->setProperty("currentIndex", studio.builtInInputNames().size())
        || !QMetaObject::invokeMethod(layouts, "applied") || layouts->property("visible").toBool()
        || studio.program() != program || studio.scene().value("background").toInt() != 1
        || studio.extraLayers().value(0).toMap().value("source").toInt() != slot)
        return fail("layout picker");
    studio.undoSceneEdit();
    if (studio.scene().value("background").toInt() != 0)
        return fail("layout undo");
    studio.redoSceneEdit();
    studio.transformLayer(2, 6, 0, 0, 0, 0);
    if (!studio.saveSceneLayout(5, QStringLiteral("Two sources"))
        || studio.savedSceneLayouts().size() != 1) {
        qWarning() << "Saved layout state" << studio.sceneEditorSlot() << studio.preview() << studio.sceneEditable()
                   << studio.savedSceneLayouts().size() << studio.notice();
        return fail("saved layout");
    }
    studio.undoSceneEdit();
    if (!studio.applySavedSceneLayout(5, 0, {slot, 0}) || studio.scene().value("inset").toInt() != slot
        || studio.extraLayers().value(0).toMap().value("source").toInt() != 0
        || studio.layerTransforms().value(2).toMap().value("left").toInt() != 6)
        return fail("saved layout recall");
    auto *multiview = window.findChild<QQuickWindow *>(QStringLiteral("liveforgeMultiview"));
    qInfo("Input desk: checking Multiview");
    if (!multiview)
        return fail("Multiview window");
    multiview->show();
    const bool received = waitFor([&] {
        const auto *mirror = findVisualItem(multiview->contentItem(), QStringLiteral("liveforgeInputThumbnail") + suffix);
        return picture("5") && picture(suffix) && mirror && mirror->property("hasPicture").toBool();
    }, 5000);
    if (!received) {
        const auto *mirror = findVisualItem(multiview->contentItem(), QStringLiteral("liveforgeInputThumbnail") + suffix);
        qWarning() << "Multiview state" << picture("5") << picture(suffix) << bool(mirror)
                   << (mirror && mirror->property("hasPicture").toBool()) << studio.preview() << studio.notice();
        window.grabWindow().save(QFileInfo(imagePath).dir().filePath("failed-input-desk.png"));
        multiview->grabWindow().save(QFileInfo(imagePath).dir().filePath("failed-multiview.png"));
        multiview->close();
        return fail("shared Multiview thumbnails");
    }
    multiview->close();
    auto *fade = find(QStringLiteral("liveforgeTransitionFade"));
    qInfo("Input desk: checking transitions");
    auto *cut = find(QStringLiteral("liveforgeTransitionCut"));
    auto *tbar = find(QStringLiteral("liveforgeTransitionTbar"));
    if (!fade || !cut || !tbar || !tbar->isVisible())
        return fail("transition controls");
    if (!QMetaObject::invokeMethod(fade, "clicked") || !studio.transitioning())
        return fail("start automatic fade");
    if (!waitFor([&] { return studio.program() == 5 && !studio.transitioning(); }, 4000))
        return fail("complete automatic fade");
    studio.select(program);
    if (!QMetaObject::invokeMethod(cut, "clicked") || studio.program() != program)
        return fail("cut");
    studio.editScene(0);
    if (!tbar->setProperty("value", 0.5) || !QMetaObject::invokeMethod(tbar, "moved")
        || !studio.transitioning() || studio.program() != program
        || !tbar->setProperty("value", 1.0) || !QMetaObject::invokeMethod(tbar, "moved")
        || studio.program() != 5 || tbar->property("value").toDouble() != 0.0)
        return fail("manual fader");
    studio.select(program);
    studio.take();
    studio.editScene(0);
    qInfo("Input desk: checking vertical grid and minimum window size");
    auto *grid = find(QStringLiteral("liveforgeInputGrid"));
    if (!grid)
        return fail("input grid");
    for (const QSize size : {QSize(960, 660), QSize(1366, 768)}) {
        window.resize(size);
        if (!waitFor([&] {
            const auto fader = tbar->mapRectToScene(tbar->boundingRect());
            const auto *blackout = find(QStringLiteral("liveforgeTransitionBlackout"));
            const auto *footer = find(QStringLiteral("liveforgeOutputStatus"));
            const auto *first = find(QStringLiteral("liveforgeInputTile0"));
            const auto *last = find(QStringLiteral("liveforgeInputTile") + suffix);
            return tbar->isVisible() && fader.height() >= 48 && fader.top() >= 0 && fader.bottom() <= window.height()
                && blackout && blackout->mapRectToScene(blackout->boundingRect()).bottom() <= window.height()
                && footer && footer->mapRectToScene(footer->boundingRect()).bottom() <= window.height()
                && first && last && last->y() > first->y()
                && grid->property("contentHeight").toDouble() > grid->height()
                && grid->property("contentX").toDouble() == 0;
        }, 2000))
            return fail("vertical rows and visible T-bar at supported window sizes");
        studio.select(slot);
        if (!waitFor([&] {
            const auto *button = find(QStringLiteral("liveforgeTileSettings") + suffix);
            return button && grid->mapRectToScene(grid->boundingRect()).contains(button->mapRectToScene(button->boundingRect()));
        }, 2000))
            return fail("vertical scrolling reveals selected input settings");
        if (!window.grabWindow().save(QFileInfo(imagePath).dir().filePath(
                QStringLiteral("input-desk-%1x%2.png").arg(size.width()).arg(size.height()))))
            return fail("input desk screenshot");
    }
    studio.editScene(0);
    qInfo("PASS per-input settings, cue-only overlay buttons and keys, central take, permanent T-bar and vertical grid");
    return studio.program() == program;
}

static bool probeInputLifecycle(Studio &studio, QQuickWindow &window, AboutInfo &about, const QString &directory)
{
    QDir output(directory);
    if (!output.mkpath(".")) return false;
    const auto check = [&](bool ok, const char *step) {
        qInfo("%s %s", ok ? "PASS" : "FAIL", step);
        if (!ok) {
            qWarning().noquote() << studio.notice();
            window.grabWindow().save(output.filePath("failed-lifecycle.png"));
        }
        return ok;
    };
    const auto gridCount = [&] {
        auto *grid = findVisualItem(window.contentItem(), QStringLiteral("liveforgeInputGrid"));
        return grid ? grid->property("count").toInt() : -1;
    };
    if (!check(studio.enabledBuiltInInputs() == QVariantList{1} && studio.sceneCatalog().isEmpty()
               && studio.mediaInputs().isEmpty() && studio.program() == 1 && studio.preview() == 1
               && waitFor([&] { return gridCount() == 1; }, 2000), "new project has only Black")) return false;
    window.grabWindow().save(output.filePath("fresh-project.png"));
    const auto project = QUrl::fromLocalFile(output.filePath("colors.lfproject"));
    studio.saveProject(project);
    studio.openProject(project);
    if (!check(studio.sceneCatalog().isEmpty() && studio.enabledBuiltInInputs() == QVariantList{1},
               "empty scene collection survives save and reopen")) return false;
    auto *colorDialog = window.findChild<QObject *>(QStringLiteral("liveforgeInputColorDialog"));
    if (!check(colorDialog && colorDialog->setProperty("selectedColor", QColor("#ff0000"))
               && QMetaObject::invokeMethod(colorDialog, "accepted") && studio.mediaInputs().size() == 1,
               "color dialog creates an input")) return false;
    const int red = studio.mediaInputs().first().toMap().value("slot").toInt();
    const QString redId = studio.mediaInputs().first().toMap().value("id").toString();
    const auto pixel = [&](int slot, const QColor &expected) {
        const auto frame = studio.inputThumbnail(slot);
        if (frame.isNull()) return false;
        const auto value = frame.pixelColor(frame.width() / 2, frame.height() / 2);
        return std::abs(value.red() - expected.red()) < 12 && std::abs(value.green() - expected.green()) < 12
            && std::abs(value.blue() - expected.blue()) < 12;
    };
    if (!check(waitFor([&] { return pixel(red, Qt::red); }, 5000), "solid color reaches actual video frames")) return false;
    QImage program;
    const auto frames = QObject::connect(&studio, &Studio::monitorFrame, &window, [&](bool live, const QImage &image) {
        if (live) program = image;
    });
    const auto disconnectFrames = qScopeGuard([&] { QObject::disconnect(frames); });
    studio.select(red); studio.take();
    if (!check(studio.setInputColor(red, Qt::blue) && waitFor([&] {
            return pixel(red, Qt::blue) && !program.isNull()
                && program.pixelColor(program.width() / 2, program.height() / 2).blue() > 220;
        }, 5000), "color edits update Program live")) return false;
    const auto sample = [&](double x, double y) {
        return program.isNull() ? QColor{} : program.pixelColor(int(program.width()*x), int(program.height()*y));
    };
    studio.setTelestratorLive(true);
    studio.drawTelestratorStroke({0.3, 0.5}, {0.7, 0.5}, 48, Qt::red, false);
    if (!check(waitFor([&] { return sample(.5,.5).red() > 200 && sample(.1,.1).blue() > 200; }, 6000),
               "drawing shows strokes over Program video")) return false;
    auto *drawingDesk = window.findChild<QQuickWindow *>(QStringLiteral("liveforgeTelestrator"));
    if (!drawingDesk) return false;
    drawingDesk->show();
    auto *drawingMonitor = drawingDesk->findChild<QQuickItem *>(QStringLiteral("liveforgeDrawingProgram"));
    if (!check(drawingMonitor && waitFor([&] {
            const auto view = drawingDesk->grabWindow();
            const auto pos = drawingMonitor->mapToScene({drawingMonitor->width()/2, drawingMonitor->height()/2});
            const QPoint center = (pos * view.devicePixelRatio()).toPoint();
            return view.rect().contains(center) && view.pixelColor(center).red() > 200
                && view.pixelColor(center).blue() < 50;
        }, 4000), "telestrator window displays the drawn Program frame")) return false;
    studio.clearTelestrator();
    if (!check(waitFor([&] { return sample(.5,.5).blue() > 200; }, 5000), "clear reveals Program")) return false;
    drawingDesk->close();
    studio.addBuiltInInput(0);
    studio.prepareOverlayInput(0, 0, 0);
    studio.takeOverlayChannel(0);
    if (!check(studio.editInputLayer(0, 0, {{"scale", 50}, {"x", 25}, {"y", 25}, {"left", 20}})
               && waitFor([&] { return sample(.1,.1).blue() > 200 && sample(.28,.4).blue() > 200
                    && sample(.50,.4).green() > 110; }, 7000), "transformed color bars reveal Program through crop and margins")) {
        program.save(output.filePath("failed-transform.png"));
        return false;
    }
    if (!studio.closeInput(0)) return false;
    const int copy = studio.duplicateMediaInput(red);
    if (!check(copy >= 0 && studio.setMediaInputLoaded(copy, true)
               && waitFor([&] { return pixel(copy, Qt::blue); }, 5000), "color duplication and loading")) return false;
    studio.saveProject(project); studio.openProject(project);
    if (!check(studio.mediaInputs().size() == 2 && studio.checkMediaFiles().isEmpty()
               && studio.portableProjectAssets().isEmpty() && waitFor([&] { return pixel(red, Qt::blue); }, 5000),
               "colors persist without external media files")) return false;
    studio.exportPortableProject(QUrl::fromLocalFile(output.absolutePath()), {});
    if (!check(waitFor([&] { return studio.notice().startsWith("Portable project saved to "); }, 6000),
               "color project exports without assets")) return false;
    const auto portableFolders = output.entryList({"LiveForge-Project-*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    if (!check(!portableFolders.isEmpty() && !PortableProject::validate(
            QUrl::fromLocalFile(output.filePath(portableFolders.first())), 16 * 1024 * 1024).first.isEmpty(),
            "portable color project passes manifest validation")) return false;
    const int scene = studio.createScene(-1);
    studio.configureScene(red, copy, 34, 94, 92, 100);
    if (!check(scene >= 0 && studio.editInputLayer(copy, -1, {{"source", red}, {"scale", 40}}),
               "source referenced by a scene and another input")) return false;
    studio.setMultiviewSources({redId, QStringLiteral("builtin:1")});
    studio.select(copy); studio.take();
    studio.prepareOverlayInput(0, red, 0); studio.takeOverlayChannel(0);
    studio.prepareOverlayInput(1, red, 0);
    if (!check(waitFor([&] { return studio.overlayChannels()[0].toMap().value("live").toBool(); }, 4000),
               "source is live as an overlay before closing")) return false;
    studio.loadClip(QUrl::fromLocalFile(output.filePath("iso-fixture.mp4")));
    if (!check(studio.editInputLayer(2, -1, {{"source", red}, {"scale", 40}}),
               "ISO fixture references color input")) return false;
    studio.recordIsoTo(QUrl::fromLocalFile(output.filePath(QStringLiteral("protected-iso-%1.mkv").arg(QDateTime::currentMSecsSinceEpoch()))), 2);
    if (!check(waitFor([&] {
            const auto records = studio.isolatedRecordings();
            return !records.isEmpty() && records.first().toMap().value("state").toString() == "Recording";
        }, 5000) && !studio.closeInput(red) && studio.mediaInputs().size() == 2 && studio.program() == copy
        && studio.overlayChannels()[0].toMap().value("live").toBool(),
        "active nested ISO blocks closing before any source or overlay mutation")) return false;
    studio.stopIso(2);
    if (!check(waitFor([&] { return studio.isolatedRecordings().isEmpty(); }, 6000), "ISO finalizes before closing")) return false;
    if (!check(studio.closeInput(2), "clip closes after ISO stops")) return false;
    auto *closeDialog = window.findChild<QObject *>(QStringLiteral("liveforgeCloseInputDialog"));
    if (!check(closeDialog && closeDialog->setProperty("slot", red)
               && QMetaObject::invokeMethod(closeDialog, "accepted") && studio.mediaInputs().size() == 1
               && studio.program() == 1 && !studio.overlayChannels()[0].toMap().value("live").toBool()
               && !studio.overlayChannels()[0].toMap().value("ready").toBool()
               && !studio.overlayChannels()[1].toMap().value("ready").toBool()
               && !studio.multiviewSources().contains(redId), "close removes live input and overlay references")) return false;
    studio.saveProject(project); studio.openProject(project);
    if (!check(studio.mediaInputs().size() == 1 && studio.sceneCatalog().size() == 1
               && studio.scene().value("background").toInt() == 1, "cleaned scene and canvas references reopen")) return false;
    if (!check(studio.closeInput(scene) && studio.sceneCatalog().isEmpty() && studio.closeInput(copy)
               && studio.closeInput(1) && waitFor([&] { return gridCount() == 0; }, 2000),
               "last scene and all inputs can be closed")) return false;
    studio.saveProject(project); studio.openProject(project);
    if (!check(studio.enabledBuiltInInputs().isEmpty() && studio.sceneCatalog().isEmpty()
               && studio.mediaInputs().isEmpty(), "fully closed catalog stays closed after reopen")) return false;
    for (int slot = 0; slot < 5; ++slot)
        if (!check(studio.addBuiltInInput(slot) && studio.closeInput(slot), "built-in input can be added and closed")) return false;
    studio.addBuiltInInput(1);
    auto *action = window.findChild<QObject *>(QStringLiteral("liveforgeAboutAction"));
    auto *panel = window.findChild<QQuickWindow *>(QStringLiteral("liveforgeAbout"));
    if (!check(action && panel && QMetaObject::invokeMethod(action, "triggered")
               && waitFor([&] { return panel->isVisible(); }, 2000)
               && !about.components().isEmpty() && about.noticeNames().size() > 1
               && about.noticeText(0).contains("FFmpeg"), "About lists versions, installed plugins and license texts")) return false;
    waitFor([&] { return panel->isExposed(); }, 1000);
    if (!check(panel->grabWindow().save(output.filePath("about.png")), "About screenshot")) return false;
    panel->close();
    return true;
}

static bool probeSrtListener(Studio &studio, int port, const QString &recording, const QString &auxiliaryTone)
{
    if (port < 1 || port > 65535 || recording.isEmpty() || !studio.srtAvailable())
        return false;
    studio.select(0);
    studio.take();
    studio.setTone(true);
    int audioBus = 0;
    if (!auxiliaryTone.isEmpty()) {
        const int slot = studio.addAudioInput(QUrl::fromLocalFile(auxiliaryTone));
        if (slot < 0)
            return false;
        audioBus = 7;
        studio.setInputLoop(slot, true);
        studio.setProgramSend(slot, false);
        studio.setBusSend(slot, audioBus, true);
        studio.playInput(slot, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > .1; }, 6000))
            return false;
    }
    studio.recordTo(QUrl::fromLocalFile(recording));
    studio.sendSrtMode(QStringLiteral("srt://127.0.0.1:%1").arg(port), QStringLiteral("listener"), audioBus);
    const auto waiting = [&] { return studio.srtState() == "Waiting" && studio.recordState() == "Recording"; };
    if (!waitFor(waiting, 8000))
        return false;
    for (int receiver = 1; receiver <= 2; ++receiver) {
        std::printf("SRT_WAITING %d\n", receiver);
        std::fflush(stdout);
        if (!waitFor([&] { return studio.srtState() == "Sending"; }, 18000) || !waitFor(waiting, 16000))
            return false;
    }
    studio.stopSrt();
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle" && studio.srtState() == "Idle"; }, 7500);
}

static bool verifyMultitrackRecording(Studio &studio, const QString &directory, const QString &clip, const QStringList &tones)
{
    const QDir files(directory);
    if (clip.isEmpty() || tones.size() != 2 || !files.exists() || !studio.configureRecordingSegments(3, 0))
        return false;
    const auto recording = [&](const QString &name) { return QUrl::fromLocalFile(files.filePath(name + ".mkv")); };
    const auto fail = [&](const char *stage) {
        qWarning() << "Multitrack recording:" << stage << studio.recordState() << studio.backupRecordState()
                   << studio.isolatedRecordings() << studio.notice();
        return false;
    };
    studio.select(0);
    studio.take();
    studio.setTone(true);
    studio.renameAudioBus(1, "Talkback");
    studio.renameAudioBus(7, "Music");
    for (const int bus : {1, 7}) {
        const int slot = studio.addAudioInput(QUrl::fromLocalFile(tones[bus == 1 ? 0 : 1]));
        if (slot < 0)
            return fail("load audio fixture");
        studio.setProgramSend(slot, false);
        studio.setBusSend(slot, bus, true);
        studio.setInputLoop(slot, true);
        studio.playInput(slot, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > .05; }, 6000))
            return fail("audio fixture never played");
    }
    const auto clipUrl = QUrl::fromLocalFile(clip);
    studio.loadClip(clipUrl);
    const int source = studio.addMediaInput(clipUrl);
    if (source < 0 || !waitFor([&] { return studio.sourceState() == "Clip playing"; }, 7000))
        return fail("Clip slot not ready");
    if (!waitFor([&] {
        const auto inputs = studio.mediaInputs();
        return std::any_of(inputs.cbegin(), inputs.cend(), [&](const auto &value) {
            const auto input = value.toMap();
            return input.value("slot").toInt() == source && input.value("playlistFallbackReady").toBool();
        });
    }, 7000))
        return fail("library source has no decoded picture");
    studio.setProgramSend(source, false);
    constexpr int programBus = 1;
    constexpr int talkbackBus = 1 << 1;
    constexpr int musicBus = 1 << 7;
    studio.recordTo(recording("program"), 0, programBus | talkbackBus | musicBus);
    studio.recordBackupBus(recording("backup"), 7, 3, programBus | musicBus);
    studio.recordIsoTo(recording("clip"), 2, true, 1, talkbackBus | musicBus);
    studio.recordIsoTo(recording("bus-only"), source, false, 1, talkbackBus);
    const auto activeIsos = [&] {
        const auto isos = studio.isolatedRecordings();
        return isos.size() == 2 && std::all_of(isos.cbegin(), isos.cend(), [](const auto &entry) {
            return entry.toMap().value("state") == "Recording";
        });
    };
    if (!waitFor([&] { return studio.recordState() == "Recording" && studio.backupRecordState() == "Recording" && activeIsos(); },
                 11000))
        return fail("all recorders ready");
    studio.renameAudioBus(7, "Renamed during recording");
    waitFor([] { return false; }, 7100);
    studio.stopBackupRecording();
    if (!waitFor([&] { return studio.backupRecordState() == "Idle"; }, 10000)
        || studio.recordState() != "Recording" || !activeIsos())
        return fail("backup finalized independently");
    studio.stopIso();
    studio.stopRecording();
    if (!waitFor([&] { return studio.recordState() == "Idle" && studio.isoState() == "Idle"; }, 10000))
        return fail("finalize all recorders");
    qInfo("PASS multiple audio tracks, recording rollover, and independent recorder finalization");
    return true;
}

bool verifySrtRoutes(Studio &studio, const QStringList &ports, const QString &recording,
                     const QStringList &tones, bool routedVideo, bool internalRoutes)
{
    const std::array<int, 4> buses{0, 1, 2, 7};
    if (!studio.srtAvailable() || recording.isEmpty() || ports.size() != int(buses.size()) || tones.size() != 3)
        return false;
    QStringList endpoints;
    for (const auto &value : ports) {
        bool valid;
        const int port = value.toInt(&valid);
        if (!valid || port < 1 || port > 65535)
            return false;
        const auto url = QStringLiteral("srt://127.0.0.1:%1").arg(port);
        if (endpoints.contains(url))
            return false;
        endpoints.append(url);
    }
    const auto status = [&](int index) { return studio.srtDestinations().at(index).toMap(); };
    const auto fail = [&](const char *stage) {
        qWarning() << "SRT route verification:" << stage << studio.notice() << studio.srtDestinations();
        return false;
    };
    const auto marker = [](const char *name) {
        std::puts(name);
        std::fflush(stdout);
    };
    studio.select(0);
    studio.take();
    studio.setTone(true);
    QStringList videoSources{QStringLiteral("program"), QStringLiteral("program"),
                             QStringLiteral("program"), QStringLiteral("program")};
    int cyan = -1;
    int magenta = -1;
    int green = -1;
    QString translucent;
    if (routedVideo) {
        const auto directory = QFileInfo(recording).absoluteDir();
        const auto plate = [&](const QString &name, Qt::GlobalColor color) {
            QImage fixture(640, 360, QImage::Format_RGB32);
            fixture.fill(color);
            const auto path = directory.filePath(name + ".png");
            return fixture.save(path) ? studio.addMediaInput(QUrl::fromLocalFile(path)) : -1;
        };
        cyan = plate("cyan", Qt::cyan);
        magenta = plate("magenta", Qt::magenta);
        green = plate("green", Qt::green);
        QImage tint(640, 360, QImage::Format_ARGB32);
        tint.fill(QColor(255, 255, 255, 128));
        const auto tintPath = directory.filePath(QStringLiteral("translucent.png"));
        const int tintSlot = tint.save(tintPath) ? studio.addMediaInput(QUrl::fromLocalFile(tintPath)) : -1;
        if (cyan < 0 || magenta < 0 || green < 0 || tintSlot < 0)
            return fail("load distinct video fixtures");
        translucent = studio.mediaInput(tintSlot)->id;
        studio.editScene(0);
        studio.configureScene(green, -1, 40, 0, 0, 100);
        videoSources[1] = QStringLiteral("preview");
        videoSources[2] = studio.mediaInput(magenta)->id;
        videoSources[3] = studio.scenes_[0].id;
        studio.select(cyan);
    }
    if (internalRoutes) {
        for (int index = 0; index < int(buses.size()); ++index) {
            if (!studio.configureInternalRoute(index, QStringLiteral("Rehearsal %1").arg(index + 1),
                                              videoSources[index], buses[index]))
                return fail("configure the four internal routes");
        }
        const auto savedRoutes = studio.internalRoutes();
        const auto project = QUrl::fromLocalFile(QFileInfo(recording).absoluteDir().filePath("internal-routes.lfproject"));
        studio.saveProject(project);
        if (!studio.configureInternalRoute(0, "Changed", QStringLiteral("preview"), 7))
            return fail("change a route before the project is reopened");
        studio.openProject(project);
        if (!studio.hasProject() || studio.internalRoutes() != savedRoutes
            || studio.configureInternalRoute(0, "", QStringLiteral("route:2"), 0)
            || studio.configureInternalRoute(0, "", QStringLiteral("program"), 99))
            return fail("restore route definitions and reject invalid settings");
        studio.select(0);
        studio.take(false);
        studio.select(cyan);
        studio.setTone(true);
    }
    for (int index = 1; index < int(buses.size()); ++index) {
        const int slot = studio.addAudioInput(QUrl::fromLocalFile(tones[index - 1]));
        if (slot < 0)
            return fail("load audio fixture");
        studio.setInputLoop(slot, true);
        studio.setProgramSend(slot, false);
        studio.setBusSend(slot, buses[index], true);
        studio.playInput(slot, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > .05; }, 6000))
            return fail("audio fixture never played");
    }
    // Keep Aux 1 before AAC encoding so the SRT verifier can compare the same mix.
    studio.recordTo(QUrl::fromLocalFile(recording), 0, routedVideo ? (1 << buses[1]) : 0);
    const auto routeKey = [&](int index) {
        return internalRoutes ? QStringLiteral("route:%1").arg(index + 1) : videoSources[index];
    };
    const auto start = [&](int index, int definition) {
        studio.startSrtDestination(index, endpoints[index] + QStringLiteral("?latency=120"),
                                   QStringLiteral("listener"), internalRoutes ? 0 : buses[index], routeKey(definition));
    };
    for (int index = 0; index < int(buses.size()); ++index)
        start(index, index);
    if (!waitFor([&] {
            const auto routes = studio.srtDestinations();
            if (studio.recordState() != "Recording" || routes.size() != int(buses.size()))
                return false;
            for (int index = 0; index < routes.size(); ++index) {
                const auto item = routes[index].toMap();
                if (item.value("state") != "Waiting" || item.value("audioBus") != buses[index]
                    || item.value("videoSource") != routeKey(index)
                    || item.value("sharedVideoEncoder").toBool() != (internalRoutes || videoSources[index] == "program"))
                    return false;
            }
            return true;
        }, 10000))
        return fail("four routes waiting");
    if (internalRoutes && studio.configureInternalRoute(2, "", QStringLiteral("program"), 0))
        return fail("protect a published internal route from changes");
    marker("SRT_ROUTES_READY");
    std::array<bool, 4> bitrateSeen{};
    if (!waitFor([&] {
            const auto routes = studio.srtDestinations();
            bool sending = true;
            for (int index = 0; index < routes.size(); ++index) {
                const auto item = routes[index].toMap();
                bitrateSeen[index] = bitrateSeen[index] || item.value("kbps").toDouble() > 0.0;
                if (item.value("state") != "Sending" || item.value("endpoint") != endpoints[index]
                    || item.value("callers") != 1 || item.value("bytes").toLongLong() <= 0
                    || item.value("videoFrames").toLongLong() <= 0)
                    sending = false;
            }
            return sending && std::all_of(bitrateSeen.cbegin(), bitrateSeen.cend(), [](bool seen) { return seen; });
        }, 12000))
        return fail("all four routes sending with metrics");
    qInfo().noquote() << QJsonDocument::fromVariant(studio.srtDestinations()).toJson(QJsonDocument::Compact);
    if (routedVideo && studio.setMediaInputLoaded(magenta, false))
        return fail("a routed source could be unloaded");
    if (!waitFor([&] { return status(1).value("state") == "Waiting"; }, 10000))
        return fail("receiver disconnected");
    auto &failedRoute = studio.srtDestinations_[1];
    auto *pipeline = routedVideo ? studio.routedVideoTaps_[failedRoute.videoTap].bin : failedRoute.output.pipeline;
    auto *error = g_error_new_literal(GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_WRITE, "simulated SRT output fault");
    gst_element_post_message(pipeline, gst_message_new_error(GST_OBJECT(pipeline), error, nullptr));
    g_error_free(error);
    const auto precedingBytes = status(0).value("bytes").toLongLong();
    if (!waitFor([&] {
            const auto failed = status(1);
            return failed.value("state") == "Error" && !failed.value("closing").toBool()
                && studio.activeSrtDestinations() == 3 && studio.recordState() == "Recording"
                && status(0).value("bytes").toLongLong() > precedingBytes
                && status(2).value("state") == "Sending" && status(3).value("state") == "Sending";
        }, 5000))
        return fail("one route failed without interrupting siblings");
    if (routedVideo) {
        studio.select(green);
        studio.setMultiviewSources({videoSources[2], videoSources[3], {}, translucent});
        videoSources[1] = QStringLiteral("multiview");
        if (internalRoutes && !studio.configureInternalRoute(1, "Rehearsal 2", videoSources[1], buses[1]))
            return fail("edit the internal route after its previous publisher stops");
    }
    start(1, 1);
    if (!waitFor([&] { return status(1).value("state") == "Waiting" && status(1).value("videoSource") == routeKey(1); }, 10000))
        return fail("restart on the same address");
    marker("SRT_ROUTE_RESTARTED");
    if (!waitFor([&] { return status(1).value("state") == "Sending"; }, 9000))
        return fail("restarted route feeds the second receiver");
    marker("SRT_REPLACEMENT_SENDING");
    if (routedVideo) {
        waitFor([] { return false; }, 3500);
        auto *compositor = studio.multiviewOutput_;
        studio.select(cyan);
        studio.setMultiviewSources({videoSources[3], videoSources[2], {}, translucent});
        if (!waitFor([&] { return !studio.multiviewOutputDirty_; }, 1200) || studio.multiviewOutput_ != compositor
            || status(1).value("state") != "Sending" || studio.recordState() != "Recording")
            return fail("update the connected Multiview without interrupting Program recording");
    }
    if (!waitFor([&] {
            const auto routes = studio.srtDestinations();
            return std::all_of(routes.cbegin(), routes.cend(), [](const auto &item) {
                return item.toMap().value("state") == "Waiting";
            });
        }, 22000))
        return fail("receivers disconnected");
    marker("SRT_RECEIVERS_DISCONNECTED");
    if (internalRoutes) {
        for (int index : {0, 2, 3})
            studio.stopSrtDestination(index);
        if (!waitFor([&] { return status(0).value("state") == "Idle"; }, 5000))
            return fail("stop the old receiver before sharing the internal route");
        start(0, 1);
        const int tap = studio.srtDestinations_[1].videoTap;
        if (!waitFor([&] { return status(0).value("state") == "Waiting"; }, 6000)
            || tap < 0 || studio.srtDestinations_[0].videoTap != tap || studio.routedVideoTaps_[tap].users != 2)
            return fail("share one internal picture tap between two listeners");
        marker("SRT_SHARED_ROUTES_READY");
        if (!waitFor([&] { return status(0).value("state") == "Sending" && status(1).value("state") == "Sending"; }, 9500)
            || !waitFor([&] { return status(1).value("state") == "Waiting"; }, 8000))
            return fail("receive from both publishers of the internal route");
        const auto before = status(0).value("bytes").toLongLong();
        studio.stopSrtDestination(1);
        if (studio.routedVideoTaps_[tap].users != 1
            || !waitFor([&] { return status(0).value("bytes").toLongLong() > before; }, 2500)
            || studio.recordState() != "Recording")
            return fail("continue the remaining publisher after the other stops");
        if (!waitFor([&] { return status(0).value("state") == "Waiting"; }, 9000))
            return fail("remaining receiver disconnected");
    }
    for (int index = 0; index < int(buses.size()); ++index)
        studio.stopSrtDestination(index);
    if (studio.multiviewOutput_)
        return fail("release the shared Multiview when its last route stops");
    studio.stopRecording();
    if (!waitFor([&] {
        const auto routes = studio.srtDestinations();
        return studio.recordState() == "Idle" && std::all_of(routes.cbegin(), routes.cend(), [](const auto &item) {
            return item.toMap().value("state") == "Idle";
        });
    }, 10000))
        return fail("finalize Program and close SRT outputs");
    marker("SRT_ROUTES_FINALIZED");
    return true;
}

static bool prepareRundownEventRestart(Studio &studio, const QUrl &project)
{
    if (!studio.setPlaylistCue(-1, {{"type", "audio"}, {"target", "master"}, {"gain", .4}, {"muted", true}})
        || !studio.setPlaylistCue(-1, {{"type", "wait"}, {"durationMs", 2400}})
        || !studio.setPlaylistCue(-1, {{"type", "take"}, {"target", "0"}, {"durationMs", 0}}))
        return false;
    studio.setRundownArmed(true);
    studio.setRundownHoldOnOpen(true);
    studio.setPlaylistRestoreProgram(true);
    studio.saveProject(project);
    if (!studio.rundownSaved())
        return false;
    studio.startPlaylist();
    return waitFor([&] { return studio.playlistIndex() == 1 && studio.masterMuted(); }, 1000);
}

static bool resumeRundownEventRestart(Studio &studio, const QUrl &project)
{
    studio.openProject(project);
    if (!studio.rundownArmed() || !studio.rundownHeld() || !studio.rundownSaved()
        || studio.masterMuted() || studio.masterGain() != 1.0 || studio.playlistCue(1).value("type") != "wait")
        return false;
    int takes = 0;
    QObject signalsContext;
    QObject::connect(&studio, &Studio::programTakeCompleted, &signalsContext, [&](bool) {
        if (studio.program() == 0)
            ++takes;
    });
    studio.setRundownHeld(false);
    if (!waitFor([&] { return studio.playlistIndex() == 1; }, 1500))
        return false;
    studio.saveProject(project);
    const auto journal = Rundown::readExecution(project.toLocalFile() + QStringLiteral(".rundown"));
    if (!journal || journal->nextClip.isEmpty() || takes || studio.masterMuted())
        return false;
    if (!waitFor([&] { return !studio.playlistRunning() && takes == 1; }, 4500))
        return false;
    const auto finished = Rundown::readExecution(project.toLocalFile() + QStringLiteral(".rundown"));
    if (!finished || !finished->nextClip.isEmpty() || studio.masterMuted() || studio.masterGain() != 1.0)
        return false;
    qInfo("PASS mixed rundown restart repeats the unfinished wait and skips the confirmed audio cue");
    return true;
}

static bool probeRundownEvents(Studio &studio, const QUrl &project, const QStringList &files)
{
    if (files.size() != 1)
        return false;
    const auto queue = [&](const QVariantMap &cue) { return studio.setPlaylistCue(-1, cue); };
    const auto state = [&](int index) { return studio.playlistCueStates().value(index).toString(); };
    const auto overlayLive = [&] { return studio.overlayChannels().value(0).toMap().value("live").toBool(); };
    if (!studio.prepareTitle(0, 0, "Rundown cue", "Overlay rehearsal")
        || !queue({{"type", "take"}, {"target", "0"}, {"durationMs", 160}})
        || !queue({{"type", "wait"}, {"durationMs", 800}})
        || !queue({{"type", "overlay"}, {"channel", 0}, {"live", true}})
        || !queue({{"type", "audio"}, {"target", "master"}, {"gain", .7}, {"muted", true}}))
        return false;
    studio.appendPlaylist({QUrl::fromLocalFile(files.first())});
    if (!studio.setPlaylistRange(4, 0, 700)
        || !queue({{"type", "overlay"}, {"channel", 0}, {"live", false}})
        || !queue({{"type", "take"}, {"target", "unavailable"}, {"durationMs", 0}})
        || !queue({{"type", "wait"}, {"durationMs", 180}}))
        return false;
    const int initialProgram = studio.program();
    const auto rehearsal = studio.rehearsePlaylist(0);
    if (rehearsal.size() != 9 || rehearsal[0].toMap().value("durationMs").toInt() != 160
        || !rehearsal[6].toMap().value("skipped").toBool() || studio.program() != initialProgram
        || overlayLive() || studio.masterMuted())
        return false;
    studio.saveProject(project);
    studio.openProject(project);
    if (!studio.hasProject() || studio.playlistCue(5).value("live").toBool()
        || studio.playlistCue(3).value("gain").toDouble() != .7)
        return false;
    const auto edited = QVariantMap{{"type", "audio"}, {"target", "master"}, {"gain", .35}, {"muted", false}};
    studio.startPlaylist();
    if (!waitFor([&] { return studio.playlistIndex() == 1; }, 1500)
        || studio.program() != 0 || state(0) != "Done" || state(1) != "Active"
        || studio.setPlaylistCue(1, {{"type", "wait"}, {"durationMs", 100}})
        || !studio.setPlaylistCue(3, edited) || studio.playlistCue(1).value("durationMs").toInt() != 800)
        return false;
    if (!waitFor([&] { return studio.playlistIndex() == 4 && studio.program() == 2 && overlayLive(); }, 5000)
        || studio.masterMuted() || studio.masterGain() != .35 || state(3) != "Done")
        return false;
    if (!waitFor([&] { return !studio.playlistRunning(); }, 3500) || overlayLive()
        || state(4) != "Done" || state(5) != "Done" || state(6) != "Skipped" || state(7) != "Done")
        return false;
    studio.startPlaylist(7);
    if (state(7) != "Active")
        return false;
    studio.stopPlaylist();
    if (studio.playlistRunning() || state(7) != "Stopped" || studio.program() != 1)
        return false;
    qInfo("PASS mixed rundown cues, dry run, active cue protection, future edits, missing target and stop");
    return true;
}

static bool probeRundownClock()
{
    using Rundown::CivilError;
    const auto gap = Rundown::resolve("2026-03-29 02:30:00", "Europe/Berlin", 0);
    const auto ambiguous = Rundown::resolve("2026-11-01 01:30:00", "America/New_York", 0);
    const auto early = Rundown::resolve("2026-11-01 01:30:00", "America/New_York", 1);
    const auto late = Rundown::resolve("2026-11-01 01:30:00", "America/New_York", 2);
    return gap.error == CivilError::Gap && ambiguous.error == CivilError::Ambiguous
        && early.utc.toString(Qt::ISODate) == "2026-11-01T05:30:00Z"
        && late.utc.toString(Qt::ISODate) == "2026-11-01T06:30:00Z"
        && Rundown::resolve("2026-11-01 01:30:00", "Invalid/Zone", 0).error == CivilError::Invalid;
}

bool verifyRundownClockJump(Studio &studio, const QUrl &project)
{
    if (!probeRundownClock() || !studio.setPlaylistCue(-1, {{"type", "take"}, {"target", "0"}, {"durationMs", 0}}))
        return false;
    studio.setPlaylistRestoreProgram(false);
    studio.select(1);
    studio.take(false);
    if (!waitFor([&] { return studio.program() == 1 && !studio.transitioning(); }, 1500))
        return false;

    // Keep all starts far from the wall clock so only the supplied times can reach them.
    const auto base = QDateTime::currentDateTimeUtc().addSecs(600);
    const auto add = [&](int seconds, int lateWindow) {
        return studio.addRundownStart(0, base.addSecs(seconds).toString("yyyy-MM-dd HH:mm:ss"),
                                     "UTC", 0, true, lateWindow).isEmpty();
    };
    if (!add(10, 2) || !add(20, 30) || !add(50, 30))
        return false;
    studio.setRundownArmed(true);
    studio.saveProject(project);
    if (!studio.rundownSaved())
        return false;

    int takes = 0;
    QObject signalsContext;
    QObject::connect(&studio, &Studio::programTakeCompleted, &signalsContext, [&](bool) {
        if (studio.program() == 0)
            ++takes;
    });
    const auto state = [&](int index) { return studio.rundownStarts().at(index).toMap().value("state").toString(); };
    studio.pollRundown(base);
    if (studio.playlistRunning() || takes != 0 || state(0) != "Pending")
        return false;

    studio.pollRundown(base.addSecs(25));
    if (!waitFor([&] { return takes == 1 && !studio.playlistRunning(); }, 2000)
        || state(0) != "Missed" || state(1) != "Started" || state(2) != "Pending")
        return false;

    studio.select(1);
    studio.take(false);
    if (!waitFor([&] { return studio.program() == 1 && !studio.transitioning(); }, 1500))
        return false;
    for (int seconds : {5, 11, 21, 25}) {
        studio.pollRundown(base.addSecs(seconds));
        if (studio.playlistRunning() || studio.program() != 1 || takes != 1
            || state(0) != "Missed" || state(1) != "Started" || state(2) != "Pending")
            return false;
    }

    studio.pollRundown(base.addSecs(52));
    if (!waitFor([&] { return takes == 2 && !studio.playlistRunning(); }, 2000) || state(2) != "Started")
        return false;
    qInfo("PASS forward clock jump honors late windows and backward clock jump preserves confirmed rundown decisions");
    return true;
}

static bool probeRundownCueEditor(Studio &studio, QObject &root)
{
    const int programBefore = studio.program();
    auto *panel = root.findChild<QQuickWindow *>(QStringLiteral("liveforgePlaylist"));
    auto *add = root.findChild<QObject *>(QStringLiteral("liveforgeAddRundownCue"));
    auto *editor = root.findChild<QObject *>(QStringLiteral("liveforgeRundownCueEditor"));
    auto *kind = root.findChild<QObject *>(QStringLiteral("liveforgeRundownCueType"));
    auto *waitMs = root.findChild<QObject *>(QStringLiteral("liveforgeRundownWaitMs"));
    if (!panel || !add || !editor || !kind || !waitMs || !QMetaObject::invokeMethod(panel, "open")
        || !QMetaObject::invokeMethod(add, "clicked") || !editor->property("visible").toBool()
        || !kind->setProperty("currentIndex", 3) || !waitMs->setProperty("value", 900)
        || !QMetaObject::invokeMethod(editor, "accept"))
        return false;
    const auto saved = studio.playlistCue(0);
    if (saved.value("type") != "wait" || saved.value("durationMs").toInt() != 900 || studio.program() != programBefore)
        return false;
    qInfo("PASS operator rundown cue editor adds a timed wait without changing Program");
    return true;
}

static bool probeRundownRehearsalUi(Studio &studio, QObject &root, const QUrl &project, const QString &snapshotPath)
{
    studio.openProject(project);
    const int originalProgram = studio.program();
    auto *schedule = root.findChild<QQuickWindow *>(QStringLiteral("liveforgeRundownSchedule"));
    auto *preview = root.findChild<QQuickWindow *>(QStringLiteral("liveforgeRundownRehearsal"));
    if (!studio.hasProject() || studio.rundownArmed() || !schedule || !preview)
        return false;
    auto *action = root.findChild<QObject *>(QStringLiteral("liveforgeScheduleDryRun"));
    auto *starts = root.findChild<QObject *>(QStringLiteral("liveforgeRehearsalStarts"));
    auto *actions = root.findChild<QObject *>(QStringLiteral("liveforgeRehearsalActions"));
    if (!action || !starts || !actions || !QMetaObject::invokeMethod(schedule, "open")
        || !QMetaObject::invokeMethod(action, "clicked"))
        return false;
    if (!waitFor([&] {
            return preview->isVisible() && starts->property("count").toInt() == studio.rundownStarts().size()
                && actions->property("count").toInt() > 1;
        }, 3000) || studio.playlistRunning() || studio.program() != originalProgram)
        return false;
    if (!snapshotPath.isEmpty()) {
        QImage frame;
        if (!waitFor([&] {
                frame = preview->grabWindow();
                return !frame.isNull();
            }, 2000) || !frame.save(snapshotPath))
            return false;
    }
    qInfo("PASS schedule dry run opens through the rundown panel and shows the selected clip actions");
    return true;
}

static bool probeTitleDataDialog(Studio &studio, QObject &root)
{
    const QTemporaryDir directory;
    const auto path = directory.filePath("score.json");
    const auto data = QByteArrayLiteral(R"({"game":{"name":"North","score":7}})");
    QFile file(path);
    if (!directory.isValid() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        return false;
    file.close();
    studio.unlinkOverlayData(0);
    auto *desk = root.findChild<QObject *>(QStringLiteral("liveforgeOverlayDesk"));
    auto *openLink = root.findChild<QObject *>(QStringLiteral("liveforgeLinkLocalTitleData"));
    auto *dialog = root.findChild<QObject *>(QStringLiteral("liveforgeOverlayDataLink"));
    auto *headline = root.findChild<QObject *>(QStringLiteral("liveforgeTitleHeadlineField"));
    auto *detail = root.findChild<QObject *>(QStringLiteral("liveforgeTitleDetailField"));
    auto *confirm = root.findChild<QObject *>(QStringLiteral("liveforgeConfirmTitleDataLink"));
    if (!desk || !openLink || !dialog || !headline || !detail || !confirm
        || !QMetaObject::invokeMethod(desk, "open") || !desk->setProperty("showData", true)
        || !QMetaObject::invokeMethod(openLink, "clicked") || !dialog->property("visible").toBool()
        || !dialog->setProperty("dataFile", QUrl::fromLocalFile(path))
        || !headline->setProperty("text", QStringLiteral("/game/name"))
        || !detail->setProperty("text", QStringLiteral("/game/score"))
        || !confirm->property("enabled").toBool() || !QMetaObject::invokeMethod(confirm, "clicked"))
        return false;
    const auto title = studio.overlayChannels().first().toMap();
    if (!waitFor([&] { return !dialog->property("visible").toBool(); }, 1500)
        || title.value("headline") != "North" || title.value("detail") != "7")
        return false;
    studio.unlinkOverlayData(0);
    qInfo("PASS title data dialog links the selected fields to the displayed title");
    return true;
}

static bool probeWebGraphicsData(Studio &studio)
{
    const QTemporaryDir directory;
    const auto failure = [&studio](const char *step) {
        qWarning().noquote() << "HTML graphics data check failed at" << step << studio.notice();
        for (const auto &entry : studio.mediaInputs()) {
            const auto input = entry.toMap();
            const auto frame = studio.browserFrame(input.value("slot").toInt());
            qWarning() << input.value("state") << input.value("error") << input.value("replacing")
                       << (frame.isNull() ? QColor{} : frame.pixelColor(480, 270));
        }
        return false;
    };
    const auto write = [&directory](const QString &name, const QByteArray &bytes) {
        QFile file(directory.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    const auto path = [&directory](const QString &name) { return QUrl::fromLocalFile(directory.filePath(name)); };
    const auto matches = [](const QImage &image, const QPoint &point, const QColor &expected) {
        if (!image.rect().contains(point))
            return false;
        const auto pixel = image.pixelColor(point);
        return std::abs(pixel.red() - expected.red()) < 20 && std::abs(pixel.green() - expected.green()) < 20
            && std::abs(pixel.blue() - expected.blue()) < 20;
    };
    if (!directory.isValid() || !write("graphic.html", R"HTML(<!doctype html><meta charset="utf-8">
        <style>html{background:#0000ff}iframe{position:absolute;top:0;left:0;width:120px;height:120px;border:0}</style>
        <iframe src="child.html"></iframe><script>
        function paint() {
            const data = window.liveforge?.data;
            if (!data?.marker) return;
            const safe = Object.isFrozen(window.liveforge) && Object.isFrozen(data) && Object.isFrozen(data.score)
                && data.marker.includes('window.unexpected') && !window.unexpected;
            document.documentElement.style.background = safe ? (data.score?.color || data.color) : 'black';
        }
        window.addEventListener('liveforge-data', paint);
        paint();
        </script>)HTML") || !write("child.html", R"HTML(<!doctype html><script>
           document.documentElement.style.background = window.liveforge ? 'black' : 'white';
        </script>)HTML")
        || !write("first.json", R"({"score":{"color":"#00ff00"},"marker":"\");window.unexpected=1;//"})")
        || !write("second.json", R"({"score":{"color":"#ff0000"},"marker":"</script>window.unexpected=1"})")
        || !write("invalid.json", "{broken"))
        return failure("fixture creation");

    const int first = studio.addMediaInput(path("graphic.html"));
    const int second = studio.addMediaInput(path("graphic.html"));
    const auto rows = studio.mediaInputs();
    if (first < 0 || second < 0 || rows.size() != 2)
        return failure("input creation");
    const auto firstId = rows.at(0).toMap().value("id").toString();
    const auto secondId = rows.at(1).toMap().value("id").toString();
    const auto pixel = [&](int slot, const QColor &color) { return matches(studio.browserFrame(slot), {480, 270}, color); };
    studio.select(first);
    if (!waitFor([&] { return pixel(first, Qt::blue) && pixel(second, Qt::blue); }, 28000))
        return failure("initial frames");
    if (!studio.loadWebInputData(firstId, path("first.json"))
        || !waitFor([&] { return studio.preview() == first && pixel(first, Qt::green); }, 12000))
        return failure("first Preview update");
    if (!waitFor([&] { return matches(studio.browserFrame(first), {60, 60}, Qt::white); }, 3000)
        || !pixel(second, Qt::blue) || studio.loadWebInputData(firstId, path("invalid.json")))
        return failure("subframe isolation, source isolation or invalid data");
    if (!write("child.html", R"HTML(<!doctype html><script>
           document.documentElement.style.background = window.liveforge ? 'black' : 'yellow';
        </script>)HTML"))
        return failure("Preview reload fixture");
    studio.reloadWebInput(first);
    if (!waitFor([&] { return matches(studio.browserFrame(first), {60, 60}, Qt::yellow) && pixel(first, Qt::green); }, 12000)
        || !pixel(second, Qt::blue) || !matches(studio.browserFrame(second), {60, 60}, Qt::white))
        return failure("Preview reload with retained data and independent source");

    QImage program;
    QObject frames;
    QObject::connect(&studio, &Studio::monitorFrame, &frames, [&program](bool live, const QImage &image) {
        if (live) program = image;
    });
    studio.take();
    const auto programIsGreen = [&] { return matches(program, program.rect().center(), Qt::green); };
    if (!waitFor(programIsGreen, 5000) || studio.loadWebInputData(firstId, path("second.json"))
        || !studio.loadWebInputData(secondId, path("second.json"))
        || !waitFor([&] { return pixel(second, Qt::red); }, 12000) || !programIsGreen())
        return failure("Program promotion or second source update");

    const auto project = path("graphics.lfproject");
    studio.saveProject(project);
    studio.openProject(project);
    if (!waitFor([&] { return pixel(first, Qt::green) && pixel(second, Qt::red); }, 28000)
        || studio.program() == first || studio.program() == second
        || !studio.loadWebInputData(secondId, {}) || !waitFor([&] { return pixel(second, Qt::blue); }, 12000))
        return failure("project reopen or clearing data");
    qInfo("PASS local HTML data isolation, literal strings, Preview reload, Program promotion and project restore");

    const auto dataStatus = [&](const QString &id) {
        for (const auto &entry : studio.mediaInputs()) {
            const auto row = entry.toMap();
            if (row.value("id") == id)
                return row.value("webDataStatus").toString();
        }
        return QString{};
    };
    const auto csv = QStringLiteral("score.csv");
    if (!write(csv, "score_color,marker\r\n#00ff00,\"score, window.unexpected\"\r\n")
        || !studio.linkWebInputData(firstId, path(csv).toString(), true, R"({"color":"score_color","marker":"marker"})")
        || !waitFor([&] { return dataStatus(firstId) == "Data ready" && pixel(first, Qt::green); }, 14000))
        return failure("local CSV link");
    studio.select(first);
    studio.take();
    if (!waitFor(programIsGreen, 5500) || !write(csv, "score_color,marker\n#ff0000,window.unexpected\n")
        || !waitFor([&] { return matches(program, program.rect().center(), Qt::red); }, 6000)
        || !pixel(second, Qt::blue))
        return failure("on-air CSV update and independent source");
    if (!write(csv, "color,color\n#000000,#000000\n")
        || !waitFor([&] { return dataStatus(firstId) == "Data unavailable or invalid"; }, 6000)
        || !matches(program, program.rect().center(), Qt::red))
        return failure("invalid CSV preserves Program");

    QByteArray body = R"({"score":{"color":"#ffff00"},"marker":"window.unexpected"})";
    int requests = 0;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost))
        return failure("HTTP fixture listen");
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray{}]() mutable {
                request += socket->readAll();
                if (!request.contains("\r\n\r\n"))
                    return;
                ++requests;
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });
    const auto address = QStringLiteral("http://127.0.0.1:%1/score?token=fixture-only-feed-token").arg(server.serverPort());
    if (!studio.linkWebInputData(secondId, address, false, R"({"color":"/score/color","marker":"marker"})")
        || !waitFor([&] { return dataStatus(secondId) == "Data ready" && pixel(second, Qt::yellow); }, 14000))
        return failure("live HTTP link");
    body = R"({"marker":"missing color"})";
    if (!waitFor([&] { return dataStatus(secondId) == "Data unavailable or invalid"; }, 6000) || !pixel(second, Qt::yellow))
        return failure("invalid HTTP response preserves the last picture");
    studio.saveProject(project);
    studio.openProject(project);
    const int beforeResume = requests;
    if (!waitFor([&] { return pixel(first, Qt::red) && pixel(second, Qt::yellow); }, 28000)
        || dataStatus(secondId) != "Graphics data feed paused" || requests != beforeResume)
        return failure("feed project restore with last valid values and HTTP paused");
    body = R"({"score":{"color":"#00ff00"},"marker":"window.unexpected"})";
    studio.startWebInputData(second);
    if (!waitFor([&] { return dataStatus(secondId) == "Data ready" && pixel(second, Qt::green); }, 6500)
        || requests <= beforeResume)
        return failure("resumed HTTP feed");

    const QDir folder(directory.path());
    const auto portableFolders = [&] { return folder.entryList({"LiveForge-Project-*"}, QDir::Dirs); };
    studio.exportPortableProject(QUrl::fromLocalFile(folder.absolutePath()), {directory.filePath("graphic.html")});
    if (!waitFor([&] { return !portableFolders().isEmpty(); }, 5000))
        return failure("portable graphics export");
    const auto portablePath = folder.filePath(portableFolders().first());
    QFile portableProject(portablePath + "/project.lfproject");
    QFile portableManifest(portablePath + "/manifest.json");
    if (!portableProject.open(QIODevice::ReadOnly) || !portableManifest.open(QIODevice::ReadOnly))
        return failure("portable graphics metadata");
    const auto storedProject = portableProject.readAll();
    const auto storedManifest = portableManifest.readAll();
    if (storedProject.contains("fixture-only-feed-token") || storedManifest.contains("fixture-only-feed-token")
        || storedProject.contains("score.csv") || storedManifest.contains("score.csv"))
        return failure("portable graphics export leaked a live feed reference");
    const auto entries = QJsonDocument::fromJson(storedProject).object().value("inputs").toArray();
    if (entries.size() != 2)
        return failure("portable graphics input inventory");
    for (const auto &entry : entries) {
        const auto source = entry.toObject();
        const auto expected = source.value("id") == firstId ? QStringLiteral("#ff0000") : QStringLiteral("#00ff00");
        if (source.contains("webDataFeed") || source.value("webData").toObject().value("color") != expected)
            return failure("portable graphics export did not preserve the last valid snapshot");
    }
    qInfo("PASS live CSV on Program, HTTP JSON refresh, source isolation, saved snapshots and portable feed isolation");
    return true;
}

static bool prepareRundownProbe(Studio &studio, const QUrl &project, const QStringList &files)
{
    if (files.size() != 2 || !probeRundownClock())
        return false;
    studio.appendPlaylist({QUrl::fromLocalFile(files[0]), QUrl::fromLocalFile(files[1])});
    const auto pattern = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    const auto now = QDateTime::currentDateTimeUtc();
    const auto due = now.addSecs(2).toString(pattern);
    if (!studio.addRundownStart(1, now.addSecs(-20).toString(pattern), "UTC", 0, false, 0).isEmpty()
        || !studio.addRundownStart(1, due, "UTC", 0, false, 15).isEmpty()
        || !studio.addRundownStart(1, now.addSecs(60).toString(pattern), "UTC", 0, false, 15).isEmpty())
        return false;
    const auto currentStart = studio.rundownStarts()[2].toMap().value("id").toString();
    if (!studio.addRundownStart(0, due, "UTC", 0, true, 15, currentStart).isEmpty()
        || studio.rundownStarts().size() != 3
        || studio.rundownStarts()[2].toMap().value("id") != currentStart)
        return false;
    const int originalProgram = studio.program();
    const auto rehearsal = studio.rehearseRundown();
    const auto hardStart = rehearsal.value(1).toMap();
    const auto softStart = rehearsal.value(2).toMap();
    if (rehearsal.size() != 3 || rehearsal.first().toMap().value("rehearsable").toBool()
        || hardStart.value("id").toString() != currentStart || !hardStart.value("rehearsable").toBool()
        || !hardStart.value("conflict").toBool() || softStart.value("hard").toBool()
        || studio.program() != originalProgram || studio.playlistRunning() || studio.rundownArmed())
        return false;
    qInfo("PASS rundown dry run orders simultaneous starts and leaves playback unchanged");
    studio.setRundownArmed(true);
    studio.setRundownHeld(true);
    studio.saveProject(project);
    if (!studio.rundownSaved() || !studio.rundownStarts()[1].toMap().value("conflict").toBool())
        return false;
    waitFor([] { return false; }, 2500);
    if (studio.playlistRunning())
        return false;
    studio.setRundownHeld(false);
    if (!waitFor([&] { return studio.playlistRunning() && studio.playlistIndex() == 0 && studio.program() == 2; }, 4500))
        return false;
    const auto starts = studio.rundownStarts();
    return starts[0].toMap().value("state") == QStringLiteral("Missed")
        && starts[1].toMap().value("state") == QStringLiteral("Superseded")
        && starts[2].toMap().value("state") == QStringLiteral("Started")
        && !starts[2].toMap().value("editable").toBool()
        && !studio.rehearseRundown().value(1).toMap().value("rehearsable").toBool()
        && !studio.addRundownStart(1, due, "UTC", 0, false, 15, currentStart).isEmpty();
}

static bool probeRundownInterruption(Studio &studio, const QUrl &project, const QStringList &files)
{
    if (files.size() != 2)
        return false;
    studio.appendPlaylist({QUrl::fromLocalFile(files[0]), QUrl::fromLocalFile(files[1])});
    const auto pattern = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    const auto now = QDateTime::currentDateTimeUtc();
    if (!studio.addRundownStart(1, now.addSecs(2).toString(pattern), "UTC", 0, false, 20).isEmpty()
        || !studio.addRundownStart(1, now.addSecs(5).toString(pattern), "UTC", 0, true, 20).isEmpty())
        return false;
    studio.setRundownArmed(true);
    studio.saveProject(project);
    bool wasOnAir = false;
    bool cutToBlack = false;
    const auto monitor = QObject::connect(&studio, &Studio::selectionChanged, &studio, [&] {
        if (studio.playlistRunning()) {
            if (wasOnAir && studio.program() != 2)
                cutToBlack = true;
            wasOnAir |= studio.program() == 2;
        }
    });
    studio.startPlaylist(0);
    waitFor([] { return false; }, 2850);
    const bool softWaited = studio.playlistRunning() && studio.playlistIndex() == 0 && studio.program() == 2
        && studio.rundownStarts()[0].toMap().value("state") == QStringLiteral("Pending");
    const bool interrupted = softWaited
        && waitFor([&] { return studio.playlistIndex() == 1 && studio.program() == 2; }, 5500);
    const auto starts = studio.rundownStarts();
    QObject::disconnect(monitor);
    studio.setRundownHeld(true);
    studio.stopPlaylist();
    return interrupted && !cutToBlack && starts[0].toMap().value("state") == QStringLiteral("Pending")
        && starts[1].toMap().value("state") == QStringLiteral("Started");
}

static bool probeRundownPreload(Studio &studio, const QUrl &project, const QStringList &files)
{
    if (files.size() != 2)
        return false;
    studio.appendPlaylist({QUrl::fromLocalFile(files[0]), QUrl::fromLocalFile(files[1])});
    if (!studio.setPlaylistRange(1, 300, 2200))
        return false;
    const auto due = QDateTime::currentDateTimeUtc().addSecs(4).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!studio.addRundownStart(1, due, "UTC", 0, true, 5).isEmpty())
        return false;
    studio.setRundownArmed(true);
    studio.saveProject(project);
    if (!waitFor([&] { return studio.rundownStarts()[0].toMap().value("state") == QStringLiteral("Ready"); }, 3400)
        || studio.playlistRunning() || studio.program() != 1)
        return false;
    return waitFor([&] { return studio.playlistRunning() && studio.playlistIndex() == 1 && studio.program() == 2; }, 5000);
}

static bool probeRundownFallback(Studio &studio, const QUrl &project, const QStringList &files, const QUrl &recording,
                                 bool interruptPicture)
{
    if (files.size() != 3 || recording.isEmpty() || studio.addMediaInput(QUrl::fromLocalFile(files[2])) < 0)
        return false;
    const auto fallback = studio.mediaInputs().first().toMap();
    const auto id = fallback.value("id").toString();
    const int slot = fallback.value("slot").toInt();
    const bool videoFallback = !fallback.value("image").toBool();
    studio.setPlaylistFallbackId(id);
    studio.setPlaylistRestoreProgram(true);
    studio.appendPlaylist({QUrl::fromLocalFile(files[0]), QUrl::fromLocalFile(files[1])});
    if (!interruptPicture && !studio.setPlaylistRange(0, 100, 1650))
        return false;
    const auto due = QDateTime::currentDateTimeUtc().addSecs(4).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!studio.addRundownStart(0, due, "UTC", 0, true, 10).isEmpty())
        return false;
    studio.setRundownArmed(true);
    studio.saveProject(project);
    studio.setPlaylistFallbackId({});
    studio.openProject(project);
    if (studio.playlistFallbackId() != id || !studio.rundownSaved() || studio.rehearsePlaylist(0).size() != 4) {
        qWarning() << "Could not restore the fallback configuration" << studio.rundownStatus() << studio.notice();
        return false;
    }
    const auto fallbackTransport = [&] { return studio.inputTransports().value(QString::number(slot)).toMap(); };
    if (videoFallback && !waitFor([&] {
            const auto input = studio.mediaInputs().value(0).toMap();
            return input.value("playlistFallbackReady").toBool() && !fallbackTransport().value("playing").toBool();
        }, 3000)) {
        qWarning() << "Fallback video did not preroll" << studio.mediaInputs() << studio.notice();
        return false;
    }
    studio.recordTo(recording);
    const bool started = waitFor([&] { return studio.playlistRunning() && studio.program() == 2; }, 6500);
    if (started && interruptPicture)
        waitFor([] { return false; }, 400);
    const bool played = started && (!interruptPicture || studio.interruptPlaylistPictureForTest())
        && waitFor([&] { return !studio.playlistRunning() && studio.program() == slot; }, interruptPicture ? 9500 : 4500);
    waitFor([] { return false; }, 1600);
    const bool fallbackAdvanced = !videoFallback || fallbackTransport().value("positionMs").toLongLong() > 600;
    studio.stopRecording();
    const bool closed = waitFor([&] { return studio.recordState() == "Idle"; }, 7500);
    if (!closed || !played || !fallbackAdvanced)
        qWarning() << "Fallback rehearsal failed" << started << played << fallbackAdvanced << studio.program()
                   << studio.recordState() << studio.notice();
    return closed && played && fallbackAdvanced;
}

static bool prepareChannelProfile(Studio &studio, const QUrl &project, const QStringList &files,
                                  const QString &slate, const QString &graphic)
{
    if (files.size() < 5 || slate.isEmpty() || graphic.isEmpty()
        || studio.addMediaInput(QUrl::fromLocalFile(slate)) < 0)
        return false;
    studio.setPlaylistFallbackId(studio.mediaInputs().first().toMap().value("id").toString());
    studio.setPlaylistRestoreProgram(true);
    studio.loadOverlay(QUrl::fromLocalFile(graphic));
    QList<QUrl> entries;
    for (const auto &file : files)
        entries.append(QUrl::fromLocalFile(file));
    studio.appendPlaylist(entries);
    const auto date = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    const auto now = QDateTime::currentDateTimeUtc();
    if (!studio.addRundownStart(0, now.addSecs(-20).toString(date), "UTC", 0, false, 0).isEmpty()
        || !studio.addRundownStart(0, now.addSecs(3).toString(date), "UTC", 0, true, 10).isEmpty())
        return false;
    studio.setRundownHeld(true);
    studio.setRundownArmed(true);
    studio.saveProject(project);
    if (!waitFor([&] { return QDateTime::currentDateTimeUtc() >= now.addSecs(4); }, 6500))
        return false;
    studio.setRundownHeld(false);
    return studio.rundownSaved() && waitFor([&] {
        return studio.playlistRunning() && studio.playlistIndex() == 0 && studio.program() == 2;
    }, 12000);
}

static bool runChannelProfile(Studio &studio, const QUrl &project, const QString &recording,
                              const QUrl &receiver, int seconds)
{
    if (seconds < 35 || seconds > 72 * 3600 || recording.isEmpty() || receiver.scheme() != "rtmp"
        || receiver.host() != "127.0.0.1" || receiver.port() < 1 || !receiver.userInfo().isEmpty())
        return false;
    studio.openProject(project);
    studio.setRundownHeld(true);
    if (!studio.rundownSaved() || !studio.rundownArmed() || studio.playlistFallbackId().isEmpty())
        return false;
    studio.setOverlay(true);
    studio.recordTo(QUrl::fromLocalFile(recording));
    studio.streamTo(receiver.toString(), true);
    if (!waitFor([&] { return studio.recordState() == "Recording" && studio.streamState() == "Sending"; }, 15000)) {
        qWarning() << "Channel outputs did not start" << studio.recordState() << studio.streamState() << studio.notice();
        return false;
    }
    QElapsedTimer latestFrame;
    const auto names = studio.playlistNames();
    QSet<int> aired;
    bool fallback = false, replayed = false;
    const auto picture = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&](bool program, const QImage &frame) {
            if (!program || frame.isNull())
                return;
            const auto graphic = frame.pixelColor(frame.width() / 8, frame.height() / 8);
            if (graphic.red() > 160 && graphic.blue() > 160 && graphic.green() < 80)
                latestFrame.start();
            const auto color = frame.pixelColor(frame.width() / 2, frame.height() / 2);
            const bool red = color.red() > 160, green = color.green() > 160, blue = color.blue() > 160;
            const int index = studio.playlistIndex();
            const auto name = names.value(index);
            if ((name == "blue.mp4" && blue && !red && !green)
                || (name == "cyan.mp4" && blue && green && !red)
                || (name == "yellow.mp4" && red && green && !blue))
                aired.insert(index);
            fallback |= green && !red && !blue;
            replayed |= red && !green && !blue;
        });
    studio.setRundownHeld(false);
    QElapsedTimer elapsed, interruption;
    elapsed.start();
    int reconnects = 0;
    const auto clockOrFailure = [&] {
        if (studio.streamState() != "Sending") {
            if (!interruption.isValid())
                interruption.start();
            if (interruption.hasExpired(20000))
                return true;
        } else if (interruption.isValid()) {
            ++reconnects;
            interruption.invalidate();
        }
        return replayed || studio.recordState() != "Recording"
            || (elapsed.hasExpired(5000) && (!latestFrame.isValid() || latestFrame.hasExpired(5000)))
            || elapsed.hasExpired(seconds * 1000);
    };
    QEventLoop session;
    QTimer watchdog;
    QObject::connect(&watchdog, &QTimer::timeout, &session, [&] {
        if (clockOrFailure())
            session.quit();
    });
    watchdog.start(250);
    session.exec();
    QObject::disconnect(picture);
    const auto expected = std::count_if(names.cbegin(), names.cend(), [](const auto &name) {
        return name == "blue.mp4" || name == "cyan.mp4" || name == "yellow.mp4";
    });
    const bool passed = elapsed.hasExpired(seconds * 1000) && expected >= 3 && aired.size() == expected && fallback && !replayed
        && reconnects > 0 && latestFrame.isValid() && !latestFrame.hasExpired(5000)
        && studio.recordState() == "Recording" && studio.streamState() == "Sending";
    qInfo() << "Channel elapsed ms" << elapsed.elapsed() << "cues aired" << aired.size() << "of" << expected
            << "fallback" << fallback << "replayed" << replayed << "reconnects" << reconnects
            << studio.recordState() << studio.streamState() << studio.notice();
    studio.stopStreaming();
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 15000) && passed;
}

static bool probeGuestReturns(Studio &studio, const QStringList &files, const QDir &directory)
{
    if (files.size() != 4 || !directory.exists())
        return false;
    QList<int> inputs;
    for (const auto &path : files) {
        const int slot = studio.addMediaInput(QUrl::fromLocalFile(path));
        if (slot < 0)
            return false;
        studio.configureInputAudio(slot, 1.0, false, false);
        studio.setInputLoop(slot, true);
        inputs.append(slot);
    }
    if (!waitFor([&] {
        const auto levels = studio.audioLevels();
        return std::all_of(inputs.cbegin(), inputs.cend(), [&levels](int slot) {
            return levels.value(QString::number(slot)).toDouble() > 0.025;
        });
    }, 6000))
        return false;
    constexpr qint64 bytesPerSecond = 48000 * 2 * sizeof(qint16);
    const auto silence = directory.filePath(QStringLiteral("self-only.pcm"));
    studio.setAuxiliarySend(inputs[0], true);
    if (!studio.probeGuestReturn(0, inputs[0], silence)
        || !waitFor([&] { return QFileInfo(silence).size() >= bytesPerSecond / 2; }, 3500))
        return false;
    studio.stopGuestReturn(0);
    for (const auto slot : inputs)
        studio.setAuxiliarySend(slot, true);

    const auto output = [&directory](int i) { return directory.filePath(QStringLiteral("guest-%1.pcm").arg(i)); };
    // Initialize the encoder before the PCM fixtures start their sample clocks.
    // Cold Windows encoder startup can otherwise consume the first routing phase.
    studio.recordTo(QUrl::fromLocalFile(directory.filePath(QStringLiteral("program.mkv"))));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 7000)) return false;
    if (!studio.probeGuestReturn(0, inputs[0], output(0)) || studio.probeGuestReturn(1, inputs[1], output(0)))
        return false;
    if (!studio.probeGuestReturn(1, inputs[1], output(1))
        || !studio.probeGuestReturn(2, inputs[2], output(2))
        || !studio.probeGuestReturn(3, inputs[3], output(3), inputs[2]))
        return false;
    const auto sending = [&studio](int i) {
        return studio.guestReturns().at(i).toMap().value("state").toString() == "Sending";
    };
    if (!waitFor([&] {
        return sending(0) && sending(1) && sending(2) && sending(3) && studio.recordState() == "Recording";
    }, 3500))
        return false;
    {
        const QString guestName = QStringLiteral("Rehearsal guest");
        bool renamedReturn = false;
        QObject observer;
        QObject::connect(&studio, &Studio::guestReturnsChanged, &observer, [&] {
            const auto route = studio.guestReturns().at(0).toMap();
            renamedReturn = route.value("source") == guestName && route.value("guestSlot") == inputs[0]
                && sending(0);
        });
        studio.renameMediaInput(inputs[0], guestName);
        if (!renamedReturn) {
            qWarning("The sending guest return did not show the renamed input.");
            return false;
        }
    }
    const auto waitSamples = [&](int i, qint64 bytes) {
        return waitFor([&] { return QFileInfo(output(i)).size() >= bytes; }, 4500);
    };
    if (!waitSamples(0, 2 * bytesPerSecond))
        return false;
    if (!studio.setGuestReturnShareAudio(1, inputs[0]))
        return false;
    studio.configureInputAudio(inputs[1], 1.0, true, false);
    studio.moveMediaInput(inputs[3], -1);
    if (!waitSamples(0, 4 * bytesPerSecond))
        return false;
    if (!studio.setGuestReturnShareAudio(1))
        return false;
    studio.configureInputAudio(inputs[2], 1.0, true, false);
    studio.removeMediaInput(inputs[2]);
    const auto removed = studio.guestReturns().at(2).toMap();
    const auto removedShare = studio.guestReturns().at(3).toMap();
    if (!removed.value("error").toBool() || !removedShare.value("error").toBool() || !sending(0) || !sending(1)
        || studio.recordState() != "Recording" || !waitSamples(0, 6 * bytesPerSecond))
        return false;
    for (int i = 0; i < inputs.size(); ++i)
        studio.stopGuestReturn(i);
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 4000);
}

static bool probeLayerColor(Studio &studio, const QString &clip, const QString &image, const QString &project,
                            const QString &recording)
{
    if (clip.isEmpty() || image.isEmpty() || project.isEmpty() || recording.isEmpty())
        return false;
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    studio.loadClip(local(clip));
    const int still = studio.addMediaInput(local(image));
    if (still < 0)
        return false;
    studio.editScene(0);
    const int sceneSlot = studio.sceneEditorSlot();
    studio.configureScene(2, -1, 40, 0, 0, 100);
    studio.configureLayer(0, still, 100, 0, 0, 100, true);
    studio.adjustLayerColor(0, 0, 100, 0, 0, false);
    studio.adjustLayerColor(2, 0, 100, 0, 0, false);
    const auto correction = studio.layerColors();
    studio.adjustLayerColor(2, 0, 100, 0, 0, true);
    if (!studio.layerColors()[2].toMap().value("bypass").toBool())
        return false;
    studio.undoSceneEdit();
    if (studio.layerColors() != correction || correction[0].toMap().value("saturation").toInt() != 0)
        return false;
    studio.saveProject(local(project));
    studio.adjustLayerColor(0, 0, 100, 100, 0, false);
    studio.openProject(local(project));
    if (studio.preview() != sceneSlot || studio.layerColors() != correction
        || !waitFor([&] { return studio.sourceState() == "Clip playing"; }, 4000))
        return false;
    studio.recordTo(local(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4500))
        return false;
    studio.take();
    studio.adjustLayerColor(0, 0, 100, 100, 0, false);
    studio.adjustLayerColor(2, 0, 100, 100, 0, true);
    const bool locked = studio.program() == sceneSlot && studio.layerColors() == correction;
    waitFor([] { return false; }, 2400);
    studio.select(1);
    studio.take();
    studio.editScene(0);
    studio.adjustLayerColor(0, 0, 100, 0, 0, true);
    studio.adjustLayerColor(2, 0, 100, 0, 0, true);
    waitFor([] { return false; }, 250);
    studio.take();
    waitFor([] { return false; }, 1800);
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 7500) && locked;
}

static bool probeLayerChroma(Studio &studio, const QString &clip, const QString &image, const QString &project,
                             const QString &recording)
{
    if (!studio.chromaAvailable() || clip.isEmpty() || image.isEmpty() || project.isEmpty() || recording.isEmpty())
        return false;
    qInfo("Chroma probe: loading clip and backdrop");
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    const int background = studio.addMediaInput(local(image));
    if (background < 0)
        return false;
    studio.loadClip(local(clip));
    studio.setInputLoop(2, true);
    studio.editScene(0);
    const int sceneSlot = studio.sceneEditorSlot();
    studio.configureScene(background, -1, 40, 0, 0, 100);
    studio.configureLayer(0, 2, 100, 0, 0, 100, true);
    studio.adjustLayerChroma(2, 1, 28);
    studio.tuneLayerChroma(2, 4, 96, 104);
    const auto chroma = studio.layerChroma();
    studio.saveProject(local(project));
    studio.adjustLayerChroma(2, 0, 20);
    qInfo("Chroma probe: reopening project");
    studio.openProject(local(project));
    if (studio.preview() != sceneSlot || studio.layerChroma() != chroma
        || chroma[2].toMap().value("mode").toInt() != 1)
        return false;
    studio.setLayerDespill(2, 100);
    studio.saveProject(local(project));
    studio.setLayerDespill(2, 0);
    studio.openProject(local(project));
    if (studio.layerChroma()[2].toMap().value("despill").toInt() != 100)
        return false;
    studio.setLayerDespill(2, 0);
    QColor backdrop, subject, unkeyed, greenFringe;
    QObject frames;
    QObject::connect(&studio, &Studio::monitorFrame, &frames,
        [&](bool program, const QImage &frame) {
            if (program || studio.preview() != sceneSlot || frame.isNull())
                return;
            const int y = frame.height() * 4 / 9;
            backdrop = frame.pixelColor(frame.width() * 3 / 16, y);
            subject = frame.pixelColor(frame.width() / 2, y);
            unkeyed = frame.pixelColor(frame.width() * 13 / 16, y);
            greenFringe = frame.pixelColor(frame.width() * 136 / 320, frame.height() / 6);
        });
    const auto waitForPreview = [&](const char *phase, auto predicate) {
        if (waitFor(predicate, 5000))
            return true;
        qWarning() << "Chroma Preview" << phase << backdrop << subject << unkeyed << greenFringe
                   << studio.sourceState() << studio.layerChroma().value(2);
        return false;
    };
    if (!waitForPreview("restored green key", [&] {
        return studio.sourceState() == "Clip playing" && backdrop.red() > 180 && backdrop.green() > 180
            && backdrop.blue() < 32 && subject.red() > 180 && subject.green() < 32 && subject.blue() < 32
            && unkeyed.red() < 32 && unkeyed.green() < 32 && unkeyed.blue() > 180;
    }))
        return false;
    studio.playClip(false);
    qInfo("Chroma probe: recording the green key");
    studio.recordTo(local(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4500))
        return false;
    studio.take();
    studio.adjustLayerChroma(2, 0, 28);
    studio.setLayerDespill(2, 100);
    const bool locked = studio.program() == sceneSlot && studio.layerChroma() == chroma;
    waitFor([] { return false; }, 1600);
    qInfo("Chroma probe: suppressing green spill");
    studio.select(1);
    studio.take();
    studio.editScene(0);
    studio.setLayerDespill(2, 100);
    if (!waitForPreview("green despill", [&] {
        return greenFringe.red() > 150 && std::abs(greenFringe.green() - greenFringe.red()) <= 12;
    }))
        return false;
    studio.take();
    waitFor([] { return false; }, 1400);
    qInfo("Chroma probe: switching to the blue key");
    studio.select(1);
    studio.take();
    studio.editScene(0);
    studio.tuneLayerChroma(2, 2, 100, 100);
    studio.adjustLayerChroma(2, 2, 28);
    const bool blueSelected = studio.layerChroma()[2].toMap().value("mode").toInt() == 2;
    if (!waitForPreview("blue key", [&] {
        return backdrop.red() < 35 && backdrop.green() > 180 && backdrop.blue() < 35
            && unkeyed.red() > 180 && unkeyed.green() > 180 && unkeyed.blue() < 35;
    }))
        return false;
    studio.take();
    waitFor([] { return false; }, 1800);
    qInfo("Chroma probe: disabling the key");
    studio.select(1);
    studio.take();
    studio.editScene(0);
    studio.adjustLayerChroma(2, 0, 28);
    if (!waitForPreview("key disabled", [&] {
        return backdrop.red() < 35 && backdrop.green() > 180 && backdrop.blue() < 35
            && unkeyed.red() < 35 && unkeyed.green() < 35 && unkeyed.blue() > 180;
    }))
        return false;
    studio.take();
    waitFor([] { return false; }, 1800);
    qInfo("Chroma probe: finalizing the recording");
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 7500) && locked && blueSelected;
}

static bool probeLayerMatte(Studio &studio, QQuickWindow &window, const QString &snapshot)
{
    auto *inspector = window.findChild<QObject *>(QStringLiteral("liveforgeSceneInspector"));
    auto *keyButton = window.findChild<QObject *>(QStringLiteral("liveforgeLayerChromaMode"));
    auto *toggle = window.findChild<QObject *>(QStringLiteral("liveforgeLayerMatteSwitch"));
    auto *display = window.findChild<QObject *>(QStringLiteral("liveforgeLayerMatteMonitor"));
    studio.editScene(0);
    const int initialProgram = studio.program();
    if (!inspector || !keyButton || !toggle || !display || !QMetaObject::invokeMethod(inspector, "open")
        || !inspector->setProperty("selectedLayer", 2) || !QMetaObject::invokeMethod(keyButton, "clicked")
        || !toggle->property("enabled").toBool())
        return false;

    QImage matte, program;
    QObject frames;
    QObject::connect(&studio, &Studio::layerMatteFrame, &frames, [&](const QImage &image) { matte = image; });
    QObject::connect(&studio, &Studio::monitorFrame, &frames, [&](bool onAir, const QImage &image) {
        if (onAir)
            program = image;
    });
    const auto coverage = [&matte](int part) {
        return matte.isNull() ? -1 : matte.pixelColor(matte.width() * part / 16, matte.height() * 4 / 9).red();
    };
    const auto checkMatte = [&](const char *step, auto predicate) {
        if (waitFor(predicate, 5000))
            return true;
        qWarning() << "Layer matte probe:" << step << coverage(3) << coverage(8) << coverage(13)
                   << "display visible" << display->property("visible").toBool()
                   << "Program" << studio.program() << studio.sourceState() << studio.layerChroma().value(2);
        return false;
    };
    const auto greenMatte = [&] {
        return coverage(3) >= 0 && coverage(3) < 8 && coverage(8) > 247 && coverage(13) > 247
            && display->property("hasPicture").toBool();
    };
    if (!toggle->setProperty("checked", true) || !checkMatte("green", greenMatte))
        return false;
    // Keep the same decoded plate while tuning each key and grabbing the workspace.
    studio.playClip(false);

    studio.tuneLayerChroma(2, 2, 100, 100);
    studio.adjustLayerChroma(2, 2, 28);
    if (!checkMatte("blue", [&] { return coverage(3) > 247 && coverage(8) > 247 && coverage(13) >= 0 && coverage(13) < 8; }))
        return false;
    studio.adjustLayerChroma(2, 3, 15);
    studio.tuneLayerChroma(2, 64, 100, 100);
    if (!checkMatte("luma", [&] { return coverage(3) > 247 && coverage(8) > 8 && coverage(8) < 220
                                       && coverage(13) >= 0 && coverage(13) < 8; }))
        return false;
    if (!inspector->setProperty("selectedLayer", 1)
        || !checkMatte("select unkeyed layer", [&] { return matte.isNull() && !display->property("visible").toBool(); })
        || !inspector->setProperty("selectedLayer", 2))
        return false;
    studio.tuneLayerChroma(2, 4, 96, 104);
    studio.adjustLayerChroma(2, 1, 28);
    if (!checkMatte("reopen green", greenMatte) || studio.program() != initialProgram)
        return false;
    if (!snapshot.isEmpty() && !window.grabWindow().save(snapshot))
        return false;

    studio.take();
    const bool onAir = checkMatte("on-air scene", [&] {
        if (!matte.isNull() || display->property("visible").toBool() || program.isNull())
            return false;
        const auto backdrop = program.pixelColor(program.width() * 3 / 16, program.height() * 4 / 9);
        const auto subject = program.pixelColor(program.width() / 2, program.height() * 4 / 9);
        return backdrop.red() > 180 && backdrop.green() > 180 && backdrop.blue() < 35
            && subject.red() > 180 && subject.green() < 35 && subject.blue() < 35;
    });
    if (onAir)
        qInfo("PASS green, blue and soft luma mattes in the scene inspector, layer changes and color Program output");
    return onAir;
}

static bool probeNestedScenes(Studio &studio, const QString &clip, const QString &project,
                              const QString &recording)
{
    if (clip.isEmpty() || project.isEmpty() || recording.isEmpty())
        return false;
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    studio.loadClip(local(clip));
    studio.editScene(0);
    const int child = studio.sceneEditorSlot();
    studio.configureScene(2, -1, 40, 0, 0, 100);
    studio.editScene(1);
    const int middle = studio.sceneEditorSlot();
    studio.configureScene(1, child, 45, 0, 0, 100);
    const int parent = studio.createScene();
    if (parent < 0)
        return false;
    studio.configureScene(middle, -1, 40, 0, 0, 100);
    studio.configureLayer(0, 2, 25, 100, 100, 100, true);
    studio.editScene(0);
    const auto before = studio.scene();
    studio.configureScene(parent, -1, 40, 0, 0, 100);
    if (studio.scene() != before || studio.notice().isEmpty())
        return false;
    studio.removeScene(child);
    if (studio.sceneCatalog().size() != 3 || studio.notice().isEmpty())
        return false;
    studio.select(parent);
    studio.saveProject(local(project));
    studio.openProject(local(project));
    if (studio.preview() != parent || studio.program() != 1 || !studio.notice().isEmpty()
        || !waitFor([&] { return studio.sourceState() == "Clip playing"; }, 4000))
        return false;
    QFile validProject(project);
    if (!validProject.open(QIODevice::ReadOnly))
        return false;
    auto invalid = QJsonDocument::fromJson(validProject.readAll()).object();
    auto entries = invalid.value("scenes").toArray();
    if (entries.size() != 3)
        return false;
    auto childEntry = entries[0].toObject();
    auto childLayout = childEntry.value("scene").toObject();
    childLayout.insert("backgroundSceneId", entries[2].toObject().value("id"));
    childEntry.insert("scene", childLayout);
    entries.replace(0, childEntry);
    invalid.insert("scenes", entries);
    QFile cyclicProject(project + ".cycle");
    if (!cyclicProject.open(QIODevice::WriteOnly) || cyclicProject.write(QJsonDocument(invalid).toJson()) < 0)
        return false;
    cyclicProject.close();
    studio.openProject(local(cyclicProject.fileName()));
    if (studio.notice().isEmpty() || studio.preview() != parent || studio.program() != 1) {
        qWarning() << "Cyclic project rejection changed the switcher state" << studio.notice()
                   << studio.preview() << studio.program();
        return false;
    }
    bool previewReady = false;
    QColor nestedColor, directColor;
    const auto monitor = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&](bool program, const QImage &frame) {
            if (program || frame.isNull())
                return;
            nestedColor = frame.pixelColor(frame.width() / 8, frame.height() * 7 / 36);
            directColor = frame.pixelColor(frame.width() * 7 / 8, frame.height() * 5 / 6);
            const auto magenta = [](const QColor &color) {
                return color.red() > 220 && color.green() < 25 && color.blue() > 220;
            };
            previewReady = magenta(nestedColor) && magenta(directColor);
        });
    const bool previewComposed = waitFor([&] { return previewReady; }, 6500);
    QObject::disconnect(monitor);
    if (!previewComposed) {
        qWarning() << "Preview did not show both insets before the nested scene Take"
                   << nestedColor << directColor << studio.sourceState() << studio.notice();
        return false;
    }
    QElapsedTimer takeTime;
    takeTime.start();
    const auto logAudio = [&] {
        const auto clipPeak = studio.audioLevels().value(QStringLiteral("2")).toDouble();
        qInfo("Nested audio at %lld ms: clip %.3f, Program %.3f, recorder %s",
              static_cast<long long>(takeTime.elapsed()), clipPeak, studio.peak(),
              qPrintable(studio.recordState()));
    };
    logAudio();
    QTimer audioTrace;
    QObject::connect(&audioTrace, &QTimer::timeout, &audioTrace, logAudio);
    audioTrace.start(200);
    studio.take();
    studio.editScene(0);
    studio.configureScene(0, -1, 40, 0, 0, 100);
    if (studio.sceneEditable() || studio.scene() != before || studio.program() != parent) {
        qWarning() << "Nested scene did not stay locked on Program after Take" << studio.notice()
                   << studio.program();
        return false;
    }
    studio.recordTo(local(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4000)) {
        qWarning() << "Nested Program recording did not start" << studio.recordState() << studio.notice();
        return false;
    }
    // Take restarts a newly introduced clip. Keep recording through the restart
    // so the verifier can check both the picture near the cut and settled audio.
    waitFor([] { return false; }, 4200);
    audioTrace.stop();
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 9000);
}

static bool probeNetworkInput(Studio &studio, const QUrl &address, const QString &recording, bool limitRetries,
                              const QString &guestReference)
{
    const bool discoverNdi = address.scheme() == "ndi" && address.host().isEmpty();
    if (!studio.acceptsNetworkAddress(address) || (!discoverNdi && address.host() != "127.0.0.1") || recording.isEmpty())
        return false;
    if (discoverNdi && (!studio.startNdiDiscovery() || !waitFor([&] {
            const auto sources = studio.ndiSources();
            return std::any_of(sources.cbegin(), sources.cend(), [&](const auto &entry) {
                return QUrl(entry.toMap().value("url").toString()) == address;
            });
        }, 8000))) {
        qWarning("The named NDI source did not appear in discovery");
        return false;
    }
    if (address.scheme() == "http") {
        const QUrl https("https://example.invalid/live.m3u8");
        const int web = studio.addMediaInput(https, false);
        const int network = studio.addNetworkInput(https, false);
        const int copy = studio.duplicateMediaInput(network);
        const auto inputs = studio.mediaInputs();
        if (web < 0 || network < 0 || copy < 0 || inputs.size() != 3 || !inputs[0].toMap().value("web").toBool()
            || !inputs[1].toMap().value("network").toBool() || !inputs[2].toMap().value("network").toBool()
            || studio.acceptsNetworkAddress(QUrl("https://user:password@example.invalid/live.m3u8"))) {
            qWarning("HTTPS browser and network input types did not stay distinct");
            return false;
        }
        studio.removeMediaInput(copy);
        studio.removeMediaInput(network);
        studio.removeMediaInput(web);

        const QUrl namedNdi("ndi:?name=Studio%20%28Slides%20%26%20Audio%29");
        const QUrl ndiEndpoint("ndi://127.0.0.1:5961");
        const int ndi = studio.addNetworkInput(namedNdi, false);
        const auto ndiProject = QUrl::fromLocalFile(recording + ".ndi.liveforge");
        studio.setNetworkRetryLimit(ndi, 1);
        studio.saveProject(ndiProject);
        studio.openProject(ndiProject);
        const auto ndiSource = studio.mediaInputs().value(0).toMap();
        if (ndi < 0 || !studio.acceptsNetworkAddress(ndiEndpoint)
            || studio.acceptsNetworkAddress(QUrl("ndi://127.0.0.1"))
            || studio.acceptsNetworkAddress(QUrl("ndi:?name=first&name=second"))
            || studio.acceptsNetworkAddress(QUrl("ndi://secret@127.0.0.1:5961"))
            || !ndiSource.value("network").toBool() || ndiSource.value("networkRetryLimit").toInt() != 1
            || ndiSource.value("name").toString() != "Studio (Slides & Audio)"
            || QUrl(ndiSource.value("path").toString()) != namedNdi) {
            qWarning("NDI addresses or the saved network input did not round-trip");
            return false;
        }
        studio.removeMediaInput(ndi);
    }
    const auto project = QUrl::fromLocalFile(recording + ".liveforge");
    const int slot = studio.addNetworkInput(address, false);
    if (slot < 0)
        return false;
    const auto entry = [&] { return studio.mediaInputs().value(0).toMap(); };
    const auto id = entry().value("id");
    const int limit = limitRetries ? 1 : -1;
    studio.setNetworkRetryLimit(slot, limit);
    studio.saveProject(project);
    studio.openProject(project);
    if (entry().value("id") != id || QUrl(entry().value("path").toString()) != address
        || !entry().value("network").toBool() || entry().value("networkRetryLimit").toInt() != limit
        || !studio.setMediaInputLoaded(slot, true))
        return false;
    const auto receiving = [&] { return entry().value("available").toBool(); };
    const auto sourcePeak = [&] { return studio.audioLevels().value(QString::number(slot)).toDouble(); };
    const auto audioPresent = [&] { return sourcePeak() > 0.02; };
    QStringList startupStates;
    const auto status = QObject::connect(&studio, &Studio::mediaInputsChanged, &studio, [&] {
        const auto current = entry();
        startupStates.append(current.value("state").toString() + " " + current.value("error").toString());
    });
    const bool rtmp = address.scheme() == "rtmp" || address.scheme() == "rtmps";
    const bool connected = waitFor(receiving, rtmp ? 26000 : 16000);
    QObject::disconnect(status);
    if (!connected) {
        qWarning().noquote() << "Network source did not start:" << entry().value("state").toString() << studio.notice();
        qWarning().noquote() << "Network startup states:" << startupStates;
        return false;
    }
    if (!waitFor(audioPresent, 4000)) {
        qWarning("Network source did not receive the audio fixture");
        return false;
    }
    const bool checkGuestReturn = !guestReference.isEmpty();
    const auto guestReturnSending = [&] {
        if (!checkGuestReturn)
            return true;
        const auto route = studio.guestReturns().value(0).toMap();
        return route.value("state") == QStringLiteral("Sending") && route.value("guestSlot").toInt() == slot
            && entry().value("id") == id;
    };
    if (checkGuestReturn) {
        const int otherGuest = studio.addAudioInput(QUrl::fromLocalFile(guestReference));
        if (otherGuest < 0)
            return false;
        studio.setProgramSend(otherGuest, false);
        studio.setAuxiliarySend(otherGuest, true);
        studio.setAuxiliarySend(slot, true);
        studio.playInput(otherGuest, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(otherGuest)).toDouble() > 0.02; }, 4000)
            || !studio.probeGuestReturn(0, slot, recording + QStringLiteral(".guest.pcm"))
            || !waitFor(guestReturnSending, 4000)) {
            qWarning("The mix-minus for the network guest did not start");
            return false;
        }
    }
    studio.select(slot);
    studio.take();
    if (!waitFor([&] { return studio.program() == slot && studio.peak() > 0.02; }, 4000)) {
        qWarning("Network audio did not reach Program before recording");
        return false;
    }
    studio.recordTo(QUrl::fromLocalFile(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4000))
        return false;
    std::fprintf(stderr, "Network Program recording\n");
    if (!waitFor([&] { return entry().value("state").toString() == "Reconnecting"; }, 14000)) {
        qWarning("Network source did not report the interruption");
        return false;
    }
    if (!waitFor([&] { return !audioPresent(); }, 2000)) {
        qWarning("Network audio did not go silent during the interruption");
        return false;
    }
    if (!guestReturnSending()) {
        qWarning("The guest return stopped during the input interruption");
        return false;
    }
    std::fprintf(stderr, "Network source reconnecting\n");
    if (limitRetries) {
        const auto exhausted = [&] {
            const auto current = entry();
            return current.value("state") == QStringLiteral("Disconnected")
                && current.value("networkRetries").toInt() == 1 && current.value("canRetryNetwork").toBool();
        };
        if (!waitFor(exhausted, 15000)) {
            qWarning() << "Network source did not stop after the configured retry" << entry().value("state");
            return false;
        }
        std::fprintf(stderr, "Network retries exhausted\n");
        waitFor([] { return false; }, 3800);
        if (!exhausted() || studio.program() != slot || studio.recordState() != "Recording")
            return false;
        studio.retryNetworkInput(slot);
    }
    if (!waitFor(receiving, 19000) || studio.program() != slot || studio.recordState() != "Recording" || !guestReturnSending()) {
        qWarning("Network source did not recover during Program recording");
        return false;
    }
    QColor programCenter;
    const auto monitor = QObject::connect(&studio, &Studio::monitorFrame, &studio,
        [&](bool program, const QImage &frame) {
            if (program && !frame.isNull())
                programCenter = frame.pixelColor(frame.width() / 2, frame.height() / 2);
        });
    const bool programRecovered = waitFor([&] {
        return programCenter.isValid() && programCenter.red() < 60 && programCenter.green() > 180
            && programCenter.blue() > 180 && audioPresent() && studio.peak() > 0.02;
    }, 8500);
    QObject::disconnect(monitor);
    if (!programRecovered) {
        qWarning() << "Program recovery detail" << "input" << entry().value("state").toString()
                   << "center pixel" << programCenter << "input peak" << sourcePeak()
                   << "decoder audio reached bridge" << entry().value("receivedNetworkAudio").toBool()
                   << "Program peak" << studio.peak() << "recorder" << studio.recordState()
                   << "engine notice" << studio.notice();
    } else {
        std::fprintf(stderr, "Network source recovered\n");
        waitFor([] { return false; }, 3400);
    }
    const bool guestReturnRetained = guestReturnSending();
    if (checkGuestReturn)
        studio.stopGuestReturn(0);
    studio.stopRecording();
    const bool finalized = waitFor([&] { return studio.recordState() == "Idle"; }, 9000);
    return programRecovered && guestReturnRetained && finalized;
}

static bool probeTelestrator(Studio &studio, const QString &image, const QString &recording)
{
    if (image.isEmpty() || recording.isEmpty())
        return false;
    studio.select(1);
    studio.take();
    studio.loadOverlay(QUrl::fromLocalFile(image));
    studio.setOverlay(true);
    studio.recordTo(QUrl::fromLocalFile(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 6000))
        return false;
    const auto holdPicture = [] { waitFor([] { return false; }, 1100); };
    holdPicture();
    studio.setTelestratorLive(true);
    if (!studio.telestratorLive())
        return false;
    studio.drawTelestratorStroke({.35, .50}, {.65, .50}, 27, QColor(Qt::red), false);
    studio.drawTelestratorStroke({.22, .66}, {.22, .66}, 25, QColor(Qt::green), false);
    holdPicture();
    studio.drawTelestratorStroke({.49, .50}, {.51, .50}, 65, QColor(Qt::white), true);
    holdPicture();
    studio.setTelestratorLive(false);
    holdPicture();
    studio.setTelestratorLive(true);
    holdPicture();
    studio.clearTelestrator();
    holdPicture();
    studio.setTelestratorLive(false);
    studio.stopRecording();
    return waitFor([&] { return studio.recordState() == "Idle"; }, 9000);
}

static bool probeOverlays(Studio &studio, const QString &image, const QString &project,
                          const QString &recording)
{
    if (image.isEmpty() || recording.isEmpty())
        return false;
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    const auto channel = [&studio](int index) { return studio.overlayChannels()[index].toMap(); };
    const auto live = [&channel](int index) { return channel(index).value("live").toBool(); };
    const auto pause = [](int milliseconds) {
        QEventLoop loop;
        QTimer::singleShot(milliseconds, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
    };
    studio.select(0);
    studio.take();
    studio.setTone(true);
    const int input = studio.addMediaInput(local(image));
    if (input < 0
        || !studio.prepareTitle(0, 0, QStringLiteral("Alex Moreno"), QStringLiteral("Studio host"))
        || !studio.prepareTitle(1, 1, QStringLiteral("2 : 1"), QStringLiteral("Second half"))
        || !studio.prepareOverlayInput(2, input, 2)
        || !waitFor([&] { return studio.mediaInputs()[0].toMap().value("state").toString() == "Ready"; }, 4000)) {
        qWarning() << "Overlay setup failed" << studio.notice() << studio.mediaInputs();
        return false;
    }

    QImage preview;
    QObject previewReceiver;
    QObject::connect(&studio, &Studio::channelOverlayPreview, &previewReceiver, [&preview](const QImage &frame) {
        preview = frame;
    });
    studio.previewOverlay(2);
    // The composition tap starts asynchronously and can initially publish an
    // empty frame. Wait for the expected opaque and transparent regions.
    if (!waitFor([&] { return !preview.isNull() && preview.pixelColor(460, 253).alpha() >= 200
        && preview.pixelColor(535, 292).alpha() <= 30; }, 2500)) {
        preview.save(project + ".preview.png");
        qWarning() << "Overlay preview alpha failed" << preview.size() << studio.notice();
        return false;
    }
    studio.clearOverlayPreview();
    for (int slot = 0; slot < 3; ++slot)
        studio.takeOverlayChannel(slot);
    if (!waitFor([&] { return live(0) && live(1) && live(2); }, 3500))
        return false;
    studio.removeMediaInput(input);
    if (studio.mediaInputs().size() != 1)
        return false;
    studio.recordTo(local(recording));
    if (!waitFor([&] { return studio.recordState() == "Recording"; }, 3000))
        return false;
    pause(1400);
    if (!studio.prepareTitle(0, 0, QStringLiteral("Morgan Woods"), QStringLiteral("Interview guest")))
        return false;
    studio.previewOverlay(0);
    if (preview.isNull() || channel(0).value("liveName") != "Alex Moreno")
        return false;
    pause(1400);
    studio.takeOverlayChannel(0);
    if (!waitFor([&] { return channel(0).value("liveName") == "Morgan Woods"; }, 2800)
        || !live(1) || !live(2))
        return false;
    pause(1400);
    studio.hideOverlayChannel(1);
    if (!live(0) || live(1) || !live(2))
        return false;
    pause(1400);
    studio.select(1);
    studio.take();
    if (studio.program() != 1 || studio.recordState() != "Recording")
        return false;
    pause(1300);
    studio.toggleBlackout();
    pause(1000);
    studio.toggleBlackout();
    pause(1700);
    studio.stopRecording();
    if (!waitFor([&] { return studio.recordState() == "Idle"; }, 9000))
        return false;
    studio.hideOverlayChannel(2);
    studio.removeMediaInput(input);
    if (studio.mediaInputs().size() != 1)
        return false;
    studio.saveProject(local(project));
    studio.openProject(local(project));
    if (!studio.notice().isEmpty() || live(0) || live(1) || live(2)
        || channel(0).value("headline") != "Morgan Woods" || channel(1).value("headline") != "2 : 1"
        || channel(2).value("source").toInt() != input)
        return false;
    studio.clearOverlayChannel(2);
    studio.removeMediaInput(input);
    return studio.mediaInputs().isEmpty();
}

static bool probeSourceChanges(Studio &studio, const QStringList &files, const QString &project,
                               const QString &recording)
{
    if (files.size() != 4 || recording.isEmpty())
        return false;
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    const int slot = studio.addMediaInput(local(files[0]));
    if (slot < 0)
        return false;
    const auto input = [&] { return studio.mediaInputs().constFirst().toMap(); };
    const auto id = input().value("id").toString();
    studio.renameMediaInput(slot, QStringLiteral("Changing source"));
    studio.editScene(0);
    studio.configureScene(1, -1, 40, 0, 0, 100);
    studio.configureLayer(0, slot, 100, 0, 0, 100, true);
    studio.editScene(1);
    studio.configureScene(1, slot, 40, 80, 60, 100);
    const auto finished = [&] { return !input().value("replacing").toBool(); };
    const auto matches = [&](int index, bool image, bool web) {
        const auto current = input();
        return current.value("name").toString() == "Changing source"
            && current.value("id").toString() == id && current.value("slot").toInt() == slot
            && current.value("path").toString() == files[index] && current.value("loaded").toBool()
            && current.value("image").toBool() == image && current.value("web").toBool() == web;
    };
    const auto replace = [&](int index, bool image, bool web) {
        return studio.changeMediaSource(id, local(files[index]))
            && waitFor(finished, 13500) && matches(index, image, web);
    };

    studio.select(slot);
    studio.take();
    if (studio.changeMediaSource(id, local(files[1])) || !matches(0, false, false))
        return false;
    studio.select(1);
    studio.take();

    studio.changeMediaSource(id, local(files[3]));
    if (!waitFor(finished, 4000) || !matches(0, false, false))
        return false;
    if (!studio.changeMediaSource(id, local(files[1])))
        return false;
    studio.editScene(1);
    studio.take();
    if (!waitFor(finished, 1000) || !matches(0, false, false))
        return false;
    studio.select(1);
    studio.take();

    if (!replace(1, true, false))
        return false;
    studio.editScene(0);
    waitFor([] { return false; }, 300);
    studio.take();
    studio.recordTo(local(recording));
    waitFor([] { return false; }, 1350);
    studio.select(1);
    studio.take();

    if (!replace(2, false, true))
        return false;
    studio.editScene(0);
    waitFor([] { return false; }, 300);
    studio.take();
    waitFor([] { return false; }, 1700);
    studio.stopRecording();
    if (!waitFor([&] { return studio.recordState() == "Idle"; }, 9000))
        return false;
    studio.saveProject(local(project));
    studio.openProject(local(project));
    if (!matches(2, false, true))
        return false;
    studio.editScene(1);
    if (studio.scene().value("inset").toInt() != slot)
        return false;
    studio.editScene(0);
    if (studio.extraLayers().constFirst().toMap().value("source").toInt() != slot
        || !replace(0, false, false) || studio.duplicateMediaInput(slot) < 0)
        return false;
    const auto stored = studio.mediaInputs().constLast().toMap();
    if (!studio.changeMediaSource(stored.value("id").toString(), local(files[1])))
        return false;
    const auto changedStored = studio.mediaInputs().constLast().toMap();
    return changedStored.value("id") == stored.value("id")
        && changedStored.value("image").toBool() && !changedStored.value("loaded").toBool();
}

int main(int argc, char **argv)
{
    if (argc == 2 && qstrcmp(argv[1], LiveForgeAutomation::workerArgument) == 0)
        return LiveForgeAutomation::runScriptWorker();
#if defined(Q_OS_WIN)
    const bool traceShutdown = qEnvironmentVariableIsSet("LIVEFORGE_TRACE_SHUTDOWN");
    const auto qtShutdown = qScopeGuard([traceShutdown] {
        if (traceShutdown)
            std::fputs("Qt shutdown: complete\n", stderr);
    });
#endif
    QGuiApplication app(argc, argv);
    std::unique_ptr<StartupScreen> splash;
    if (argc == 1 || app.arguments().contains(QStringLiteral("--project")) || app.arguments().contains(QStringLiteral("--loading-snapshot"))) {
        splash = std::make_unique<StartupScreen>();
        splash->stage(QStringLiteral("Loading media components…"));
        const int capture = app.arguments().indexOf(QStringLiteral("--loading-snapshot"));
        if (capture >= 0 && capture + 1 < app.arguments().size()) {
            if (!waitFor([&] { return splash->isExposed(); }, 1500)) return 42;
            splash->paint();
            if (!splash->screen()->grabWindow(splash->winId()).save(app.arguments()[capture + 1])) return 42;
        }
    }
#if defined(Q_OS_WIN)
    const QDir executableFolder(QCoreApplication::applicationDirPath());
    if (executableFolder.exists("gstreamer-1.0")) {
        qputenv("GST_PLUGIN_SYSTEM_PATH_1_0", executableFolder.filePath("gstreamer-1.0").toUtf8());
        qputenv("GST_PLUGIN_SCANNER", executableFolder.filePath("gst-plugin-scanner.exe").toUtf8());
        qputenv("GIO_EXTRA_MODULES", executableFolder.filePath("gio-modules").toUtf8());
        if (!qEnvironmentVariableIsSet("SSL_CERT_FILE"))
            qputenv("SSL_CERT_FILE", executableFolder.filePath("ca-bundle.crt").toUtf8());
    }
#endif
    // The app owns its command line. Do not forward destination URLs to GStreamer.
    gst_init(nullptr, nullptr);
#if defined(Q_OS_WIN)
    // Drain GStreamer resources before Windows enters DLL process detach.
    const auto gstShutdown = qScopeGuard([traceShutdown] {
        if (traceShutdown) {
            std::fputs("GStreamer shutdown: starting\n", stderr);
            std::fflush(stderr);
        }
        gst_deinit();
        if (traceShutdown)
            std::fputs("GStreamer shutdown: complete\n", stderr);
    });
    // Keep automatic metadata discovery on the same software path as playback.
    // Discoverer creates its own decodebin and cannot inherit uridecodebin's
    // force-sw-decoders setting; D3D decoders can stall its worker on CPU caps.
    auto *videoDecoders = gst_element_factory_list_get_elements(GST_ELEMENT_FACTORY_TYPE_DECODER | GST_ELEMENT_FACTORY_TYPE_MEDIA_VIDEO, GST_RANK_NONE);
    for (auto *item = videoDecoders; item; item = item->next) {
        auto *factory = GST_ELEMENT_FACTORY(item->data);
        if (gst_element_factory_list_is_type(factory, GST_ELEMENT_FACTORY_TYPE_HARDWARE))
            gst_plugin_feature_set_rank(GST_PLUGIN_FEATURE(factory), GST_RANK_NONE);
    }
    gst_plugin_feature_list_free(videoDecoders);
#endif
    AudioProcessing::registerElement();
    ColorLut::registerElement();
    VideoDelay::registerElement();
    InputFraming::registerElement();
    app.setApplicationName(QStringLiteral("LiveForge"));
    app.setApplicationVersion(QStringLiteral(LIVEFORGE_VERSION));
    app.setDesktopFileName(QStringLiteral("liveforge"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("LiveForge live production"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption loadingSnapshot("loading-snapshot", "Capture the startup loading screen.", "path");
    parser.addOption(loadingSnapshot);
    const QCommandLineOption systemCheck("system-check", "Report installed media components without opening an output.");
    const QCommandLineOption smoke("smoke", "Record a test output for the given number of seconds.", "seconds");
    const QCommandLineOption bankSyncRoute("bank-sync-route", "Record a media-bank sync probe through a direct input or a canvas.", "direct|canvas");
    const QCommandLineOption bankSyncAux("bank-sync-aux", "Record Aux 1 audio in the media-bank sync probe.");
    parser.addOptions({bankSyncRoute, bankSyncAux});
    const QCommandLineOption baseProfile("base-profile", "Record and stream two videos and two HTML sources concurrently.", "seconds");
    parser.addOption(baseProfile);
    const QCommandLineOption productionProfile("production-profile", "Record and stream four videos and four HTML sources at 1080p60.", "seconds");
    parser.addOption(productionProfile);
    const QCommandLineOption recording("record", "Recording base path for the development smoke test.", "path");
    const QCommandLineOption segmentSeconds("segment-seconds", "Recording segment duration limit (0 disables it).", "seconds", "60");
    const QCommandLineOption segmentMebibytes("segment-mib", "Recording segment size limit (0 disables it).", "MiB", "0");
    parser.addOptions({segmentSeconds, segmentMebibytes});
    const QCommandLineOption audioDelay("program-audio-delay", "Apply a Program audio delay to a development test.", "ms");
    const QCommandLineOption programHd("program-hd", "Use the 720p profile for Recorder A in the smoke test.");
    const QCommandLineOption secondaryHd("secondary-hd", "Use the 720p profile for Recorder B and ISO in the smoke test.");
    const QCommandLineOption programProfile("program-profile", "Select the Recorder A profile in the smoke test.", "index");
    const QCommandLineOption secondaryRecordingProfile("secondary-profile", "Select the Recorder B and ISO profile in the smoke test.", "index");
    const QCommandLineOption overlappingOutputs("overlapping-outputs", "Keep the production probe outputs running together.");
    const QCommandLineOption stream("local-rtmp", "Optional loopback RTMP receiver for the smoke test.", "url");
    const QCommandLineOption extraRtmp("extra-local-rtmp", "Additional loopback RTMP receivers for the smoke test.", "url");
    parser.addOption(extraRtmp);
    const QCommandLineOption rtmpAuxTone("rtmp-aux-tone", "Use this test file on Aux 7 for loopback RTMP.", "path");
    const QCommandLineOption srt("local-srt", "Optional loopback SRT receiver for the smoke test.", "url");
    const QCommandLineOption srtListenerTest("srt-listener-test", "Verify loopback listeners while Program records.", "port");
    const QCommandLineOption srtRoutesTest("srt-routes-test", "Verify four parallel loopback senders and isolate a sender failure.", "port");
    const QCommandLineOption srtVideoSourcesTest("srt-video-sources-test", "Choose distinct pictures in the parallel SRT test.");
    const QCommandLineOption srtInternalRoutesTest("srt-internal-routes-test", "Publish the saved internal routes in the parallel SRT test.");
    const QCommandLineOption multitrackRecordTest("multitrack-record-test", "Verify bus and source track routing through recording rollover.", "directory");
    const QCommandLineOption clip("clip", "Optional local video for the smoke or input canvas test.", "path");
    const QCommandLineOption disconnect("expect-stream-loss", "Require loopback receiver failure during the smoke test.");
    const QCommandLineOption recoverStream("expect-stream-recovery", "Require a loopback reconnect while recording continues.");
    const QCommandLineOption cancelRetry("cancel-stream-retry", "Cancel the first RTMP retry while recording continues.");
    const QCommandLineOption audioMixTest("audio-mix-test", "Verify input faders, mute and follow-video in a recording.", "project");
    const QCommandLineOption monitorProbe("monitor-probe", "Verify monitor audio without using an audio device.");
    const QCommandLineOption showAudioMixer("show-audio-mixer", "Open Audio mixer for desktop inspection.");
    const QCommandLineOption showGuestReturns("show-guest-returns", "Open Guest returns for desktop inspection.");
    const QCommandLineOption guestReturnsTest("guest-returns-test", "Verify four returns using audio files and isolated captures.", "directory");
    const QCommandLineOption overlay("overlay", "Optional PNG or local HTML graphic for the smoke test.", "path");
    const QCommandLineOption snapshot("ui-snapshot", "Capture the desktop after the monitors start.", "path");
    const QCommandLineOption multiviewSnapshot("multiview-snapshot", "Capture the Multiview window.", "path");
    const QCommandLineOption projectHistory("project-history", "Verify in-place save and recovery of the preceding revision.", "new project path");
    const QCommandLineOption projectPortability("project-portability-test", "Verify portable copies and studio profiles.");
    const QCommandLineOption writePortableFixture("write-portable-fixture", "Save the project portability test fixture.", "folder");
    const QCommandLineOption readPortableFixture("read-portable-fixture", "Verify the same portability fixture on another system.", "folder");
    parser.addOptions({projectPortability, writePortableFixture, readPortableFixture});
    const QCommandLineOption cameraProbe("camera-probe", "Count camera frames without storing them.", "device name");
    const QCommandLineOption cameraAudioProbe("camera-audio-probe",
        "Count samples from a named camera audio device without storing them.", "device name");
    const QCommandLineOption cameraLifecycle("camera-lifecycle", "Exercise assignment and safe removal during a camera probe.");
    const QCommandLineOption cameraProject("camera-project", "Save and restore a physical camera during its probe.", "path");
    const QCommandLineOption cameraRecovery("camera-recovery", "Simulate a capture interruption and verify automatic recovery.");
    const QCommandLineOption missingCameraProject("missing-camera-project", "Verify an unavailable camera in a saved project.", "path");
    const QCommandLineOption manual("manual-switcher", "Exercise the T-bar and fade to black during a smoke test.");
    const QCommandLineOption cameraSlot("camera-slot", "Camera probe slot, A or B.", "slot", "A");
    const QCommandLineOption playlistClip("playlist-clip", "Append a file or missing path to the development playlist.", "path");
    const QCommandLineOption repeatPlaylist("playlist-repeat", "Loop the development playlist.");
    const QCommandLineOption playlistProject("playlist-project", "Apply playlist project round trip in the smoke test.", "path");
    const QCommandLineOption playlistLiveEdit("playlist-live-edit", "Reorder three playlist clips while the first plays.");
    const QCommandLineOption playlistNext("playlist-next", "Advance from the first clip past an unavailable clip.");
    const QCommandLineOption playlistTrim("playlist-trim", "Exercise a trimmed segment of the first playlist clip.");
    const QCommandLineOption playlistPreload("playlist-preload", "Verify the trimmed second clip is ready before the first ends.");
    const QCommandLineOption playlistTimingTest("playlist-timing-test", "Verify discovered and trimmed playlist durations.");
    const QCommandLineOption playlistReturn("playlist-return", "Restore the previous Program source after the playlist ends.");
    const QCommandLineOption rundownTest("rundown-test", "Verify schedules, the restart cursor, the writer lease, or Channel playout.", "scenario");
    const QCommandLineOption startupProject("project", "Open a saved project when LiveForge starts.", "path");
    const QCommandLineOption iso("iso", "Record the loaded clip in isolation during a smoke test.", "path");
    const QCommandLineOption isoAudio("iso-audio", "Include source audio in the isolated recording.");
    const QCommandLineOption isoThroughout("iso-throughout", "Keep the isolated clip recording until Program stops.");
    const QCommandLineOption clipIsoTransportTest("clip-iso-transport-test", "Test clip transport while recording a source ISO.", "file");
    parser.addOption(clipIsoTransportTest);
    const QCommandLineOption secondIso("second-iso", "Also isolate the video supplied with --bank-file.", "path");
    const QCommandLineOption micProbe("mic-probe", "Verify default audio input without storing or streaming samples.");
    const QCommandLineOption inputControlsTest("input-controls-test", "Verify Cut, Fade, T-bar exchange and input removal.", "image");
    parser.addOption(inputControlsTest);
    const QCommandLineOption mixerControlsTest("mixer-controls-test", "Verify five audio-only inputs, master and source framing.", "directory");
    const QCommandLineOption inputCanvasTest("input-canvas-test", "Verify per-input layers, full-size viewer, seek and persistence.", "directory");
    const QCommandLineOption inputCameraTest("input-camera-test", "Verify virtual camera parallax and project restoration.", "directory");
    const QCommandLineOption streamStatusTest("stream-status-test", "Verify invalid and unreachable stream diagnostics.");
    const QCommandLineOption remoteControlTest("remote-control-test", "Verify authenticated loopback controller requests.");
    const QCommandLineOption titleDataFeedTest("title-data-feed-test", "Verify HTTP title data and project restoration.");
    parser.addOption(titleDataFeedTest);
    const QCommandLineOption deckLinkTest("decklink-output-test", "Verify DeckLink output transport with software receivers.");
    const QCommandLineOption screenCaptureTest("screen-capture-test", "Verify the screen capture bridge and recovery using a synthetic source.", "recording");
    parser.addOption(screenCaptureTest);
    const QCommandLineOption ndiOutputTest("ndi-output-test", "Exercise an NDI Program sender and simulate an output failure.", "sender name");
    const QCommandLineOption ndiInternalRouteTest("ndi-internal-route-test", "Publish an internal route during the NDI sender test.");
    const QCommandLineOption ndiTallyTest("ndi-tally-test", "Verify Preview and Program tally at a synthetic NDI sender.");
    const QCommandLineOption virtualCameraProbe("virtual-camera-probe",
        "Expose Program color bars on the virtual camera for a software receiver.", "seconds");
    const QCommandLineOption virtualAudioProbe("virtual-audio-probe",
        "Route a Program test tone to a named audio device during the virtual camera probe.", "device");
    const QCommandLineOption videoDelayTest("video-delay-test", "Verify input video delay with a bank file and save its project.", "project");
    const QCommandLineOption pdfInputTest("pdf-input-test", "Verify native PDF page changes and project restoration.", "directory");
    parser.addOptions({inputCanvasTest, inputCameraTest, streamStatusTest, remoteControlTest, deckLinkTest, videoDelayTest, pdfInputTest});
    parser.addOptions({virtualCameraProbe, virtualAudioProbe, ndiOutputTest, ndiInternalRouteTest, ndiTallyTest});
    const QCommandLineOption inputTransportTest("input-transport-test", "Verify input transport, take restart and media lists.", "directory");
    parser.addOption(inputTransportTest);
    const QCommandLineOption browserInteractionTest("browser-interaction-test", "Verify browser clicks, text, scrolling, zoom and audio.", "HTML fixture");
    const QCommandLineOption webGraphicsDataTest("web-graphics-data-test", "Verify isolated JSON snapshots and safe HTML graphic promotion.");
    parser.addOptions({mixerControlsTest, browserInteractionTest, webGraphicsDataTest});
    const QCommandLineOption panelsTest("panels-test", "Verify independent non-modal operator windows.", "directory");
    const QCommandLineOption inputViewerGuidesTest("input-viewer-guides-test", "Verify safe-area guides in the input viewer.");
    parser.addOptions({panelsTest, inputViewerGuidesTest});
    const QCommandLineOption screenProbe("screen-probe", "Verify screen capture, stopping it and restoring a project.",
                                         "project path");
    const QCommandLineOption sceneTest("scene-test", "Verify a configured scene and write its project.", "path");
    const QCommandLineOption sceneColorTest("scene-color-test", "Verify color correction in a recorded scene.", "project");
    const QCommandLineOption sceneChromaTest("scene-chroma-test", "Verify chroma keying in a recorded scene.", "project");
    const QCommandLineOption nestedSceneTest("nested-scene-test", "Verify nested scenes and write the project.", "path");
    const QCommandLineOption videoTallyTest("video-tally-test", "Verify Preview and Program tally for nested and overlaid sources.");
    const QCommandLineOption networkInputTest("network-input-test", "Verify a loopback input during a sender restart.", "address");
    const QCommandLineOption networkRetryLimitTest("network-retry-limit-test", "Verify a bounded retry and operator recovery in the loopback input test.");
    const QCommandLineOption displaySnapshot("display-snapshot", "Capture the fullscreen Program window.", "path");
    const QCommandLineOption backupRecord("record-backup", "Record a second copy of Program during the smoke test.", "path");
    const QCommandLineOption backupFailure("expect-backup-failure", "Require Recorder B failure without interrupting Recorder A.");
    const QCommandLineOption backupAux("backup-aux", "Route a test clip to Recorder B through Aux 1.");
    const QCommandLineOption keepBlackoutAudio("keep-blackout-audio", "Keep Program audio live during the fade-to-black test.");
    const QCommandLineOption bankTest("bank-test", "Verify two independent inputs and project persistence.", "project");
    const QCommandLineOption bankFile("bank-file", "Input-bank fixture used by the smoke test.", "path");
    const QCommandLineOption layerTest("layer-test", "Exercise extra layer order during the input-bank smoke test.");
    const QCommandLineOption showLayers("show-layers", "Open the layers editor for desktop UI inspection.");
    const QCommandLineOption layerMatteTest("layer-matte-test", "Verify the scene inspector matte with the chroma test project.", "project");
    parser.addOption(layerMatteTest);
    const QCommandLineOption showOverlays("show-overlays", "Open the overlays editor for desktop UI inspection.");
    const QCommandLineOption showTelestrator("show-telestrator", "Open the telestrator for desktop UI inspection.");
    parser.addOption(showTelestrator);
    const QCommandLineOption overlayTest("overlay-test", "Exercise independent overlays and restore a project.", "path");
    const QCommandLineOption telestratorTest("telestrator-test", "Exercise drawing and erasing over a Program recording.");
    parser.addOption(telestratorTest);
    const QCommandLineOption liveZoomTest("live-zoom-test", "Stress live overlay framing with a red/green/red clip.", "clip");
    parser.addOption(liveZoomTest);
    const QCommandLineOption showLibrary("show-library", "Open the media library for desktop UI inspection.");
    const QCommandLineOption showInputMenu("show-add-input", "Open Add input for desktop UI inspection.");
    const QCommandLineOption showInputActions("show-input-actions", "Open the scene settings menu for desktop UI inspection.");
    const QCommandLineOption showSourceChange("show-source-change", "Open Change source from a library fixture.", "path");
    const QCommandLineOption inputTilesTest("input-tiles-test", "Verify the switcher tiles with a local still.", "path");
    const QCommandLineOption showSceneLayouts("show-scene-layouts", "Open the scene layout chooser for inspection.");
    const QCommandLineOption showLumaScope("show-luma-scope", "Open the luma histogram for inspection.");
    const QCommandLineOption showVideoScope("show-video-scope", "Open a video scope for inspection.", "histogram|waveform|vectorscope");
    const QCommandLineOption scopeProgram("scope-program", "Inspect Program instead of Preview in the video scope.");
    const QCommandLineOption sourceChangeTest("source-change-test", "Verify replacement across input kinds and save the project.", "project path");
    const QCommandLineOption libraryTest("library-test", "Verify media library operations and save a project.", "project");
    const QCommandLineOption catalogTest("media-catalog-test", "Verify 1,000 catalog entries with one loaded input.", "project");
    parser.addOption(catalogTest);
    const QCommandLineOption libraryImage("library-image", "Local still image for library verification.", "path");
    const QCommandLineOption browserSource("browser-source", "Browser input used during a recording smoke test.", "file or HTTPS URL");
    const QCommandLineOption browserProject("browser-project", "Save and reopen the browser input project.", "path");
    const QCommandLineOption dualSceneTest("dual-scene-test", "Duplicate and edit a scene while the original is on air.");
    parser.addOptions({sourceChangeTest, showSourceChange, projectHistory, browserSource, browserProject, libraryImage, libraryTest, showLibrary, showInputMenu, showInputActions, dualSceneTest, showLayers, showOverlays, overlayTest, layerTest, bankTest, bankFile, keepBlackoutAudio, backupAux, backupFailure, backupRecord, displaySnapshot, sceneTest, sceneColorTest, sceneChromaTest, micProbe, screenProbe, iso, smoke, recording, stream, rtmpAuxTone, clip, disconnect, overlay, snapshot, cameraProbe, cameraLifecycle, cameraProject, cameraRecovery, missingCameraProject,
                       manual, audioDelay, cameraSlot, playlistClip, repeatPlaylist, playlistProject, recoverStream, cancelRetry,
                       audioMixTest, showAudioMixer, cameraAudioProbe, isoAudio, isoThroughout, secondIso, srt,
                       monitorProbe, nestedSceneTest, networkInputTest, networkRetryLimitTest, programHd, secondaryHd, programProfile, secondaryRecordingProfile, playlistLiveEdit,
                       overlappingOutputs, systemCheck, playlistNext, playlistTrim, playlistPreload, playlistTimingTest,
                       playlistReturn, rundownTest, startupProject,
                       showGuestReturns, guestReturnsTest, inputTilesTest, showSceneLayouts, showLumaScope, showVideoScope, videoTallyTest,
                       scopeProgram, multiviewSnapshot});
    parser.addOption(srtListenerTest);
    parser.addOption(srtRoutesTest);
    parser.addOption(srtVideoSourcesTest);
    parser.addOption(srtInternalRoutesTest);
    parser.addOption(multitrackRecordTest);
    const QCommandLineOption productionAudioTest("production-audio-test", "Measure production audio DSP and record a processing sequence.", "directory");
    parser.addOption(productionAudioTest);
    const QCommandLineOption audioPluginTest("audio-plugin-test", "Record a test bundle before and after a worker failure.", "bundle");
    parser.addOption(audioPluginTest);
    const QCommandLineOption audioRoutesTest("audio-routing-test", "Verify audio routes and monitoring after each output is ready.", "directory");
    parser.addOption(audioRoutesTest);
    const QCommandLineOption inputOverlaysTest("input-overlays-test", "Verify per-input overlay routing, persistence and audio.", "directory");
    parser.addOption(inputOverlaysTest);
    const QCommandLineOption stingerTest("stinger-test", "Verify prepared stinger video, audio and cut timing.", "directory");
    parser.addOption(stingerTest);
    const QCommandLineOption motionTest("motion-transitions-test", "Verify directional transitions in actual Program frames.", "directory");
    parser.addOption(motionTest);
    const QCommandLineOption dualDisplaysTest("dual-displays-test", "Verify two independent fullscreen video feeds.", "directory");
    parser.addOption(dualDisplaysTest);
    const QCommandLineOption productionCompositionTest("production-composition-test", "Verify 3D LUT pixels, alpha, persistence and Program.", "directory");
    parser.addOption(productionCompositionTest);
    const QCommandLineOption recordingWriteCheck("check-recording-write", "Measure recording-folder write speed and report it as JSON.", "directory");
    parser.addOption(recordingWriteCheck);
    const QCommandLineOption encoderCheck("check-encoder", "Measure simultaneous software H.264 encoders and report JSON.", "profile (0–3)");
    const QCommandLineOption encoderCount("encoder-count", "Number of independent encoders to measure.", "count", "1");
    const QCommandLineOption encoderPanelTest("encoder-panel-test", "Verify the production panel starts the selected encoder sample.");
    parser.addOptions({encoderCheck, encoderCount, encoderPanelTest});
    const QCommandLineOption videoRate("video-rate", "Set the video engine to 30 or 60 fps at startup.", "fps", "30");
    parser.addOption(videoRate);
    const QCommandLineOption inputLifecycleTest("input-lifecycle-test", "Verify fresh projects, colors, closing inputs and About.", "directory");
    const QCommandLineOption showAbout("show-about", "Open About LiveForge.");
    parser.addOptions({inputLifecycleTest, showAbout});
    parser.process(app);
    const auto requestedRate = parser.value(videoRate);
    if (requestedRate != "30" && requestedRate != "60") {
        std::fputs("--video-rate must be 30 or 60.\n", stderr);
        return 2;
    }
    if (parser.isSet(encoderCheck)) {
        bool validProfile, validCount;
        const int profile = parser.value(encoderCheck).toInt(&validProfile);
        const int count = parser.value(encoderCount).toInt(&validCount);
        if (!validProfile || !validCount || profile < 0 || profile >= int(LiveForgeMedia::recordingProfiles.size())
            || count < 1 || count > LiveForgeMedia::encoderPreflightLimit) {
            std::fputs("Choose a valid encoder profile and count.\n", stderr);
            return 2;
        }
        const auto result = LiveForgeMedia::measureH264Encoding(requestedRate.toInt(), profile, count);
        std::fputs(QJsonDocument::fromVariant(result).toJson().constData(), stdout);
        return result.value("finished").toBool() ? 0 : 1;
    }

    std::optional<QTemporaryDir> fixtureSettings;
    const bool portabilityTest = parser.isSet(projectPortability) || parser.isSet(writePortableFixture);
    if (parser.isSet(inputTilesTest) || parser.isSet(inputLifecycleTest) || parser.isSet(catalogTest) || portabilityTest
        || parser.isSet(remoteControlTest) || parser.isSet(titleDataFeedTest) || parser.isSet(webGraphicsDataTest)
        || parser.isSet(videoDelayTest) || parser.isSet(pdfInputTest)
        || parser.isSet(clipIsoTransportTest) || parser.isSet(audioPluginTest) || parser.isSet(deckLinkTest)
        || parser.isSet(virtualCameraProbe) || parser.isSet(ndiOutputTest) || parser.isSet(ndiTallyTest) || parser.isSet(srtRoutesTest)
        || parser.isSet(multitrackRecordTest) || parser.isSet(layerMatteTest)) {
        fixtureSettings.emplace();
        if (!fixtureSettings->isValid())
            return 33;
        // NativeFormat uses the registry on Windows and ignores setPath().
        // Fixtures must not read or change the operator's saved layouts/shortcuts.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, fixtureSettings->path());
    }
    if (splash) splash->stage(QStringLiteral("Preparing video and audio…"));
    // Operator sessions start empty; historical probes explicitly retain their demo fixtures.
    const QStringList operatorOptions{"project", "video-rate", "ui-snapshot", "show-about", "input-lifecycle-test"};
    const auto optionNames = parser.optionNames();
    const bool demoInputs = std::any_of(optionNames.cbegin(), optionNames.cend(), [&](const QString &option) {
        return !operatorOptions.contains(option);
    });
    Studio studio(nullptr, requestedRate == "60" ? LiveForgeMedia::FrameRate::Fps60 : LiveForgeMedia::FrameRate::Fps30, demoInputs);
    if (parser.isSet(segmentSeconds) || parser.isSet(segmentMebibytes)) {
        bool durationValid = false;
        bool sizeValid = false;
        const int duration = parser.value(segmentSeconds).toInt(&durationValid);
        const int size = parser.value(segmentMebibytes).toInt(&sizeValid);
        if (!durationValid || !sizeValid || !studio.configureRecordingSegments(duration, size)) {
            qCritical() << "Specify nonnegative segment limits with at least one positive value.";
            return 2;
        }
    }
    if (parser.isSet(recordingWriteCheck)) {
        const auto folder = QFileInfo(parser.value(recordingWriteCheck)).absoluteFilePath();
        studio.checkRecordingWrite(QUrl::fromLocalFile(folder));
        if (!waitFor([&] { return !studio.recordingWriteCheck().value("pending").toBool(); }, 30000))
            return 1;
        const auto result = studio.recordingWriteCheck();
        const auto json = QJsonDocument::fromVariant(result).toJson();
        std::fputs(json.constData(), stdout);
        return result.value("bytesPerSecond").toDouble() > 0 ? 0 : 1;
    }
    if (parser.isSet(systemCheck)) {
        const auto checks = studio.runtimeChecks();
        const bool missing = std::any_of(checks.begin(), checks.end(), [](const auto &entry) {
            const auto check = entry.toMap();
            return check.value("required").toBool() && !check.value("available").toBool();
        });
        auto *gstVersion = gst_version_string();
        const QJsonObject report{{"liveforge", app.applicationVersion()}, {"qt", qVersion()},
                                 {"gstreamer", QString::fromUtf8(gstVersion)},
                                 {"checks", QJsonArray::fromVariantList(checks)}};
        g_free(gstVersion);
        const auto json = QJsonDocument(report).toJson();
        std::fputs(json.constData(), stdout);
        return missing ? 31 : 0;
    }
    if (parser.isSet(sceneChromaTest))
        qInfo("Chroma probe: starting the media engine");
    const bool started = studio.start();
    if (!started)
        qWarning().noquote() << studio.notice();
    if (parser.isSet(audioPluginTest))
        return started && probeAudioPlugin(studio, QUrl::fromLocalFile(parser.value(audioPluginTest)),
                                            QUrl::fromLocalFile(parser.value(recording))) ? 0 : 1;
    if (parser.isSet(remoteControlTest))
        return started && verifyRemoteControls(studio) ? 0 : 1;
    if (parser.isSet(titleDataFeedTest) && (!started || !verifyTitleDataFeed(studio)))
        return 1;
    if (parser.isSet(deckLinkTest))
        return started && verifyDeckLinkOutput(studio) ? 0 : 1;
    if (parser.isSet(ndiOutputTest))
        return started && verifyNdiOutput(studio, parser.value(ndiOutputTest), QUrl::fromLocalFile(parser.value(recording)),
                                          parser.isSet(bankFile) ? QUrl::fromLocalFile(parser.value(bankFile)) : QUrl{},
                                          parser.isSet(ndiInternalRouteTest)) ? 0 : 1;
    if (parser.isSet(ndiTallyTest))
        return started && verifyNdiTally(studio) ? 0 : 1;
    if (parser.isSet(virtualCameraProbe)) {
        bool valid = false;
        const auto seconds = parser.value(virtualCameraProbe).toInt(&valid);
        if (!valid || seconds < 1 || seconds > 30)
            return 2;
        if (!started || !studio.virtualCameraAvailable())
            return 1;
        studio.select(0);
        studio.take(false);
        studio.startVirtualCamera();
        const bool withAudio = parser.isSet(virtualAudioProbe);
        const auto hasAudioRoute = [&studio] {
            return studio.busDeviceRoutes().first().toMap().value("active").toBool();
        };
        if (withAudio && studio.virtualCameraActive()) {
            const auto devices = studio.busOutputDevices();
            const int device = devices.indexOf(parser.value(virtualAudioProbe));
            if (device < 0) {
                qWarning().noquote() << "Audio output devices:" << devices.join(", ");
                return 1;
            }
            studio.setTone(true);
            studio.startBusDeviceRoute(0, device);
        }
        const auto running = [&] { return studio.virtualCameraActive() && (!withAudio || hasAudioRoute()); };
        QEventLoop probe;
        const auto stopOnFailure = [&] {
            if (!running())
                probe.quit();
        };
        QObject::connect(&studio, &Studio::statusChanged, &probe, stopOnFailure);
        QObject::connect(&studio, &Studio::busDeviceRoutesChanged, &probe, stopOnFailure);
        if (running()) {
            QTimer::singleShot(seconds * 1000, &probe, &QEventLoop::quit);
            probe.exec();
        }
        const bool success = running();
        if (!success)
            qWarning().noquote() << studio.notice();
        if (withAudio)
            studio.stopBusDeviceRoute(0);
        studio.stopVirtualCamera();
        return success ? 0 : 1;
    }
    if (parser.isSet(videoDelayTest))
        return started && verifyVideoDelay(studio, parser.value(bankFile), parser.value(videoDelayTest)) ? 0 : 1;
    if (parser.isSet(pdfInputTest))
        return started && verifyPdfInput(studio, parser.value(pdfInputTest)) ? 0 : 1;
    if (parser.isSet(clipIsoTransportTest))
        return started && verifyClipIsoTransport(studio, parser.value(clip), parser.value(clipIsoTransportTest)) ? 0 : 1;
    if (parser.isSet(catalogTest)) {
        const auto images = parser.values(libraryImage);
        if (images.size() != 1)
            return 2;
        const auto local = [](const QString &path) { return QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()); };
        if (!probeMediaCatalog(studio, local(images.first()), local(parser.value(catalogTest))))
            return 55;
    }
    if (parser.isSet(baseProfile)) {
        return verifyBaseProfile(studio, parser.values(bankFile), parser.values(browserSource), parser.value(recording),
                                 QUrl(parser.value(stream)), parser.value(baseProfile).toInt()) ? 0 : 53;
    }
    if (parser.isSet(productionProfile)) {
        if (requestedRate != "60" || parser.values(extraRtmp).size() != 1)
            return 2;
        return verifyProductionProfile(studio, parser.values(bankFile), parser.values(browserSource),
                                       parser.value(recording), parser.value(backupRecord), QUrl(parser.value(stream)),
                                       QUrl(parser.value(extraRtmp)), QUrl(parser.value(srt)),
                                       parser.value(productionProfile).toInt()) ? 0 : 54;
    }
    if (parser.isSet(audioDelay)) {
        bool valid = false;
        const int milliseconds = parser.value(audioDelay).toInt(&valid);
        if (!valid || milliseconds < 0 || milliseconds > 500)
            return 2;
        studio.setProgramAudioDelay(milliseconds);
    }
    if (parser.isSet(bankSyncRoute)) {
        const auto route = parser.value(bankSyncRoute);
        const auto files = parser.values(bankFile);
        bool valid = false;
        const int seconds = parser.value(smoke).toInt(&valid);
        if (!started || !valid || seconds < 9 || seconds > 7200 || files.size() != 1
            || parser.value(recording).isEmpty() || (route != "direct" && route != "canvas"))
            return 2;
        return verifyBankSync(studio, files.first(), parser.value(recording), parser.value(iso), seconds,
                              route == "canvas", parser.isSet(bankSyncAux)) ? 0 : 57;
    }
    if (parser.isSet(srtListenerTest))
        return probeSrtListener(studio, parser.value(srtListenerTest).toInt(), parser.value(recording), parser.value(bankFile)) ? 0 : 11;
    if (parser.isSet(srtRoutesTest))
        return started && verifySrtRoutes(studio, parser.values(srtRoutesTest), parser.value(recording),
            parser.values(bankFile), parser.isSet(srtVideoSourcesTest) || parser.isSet(srtInternalRoutesTest),
            parser.isSet(srtInternalRoutesTest)) ? 0 : 11;
    if (parser.isSet(multitrackRecordTest))
        return started && verifyMultitrackRecording(studio, parser.value(multitrackRecordTest),
                                                     parser.value(clip), parser.values(bankFile)) ? 0 : 11;
    if (parser.isSet(sceneColorTest))
        return probeLayerColor(studio, parser.value(clip), parser.value(libraryImage),
                               parser.value(sceneColorTest), parser.value(recording)) ? 0 : 11;
    if (parser.isSet(sceneChromaTest))
        return probeLayerChroma(studio, parser.value(clip), parser.value(libraryImage),
                                parser.value(sceneChromaTest), parser.value(recording)) ? 0 : 11;
    const bool rundownRehearsalUi = parser.value(rundownTest) == QStringLiteral("rehearsal-ui");
    const bool rundownCueEditorUi = parser.value(rundownTest) == QStringLiteral("events-editor");
    if (parser.isSet(rundownTest) && !rundownRehearsalUi && !rundownCueEditorUi) {
        const auto project = QUrl::fromLocalFile(parser.value(playlistProject));
        if (parser.value(playlistProject).isEmpty())
            return 2;
        const auto scenario = parser.value(rundownTest);
        if (scenario == "clock-jump")
            return started && verifyRundownClockJump(studio, project) ? 0 : 11;
        if (scenario == "channel-prepare") {
            if (!prepareChannelProfile(studio, project, parser.values(playlistClip),
                                       parser.value(libraryImage), parser.value(overlay)))
                return 54;
            std::puts("CHANNEL_READY_TO_RESTART");
            std::fflush(stdout);
            return app.exec();
        }
        if (scenario == "channel-resume")
            return requestedRate == "30" && runChannelProfile(studio, project, parser.value(recording),
                QUrl(parser.value(stream)), parser.value(smoke).toInt()) ? 0 : 54;
        if (scenario == "events")
            return probeRundownEvents(studio, project, parser.values(playlistClip)) ? 0 : 11;
        if (scenario == "events-resume")
            return resumeRundownEventRestart(studio, project) ? 0 : 11;
        if (scenario == "events-prepare") {
            if (!prepareRundownEventRestart(studio, project))
                return 11;
            std::puts("RUNDOWN_EVENTS_READY_TO_RESTART");
            std::fflush(stdout);
            return app.exec();
        }
        if (scenario == "interrupt")
            return probeRundownInterruption(studio, project, parser.values(playlistClip)) ? 0 : 11;
        if (scenario == "warm")
            return probeRundownPreload(studio, project, parser.values(playlistClip)) ? 0 : 11;
        if (scenario == "fallback" || scenario == "fallback-watchdog")
            return probeRundownFallback(studio, project, parser.values(playlistClip),
                                        QUrl::fromLocalFile(parser.value(recording)), scenario == "fallback-watchdog") ? 0 : 11;
        if (scenario == "prepare") {
            if (!prepareRundownProbe(studio, project, parser.values(playlistClip)))
                return 11;
            std::puts("RUNDOWN_READY_TO_RESTART");
            std::fflush(stdout);
            return app.exec();
        }
        studio.openProject(project);
        if (!studio.rundownSaved() || !studio.rundownArmed() || studio.rundownStarts().size() != 3)
            return 11;
        if (scenario == "locked")
            return waitFor([&] { return studio.rundownStatus().contains("owns the rundown"); }, 2200)
                && !studio.playlistRunning() ? 0 : 11;
        if (scenario == "revision") {
            std::puts("RUNDOWN_REVISION_OPEN");
            std::fflush(stdout);
            return waitFor([&] { return studio.rundownStatus().contains("changed on disk"); }, 7000)
                && !studio.playlistRunning() && studio.program() == 1 ? 0 : 11;
        }
        if (scenario == "resume" || scenario == "resume-held") {
            const bool heldOnOpen = scenario == "resume-held";
            if (studio.rundownHoldOnOpen() != heldOnOpen || studio.rundownHeld() != heldOnOpen)
                return 11;
            if (heldOnOpen) {
                const auto journalPath = project.toLocalFile() + QStringLiteral(".rundown");
                const auto readJournal = [&] {
                    QFile journal(journalPath);
                    return journal.open(QIODevice::ReadOnly) ? journal.readAll() : QByteArray{};
                };
                const auto before = readJournal();
                studio.saveProject(project);
                const bool startedEarly = waitFor([&] { return studio.playlistRunning() || studio.program() != 1; }, 450);
                if (before.isEmpty() || readJournal() != before || startedEarly || !studio.rundownHeld())
                    return 11;
            }
            studio.recordTo(QUrl::fromLocalFile(parser.value(recording)));
            if (heldOnOpen)
                studio.setRundownHeld(false);
            if (!waitFor([&] {
                    return studio.playlistRunning() && studio.playlistIndex() == 1 && studio.program() == 2;
                }, 5000) || !waitFor([&] { return !studio.playlistRunning(); }, 7000))
                return 11;
            studio.stopRecording();
            return waitFor([&] { return studio.recordState() == "Idle"; }, 7500) ? 0 : 11;
        }
        if (scenario == "confirm") {
            waitFor([] { return false; }, 1800);
            return !studio.playlistRunning() && studio.program() == 1
                && studio.rundownStarts()[2].toMap().value("state") == QStringLiteral("Started") ? 0 : 11;
        }
        return 2;
    }
    if (parser.isSet(playlistTimingTest)) {
        const auto paths = parser.values(playlistClip);
        if (paths.size() != 4)
            return 2;
        QList<QUrl> entries;
        for (const auto &path : paths)
            entries.append(QUrl::fromLocalFile(path));
        studio.appendPlaylist(entries);
        if (!studio.setPlaylistRange(0, 500, 5000)
            || !waitFor([&] { return studio.playlistDurations().at(3).toLongLong() > 0; }, 8500))
            return 11;
        const auto durations = studio.playlistDurations();
        const auto rehearsal = studio.rehearsePlaylist(0);
        const bool valid = durations[0].toLongLong() == 1300
            && durations[1].toLongLong() == -1 && durations[2].toLongLong() == -1
            && std::abs(durations[3].toLongLong() - 2800) < 75
            && rehearsal[0].toMap().value("durationMs").toLongLong() == 1300
            && !studio.playlistRunning() && studio.program() == 1;
        return valid ? 0 : 11;
    }
    if (parser.isSet(guestReturnsTest)) {
        const bool passed = probeGuestReturns(studio, parser.values(bankFile), QDir(parser.value(guestReturnsTest)));
        std::fprintf(stderr, "Four independent guest returns: %s (%s)\n",
                     passed ? "PASS" : "FAIL", qPrintable(studio.notice()));
        return passed ? 0 : 32;
    }
    if (parser.isSet(overlayTest)) {
        const bool passed = probeOverlays(studio, parser.value(bankFile), parser.value(overlayTest),
                                          parser.value(recording));
        std::fprintf(stderr, "Independent overlays and project round trip: %s (%s)\n",
                     passed ? "PASS" : "FAIL", qPrintable(studio.notice()));
        return passed ? 0 : 26;
    }
    if (parser.isSet(liveZoomTest)) {
        const auto file = QUrl::fromLocalFile(parser.value(liveZoomTest));
        studio.loadClip(file);
        const int bank = studio.addMediaInput(file);
        if (bank < 0) return 40;
        QImage picture;
        int frames = 0;
        QObject receiver;
        QObject::connect(&studio, &Studio::monitorFrame, &receiver, [&](bool program, const QImage &frame) {
            if (program) { picture = frame; ++frames; }
        });
        for (const int slot : {2, bank}) {
            studio.setInputLoop(slot, true);
            studio.playInput(slot, true);
            if (!studio.prepareOverlayInput(0, slot, 0)) return 40;
            if (!waitFor([&] {
                const auto channel = studio.overlayChannels().first().toMap();
                if (channel.value("liveSource").toInt() == slot) return true;
                if (!channel.value("pending").toBool()) studio.takeOverlayChannel(0);
                return false;
            }, 6000)) { qWarning() << "Overlay unavailable" << slot << studio.notice(); return 40; }
            const auto matches = [&](bool zoomed) {
                if (picture.isNull()) return false;
                const auto color = picture.pixelColor(picture.width()/10, picture.height()/2);
                return zoomed ? color.green() > 160 && color.red() < 65 : color.red() > 160 && color.green() < 65;
            };
            if (!waitFor([&] { return matches(false); }, 6000)) { qWarning("Missing unzoomed overlay"); return 40; }
            QTimer scrub;
            int edits = 0;
            const int startFrames = frames;
            QObject::connect(&scrub, &QTimer::timeout, &receiver, [&] {
                const double step = (edits % 20) / 19.0;
                studio.configureInputFraming(slot, 1 + 3*step, edits % 2 ? 1 : -1, edits % 2 ? -1 : 1);
                ++edits;
            });
            scrub.start(8);
            if (!waitFor([&] { return edits >= 120; }, 10000)) return 40;
            scrub.stop();
            studio.configureInputFraming(slot, 4, 0, 0);
            if (!waitFor([&] { return matches(true); }, 6000) || frames-startFrames < 4) {
                qWarning("Zoomed overlay stalled or showed the wrong crop"); return 40;
            }
            studio.configureInputFraming(slot, 1, 0, 0);
            if (!waitFor([&] { return matches(false); }, 6000)) return 40;
            studio.hideOverlayChannel(0);
            if (!waitFor([&] { return !picture.isNull() && picture.pixelColor(picture.width()/10, picture.height()/2).red() < 60; }, 4000)) return 40;
        }
        qInfo("PASS rapid live zoom and pan on both clip overlay paths");
        return 0;
    }
    if (parser.isSet(telestratorTest)) {
        const bool passed = probeTelestrator(studio, parser.value(bankFile), parser.value(recording));
        std::fprintf(stderr, "Independent telestrator layer: %s (%s)\n",
                     passed ? "PASS" : "FAIL", qPrintable(studio.notice()));
        return passed ? 0 : 26;
    }
    if (parser.isSet(streamStatusTest)) {
        studio.startStream("https://wrong.example/live", "PRIVATE-KEY-123", false);
        if (studio.streamState() != "Error" || studio.streamError().isEmpty() || studio.streaming()) return 41;
        studio.startStream("rtmp://127.0.0.1:1/live", "PRIVATE-KEY-123", false);
        if (!waitFor([&] { return studio.streamState() == "Error"; }, 12000)
            || studio.streamError().isEmpty() || studio.streamError().contains("PRIVATE-KEY-123") || studio.streaming()) return 41;
        studio.startStream("rtmp://127.0.0.1:1/live", "PRIVATE-KEY-123", true);
        if (!waitFor([&] { return studio.streamState() == "Reconnecting"; }, 12000) || studio.streamError().isEmpty()) return 41;
        studio.stopStreaming();
        if (studio.streaming() || studio.streamState() != "Idle" || studio.streamKbps() != 0) return 41;
        const int extraIndex = studio.rtmpDestinationLimit() - 1;
        studio.startRtmpDestination(extraIndex, "rtmp://127.0.0.1:1/live", "PRIVATE-EXTRA-KEY", true, 7);
        const auto extraState = [&] { return studio.rtmpDestinations().at(extraIndex).toMap(); };
        if (!waitFor([&] { return extraState().value("state").toString() == "Reconnecting"; }, 12000)
            || studio.streaming() || studio.activeRtmpDestinations() != 1 || studio.streamState() != "Idle"
            || QJsonDocument::fromVariant(extraState()).toJson().contains("PRIVATE-EXTRA-KEY")) return 41;
        studio.stopRtmpDestination(extraIndex);
        if (studio.activeRtmpDestinations() != 0 || extraState().value("state").toString() != "Idle"
            || extraState().value("retryCount").toInt() != 0) return 41;
        std::fputs("Stream validation, errors, key redaction and retry cancellation: PASS\n", stderr);
        return 0;
    }
    if (parser.isSet(inputCameraTest)) {
        const QDir dir(parser.value(inputCameraTest));
        QDir{}.mkpath(dir.absolutePath());
        const auto check = [](bool ok, const char *step) {
            std::fprintf(stderr, "Virtual camera %s: %s\n", step, ok ? "PASS" : "FAIL");
            return ok;
        };
        const auto plate = [&](const QString &name, Qt::GlobalColor color) {
            QImage image(640, 360, QImage::Format_RGB32);
            image.fill(color);
            const auto path = dir.filePath(name);
            return image.save(path) ? studio.addMediaInput(QUrl::fromLocalFile(path)) : -1;
        };
        const int base = plate("background.png", Qt::red);
        const int foreground = plate("foreground.png", Qt::blue);
        if (!check(base >= 0 && foreground >= 0, "inputs")) return 40;
        studio.watchInput(base);
        QImage frame;
        const auto sample = [&](int x, int y, Qt::GlobalColor color) {
            const QColor expected(color);
            const auto actual = frame.pixelColor(x, y);
            if (color == Qt::black && actual.alpha() == 0)
                return true;
            return std::abs(actual.red() - expected.red()) < 25 && std::abs(actual.green() - expected.green()) < 25
                && std::abs(actual.blue() - expected.blue()) < 25;
        };
        const auto expect = [&](auto &&matches) {
            auto next = studio.inputFrame(base);
            if (!next.isNull())
                frame = std::move(next);
            return !frame.isNull() && matches();
        };
        const auto home = [&] { return expect([&] { return sample(500,300,Qt::red) && sample(1500,800,Qt::blue)
            && sample(940,800,Qt::black); }); };
        const auto target = [&] { return expect([&] { return sample(240,300,Qt::black) && sample(320,300,Qt::red)
            && sample(940,800,Qt::blue) && sample(1380,800,Qt::blue) && sample(1500,800,Qt::black); }); };
        if (!check(waitFor([&] { return expect([&] { return sample(500,300,Qt::red); }); }, 6000)
            && studio.editInputLayer(base, 0, {{"x",10},{"y",10},{"scale",50},{"left",20},
                {"cameraPanX",10},{"cameraZoom",105},{"cameraDurationMs",3000}})
            && waitFor([&] { return expect([&] { return sample(500,300,Qt::red) && sample(200,300,Qt::black); }); }, 6000)
            && studio.editInputLayer(base, -1, {{"source",foreground},{"x",60},{"y",60},{"scale",25},{"depth",100}}),
            "layout")) return 40;
        if (!check(waitFor(home, 6000), "home composition")) {
            if (!frame.isNull())
                frame.save(dir.filePath("camera-home-failure.png"));
            return 40;
        }
        const auto project = QUrl::fromLocalFile(dir.filePath("camera.lfproject"));
        const auto settings = studio.inputCanvases();
        studio.saveProject(project);
        QImage program;
        QObject::connect(&studio, &Studio::monitorFrame, &studio, [&](bool pgm, const QImage &image) { if (pgm) program = image; });
        studio.select(base);
        studio.take(false);
        const auto mid = [&] { return expect([&] { return sample(1110,800,Qt::blue) && sample(1430,800,Qt::blue); }); };
        if (!check(waitFor([&] { return !program.isNull(); }, 5000) && studio.moveInputCamera(base, true),
            "start motion on Program")) return 40;
        const bool intermediate = waitFor(mid, 4000);
        const bool moved = waitFor(target, 5000);
        if (!check(intermediate, "interpolated motion") || !check(moved, "pan, zoom and depth at target")) {
            if (!frame.isNull())
                frame.save(dir.filePath("camera-target-failure.png"));
            return 40;
        }
        if (!check(waitFor([&] {
            if (program.isNull())
                return false;
            const auto blue = program.pixelColor(940 * program.width() / 1920, 800 * program.height() / 1080);
            const auto black = program.pixelColor(1500 * program.width() / 1920, 800 * program.height() / 1080);
            return blue.blue() > 180 && blue.red() < 45 && std::max({black.red(), black.green(), black.blue()}) < 35;
        }, 4500), "Program follows virtual camera")) return 40;
        if (!check(studio.moveInputCamera(base, false)
            && waitFor([&] { return studio.inputCameraAtHome(base) && home(); }, 4500), "return to home")) return 40;
        studio.openProject(project);
        studio.watchInput(base);
        frame = {};
        if (!check(studio.inputCanvases() == settings && waitFor(home, 6000)
            && studio.moveInputCamera(base, true) && waitFor(target, 4500), "reopen saved motion")) return 40;
        studio.watchInput(-1);
        return 0;
    }
    if (parser.isSet(screenCaptureTest))
        return verifyScreenCapture(studio, parser.value(screenCaptureTest)) ? 0 : 46;
    if (parser.isSet(inputCanvasTest)) {
        const QDir dir(parser.value(inputCanvasTest));
        QDir{}.mkpath(dir.absolutePath());
        const auto check = [](bool ok, const char *step) { std::fprintf(stderr, "Canvas %s: %s\n", step, ok ? "PASS" : "FAIL"); return ok; };
        QImage red(640,360,QImage::Format_RGB32), blue(640,360,QImage::Format_RGB32);
        red.fill(Qt::red); blue.fill(Qt::blue);
        red.save(dir.filePath("red.png")); blue.save(dir.filePath("blue.png"));
        const bool opaqueBase = parser.isSet(clip);
        const auto basePath = opaqueBase ? parser.value(clip) : dir.filePath("red.png");
        const int base = studio.addMediaInput(QUrl::fromLocalFile(basePath));
        if (opaqueBase && base >= 0) {
            studio.setInputLoop(base, true);
            studio.playInput(base, true);
        }
        if (parser.isSet(browserSource)) {
            const int browser = studio.addMediaInput(QUrl::fromLocalFile(parser.value(browserSource)));
            if (!check(base >= 0 && browser >= 0
                && waitFor([&] { return !studio.browserFrame(browser).isNull(); }, 12000), "browser inputs")) return 40;
            QImage program;
            QImage preview;
            QObject::connect(&studio, &Studio::monitorFrame, &studio, [&](bool onAir, const QImage &image) {
                if (onAir)
                    program = image;
                else
                    preview = image;
            });
            const auto hasPixels = [&](QColor expected, int sampleX = 96, int sampleY = 270) {
                if (program.isNull())
                    return false;
                const auto similar = [&](int x, QColor target) {
                    const auto pixel = program.pixelColor(x * program.width() / 1920, sampleY * program.height() / 1080);
                    return std::abs(pixel.red() - target.red()) < 30
                        && std::abs(pixel.green() - target.green()) < 30
                        && std::abs(pixel.blue() - target.blue()) < 30;
                };
                return similar(sampleX, expected) && similar(400, Qt::red);
            };
            studio.select(base);
            studio.take();
            if (!check(waitFor([&] { return hasPixels(Qt::red); }, 6000), "browser canvas backdrop")) return 40;
            if (!check(studio.editInputLayer(base, -1, {{"source", browser}, {"scale", 50}}), "browser layer")) return 40;
            if (!check(waitFor([&] { return hasPixels(Qt::blue); }, 6000), "browser pixels and alpha")) {
                program.save(dir.filePath("browser-canvas.png"));
                studio.browserFrame(browser).save(dir.filePath("browser-source.png"));
                return 40;
            }
            studio.configureInputFraming(browser, 2.0, 0.0, 0.0);
            if (!check(waitFor([&] { return hasPixels(Qt::red); }, 6000), "browser source framing is applied live")) return 40;
            studio.configureInputFraming(browser, 1.0, 0.0, 0.0);
            if (!check(waitFor([&] { return hasPixels(Qt::blue); }, 6000), "browser source framing resets live")) return 40;
            if (!check(studio.editInputLayer(base, 1, {{"scale", 25}})
                && waitFor([&] { return hasPixels(Qt::blue, 60, 135); }, 6000), "browser small layer and alpha")) return 40;
            preview = {};
            studio.select(browser);
            bool redPulse = false;
            bool greenPulse = false;
            if (!check(waitFor([&] {
                if (preview.isNull())
                    return false;
                const auto pixel = preview.pixelColor(preview.width() * 3 / 5, preview.height() / 2);
                redPulse |= pixel.red() > 180 && pixel.green() < 45 && pixel.blue() < 45;
                greenPulse |= pixel.green() > 180 && pixel.red() < 45 && pixel.blue() < 45;
                return redPulse && greenPulse && hasPixels(Qt::blue, 60, 135);
            }, 6000), "direct browser Preview updates alongside the small Program layer")) return 40;
            studio.select(base);
            if (!check(studio.editInputLayer(base, 1, {{"scale", 50}})
                && waitFor([&] { return hasPixels(Qt::blue); }, 6000), "browser layer restores its larger framing")) return 40;
            return 0;
        }
        const int child = studio.addMediaInput(QUrl::fromLocalFile(dir.filePath("blue.png")));
        if (!check(base >= 0 && child >= 0, "inputs")) return 40;
        studio.watchInput(base);
        QImage frame;
        int watched = base;
        const auto pixel = [&](int x, int y, QColor expected) {
            auto next = studio.inputFrame(watched); if (!next.isNull()) frame = next;
            if (frame.isNull()) return false;
            const auto actual = frame.pixelColor(x,y);
            return std::abs(actual.red()-expected.red()) < 25 && std::abs(actual.green()-expected.green()) < 25 && std::abs(actual.blue()-expected.blue()) < 25;
        };
        if (!check(waitFor([&] { return pixel(960,540,Qt::red); },6000) && frame.size() == QSize(1920,1080), "full resolution viewer")) return 40;
        if (parser.isSet(bankFile)) {
            const auto fixture = QUrl::fromLocalFile(parser.value(bankFile));
            const int file = studio.addMediaInput(fixture);
            const auto smallFileLayer = [&] {
                return pixel(60, 135, Qt::blue) && pixel(360, 135, Qt::green) && pixel(600, 135, Qt::red);
            };
            if (!check(file >= 0 && studio.editInputLayer(base, -1, {{"source", file}, {"scale", 25}})
                && waitFor(smallFileLayer, 8000), "small file layer")) return 40;
            studio.playMediaInput(file, false);
            if (!check(studio.seekInput(file, 12000) && waitFor([&] { return pixel(60, 135, Qt::yellow); }, 6000),
                "small file layer shows the new paused seek frame")) return 40;
            if (!check(studio.editInputLayer(base, 1, {{"scale", 50}}) && waitFor([&] {
                return pixel(180, 135, Qt::yellow) && pixel(700, 135, Qt::green) && pixel(1100, 135, Qt::red);
            }, 6000), "paused file layer enlarges")) return 40;
            if (!check(studio.seekInput(file, 0) && waitFor([&] { return pixel(180, 135, Qt::blue); }, 6000),
                "enlarged file layer follows another paused seek")) return 40;
            if (!check(studio.editInputLayer(base, 1, {{"scale", 25}, {"left", 50}}) && waitFor([&] {
                return pixel(60, 135, Qt::red) && pixel(360, 135, Qt::green);
            }, 6000), "small file layer is cropped")) return 40;
            if (!check(studio.editInputLayer(base, 1, {{"left", 0}})
                && waitFor(smallFileLayer, 6000), "paused file layer restores small size")) return 40;
            studio.configureInputFraming(file, 2.0, -1.0, 0.0);
            if (!check(waitFor([&] { return pixel(360, 135, Qt::blue); }, 6000), "small file layer follows input framing")) return 40;
            studio.configureInputFraming(file, 1.0, 0.0, 0.0);
            QElapsedTimer pauseDuration;
            pauseDuration.start();
            if (!check(waitFor([&] { return pauseDuration.hasExpired(1300) && smallFileLayer(); }, 6000),
                "small file layer restores input framing and holds the paused frame")) return 40;
            watched = file;
            frame = {};
            studio.watchInput(file);
            if (!check(waitFor([&] { return pixel(600, 540, Qt::blue) && pixel(1400, 540, Qt::green); }, 6000)
                && frame.size() == QSize(1920, 1080), "direct file viewer retains full resolution")) return 40;
            const int sequence = studio.addSequenceInput(QStringLiteral("video"), {fixture});
            watched = base;
            frame = {};
            studio.watchInput(base);
            if (!check(sequence >= 0 && studio.editInputLayer(base, 1, {{"source", sequence}, {"x", 40}})
                && waitFor([&] { return pixel(60, 135, Qt::red) && pixel(900, 135, Qt::blue)
                    && pixel(1128, 135, Qt::green); }, 6000), "small playlist layer shows its first paused frame")) return 40;
            return 0;
        }
        if (!check(studio.editInputLayer(base, 0, {{"scale",50},{"x",10},{"y",10},{"left",20}}), "base transform")) return 40;
        const bool transformed = waitFor([&] { return pixel(500,300,Qt::red) && pixel(200,300,Qt::black) && pixel(1700,800,Qt::black); },5000);
        frame.save(dir.filePath("base-transform.png"));
        if (!transformed) qWarning() << studio.notice() << frame.pixelColor(500,300) << frame.pixelColor(200,300) << frame.pixelColor(1700,800);
        if (!check(transformed, "base move scale crop")) return 40;
        frame.save(dir.filePath("base-transform.png"));
        if (!check(studio.editInputLayer(base,-1,{{"source",child},{"scale",25},{"x",60},{"y",60}}), "add overlay")) return 40;
        if (!check(waitFor([&] { return pixel(1300,800,Qt::blue) && pixel(500,300,Qt::red); },5000), "overlay pixels")) return 40;
        if (!check(studio.editInputLayer(base, 1, {{"scale",12},{"left",25}})
            && waitFor([&] { return pixel(1300,720,Qt::blue) && pixel(1500,720,Qt::black); }, 5000),
            "resize and crop live overlay")) return 40;
        if (!check(studio.editInputLayer(base, 1, {{"scale",25},{"left",0}})
            && waitFor([&] { return pixel(1300,800,Qt::blue); }, 5000), "restore live overlay size")) return 40;
        if (!check(studio.editInputLayer(base, 0, {{"opacity",0}})
            && waitFor([&] { return pixel(500,300,Qt::black) && pixel(1300,800,Qt::blue); }, 5000),
            "hide base and retain live overlay")) return 40;
        if (!check(studio.editInputLayer(base, 0, {{"opacity",100}})
            && waitFor([&] { return pixel(500,300,Qt::red) && pixel(1300,800,Qt::blue); }, 5000),
            "restore base and retain live overlay")) return 40;
        const auto finishedLayer = [&] {
            return pixel(1300,660,Qt::green) && pixel(1300,800,Qt::blue)
                && frame.pixelColor(1160,656).alpha() == 0;
        };
        const bool appliedFinish = studio.editInputLayer(base, 1, {{"cornerRadius",25},{"borderWidth",8},{"borderColor","#00ff00"}});
        const bool renderedFinish = appliedFinish && waitFor(finishedLayer, 5000);
        if (!renderedFinish && !frame.isNull()) {
            frame.save(dir.filePath("layer-finish-failure.png"));
            qWarning() << "Layer finish corner, border and interior pixels:"
                       << frame.pixelColor(1160,656) << frame.pixelColor(1300,660) << frame.pixelColor(1300,800)
                       << studio.notice();
        }
        if (!check(renderedFinish, "round mask and green border")) return 40;
        const bool renderedShadow = studio.editInputLayer(base, 0, {{"x",0},{"y",0},{"scale",100},{"left",0}})
            && studio.editInputLayer(base, 1, {{"shadowOpacity",50},{"shadowX",8},{"shadowY",0}})
            && waitFor([&] { return pixel(1640,800,QColor(127,0,0)) && pixel(1690,800,Qt::red)
                                  && pixel(1300,800,Qt::blue); }, 5000);
        if (!renderedShadow && !frame.isNull()) {
            frame.save(dir.filePath("layer-finish-failure.png"));
            qWarning() << "Layer shadow, backdrop and source pixels:"
                       << frame.pixelColor(1640,800) << frame.pixelColor(1690,800) << frame.pixelColor(1300,800)
                       << studio.notice();
        }
        if (!check(renderedShadow, "shadow outside the unchanged source bounds")) return 40;
        if (!check(studio.editInputLayer(base, 1, {{"shadowOpacity",0}})
            && waitFor([&] { return pixel(1640,800,Qt::red) && pixel(1300,800,Qt::blue); }, 5000)
            && studio.editInputLayer(base, 1, {{"shadowOpacity",50}})
            && waitFor([&] { return pixel(1640,800,QColor(127,0,0)) && pixel(1300,800,Qt::blue); }, 5000),
            "remove and restore a live shadow")) return 40;
        if (!check(studio.editInputLayer(base, 1, {{"scale",20}})
            && waitFor([&] { return pixel(1544,800,QColor(127,0,0)) && pixel(1570,800,Qt::red)
                                  && pixel(1300,800,Qt::blue); }, 5000)
            && studio.editInputLayer(base, 1, {{"scale",25}})
            && waitFor([&] { return pixel(1640,800,QColor(127,0,0)); }, 5000), "resize a finished layer live")) return 40;
        if (!check(studio.editInputLayer(base, 0, {{"x",10},{"y",10},{"scale",50},{"left",20}})
            && waitFor(finishedLayer, 5000), "restore backdrop beneath finished overlay")) return 40;
        QImage preview, program;
        QObject::connect(&studio, &Studio::monitorFrame, &studio, [&](bool onAir, const QImage &image) {
            (onAir ? program : preview) = image;
        });
        const auto monitorShowsFinish = [](const QImage &image) {
            if (image.isNull())
                return false;
            const auto sample = [&](int x, int y) {
                return image.pixelColor(x * image.width() / 1920, y * image.height() / 1080);
            };
            const auto corner = sample(1160, 656);
            const auto edge = sample(1300, 660);
            const auto interior = sample(1300, 800);
            return std::max({corner.red(), corner.green(), corner.blue()}) < 35
                && edge.green() > 180 && edge.red() < 45 && edge.blue() < 45
                && interior.blue() > 180 && interior.red() < 45;
        };
        studio.select(base);
        if (!check(waitFor([&] { return monitorShowsFinish(preview); }, 5000), "Preview composite with mask and border")) {
            preview.save(dir.filePath("layer-finish-failure.png"));
            return 40;
        }
        program = {};
        studio.take(0);
        if (!check(waitFor([&] { return studio.program() == base && monitorShowsFinish(program); }, 5000),
                   "Program composite with mask and border")) {
            program.save(dir.filePath("layer-finish-failure.png"));
            qWarning() << "Program canvas capture" << program.size() << studio.program() << studio.notice();
            return 40;
        }
        if (!check(!studio.editInputLayer(child,-1,{{"source",base}}), "reject input cycle")) return 40;
        for (int i=2;i<=10;++i) if(!studio.editInputLayer(base,-1,{{"source",child},{"scale",10},{"x",i*5},{"y",0}})) return 40;
        if (!check(!studio.editInputLayer(base,-1,{{"source",child}}) && studio.inputCanvases().value(QString::number(base)).toList().size()==11, "ten layer limit")) return 40;
        if (!check(waitFor([&] { return pixel(1000,50,Qt::blue); },5000), "ten layers rendered")) return 40;
        if (!check(!studio.editInputLayer(0,-1,{{"source",5}}), "reject combined scene cycle")) return 40;
        const auto saved=studio.inputCanvases();
        studio.saveProject(QUrl::fromLocalFile(dir.filePath("canvas.lfproject")));
        studio.select(1); studio.take(false); studio.openProject(QUrl::fromLocalFile(dir.filePath("canvas.lfproject")));
        if (!check(studio.inputCanvases()==saved, "project round trip")) return 40;
        studio.watchInput(base);
        if (!check(waitFor(finishedLayer,5000), "restored mask and border rendering")) return 40;
        frame.save(dir.filePath("ten-layers.png"));
        studio.editInputLayer(base,1,{{"visible",false}});
        if (!check(waitFor([&] { return pixel(1300,800,Qt::black); },5000), "hide overlay")) return 40;
        studio.removeMediaInput(child);
        if (!check(studio.mediaInputs().size()==2, "protect referenced source")) return 40;
        studio.resetInputCanvas(base);
        if (!check(waitFor([&] { return pixel(1300,800,Qt::red); },5000), "reset passthrough")) return 40;
        const auto files=parser.values(bankFile);
        if (!files.isEmpty()) {
            QList<QUrl> urls; for (const auto &path:files) urls.append(QUrl::fromLocalFile(path));
            const int list=studio.addSequenceInput("video",urls);
            const auto transport=[&] { return studio.inputTransports().value(QString::number(list)).toMap(); };
            if (!check(waitFor([&] { const auto items=transport().value("items").toList(); return items.size()==urls.size() && std::all_of(items.cbegin(),items.cend(),[](const auto &v){ return v.toMap().value("durationMs").toLongLong()>0; }); },10000), "playlist metadata")) return 40;
            if (!check(studio.seekInput(list,600) && waitFor([&] {return std::abs(transport().value("positionMs").toLongLong()-600)<100;},3000), "paused video seek")) return 40;
            studio.playInput(list,true); studio.seekInput(list,200);
            if (!check(waitFor([&] { return transport().value("positionMs").toLongLong()>400; },2000), "playing seek")) return 40;
        }
        studio.watchInput(-1);
        std::fputs("Input canvas and timeline: PASS\n",stderr); return 0;
    }
    if (parser.isSet(inputTransportTest)) {
        const auto files = parser.values(bankFile);
        const QDir directory(parser.value(inputTransportTest));
        if (files.size() != 5 || !QDir().mkpath(directory.absolutePath())) return 35;
        const auto local = [](const QString &file) { return QUrl::fromLocalFile(file); };
        const auto transport = [&](int slot) { return studio.inputTransports().value(QString::number(slot)).toMap(); };
        const auto state = [&](int slot) {
            for (const auto &entry : studio.mediaInputs())
                if (entry.toMap().value("slot").toInt() == slot) return entry.toMap().value("state").toString();
            return QString{};
        };
        const auto hold = [](int ms) { waitFor([] { return false; }, ms); };
#define TRANSPORT_CHECK(expression) if (!(expression)) { qWarning("Transport assertion failed at line %d: %s", __LINE__, #expression); return 35; }
        const int video = studio.addMediaInput(local(files[0]));
        TRANSPORT_CHECK(video >= 0 && waitFor([&] { return state(video) == "Ended"; }, 6000));
        studio.select(video); studio.take();
        TRANSPORT_CHECK(waitFor([&] { return transport(video).value("playing").toBool(); }, 3000));
        TRANSPORT_CHECK(transport(video).value("positionMs").toLongLong() < 650);
        hold(400); studio.playInput(video, false);
        TRANSPORT_CHECK(waitFor([&] { return state(video) == "Paused"; }, 1500));
        const auto pausedAt = transport(video).value("positionMs").toLongLong();
        hold(300);
        TRANSPORT_CHECK(std::abs(transport(video).value("positionMs").toLongLong() - pausedAt) < 70);
        studio.stopInput(video); hold(250);
        TRANSPORT_CHECK(transport(video).value("stopped").toBool() && transport(video).value("positionMs").toLongLong() < 100);
        studio.setInputLoop(video, true); studio.playInput(video, true); hold(2200);
        TRANSPORT_CHECK(waitFor([&] { return transport(video).value("playing").toBool(); }, 1500));
        std::fprintf(stderr, "PASS file pause, stop, loop and restart on take\n");
        const int audio = studio.addAudioInput(local(files[4]));
        TRANSPORT_CHECK(audio >= 0 && !transport(audio).value("playing").toBool());
        studio.select(audio);
        TRANSPORT_CHECK(studio.previewAudio() == audio);
        studio.take();
        TRANSPORT_CHECK(studio.program() == video && studio.previewAudio() == -1);
        TRANSPORT_CHECK(waitFor([&] { return studio.audioLevels().value(QString::number(audio)).toDouble() > 0.01; }, 3000));
        TRANSPORT_CHECK(waitFor([&] { return state(audio) == "Ended"; }, 4000));
        studio.select(audio); studio.take();
        TRANSPORT_CHECK(waitFor([&] { return transport(audio).value("playing").toBool(); }, 2000) && studio.program() == video);
        studio.stopInput(audio);
        studio.setInputLoop(audio, true);
        studio.playInput(audio, true);
        TRANSPORT_CHECK(waitFor([&] { return transport(audio).value("playing").toBool(); }, 2000));
        hold(1750);
        TRANSPORT_CHECK(waitFor([&] { return transport(audio).value("playing").toBool()
            && studio.audioLevels().value(QString::number(audio)).toDouble() > .01; }, 1500));
        studio.playInput(audio, false);
        TRANSPORT_CHECK(waitFor([&] { return state(audio) == "Paused"; }, 1500));
        const auto pausedAudio = transport(audio).value("positionMs").toLongLong();
        hold(300);
        TRANSPORT_CHECK(std::abs(transport(audio).value("positionMs").toLongLong() - pausedAudio) < 70);
        TRANSPORT_CHECK(studio.seekInput(audio, 300));
        TRANSPORT_CHECK(waitFor([&] {
            const auto position = transport(audio).value("positionMs").toLongLong();
            return state(audio) == "Paused" && std::abs(position - 300) < 70;
        }, 1500));
        studio.playInput(audio, true);
        hold(1550);
        TRANSPORT_CHECK(waitFor([&] { return transport(audio).value("playing").toBool()
            && studio.audioLevels().value(QString::number(audio)).toDouble() > .01; }, 1500));
        studio.setInputLoop(audio, false);
        TRANSPORT_CHECK(waitFor([&] { return state(audio) == "Ended"; }, 4000));
        studio.stopInput(audio);
        studio.removeMediaInput(audio);
        TRANSPORT_CHECK(state(audio).isEmpty());
        std::fprintf(stderr, "PASS audio take/re-take preserves Program video, and single-file loop, pause and loop release\n");
        const int pictures = studio.addSequenceInput("images", {local(files[2]), local(files[3])});
        TRANSPORT_CHECK(pictures >= 0);
        studio.setImageSeconds(pictures, 0, 1); studio.setImageSeconds(pictures, 1, 2);
        studio.playInput(pictures, true);
        TRANSPORT_CHECK(waitFor([&] { return transport(pictures).value("index").toInt() == 1; }, 2200));
        studio.playInput(pictures, false); hold(2300);
        TRANSPORT_CHECK(transport(pictures).value("index").toInt() == 1 && state(pictures) == "Paused");
        studio.setInputLoop(pictures, true); studio.playInput(pictures, true);
        TRANSPORT_CHECK(waitFor([&] { return transport(pictures).value("index").toInt() == 0; }, 3000));
        studio.stopInput(pictures);
        TRANSPORT_CHECK(transport(pictures).value("index").toInt() == 0 && transport(pictures).value("stopped").toBool());
        studio.stepInput(pictures, 1); TRANSPORT_CHECK(transport(pictures).value("index").toInt() == 1);
        studio.stepInput(pictures, -1); TRANSPORT_CHECK(transport(pictures).value("index").toInt() == 0);
        studio.moveSequenceItem(pictures, 0, 1);
        TRANSPORT_CHECK(transport(pictures).value("index").toInt() == 1);
        studio.removeSequenceItem(pictures, 0);
        TRANSPORT_CHECK(transport(pictures).value("count").toInt() == 1 && transport(pictures).value("index").toInt() == 0);
        studio.appendSequenceFiles(pictures, {local(files[3])});
        studio.setImageSeconds(pictures, 1, 2);
        TRANSPORT_CHECK(transport(pictures).value("count").toInt() == 2);
        std::fprintf(stderr, "PASS image intervals, pause, next/previous and loop\n");
        const int videos = studio.addSequenceInput("video", {local(files[0]), local(files[1])});
        const int songs = studio.addSequenceInput("audio", {local(files[4]), local(files[4])});
        TRANSPORT_CHECK(videos >= 0 && songs >= 0);
        studio.playInput(videos, true); studio.playInput(songs, true);
        TRANSPORT_CHECK(waitFor([&] { return transport(videos).value("index").toInt() == 1 && transport(songs).value("index").toInt() == 1; }, 4000));
        TRANSPORT_CHECK(waitFor([&] { return state(videos) == "Ended" && state(songs) == "Ended"; }, 4000));
        studio.setInputLoop(videos, true); studio.setInputLoop(songs, true);
        studio.playInput(videos, true); studio.playInput(songs, true);
        TRANSPORT_CHECK(waitFor([&] { return transport(videos).value("index").toInt() == 1 && transport(songs).value("index").toInt() == 1; }, 4000));
        TRANSPORT_CHECK(waitFor([&] { return transport(videos).value("index").toInt() == 0 && transport(songs).value("index").toInt() == 0; }, 4000));
        studio.stopInput(videos); studio.stopInput(songs);
        studio.loadClip(local(files[0]));
        TRANSPORT_CHECK(waitFor([&] { return studio.sourceState() == "Clip ended"; }, 5000));
        studio.select(2); studio.take();
        TRANSPORT_CHECK(waitFor([&] { return studio.sourceState() == "Clip playing"; }, 2000));
        studio.stopInput(2); TRANSPORT_CHECK(transport(2).value("stopped").toBool());
        studio.setInputLoop(2, true); studio.playInput(2, true); hold(2100);
        TRANSPORT_CHECK(waitFor([&] { return studio.sourceState() == "Clip playing"; }, 1000));
        const auto project = local(directory.filePath("transport.lfproject"));
        studio.saveProject(project); studio.openProject(project);
        TRANSPORT_CHECK(transport(2).value("loop").toBool() && transport(songs).value("loop").toBool());
        TRANSPORT_CHECK(transport(pictures).value("items").toList().value(1).toMap().value("seconds").toInt() == 2);
        TRANSPORT_CHECK(transport(videos).value("count").toInt() == 2 && transport(songs).value("count").toInt() == 2);
        std::fprintf(stderr, "PASS video/audio playlists, built-in clip transport and project persistence\n");
#undef TRANSPORT_CHECK
        return 0;
    }
    if (parser.isSet(audioRoutesTest))
        return verifyAudioRoutes(studio, parser.value(audioRoutesTest), parser.values(bankFile)) ? 0 : 45;
    if (parser.isSet(inputOverlaysTest))
        return verifyInputOverlays(studio, parser.value(inputOverlaysTest), parser.values(bankFile).value(0)) ? 0 : 46;
    if (parser.isSet(stingerTest))
        return verifyStinger(studio, parser.value(stingerTest), parser.values(bankFile).value(0)) ? 0 : 47;
    if (parser.isSet(motionTest))
        return verifyMotionTransitions(studio, parser.value(motionTest)) ? 0 : 48;
    if (parser.isSet(productionCompositionTest))
        return verifyProductionComposition(studio, parser.value(productionCompositionTest)) ? 0 : 44;
    if (parser.isSet(productionAudioTest))
        return verifyProductionAudio(studio, parser.value(productionAudioTest), parser.values(bankFile).value(0)) ? 0 : 43;
    if (parser.isSet(mixerControlsTest)) {
        const auto files = parser.values(bankFile);
        const QDir directory(parser.value(mixerControlsTest));
        if (files.size() != 2 || !QDir().mkpath(directory.absolutePath())) return 33;
        std::array<int, 5> channelSlots;
        for (int i = 0; i < 5; ++i) {
            channelSlots[i] = studio.addAudioInput(QUrl::fromLocalFile(files[0]));
            if (channelSlots[i] < 0) return 33;
            studio.configureInputAudio(channelSlots[i], 1, i != 0, false);
        }
        const int image = studio.addMediaInput(QUrl::fromLocalFile(files[1]));
        if (image < 0 || studio.mediaInputs().size() != 6) return 33;
        studio.select(image);
        studio.take();
        studio.select(channelSlots[0]);
        if (studio.program() != image || studio.preview() == channelSlots[0]) return 33;
        studio.configureInputFraming(image, 4, 1, 0);
        studio.setGain(0.7);
        studio.setMasterMuted(true);
        const auto project = QUrl::fromLocalFile(directory.filePath("mixer.lfproject"));
        studio.saveProject(project);
        if (!QFileInfo::exists(project.toLocalFile())) return 33;
        studio.setMasterMuted(false);
        studio.setGain(1);
        studio.configureInputFraming(image, 1, 0, 0);
        studio.openProject(project);
        if (studio.masterGain() != 0.7 || !studio.masterMuted()
            || studio.inputFraming().value(QString::number(image)).toMap().value("zoom").toDouble() != 4
            || studio.mediaInputs().size() != 6) return 33;
        const auto green = [&] {
            const auto frame = studio.inputThumbnail(image);
            if (frame.isNull()) return false;
            const auto color = frame.pixelColor(frame.width() / 2, frame.height() / 2);
            return color.green() > 180 && color.red() < 50;
        };
        if (!waitFor(green, 6000)) { qWarning("Framing pixel did not turn green"); return 33; }
        studio.setMasterMuted(false);
        studio.setGain(1);
        studio.select(image);
        studio.take();
        for (const int channel : channelSlots)
            studio.playInput(channel, true);
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(channelSlots[0])).toDouble() > 0.01; }, 6000)) return 33;
        studio.recordTo(QUrl::fromLocalFile(directory.filePath("mixer.mkv")));
        if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4000)) return 33;
        const auto hold = [] { waitFor([] { return false; }, 2000); };
        hold();
        studio.configureInputAudio(channelSlots[0], 0.5, false, false); hold();
        studio.configureInputAudio(channelSlots[0], 1, true, false); hold();
        studio.configureInputAudio(channelSlots[0], 1, false, false);
        studio.setGain(0.25); hold();
        studio.setMasterMuted(true); hold();
        studio.setMasterMuted(false);
        studio.setGain(1);
        studio.configureInputAudio(channelSlots[0], 1, true, false);
        studio.configureInputAudio(channelSlots[4], 1, false, false); hold();
        studio.stopRecording();
        if (!waitFor([&] { return studio.recordState() == "Idle"; }, 6000)) return 33;
        studio.configureInputAudio(channelSlots[4], 1, true, false);
        studio.removeMediaInput(channelSlots[4]);
        if (studio.mediaInputs().size() != 5 || studio.program() != image) return 33;
        std::fprintf(stderr, "PASS five audio channels, master persistence, audio-only routing, framing and removal\n");
        return 0;
    }
    if (parser.isSet(webGraphicsDataTest))
        return probeWebGraphicsData(studio) ? 0 : 34;
    if (parser.isSet(browserInteractionTest)) {
        QElapsedTimer startup;
        startup.start();
        const int slot = studio.addMediaInput(QUrl::fromLocalFile(parser.value(browserInteractionTest)));
        const auto color = [&](int red, int green, int blue) {
            const auto frame = studio.browserFrame(slot);
            if (frame.isNull()) return false;
            const auto pixel = frame.pixelColor(900, 30);
            return std::abs(pixel.red() - red) < 10 && std::abs(pixel.green() - green) < 10 && std::abs(pixel.blue() - blue) < 10;
        };
        if (slot < 0 || !waitFor([&] { return color(255, 0, 0); }, 30000)) {
            qWarning("Browser first frame failed: %s", qPrintable(studio.notice())); return 34;
        }
        std::fprintf(stderr, "Browser first content: %lld ms\n", startup.elapsed());
        const auto click = [&](double x, double y) {
            studio.browserInput(slot, {{"type", "mousePressed"}, {"x", x}, {"y", y}, {"button", "left"}, {"buttons", 1}});
            studio.browserInput(slot, {{"type", "mouseReleased"}, {"x", x}, {"y", y}, {"button", "left"}, {"buttons", 0}});
        };
        click(50, 25);
        if (!waitFor([&] { return color(0, 255, 0); }, 4000)) { qWarning("Browser click failed"); return 34; }
        click(50, 95);
        studio.browserInput(slot, {{"type", "text"}, {"text", "Hello áñ"}});
        if (!waitFor([&] { return color(0, 0, 255); }, 4000)) { qWarning("Browser text failed"); return 34; }
        studio.browserInput(slot, {{"type", "mouseWheel"}, {"x", 400}, {"y", 400}, {"deltaY", 400}});
        if (!waitFor([&] { return color(255, 0, 255); }, 4000)) { qWarning("Browser scroll failed"); return 34; }
        studio.browserInput(slot, {{"type", "zoom"}, {"value", 2.0}});
        waitFor([] { return false; }, 500);
        click(100, 50);
        if (!waitFor([&] { return color(0, 255, 0); }, 4000)) { qWarning("Browser zoom click failed"); return 34; }
#if defined(Q_OS_WIN)
        if (!waitFor([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > 0.01; }, 6000)) {
            qWarning("Isolated browser audio failed: %s", qPrintable(studio.notice())); return 34;
        }
        const int quiet = studio.addMediaInput(QUrl::fromLocalFile(parser.value(browserInteractionTest)));
        if (quiet < 0 || !waitFor([&] { return !studio.browserFrame(quiet).isNull(); }, 10000)) return 34;
        waitFor([] { return false; }, 500);
        if (studio.audioLevels().value(QString::number(quiet)).toDouble() > 0.001) {
            qWarning("Browser audio leaked into another page's channel"); return 34;
        }
        if (parser.isSet(recording)) {
            studio.select(slot); studio.take();
            studio.recordTo(QUrl::fromLocalFile(parser.value(recording)));
            if (!waitFor([&] { return studio.recordState() == "Recording"; }, 4000)) return 34;
            waitFor([] { return false; }, 2000);
            studio.configureInputAudio(slot, 1, true, true);
            waitFor([] { return false; }, 2000);
            studio.configureInputAudio(slot, 1, false, true);
            studio.setGain(0.5);
            waitFor([] { return false; }, 2000);
            studio.stopRecording();
            if (!waitFor([&] { return studio.recordState() == "Idle"; }, 6000)) return 34;
        }
#endif
        std::fprintf(stderr, "PASS browser click, Unicode typing, scrolling, zoom coordinates and isolated audio\n");
        return 0;
    }
    if (parser.isSet(inputControlsTest)) {
        const auto pause = [](int milliseconds) {
            QEventLoop loop;
            QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
            loop.exec();
        };
        const auto pair = [&](int preview, int program) {
            return studio.preview() == preview && studio.program() == program;
        };
        studio.select(0);
        studio.take();
        if (!pair(1, 0)) return 27;
        studio.take();
        if (!pair(0, 1)) return 27;
        studio.take(120);
        pause(350);
        if (!pair(1, 0) || studio.transitioning()) return 27;
        studio.moveTBar(0.5);
        if (!pair(1, 0)) return 27;
        studio.moveTBar(0);
        if (!pair(1, 0) || studio.transitioning()) return 27;
        studio.moveTBar(1);
        if (!pair(0, 1)) return 27;
        const int slot = studio.addMediaInput(QUrl::fromLocalFile(parser.value(inputControlsTest)));
        if (slot < 0) return 27;
        studio.select(slot);
        studio.take();
        if (!pair(1, slot)) return 27;
        studio.removeMediaInput(slot);
        if (studio.mediaInputs().isEmpty()) return 27;
        studio.take();
        if (!pair(slot, 1)) return 27;
        studio.removeMediaInput(slot);
        if (!studio.mediaInputs().isEmpty() || !pair(1, 1)) return 27;
        std::fprintf(stderr, "PASS Cut, Fade, T-bar exchange and guarded input removal\n");
        return 0;
    }
    if (parser.isSet(screenProbe)) {
        if (!parser.isSet(recording))
            return 2;
        const auto project = QUrl::fromLocalFile(parser.value(screenProbe));
#if defined(Q_OS_WIN)
        QObject::connect(&studio, &Studio::desktopTargetRequested, &app,
            [&](const QString &id, const QVariantList &targets) {
                if (!targets.isEmpty())
                    studio.shareDesktopTarget(id, targets.constFirst().toMap().value("id").toString());
            });
#endif
        const int slot = studio.addScreenInput(false);
        if (slot < 0)
            return 25;
        bool recordingStarted = false;
        QObject::connect(&studio, &Studio::mediaInputsChanged, &app, [&] {
            if (recordingStarted || studio.mediaInputs().isEmpty()
                || studio.mediaInputs().constFirst().toMap().value("state") != "Sharing screen")
                return;
            recordingStarted = true;
            studio.select(slot);
            studio.take();
            studio.recordTo(QUrl::fromLocalFile(parser.value(recording)));
            QTimer::singleShot(1600, &app, [&] {
                studio.stopScreenInput(slot);
                if (studio.program() != slot || studio.recordState() != "Recording")
                    app.exit(25);
            });
            QTimer::singleShot(3500, &app, [&] { studio.stopRecording(); });
        });
        QObject::connect(&studio, &Studio::statusChanged, &app, [&] {
            if (!recordingStarted || studio.recordState() != "Idle")
                return;
            recordingStarted = false;
            studio.saveProject(project);
            studio.openProject(project);
            const auto entry = studio.mediaInputs().value(0).toMap();
            app.exit(entry.value("screen").toBool() && entry.value("slot").toInt() == slot
                     && entry.value("state") == "Choose screen" && studio.preview() == 1
                     && studio.program() == 1 ? 0 : 25);
        });
        QTimer::singleShot(35000, &app, [&] {
            qWarning().noquote() << studio.notice();
            app.exit(25);
        });
        return app.exec();
    }
    if (parser.isSet(networkInputTest))
        return probeNetworkInput(studio, QUrl(parser.value(networkInputTest)), parser.value(recording),
                                 parser.isSet(networkRetryLimitTest), parser.value(bankFile)) ? 0 : 29;
    if (parser.isSet(videoTallyTest)) {
        const auto tally = [&](int slot, const QString &output) {
            return studio.videoTally().value(QString::number(slot)).toMap().value(output).toBool();
        };
        studio.editScene(0);
        const int child = studio.sceneEditorSlot();
        studio.configureScene(0, -1, 40, 0, 0, 100);
        studio.editScene(1);
        const int parent = studio.sceneEditorSlot();
        studio.configureScene(1, child, 45, 0, 0, 100);
        studio.configureLayer(0, 2, 25, 100, 100, 100, false);
        if (!tally(0, "preview") || !tally(child, "preview") || !tally(parent, "preview")
            || tally(2, "preview") || tally(0, "program"))
            return 28;
        studio.moveTBar(0.5);
        if (!tally(0, "program") || !tally(1, "program"))
            return 28;
        studio.moveTBar(0);
        if (tally(0, "program"))
            return 28;
        studio.take();
        if (!tally(0, "program") || !tally(child, "program") || !tally(parent, "program")
            || tally(0, "preview") || tally(2, "program"))
            return 28;
        studio.select(1);
        studio.take();
        if (tally(0, "program") || !studio.toggleInputOverlay(0, 0)
            || !waitFor([&] { return tally(0, "program"); }, 4000))
            return 28;
        studio.toggleOverlayChannel(0);
        if (tally(0, "program"))
            return 28;
        qInfo("Video tally: PASS nested Preview and Program, hidden layer, transition and live overlay");
        return 0;
    }
    if (parser.isSet(nestedSceneTest)) {
        const bool passed = probeNestedScenes(studio, parser.value(clip), parser.value(nestedSceneTest),
                                              parser.value(recording));
        std::fprintf(stderr, "Nested scene validation, persistence and Program lock: %s\n", passed ? "PASS" : "FAIL");
        return passed ? 0 : 28;
    }
    if (parser.isSet(sourceChangeTest)) {
        const bool passed = probeSourceChanges(studio, parser.values(bankFile),
                                               parser.value(sourceChangeTest), parser.value(recording));
        std::fprintf(stderr, "Source change and project references: %s (%s)\n",
                     passed ? "PASS" : "FAIL", qPrintable(studio.notice()));
        return passed ? 0 : 23;
    }
    if (parser.isSet(projectHistory)) {
        const auto path = parser.value(projectHistory);
        if (!studio.notice().isEmpty() || QFileInfo::exists(path) || QFileInfo::exists(path + ".previous"))
            return 22;
        const auto project = QUrl::fromLocalFile(path);
        studio.editScene(0);
        const auto initial = studio.layerTransforms();
        studio.beginSceneEdit();
        studio.transformLayer(0, 10, 0, 0, 0, 0);
        studio.transformLayer(0, 15, 0, 0, 0, 1);
        studio.endSceneEdit();
        const auto transformed = studio.layerTransforms();
        if (initial == transformed || !studio.sceneCanUndo())
            return 22;
        studio.undoSceneEdit();
        if (studio.layerTransforms() != initial || studio.sceneCanUndo() || !studio.sceneCanRedo())
            return 22;
        studio.redoSceneEdit();
        studio.take();
        studio.undoSceneEdit();
        if (studio.layerTransforms() != transformed || studio.sceneCanRedo())
            return 22;
        studio.select(1);
        studio.take();
        studio.editScene(1);
        if (studio.sceneCanUndo() || studio.sceneCanRedo())
            return 22;
        studio.saveProject(project);
        if (!studio.hasProject() || studio.projectName() != QFileInfo(path).completeBaseName())
            return 22;
        studio.configureTransitions(825, false);
        studio.saveCurrentProject();
        studio.saveCurrentProject();
        studio.openPreviousProject();
        if (studio.fadeMilliseconds() != 350 || !studio.blackoutAudio() || studio.program() != 1)
            return 22;
        studio.openProject(project);
        if (studio.fadeMilliseconds() != 825 || studio.blackoutAudio() || studio.program() != 1)
            return 22;
        studio.editScene(0);
        if (studio.layerTransforms() != transformed || studio.sceneCanUndo() || studio.sceneCanRedo())
            return 22;
        std::fprintf(stderr, "Save, unchanged save, previous revision and current project: PASS\n");
        return 0;
    }
    if (portabilityTest) {
        if (!probePortableProject(studio, parser.value(writePortableFixture))) {
            std::fprintf(stderr, "Portable project export and relocation: FAIL (%s)\n", qPrintable(studio.notice()));
            return 22;
        }
        std::fprintf(stderr, "Portable project export, selection, redaction and relocation: PASS\n");
        if (!probeStudioProfile(studio)) {
            std::fprintf(stderr, "Studio profile round trip, migration and missing devices: FAIL\n");
            return 22;
        }
        std::fprintf(stderr, "Studio profile round trip, migration and missing devices: PASS\n");
        return 0;
    }
    if (parser.isSet(readPortableFixture)) {
        const bool passed = openPortableFixture(studio, QDir(parser.value(readPortableFixture)));
        std::fprintf(stderr, "Portable project from another system: %s (%s)\n", passed ? "PASS" : "FAIL", qPrintable(studio.notice()));
        return passed ? 0 : 22;
    }
    if (parser.isSet(missingCameraProject)) {
        studio.openProject(QUrl::fromLocalFile(parser.value(missingCameraProject)));
        QTimer::singleShot(3000, &app, [&] {
            const bool correct = studio.preview() == 3 && studio.program() == 1 && studio.cameraFrames() == 0
                && studio.cameraInputs()[0].toMap().value("state").toString() == "Reconnecting";
            std::fprintf(stderr, "Missing camera retains its slot: %s\n", correct ? "PASS" : "FAIL");
            app.exit(correct ? 0 : 10);
        });
        return app.exec();
    }
    if (parser.isSet(cameraProbe)) {
        const auto cameras = studio.cameras();
        qsizetype index = 0;
        while (index < cameras.size() && !cameras[index].contains(parser.value(cameraProbe), Qt::CaseInsensitive))
            ++index;
        if (index == cameras.size() || !studio.notice().isEmpty())
            return 9;
        const auto requested = parser.value(cameraSlot).toUpper();
        if (requested != "A" && requested != "B")
            return 9;
        const int slot = requested == "B" ? 1 : 0;
        if (!studio.loadCamera(int(index), slot))
            return 10;
        if (parser.isSet(cameraProject)) {
            studio.select(3 + slot);
            const auto path = QUrl::fromLocalFile(parser.value(cameraProject));
            studio.saveProject(path);
            studio.clearCamera(slot);
            studio.openProject(path);
            if (studio.preview() != 3 + slot || studio.program() != 1
                || studio.cameraInputs()[slot].toMap().value("name").toString().isEmpty()) {
                return 10;
            }
        }
        if (parser.isSet(cameraAudioProbe)) {
            const auto devices = studio.cameraAudioDevices();
            const qsizetype pick = devices.indexOf(parser.value(cameraAudioProbe), 1);
            if (pick < 0 || !studio.assignCameraAudio(slot, int(pick)))
                return 26;
        }
        studio.select(3 + slot);
        studio.take();
        if (parser.isSet(cameraRecovery)) {
            QTimer::singleShot(2200, &app, [&, slot] {
                if (studio.cameraFrames(slot) < 20 || !studio.requestCameraProbeInterruption(slot))
                    app.exit(10);
            });
            QTimer::singleShot(3000, &app, [&, slot] {
                if (studio.cameraInputs()[slot].toMap().value("state").toString() != "Reconnecting"
                    || studio.program() != 3 + slot) {
                    app.exit(10);
                }
            });
        }
        QTimer::singleShot(parser.isSet(cameraRecovery) ? 8400 : 4000, &app, [&, slot] {
            const auto frames = studio.cameraFrames(slot);
            std::fprintf(stderr, "Camera video frames received: %u\n", frames);
            bool passed = frames >= 30 && studio.notice().isEmpty();
            if (parser.isSet(cameraAudioProbe)) {
                const auto buffers = studio.cameraAudioBuffers(slot);
                std::fprintf(stderr, "Camera audio buffers received: %u\n", buffers);
                passed = passed && buffers >= 30;
                studio.assignCameraAudio(slot, 0);
            }
            if (passed && parser.isSet(cameraLifecycle)) {
                studio.clearCamera(slot);
                const bool stayedOnAir = !studio.notice().isEmpty() && studio.cameraFrames(slot) >= frames;
                studio.select(1);
                studio.take();
                studio.clearCamera(slot);
                passed = stayedOnAir && studio.cameraFrames(slot) == 0 && studio.notice().isEmpty()
                    && studio.cameraInputs()[slot].toMap().value("name").toString().isEmpty();
                std::fprintf(stderr, "Camera on-air guard and safe removal: %s\n", passed ? "PASS" : "FAIL");
            }
            app.exit(passed ? 0 : 10);
        });
        return app.exec();
    }
    if (parser.isSet(micProbe)) {
        studio.setMicrophone(true);
        QTimer::singleShot(4000, &app, [&] {
            const bool received = studio.microphoneState() == "Live";
            studio.setMicrophone(false);
            std::fprintf(stderr, "Default audio samples received: %s\n", received ? "yes" : "no");
            app.exit(received ? 0 : 12);
        });
        return app.exec();
    }
    if (parser.isSet(smoke)) {
        const auto profileCount = studio.recordingProfiles().size();
        const auto readProfile = [&](const QCommandLineOption &index, const QCommandLineOption &hd) {
            if (!parser.isSet(index))
                return parser.isSet(hd) ? 1 : 0;
            bool valid = false;
            const int profile = parser.value(index).toInt(&valid);
            return valid && profile >= 0 && profile < profileCount && !parser.isSet(hd) ? profile : -1;
        };
        const int primaryProfile = readProfile(programProfile, programHd);
        const int secondaryProfile = readProfile(secondaryRecordingProfile, secondaryHd);
        if (primaryProfile < 0 || secondaryProfile < 0)
            return 2;
        const bool overlapping = parser.isSet(overlappingOutputs);
        bool valid = false;
        const int seconds = parser.value(smoke).toInt(&valid);
        const int maxSeconds = overlapping ? 8 * 3600 + 60 : 7200;
        if (!valid || seconds < 4 || (overlapping && seconds < 20) || seconds > maxSeconds || !parser.isSet(recording)
            || !studio.notice().isEmpty())
            return 2;
        const int stopMs = seconds * 1000;
        const auto receiver = QUrl(parser.value(stream));
        if (parser.isSet(stream) && (receiver.scheme() != "rtmp"
            || (receiver.host() != "127.0.0.1" && receiver.host() != "::1")))
            return 2;
        const auto extraReceivers = parser.values(extraRtmp);
        if (!extraReceivers.isEmpty()) {
            if (!parser.isSet(stream) || extraReceivers.size() >= studio.rtmpDestinationLimit())
                return 2;
            QList<QUrl> targets{receiver};
            for (const auto &address : extraReceivers) {
                const QUrl target(address, QUrl::StrictMode);
                if (!target.isValid() || target.scheme() != "rtmp" || target.path().isEmpty() || !target.userInfo().isEmpty()
                    || (target.host() != "127.0.0.1" && target.host() != "::1") || targets.contains(target))
                    return 2;
                targets.append(target);
            }
        }
        const auto extraRtmpSending = [&] {
            if (extraReceivers.isEmpty())
                return true;
            const auto routes = studio.rtmpDestinations();
            return std::all_of(routes.cbegin() + 1, routes.cbegin() + 1 + extraReceivers.size(), [](const auto &route) {
                return route.toMap().value("state").toString() == "Sending";
            });
        };
        const auto srtReceiver = QUrl(parser.value(srt));
        if (parser.isSet(srt) && (srtReceiver.scheme() != "srt"
            || (srtReceiver.host() != "127.0.0.1" && srtReceiver.host() != "::1") || seconds < 8))
            return 2;

        QObject::connect(&studio, &Studio::fatalError, &app, [&] {
            qCritical().noquote() << studio.notice();
            app.exit(3);
        });
        const bool expectStreamLoss = parser.isSet(disconnect);
        const bool expectStreamRecovery = parser.isSet(recoverStream);
        const bool expectRetryCancellation = parser.isSet(cancelRetry);
        const int streamScenarios = expectStreamLoss + expectStreamRecovery + expectRetryCancellation;
        if ((streamScenarios && !parser.isSet(stream)) || streamScenarios > 1)
            return 2;
        const bool expectBackupFailure = parser.isSet(backupFailure);
        if (expectBackupFailure && !parser.isSet(backupRecord))
            return 2;
        const bool keepIso = parser.isSet(isoThroughout);
        if (keepIso && (!parser.isSet(iso) || parser.isSet(secondIso)))
            return 2;
        bool backupFailed = false;
        bool streamSent = false;
        bool srtSent = false;
        bool streamLost = false;
        bool streamReconnecting = false;
        bool streamRecovered = false;
        bool streamRetryCancelled = false;
        QObject::connect(&studio, &Studio::outputError, &app, [&] {
            if (expectBackupFailure && studio.backupRecordState() == "Error"
                && (studio.recordState() == "Recording" || studio.recordState() == "Starting")) {
                backupFailed = true;
                return;
            }
            if (expectStreamLoss && streamSent && studio.streamState() == "Error"
                && studio.recordState() == "Recording" && extraRtmpSending()) {
                streamLost = true;
                return;
            }
            qCritical().noquote() << studio.notice();
            app.exit(4);
        });
        bool finalizing = false;
        QObject::connect(&studio, &Studio::statusChanged, &app, [&] {
            if (!streamReconnecting && streamSent && studio.streamState() == "Reconnecting"
                && studio.recordState() == "Recording") {
                streamReconnecting = true;
                if (expectRetryCancellation && studio.streamRetryCount() == 1) {
                    QTimer::singleShot(0, &app, [&] {
                        studio.stopStreaming();
                        streamRetryCancelled = !studio.streaming() && studio.streamState() == "Idle";
                    });
                }
            }
            if (streamReconnecting && studio.streamState() == "Sending" && studio.recordState() == "Recording")
                streamRecovered = true;
            streamSent = streamSent || studio.streamState() == "Sending";
            srtSent = srtSent || studio.srtState() == "Sending";
            if (finalizing && studio.recordState() == "Idle" && (!keepIso || studio.isoState() == "Idle"))
                app.exit((parser.isSet(stream) && !streamSent) || (expectStreamLoss && !streamLost)
                    || !extraRtmpSending()
                    || (parser.isSet(srt) && !srtSent)
                    || (expectStreamRecovery && !streamRecovered)
                    || (expectRetryCancellation && (!streamRetryCancelled || studio.streaming()))
                    || (expectBackupFailure && !backupFailed) ? 6 : 0);
        });
        const auto playlist = parser.values(playlistClip);
        if ((parser.isSet(playlistLiveEdit) || parser.isSet(playlistNext)) && playlist.size() != 3)
            return 2;
        if ((parser.isSet(playlistTrim) || parser.isSet(playlistPreload) || parser.isSet(playlistReturn))
            && playlist.size() != 2)
            return 2;
        const bool isoTest = parser.isSet(iso);
        const bool isoWithAudio = parser.isSet(isoAudio);
        const bool dualIso = parser.isSet(secondIso);
        const bool bankScenario = parser.isSet(bankTest);
        const bool libraryScenario = parser.isSet(libraryTest);
        const bool browserScenario = parser.isSet(browserSource);
        const bool audioScenario = parser.isSet(audioMixTest);
        const bool dualScene = parser.isSet(dualSceneTest);
        if (dualScene && !bankScenario)
            return 2;
        if (parser.isSet(monitorProbe) && !audioScenario)
            return 2;
        int otherIsoSource = -1;
        if (dualIso) {
            if (!isoWithAudio || seconds < 8 || bankScenario || libraryScenario || browserScenario
                || audioScenario || parser.values(bankFile).size() != 1)
                return 2;
            otherIsoSource = studio.addMediaInput(QUrl::fromLocalFile(parser.value(bankFile)));
            if (otherIsoSource < 0)
                return 2;
        }
        if (audioScenario) {
            const auto files = parser.values(bankFile);
            if (files.size() != 2 || !playlist.isEmpty() || bankScenario || browserScenario)
                return 2;
            const int first = studio.addMediaInput(QUrl::fromLocalFile(files[0]));
            const int second = studio.addMediaInput(QUrl::fromLocalFile(files[1]));
            if (first < 0 || second < 0)
                return 24;
            studio.configureInputAudio(second, 0.5, false, false);
            if (parser.isSet(backupAux)) {
                studio.setAuxiliarySend(first, true);
                studio.setAuxiliarySend(second, true);
                studio.setAuxiliaryExcludedSource(first);
            }
            const auto project = QUrl::fromLocalFile(parser.value(audioMixTest));
            studio.saveProject(project);
            studio.openProject(project);
            const auto settings = studio.audioSettings().value(QString::number(second)).toMap();
            if (settings.value("gain").toDouble() != 0.5 || settings.value("follow").toBool()
                || settings.value("auxiliary").toBool() != parser.isSet(backupAux)) {
                qWarning() << "Audio settings did not restore" << studio.notice() << settings;
                return 24;
            }
            if (parser.isSet(backupAux) && (studio.auxiliaryExcludedSource() != first
                || !studio.audioSettings().value(QString::number(first)).toMap().value("auxiliary").toBool())) {
                qWarning() << "Aux exclusion did not restore" << studio.notice() << studio.auxiliaryExcludedSource() << first;
                return 24;
            }
            studio.select(first);
            QTimer::singleShot(1900, &app, [&, first, second] {
                const auto levels = studio.audioLevels();
                if (levels.value(QString::number(first)).toDouble() < 0.2
                    || levels.value(QString::number(second)).toDouble() < 0.2) {
                    qWarning() << "Audio meters did not receive inputs" << studio.notice() << levels;
                    app.exit(24);
                }
            });
            QTimer::singleShot(2400, &app, [&, second] {
                studio.configureInputAudio(second, 0.5, true, false);
                if (parser.isSet(monitorProbe) && !studio.probeMonitor(second))
                    app.exit(24);
            });
            if (parser.isSet(monitorProbe)) {
                QTimer::singleShot(3300, &app, [&, second] {
                    if (studio.monitorState() != "Listening" || studio.monitorSource() != second
                        || studio.monitorAfterFader() || studio.monitorPeak() < 0.3
                        || !studio.probeMonitor(second, true)) {
                        qWarning() << "PFL did not receive the muted source" << studio.monitorState() << studio.monitorSource() << studio.monitorPeak() << studio.notice() << studio.inputTransports().value(QString::number(second));
                        app.exit(24);
                    }
                });
                QTimer::singleShot(4100, &app, [&, second] {
                    if (studio.monitorState() != "Listening" || studio.monitorSource() != second
                        || !studio.monitorAfterFader() || studio.monitorPeak() > 0.01) {
                        qWarning("AFL did not respect channel mute");
                        app.exit(24);
                    }
                });
                QTimer::singleShot(5600, &app, [&, second] {
                    if (studio.monitorState() != "Listening" || studio.monitorSource() != second
                        || !studio.monitorAfterFader() || studio.monitorPeak() < 0.3) {
                        qWarning("AFL did not receive the unmuted source");
                        app.exit(24);
                    }
                    if (!parser.isSet(backupAux))
                        studio.stopListening();
                    else if (!studio.probeAuxiliaryMonitor())
                        app.exit(24);
                });
                if (parser.isSet(backupAux)) {
                    QTimer::singleShot(6400, &app, [&] {
                        if (!studio.monitorAuxiliary() || studio.monitorState() != "Listening"
                            || studio.monitorPeak() < 0.2) {
                            qWarning("Aux 1 did not reach the monitor");
                            app.exit(24);
                        }
                        studio.stopListening();
                    });
                }
            }
            QTimer::singleShot(4300, &app, [&, first, second] {
                studio.configureInputAudio(first, 0.25, false, true);
                studio.configureInputAudio(second, 0.5, false, false);
            });
            QTimer::singleShot(6500, &app, [&] {
                studio.select(1);
                studio.take();
            });
        }
        if (browserScenario) {
            const auto address = parser.value(browserSource);
            const auto page = address.startsWith("https://") ? QUrl(address) : QUrl::fromLocalFile(address);
            const int slot = studio.addMediaInput(page);
            if (slot < 0 || !studio.htmlAvailable())
                return 20;
            studio.editScene(0);
            studio.configureScene(0, -1, 40, 90, 90, 100);
            studio.configureLayer(0, slot, 100, 0, 0, 100, true);
            if (parser.isSet(browserProject)) {
                const auto path = QUrl::fromLocalFile(parser.value(browserProject));
                studio.saveProject(path);
                studio.openProject(path);
                if (studio.extraLayers().constFirst().toMap().value("source").toInt() != slot)
                    return 20;
            }
            studio.select(0);
            QTimer::singleShot(1500, &app, [&] { studio.editScene(0); });
            QTimer::singleShot(4200, &app, [&, slot] {
                const auto entry = studio.mediaInputs().constFirst().toMap();
                if (entry.value("slot").toInt() != slot || entry.value("state").toString() != "Ready"
                    || studio.preview() != 5 || studio.program() != 0) {
                    std::fprintf(stderr, "Browser source status: %s — %s\n",
                        qPrintable(entry.value("state").toString()), qPrintable(studio.notice()));
                    app.exit(20);
                    return;
                }
                studio.take();
            });
        }
        int imageSlot = -1;
        if (libraryScenario) {
            const auto fail = [&studio](const char *step) {
                qWarning().noquote() << "Media library check failed at" << step << studio.notice();
                return 19;
            };
            const auto images = parser.values(libraryImage);
            if (images.size() != 2 || !parser.isSet(clip) || bankScenario || !playlist.isEmpty())
                return 2;
            const int background = studio.addMediaInput(QUrl::fromLocalFile(parser.value(clip)));
            imageSlot = studio.addMediaInput(QUrl::fromLocalFile(images[0]), false);
            if (background < 0 || imageSlot < 0)
                return fail("import");
            for (int index = 0; index < 5; ++index) {
                if (studio.duplicateMediaInput(imageSlot) < 0)
                    return fail("duplicate");
            }
            const int temporary = studio.mediaInputs().constLast().toMap().value("slot").toInt();
            if (!studio.setMediaInputLoaded(temporary, true) || !studio.setMediaInputLoaded(temporary, false))
                return fail("load/unload");
            studio.removeMediaInput(temporary);
            studio.renameMediaInput(imageSlot, QStringLiteral("Studio graphic"));
            studio.relinkMediaInput(imageSlot, QUrl::fromLocalFile(images[1]));
            studio.moveMediaInput(imageSlot, -1);
            if (!studio.setMediaInputLoaded(imageSlot, true))
                return fail("image load");
            const auto before = studio.mediaInputs();
            if (before.size() != 6 || before.constFirst().toMap().value("slot").toInt() != imageSlot)
                return fail("catalogue order");
            const auto expected = before.constFirst().toMap();
            studio.editScene(0);
            studio.configureScene(background, -1, 40, 90, 90, 100);
            studio.configureLayer(0, imageSlot, 100, 0, 0, 100, true);
            const auto project = QUrl::fromLocalFile(parser.value(libraryTest));
            studio.saveProject(project);
            studio.openProject(project);
            const auto after = studio.mediaInputs();
            if (after.size() != before.size() || after.constFirst().toMap().value("id") != expected.value("id")
                || !after.constFirst().toMap().value("available").toBool()
                || studio.extraLayers().constFirst().toMap().value("source").toInt() != imageSlot
                || studio.setMediaInputLoaded(imageSlot, false)) {
                return fail("reopen or protected unload");
            }
            studio.removeMediaInput(imageSlot);
            if (studio.mediaInputs().size() != after.size())
                return fail("protected removal");
            studio.select(background);
            QTimer::singleShot(4600, &app, [&, original = images[0], relinked = images[1]] {
                if (studio.program() != 5) {
                    app.exit(19);
                    return;
                }
                studio.relinkMediaInput(imageSlot, QUrl::fromLocalFile(original));
                if (studio.mediaInputs().constFirst().toMap().value("path").toString() != relinked)
                    app.exit(19);
            });
        }
        int secondBackground = -1;
        int secondInset = -1;
        int duplicateSceneSlot = -1;
        if (bankScenario) {
            const auto paths = parser.values(bankFile);
            if (paths.size() != 2 || !playlist.isEmpty())
                return 2;
            const int background = studio.addMediaInput(QUrl::fromLocalFile(paths[0]));
            const int inset = studio.addMediaInput(QUrl::fromLocalFile(paths[1]));
            if (background < 0 || inset < 0 || background == inset)
                return 16;
            const int duplicate = studio.duplicateMediaInput(inset);
            if (duplicate < 0 || duplicate == inset)
                return 16;
            studio.relinkMediaInput(duplicate, QUrl::fromLocalFile(paths[0]));
            const auto relinked = studio.checkMediaFiles();
            if (relinked.size() != 3 || relinked[2].toMap().value("path").toString() != QFileInfo(paths[0]).absoluteFilePath())
                return 16;
            studio.removeMediaInput(duplicate);
            studio.renameMediaInput(background, QStringLiteral("Background source"));
            studio.configureScene(background, inset, 40, 90, 90, 100);
            if (parser.isSet(layerTest)) {
                studio.configureLayer(0, inset, 30, 15, 15, 100, true);
                studio.configureLayer(1, background, 30, 15, 15, 100, true);
                studio.swapLayers();
            }
            const auto layers = studio.extraLayers();
            QVariantMap preparedSecondScene;
            QVariantList preparedSceneCatalog;
            if (dualScene) {
                studio.editScene(1);
                studio.configureScene(1, background, 30, 10, 10, 50);
                preparedSecondScene = studio.scene();
                duplicateSceneSlot = studio.createScene(studio.preview());
                if (duplicateSceneSlot < 0 || studio.scene() != preparedSecondScene)
                    return 18;
                studio.renameScene(duplicateSceneSlot, QStringLiteral("Interview"));
                studio.moveScene(duplicateSceneSlot, -1);
                preparedSceneCatalog = studio.sceneCatalog();
                if (preparedSceneCatalog.size() != 3
                    || preparedSceneCatalog[1].toMap().value("slot").toInt() != duplicateSceneSlot)
                    return 18;
                studio.editScene(0);
            }
            studio.moveMediaInput(inset, -1);
            studio.removeMediaInput(background);
            const auto before = studio.mediaInputs();
            if (before.size() != 2 || before[0].toMap().value("slot").toInt() != inset)
                return 16;
            const auto path = QUrl::fromLocalFile(parser.value(bankTest));
            const auto scene = studio.scene();
            if (dualScene)
                studio.select(duplicateSceneSlot);
            studio.saveProject(path);
            studio.openProject(path);
            const auto restored = studio.mediaInputs();
            secondBackground = inset;
            secondInset = background;
            if (dualScene) {
                if (studio.preview() != duplicateSceneSlot || studio.scene() != preparedSecondScene)
                    return 18;
                studio.editScene(0);
            }
            if (restored.size() != 2 || studio.scene() != scene || studio.extraLayers() != layers)
                return 16;
            if (dualScene) {
                studio.editScene(1);
                if (studio.scene() != preparedSecondScene || studio.sceneCatalog() != preparedSceneCatalog)
                    return 18;
                studio.editScene(0);
                studio.select(0);
            }
            for (qsizetype i = 0; i < restored.size(); ++i) {
                if (restored[i].toMap().value("id") != before[i].toMap().value("id"))
                    return 16;
            }
        }
        if (parser.isSet(sceneTest)) {
            studio.configureScene(1, 2, 40, 90, 90, 75);
            const auto path = QUrl::fromLocalFile(parser.value(sceneTest));
            const auto expected = studio.scene();
            studio.saveProject(path);
            studio.configureScene(0, -1, 60, 0, 0, 100);
            studio.openProject(path);
            if (studio.scene() != expected)
                return 13;
        }
        if (parser.isSet(backupAux) && !parser.isSet(backupRecord))
            return 2;
        if ((isoTest || parser.isSet(sceneTest) || (parser.isSet(backupAux) && !audioScenario))
            && (!parser.isSet(clip) || !playlist.isEmpty()))
            return 2;
        if (isoWithAudio && !isoTest)
            return 2;
        int rtmpAudioBus = 0;
        if (parser.isSet(rtmpAuxTone)) {
            if (!parser.isSet(stream) || parser.isSet(clip) || !playlist.isEmpty()
                || bankScenario || libraryScenario || audioScenario)
                return 2;
            const int tone = studio.addAudioInput(QUrl::fromLocalFile(parser.value(rtmpAuxTone)));
            if (tone < 0)
                return 2;
            rtmpAudioBus = 7;
            studio.setInputLoop(tone, true);
            studio.setProgramSend(tone, false);
            studio.setBusSend(tone, rtmpAudioBus, true);
            studio.playInput(tone, true);
            if (!waitFor([&] { return studio.audioLevels().value(QString::number(tone)).toDouble() > .1; }, 6000))
                return 2;
        }
        QTimer::singleShot(150, &app, [&] {
            studio.setTone(playlist.isEmpty() && !parser.isSet(clip) && !bankScenario && !libraryScenario && !audioScenario);
            if (playlist.isEmpty())
                studio.take();
            studio.recordTo(QUrl::fromLocalFile(parser.value(recording)), primaryProfile);
            if (parser.isSet(stream))
                studio.streamTo(parser.value(stream), !expectStreamLoss, rtmpAudioBus);
            for (int i = 0; i < extraReceivers.size(); ++i)
                studio.startRtmpDestination(i + 1, extraReceivers[i], {}, false);
            if (parser.isSet(srt))
                studio.sendSrt(parser.value(srt));
        });
        if (parser.isSet(srt))
            QTimer::singleShot(overlapping ? stopMs - 5000 : 5000, &app, [&] { studio.stopSrt(); });
        bool changedPreloadedRange = false;
        if (!playlist.isEmpty()) {
            if (parser.isSet(playlistReturn)) {
                QTimer::singleShot(3700, &app, [&] {
                    if (studio.playlistRunning() || studio.program() != 0)
                        app.exit(11);
                });
            }
            if (parser.isSet(playlistPreload)) {
                QObject::connect(&studio, &Studio::selectionChanged, &app, [&, wasOnAir = false]() mutable {
                    if (studio.playlistRunning()) {
                        if (wasOnAir && studio.program() != 2)
                            app.exit(11);
                        wasOnAir |= studio.program() == 2;
                    }
                });
                QObject::connect(&studio, &Studio::nextPlaylistStatusChanged, &app, [&] {
                    if (changedPreloadedRange || studio.nextPlaylistStatus() != QStringLiteral("Ready"))
                        return;
                    changedPreloadedRange = true;
                    QTimer::singleShot(0, &app, [&] {
                        if (!studio.setPlaylistRange(1, 1550, 3980)
                            || studio.nextPlaylistStatus() != QStringLiteral("Preparing"))
                            app.exit(11);
                    });
                });
                QTimer::singleShot(1900, &app, [&] {
                    if (!changedPreloadedRange || studio.playlistIndex() != 0 || studio.nextPlaylistIndex() != 1
                        || studio.program() != 2 || studio.nextPlaylistStatus() != QStringLiteral("Ready"))
                        app.exit(11);
                });
            }
            QTimer::singleShot(100, &app, [&] {
                QList<QUrl> entries;
                for (const auto &path : playlist)
                    entries.append(QUrl::fromLocalFile(path));
                studio.appendPlaylist(entries);
                studio.setPlaylistRepeat(parser.isSet(repeatPlaylist));
                studio.setPlaylistRestoreProgram(parser.isSet(playlistReturn));
                if (parser.isSet(playlistTrim) && (studio.setPlaylistRange(0, 1550, 1200)
                                                   || !studio.setPlaylistRange(0, 1550, 3980))) {
                    app.exit(11);
                    return;
                }
                if (parser.isSet(playlistPreload) && !studio.setPlaylistRange(1, 0, 800)) {
                    app.exit(11);
                    return;
                }
                if (parser.isSet(playlistProject)) {
                    const auto project = QUrl::fromLocalFile(parser.value(playlistProject));
                    studio.saveProject(project);
                    if (parser.isSet(playlistTrim)) {
                        studio.setPlaylistRange(0, 0, -1);
                        studio.saveCurrentProject();
                        studio.openPreviousProject();
                        if (studio.playlistRange(0).value("outMs").toInt() != 3980) {
                            app.exit(11);
                            return;
                        }
                        studio.saveProject(project);
                    }
                    while (!studio.playlistNames().isEmpty())
                        studio.removePlaylistClip(0);
                    studio.setPlaylistRestoreProgram(false);
                    studio.openProject(project);
                    const auto media = studio.checkMediaFiles();
                    if (studio.playlistNames().size() != entries.size() || media.size() != entries.size()) {
                        app.exit(11);
                        return;
                    }
                    if (studio.playlistRestoreProgram() != parser.isSet(playlistReturn)) {
                        app.exit(11);
                        return;
                    }
                    for (qsizetype index = 0; index < media.size(); ++index) {
                        const auto expected = QFileInfo(entries[index].toLocalFile()).isFile();
                        if (media[index].toMap().value("ready").toBool() != expected) {
                            app.exit(11);
                            return;
                        }
                    }
                }
                const int previewBeforeRehearsal = studio.preview();
                const int programBeforeRehearsal = studio.program();
                const auto rehearsal = studio.rehearsePlaylist(0);
                if (rehearsal.size() != entries.size() + 1 || studio.playlistRunning()
                    || studio.preview() != previewBeforeRehearsal || studio.program() != programBeforeRehearsal
                    || studio.recordState() != "Idle" || studio.streaming()) {
                    app.exit(11);
                    return;
                }
                if (parser.isSet(playlistTrim)) {
                    const auto first = rehearsal.constFirst().toMap();
                    if (first.value("inMs").toInt() != 1550 || first.value("outMs").toInt() != 3980) {
                        app.exit(11);
                        return;
                    }
                }
                for (qsizetype row = 0; row < entries.size(); ++row) {
                    const auto action = rehearsal.at(row).toMap();
                    const QFileInfo file(entries.at(row).toLocalFile());
                    if (action.value("name").toString() != file.fileName()
                        || action.value("skipped").toBool() != !(file.isFile() && file.isReadable())) {
                        app.exit(11);
                        return;
                    }
                }
                if (parser.isSet(playlistReturn)) {
                    if (rehearsal.constLast().toMap().value("action") != QStringLiteral("Return to previous Program source")) {
                        app.exit(11);
                        return;
                    }
                    studio.select(0);
                    studio.take();
                }
                studio.startPlaylist();
            });
            if (parser.isSet(playlistLiveEdit)) {
                QTimer::singleShot(550, &app, [&] {
                    if (!studio.playlistRunning() || studio.playlistIndex() != 0) {
                        app.exit(11);
                        return;
                    }
                    const auto initial = studio.playlistNames();
                    const int onAir = studio.program();
                    if (studio.setPlaylistRange(0, 0, 100)) {
                        app.exit(11);
                        return;
                    }
                    studio.removePlaylistClip(0);
                    studio.movePlaylistClip(0, 1);
                    studio.movePlaylistClip(1, 0);
                    if (studio.playlistNames() != initial) {
                        app.exit(11);
                        return;
                    }
                    studio.movePlaylistClip(2, 1);
                    studio.removePlaylistClip(2);
                    studio.appendPlaylist({QUrl::fromLocalFile(playlist[1])});
                    const QStringList expected{initial[0], initial[2], initial[1]};
                    if (studio.playlistNames() != expected || studio.program() != onAir || studio.playlistIndex() != 0)
                        app.exit(11);
                });
            }
            if (parser.isSet(playlistNext)) {
                // Give the opening test plate a visible Program segment before advancing.
                QObject::connect(&studio, &Studio::monitorFrame, &app,
                                 [&, scheduled = false](bool live, const QImage &frame) mutable {
                    if (scheduled || !live || studio.playlistIndex() != 0 || studio.program() != 2 || frame.isNull())
                        return;
                    const auto color = frame.pixelColor(frame.rect().center());
                    if (std::max({color.red(), color.green(), color.blue()}) <= 40)
                        return;
                    scheduled = true;
                    QTimer::singleShot(850, &app, [&] {
                        if (studio.playlistIndex() != 0 || studio.program() != 2 || studio.nextPlaylistIndex() != 1) {
                            app.exit(11);
                            return;
                        }
                        studio.nextPlaylistClip();
                        if (studio.playlistIndex() != 2 || studio.nextPlaylistIndex() != -1) {
                            app.exit(11);
                            return;
                        }
                        studio.nextPlaylistClip();
                        if (studio.playlistIndex() != 2)
                            app.exit(11);
                    });
                });
            }
        } else if (!browserScenario && !audioScenario) {
            const bool prewarmIsoClip = parser.isSet(clip) && !libraryScenario && isoTest && isoWithAudio
                && LiveForgeMedia::useDecoderClipIsoTimestamps();
            if (prewarmIsoClip) {
                studio.loadClip(QUrl::fromLocalFile(parser.value(clip)));
                studio.playClip(false);
            }
            QTimer::singleShot(1200, &app, [&, prewarmIsoClip] {
                if (prewarmIsoClip)
                    studio.playClip(true);
                else if (parser.isSet(clip) && !libraryScenario)
                    studio.loadClip(QUrl::fromLocalFile(parser.value(clip)));
                if (parser.isSet(sceneTest)) {
                    studio.configureScene(1, 2, 40, 90, 90, 75);
                    studio.select(5);
                } else if (bankScenario || libraryScenario) {
                    studio.select(5);
                } else {
                    studio.select(parser.isSet(clip) && (!isoTest || isoWithAudio || keepIso) && !parser.isSet(backupAux) ? 2 : 1);
                }
                if (isoTest)
                    studio.recordIsoTo(QUrl::fromLocalFile(parser.value(iso)), 2, isoWithAudio, secondaryProfile);
            });
            if (isoTest && !keepIso)
                QTimer::singleShot(overlapping ? stopMs - 5500 : 4300, &app, [&] { studio.stopIso(2); });
            if (dualIso) {
                QTimer::singleShot(2300, &app, [&, otherIsoSource] {
                    studio.recordIsoTo(QUrl::fromLocalFile(parser.value(secondIso)), otherIsoSource, true, secondaryProfile);
                    if (studio.isolatedRecordings().size() != 2)
                        app.exit(27);
                });
                QTimer::singleShot(overlapping ? stopMs - 3500 : 6500, &app, [&, otherIsoSource] {
                    const auto recordings = studio.isolatedRecordings();
                    if (recordings.size() != 1 || recordings.first().toMap().value("source").toInt() != otherIsoSource) {
                        app.exit(27);
                        return;
                    }
                    studio.stopIso(otherIsoSource);
                });
            }
            if (isoWithAudio && !keepIso) {
                QTimer::singleShot(overlapping ? stopMs - 2000 : 5400, &app, [&] {
                    studio.select(1);
                    studio.take();
                });
            }
            if (parser.isSet(manual)) {
                studio.configureTransitions(studio.fadeMilliseconds(), !parser.isSet(keepBlackoutAudio));
                QTimer::singleShot(2200, &app, [&] { studio.moveTBar(0.5); });
                QTimer::singleShot(4000, &app, [&] { studio.moveTBar(0); });
                QTimer::singleShot(5000, &app, [&] { studio.toggleBlackout(); });
                QTimer::singleShot(7000, &app, [&] { studio.toggleBlackout(); });
            } else {
                QTimer::singleShot((parser.isSet(sceneTest) || bankScenario || libraryScenario) ? 3000 : 2200, &app, [&] {
                    if (parser.isSet(sceneTest) && studio.program() != 0) {
                        app.exit(13);
                        return;
                    }
                    studio.take(350);
                });
            }
        }
        if (bankScenario) {
            if (parser.isSet(layerTest)) {
                QTimer::singleShot(4400, &app, [&] {
                    studio.configureLayer(1, -1, 30, 15, 15, 0, false);
                });
            }
            if (dualScene) {
                QTimer::singleShot(4200, &app, [&] {
                    if (studio.program() != 5) {
                        app.exit(18);
                        return;
                    }
                    const auto copy = studio.sceneCatalog().at(1).toMap();
                    studio.editScene(copy.value("index").toInt());
                    studio.configureScene(secondBackground, secondInset, 40, 90, 90, 100);
                    if (!studio.sceneEditable() || studio.preview() != duplicateSceneSlot || studio.program() != 5) {
                        app.exit(18);
                        return;
                    }
                    studio.saveProject(QUrl::fromLocalFile(parser.value(bankTest)));
                });
            }
            QTimer::singleShot(6000, &app, [&] {
                if (!dualScene)
                    studio.select(studio.scene().value("inset").toInt());
                studio.take();
            });
            if (dualScene) {
                QTimer::singleShot(6550, &app, [&] {
                    studio.removeScene(duplicateSceneSlot);
                    if (studio.program() != duplicateSceneSlot || studio.sceneEditable()
                        || studio.sceneCatalog().size() != 3) {
                        app.exit(18);
                        return;
                    }
                    studio.configureScene(1, -1, 40, 90, 90, 100);
                });
            }
        }
        if (parser.isSet(sceneTest)) {
            QTimer::singleShot(4000, &app, [&] {
                if (studio.program() != 5 || studio.sceneEditable()) {
                    app.exit(13);
                    return;
                }
                studio.configureScene(0, -1, 60, 0, 0, 100);
                studio.saveProject(QUrl::fromLocalFile(parser.value(sceneTest)));
            });
        }
        bool graphicTaken = false;
        if (parser.isSet(overlay)) {
            const auto takeGraphic = [&] {
                if (!graphicTaken && studio.overlayState() == "Graphic ready") {
                    graphicTaken = true;
                    studio.setOverlay(true);
                }
            };
            QTimer::singleShot(300, &app, [&] {
                studio.loadOverlay(QUrl::fromLocalFile(parser.value(overlay)));
            });
            QTimer::singleShot(3200, &app, [&, takeGraphic] {
                QObject::connect(&studio, &Studio::statusChanged, &app, takeGraphic);
                takeGraphic();
            });
            QTimer::singleShot((seconds - 2) * 1000, &app, [&] {
                if (!graphicTaken) {
                    std::fprintf(stderr, "%s: %s\n", qPrintable(studio.overlayState()), qPrintable(studio.notice()));
                    app.exit(7);
                }
            });
        }
        if (parser.isSet(backupRecord)) {
            QTimer::singleShot(700, &app, [&] {
                if (parser.isSet(backupAux) && !audioScenario)
                    studio.setAuxiliaryClip(true);
                studio.recordBackupTo(QUrl::fromLocalFile(parser.value(backupRecord)),
                                      parser.isSet(backupAux), secondaryProfile);
            });
            QTimer::singleShot(overlapping ? stopMs - 3000 : 4400, &app, [&] { studio.stopBackupRecording(); });
        }
        QTimer::singleShot(stopMs, &app, [&] {
            finalizing = true;
            studio.stopRecording();
            if (keepIso)
                studio.stopIso(2);
        });
        QTimer::singleShot((seconds + 12) * 1000, &app, [&] {
            qCritical() << "Output did not finalize.";
            app.exit(5);
        });
        return app.exec();
    }

    if (parser.optionNames().isEmpty() || parser.optionNames() == QStringList{QStringLiteral("project")}) {
        studio.enableProjectRecovery();
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &studio, &Studio::autosaveProject);
    }
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    qmlRegisterType<VideoMonitor>("LiveForge", 1, 0, "VideoMonitor");
    KeyboardBindings keyboard(studio);
    RemoteControl remote(studio);
    PtzControl cameraPtz(studio);
    AboutInfo aboutInfo;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("aboutInfo"), &aboutInfo);
#if defined(Q_OS_WIN)
    if (executableFolder.exists("qml"))
        engine.addImportPath(executableFolder.filePath("qml"));
#endif
    engine.rootContext()->setContextProperty(QStringLiteral("studio"), &studio);
    engine.rootContext()->setContextProperty(QStringLiteral("keyboardBindings"), &keyboard);
    engine.rootContext()->setContextProperty(QStringLiteral("remoteControl"), &remote);
    engine.rootContext()->setContextProperty(QStringLiteral("cameraPtz"), &cameraPtz);
    engine.rootContext()->setContextProperty(QStringLiteral("liveforgeVersion"), app.applicationVersion());
    if (splash) splash->stage(QStringLiteral("Opening the studio…"));
    engine.load(QUrl(QStringLiteral("qrc:/apps/desktop/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (parser.isSet(inputLifecycleTest)) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        return window && probeInputLifecycle(studio, *window, aboutInfo, QFileInfo(parser.value(inputLifecycleTest)).absoluteFilePath()) ? 0 : 33;
    }
    if (parser.isSet(showAbout)) {
        auto *action = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeAboutAction"));
        if (!action || !QMetaObject::invokeMethod(action, "triggered")) return 33;
    }
    if (splash) { splash->close(); splash.reset(); }
    if (parser.isSet(titleDataFeedTest))
        return probeTitleDataDialog(studio, *engine.rootObjects().constFirst()) ? 0 : 1;
    if (rundownCueEditorUi)
        return probeRundownCueEditor(studio, *engine.rootObjects().constFirst()) ? 0 : 11;
    if (rundownRehearsalUi) {
        if (parser.value(playlistProject).isEmpty())
            return 2;
        const auto project = QUrl::fromLocalFile(QFileInfo(parser.value(playlistProject)).absoluteFilePath());
        return probeRundownRehearsalUi(studio, *engine.rootObjects().constFirst(), project, parser.value(snapshot)) ? 0 : 11;
    }
    if (parser.isSet(startupProject)) {
        studio.openProject(QUrl::fromLocalFile(QFileInfo(parser.value(startupProject)).absoluteFilePath()));
        if ((parser.isSet(snapshot) || parser.isSet(multiviewSnapshot)) && !studio.hasProject()) {
            std::fprintf(stderr, "Could not open the project for the snapshot: %s\n", qPrintable(studio.notice()));
            return 8;
        }
    }
    if (parser.isSet(layerMatteTest)) {
        qInfo("Layer matte probe: opening the chroma fixture");
        studio.openProject(QUrl::fromLocalFile(QFileInfo(parser.value(layerMatteTest)).absoluteFilePath()));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        return window && studio.hasProject() && probeLayerMatte(studio, *window, parser.value(snapshot)) ? 0 : 17;
    }
    if (parser.isSet(catalogTest)) {
        auto *root = engine.rootObjects().constFirst();
        auto *search = root->findChild<QObject *>(QStringLiteral("liveforgeMediaSearch"));
        auto *list = root->findChild<QObject *>(QStringLiteral("liveforgeMediaList"));
        if (!search || !list || !root->setProperty("showLibrary", true)
            || !waitFor([&] { return list->property("count").toInt() == 1000; }, 4000))
            return 55;
        QElapsedTimer elapsed;
        elapsed.start();
        if (!search->setProperty("text", QStringLiteral("LAST CATALOG ENTRY"))
            || !waitFor([&] { return list->property("count").toInt() == 1; }, 2000))
            return 55;
        const auto searchMs = elapsed.elapsed();
        if (!search->setProperty("text", QString())
            || !waitFor([&] { return list->property("count").toInt() == 1000; }, 2000))
            return 55;
        qInfo() << "PASS media catalog search over 1,000 entries, filter ms" << searchMs;
        return 0;
    }
    if (parser.isSet(inputTilesTest)) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (!window || !probeInputTiles(studio, *window, QFileInfo(parser.value(inputTilesTest)).absoluteFilePath())) {
            std::fputs("The input tile, project, scene layout, Multiview or transition check failed.\n", stderr);
            return 33;
        }
        if (!parser.isSet(snapshot) && !parser.isSet(multiviewSnapshot))
            return 0;
    }
    if (parser.isSet(encoderPanelTest)) {
        auto *root = engine.rootObjects().constFirst();
        auto *panel = root->findChild<QObject *>(QStringLiteral("liveforgeProductionCheck"));
        auto *profile = root->findChild<QObject *>(QStringLiteral("liveforgePreflightProfile"));
        auto *count = root->findChild<QObject *>(QStringLiteral("liveforgePreflightEncoderCount"));
        auto *measure = root->findChild<QObject *>(QStringLiteral("liveforgeMeasureEncoders"));
        if (!panel || !profile || !count || !measure || !QMetaObject::invokeMethod(panel, "open")
            || !profile->setProperty("currentIndex", 1) || !count->setProperty("value", 2)
            || !measure->property("enabled").toBool() || !QMetaObject::invokeMethod(measure, "clicked")
            || !waitFor([&] { return !studio.encoderPreflight().value("pending").toBool(); }, 15000)) {
            qWarning("Encoder preflight panel could not start and finish the sample.");
            return 28;
        }
        const auto result = studio.encoderPreflight();
        const auto expectedFrames = requestedRate.toInt() * 2;
        if (!result.value("finished").toBool() || result.value("profile").toInt() != 1
            || result.value("frames").toList() != QVariantList{expectedFrames, expectedFrames}) {
            qWarning() << "Encoder preflight panel measured unexpected results:" << result;
            return 28;
        }
        qInfo("PASS production panel measured both selected encoders");
        if (!parser.isSet(snapshot)) {
            QTemporaryDir output;
            if (!output.isValid())
                return 28;
            const auto storage = studio.recordingStorage(QUrl::fromLocalFile(output.path()), 1, 1);
            if (storage.value("marginPercent").toInt() != 10 || storage.value("bytesPerSecond").toLongLong() != 361350
                || !QMetaObject::invokeMethod(measure, "clicked"))
                return 28;
            studio.recordTo(QUrl::fromLocalFile(output.filePath("program.mkv")));
            if (!waitFor([&] {
                    return studio.encoderPreflight().value("cancelled").toBool() && studio.recordState() == "Recording";
                }, 8000) || measure->property("enabled").toBool()) {
                qWarning() << "Encoder preflight did not yield to Program recording:" << studio.encoderPreflight();
                return 28;
            }
            studio.stopRecording();
            if (!waitFor([&] { return studio.recordState() == "Idle"; }, 8000))
                return 28;
            qInfo("PASS storage reserve and encoder preflight cancellation during recording startup");
            return 0;
        }
    }
    if (parser.isSet(showSceneLayouts)
        && !QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "openSceneLayouts", Q_ARG(int, 0)))
        return 33;
    if (parser.isSet(showLumaScope) || parser.isSet(showVideoScope)) {
        const QStringList modes{QStringLiteral("histogram"), QStringLiteral("waveform"), QStringLiteral("vectorscope")};
        const int index = parser.isSet(showVideoScope) ? modes.indexOf(parser.value(showVideoScope)) : 0;
        auto *scope = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeLumaScope"));
        if (index < 0 || !scope || !scope->setProperty("scopeIndex", index)
            || !scope->setProperty("sourceIndex", parser.isSet(scopeProgram) ? 1 : 0)
            || !QMetaObject::invokeMethod(scope, "open"))
            return 33;
    }
    if (parser.isSet(multiviewSnapshot)) {
        auto *view = engine.rootObjects().constFirst()->findChild<QQuickWindow *>(QStringLiteral("liveforgeMultiview"));
        if (!view)
            return 33;
        view->show();
        QTimer::singleShot(1000, &app, [&app, &parser, multiviewSnapshot, view] {
            app.exit(view->grabWindow().save(parser.value(multiviewSnapshot)) ? 0 : 33);
        });
    }
    if (parser.isSet(showOverlays)) {
        auto *root = engine.rootObjects().constFirst();
        auto *desk = root->findChild<QObject *>(QStringLiteral("liveforgeOverlayDesk"));
        auto *button = root->findChild<QObject *>(QStringLiteral("liveforgeGraphicsButton"));
        auto *menu = root->findChild<QObject *>(QStringLiteral("liveforgeGraphicsMenu"));
        QQuickItem *channelsAction = nullptr;
        studio.prepareTitle(0, 0, QStringLiteral("Alex Moreno"), QStringLiteral("Studio host"));
        studio.takeOverlayChannel(0);
        studio.prepareTitle(1, 1, QStringLiteral("2 : 1"), QStringLiteral("Second half"));
        studio.takeOverlayChannel(1);
        if (!desk || !button || !menu || !QMetaObject::invokeMethod(button, "clicked")
            || !QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, channelsAction), Q_ARG(int, 0))
            || !channelsAction || !QMetaObject::invokeMethod(menu, "close")
            || !QMetaObject::invokeMethod(channelsAction, "triggered") || !desk->property("visible").toBool())
            return 26;
        QTimer::singleShot(350, &app, [&studio] { studio.previewOverlay(0); });
    }
    if (parser.isSet(showTelestrator)) {
        auto *root = engine.rootObjects().constFirst();
        auto *action = root->findChild<QObject *>(QStringLiteral("liveforgeTelestratorAction"));
        auto *panel = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeTelestrator"));
        if (!action || !panel || !QMetaObject::invokeMethod(action, "triggered") || !panel->isVisible())
            return 26;
    }
    if (parser.isSet(showAudioMixer)) {
        for (const auto &file : parser.values(bankFile)) {
            if (studio.addMediaInput(QUrl::fromLocalFile(file)) < 0)
                return 24;
        }
        auto *mixer = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeAudioMixer"));
        if (!mixer || !QMetaObject::invokeMethod(mixer, "open"))
            return 24;
    }
    if (parser.isSet(showGuestReturns)) {
        auto *dialog = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeGuestReturns"));
        if (!dialog || !QMetaObject::invokeMethod(dialog, "open"))
            return 32;
    }
    if (parser.isSet(showSourceChange)) {
        auto *root = engine.rootObjects().constFirst();
        const int slot = studio.addMediaInput(QUrl::fromLocalFile(parser.value(showSourceChange)));
        auto *menu = root->findChild<QObject *>(QStringLiteral("liveforgeInputActions"));
        auto *dialog = root->findChild<QObject *>(QStringLiteral("liveforgeChangeSource"));
        QQuickItem *action = nullptr;
        studio.select(slot);
        auto *settings = inputSettingsButton(root, slot);
        if (slot < 0 || !settings || !menu || !dialog
            || !QMetaObject::invokeMethod(settings, "clicked")
            || !QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, action), Q_ARG(int, 0))
            || !action || !QMetaObject::invokeMethod(menu, "close")
            || !QMetaObject::invokeMethod(action, "triggered") || !dialog->property("visible").toBool())
            return 23;
    }
    if (parser.isSet(showInputMenu)) {
        auto *menu = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeAddInputMenu"));
        if (!menu || !QMetaObject::invokeMethod(menu, "open"))
            return 21;
    }
    if (parser.isSet(showInputActions)) {
        auto *root = engine.rootObjects().constFirst();
        auto *menu = root->findChild<QObject *>(QStringLiteral("liveforgeInputActions"));
        studio.editScene(0);
        auto *settings = inputSettingsButton(root, studio.preview());
        if (!settings || !menu || !QMetaObject::invokeMethod(settings, "clicked")
            || menu->property("count").toInt() != 11 || !menu->property("visible").toBool()) {
            return 21;
        }
    }
    if (parser.isSet(showLibrary)) {
        auto *root = engine.rootObjects().constFirst();
        root->setProperty("showLibrary", true);
        int slot = -1;
        for (const auto &path : parser.values(libraryImage))
            slot = studio.addMediaInput(QUrl::fromLocalFile(path), false);
        if (slot >= 0) {
            auto *button = root->findChild<QObject *>(QStringLiteral("liveforgeMediaPreview"));
            if (!QMetaObject::invokeMethod(root, "chooseMedia", Q_ARG(int, slot))
                || !button || !QMetaObject::invokeMethod(button, "clicked") || studio.preview() != slot) {
                return 19;
            }
        }
    }
    if (parser.isSet(showLayers)) {
        auto *root = engine.rootObjects().constFirst();
        auto *inspector = root->findChild<QObject *>(QStringLiteral("liveforgeSceneInspector"));
        auto *menu = root->findChild<QObject *>(QStringLiteral("liveforgeInputActions"));
        studio.editScene(1);
        auto *settings = inputSettingsButton(root, studio.preview());
        studio.configureLayer(0, 0, 35, 10, 10, 85, true);
        QQuickItem *editAction = nullptr;
        if (!inspector || !settings || !menu || !QMetaObject::invokeMethod(settings, "clicked")
            || !QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, editAction), Q_ARG(int, 0))
            || !editAction || editAction->property("text").toString() != "Edit scene…"
            || !QMetaObject::invokeMethod(menu, "close")
            || !QMetaObject::invokeMethod(editAction, "triggered") || !inspector->property("visible").toBool()
            || !inspector->setProperty("selectedLayer", 2)) {
            qWarning("The scene inspector could not be opened through Input settings.");
            return 17;
        }
        const auto onPreview = [](const auto &self, QQuickItem *item) -> bool {
            if (item->objectName() == QStringLiteral("liveforgePreviewLayer2"))
                return item->isVisible() && item->property("selected").toBool();
            const auto children = item->childItems();
            return std::any_of(children.begin(), children.end(), [&](auto *child) { return self(self, child); });
        };
        auto *window = qobject_cast<QQuickWindow *>(root);
        if (!window || !waitFor([&] { return onPreview(onPreview, window->contentItem()); }, 1000)) {
            qWarning("The selected layer did not appear on Preview.");
            return 17;
        }
        auto *actionBounds = findVisualItem(window->contentItem(), QStringLiteral("liveforgeActionSafeBounds"));
        auto *titleBounds = findVisualItem(window->contentItem(), QStringLiteral("liveforgeTitleSafeBounds"));
        if (!actionBounds || !titleBounds || !actionBounds->isVisible() || !titleBounds->isVisible()
            || actionBounds->width() <= titleBounds->width() || titleBounds->width() <= 0
            || !inspector->setProperty("showSafeAreas", false) || actionBounds->isVisible() || titleBounds->isVisible()
            || !inspector->setProperty("showSafeAreas", true) || !actionBounds->isVisible() || !titleBounds->isVisible()) {
            qWarning("The Preview action-safe and title-safe guides did not follow the editor toggle.");
            return 17;
        }
        auto *alignment = inspector->findChild<QObject *>(QStringLiteral("liveforgeHorizontalAlignment"));
        if (!alignment || !QMetaObject::invokeMethod(alignment, "activated", Q_ARG(int, 2))
            || studio.extraLayers().constFirst().toMap().value("x").toInt() != 50
            || studio.program() != 1) {
            qWarning("The inspector did not center the Preview layer.");
            return 17;
        }
        studio.configureLayer(0, 0, 35, 10, 10, 85, true);
    }
    if (parser.isSet(inputViewerGuidesTest)) {
        auto *viewer = engine.rootObjects().constFirst()->findChild<QQuickWindow *>(QStringLiteral("liveforgeInputCanvas"));
        if (!viewer || !QMetaObject::invokeMethod(viewer, "open"))
            return 28;
        auto *action = findVisualItem(viewer->contentItem(), QStringLiteral("liveforgeActionSafeBounds"));
        auto *title = findVisualItem(viewer->contentItem(), QStringLiteral("liveforgeTitleSafeBounds"));
        const int program = studio.program();
        const auto correctSize = [](const QQuickItem *guide, qreal ratio) {
            const auto *picture = guide->parentItem();
            return picture && picture->width() > 0 && picture->height() > 0
                && guide->width() == qRound(picture->width() * ratio)
                && guide->height() == qRound(picture->height() * ratio);
        };
        const bool passed = action && title && !action->isVisible() && !title->isVisible()
            && viewer->setProperty("showSafeAreas", true)
            && waitFor([&] { return action->isVisible() && title->isVisible()
                                  && correctSize(action, .90) && correctSize(title, .80); }, 1000)
            && viewer->setProperty("showSafeAreas", false)
            && !action->isVisible() && !title->isVisible() && studio.program() == program;
        std::fprintf(stderr, "Input viewer safe-area guides: %s\n", passed ? "PASS" : "FAIL");
        return passed ? 0 : 28;
    }
    if (parser.isSet(panelsTest)) {
        auto *root = engine.rootObjects().constFirst();
        for (const auto &path : parser.values(bankFile)) {
            const int slot = studio.addMediaInput(QUrl::fromLocalFile(path));
            if (slot < 0 || !QMetaObject::invokeMethod(root, "chooseMedia", Q_ARG(int, slot)))
                return 28;
            for (const auto &name : {"liveforgeInputFraming", "liveforgeBrowserInteraction"})
                if (auto *panel = root->findChild<QObject *>(QString::fromLatin1(name)))
                    panel->setProperty("slot", slot);
        }
        QList<QQuickWindow *> panels;
        const auto paths = parser.values(bankFile);
        if (paths.size() >= 2 && std::all_of(paths.cbegin(), paths.cend(), [](const QString &path) { return path.endsWith(".png"); })) {
            QList<QUrl> images;
            for (const auto &path : paths) images.append(QUrl::fromLocalFile(path));
            const int listSlot = studio.addSequenceInput("images", images);
            if (auto *panel = root->findChild<QObject *>(QStringLiteral("liveforgeInputList")))
                panel->setProperty("slot", listSlot);
        }
        for (const auto &name : {"liveforgeMediaLibrary", "liveforgeAudioMixer", "liveforgeAudioBusManager", "liveforgeBusDeviceOutputs", "liveforgePlaylist", "liveforgeOverlayDesk",
                                 "liveforgeInputFraming", "liveforgeBrowserInteraction", "liveforgeInputList", "liveforgeInputCanvas",
                                 "liveforgeStreamSettings", "liveforgeInternalRoutes", "liveforgeSrtOutputs", "liveforgeAudioProcessing"}) {
            auto *panel = root->findChild<QQuickWindow *>(QString::fromLatin1(name));
            if (!panel || panel->modality() != Qt::NonModal || !QMetaObject::invokeMethod(panel, "open"))
                return 28;
            if (panel->objectName() == "liveforgeInternalRoutes") {
                auto *picture = findVisualItem(panel->contentItem(), QStringLiteral("liveforgeInternalRoutePicture"));
                if (!picture || !studio.configureInternalRoute(1, "Rehearsal", "multiview", 7)
                    || !QMetaObject::invokeMethod(panel, "loadRoute", Q_ARG(int, 1))
                    || picture->property("currentValue").toString() != "multiview")
                    return 28;
            }
            if (panel->objectName() == "liveforgeAudioProcessing") {
                QMetaObject::invokeMethod(panel, "reload");
                QMetaObject::invokeMethod(panel, "change", Q_ARG(QVariant, QVariant("bypass")), Q_ARG(QVariant, QVariant(false)));
                QMetaObject::invokeMethod(panel, "change", Q_ARG(QVariant, QVariant("limiterEnabled")), Q_ARG(QVariant, QVariant(true)));
                auto *content = panel->property("panelContent").value<QObject *>();
                auto *apply = content ? content->findChild<QObject *>(QStringLiteral("liveforgeApplyProcessing")) : nullptr;
                if (!apply || !QMetaObject::invokeMethod(apply, "clicked")
                    || !studio.audioSettings().value("-100").toMap().value("processing").toMap().value("limiterEnabled").toBool()) return 28;
                panel->setHeight(1000);
            }
            panels.append(panel);
        }
        const QDir output(parser.value(panelsTest));
        if (!QDir{}.mkpath(output.absolutePath())) return 28;
        QTimer::singleShot(1200, &app, [&, panels, output] {
            bool passed = true;
            auto *listPanel = engine.rootObjects().constFirst()->findChild<QObject *>(QStringLiteral("liveforgeInputList"));
            if (listPanel && listPanel->property("slot").toInt() >= 0) {
                const int slot = listPanel->property("slot").toInt();
                auto *content = listPanel->property("panelContent").value<QObject *>();
                auto *seek = content ? content->findChild<QObject *>(QStringLiteral("liveforgeInputSeek%1").arg(slot)) : nullptr;
                passed = seek && seek->setProperty("pressed", true) && seek->setProperty("value", 2200.0)
                    && QMetaObject::invokeMethod(seek, "moved");
                waitFor([] { return false; }, 350);
                passed = passed && seek->property("value").toDouble() == 2200.0;
                if (seek) seek->setProperty("pressed", false);
                passed = passed && waitFor([&] { return studio.inputTransports().value(QString::number(slot)).toMap().value("positionMs").toLongLong() == 2200; }, 1000);
                std::fprintf(stderr, "Timeline drag survives live position updates: %s\n", passed ? "PASS" : "FAIL");
            }
            auto *list = engine.rootObjects().constFirst()->findChild<QQuickItem *>(QStringLiteral("liveforgeMediaList"));
            passed = list && list->height() >= 200 && passed;
            for (auto *panel : panels)
                passed = panel->isVisible() && panel->grabWindow().save(output.filePath(panel->objectName() + ".png")) && passed;
            if (auto *main = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                passed = main->grabWindow().save(output.filePath("main-input-controls.png")) && passed;
            std::fprintf(stderr, "Independent operator windows: %s\n", passed ? "PASS" : "FAIL");
            app.exit(passed ? 0 : 28);
        });
    }
    if (parser.isSet(snapshot)) {
        QTimer::singleShot(1000, &app, [&] {
            auto *root = engine.rootObjects().constFirst();
            auto *window = qobject_cast<QQuickWindow *>(root);
            if (parser.isSet(showTelestrator))
                window = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeTelestrator"));
            else if (parser.isSet(showAbout))
                window = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeAbout"));
            else if (parser.isSet(showVideoScope))
                window = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeLumaScope"));
            else if (parser.isSet(showGuestReturns))
                window = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeGuestReturns"));
            app.exit(window && window->grabWindow().save(parser.value(snapshot)) ? 0 : 8);
        });
    }
    if (parser.isSet(dualDisplaysTest)) {
        auto *root = engine.rootObjects().constFirst();
        auto *first = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeProgramDisplay"));
        auto *second = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeSecondaryDisplay"));
        if (!first || !second) return 49;
        const QDir out(parser.value(dualDisplaysTest)); QDir().mkpath(out.path());
        studio.select(0); studio.take(); studio.select(1);
        QImage live, cue; int frames = 0;
        const auto liveConnection = QObject::connect(&studio, &Studio::programDisplayFrame, &studio, [&](const QImage &frame) {live = frame; ++frames;});
        const auto cueConnection = QObject::connect(&studio, &Studio::previewDisplayFrame, &studio, [&](const QImage &frame) {cue = frame;});
        first->showFullScreen(); second->showFullScreen();
        bool ok = waitFor([&] { return live.size() == QSize(1920,1080) && cue.size() == QSize(1920,1080); }, 6000);
        if (ok) {
            const auto bright = live.pixelColor(300,300), dark = cue.pixelColor(300,300);
            ok = std::max({bright.red(),bright.green(),bright.blue()}) > 100 && std::max({dark.red(),dark.green(),dark.blue()}) < 20
                && first->visibility() == QWindow::FullScreen && second->visibility() == QWindow::FullScreen
                && first->grabWindow().save(out.filePath("output-1.png")) && second->grabWindow().save(out.filePath("output-2.png"));
        }
        second->close(); const int before = frames;
        ok = ok && waitFor([&] { return frames > before + 5; }, 3000) && studio.program() == 0;
        first->close(); QObject::disconnect(liveConnection); QObject::disconnect(cueConnection);
        qInfo("%s independent 1080p Program/Preview windows and close isolation (software display check)", ok ? "PASS" : "FAIL");
        return ok ? 0 : 49;
    }
    if (parser.isSet(displaySnapshot)) {
        auto *root = engine.rootObjects().constFirst();
        auto *display = root->findChild<QQuickWindow *>(QStringLiteral("liveforgeProgramDisplay"));
        studio.take();
        studio.select(1);
        if (!display || !QMetaObject::invokeMethod(root, "openProgramDisplay", Q_ARG(int, 0)))
            return 14;
        QTimer::singleShot(1250, &app, [&app, &parser, displaySnapshot, display] {
            app.exit(display->visibility() == QWindow::FullScreen
                && display->grabWindow().save(parser.value(displaySnapshot)) ? 0 : 15);
        });
    }
    return app.exec();
}

#include "main.moc"
