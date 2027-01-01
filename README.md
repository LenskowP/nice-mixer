# Nice Mixer

![Original mixer prototype](docs/mixer-1.png)

Nice Mixer is an early-stage mixer intended to manage virtual audio devices,
routing, and effects across Linux, Windows, and macOS.

## Conversion status

The C++/Qt application is an initial translation of the original mixer, not yet
a cross-platform audio engine. On Linux it controls the volume and mute state of configured,
existing PipeWire sinks and sources through WirePlumber's native mixer API. It can
also create temporary stereo virtual sinks and explicitly route them to one
selected stereo playback sink on Linux. It does not route arbitrary applications
or apply effects. Channel volume and mute state are refreshed automatically,
including changes made by other applications. Volumes above 100% are displayed
but cannot be set by the current slider.

Windows and macOS audio backends are not implemented. Device creation and
routing will require platform-specific integrations. The previous Python/GTK
prototype remains in `src/` for reference; its incomplete WirePlumber backend
is not used by the C++ application.

## Build and run

Requirements: a C++17 compiler, CMake 3.21+, Qt 6 Core, Widgets and Concurrent;
Qt 6 Test is also needed when building tests. The Linux backend requires the
WirePlumber 0.5 development library and its mixer-api module, and a running
PipeWire session; PipeWire development files are also needed to build.

On Debian-based systems the build dependencies include `cmake`, `g++`, and
`qt6-base-dev`, `pkg-config`, `libpipewire-0.3-dev`, and
`libwireplumber-0.5-dev`. The application
does not require `wpctl` or `pw-dump` at runtime.

For local development, the root launcher builds, tests, and runs the mixer in
one command:

```bash
./run.sh
```

On first launch it creates a user configuration from the example without
overwriting existing settings. Edit the channel names to match your device names
(`wpctl status -n`). To create the configuration before launching, use
`./run.sh --init-config`.

Other options: `./run.sh --test-only` to build and test without opening the GUI,
`./run.sh --build-only` to compile only, `./run.sh --skip-tests` for a quick
build and launch, and `./run.sh --config path/to/mixer.json` to use another
configuration. A failed build or test stops the launcher before opening the mixer.

The manual equivalent is:

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/nice-mixer config/mixer.example.json
```

The example names must match your PipeWire `node.name` values. Copy and edit
the example to configure your own channels. With no command-line argument,
the application reads `~/.config/nice-mixer/mixer.json` on Linux. An explicit
configuration path may be passed as the first argument:

```bash
./build/nice-mixer /path/to/mixer.json
```

Each group has a `name` and a list of channels, each with a PipeWire node
`name` and display `label`. Node names must be unique. If a node is missing,
the slider is disabled and the error is displayed. The mixer retries it
automatically, or immediately when its Refresh button is clicked.

To create a virtual sink, enter a unique name and click **Create temporary
sink**. Names must start with an ASCII letter or digit and contain at most 64
letters, digits, dots, underscores or hyphens. It appears in the mixer and
other audio applications until Nice Mixer exits. It starts disconnected.
Creating a sink can still affect system default-device selection according to
the session manager's policy; the application does not change the default itself.

For a temporary sink, click **Refresh outputs**, choose an output by name, then
click **Connect output**. The destination must expose unambiguous stereo FL/FR
input ports. **Disconnect output** removes only Nice Mixer's own links, and
closing the application releases its temporary links and sinks.
If the selected output is replaced before connection, refresh outputs and
select it again; its session-local identity is not saved.

**Audio warning:** connecting may immediately make audio audible. Keep playback
levels low and check physical/software feedback paths. Nice Mixer rejects known
visible graph cycles and monitors its connections, but cannot guarantee that
feedback or concurrent graph changes will be prevented. It never reconnects
automatically or changes default routing policy.

The C++ application uses JSON rather than the prototype's TOML configuration.
Existing TOML settings must currently be copied to the JSON format manually.
The GTK CSS themes are not compatible with Qt and are not yet translated.

For an optional read-only integration test against a running PipeWire session:

```bash
NICE_MIXER_TEST_NODE=master_mix ctest --test-dir build --output-on-failure
```

Use the name of an existing sink or source instead of `master_mix`. The regular
tests use fake backends, plus an isolated PipeWire session when Python 3,
`dbus-run-session`, `pipewire`, `wireplumber`, `pw-cli`, `pw-dump`, `pw-cat`,
and `wpctl` are available. The isolated test disables hardware monitoring and
uses only temporary null sinks, including synthetic stereo sample playback and monitor capture.

## Architecture and roadmap

The mixer UI depends on a small audio-backend interface. The Linux backend
uses WirePlumber's object manager and mixer API, including its cubic volume
scale. Each operation opens a connection on a worker thread, so it does not
block the interface. A successful write means the request was synchronized
with PipeWire; devices can apply it asynchronously. Background polling reads
one configured or temporary channel every two seconds in rotation, skipping
busy periods and active slider drags. Consequently, updates may take longer
with many channels or a slow backend; Refresh requests a read immediately.
This detects state and availability changes for configured nodes, not discovery
of unconfigured devices. The window cannot close while an audio change is
pending, and closing can wait for an in-progress read to finish. This is not a
real-time audio engine.

Temporary output routing uses a persistent native PipeWire connection to own
non-lingering link proxies and observe nodes, ports and links. The visible-cycle
evaluator is a safeguard, not a proof that all feedback paths are absent.
Route status checks share the asynchronous round-robin refresh scheduler, so
detection is not instantaneous. See
[docs/temporary-output-routing.md](docs/temporary-output-routing.md) for the
approved scope, limitations and verification.

Next steps include arbitrary application routing, a real-time mixing/effects
engine and Windows and macOS backends. Platform
capabilities, driver installation, signing, audio clock drift and plug-in
licensing need separate design and validation.

Other ideas from the original prototype include application
routing, persistent profiles, meters, keyboard shortcuts, system tray support,
and MIDI controller support.

## License

This project is licensed under the GNU General Public License.
