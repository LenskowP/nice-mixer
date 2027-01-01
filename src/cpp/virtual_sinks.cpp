#include <pipewire/pipewire.h>
#include <spa/utils/result.h>
#include "virtual_sinks.h"

#include <QRegularExpression>
#include <cerrno>
#include <cstring>
#include <map>
#include <array>
#include <set>
#include <vector>
#include <algorithm>
#include <mutex>

namespace {
QString property(const spa_dict *props, const char *key)
{
    const char *value = props ? spa_dict_lookup(props, key) : nullptr;
    return value ? QString::fromUtf8(value) : QString();
}
std::optional<uint32_t> objectId(const spa_dict *props, const char *key)
{
    bool ok = false;
    const auto id = property(props, key).toUInt(&ok);
    return ok && id != SPA_ID_INVALID ? std::optional<uint32_t>(id) : std::nullopt;
}
struct LoopLock {
    pw_thread_loop *loop;
    explicit LoopLock(pw_thread_loop *value) : loop(value) { pw_thread_loop_lock(loop); }
    ~LoopLock() { pw_thread_loop_unlock(loop); }
};
struct Node {
    QString name, label, mediaClass, serial;
};
struct Port {
    std::optional<uint32_t> node;
    QString direction, channel;
    bool monitor;
};
struct Link {
    std::optional<uint32_t> source, destination, output, input;
};
struct OwnedLink {
    pw_proxy *proxy = nullptr;
    spa_hook hook{};
    bool listening = false;
    pw_thread_loop *loop = nullptr;
    pw_link_state state = PW_LINK_STATE_INIT;
    uint32_t output = SPA_ID_INVALID, input = SPA_ID_INVALID;
    ~OwnedLink() {
        if (listening) spa_hook_remove(&hook);
        if (proxy) pw_proxy_destroy(proxy);
    }
    static void info(void *data, const pw_link_info *value) {
        auto *self = static_cast<OwnedLink *>(data);
        if (value->change_mask & PW_LINK_CHANGE_MASK_STATE) self->state = value->state;
        pw_thread_loop_signal(self->loop, false);
    }
};
struct Route {
    QString destination, sourceSerial, destinationSerial;
    uint32_t source = SPA_ID_INVALID, target = SPA_ID_INVALID;
    std::vector<std::unique_ptr<OwnedLink>> links;
};
}

