#include "studio.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QTimeZone>
#include <algorithm>
#include <utility>

namespace {
QDateTime startDeadline(const Rundown::Start &start)
{
    return start.utc.addSecs(start.graceSeconds + 1);
}
}

int Studio::rundownClipIndex(const QString &id) const
{
    const auto found = std::find_if(playlist_.cbegin(), playlist_.cend(),
                                    [&id](const auto &entry) { return entry.id == id; });
    return found == playlist_.cend() ? -1 : int(found - playlist_.cbegin());
}

QString Studio::rundownDefaultZone() const
{
    return QString::fromUtf8(QTimeZone::systemTimeZoneId());
}

QVariantList Studio::rundownStarts() const
{
    QVariantList rows;
    for (const auto &start : rundownStarts_) {
        const int index = rundownClipIndex(start.clipId);
        QString state = index < 0 ? tr("Missing cue") : tr("Pending");
        if (start.id == rundownPreloadId_) {
            if (preload_.state == PreloadState::Preparing)
                state = tr("Preparing");
            else if (preload_.state == PreloadState::Ready)
                state = tr("Ready");
            else if (preload_.state == PreloadState::Unavailable)
                state = tr("Unavailable");
        }
        const auto decision = rundownExecution_.decided.constFind(start.id);
        if (decision != rundownExecution_.decided.cend()) {
            switch (*decision) {
            case Rundown::Decision::Started: state = tr("Started"); break;
            case Rundown::Decision::Missed: state = tr("Missed"); break;
            case Rundown::Decision::Superseded: state = tr("Superseded"); break;
            }
        }
        const bool conflict = std::any_of(rundownStarts_.cbegin(), rundownStarts_.cend(),
            [&start](const auto &other) { return other.id != start.id && other.utc == start.utc; });
        rows.append(QVariantMap{{"id", start.id}, {"local", start.local}, {"zone", QString::fromUtf8(start.zone)},
                                {"utc", start.utc.toString(Qt::ISODate)},
                                {"clip", index >= 0 ? playlistCueName(playlist_[index]) : QString{}},
                                {"clipIndex", index}, {"occurrence", start.occurrence}, {"grace", start.graceSeconds},
                                {"hard", start.mode == Rundown::Mode::Hard},
                                {"mode", start.mode == Rundown::Mode::Hard ? tr("Hard start") : tr("Soft start")},
                                {"state", state}, {"conflict", conflict},
                                {"deadline", startDeadline(start)},
                                {"editable", decision == rundownExecution_.decided.cend()}});
    }
    return rows;
}

QVariantList Studio::rehearseRundown() const
{
    const auto now = QDateTime::currentDateTimeUtc();
    auto rows = rundownStarts();
    for (auto &entry : rows) {
        auto row = entry.toMap();
        const bool expired = now >= row.value("deadline").toDateTime();
        const bool pending = row.value("editable").toBool() && row.value("clipIndex").toInt() >= 0;
        if (pending && expired)
            row.insert("state", tr("Late window expired"));
        row.insert("rehearsable", pending && !expired);
        entry = row;
    }
    std::stable_sort(rows.begin(), rows.end(), [](const QVariant &left, const QVariant &right) {
        const auto a = left.toMap();
        const auto b = right.toMap();
        return std::pair(a.value("utc").toString(), !a.value("hard").toBool())
            < std::pair(b.value("utc").toString(), !b.value("hard").toBool());
    });
    return rows;
}

QString Studio::rundownStatus() const
{
    if (!rundownFailure_.isEmpty())
        return rundownFailure_;
    if (!rundownArmed_)
        return tr("Schedule disabled.");
    if (!rundownSaved())
        return tr("Save this project to arm the schedule.");
    if (rundownHeld_)
        return tr("Scheduled starts and recovery are on hold.");
    if (rundownResume_)
        return tr("Waiting to resume the next cue.");
    return tr("Schedule armed.");
}

void Studio::setRundownArmed(bool armed)
{
    if (rundownArmed_ == armed)
        return;
    rundownArmed_ = armed;
    refreshRundownConfiguration();
}

void Studio::setRundownHeld(bool held)
{
    if (rundownHeld_ == held)
        return;
    rundownHeld_ = held;
    emit rundownChanged();
}

void Studio::setRundownHoldOnOpen(bool hold)
{
    if (rundownHoldOnOpen_ == hold)
        return;
    rundownHoldOnOpen_ = hold;
    refreshRundownConfiguration();
}

