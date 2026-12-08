#include "studio.h"
#include "browser_renderer.h"

#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QRegularExpression>
#include <algorithm>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/video/video.h>

namespace {
constexpr int pictureWidth = 1920;
constexpr int pictureHeight = 1080;
constexpr int channelOrder = 110;
constexpr int builtInSourceCount = 5;
constexpr qint64 overlayDataLimit = 64 * 1024;
constexpr int overlayFeedRefreshMs = 2000;
constexpr int overlayFeedTimeoutMs = 3000;

QByteArray readDataFile(const QString &path)
{
    QFile file(path);
    if (!QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = file.read(overlayDataLimit + 1);
    return bytes.size() <= overlayDataLimit ? bytes : QByteArray{};
}

QStringList csvFields(const QString &line)
{
    QStringList values;
    QString value;
    bool quoted = false;
    bool closed = false;
    for (qsizetype index = 0; index < line.size(); ++index) {
        const auto character = line[index];
        if (character == '"') {
            if (quoted && index + 1 < line.size() && line[index + 1] == '"') {
                value += character;
                ++index;
            } else if (quoted) {
                quoted = false;
                closed = true;
            } else if (value.isEmpty() && !closed) {
                quoted = true;
            } else {
                return {};
            }
        } else if (character == ',' && !quoted) {
            values.append(value);
            value.clear();
            closed = false;
        } else if (!closed) {
            value += character;
        } else {
            return {};
        }
    }
    if (quoted)
        return {};
    values.append(value);
    return values;
}

QJsonValue jsonDataValue(const QJsonObject &document, const QString &field)
{
    if (!field.startsWith('/'))
        return document.value(field);
    QJsonValue value(document);
    for (auto token : field.mid(1).split('/')) {
        token.replace(QStringLiteral("~1"), QStringLiteral("/"));
        token.replace(QStringLiteral("~0"), QStringLiteral("~"));
        if (value.isObject()) {
            value = value.toObject().value(token);
        } else if (value.isArray()) {
            bool ok = false;
            const auto index = token.toInt(&ok);
            const auto array = value.toArray();
            if (!ok || index < 0 || index >= array.size() || QString::number(index) != token)
                return QJsonValue::Undefined;
            value = array.at(index);
        } else {
            return QJsonValue::Undefined;
        }
    }
    return value;
}

std::optional<QString> jsonTitleText(const QJsonObject &document, const QString &field, bool headline)
{
    if (field.isEmpty())
        return QString{};
    const auto value = jsonDataValue(document, field);
    if (value.isString())
        return value.toString();
    const bool legacyField = headline ? field == "headline" : field == "detail";
    if (legacyField && !headline && value.isUndefined())
        return QString{};
    if (!legacyField && (value.isDouble() || value.isBool()))
        return value.toVariant().toString();
    return {};
}

std::optional<std::pair<QString, QString>> titleData(bool csv, const QByteArray &bytes,
                                                      const QString &headlineField, const QString &detailField)
{
    if (bytes.isEmpty())
        return {};
    QString headline;
    QString detail;
    if (csv) {
        auto text = QString::fromUtf8(bytes);
        if (text.startsWith(QChar::ByteOrderMark))
            text.remove(0, 1);
        auto rows = text.split('\n', Qt::SkipEmptyParts);
        for (auto &row : rows) {
            if (row.endsWith('\r'))
                row.chop(1);
        }
        if (rows.size() != 2)
            return {};
        const auto columns = csvFields(rows[0]);
        const auto record = csvFields(rows[1]);
        if (columns.size() != record.size() || columns.count(headlineField) != 1
            || (!detailField.isEmpty() && columns.count(detailField) != 1))
            return {};
        headline = record[columns.indexOf(headlineField)];
        if (!detailField.isEmpty())
            detail = record[columns.indexOf(detailField)];
    } else {
        const auto record = QJsonDocument::fromJson(bytes).object();
        const auto first = jsonTitleText(record, headlineField, true);
        const auto second = jsonTitleText(record, detailField, false);
        if (!first || !second)
            return {};
        headline = *first;
        detail = *second;
    }
    headline = headline.simplified();
    detail = detail.simplified();
    if (headline.isEmpty() || headline.size() > 80 || detail.size() > 130)
        return {};
    return std::pair{headline, detail};
}

QRect overlayArea(bool title, int layout)
{
    if (title) {
        constexpr QRect areas[] = {{88, 844, 960, 146}, {1424, 76, 408, 122}, {88, 76, 468, 110}};
        return areas[layout];
    }
    constexpr QRect areas[] = {{0, 0, pictureWidth, pictureHeight}, {1312, 76, 520, 292}, {1312, 712, 520, 292}};
    return areas[layout];
}

QImage titlePicture(int layout, const QString &headline, const QString &detail, const QSize &size)
{
    QImage image(size, QImage::Format_ARGB32);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(14, 22, 23, 246));
    painter.drawRoundedRect(image.rect(), 16, 16);
    painter.setBrush(layout == 1 ? QColor("#f7c472") : QColor("#8fe3bd"));
    painter.drawRoundedRect(QRect(12, 14, 8, size.height() - 28), 4, 4);
    QFont font;
    font.setPixelSize(layout == 0 ? 58 : 43);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const bool compact = detail.isEmpty();
    const QRect primary(42, compact ? 0 : 8, size.width() - 68, compact ? size.height() : size.height() * 55 / 100);
    painter.setPen(QColor("#f6faf7"));
    painter.drawText(primary, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                     QFontMetrics(font).elidedText(headline, Qt::ElideRight, primary.width()));
    if (!compact) {
        font.setWeight(QFont::Normal);
        font.setPixelSize(layout == 0 ? 32 : 26);
        painter.setFont(font);
        const int top = primary.bottom() - 6;
        const QRect secondary(42, top, size.width() - 68, size.height() - top - 12);
        painter.setPen(QColor("#bfcec9"));
        painter.drawText(secondary, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                         QFontMetrics(font).elidedText(detail, Qt::ElideRight, secondary.width()));
    }
    return image;
}

QImage previewCanvas(const QImage &picture, const QRect &area)
{
    QImage canvas(640, 360, QImage::Format_ARGB32);
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(1.0 / 3, 1.0 / 3);
    painter.drawImage(area, picture);
    return canvas;
}
}

