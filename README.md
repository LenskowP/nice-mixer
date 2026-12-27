# Nice Mixer

![Mixer Image](preview/mixer-1.png)

A lightweight desktop mixer for controlling audio devices and virtual audio buses.
Nice Mixer currently targets Linux, with a platform-independent audio interface
designed to support Windows and macOS in future releases.

It is a control surface for an existing audio setup, not an audio driver or
standalone audio processing/routing engine.

## Current features

- GTK4 interface with configurable Mix, Outputs and Inputs sections.
- Device volume and mute controls (0–100%).
- Automatic state refresh, including changes made outside Nice Mixer.
- Graceful handling of missing or disconnected configured devices.
- TOML configuration, CSS themes and logging.
- Three selectable audio backends, with no platform-specific audio calls in the
  mixer widgets.

| Backend | Platform | Purpose |
| --- | --- | --- |
| `wpctl` | Linux with PipeWire/WirePlumber | Default; preserves the existing workflow |
| `pulse` | Linux with PulseAudio or pipewire-pulse | Optional, experimental libpulse implementation |
| `mock` | Any supported Python/GTK platform | Development and testing without controlling system audio |

Windows and macOS **native audio support is not yet implemented**. The mock
backend works headlessly without GTK; GTK installations are platform-specific.
The existing virtual buses must still be created outside Nice Mixer.

## Installation (Debian, Ubuntu, Linux Mint)

Requires Python 3.12+, GTK4 via PyGObject, and a running PipeWire/WirePlumber
session for the default backend.

```sh
git clone https://github.com/LenskowP/nice-mixer.git
cd nice-mixer
sudo apt install python3-gi gir1.2-gtk-4.0 wireplumber
python3 main.py
```

Use the system Python with the distribution's GTK bindings. To try the optional
PulseAudio-compatible backend without installing anything into the system
Python environment:

```sh
sudo apt install python3-venv libpulse0
python3 -m venv --system-site-packages .venv
. .venv/bin/activate
python -m pip install -r requirements-pulse.txt
python main.py --backend pulse --check
python main.py --backend pulse
```

The pulse backend requires a running PulseAudio server or PipeWire's
`pipewire-pulse` compatibility server. It is not a native PipeWire graph API.
Some PipeWire nodes that are visible to `wpctl` may not be visible to libpulse.

## Configuration

Edit `config.toml`. The existing device names are example virtual buses from
the original streaming setup, so change them to match your audio system.

```toml
[devices]
master_node = { name = "master_mix", nice_name = "Master" }
stream_node = { name = "stream_mix", nice_name = "Stream" }
in_nodes = [{ name = "mic_sink", nice_name = "Mic" }]
out_nodes = [{ name = "game_sink", nice_name = "Game" }]

[audio]
backend = "wpctl"

[customization]
theme = "dark"
```

- `name` is the backend's device selector (usually the PipeWire `node.name`
  or PulseAudio sink/source name), **not** the transient numeric device ID.
- `nice_name` is the label shown under its slider.
- The Mix, Outputs and Inputs groups are presentation labels, not restrictions
  on a device's actual capture/playback direction.
- Older config files without `[audio]` and `[customization]` continue to work.
- Theme files are loaded from `themes/<theme>.css`. If the selected CSS file is
  missing, the app logs a warning and falls back to the dark theme (or GTK
  defaults if it is also missing). The legacy `[theme]` color fields are not used
  by the CSS loader.
- Missing or ambiguous device names disable their individual controls instead
  of terminating the app.

List backend-visible devices and check the configuration without opening the
GUI. This command does not change audio settings:

```sh
python3 main.py --check
python3 main.py --backend pulse --check
```

The check returns exit code 0 when all configured devices are found, 1 on a
missing device/backend failure, and 2 for invalid configuration or selection.

Other useful commands:

```sh
python3 main.py --backend mock        # Use fake devices; no audio server needed
python3 main.py --backend mock --check
python3 main.py --config /path/to/config.toml --debug
```

## Development

```text
main.py                  CLI and application entry point
nice_mixer/
  config.py              Configuration validation
  audio/
    models.py            Shared device and state models
    backend.py           Abstract backend contract and capabilities
    manager.py           Connection lifecycle and configured device resolution
    factory.py           Lazy backend selection
    backends/
      wpctl.py           Linux fallback using WirePlumber's CLI
      pulse.py           Optional Linux libpulse backend
      mock.py            In-memory implementation for testing
  ui/
    application.py       GTK application and themes
    window.py            Layout and asynchronous audio worker
    slider.py            Presentation and control callbacks
tests/                   Dependency-free unit tests
```

All backend calls are synchronous and must run on the same serialized worker.
The GTK window dispatches them off its main loop, coalesces slider changes, and
polls state once per second when idle. Backend-specific APIs and runtime device
IDs stay outside widgets and configuration.

Volume writes use the common 0–100% range. Existing volumes above 100% are
displayed at the slider maximum without being automatically written back.
Because Linux devices can be removed or recreated dynamically, each backend
checks a fresh identity before writes; numeric ID changes between lookup and
a native operation cannot be completely eliminated by a CLI wrapper.

Run the tests from the repository root, without GTK or a live audio server:

```sh
python3 -m unittest discover -s tests -v
python3 -m compileall -q main.py nice_mixer
python3 main.py --backend mock --check
```

The automated tests simulate `wpctl` and libpulse responses. They do not prove
that the actual system daemon or GTK UI works on a particular desktop. See
[manual validation](docs/manual-testing.md) for real-system testing.

## Roadmap

- [x] Backend abstraction, mock backend and headless diagnostics
- [x] Existing `wpctl` backend, volume and mute controls
- [x] Optional libpulse backend implementation (real-system validation pending)
- [ ] Automatic device/stream discovery in the UI
- [ ] Default output switching and application routing
- [ ] Persistent application routing and volume profiles
- [ ] Peak/VU meters and optional native PipeWire graph integration
- [ ] Cross-platform GUI evaluation and Windows backend prototype
- [ ] macOS backend feasibility and packaging
- [ ] Independent stream and monitor mixes where supported

The native PipeWire API will be used where it provides capabilities unavailable
through the higher-level backend. Platform support should be capability-driven
rather than require full routing parity on every desktop.

## License

GNU General Public License. See [LICENSE](LICENSE).
