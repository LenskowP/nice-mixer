#pragma once

#include <QString>
#include <QStringList>
#include <cstdint>
#include <optional>
#include <vector>

// IDs are transient PipeWire registry IDs, meaningful only inside one snapshot.
struct RoutingNode {
    std::uint32_t id = 0;
    QString name;
    QString mediaClass;
};

// Missing endpoints are retained as malformed, unresolved link records.
struct RoutingLink {
    std::uint32_t id = 0;
    std::optional<std::uint32_t> sourceNodeId;
    std::optional<std::uint32_t> destinationNodeId;
};

struct RoutingGraph {
    std::vector<RoutingNode> nodes;
    std::vector<RoutingLink> links;
    // Completeness describes the synchronized registry view only. PipeWire
    // visibility permissions can hide objects, so this is never global proof.
    bool complete = false;
    QStringList issues;
};

enum class RoutingCycleResult {
    Cycle,
    NoVisibleCycle,
    Indeterminate,
};

// Evaluates a prospective source -> destination edge over visible links.
// Each node is conservatively treated as internally connecting all ports.
// NoVisibleCycle applies only to a complete snapshot and is not a safety proof.
RoutingCycleResult evaluatePotentialEdge(const RoutingGraph &graph,
                                         std::uint32_t sourceNodeId,
                                         std::uint32_t destinationNodeId);