bool Studio::overlaySlot(int slot) const
{
    return slot >= 0 && slot < overlayCount;
}

QString Studio::overlayInputChannel(int slot) const
{
    if (sceneSourceAvailable(slot) && (!mediaInput(slot) || !mediaInput(slot)->audioOnly))
        return QStringLiteral("lf-canvas-%1").arg(slot);
    return {};
}

bool Studio::overlayInputReady(int slot) const
{
    if (slot == 0 || slot == 1 || sceneIndex(slot) >= 0) return sceneSourceAvailable(slot);
    if (slot == 2)
        return clip_ && (sourceState_ == tr("Clip playing") || sourceState_ == tr("Clip paused"));
    if (slot == 3 || slot == 4)
        return camera_[slot - 3].pipeline && !camera_[slot - 3].opening.isValid();
    const auto *input = mediaInput(slot);
    return input && input->bin && input->decoder && input->receivedPicture.load(std::memory_order_acquire);
}

bool Studio::overlayInputLive(int source, bool includePreparing) const
{
    return std::any_of(overlays_.begin(), overlays_.end(), [this, source, includePreparing](const OverlayChannel &channel) {
        return (channel.live && usesSource(channel.live->cue.source, source))
            || (includePreparing && channel.pending && usesSource(channel.pending->cue.source, source));
    });
}

bool Studio::overlayReferences(int source) const
{
    return std::any_of(overlays_.begin(), overlays_.end(), [source](const OverlayChannel &channel) {
        return channel.cue.source == source;
    });
}

QVariantList Studio::overlayChannels() const
{
    QVariantList list;
    for (int slot = 0; slot < int(overlays_.size()); ++slot) {
        const auto &channel = overlays_[slot];
        const auto &cue = channel.cue;
        list.append(QVariantMap{
            {"source", cue.source}, {"layout", cue.layout}, {"headline", cue.headline}, {"detail", cue.detail},
            {"ready", !cue.empty()}, {"live", bool(channel.live)}, {"pending", bool(channel.pending)},
            {"liveSource", channel.live ? channel.live->cue.source : -1},
            {"pendingSource", channel.pending ? channel.pending->cue.source : -1},
            {"edited", channel.live && cue != channel.live->cue},
            {"previewing", overlayPreviewSlot_ == slot},
            {"name", cue.source >= 0 ? inputName(cue.source) : cue.headline},
            {"dataFile", channel.data.path}, {"dataStatus", channel.data.status}, {"followData", channel.data.followOnAir},
            {"dataFileUrl", channel.data.path.isEmpty() ? QUrl{} : QUrl::fromLocalFile(channel.data.path)},
            {"dataUrl", channel.data.url.toString(QUrl::FullyEncoded)}, {"dataCsv", channel.data.csv},
            {"dataHeadlineField", channel.data.headlineField}, {"dataDetailField", channel.data.detailField},
            {"dataFetching", channel.data.fetching},
            {"liveName", !channel.live ? QString{} : channel.live->cue.source >= 0
                ? inputName(channel.live->cue.source) : channel.live->cue.headline},
        });
    }
    return list;
}

