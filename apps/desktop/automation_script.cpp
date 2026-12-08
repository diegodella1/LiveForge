#include "automation_script.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <cstdio>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_LINUX)
#include <sys/resource.h>
#endif

namespace LiveForgeAutomation {
namespace {
constexpr qsizetype maxMacroSteps = 32;
constexpr int maxScriptDepth = 8;
constexpr int maxScriptNodes = 128;
constexpr auto memoryBudget = 512 * 1024 * 1024;

bool limitProcessResources()
{
#if defined(Q_OS_WIN)
    const auto job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_TIME | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.BasicLimitInformation.PerProcessUserTimeLimit.QuadPart = 10'000'000; // One second in 100 ns units.
    limits.ProcessMemoryLimit = memoryBudget;
    const bool limited = SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
        && AssignProcessToJobObject(job, GetCurrentProcess());
    CloseHandle(job);
    return limited;
#elif defined(Q_OS_LINUX)
    const auto cap = [](auto resource, rlim_t budget) {
        rlimit limit{};
        if (getrlimit(resource, &limit) != 0)
            return false;
        limit.rlim_cur = std::min(limit.rlim_cur, budget);
        limit.rlim_max = std::min(limit.rlim_max, budget);
        return setrlimit(resource, &limit) == 0;
    };
    return cap(RLIMIT_CPU, 1) && cap(RLIMIT_AS, memoryBudget);
#else
    return false;
#endif
}

bool isSourceId(const QJsonValue &value)
{
    const auto id = value.toString();
    return !id.isEmpty() && id.size() <= 128;
}

bool validMacroStep(const QJsonValue &value)
{
    const auto step = value.toObject();
    const auto action = step.value("action").toString();
    const int delay = step.value("milliseconds").toInt(-1);
    const bool sourceAction = action == "preview" || action == "cut" || action == "fade" || action == "waitForProgram";
    return step.size() == 2 && ((action == "pause" && delay >= 1 && delay <= 5000)
        || (sourceAction && isSourceId(step.value("id")))
        || (action == "blackout" && step.value("enabled").isBool()));
}

struct ScriptPlan {
    const QString program;
    const bool blackedOut;
    QJsonArray steps;
    int nodesRemaining = maxScriptNodes;

    bool read(const QJsonArray &nodes, int depth, bool selected)
    {
        if (depth > maxScriptDepth)
            return false;
        for (const auto &node : nodes) {
            if (--nodesRemaining < 0)
                return false;
            const auto object = node.toObject();
            if (!object.contains("if")) {
                if (!validMacroStep(node) || (selected && steps.size() == maxMacroSteps))
                    return false;
                if (selected)
                    steps.append(node);
                continue;
            }

            const auto condition = object.value("if").toObject();
            const auto thenNodes = object.value("then");
            const auto elseNodes = object.value("else");
            if (condition.size() != 1 || !thenNodes.isArray()
                || (object.size() != 2 && (object.size() != 3 || !elseNodes.isArray())))
                return false;
            const auto expectedProgram = condition.value("program");
            const auto expectedBlackout = condition.value("blackedOut");
            if (!isSourceId(expectedProgram) && !expectedBlackout.isBool())
                return false;
            const bool matches = expectedBlackout.isBool()
                ? blackedOut == expectedBlackout.toBool() : program == expectedProgram.toString();
            if (!read(thenNodes.toArray(), depth + 1, selected && matches)
                || (elseNodes.isArray() && !read(elseNodes.toArray(), depth + 1, selected && !matches)))
                return false;
        }
        return true;
    }
};
}

bool validMacroSteps(const QJsonArray &steps)
{
    return steps.size() <= maxMacroSteps && std::all_of(steps.cbegin(), steps.cend(), validMacroStep);
}

int runScriptWorker()
{
    if (!limitProcessResources())
        return 2;
    std::array<char, workerMessageLimit + 1> buffer{};
    const auto size = std::fread(buffer.data(), 1, buffer.size(), stdin);
    if (std::ferror(stdin) || size > size_t(workerMessageLimit))
        return 1;
    const auto request = QJsonDocument::fromJson(QByteArray::fromRawData(buffer.data(), qsizetype(size))).object();
    const auto script = request.value("script").toArray();
    const auto program = request.value("program");
    const auto blackedOut = request.value("blackedOut");
    if (request.size() != 3 || script.isEmpty() || !program.isString() || !blackedOut.isBool())
        return 1;

    ScriptPlan plan{program.toString(), blackedOut.toBool(), {}};
    if (!plan.read(script, 0, true))
        return 1;
    const auto result = QJsonDocument(plan.steps).toJson(QJsonDocument::Compact);
    return std::fwrite(result.constData(), 1, size_t(result.size()), stdout) == size_t(result.size())
        && std::fflush(stdout) == 0 ? 0 : 1;
}
}
