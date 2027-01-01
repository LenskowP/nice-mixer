#include "routing_graph.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

RoutingCycleResult evaluatePotentialEdge(const RoutingGraph &graph,
                                         std::uint32_t sourceNodeId,
                                         std::uint32_t destinationNodeId)
{
    std::unordered_map<std::uint32_t, std::size_t> nodeIndexes;
    nodeIndexes.reserve(graph.nodes.size());
    for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
        if (!nodeIndexes.emplace(graph.nodes[index].id, index).second) {
            return RoutingCycleResult::Indeterminate;
        }
    }

    const auto source = nodeIndexes.find(sourceNodeId);
    const auto destination = nodeIndexes.find(destinationNodeId);
    if (source == nodeIndexes.end() || destination == nodeIndexes.end()) {
        return RoutingCycleResult::Indeterminate;
    }

    // A self-edge closes a cycle regardless of the graph's completeness.
    if (sourceNodeId == destinationNodeId) {
        return RoutingCycleResult::Cycle;
    }

    std::vector<std::vector<std::size_t>> adjacency(graph.nodes.size());
    std::unordered_set<std::uint32_t> linkIds;
    linkIds.reserve(graph.links.size());
    bool hasUnknownEndpoint = false;
    for (const auto &link : graph.links) {
        if (!linkIds.insert(link.id).second) {
            return RoutingCycleResult::Indeterminate;
        }
        if (!link.sourceNodeId || !link.destinationNodeId) {
            hasUnknownEndpoint = true;
            continue;
        }
        const auto from = nodeIndexes.find(*link.sourceNodeId);
        const auto to = nodeIndexes.find(*link.destinationNodeId);
        if (from == nodeIndexes.end() || to == nodeIndexes.end()) {
            hasUnknownEndpoint = true;
            continue;
        }
        adjacency[from->second].push_back(to->second);
    }

    // The prospective edge source -> destination creates a cycle exactly when
    // destination can already reach source in the visible graph.
    std::vector<std::size_t> pending{destination->second};
    std::unordered_set<std::size_t> visited;
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current).second) {
            continue;
        }
        if (current == source->second) {
            return RoutingCycleResult::Cycle;
        }
        pending.insert(pending.end(), adjacency[current].begin(), adjacency[current].end());
    }

    return graph.complete && graph.issues.isEmpty() && !hasUnknownEndpoint
        ? RoutingCycleResult::NoVisibleCycle
        : RoutingCycleResult::Indeterminate;
}