QString Studio::overlayPreferenceKey(int source) const
{
    if (const auto *input = mediaInput(source)) return input->audioOnly ? QString{} : input->id;
    const int scene = sceneIndex(source);
    if (scene >= 0) return scenes_[scene].id;
    return source >= 0 && source < builtInSourceCount ? QStringLiteral("builtin:%1").arg(source) : QString{};
}

QVariantMap Studio::inputOverlayChannels() const
{
    QVariantMap result;
    const auto add = [&](int source) {
        const auto key = overlayPreferenceKey(source);
        if (!key.isEmpty()) result[QString::number(source)] = overlayPreferences_.value(key, 0);
    };
    for (int source = 0; source < builtInSourceCount; ++source) add(source);
    for (int source : sceneSlots) add(source);
    for (const auto &input : mediaInputs_) add(input->slot);
    return result;
}

bool Studio::assignInputOverlay(int source, int channel)
{
    const auto key = overlayPreferenceKey(source);
    if (key.isEmpty() || !overlaySlot(channel)) return false;
    overlayPreferences_[key] = channel;
    emit overlayChannelsChanged();
    return true;
}

void Studio::cueInputOverlay(int source, int slot)
{
    if (!overlaySlot(slot))
        return;
    const auto &cue = overlays_[slot].cue;
    if (cue.source == source && overlayPreviewSlot_ == slot) {
        clearOverlayPreview();
        return;
    }
    if (cue.source != source && !prepareOverlayInput(slot, source, 0))
        return;
    assignInputOverlay(source, slot);
    previewOverlay(slot);
}

void Studio::toggleOverlayChannel(int slot)
{
    if (!overlaySlot(slot))
        return;
    auto &channel = overlays_[slot];
    if (channel.pending) {
        closeOverlayFeed(channel.pending);
        updateSceneActivity();
        emit overlayChannelsChanged();
    } else if (channel.live && channel.cue == channel.live->cue) {
        hideOverlayChannel(slot);
    } else {
        takeOverlayChannel(slot);
    }
}

bool Studio::toggleInputOverlay(int source, int slot)
{
    if (slot < 0) slot = overlayPreferences_.value(overlayPreferenceKey(source), 0).toInt();
    if (!overlaySlot(slot) || overlayInputChannel(source).isEmpty()) return false;
    auto &channel = overlays_[slot];
    if ((channel.pending && channel.pending->cue.source == source)
        || (!channel.pending && channel.live && channel.live->cue.source == source)) {
        hideOverlayChannel(slot);
        return true;
    }
    if (!overlayInputReady(source)) { report(tr("The overlay input is not ready.")); return false; }
    const auto previous = channel.cue;
    channel.cue = {source, 0, {}, {}};
    if (!stageOverlayChannel(slot)) { channel.cue = previous; return false; }
    clearOverlayData(slot);
    assignInputOverlay(source, slot);
    report({});
    return true;
}

bool Studio::prepareTitle(int slot, int layout, const QString &headline, const QString &detail)
{
    const auto first = headline.simplified();
    const auto second = detail.simplified();
    if (!overlaySlot(slot) || layout < 0 || layout > 2 || first.isEmpty() || first.size() > 80 || second.size() > 130) {
        report(tr("Enter a title of up to 80 characters and a second line of up to 130."));
        return false;
    }
    overlays_[slot].cue = {-1, layout, first, second};
    clearOverlayData(slot);
    emit overlayChannelsChanged();
    return true;
}

bool Studio::queuePublicComment(const QJsonObject &comment)
{
    const auto provider = comment.value("provider").toString().simplified();
    const auto id = comment.value("id").toString().trimmed();
    const auto author = comment.value("author").toString().simplified();
    const auto text = comment.value("text").toString().simplified();
    const auto hasControl = [](const QString &value) {
        return std::any_of(value.cbegin(), value.cend(), [](QChar c) {
            const auto type = c.category();
            return type == QChar::Other_Control || (c.unicode() >= 0x202a && c.unicode() <= 0x202e)
                || (c.unicode() >= 0x2066 && c.unicode() <= 0x2069);
        });
    };
    if (provider.isEmpty() || provider.size() > 40 || hasControl(provider) || id.isEmpty() || id.size() > 128
        || hasControl(id) || author.isEmpty() || author.size() > 80 || hasControl(author)
        || text.isEmpty() || text.size() > 130 || hasControl(text))
        return false;
    const auto key = provider + QLatin1Char('\n') + id;
    if (recentPublicCommentKeys_.contains(key) || std::any_of(publicComments_.cbegin(), publicComments_.cend(),
        [&](const auto &entry) { return entry.toMap().value("key").toString() == key; }))
        return true;
    if (publicComments_.size() >= 64)
        return false;
    recentPublicCommentKeys_.append(key);
    if (recentPublicCommentKeys_.size() > 256)
        recentPublicCommentKeys_.removeFirst();
    publicComments_.append(QVariantMap{{"key", key}, {"provider", provider}, {"author", author}, {"text", text}});
    emit publicCommentsChanged();
    return true;
}