QString Studio::addRundownStart(int index, const QString &local, const QString &zone, int occurrence,
                               bool hard, int graceSeconds, const QString &id)
{
    if (index < 0 || index >= playlist_.size())
        return tr("Choose the first clip for this start.");
    if (id.isEmpty() && rundownStarts_.size() >= rundownStartLimit)
        return tr("The schedule can contain up to %1 entries.").arg(rundownStartLimit);
    const auto existing = std::find_if(rundownStarts_.begin(), rundownStarts_.end(),
                                       [&id](const auto &start) { return start.id == id; });
    if (!id.isEmpty() && (existing == rundownStarts_.end() || rundownExecution_.decided.contains(id)))
        return tr("This scheduled start can no longer be edited.");
    if (graceSeconds < 0 || graceSeconds > 3600)
        return tr("Enter a late window between 0 and 3600 seconds.");

    const auto resolved = Rundown::resolve(local.trimmed(), zone.trimmed().toUtf8(), occurrence);
    switch (resolved.error) {
    case Rundown::CivilError::Invalid: return tr("Enter a valid local date, time and IANA time zone.");
    case Rundown::CivilError::Gap: return tr("This local time is skipped by the zone clock. Choose another time.");
    case Rundown::CivilError::Ambiguous: return tr("This local time occurs twice. Choose the first or second occurrence.");
    case Rundown::CivilError::None: break;
    }

    const Rundown::Start updated{id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id,
                                playlist_[index].id, local.trimmed(), zone.trimmed().toUtf8(), occurrence, resolved.utc,
                                hard ? Rundown::Mode::Hard : Rundown::Mode::Soft, graceSeconds};
    if (existing == rundownStarts_.end())
        rundownStarts_.append(updated);
    else
        *existing = updated;
    refreshRundownConfiguration();
    return {};
}

void Studio::removeRundownStart(const QString &id)
{
    const auto found = std::find_if(rundownStarts_.begin(), rundownStarts_.end(),
                                    [&id](const auto &start) { return start.id == id; });
    if (found != rundownStarts_.end()) {
        rundownStarts_.erase(found);
        refreshRundownConfiguration();
    }
}

void Studio::refreshRundownConfiguration()
{
    QJsonArray clips;
    for (const auto &clip : playlist_)
        clips.append(clip.cue ? QJsonArray{clip.id, Rundown::toJson(*clip.cue)}
                             : QJsonArray{clip.id, clip.path, clip.range.inMs, clip.range.outMs});
    QJsonArray starts;
    for (const auto &start : rundownStarts_)
        starts.append(Rundown::toJson(start));
    const auto *fallback = playlistFallback();
    const auto config = QJsonObject{{"armed", rundownArmed_}, {"holdOnOpen", rundownHoldOnOpen_},
                                    {"starts", starts}, {"clips", clips},
                                    {"repeat", playlistRepeat_}, {"restoreProgram", playlistRestoreProgram_},
                                    {"fallbackId", playlistFallbackId_},
                                    {"fallbackPath", fallback ? fallback->path : QString{}},
                                    {"fallbackLoaded", fallback && fallback->loaded}};
    const auto encoded = QJsonDocument(config).toJson(QJsonDocument::Compact);
    if (encoded != rundownConfiguration_) {
        rundownConfiguration_ = encoded;
        emit rundownChanged();
    }
}

void Studio::loadRundownExecution()
{
    rundownLock_.reset();
    if (!std::exchange(rundownPreloadId_, {}).isEmpty())
        clearNextPlaylistClip();
    rundownExecutionPath_.clear();
    rundownExecution_ = {};
    rundownFailure_.clear();
    rundownResume_ = false;
    rundownOutdated_ = false;
    if (hasProject()) {
        const auto project = QFileInfo(projectUrl_.toLocalFile()).canonicalFilePath();
        if (!project.isEmpty()) {
            rundownExecutionPath_ = project + QStringLiteral(".rundown");
            if (const auto saved = Rundown::readExecution(rundownExecutionPath_)) {
                rundownExecution_ = *saved;
                rundownResume_ = rundownArmed_ && !saved->nextClip.isEmpty();
            } else {
                rundownFailure_ = tr("The saved rundown cursor could not be read.");
            }
        }
    }
    emit rundownChanged();
}

bool Studio::lockRundownExecution()
{
    if (rundownLock_)
        return true;
    if (rundownExecutionPath_.isEmpty())
        return false;
    auto lock = std::make_unique<QLockFile>(rundownExecutionPath_ + QStringLiteral(".lock"));
    lock->setStaleLockTime(0);
    QString error;
    if (!lock->tryLock(0)) {
        error = tr("Another window owns the rundown, or the journal folder cannot be written.");
    } else if (const auto saved = Rundown::readExecution(rundownExecutionPath_)) {
        rundownLock_ = std::move(lock);
        rundownExecution_ = *saved;
    } else {
        error = tr("The saved rundown cursor could not be read.");
    }
    if (rundownFailure_ != error) {
        rundownFailure_ = error;
        emit rundownChanged();
    }
    return bool(rundownLock_);
}

bool Studio::saveRundownExecution(const Rundown::Execution &next)
{
    if (!rundownLock_ || !Rundown::writeExecution(rundownExecutionPath_, next)) {
        if (rundownFailure_.isEmpty()) {
            rundownFailure_ = tr("The rundown journal could not be saved. Check the project folder.");
            emit rundownChanged();
        }
        return false;
    }
    rundownExecution_ = next;
    rundownFailure_.clear();
    emit rundownChanged();
    return true;
}

