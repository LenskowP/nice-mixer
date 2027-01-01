# Temporary virtual-sink output routing: proposed design

Status: routing is not implemented. A read-only native graph snapshot and
visible-cycle evaluator now exist as development foundations; they are not yet
shown in the UI and do not establish that a live route is safe.

## Scope

On Linux, let a user explicitly connect a temporary stereo sink created by the
current Nice Mixer instance to one selected PipeWire playback sink. This is a
temporary connection, not an application-routing policy or persistent profile.
It does not change the default device, remove existing links, or reconnect
automatically. Windows and macOS remain unsupported.

Creating a route may immediately make existing audio audible at the destination.
The interface must identify both endpoints and require an explicit action; it
must not select or connect an output automatically. Warn that speaker output can
be captured by a microphone or other external signal path, creating feedback.
No graph-only check can rule out acoustic feedback or unreported internal paths.

## Interface and ownership

- Discover playback sinks through native PipeWire APIs on the backend worker;
  display a descriptive label and node name, without persisting transient IDs.
  Reject ambiguous names, disappeared nodes, and endpoints that cannot be
  identified unambiguously at the time of connection.
- Offer connect and disconnect controls only for virtual sinks owned by this
  application instance. Never remove links owned by another client. Show
  pending, connected, disconnected and error states separately; do not report
  requested state as confirmed state.
- Create non-lingering links from the virtual sink's stereo monitor output
  ports to the corresponding playback sink input ports. Match FL and FR by
  channel identity, not enumeration order; reject missing, duplicated or
  incompatible ports rather than guessing. Initially reject non-stereo
  layouts rather than silently dropping channels or performing downmixing.
- Retain ownership of each link proxy. A disconnect or orderly shutdown removes
  only owned links before releasing the temporary sink. Re-check the graph and
  link state after changes, including device removal. If the destination
  disappears, show a disconnected/error state; do not connect a replacement
  automatically.
- Preserve the existing serialized worker, bounded waits and shutdown rules.
  UI updates occur on the GUI thread. If the connection or a required link is
  lost, do not claim that the route remains connected.

## Feedback and partial-failure handling

Reject a route to the same node. Before creating links, inspect the current
graph and reject any route that would create a known cycle, including existing
links through other nodes. This check is necessarily conservative: if graph
visibility or node processing paths are insufficient to establish safety,
reject the route rather than assume it is safe. PipeWire or other clients may
change the graph concurrently, and external acoustic loops remain possible;
the UI warning is still required. Exact graph-check implementation and its
limitations must be reviewed before enabling live routing.

Creating two channel links is not an atomic operation: one channel may become
audible before the other succeeds. If either creation, negotiation, validation
or confirmation fails, remove all links created for that attempt and report
failure. Distinguish an unknown outcome (for example, timeout or lost server)
from a confirmed disconnect. Do not remove pre-existing links to recover.
If the graph changes while connecting, revalidate and roll back when safe
operation cannot be confirmed.

### Graph-check review: unresolved blocker

A conservative candidate check would treat every node as potentially connecting
any of its input ports to any of its output ports. Starting at the selected
destination, it would traverse every visible directed link and reject the route
if the temporary sink is reachable. It would also reject missing endpoints,
unresolved ports and an incomplete snapshot, then repeat validation after link
creation. The check must treat unknown node behavior as connected, not as an
absence of internal routing.

The implementation snapshots nodes and links visible to its PipeWire client,
then the pure evaluator detects cycles in that visible graph. A synchronized
registry snapshot does not prove that the client can see every link or internal
path, and other clients can alter the graph immediately after the snapshot.
Therefore `NoVisibleCycle` is diagnostic only and must not be used as approval
to create a route. Acoustic feedback is also outside the PipeWire graph. Do not
enable routing until the required visibility guarantees and acceptable behavior
under concurrent graph changes are reviewed, or the fail-closed safety
requirement is explicitly revised. Isolated tests can validate snapshot
collection and traversal, but cannot prove complete visibility in a user's
session.

## Verification plan

- Fake-backend UI tests cover explicit user actions, error reporting, pending
  state, unsupported platforms and close behavior.
- Extend the existing private PipeWire harness with null sinks only and no
  hardware monitoring. Verify stereo channel mapping, actual link state and
  audio flow, disconnect, ownership, teardown, destination removal, duplicate
  names, unavailable ports and rollback on partial failure.
- Verify pre-existing links are untouched and cycle attempts are rejected.
  Never substitute the live user session for the isolated harness.
- Any manual test that creates a live route requires separate approval, a
  clear warning about audible output and feedback, and a restoration plan.