bool Studio::approvePublicComment(const QString &key, int overlay)
{
    for (const auto &entry : std::as_const(publicComments_)) {
        const auto comment = entry.toMap();
        if (comment.value("key").toString() != key)
            continue;
        if (!prepareTitle(overlay, 0, comment.value("author").toString(), comment.value("text").toString()))
            return false;
        removePublicComment(key);
        return true;
    }
    return false;
}

void Studio::removePublicComment(const QString &key)
{
    const auto comment = std::find_if(publicComments_.cbegin(), publicComments_.cend(), [&](const auto &entry) {
        return entry.toMap().value("key").toString() == key;
    });
    if (comment == publicComments_.cend())
        return;
    publicComments_.removeAt(comment - publicComments_.cbegin());
    emit publicCommentsChanged();
}

bool Studio::prepareOverlayInput(int slot, int source, int layout)
{
    if (!overlaySlot(slot) || layout < 0 || layout > 2 || overlayInputChannel(source).isEmpty()) {
        report(tr("Choose a video, camera or loaded library input for the overlay."));
        return false;
    }
    overlays_[slot].cue = {source, layout, {}, {}};
    clearOverlayData(slot);
    emit overlayChannelsChanged();
    return true;
}

bool Studio::validOverlayDataFields(const QString &headline, const QString &detail, bool csv)
{
    static const QRegularExpression badPointerEscape(QStringLiteral("~(?![01])"));
    const auto valid = [&](const QString &field) {
        return field.size() <= 128 && (!field.contains(QChar::Null))
            && (csv || !field.startsWith('/') || !badPointerEscape.match(field).hasMatch());
    };
    return !headline.trimmed().isEmpty() && valid(headline) && valid(detail);
}

bool Studio::validWebDataFields(const QJsonObject &fields, bool csv)
{
    if (fields.size() > 32)
        return false;
    for (auto field = fields.constBegin(); field != fields.constEnd(); ++field) {
        if (field.key().trimmed().isEmpty() || field.key().size() > 128 || field.key().contains(QChar::Null)
            || !validOverlayDataFields(field.value().toString(), {}, csv))
            return false;
    }
    return true;
}

bool Studio::linkOverlayData(int slot, int layout, const QUrl &file, const QString &headlineField, const QString &detailField)
{
    const auto path = file.toLocalFile();
    const bool csv = path.endsWith(".csv", Qt::CaseInsensitive);
    if (!overlaySlot(slot) || layout < 0 || layout > 2 || path.isEmpty()
        || (!csv && !path.endsWith(".json", Qt::CaseInsensitive))
        || !validOverlayDataFields(headlineField, detailField, csv))
        return false;
    const auto bytes = readDataFile(path);
    const auto data = titleData(csv, bytes, headlineField, detailField);
    if (!data) {
        report(tr("Choose a readable JSON or CSV file that contains the selected title fields."));
        return false;
    }
    clearOverlayData(slot);
    auto &channel = overlays_[slot];
    channel.data.path = path;
    channel.data.headlineField = headlineField;
    channel.data.detailField = detailField;
    channel.data.status = tr("Data ready");
    channel.data.snapshot = bytes;
    channel.data.csv = csv;
    channel.cue = {-1, layout, data->first, data->second};
    emit overlayChannelsChanged();
    return true;
}

QUrl Studio::overlayDataAddress(const QString &address)
{
    if (address.size() > 2048)
        return {};
    const QUrl url(address.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty()
        || url.authority().contains('@') || url.hasFragment())
        return {};
    return url;
}

bool Studio::linkOverlayDataFeed(int slot, int layout, const QString &address, bool csv,
                                 const QString &headlineField, const QString &detailField)
{
    const auto url = overlayDataAddress(address);
    if (!overlaySlot(slot) || layout < 0 || layout > 2 || url.isEmpty() || !validOverlayDataFields(headlineField, detailField, csv))
        return false;
    clearOverlayData(slot);
    auto &channel = overlays_[slot];
    channel.cue.source = -1;
    channel.cue.layout = layout;
    channel.data.url = url;
    channel.data.headlineField = headlineField;
    channel.data.detailField = detailField;
    channel.data.csv = csv;
    startOverlayDataFeed(slot);
    return true;
}

void Studio::startOverlayDataFeed(int slot)
{
    if (!overlaySlot(slot) || overlays_[slot].data.url.isEmpty() || overlays_[slot].data.fetching)
        return;
    auto &data = overlays_[slot].data;
    data.fetching = true;
    data.status = tr("Waiting for title data");
    requestOverlayData(slot);
    emit overlayChannelsChanged();
}

