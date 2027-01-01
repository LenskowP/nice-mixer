#pragma once

#include "audio_backend.h"
#include <memory>

class VirtualSinks;

class PipeWireBackend final : public AudioBackend {
public:
    PipeWireBackend();
    ~PipeWireBackend() override;
    std::optional<ChannelState> state(const QString &name, QString &error) override;
    bool setVolume(const QString &name, double volume, QString &error) override;
    bool setMuted(const QString &name, bool muted, QString &error) override;
    std::optional<RoutingGraph> routingGraph(QString &error) override;
    bool createVirtualSink(const QString &name, QString &error) override;

private:
    std::unique_ptr<VirtualSinks> virtualSinks_;
};
