#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

namespace Rundown {

enum class Mode { Soft, Hard };
enum class Decision { Started, Missed, Superseded };
enum class CueType { Take, Overlay, Audio, Wait };
struct Cue {
    CueType type = CueType::Wait;
    QString target;
    QString style = QStringLiteral("fade");
    int durationMs = 0;
    int channel = 0;
    double gain = 1.0;
    bool enabled = false;
    bool operator==(const Cue &) const = default;
};

QJsonObject toJson(const Cue &cue);
std::optional<Cue> cueFromJson(const QJsonObject &value);

enum class CivilError { None, Invalid, Gap, Ambiguous };

struct CivilTime {
    QDateTime utc;
    CivilError error = CivilError::Invalid;
};

struct Start {
    QString id;
    QString clipId;
    QString local;
    QByteArray zone;
    int occurrence = 0;
    QDateTime utc;
    Mode mode = Mode::Soft;
    int graceSeconds = 30;
};

struct Execution {
    QHash<QString, Decision> decided;
    QString nextClip;
};

CivilTime resolve(const QString &local, const QByteArray &zone, int occurrence);
QJsonObject toJson(const Start &start);
std::optional<Start> startFromJson(const QJsonObject &value);
std::optional<Execution> readExecution(const QString &path);
bool writeExecution(const QString &path, const Execution &execution);
QString name(Decision decision);

}