void Studio::clearOverlayData(int slot)
{
    auto &data = overlays_[slot].data;
    auto *reply = data.reply;
    data = {};
    if (reply)
        reply->abort();
}

void Studio::unlinkOverlayData(int slot)
{
    if (!overlaySlot(slot))
        return;
    clearOverlayData(slot);
    emit overlayChannelsChanged();
}

void Studio::followOverlayDataOnAir(int slot, bool follow)
{
    if (!overlaySlot(slot) || !overlays_[slot].data.linked())
        return;
    overlays_[slot].data.followOnAir = follow;
    emit overlayChannelsChanged();
}

void Studio::requestOverlayData(int slot)
{
    auto &data = overlays_[slot].data;
    auto *reply = requestGraphicsData(data.url, data.csv);
    data.reply = reply;
    data.lastRequest.start();
    connect(reply, &QNetworkReply::finished, this, [this, reply, slot] {
        reply->deleteLater();
        auto &current = overlays_[slot].data;
        if (current.reply != reply)
            return;
        current.reply = nullptr;
        updateOverlayData(slot, readGraphicsDataReply(reply));
    });
}

QNetworkReply *Studio::requestGraphicsData(const QUrl &url, bool csv)
{
    if (!overlayDataNetwork_)
        overlayDataNetwork_ = new QNetworkAccessManager(this);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept", csv ? "text/csv" : "application/json");
    auto *reply = overlayDataNetwork_->get(request);
    reply->setReadBufferSize(overlayDataLimit + 1);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > overlayDataLimit)
            reply->abort();
    });
    QTimer::singleShot(overlayFeedTimeoutMs, reply, [reply] {
        if (!reply->isFinished())
            reply->abort();
    });
    return reply;
}

QByteArray Studio::readGraphicsDataReply(QNetworkReply *reply)
{
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return status == 200 && reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= overlayDataLimit
        ? reply->readAll() : QByteArray{};
}

void Studio::updateWebInputData(MediaInput &input, const QByteArray &bytes)
{
    auto &feed = input.webDataFeed;
    auto document = QJsonDocument::fromJson(bytes);
    if (feed.csv) {
        document = {};
        auto text = QString::fromUtf8(bytes);
        if (text.startsWith(QChar::ByteOrderMark))
            text.remove(0, 1);
        auto rows = text.split('\n', Qt::SkipEmptyParts);
        for (auto &row : rows) {
            if (row.endsWith('\r'))
                row.chop(1);
        }
        if (rows.size() == 2) {
            const auto columns = csvFields(rows[0]);
            const auto record = csvFields(rows[1]);
            QJsonObject values;
            if (columns.size() == record.size()) {
                for (qsizetype index = 0; index < columns.size(); ++index) {
                    if (columns[index].isEmpty() || values.contains(columns[index]))
                        break;
                    values.insert(columns[index], record[index]);
                }
            }
            if (!values.isEmpty() && values.size() == columns.size())
                document = QJsonDocument(values);
        }
    }
    if (document.isObject() && !feed.fields.isEmpty()) {
        const auto source = document.object();
        QJsonObject mapped;
        for (auto field = feed.fields.constBegin(); field != feed.fields.constEnd(); ++field) {
            const auto name = field.value().toString();
            const auto value = feed.csv ? source.value(name) : jsonDataValue(source, name);
            if (value.isUndefined())
                break;
            mapped.insert(field.key(), value);
        }
        document = mapped.size() == feed.fields.size() ? QJsonDocument(mapped) : QJsonDocument{};
    }
    const auto snapshot = document.isObject() ? document.toJson(QJsonDocument::Compact) : QByteArray{};
    const bool valid = !snapshot.isEmpty() && snapshot.size() <= BrowserRenderer::graphicsDataLimit;
    const auto status = valid ? tr("Data ready") : tr("Data unavailable or invalid");
    if (valid && snapshot != input.webData) {
        input.webData = snapshot;
        if (input.browser)
            input.browser->updateGraphicsData(snapshot);
    }
    if (feed.status != status) {
        feed.status = status;
        emit mediaInputsChanged();
    }
}

void Studio::pollWebInputData()
{
    for (const auto &entry : mediaInputs_) {
        auto &input = *entry;
        auto &feed = input.webDataFeed;
        if (!feed.active || !input.loaded || input.replacement || feed.reply
            || (feed.lastRequest.isValid() && !feed.lastRequest.hasExpired(overlayFeedRefreshMs)))
            continue;
        feed.lastRequest.start();
        if (feed.url.isLocalFile()) {
            updateWebInputData(input, readDataFile(feed.url.toLocalFile()));
            continue;
        }
        auto *reply = requestGraphicsData(feed.url, feed.csv);
        feed.reply = reply;
        connect(reply, &QNetworkReply::finished, this, [this, reply, slot = input.slot] {
            reply->deleteLater();
            auto *current = mediaInput(slot);
            if (!current || current->webDataFeed.reply != reply)
                return;
            current->webDataFeed.reply = nullptr;
            if (!current->replacement)
                updateWebInputData(*current, readGraphicsDataReply(reply));
        });
    }
}

