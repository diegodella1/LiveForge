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
