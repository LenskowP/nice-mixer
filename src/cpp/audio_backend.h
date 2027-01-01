#pragma once

#include "routing_graph.h"
#include <QString>
#include <optional>

struct ChannelState {
    double volume;
    bool muted;
};

class AudioBackend {
public:
    virtual ~AudioBackend() = default;
    // Calls are serialized on a worker thread; the backend must outlive the window.
    virtual std::optional<ChannelState> state(const QString &name, QString &error) = 0;
    virtual bool setVolume(const QString &name, double volume, QString &error) = 0;
    virtual bool setMuted(const QString &name, bool muted, QString &error) = 0;
    virtual std::optional<RoutingGraph> routingGraph(QString &error) {
        error = "Routing graph inspection is not supported by this backend.";
        return std::nullopt;
    }
    virtual bool createVirtualSink(const QString &, QString &error) {
        error = "Virtual sinks are not supported by this backend.";
        return false;
    }
};