void Studio::updateOverlayData(int slot, const QByteArray &bytes)
{
    auto &channel = overlays_[slot];
    auto &data = channel.data;
    if (data.snapshot && bytes == *data.snapshot)
        return;
    data.snapshot = bytes;
    const auto title = titleData(data.csv, bytes, data.headlineField, data.detailField);
    const auto status = title ? tr("Data ready") : tr("Data unavailable or invalid");
    if (!title || (channel.cue.headline == title->first && channel.cue.detail == title->second)) {
        if (data.status != status) {
            data.status = status;
            emit overlayChannelsChanged();
        }
        return;
    }
    data.status = status;
    channel.cue.headline = title->first;
    channel.cue.detail = title->second;
    const bool previewing = overlayPreviewSlot_ == slot;
    if (channel.live && data.followOnAir && !stageOverlayChannel(slot))
        data.status = tr("Data prepared. Could not update the live title.");
    if (previewing)
        previewOverlay(slot);
    emit overlayChannelsChanged();
}

void Studio::pollOverlayData()
{
    if (overlayDataPoll_.isValid() && !overlayDataPoll_.hasExpired(750))
        return;
    overlayDataPoll_.start();
    pollWebInputData();
    for (int slot = 0; slot < overlayCount; ++slot) {
        const auto &data = overlays_[slot].data;
        if (!data.path.isEmpty())
            updateOverlayData(slot, readDataFile(data.path));
        else if (data.fetching && !data.reply && data.lastRequest.hasExpired(overlayFeedRefreshMs))
            requestOverlayData(slot);
    }
}

std::unique_ptr<Studio::OverlayFeed> Studio::openOverlayFeed(int slot, const OverlayCue &cue, bool preview)
{
    const bool title = cue.source < 0;
    if (!pipeline_ || cue.empty() || (!title && !overlayInputReady(cue.source)))
        return {};
    if (!title && !ensureInputTap(cue.source)) return {};
    const auto area = overlayArea(title, cue.layout);
    const auto caps = LiveForgeMedia::alphaVideoCaps(videoRate_, preview ? area.width() / 3 : area.width(),
                                                    preview ? area.height() / 3 : area.height())
        + QStringLiteral(",interlace-mode=progressive");
    const auto input = title
        ? QStringLiteral("appsrc name=title is-live=true format=time max-buffers=1 leaky-type=downstream "
                         "! imagefreeze is-live=true ")
        : QStringLiteral("intervideosrc channel=%1 timeout=18446744073709551615 "
                         "! videoconvert ! videoscale add-borders=true ").arg(overlayInputChannel(cue.source));
    const auto output = preview
        ? QStringLiteral("! appsink name=overlay_preview sync=false async=false max-buffers=1 drop=true")
        : QStringLiteral("! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 leaky=downstream");

    GError *error = nullptr;
    auto *bin = gst_parse_bin_from_description((input + "! " + caps + output).toUtf8().constData(), !preview, &error);
    if (error || !bin) {
        g_clear_error(&error);
        if (bin)
            gst_object_unref(bin);
        return {};
    }
    if (!gst_bin_add(GST_BIN(pipeline_), bin)) {
        gst_object_unref(bin);
        return {};
    }
    auto feed = std::make_unique<OverlayFeed>();
    feed->cue = cue;
    feed->bin = bin;
    if (preview) {
        feed->previewSink = gst_bin_get_by_name(GST_BIN(bin), "overlay_preview");
    } else {
        auto *mix = gst_bin_get_by_name(GST_BIN(pipeline_), "mix");
        feed->pad = gst_element_request_pad_simple(mix, "sink_%u");
        gst_object_unref(mix);
        auto *outputPad = gst_element_get_static_pad(bin, "src");
        const bool linked = feed->pad && gst_pad_link(outputPad, feed->pad) == GST_PAD_LINK_OK;
        if (linked) {
            g_object_set(feed->pad, "alpha", 0.0, "zorder", guint(channelOrder + slot),
                         "xpos", area.x(), "ypos", area.y(), nullptr);
            gst_pad_add_probe(outputPad, GST_PAD_PROBE_TYPE_BUFFER, +[](GstPad *, GstPadProbeInfo *, gpointer data) {
                static_cast<std::atomic_bool *>(data)->store(true, std::memory_order_release);
                return GST_PAD_PROBE_REMOVE;
            }, &feed->picture, nullptr);
        }
        gst_object_unref(outputPad);
        if (!linked) {
            closeOverlayFeed(feed);
            return {};
        }
    }
    if (title) {
        auto *source = GST_APP_SRC(gst_bin_get_by_name(GST_BIN(bin), "title"));
        const auto picture = titlePicture(cue.layout, cue.headline, cue.detail, area.size());
        auto *buffer = picture.isNull() ? nullptr : gst_buffer_new_allocate(nullptr, picture.sizeInBytes(), nullptr);
        if (!buffer) {
            gst_object_unref(source);
            closeOverlayFeed(feed);
            return {};
        }
        gst_buffer_fill(buffer, 0, picture.constBits(), picture.sizeInBytes());
        GST_BUFFER_PTS(buffer) = 0;
        GST_BUFFER_DURATION(buffer) = GST_SECOND / videoRate_;
        auto *rawCaps = gst_caps_from_string(caps.toLatin1().constData());
        gst_app_src_set_caps(source, rawCaps);
        gst_caps_unref(rawCaps);
        gst_app_src_push_buffer(source, buffer);
        gst_app_src_end_of_stream(source);
        gst_object_unref(source);
    }
    if (!gst_element_sync_state_with_parent(bin)) {
        closeOverlayFeed(feed);
        return {};
    }
    feed->opening.start();
    return feed;
}

