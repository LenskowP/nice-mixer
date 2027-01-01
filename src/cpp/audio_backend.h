#pragma once

#include "routing_graph.h"
#include <QString>
#include <QVector>
#include <optional>

struct ChannelState {
    double volume;
    bool muted;
};

struct PlaybackSink {
    QString name;
    QString label;
    // Opaque, session-local identity; never persist as a device selector.
    QString identity;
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
    virtual std::optional<QVector<PlaybackSink>> playbackSinks(QString &error) {
        error = "Output routing is not supported by this backend.";
        return std::nullopt;
    }
    virtual bool connectOutput(const QString &, const PlaybackSink &, QString &error) {
        error = "Output routing is not supported by this backend.";
        return false;
    }
    virtual bool disconnectOutput(const QString &, QString &error) {
        error = "Output routing is not supported by this backend.";
        return false;
    }
    // An empty destination means disconnected; nullopt means unknown/error.
    virtual std::optional<QString> outputRoute(const QString &, QString &error) {
        error = "Output routing is not supported by this backend.";
        return std::nullopt;
    }
    virtual bool createVirtualSink(const QString &, QString &error) {
        error = "Virtual sinks are not supported by this backend.";
        return false;
    }
};
