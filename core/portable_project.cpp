#include "portable_project.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace {
bool regularFileAt(const QFileInfo &file)
{
    return file.isFile() && !file.isSymLink() && file.canonicalFilePath() == file.absoluteFilePath();
}

QByteArray readMetadata(const QString &path, qint64 limit)
{
    const QFileInfo info(path);
    QFile file(path);
    if (!regularFileAt(info) || info.size() > limit || !file.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = file.read(limit + 1);
    return bytes.size() <= limit && file.error() == QFile::NoError ? bytes : QByteArray{};
}

bool projectUsesListedAssets(const QJsonObject &project, const QSet<QString> &listed)
{
    const auto allowed = [&listed](const QJsonValue &path) {
        return path.isUndefined() || (path.isString() && (path.toString().isEmpty() || listed.contains(path.toString())));
    };
    if (!allowed(project.value("clip")) || !allowed(project.value("graphic"))
        || !allowed(project.value("stinger").toObject().value("file")))
        return false;
    for (const auto &clip : project.value("playlist").toArray())
        if (!allowed(clip.isString() ? clip : clip.toObject().value("path")))
            return false;
    for (const auto &value : project.value("inputs").toArray()) {
        const auto input = value.toObject();
        const auto kind = input.value("kind").toString();
        if (kind == QStringLiteral("network") || (kind != QStringLiteral("audio-capture") && kind != QStringLiteral("color") && !allowed(input.value("path"))))
            return false;
        for (const auto &file : input.value("files").toArray())
            if (!allowed(file.toObject().value("path")))
                return false;
    }
    auto scenes = project.value("scenes").toArray();
    scenes.append(project.value("secondScene"));
    for (const auto &scene : scenes)
        for (const auto &color : scene.toObject().value("colors").toArray())
            if (!allowed(color.toObject().value("lutPath")))
                return false;
    const auto overlays = project.value("overlayData").toObject();
    for (const auto &overlay : overlays)
        if (!allowed(overlay.toObject().value("file")))
            return false;
    return true;
}
}

QPair<QUrl, QByteArray> PortableProject::validate(const QUrl &directory, qint64 metadataLimit)
{
    if (!directory.isLocalFile() || !QFileInfo(directory.toLocalFile()).isDir())
        return {};
    const QDir root(QFileInfo(directory.toLocalFile()).canonicalFilePath());
    const auto manifest = QJsonDocument::fromJson(readMetadata(root.filePath(QStringLiteral("manifest.json")), metadataLimit)).object();
    const auto projectName = QStringLiteral("project.lfproject");
    if (manifest.value("format").toString() != QStringLiteral("liveforge-portable-project")
        || manifest.value("version").toInt() != 1 || manifest.value("project").toString() != projectName
        || !manifest.value("assets").isArray() || !manifest.value("omittedAssets").isArray())
        return {};

    static const QRegularExpression relativeAsset(QStringLiteral("\\A(?:assets|missing)/[a-zA-Z0-9][a-zA-Z0-9._-]*\\z"));
    QSet<QString> listed;
    for (const auto &entry : manifest.value("assets").toArray()) {
        const auto asset = entry.toObject();
        const auto path = asset.value("path").toString();
        if (!path.startsWith(QStringLiteral("assets/")) || !relativeAsset.match(path).hasMatch() || listed.contains(path))
            return {};
        const QFileInfo info(root.filePath(path));
        if (!regularFileAt(info) || info.size() != asset.value("bytes").toInteger(-1))
            return {};
        QFile file(info.absoluteFilePath());
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)
            || hash.result().toHex() != asset.value("sha256").toString().toLatin1())
            return {};
        listed.insert(path);
    }
    for (const auto &entry : manifest.value("omittedAssets").toArray()) {
        const auto path = entry.toString();
        const QFileInfo file(root.filePath(path));
        if (!path.startsWith(QStringLiteral("missing/")) || !relativeAsset.match(path).hasMatch() || listed.contains(path)
            || file.exists() || file.isSymLink() || QFileInfo(root.filePath(QStringLiteral("missing"))).isSymLink())
            return {};
        listed.insert(path);
    }
    const auto path = root.filePath(projectName);
    const auto bytes = readMetadata(path, metadataLimit);
    const auto project = QJsonDocument::fromJson(bytes).object();
    if (project.isEmpty() || !projectUsesListedAssets(project, listed))
        return {};
    return {QUrl::fromLocalFile(path), bytes};
}
