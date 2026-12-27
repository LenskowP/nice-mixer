# Linux backend manual validation

The refactor uses existing configured buses and does not create or rewire them.
Test on non-critical audio devices first. Note the original volume and mute
settings and restore them afterward.

## Read-only checks

Run from the repository root:

```sh
python3 main.py --backend mock --check
wpctl status -n
python3 main.py --backend wpctl --check
pactl info
pactl list short sinks
pactl list short sources
python main.py --backend pulse --check
```

For the last command, first activate the virtual environment containing
`pulsectl` (see README). Compare selectors to `config.toml`; the two backends
may expose different sets of nodes. Do not change production config to match
a backend until you have verified the devices are actually equivalent.

## UI smoke test

1. Launch `python3 main.py --backend mock` to verify layout and controls without
   touching system audio.
2. Launch `python3 main.py --backend wpctl`. Confirm all known configured
   channels are enabled and initial volume/mute values match the system.
3. Choose a test bus. Change its volume and toggle mute; compare with
   `wpctl get-volume <id>`. Check that other buses did not change.
4. Change that bus using another mixer; Nice Mixer should refresh within a few
   seconds when idle. Drag sliders rapidly and verify the UI remains responsive.
5. If possible, disconnect/reconnect a disposable test device. The slider
   should disable and re-enable without restarting the application.
6. Make a copy of config.toml with one non-existent selector and select it
   with `--config`. Verify other sliders remain usable.
7. Close Nice Mixer while idle and while dragging a slider; confirm there are
   no hangs or worker errors.
8. Repeat the same tests using `--backend pulse`. Compare with `pactl`.
   Restore original levels and mutes afterward.

## Known limitations and next steps

- Both Linux implementations currently expose devices, not application sessions
  or arbitrary graph links.
- Polling is a simple MVP sync mechanism. Event subscriptions would be a
  follow-up improvement, particularly for stream/device discovery.
- `wpctl` output is human-readable and version-dependent; a parsing failure
  should be logged instead of being silently interpreted as valid state.
- The PulseAudio compatibility backend is optional and has not yet been
  validated against the project's permanent virtual buses.
- Cross-platform abstractions and mock tests are in place; Windows/macOS real
  backends, packaged builds, and automatic stream routing are separate work.
