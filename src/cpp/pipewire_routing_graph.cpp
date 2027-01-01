#include "pipewire_backend.h"

#include <pipewire/core.h>
#include <pipewire/pipewire.h>
#include <pipewire/keys.h>
#include <pipewire/thread-loop.h>
#include <spa/utils/dict.h>
#include <spa/utils/hook.h>

#include <charconv>
#include <map>
#include <mutex>
#include <string_view>
#include <system_error>
#include <utility>

namespace {
constexpr std::int64_t kSnapshotTimeoutNanoseconds = 8'000'000'000LL;

struct NodeRecord {
    QString name;
    QString mediaClass;
};

struct LinkRecord {
    std::optional<std::uint32_t> source;
    std::optional<std::uint32_t> destination;
};

std::optional<std::uint32_t> parseObjectId(const char *text)
{
    if (!text || *text == '\0') {
        return std::nullopt;
    }
    const std::string_view value(text);
    std::uint32_t id = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), id);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
        return std::nullopt;
    }
    return id;
}

class RegistrySnapshot {
public:
    ~RegistrySnapshot()
    {
        if (loop_ && started_) {
            pw_thread_loop_lock(loop_);
            if (registryHookAdded_) {
                spa_hook_remove(&registryHook_);
            }
            if (coreHookAdded_) {
                spa_hook_remove(&coreHook_);
            }
            if (core_) {
                pw_core_disconnect(core_);
                core_ = nullptr;
            }
            if (context_) {
                pw_context_destroy(context_);
                context_ = nullptr;
            }
            pw_thread_loop_unlock(loop_);
            pw_thread_loop_stop(loop_);
        }
        if (context_) {
            pw_context_destroy(context_);
        }
        if (loop_) {
            pw_thread_loop_destroy(loop_);
        }
    }

    std::optional<RoutingGraph> collect(QString &error)
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { pw_init(nullptr, nullptr); });

        loop_ = pw_thread_loop_new("nice-mixer-routing-snapshot", nullptr);
        if (!loop_) {
            error = "Could not create a PipeWire thread loop.";
            return std::nullopt;
        }
        context_ = pw_context_new(pw_thread_loop_get_loop(loop_), nullptr, 0);
        if (!context_) {
            error = "Could not create a PipeWire context.";
            return std::nullopt;
        }
        if (pw_thread_loop_start(loop_) < 0) {
            error = "Could not start the PipeWire thread loop.";
            return std::nullopt;
        }
        started_ = true;
        pw_thread_loop_lock(loop_);

        core_ = pw_context_connect(context_, nullptr, 0);
        if (!core_) {
            addIssue("Could not connect to PipeWire; the registry snapshot is unavailable.");
        } else {
            if (pw_core_add_listener(core_, &coreHook_, &coreEvents_, this) < 0) {
                addIssue("Could not listen for PipeWire core completion and errors.");
            } else {
                coreHookAdded_ = true;
                registry_ = pw_core_get_registry(core_, PW_VERSION_REGISTRY, 0);
                if (!registry_) {
                    addIssue("Could not obtain the PipeWire registry.");
                } else {
                    if (pw_registry_add_listener(registry_, &registryHook_, &registryEvents_, this) < 0) {
                        addIssue("Could not listen to PipeWire registry objects.");
                    } else {
                        registryHookAdded_ = true;
                        const int sequence = pw_core_sync(core_, PW_ID_CORE, 0);
                        if (sequence < 0) {
                            addIssue("Could not request the initial PipeWire registry snapshot.");
                        } else {
                            waitFor(sequence);
                        }
                    }
                }
            }
        }

        RoutingGraph graph = makeGraph();
        error = graph.issues.join(QLatin1String(" "));
        pw_thread_loop_unlock(loop_);
        return graph;
    }

