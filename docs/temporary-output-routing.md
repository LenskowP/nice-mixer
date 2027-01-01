# Temporary virtual-sink output routing

Status: initial Linux implementation. The revised design was approved on
2 January 2027: safeguards reduce risk, rather than guarantee the absence of
feedback. The app implements explicit stereo output connections for temporary
sinks it owns. No live hardware route was created during development testing.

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
  identified unambiguously at the time of connection. Carry the selected
  output's session-local object serial from discovery to connection and reject
  a same-named replacement; require refresh and a new explicit selection.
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
links through other nodes. This check is conservative over the client-visible graph: reject known cycles,
missing or ambiguous endpoints, unresolved visible links, and unavailable or
incompatible ports. Absence of a visible cycle is not proof that a route is safe.
The user must explicitly choose an output and click Connect output after seeing
the warning that audio may become audible and physical/software feedback is
possible. Never connect or reconnect automatically.

Creating two channel links is not atomic: one channel may become audible before
the other succeeds. If creation, negotiation, validation or confirmation fails,
release all owned link proxies from that attempt and report failure. Distinguish
unconfirmed disconnection (timeout, lost server, or link still visible) from a
confirmed disconnect. Do not remove existing links owned by others. Block
reconnection while a prior teardown is unconfirmed.

The same native client collects the visible registry graph, maps FL/FR monitor
ports to FL/FR input ports, and retains ownership of non-lingering link proxies.
It validates endpoint identity (object serial), link identities and negotiated
states after creation. The existing serialized round-robin background scheduler
checks active or unconfirmed routes; it rolls back when a link or endpoint is
lost or a visible cycle appears. Detection can be delayed by busy operations or
multiple channels, and is not a real-time feedback protection system.

### Review findings and approved decision

The following are API-level observations, not a proof about a particular
session's configuration:

- PipeWire's [registry documentation](https://docs.pipewire.org/group__pw__registry.html)
  describes `pw_core_sync()` as marking the end of the initial registry event
  burst. The [core documentation](https://docs.pipewire.org/group__pw__core.html)
  describes it as an ordering barrier for earlier methods and resulting events,
  not as a graph lock or an atomic check-and-create operation.
- [PipeWire access control](https://docs.pipewire.org/page_access.html) makes
  registry visibility dependent on per-client object permissions, which the
  session manager can change. WirePlumber's
  [access configuration](https://pipewire.pages.freedesktop.org/wireplumber/daemon/configuration/access.html)
  describes per-object and dynamic rules. A successful registry roundtrip, a
  visible endpoint, or permission to create a link does not establish that all
  potentially relevant links and nodes are visible. Current upstream
  documentation describes mechanisms, not a guarantee for every deployed
  PipeWire/WirePlumber version and policy.
- In the current implementation, `RoutingGraph::complete` means the initial
  client-visible snapshot finished without a detected issue. The snapshot is
  copied under the PipeWire thread-loop lock, which protects local collection;
  it does not prevent server-side or other clients' graph changes. The
  evaluator models visible node-to-node links conservatively, but neither
  hidden links nor external or unreported internal paths can be inferred from
  an empty result.

For example, another client could add a return path after our check but before
or after the proposed links become active. Rechecking or monitoring the graph
can detect some changes and support rollback, but cannot eliminate that window:
audio might already have flowed, and a hidden path may never be reported.
Rollback also cannot promise a confirmed disconnect after a server loss or
timeout. A second channel link is not an atomic commit of the first.

**Approved decision:** retain practical risk-reduction controls instead of
requiring an impossible-to-establish universal fail-closed guarantee. No
override is provided for an indeterminate visible graph. Absolute graph
visibility, acoustic isolation, and race-free operation are not claimed.
Do not alter host permissions or session manager configuration to obtain
visibility as part of normal operation or automated tests.

## Verification plan

- Fake-backend UI tests cover explicit user actions, error reporting, pending
  state, unsupported platforms and close behavior.
- Private PipeWire harness tests use null sinks only and no hardware monitoring.
  The routing regression checks explicit selection, ownership, stereo link
  creation, synthetic stereo sample playback and capture, disconnect, lifecycle,
  self/return-cycle rejection, duplicate names, missing and replaced targets, loss of one
  channel link and destination removal. The remaining link is rolled back
  when status is checked.
- Partial creation failure and server loss must remain error/unknown outcomes;
  these failure modes are not exhaustively simulated by the current tests.
- Verify pre-existing links are untouched and cycle attempts are rejected.
  Never substitute the live user session for the isolated harness.
- Any manual test that creates a live route requires separate approval, a
  clear warning about audible output and feedback, and a restoration plan.