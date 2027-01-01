#include "config.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>

std::optional<QVector<MixerGroup>> loadConfig(const QString &path, QString &error)
{
    error.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QString("Cannot open configuration %1: %2").arg(path, file.errorString());
        return std::nullopt;
    }

    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        error = QString("Invalid JSON configuration: %1").arg(parseError.errorString());
        return std::nullopt;
    }
    if (!document.isObject()) {
        error = "Configuration must be a JSON object.";
        return std::nullopt;
    }

    const auto groupsValue = document.object().value("groups");
    if (!groupsValue.isArray() || groupsValue.toArray().isEmpty()) {
        error = "Configuration must contain a non-empty groups array.";
        return std::nullopt;
    }

    QVector<MixerGroup> groups;
    QSet<QString> names;
    for (const auto &groupValue : groupsValue.toArray()) {
        const auto groupObject = groupValue.toObject();
        const auto groupName = groupObject.value("name").toString().trimmed();
        const auto channelsValue = groupObject.value("channels");
        if (!groupValue.isObject() || groupName.isEmpty() || !channelsValue.isArray()
            || channelsValue.toArray().isEmpty()) {
            error = "Each group needs a name and a non-empty channels array.";
            return std::nullopt;
        }
        MixerGroup group{groupName, {}};
        for (const auto &channelValue : channelsValue.toArray()) {
            const auto channelObject = channelValue.toObject();
            const auto name = channelObject.value("name").toString().trimmed();
            const auto label = channelObject.value("label").toString().trimmed();
            if (!channelValue.isObject() || name.isEmpty() || label.isEmpty()) {
                error = QString("Each channel in %1 needs a name and label.").arg(groupName);
                return std::nullopt;
            }
            if (names.contains(name)) {
                error = QString("Duplicate channel name: %1").arg(name);
                return std::nullopt;
            }
            names.insert(name);
            group.channels.append({name, label});
        }
        groups.append(group);
    }
    return groups;
}
