#include "ndi_tally.h"
#include "ndi_runtime.h"

#if defined(LIVEFORGE_NDI_TALLY)
#include <QDir>
#include <QLibrary>
#include <QStringList>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

using namespace std::chrono_literals;

const NDIlib_v6 *LiveForgeMedia::loadNdiRuntime(QLibrary &library)
{
    library.setLoadHints(QLibrary::PreventUnloadHint);
#if defined(Q_OS_LINUX)
    const QStringList names{QStringLiteral("libndi.so.6"), QStringLiteral("libndi.so.5")};
#else
    const QStringList names{QStringLiteral(NDILIB_LIBRARY_NAME)};
#endif
    QStringList candidates;
    // Match the GStreamer NDI plugin's directory precedence so both receivers use the same runtime.
    for (const auto *variable : {"NDI_RUNTIME_DIR_V6", "NDI_RUNTIME_DIR_V5"}) {
        const QDir directory(qEnvironmentVariable(variable));
        if (directory.isAbsolute()) {
            for (const auto &name : names)
                candidates.append(directory.filePath(name));
        }
    }
#if !defined(Q_OS_WIN)
    candidates.append(names);
#endif
    candidates.removeDuplicates();
    for (const auto &path : candidates) {
        library.setFileName(path);
        if (!library.load())
            continue;
        // The v5 table contains every entry needed by tally, including receiver creation.
        for (const auto *entry : {"NDIlib_v6_load", "NDIlib_v5_load"}) {
            const auto symbol = library.resolve(entry);
            if (!symbol)
                continue;
            const auto *api = reinterpret_cast<const NDIlib_v6 *(*)()>(symbol)();
            if (api && api->initialize && api->recv_create_v3 && api->recv_set_tally && api->recv_destroy
                && api->initialize())
                return api;
        }
        library.unload();
    }
    return nullptr;
}

struct NdiTally::Worker {
    struct Connection {
        NDIlib_recv_instance_t receiver = nullptr;
        State state;
    };

    std::mutex mutex;
    std::condition_variable_any changed;
    Sources wanted;
    std::jthread thread{[this](std::stop_token stop) { run(stop); }};

    void run(std::stop_token stop)
    {
        QLibrary library;
        const NDIlib_v6 *api = nullptr;
        QMap<Source, Connection> receivers;
        Sources previous;
        const auto clear = [&](Connection &connection) {
            const NDIlib_tally_t off{};
            api->recv_set_tally(connection.receiver, &off);
            api->recv_destroy(connection.receiver);
        };
        while (!stop.stop_requested()) {
            Sources desired;
            {
                std::unique_lock lock(mutex);
                const auto pending = [&] { return wanted != previous; };
                if (previous.isEmpty())
                    changed.wait(lock, stop, pending);
                else
                    changed.wait_for(lock, stop, 3s, pending);
                if (stop.stop_requested())
                    break;
                desired = wanted;
            }
            previous = desired;
            if (!api && !desired.isEmpty())
                api = LiveForgeMedia::loadNdiRuntime(library);
            if (!api)
                continue;
            for (auto it = receivers.begin(); it != receivers.end();) {
                if (desired.contains(it.key())) {
                    ++it;
                } else {
                    clear(it.value());
                    it = receivers.erase(it);
                }
            }
            for (auto it = desired.constBegin(); it != desired.constEnd(); ++it) {
                auto existing = receivers.find(it.key());
                if (existing == receivers.end()) {
                    const auto name = it.key().name.toUtf8();
                    const auto address = it.key().address.toUtf8();
                    const NDIlib_source_t source{name.isEmpty() ? nullptr : name.constData(),
                                                 address.isEmpty() ? nullptr : address.constData()};
                    const NDIlib_recv_create_v3_t settings{source, NDIlib_recv_color_format_UYVY_BGRA,
                        NDIlib_recv_bandwidth_metadata_only, false, "LiveForge Tally"};
                    const auto receiver = api->recv_create_v3(&settings);
                    if (!receiver)
                        continue;
                    existing = receivers.insert(it.key(), {receiver, {}});
                }
                if (existing->state == it.value())
                    continue;
                const NDIlib_tally_t tally{it->program, it->preview};
                // The SDK retains the requested tally even while the sender is disconnected.
                api->recv_set_tally(existing->receiver, &tally);
                existing->state = it.value();
            }
        }
        for (auto &connection : receivers)
            clear(connection);
        // GStreamer may use this runtime too. Leave its process-wide state intact.
    }
};
#else
struct NdiTally::Worker {};
#endif

NdiTally::NdiTally() = default;
NdiTally::~NdiTally() = default;

void NdiTally::update(Sources sources)
{
#if defined(LIVEFORGE_NDI_TALLY)
    if (!worker_) {
        if (sources.isEmpty())
            return;
        worker_ = std::make_unique<Worker>();
    }
    {
        const auto lock = std::scoped_lock(worker_->mutex);
        if (worker_->wanted == sources)
            return;
        worker_->wanted = std::move(sources);
    }
    worker_->changed.notify_one();
#else
    Q_UNUSED(sources);
#endif
}