void Studio::closeOverlayFeed(std::unique_ptr<OverlayFeed> &feed)
{
    if (!feed)
        return;
    if (feed->pad)
        g_object_set(feed->pad, "alpha", 0.0, nullptr);
    gst_element_set_state(feed->bin, GST_STATE_NULL);
    if (feed->pad) {
        auto *mix = gst_pad_get_parent_element(feed->pad);
        auto *peer = gst_pad_get_peer(feed->pad);
        if (peer) {
            gst_pad_unlink(peer, feed->pad);
            gst_object_unref(peer);
        }
        gst_element_release_request_pad(mix, feed->pad);
        gst_object_unref(mix);
        gst_object_unref(feed->pad);
    }
    if (feed->previewSink)
        gst_object_unref(feed->previewSink);
    gst_bin_remove(GST_BIN(pipeline_), feed->bin);
    feed.reset();
}

bool Studio::stageOverlayChannel(int slot)
{
    if (!overlaySlot(slot))
        return false;
    auto &channel = overlays_[slot];
    auto pending = openOverlayFeed(slot, channel.cue, false);
    if (!pending)
        return false;
    closeOverlayFeed(channel.pending);
    channel.pending = std::move(pending);
    updateSceneActivity();
    if (overlayPreviewSlot_ == slot)
        clearOverlayPreview();
    return true;
}

void Studio::takeOverlayChannel(int slot)
{
    if (!overlaySlot(slot))
        return;
    if (!stageOverlayChannel(slot)) {
        report(tr("Prepare an available source or title before taking this overlay."));
        return;
    }
    report({});
    emit overlayChannelsChanged();
}

void Studio::hideOverlayChannel(int slot)
{
    if (!overlaySlot(slot))
        return;
    closeOverlayFeed(overlays_[slot].pending);
    closeOverlayFeed(overlays_[slot].live);
    updateMix(mixAmount_);
    emit overlayChannelsChanged();
}

void Studio::clearOverlayChannel(int slot)
{
    if (!overlaySlot(slot) || overlays_[slot].live || overlays_[slot].pending)
        return;
    if (overlayPreviewSlot_ == slot)
        clearOverlayPreview();
    overlays_[slot].cue = {};
    clearOverlayData(slot);
    emit overlayChannelsChanged();
}

void Studio::clearOverlayPreview()
{
    const bool wasPreviewing = overlayPreviewSlot_ >= 0;
    closeOverlayFeed(overlayPreview_);
    overlayPreviewSlot_ = -1;
    emit channelOverlayPreview({});
    if (wasPreviewing)
        emit overlayChannelsChanged();
}

void Studio::previewOverlay(int slot)
{
    clearOverlayPreview();
    if (!overlaySlot(slot))
        return;
    const auto &cue = overlays_[slot].cue;
    if (cue.empty())
        return;
    if (cue.source < 0) {
        const auto area = overlayArea(true, cue.layout);
        emit channelOverlayPreview(previewCanvas(titlePicture(cue.layout, cue.headline, cue.detail, area.size()), area));
    } else {
        overlayPreview_ = openOverlayFeed(slot, cue, true);
        if (!overlayPreview_) {
            report(tr("The overlay source is unavailable."));
            return;
        }
    }
    overlayPreviewSlot_ = slot;
    emit overlayChannelsChanged();
}