bool Studio::checkpointPlaylistTake(bool resumeCurrent)
{
    if (!rundownTracking_)
        return true;
    const int nextIndex = resumeCurrent ? playlistIndex_ : nextPlaylistIndex();
    auto next = rundownExecution_;
    next.nextClip = nextIndex >= 0 ? playlist_[nextIndex].id : QString{};
    if (saveRundownExecution(next))
        return true;
    report(rundownStatus());
    return false;
}

void Studio::prepareScheduledCue(const QDateTime &now)
{
    const Rundown::Start *upcoming = nullptr;
    if (pipeline_ && rundownArmed_ && rundownSaved() && !rundownHeld_
        && !rundownResume_ && !playlistRunning_ && rundownCanTake()) {
        const auto horizon = now.addMSecs(4000);
        for (const auto &start : rundownStarts_) {
            const int index = rundownClipIndex(start.clipId);
            if (start.utc <= now || start.utc > horizon || rundownExecution_.decided.contains(start.id)
                || index < 0 || playlist_[index].cue)
                continue;
            if (!upcoming || start.utc < upcoming->utc
                || (start.utc == upcoming->utc && start.mode == Rundown::Mode::Hard
                    && upcoming->mode == Rundown::Mode::Soft))
                upcoming = &start;
        }
    }
    if (!upcoming) {
        if (!rundownPreloadId_.isEmpty()) {
            rundownPreloadId_.clear();
            clearNextPlaylistClip();
            emit rundownChanged();
        }
        return;
    }
    const bool changed = std::exchange(rundownPreloadId_, upcoming->id) != upcoming->id;
    preparePlaylistClip(rundownClipIndex(upcoming->clipId));
    if (changed)
        emit rundownChanged();
}

void Studio::pollRundown()
{
    const auto now = QDateTime::currentDateTimeUtc();
    if (!pipeline_ || !rundownArmed_ || !rundownSaved() || rundownHeld_ || rundownExecutionPath_.isEmpty()) {
        prepareScheduledCue(now);
        return;
    }
    if (!rundownResume_
        && std::none_of(rundownStarts_.cbegin(), rundownStarts_.cend(), [this, &now](const auto &start) {
            return start.utc <= now && !rundownExecution_.decided.contains(start.id);
        })) {
        prepareScheduledCue(now);
        return;
    }
    if (!lockRundownExecution())
        return;

    auto next = rundownExecution_;
    const bool canTake = rundownCanTake();
    const Rundown::Start *candidate = nullptr;
    for (const auto &start : rundownStarts_) {
        if (start.utc > now || next.decided.contains(start.id))
            continue;
        if (now >= startDeadline(start) || rundownClipIndex(start.clipId) < 0) {
            next.decided.insert(start.id, Rundown::Decision::Missed);
        } else if (canTake && (!playlistRunning_ || start.mode == Rundown::Mode::Hard)) {
            const auto priority = [](const auto &rule) {
                return std::pair(rule.mode == Rundown::Mode::Soft, rule.utc);
            };
            if (!candidate || priority(start) < priority(*candidate))
                candidate = &start;
        }
    }

    const bool canResume = rundownResume_ && canTake && !playlistRunning_;
    if (!candidate && !canResume && next.decided == rundownExecution_.decided)
        return;
    QFile project(projectUrl_.toLocalFile());
    const bool savedProjectCurrent = project.open(QIODevice::ReadOnly)
        && QCryptographicHash::hash(project.read(projectSizeLimit + 1), QCryptographicHash::Sha256) == rundownSavedProjectDigest_;
    project.close();
    if (!savedProjectCurrent) {
        rundownOutdated_ = true;
        rundownFailure_ = tr("The project changed on disk. Reopen it to run the saved schedule.");
        if (!rundownTracking_)
            rundownLock_.reset();
        prepareScheduledCue(now);
        emit rundownChanged();
        return;
    }

    if (candidate) {
        const auto start = *candidate;
        for (const auto &other : rundownStarts_) {
            if (other.utc == start.utc && other.id != start.id && !next.decided.contains(other.id))
                next.decided.insert(other.id, Rundown::Decision::Superseded);
        }
        next.decided.insert(start.id, Rundown::Decision::Started);
        next.nextClip = start.clipId;
        if (!saveRundownExecution(next))
            return;
        rundownResume_ = false;
        rundownTracking_ = true;
        beginPlaylist(rundownClipIndex(start.clipId));
        return;
    }

    if (canResume) {
        rundownResume_ = false;
        const int index = rundownClipIndex(next.nextClip);
        if (index >= 0) {
            if (!saveRundownExecution(next)) {
                rundownResume_ = true;
                return;
            }
            rundownTracking_ = true;
            beginPlaylist(index);
            return;
        }
        next.nextClip.clear();
        emit rundownChanged();
    }
    if (next.decided != rundownExecution_.decided || next.nextClip != rundownExecution_.nextClip)
        saveRundownExecution(next);
}
