#include "studio.h"
#include <QFileInfo>

bool Studio::prepareLut(const QString &path)
{
    if (path.isEmpty() || lutCache_.contains(path)) return true;
    QString error;
    auto cube = ColorLut::load(path, error);
    if (!cube) { report(tr("Cannot load LUT %1: %2").arg(QFileInfo(path).fileName(), error)); return false; }
    lutCache_.insert(path, std::move(cube));
    return true;
}

bool Studio::configureLayerLut(int layer, const QUrl &file, bool bypass)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount) return false;
    if (!file.isEmpty() && !file.isLocalFile()) { report(tr("Choose a local .cube LUT file.")); return false; }
    const auto path = file.isEmpty() ? QString{} : QFileInfo(file.toLocalFile()).absoluteFilePath();
    if (!prepareLut(path)) return false;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    layout.colors[layer].lutPath = path;
    layout.colors[layer].lutBypass = bypass;
    return applySceneEdit(layout);
}

bool Studio::bypassLayerLut(int layer, bool bypass)
{
    if (!sceneEditable() || layer < 0 || layer >= sceneBranchCount) return false;
    SceneLayout layout = scenes_[sceneEditorIndex_];
    layout.colors[layer].lutBypass = bypass;
    return applySceneEdit(layout);
}
