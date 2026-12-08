#include "rundown.h"
#include <QStringList>

#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QTimeZone>
#include <QUuid>
#include <algorithm>

namespace Rundown {

QJsonObject toJson(const Cue &cue)
{
    switch (cue.type) {
    case CueType::Take:
        return {{"type", "take"}, {"target", cue.target}, {"durationMs", cue.durationMs}, {"style", cue.style}};
    case CueType::Overlay: return {{"type", "overlay"}, {"channel", cue.channel}, {"live", cue.enabled}};
    case CueType::Audio: return {{"type", "audio"}, {"target", cue.target}, {"gain", cue.gain}, {"muted", cue.enabled}};
    case CueType::Wait: return {{"type", "wait"}, {"durationMs", cue.durationMs}};
    }
    return {};
}

std::optional<Cue> cueFromJson(const QJsonObject &value)
{
    Cue cue;
    const auto type = value.value("type").toString();
    const int durationMs = value.value("durationMs").toInt(-1);
    const auto target = value.value("target").toString();
    const bool validTarget = !target.isEmpty() && target.size() <= 512 && !target.contains(QChar::Null);
    if (type == "take" && validTarget && (durationMs == 0 || (durationMs >= 100 && durationMs <= 3000))) {
        const auto style = value.value("style").toString(QStringLiteral("fade"));
        if (durationMs && !QStringList{"fade", "merge", "stinger", "slide", "wipe", "zoom", "fly"}.contains(style))
            return std::nullopt;
        cue.type = CueType::Take;
        cue.target = target;
        cue.style = durationMs ? style : QStringLiteral("fade");
        cue.durationMs = durationMs;
    } else if (type == "overlay") {
        cue.type = CueType::Overlay;
        cue.channel = value.value("channel").toInt(-1);
        const auto live = value.value("live");
        if (cue.channel < 0 || cue.channel >= 8 || !live.isBool())
            return std::nullopt;
        cue.enabled = live.toBool();
    } else if (type == "audio" && validTarget) {
        cue.type = CueType::Audio;
        cue.target = target;
        cue.gain = value.value("gain").toDouble(-1);
        const auto muted = value.value("muted");
        if (!(cue.gain >= 0.0 && cue.gain <= 1.0) || !muted.isBool())
            return std::nullopt;
        cue.enabled = muted.toBool();
    } else if (type == "wait" && durationMs >= 100 && durationMs <= 3600000) {
        cue.type = CueType::Wait;
        cue.durationMs = durationMs;
    } else {
        return std::nullopt;
    }
    return cue;
}

namespace {
constexpr int fileLimit = 1024 * 1024;
constexpr int decisionLimit = 4096;
constexpr auto dateFormat = "yyyy-MM-dd HH:mm:ss";

bool validId(const QString &id)
{
    return id.size() == 36 && !QUuid(id).isNull();
}

std::optional<Decision> parseDecision(const QString &text)
{
    if (text == QStringLiteral("started"))
        return Decision::Started;
    if (text == QStringLiteral("missed"))
        return Decision::Missed;
    if (text == QStringLiteral("superseded"))
        return Decision::Superseded;
    return std::nullopt;
}
}

CivilTime resolve(const QString &local, const QByteArray &zone, int occurrence)
{
    const auto date = QDate::fromString(local.left(10), QStringLiteral("yyyy-MM-dd"));
    const auto time = QTime::fromString(local.mid(11), QStringLiteral("HH:mm:ss"));
    const QDateTime wall(date, time, Qt::UTC);
    const QTimeZone timeZone(zone);
    if (!wall.isValid() || wall.toString(QLatin1String(dateFormat)) != local || date.year() < 1970
        || !timeZone.isValid() || occurrence < 0 || occurrence > 2)
        return {};

    const auto before = wall.addDays(-2);
    const auto after = wall.addDays(2);
    QSet<int> offsets{timeZone.offsetFromUtc(before), timeZone.offsetFromUtc(after)};
    for (const auto &transition : timeZone.transitions(before, after))
        offsets.insert(transition.offsetFromUtc);

    QList<QDateTime> possibilities;
    for (int offset : offsets) {
        const auto candidate = wall.addSecs(-offset);
        const auto translated = candidate.toTimeZone(timeZone);
        if (translated.date() == date && translated.time() == time)
            possibilities.append(candidate);
    }
    if (possibilities.isEmpty())
        return {{}, CivilError::Gap};
    if (possibilities.size() == 1)
        return {possibilities.constFirst(), CivilError::None};
    if (occurrence == 0)
        return {{}, CivilError::Ambiguous};
    std::sort(possibilities.begin(), possibilities.end());
    return {occurrence == 1 ? possibilities.constFirst() : possibilities.constLast(), CivilError::None};
}

QString name(Decision decision)
{
    switch (decision) {
    case Decision::Started: return QStringLiteral("started");
    case Decision::Missed: return QStringLiteral("missed");
    case Decision::Superseded: return QStringLiteral("superseded");
    }
    return {};
}

QJsonObject toJson(const Start &start)
{
    return {{"id", start.id}, {"clipId", start.clipId}, {"local", start.local},
            {"zone", QString::fromUtf8(start.zone)}, {"occurrence", start.occurrence},
            {"utc", start.utc.toString(Qt::ISODate)}, {"hard", start.mode == Mode::Hard},
            {"graceSeconds", start.graceSeconds}};
}

std::optional<Start> startFromJson(const QJsonObject &value)
{
    Start result;
    result.id = value.value("id").toString();
    result.clipId = value.value("clipId").toString();
    result.local = value.value("local").toString();
    result.zone = value.value("zone").toString().toUtf8();
    result.occurrence = value.value("occurrence").toInt(-1);
    const auto utcText = value.value("utc").toString();
    result.utc = QDateTime::fromString(utcText, Qt::ISODate);
    const auto hard = value.value("hard");
    result.mode = hard.toBool() ? Mode::Hard : Mode::Soft;
    result.graceSeconds = value.value("graceSeconds").toInt(-1);
    const auto date = QDate::fromString(result.local.left(10), QStringLiteral("yyyy-MM-dd"));
    const auto time = QTime::fromString(result.local.mid(11), QStringLiteral("HH:mm:ss"));
    const QDateTime localAsUtc(date, time, Qt::UTC);
    // The stored UTC instant remains authoritative when the zone database changes.
    if (!validId(result.id) || !validId(result.clipId) || result.zone.isEmpty() || result.zone.size() > 128
        || !localAsUtc.isValid() || localAsUtc.toString(QLatin1String(dateFormat)) != result.local
        || result.occurrence < 0 || result.occurrence > 2 || !result.utc.isValid() || !utcText.endsWith('Z')
        || !hard.isBool() || result.graceSeconds < 0 || result.graceSeconds > 3600)
        return std::nullopt;
    return result;
}

std::optional<Execution> readExecution(const QString &path)
{
    QFile file(path);
    if (!file.exists())
        return Execution{};
    if (!file.open(QIODevice::ReadOnly) || file.size() > fileLimit)
        return std::nullopt;
    const auto root = QJsonDocument::fromJson(file.readAll()).object();
    const auto decided = root.value("decided");
    const auto next = root.value("nextClip");
    if (root.value("version").toInt() != 1 || !decided.isObject() || !next.isString())
        return std::nullopt;
    Execution result;
    result.nextClip = next.toString();
    const auto decisions = decided.toObject();
    if (decisions.size() > decisionLimit || (!result.nextClip.isEmpty() && !validId(result.nextClip)))
        return std::nullopt;
    for (auto it = decisions.constBegin(); it != decisions.constEnd(); ++it) {
        const auto decision = parseDecision(it.value().toString());
        if (!validId(it.key()) || !decision)
            return std::nullopt;
        result.decided.insert(it.key(), *decision);
    }
    return result;
}

bool writeExecution(const QString &path, const Execution &execution)
{
    if (execution.decided.size() > decisionLimit)
        return false;
    QJsonObject decided;
    for (auto it = execution.decided.cbegin(); it != execution.decided.cend(); ++it)
        decided.insert(it.key(), name(it.value()));
    const auto bytes = QJsonDocument(QJsonObject{{"version", 1}, {"decided", decided},
                                                {"nextClip", execution.nextClip}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
}
