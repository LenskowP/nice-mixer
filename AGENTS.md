# Nice Mixer

## Project context

- Repository: `LenskowP/nice-mixer`. Development target: a cross-platform desktop audio mixer for Linux, Windows and macOS.
- The current C++/Qt conversion is on `conversion/cpp-qt`. Use C++17, Qt 6 (Core, Widgets, Concurrent, Test) and CMake 3.21+ when working on this implementation.
- Linux uses PipeWire and WirePlumber 0.5 via their native libraries. Windows and macOS backends are not implemented. Do not describe planned features as available.
- Older Python/GTK and Rust implementations are reference material, not alternative active implementations to maintain. Check the branch first; do not mix the conversion with legacy branches or silently switch languages/frameworks.
- Read the README and relevant issue before editing. Keep detailed design decisions and platform-specific limitations in documentation rather than growing this file.

## Architecture

- `src/cpp/main.cpp`: application entry point, platform selection and configuration loading.
- `src/cpp/audio_backend.h`: common backend interface and channel state.
- `src/cpp/config.*`: configuration parsing and validation.
- `src/cpp/mixer_window.*`: Qt mixer interface and asynchronous backend operations.
- `src/cpp/pipewire_backend.*`: Linux device discovery, volume and mute via WirePlumber.
- `src/cpp/virtual_sinks.*`: temporary PipeWire virtual sink lifecycle.
- `config/mixer.example.json`: example configuration. Personal configurations belong outside Git.
- `tests/mixer_tests.cpp` and `tests/isolated_pipewire.py`: Qt tests, fake backend and isolated Linux integration tests.

## Development conventions

- Keep each task focused on one objective. Inspect relevant files first; batch independent reads. Avoid broad scans, large rewrites and unnecessary dependencies.
- Keep UI, configuration, platform-independent audio state and OS-specific audio operations separate. Use the backend interface rather than putting native audio calls in widgets.
- Preserve cross-platform compilation. Keep platform headers, libraries and CMake dependencies behind appropriate platform boundaries. Represent unsupported capabilities explicitly instead of returning fake success.
- Prefer native audio APIs over parsing command-line output. Diagnostic CLI utilities are acceptable for development and testing, not required runtime dependencies.
- Follow existing C++/Qt conventions. Use RAII and clear ownership for native objects, signal connections, threads and resources. Keep error handling explicit.
- Keep hardware operations off the GUI thread; marshal UI updates safely. Preserve serialized backend access, bounded waits and safe shutdown. Never block the UI with long audio operations.
- Distinguish requested state from confirmed device state. Handle missing, duplicate and disconnected devices, backend errors, hotplug and changing default devices. Do not persist transient PipeWire object IDs as stable identifiers.
- Preserve volume/mute semantics, including the WirePlumber cubic scale and existing handling of values above 100%. Validate configuration and user input; avoid silent resets or incompatible format changes.
- If real-time processing is introduced, isolate it from the UI and control path. Avoid allocations, blocking locks, filesystem access and logging in real-time audio callbacks.
- Keep the README and configuration examples current. Preserve the GPL licence and verify dependency/asset licensing before introducing third-party code or DSP libraries.

## Audio safety and host integration

- Do not change the user's live audio routing, defaults, device profiles, virtual devices, stream volumes or microphone mute state during automated tests.
- Never restart or replace the user's PipeWire/WirePlumber services, install system packages, change permissions or edit host configuration without approval.
- Use fake backends and a private PipeWire session for tests that modify audio state. Do not enable physical hardware monitoring in that session.
- Treat virtual devices as temporary unless persistence is explicitly implemented. Track ownership, handle name collisions and remove only devices/links created by Nice Mixer.
- Keep audio routing and effects platform-specific where needed. Driver installation, persistent system integration, routing policy, feedback prevention and platform signing need separate design and review.
- Request approval for manual live-audio write tests. Prefer read-only checks and test sinks; document any expected disruption and restore prior state afterwards.

## Decision-making and development tooling

Pause the affected work and ask the user if requirements are ambiguous, a design problem or better approach materially changes scope, a reusable tool could save substantial work, or continuing risks data loss, broken audio routing or significant rework. Present concise options and a recommendation; wait for the decision. Resolve minor implementation choices independently.

Suggest reusable developer tools where appropriate, such as:

- A mock audio-device and routing graph simulator.
- A visual device/route inspector with capability and connection diagnostics.
- A mixer layout/configuration editor and validator.
- A private audio test-session launcher or repeatable integration-test harness.

Reuse the real backend interface and configuration format. Keep diagnostics separate from normal operation and avoid collecting private device/application details unnecessarily. Do not expand scope without approval.

## Build and verification

Run from the C++/Qt project root:

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build -R '^mixer_tests$' --output-on-failure --timeout 60
ctest --test-dir build --output-on-failure --timeout 90
```

- Qt 6 Test is required for tests; Linux builds also require PipeWire and WirePlumber 0.5 development libraries. Consult the README for dependencies.
- Reproduce bugs before fixing them. Add a regression test through the affected interface when practical; verify the failing and passing behaviour.
- Use the fake backend for UI, configuration and failure-path tests. The CMake-registered `isolated_pipewire` test is conditional on its runtime tools; report it as unavailable if it was not registered. Never substitute a live session for the isolated harness.
- For an explicitly requested, read-only live check, set `NICE_MIXER_TEST_NODE` to a known existing sink/source when running the test suite. Use `./build/nice-mixer config/mixer.example.json` for manual UI checks only after checking the configured node names and avoiding writes to real devices.
- Use foreground commands, reasonable timeouts and preserved exit codes. Keep logs concise; avoid fixed sleeps, detached jobs and output pipelines that hide failures. Integration harnesses may use bounded readiness checks and must clean up their processes.
- Run targeted tests during development and the full suite before handing off implementation. Investigate repeated failures; after three unsuccessful repair attempts, report the blocker. Never weaken tests to make them pass.
- State which platforms and checks were actually verified. A passing Linux build does not establish Windows/macOS support.

## Git and repository management

- Check branch and status before editing. Preserve user changes, especially the current conversion worktree. Do not reset, stash, overwrite or switch an active dirty checkout.
- For normal integrated development, branch from the appropriate current `dev` base using `feature/<topic>` or `fix/<topic>`. Do not start conversion-specific changes from an older branch lacking the C++ sources. Use isolated worktrees for unrelated tasks.
- Keep changes focused and review diffs. Target `dev` for integration; reserve the existing stable branch (`master`) for releases. Never push, publish PRs, merge, release or delete remote branches without explicit approval.
- Use Repoform to standardise repository settings, labels and branch requirements. There is no dedicated C++/Qt profile currently; prefer `generic` with project-specific overrides and a custom CMake/Qt CI workflow. Do not change legacy branch names without approval.
- If a root `repoform.toml` exists, validate and review before applying changes: `repoform validate repoform.toml`, `repoform check .`, `repoform sync . --dry-run`. A check exit code of 2 means drift. If no configuration exists, propose one rather than applying changes automatically.
- Obtain approval before `repoform sync .`, `repoform init`, changing branch protection, adding required checks or deleting unmanaged labels. Verify compliance afterwards.
- Do not commit build output, generated caches, logs, personal mixer settings, environment files or secrets.

## Completion summary

Report changes and why, verification results (including skipped checks), platform limitations, any manual testing needed, tooling opportunities and Git/PR status. Keep the summary concise.
