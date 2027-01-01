#include <pipewire/pipewire.h>
#include <spa/utils/result.h>
#include "virtual_sinks.h"

#include <QRegularExpression>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>

struct VirtualSinks::Impl {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook coreListener{};
    spa_hook registryListener{};
    std::map<uint32_t, QString> nodes;
    std::map<QString, pw_proxy *> created;
    int completed = -1;
    QString failure;
    bool broken = false;
    bool started = false;

    ~Impl()
    {
        if (started) {
            pw_thread_loop_stop(loop);
        }
        for (const auto &entry : created) {
            pw_proxy_destroy(entry.second);
        }
        if (registry) {
            spa_hook_remove(&registryListener);
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
        }
        if (core) {
            spa_hook_remove(&coreListener);
            pw_core_disconnect(core);
        }
        if (context) {
            pw_context_destroy(context);
        }
        if (loop) {
            pw_thread_loop_destroy(loop);
        }
    }

    static void done(void *data, uint32_t id, int seq)
    {
        auto *self = static_cast<Impl *>(data);
        if (id == PW_ID_CORE) {
            self->completed = seq;
            pw_thread_loop_signal(self->loop, false);
        }
    }

    static void error(void *data, uint32_t id, int, int res, const char *message)
    {
        auto *self = static_cast<Impl *>(data);
        self->failure = QString::fromUtf8(message ? message : spa_strerror(res));
        if (id == PW_ID_CORE || res == -EPIPE) {
            self->broken = true;
        }
        pw_thread_loop_signal(self->loop, false);
    }

    static void global(void *data, uint32_t id, uint32_t, const char *type,
                       uint32_t, const spa_dict *props)
    {
        if (std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0 || !props) {
            return;
        }
        const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
        if (name) {
            static_cast<Impl *>(data)->nodes[id] = QString::fromUtf8(name);
        }
    }

    static void globalRemove(void *data, uint32_t id)
    {
        static_cast<Impl *>(data)->nodes.erase(id);
    }

    bool sync(QString &message)
    {
        failure.clear();
        const int seq = pw_core_sync(core, PW_ID_CORE, 0);
        if (seq < 0) {
            message = QString("PipeWire sync failed: %1").arg(QString::fromUtf8(spa_strerror(seq)));
            return false;
        }
        timespec deadline{};
        const int timeResult = pw_thread_loop_get_time(loop, &deadline, 8LL * 1000000000);
        if (timeResult < 0) {
            message = QString("Could not set PipeWire timeout: %1")
                          .arg(QString::fromUtf8(spa_strerror(timeResult)));
            return false;
        }
        while (completed != seq && failure.isEmpty()) {
            if (pw_thread_loop_timed_wait_full(loop, &deadline) < 0) {
                message = "PipeWire operation timed out.";
                return false;
            }
        }
        if (!failure.isEmpty()) {
            message = QString("PipeWire error: %1").arg(failure);
            return false;
        }
        return true;
    }

    bool initialize(QString &message)
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { pw_init(nullptr, nullptr); });
        loop = pw_thread_loop_new("nice-mixer-sinks", nullptr);
        if (!loop) {
            message = "Could not create PipeWire event loop.";
            return false;
        }
        context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
        if (!context || !(core = pw_context_connect(context, nullptr, 0))) {
            message = "Could not connect to PipeWire.";
            return false;
        }
        static const pw_core_events coreEvents = [] {
            pw_core_events events{};
            events.version = PW_VERSION_CORE_EVENTS;
            events.done = done;
            events.error = error;
            return events;
        }();
        pw_core_add_listener(core, &coreListener, &coreEvents, this);
        registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
        if (!registry) {
            message = "Could not access the PipeWire registry.";
            return false;
        }
        static const pw_registry_events registryEvents = [] {
            pw_registry_events events{};
            events.version = PW_VERSION_REGISTRY_EVENTS;
            events.global = global;
            events.global_remove = globalRemove;
            return events;
        }();
        pw_registry_add_listener(registry, &registryListener, &registryEvents, this);
        if (pw_thread_loop_start(loop) < 0) {
            message = "Could not start PipeWire event loop.";
            return false;
        }
        started = true;
        return true;
    }
};

VirtualSinks::VirtualSinks() = default;
VirtualSinks::~VirtualSinks() = default;

bool VirtualSinks::create(const QString &name, QString &error)
{
    error.clear();
    static const QRegularExpression allowed("\\A[A-Za-z0-9][A-Za-z0-9_.-]{0,63}\\z");
    if (!allowed.match(name).hasMatch()) {
        error = "Use 1-64 letters, numbers, '.', '_' or '-' for the device name, starting with a letter or number.";
        return false;
    }
    if (!impl_) {
        auto candidate = std::make_unique<Impl>();
        if (!candidate->initialize(error)) {
            return false;
        }
        impl_ = std::move(candidate);
    }
    auto &data = *impl_;
    pw_thread_loop_lock(data.loop);
    if (data.broken) {
        error = "PipeWire disconnected; restart Nice Mixer to create devices.";
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    if (!data.sync(error)) {
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    if (data.created.find(name) != data.created.end()) {
        error = QString("A temporary sink named %1 was already created in this session.").arg(name);
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    for (const auto &node : data.nodes) {
        if (node.second == name) {
            error = QString("A PipeWire node named %1 already exists.").arg(name);
            pw_thread_loop_unlock(data.loop);
            return false;
        }
    }
    const QByteArray utf8 = name.toUtf8();
    pw_properties *props = pw_properties_new(
        PW_KEY_FACTORY_NAME, "support.null-audio-sink",
        PW_KEY_NODE_NAME, utf8.constData(),
        PW_KEY_NODE_DESCRIPTION, utf8.constData(),
        PW_KEY_MEDIA_CLASS, "Audio/Sink",
        PW_KEY_NODE_VIRTUAL, "true",
        PW_KEY_NODE_AUTOCONNECT, "false",
        PW_KEY_PRIORITY_SESSION, "0",
        PW_KEY_OBJECT_LINGER, "false",
        "audio.position", "[ FL FR ]",
        nullptr);
    if (!props) {
        error = "Could not allocate virtual sink properties.";
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    auto *proxy = static_cast<pw_proxy *>(pw_core_create_object(
        data.core, "adapter", PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, &props->dict, 0));
    pw_properties_free(props);
    if (!proxy) {
        error = "Could not create the virtual sink.";
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    if (!data.sync(error) || pw_proxy_get_bound_id(proxy) == SPA_ID_INVALID) {
        if (error.isEmpty()) {
            error = "PipeWire did not bind the virtual sink.";
        }
        pw_proxy_destroy(proxy);
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    data.created.emplace(name, proxy);
    pw_thread_loop_unlock(data.loop);
    return true;
}