void Studio::pollOverlayChannels()
{
    bool changed = false;
    for (auto &channel : overlays_) {
        if (channel.live && channel.live->cue.source >= 0 && !overlayInputReady(channel.live->cue.source)) {
            closeOverlayFeed(channel.live);
            changed = true;
        }
        if (!channel.pending)
            continue;
        if ((channel.pending->cue.source >= 0 && !overlayInputReady(channel.pending->cue.source))
            || channel.pending->opening.hasExpired(2300)) {
            closeOverlayFeed(channel.pending);
            report(tr("The overlay source did not return a picture."));
            changed = true;
        } else if (channel.pending->picture.load(std::memory_order_acquire)) {
            g_object_set(channel.pending->pad, "alpha", 1.0, nullptr);
            closeOverlayFeed(channel.live);
            channel.live = std::move(channel.pending);
            changed = true;
        }
    }
    if (changed) {
        updateMix(mixAmount_);
        emit overlayChannelsChanged();
    }
    if (!overlayPreview_)
        return;
    if (!overlayInputReady(overlayPreview_->cue.source)
        || (overlayPreview_->opening.isValid() && overlayPreview_->opening.hasExpired(2300))) {
        clearOverlayPreview();
        return;
    }
    auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(overlayPreview_->previewSink), 0);
    if (!sample)
        return;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (gst_video_info_from_caps(&info, gst_sample_get_caps(sample))
        && gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ)) {
        const QImage image(static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)),
                           GST_VIDEO_FRAME_WIDTH(&frame), GST_VIDEO_FRAME_HEIGHT(&frame),
                           GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0), QImage::Format_ARGB32);
        overlayPreview_->opening.invalidate();
        emit channelOverlayPreview(previewCanvas(image, overlayArea(false, overlayPreview_->cue.layout)));
        gst_video_frame_unmap(&frame);
    }
    gst_sample_unref(sample);
}

bool Studio::handleOverlayError(GstMessage *message)
{
    auto *source = GST_MESSAGE_SRC(message);
    const auto belongs = [source](const auto &feed) {
        return feed && (source == GST_OBJECT(feed->bin) || gst_object_has_as_ancestor(source, GST_OBJECT(feed->bin)));
    };
    if (belongs(overlayPreview_)) {
        clearOverlayPreview();
        report(tr("The overlay preview could not continue."));
        return true;
    }
    for (auto &channel : overlays_) {
        for (auto *feed : {&channel.pending, &channel.live}) {
            if (belongs(*feed)) {
                closeOverlayFeed(*feed);
                updateMix(mixAmount_);
                emit overlayChannelsChanged();
                report(tr("An overlay source could not continue."));
                return true;
            }
        }
    }
    return false;
}

void Studio::resetOverlayChannels(const OverlayCues &cues)
{
    clearOverlayPreview();
    for (int slot = 0; slot < overlayCount; ++slot) {
        auto &channel = overlays_[slot];
        closeOverlayFeed(channel.pending);
        closeOverlayFeed(channel.live);
        channel.cue = cues[slot];
        clearOverlayData(slot);
    }
    emit overlayChannelsChanged();
}

QJsonValue Studio::saveOverlayChannels() const
{
    QJsonArray records;
    for (const auto &channel : overlays_) {
        const auto &cue = channel.cue;
        QJsonObject record{{"source", cue.source}, {"layout", cue.layout},
                           {"headline", cue.headline}, {"detail", cue.detail}};
        if (const auto *input = mediaInput(cue.source))
            record.insert("inputId", input->id);
        records.append(record);
    }
    return records;
}

bool Studio::readOverlayChannels(const QJsonValue &value, OverlayCues &cues,
                                const std::vector<std::unique_ptr<MediaInput>> &inputs)
{
    if (value.isUndefined())
        return true;
    const auto records = value.toArray();
    if (!value.isArray() || records.size() > overlayCount)
        return false;
    for (int slot = 0; slot < records.size(); ++slot) {
        const auto record = records[slot].toObject();
        auto &cue = cues[slot];
        cue = {record.value("source").toInt(-2), record.value("layout").toInt(-1),
               record.value("headline").toString(), record.value("detail").toString()};
        if (cue.layout < 0 || cue.layout > 2 || cue.headline.size() > 80 || cue.detail.size() > 130
            || !record.value("headline").isString() || !record.value("detail").isString())
            return false;
        const auto id = record.value("inputId");
        if (id.isUndefined()) {
            if (cue.source != -1 && !(cue.source >= 0 && cue.source < builtInSourceCount) && sceneIndex(cue.source) < 0)
                return false;
        } else {
            const auto found = std::find_if(inputs.begin(), inputs.end(), [&id](const auto &input) {
                return input->id == id.toString();
            });
            if (found == inputs.end())
                return false;
            cue.source = (*found)->slot;
        }
    }
    return true;
}
