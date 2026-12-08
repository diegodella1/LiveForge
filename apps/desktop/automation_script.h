#pragma once

#include <QtGlobal>

class QJsonArray;

namespace LiveForgeAutomation {
inline constexpr auto workerArgument = "--automation-script-worker";
inline constexpr qsizetype workerMessageLimit = 8192;
inline constexpr int workerTimeoutMs = 2000;

bool validMacroSteps(const QJsonArray &steps);
int runScriptWorker();
}