struct VirtualSinks::Impl {
    pw_thread_loop *loop = nullptr;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_registry *registry = nullptr;
    spa_hook coreListener{};
    spa_hook registryListener{};
    std::map<uint32_t, Node> nodes;
    std::map<uint32_t, Port> ports;
    std::map<uint32_t, Link> links;
    std::map<QString, Route> routes;
    std::map<QString, QString> sourceSerials;
    std::map<QString, std::set<uint32_t>> unconfirmedLinks;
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
        routes.clear();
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
        if (!type) return;
        auto &self = *static_cast<Impl *>(data);
        if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
            self.nodes[id] = {property(props, PW_KEY_NODE_NAME),
                              property(props, PW_KEY_NODE_DESCRIPTION),
                              property(props, PW_KEY_MEDIA_CLASS),
                              property(props, PW_KEY_OBJECT_SERIAL)};
        } else if (std::strcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
            self.ports[id] = {objectId(props, PW_KEY_NODE_ID),
                              property(props, PW_KEY_PORT_DIRECTION),
                              property(props, PW_KEY_AUDIO_CHANNEL),
                              property(props, PW_KEY_PORT_MONITOR) == "true"};
        } else if (std::strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
            self.links[id] = {objectId(props, PW_KEY_LINK_OUTPUT_NODE),
                              objectId(props, PW_KEY_LINK_INPUT_NODE),
                              objectId(props, PW_KEY_LINK_OUTPUT_PORT),
                              objectId(props, PW_KEY_LINK_INPUT_PORT)};
        }
    }

    static void globalRemove(void *data, uint32_t id)
    {
        auto &self = *static_cast<Impl *>(data);
        self.nodes.erase(id);
        self.ports.erase(id);
        self.links.erase(id);
    }

    std::optional<uint32_t> uniqueSink(const QString &name, QString &message) const
    {
        std::optional<uint32_t> result;
        for (const auto &[id, node] : nodes) {
            if (node.name != name) continue;
            if (result || node.mediaClass != "Audio/Sink" || node.serial.isEmpty()) {
                message = "Ambiguous or invalid playback sink: " + name;
                return std::nullopt;
            }
            result = id;
        }
        if (!result) message = "Playback sink not found: " + name;
        return result;
    }

    std::optional<uint32_t> ownedSink(const QString &name, QString &message) const
    {
        auto it = created.find(name);
        auto serial = sourceSerials.find(name);
        if (it == created.end() || serial == sourceSerials.end()) {
            message = "Only temporary sinks created by Nice Mixer can be routed.";
            return std::nullopt;
        }
        const auto id = uniqueSink(name, message);
        if (!id || pw_proxy_get_bound_id(it->second) != *id || nodes.at(*id).serial != serial->second) {
            message = "Owned sink is missing or its identity has changed.";
            return std::nullopt;
        }
        return id;
    }

    std::optional<std::array<uint32_t, 2>> stereoPorts(uint32_t id, bool output, QString &message) const
    {
        std::array<uint32_t, 2> result{SPA_ID_INVALID, SPA_ID_INVALID};
        for (const auto &[portId, port] : ports) {
            if (port.node != id || port.direction != (output ? "out" : "in") ||
                (output && !port.monitor)) continue;
            int channel = port.channel == "FL" ? 0 : port.channel == "FR" ? 1 : -1;
            if (channel < 0 || result[channel] != SPA_ID_INVALID) {
                message = "Only unambiguous stereo FL/FR ports are supported.";
                return std::nullopt;
            }
            result[channel] = portId;
        }
        if (result[0] == SPA_ID_INVALID || result[1] == SPA_ID_INVALID) {
            message = "Stereo ports not ready or unavailable; refresh and try again.";
            return std::nullopt;
        }
        return result;
    }

    bool checkCycle(uint32_t source, uint32_t destination, QString &message) const
    {
        RoutingGraph graph;
        graph.complete = true;
        for (const auto &[id, node] : nodes)
            graph.nodes.push_back({id, node.name, node.mediaClass});
        for (const auto &[id, link] : links)
            graph.links.push_back({id, link.source, link.destination});
        switch (evaluatePotentialEdge(graph, source, destination)) {
        case RoutingCycleResult::Cycle:
            message = "Route would create a visible feedback loop.";
            return false;
        case RoutingCycleResult::Indeterminate:
            message = "Visible graph has unresolved nodes or links; refresh and try again.";
            return false;
        default: return true;
        }
    }

    bool validateRoute(const Route &route, QString &message) const
    {
        const auto source = nodes.find(route.source), target = nodes.find(route.target);
        if (source == nodes.end() || target == nodes.end() ||
            source->second.serial != route.sourceSerial ||
            target->second.serial != route.destinationSerial) {
            message = "Route endpoint disappeared or changed identity.";
            return false;
        }
        const auto selected = uniqueSink(route.destination, message);
        if (!selected || *selected != route.target) {
            message = "The selected output is no longer uniquely identifiable.";
            return false;
        }
        if (route.links.size() != 2) { message = "Incomplete stereo route."; return false; }
        for (const auto &owned : route.links) {
            const auto id = pw_proxy_get_bound_id(owned->proxy);
            const auto found = links.find(id);
            if (found == links.end() || found->second.source != route.source ||
                found->second.destination != route.target ||
                found->second.output != owned->output || found->second.input != owned->input ||
                owned->state < PW_LINK_STATE_PAUSED) {
                message = "An owned audio link was lost or failed to negotiate.";
                return false;
            }
        }
        return checkCycle(route.source, route.target, message);
    }

    bool clearRoute(const QString &source, QString &message)
    {
        const auto found = routes.find(source);
        if (found != routes.end()) {
            auto &ids = unconfirmedLinks[source];
            for (const auto &link : found->second.links) {
                const auto id = pw_proxy_get_bound_id(link->proxy);
                if (id != SPA_ID_INVALID) ids.insert(id);
            }
            // Destroy only our non-lingering proxies, never registry objects.
            routes.erase(found);
        }
        const auto pending = unconfirmedLinks.find(source);
        if (pending == unconfirmedLinks.end()) return true;
        if (broken || !sync(message) ||
            std::any_of(pending->second.begin(), pending->second.end(),
                        [&](auto id) { return links.count(id) != 0; })) {
            message = "Audio links released; disconnection could not be confirmed. " + message;
            return false;
        }
        unconfirmedLinks.erase(pending);
        return true;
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
        if (node.second.name == name) {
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
    const auto bound = pw_proxy_get_bound_id(proxy);
    const auto found = data.nodes.find(bound);
    if (found == data.nodes.end() || found->second.name != name || found->second.serial.isEmpty()) {
        error = "Could not confirm temporary sink identity.";
        pw_proxy_destroy(proxy);
        pw_thread_loop_unlock(data.loop);
        return false;
    }
    data.created.emplace(name, proxy);
    data.sourceSerials.emplace(name, found->second.serial);
    pw_thread_loop_unlock(data.loop);
    return true;
}

std::optional<QVector<PlaybackSink>> VirtualSinks::playbackSinks(QString &error)
{
    error.clear();
    if (!impl_) { error = "Create a temporary sink first."; return std::nullopt; }
    auto &data = *impl_;
    const LoopLock guard(data.loop);
    if (data.broken || !data.sync(error)) {
        if (error.isEmpty()) error = "PipeWire is disconnected.";
        return std::nullopt;
    }
    QVector<PlaybackSink> result;
    for (const auto &[id, node] : data.nodes) {
        QString ignored;
        if (node.mediaClass == "Audio/Sink" && !node.name.isEmpty() &&
            data.uniqueSink(node.name, ignored) == id) {
            result.append({node.name, node.label.isEmpty() ? node.name : node.label, node.serial});
        }
    }
    return result;
}

bool VirtualSinks::connectOutput(const QString &source, const PlaybackSink &destination, QString &error)
{
    error.clear();
    if (!impl_) { error = "Create a temporary sink first."; return false; }
    auto &data = *impl_;
    const LoopLock guard(data.loop);
    if (data.broken || !data.sync(error)) {
        if (error.isEmpty()) error = "PipeWire is disconnected.";
        return false;
    }
    if (data.routes.count(source) || data.unconfirmedLinks.count(source)) {
        error = "Disconnect the existing or unconfirmed route first.";
        return false;
    }
    const auto from = data.ownedSink(source, error);
    if (!from) return false;
    if (destination.identity.isEmpty()) {
        error = "Output identity is missing; refresh outputs and select again.";
        return false;
    }
    const auto to = data.uniqueSink(destination.name, error);
    if (to && data.nodes.at(*to).serial != destination.identity) {
        error = "Selected output has changed; refresh outputs and select again.";
        return false;
    }
    if (!to || !data.checkCycle(*from, *to, error)) return false;
    const auto outputs = data.stereoPorts(*from, true, error);
    if (!outputs) return false;
    const auto inputs = data.stereoPorts(*to, false, error);
    if (!inputs) return false;
    for (const auto &[id, link] : data.links) {
        if (link.source == *from && link.destination == *to) {
            error = "An existing connection already links these devices; it will not be modified.";
            return false;
        }
    }
    Route route{destination.name, data.nodes.at(*from).serial, destination.identity, *from, *to, {}};
    auto rollback = [&] {
        data.routes.emplace(source, std::move(route));
        QString rollbackError;
        if (!data.clearRoute(source, rollbackError))
            error += " " + rollbackError;
        return false;
    };
    for (size_t i = 0; i < 2; ++i) {
        auto link = std::make_unique<OwnedLink>();
        link->loop = data.loop;
        link->output = (*outputs)[i];
        link->input = (*inputs)[i];
        const auto outNode = QByteArray::number(*from), inNode = QByteArray::number(*to);
        const auto outPort = QByteArray::number(link->output), inPort = QByteArray::number(link->input);
        auto *props = pw_properties_new(PW_KEY_LINK_OUTPUT_NODE, outNode.constData(),
            PW_KEY_LINK_INPUT_NODE, inNode.constData(), PW_KEY_LINK_OUTPUT_PORT, outPort.constData(),
            PW_KEY_LINK_INPUT_PORT, inPort.constData(), PW_KEY_OBJECT_LINGER, "false", nullptr);
        if (!props) { error = "Could not allocate link properties."; return rollback(); }
        link->proxy = static_cast<pw_proxy *>(pw_core_create_object(data.core, "link-factory",
            PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0));
        pw_properties_free(props);
        if (!link->proxy) { error = "Could not create audio link."; return rollback(); }
        static const pw_link_events events = {PW_VERSION_LINK_EVENTS, OwnedLink::info};
        route.links.push_back(std::move(link));
        auto &owned = route.links.back();
        if (pw_link_add_listener(reinterpret_cast<pw_link *>(owned->proxy),
                                 &owned->hook, &events, owned.get()) < 0) {
            error = "Could not monitor audio link.";
            return rollback();
        }
        owned->listening = true;
    }
    if (!data.sync(error)) return rollback();
    // Wait for format negotiation, using the event loop rather than fixed sleeps.
    timespec deadline{};
    if (pw_thread_loop_get_time(data.loop, &deadline, 3LL * 1000000000) < 0) {
        error = "Could not set link negotiation timeout.";
        return rollback();
    }
    while (!data.broken && data.failure.isEmpty() &&
           std::any_of(route.links.begin(), route.links.end(), [](const auto &link) {
        return link->state >= PW_LINK_STATE_INIT && link->state < PW_LINK_STATE_PAUSED;
    })) {
        if (pw_thread_loop_timed_wait_full(data.loop, &deadline) < 0) {
            error = "Audio link negotiation timed out.";
            return rollback();
        }
    }
    if (data.broken || !data.failure.isEmpty()) {
        error = "PipeWire link negotiation failed: " + data.failure;
        return rollback();
    }
    if (!data.validateRoute(route, error)) return rollback();
    data.routes.emplace(source, std::move(route));
    return true;
}

bool VirtualSinks::disconnectOutput(const QString &source, QString &error)
{
    error.clear();
    if (!impl_ || !impl_->created.count(source)) {
        error = "Only owned temporary sinks can be disconnected.";
        return false;
    }
    auto &data = *impl_;
    const LoopLock guard(data.loop);
    return data.clearRoute(source, error);
}

std::optional<QString> VirtualSinks::outputRoute(const QString &source, QString &error)
{
    error.clear();
    if (!impl_) { error = "No temporary sink."; return std::nullopt; }
    auto &data = *impl_;
    const LoopLock guard(data.loop);
    if (data.unconfirmedLinks.count(source) && !data.clearRoute(source, error))
        return std::nullopt;
    const auto route = data.routes.find(source);
    if (data.broken || !data.sync(error) || !data.ownedSink(source, error) ||
        (route != data.routes.end() && !data.validateRoute(route->second, error))) {
        if (error.isEmpty()) error = "PipeWire disconnected.";
        QString rollbackError;
        if (!data.clearRoute(source, rollbackError)) error += " " + rollbackError;
        return std::nullopt;
    }
    return route == data.routes.end() ? QString() : route->second.destination;
}
