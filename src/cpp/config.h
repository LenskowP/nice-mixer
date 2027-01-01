#pragma once

#include <QString>
#include <QVector>
#include <optional>

struct MixerChannel {
    QString name;
    QString label;
};

struct MixerGroup {
    QString name;
    QVector<MixerChannel> channels;
};

std::optional<QVector<MixerGroup>> loadConfig(const QString &path, QString &error);
