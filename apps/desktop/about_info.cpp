#include "about_info.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QLibraryInfo>
#include <gst/gst.h>
#include <algorithm>

QString AboutInfo::versions() const
{
    auto *version = gst_version_string();
    const auto result = QStringLiteral("LiveForge %1\nQt %2\n%3")
        .arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion()), QString::fromUtf8(version));
    g_free(version);
    return result;
}

QVariantList AboutInfo::components() const
{
    QVariantList result;
    auto *plugins = gst_registry_get_plugin_list(gst_registry_get());
    for (auto *entry = plugins; entry; entry = entry->next) {
        auto *plugin = GST_PLUGIN(entry->data);
        result.append(QVariantMap{
            {"name", QString::fromUtf8(gst_plugin_get_name(plugin))},
            {"version", QString::fromUtf8(gst_plugin_get_version(plugin))},
            {"license", QString::fromUtf8(gst_plugin_get_license(plugin))},
            {"package", QString::fromUtf8(gst_plugin_get_package(plugin))},
            {"source", QString::fromUtf8(gst_plugin_get_source(plugin))},
            {"origin", QString::fromUtf8(gst_plugin_get_origin(plugin))}
        });
    }
    gst_plugin_list_free(plugins);
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.toMap().value("name").toString() < b.toMap().value("name").toString();
    });
    return result;
}

QStringList AboutInfo::noticeNames()
{
    noticePaths_ = {QStringLiteral(":/assets/THIRD_PARTY_NOTICES.txt")};
    QStringList names{tr("Overview and source links")};
    QDir root(QCoreApplication::applicationDirPath() + "/third-party");
    if (!root.exists()) root = QDir(QLibraryInfo::path(QLibraryInfo::PrefixPath) + "/share/licenses");
    if (!root.exists()) root = QDir(QCoreApplication::applicationDirPath() + "/../share/liveforge/third-party");
    QStringList paths;
    if (root.exists()) {
        QDirIterator files(root.absolutePath(), QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            if (files.fileInfo().size() <= 1024 * 1024) paths.append(files.filePath());
        }
    }
    paths.sort();
    for (const auto &path : paths) { noticePaths_.append(path); names.append(root.relativeFilePath(path)); }
    return names;
}

QString AboutInfo::noticeText(int index)
{
    if (noticePaths_.isEmpty()) noticeNames();
    if (index < 0 || index >= noticePaths_.size()) return {};
    QFile file(noticePaths_[index]);
    if (!file.open(QIODevice::ReadOnly)) return tr("This notice could not be read.");
    return QString::fromUtf8(file.read(1024 * 1024));
}
