#pragma once

#include "audio_backend.h"
#include <memory>

class VirtualSinks {
public:
    VirtualSinks();
    ~VirtualSinks();
    bool create(const QString &name, QString &error);
    std::optional<QVector<PlaybackSink>> playbackSinks(QString &error);
    bool connectOutput(const QString &source, const PlaybackSink &destination, QString &error);
    bool disconnectOutput(const QString &source, QString &error);
    std::optional<QString> outputRoute(const QString &source, QString &error);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