private:
    static void onGlobal(void *data, std::uint32_t id, std::uint32_t,
                         const char *type, std::uint32_t, const spa_dict *properties)
    {
        auto *self = static_cast<RegistrySnapshot *>(data);
        if (!type) {
            self->addIssue("PipeWire reported a registry object without an interface type.");
            return;
        }
        if (std::string_view(type) == PW_TYPE_INTERFACE_Node) {
            const char *name = properties ? spa_dict_lookup(properties, PW_KEY_NODE_NAME) : nullptr;
            const char *mediaClass = properties ? spa_dict_lookup(properties, PW_KEY_MEDIA_CLASS) : nullptr;
            self->nodes_[id] = {name ? QString::fromUtf8(name) : QString(),
                                mediaClass ? QString::fromUtf8(mediaClass) : QString()};
        } else if (std::string_view(type) == PW_TYPE_INTERFACE_Link) {
            const char *source = properties ? spa_dict_lookup(properties, PW_KEY_LINK_OUTPUT_NODE) : nullptr;
            const char *destination = properties ? spa_dict_lookup(properties, PW_KEY_LINK_INPUT_NODE) : nullptr;
            auto sourceId = parseObjectId(source);
            auto destinationId = parseObjectId(destination);
            if (!sourceId || !destinationId) {
                self->addIssue(QString("PipeWire link %1 has missing or malformed node endpoints.").arg(id));
            }
            self->links_[id] = {sourceId, destinationId};
        }
    }

    static void onGlobalRemove(void *data, std::uint32_t id)
    {
        auto *self = static_cast<RegistrySnapshot *>(data);
        self->nodes_.erase(id);
        self->links_.erase(id);
    }

    static void onDone(void *data, std::uint32_t id, int sequence)
    {
        auto *self = static_cast<RegistrySnapshot *>(data);
        if (id == PW_ID_CORE && sequence == self->syncSequence_) {
            self->done_ = true;
            pw_thread_loop_signal(self->loop_, false);
        }
    }

    static void onError(void *data, std::uint32_t, int, int result, const char *message)
    {
        auto *self = static_cast<RegistrySnapshot *>(data);
        self->coreFailed_ = true;
        self->addIssue(QString("PipeWire registry inspection failed (%1): %2")
                           .arg(result)
                           .arg(message ? QString::fromUtf8(message) : QStringLiteral("unknown error")));
        pw_thread_loop_signal(self->loop_, false);
    }

    void waitFor(int sequence)
    {
        syncSequence_ = sequence;
        timespec deadline{};
        if (pw_thread_loop_get_time(loop_, &deadline, kSnapshotTimeoutNanoseconds) < 0) {
            addIssue("Could not establish a bounded PipeWire snapshot deadline.");
            return;
        }
        while (!done_ && !coreFailed_) {
            if (pw_thread_loop_timed_wait_full(loop_, &deadline) < 0) {
                addIssue("PipeWire registry snapshot timed out or was interrupted.");
                break;
            }
        }
    }

    void addIssue(const QString &issue)
    {
        if (!issues_.contains(issue)) {
            issues_.append(issue);
        }
    }

    RoutingGraph makeGraph()
    {
        RoutingGraph graph;
        graph.nodes.reserve(nodes_.size());
        for (const auto &[id, node] : nodes_) {
            graph.nodes.push_back({id, node.name, node.mediaClass});
        }
        graph.links.reserve(links_.size());
        for (const auto &[id, link] : links_) {
            graph.links.push_back({id, link.source, link.destination});
            if ((link.source && nodes_.find(*link.source) == nodes_.end())
                || (link.destination && nodes_.find(*link.destination) == nodes_.end())) {
                addIssue(QString("PipeWire link %1 refers to a node absent from this snapshot.").arg(id));
            }
        }
        if (!done_ && issues_.isEmpty()) {
            addIssue("PipeWire did not confirm completion of the registry snapshot.");
        }
        graph.issues = issues_;
        graph.complete = done_ && graph.issues.isEmpty();
        return graph;
    }

    pw_thread_loop *loop_ = nullptr;
    pw_context *context_ = nullptr;
    pw_core *core_ = nullptr;
    pw_registry *registry_ = nullptr;
    spa_hook coreHook_{};
    spa_hook registryHook_{};
    bool started_ = false;
    bool coreHookAdded_ = false;
    bool registryHookAdded_ = false;
    bool done_ = false;
    bool coreFailed_ = false;
    int syncSequence_ = -1;
    std::map<std::uint32_t, NodeRecord> nodes_;
    std::map<std::uint32_t, LinkRecord> links_;
    QStringList issues_;

    static constexpr pw_core_events coreEvents_{
        PW_VERSION_CORE_EVENTS,
        nullptr,
        &onDone,
        nullptr,
        &onError,
    };
    static constexpr pw_registry_events registryEvents_{
        PW_VERSION_REGISTRY_EVENTS,
        &onGlobal,
        &onGlobalRemove,
    };
};

constexpr pw_core_events RegistrySnapshot::coreEvents_;
constexpr pw_registry_events RegistrySnapshot::registryEvents_;
} // namespace

std::optional<RoutingGraph> PipeWireBackend::routingGraph(QString &error)
{
    error.clear();
    RegistrySnapshot snapshot;
    return snapshot.collect(error);
}
