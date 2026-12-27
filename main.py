#!/usr/bin/env python3
"""Nice Mixer entry point; the audio layer can be used without GTK."""

import argparse
import logging
from pathlib import Path
import sys

from nice_mixer.audio.backend import AudioBackendError, DeviceUnavailable
from nice_mixer.audio.factory import create_backend
from nice_mixer.audio.manager import AudioManager, resolve_device
from nice_mixer.config import ConfigError, load_config

ROOT = Path(__file__).resolve().parent
log = logging.getLogger("nice_mixer")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Nice Mixer")
    parser.add_argument("--config", type=Path, default=ROOT / "config.toml")
    parser.add_argument("--backend", choices=("wpctl", "pulse", "mock"),
                        help="Override the configured audio backend")
    parser.add_argument("--check", action="store_true",
                        help="List audio devices and validate configured channels without GTK")
    parser.add_argument("--debug", action="store_true", help="Enable debug logging")
    args = parser.parse_args(argv)
    logging.basicConfig(
        level=logging.DEBUG if args.debug else logging.INFO,
        format="%(levelname)s %(name)s: %(message)s",
    )
    try:
        config = load_config(args.config)
        backend = create_backend(config, args.backend)
    except (ConfigError, AudioBackendError) as exc:
        log.error("%s", exc)
        return 2

    manager = AudioManager(backend)
    if args.check:
        try:
            devices = manager.get_devices()
            for device in devices:
                print(f"{device.direction.value:6} {device.key}: "
                      f"{device.volume * 100:.0f}%{' (muted)' if device.muted else ''}")
            missing = []
            for channel in config.channels:
                try:
                    resolve_device(devices, channel.key)
                except DeviceUnavailable as exc:
                    missing.append(channel.key)
                    log.warning("%s", exc)
            return 1 if missing else 0
        except AudioBackendError as exc:
            log.error("%s", exc)
            return 1
        finally:
            manager.close()

    try:
        from nice_mixer.ui.application import MixerApplication
        app = MixerApplication(config, manager, ROOT / "themes")
    except (ImportError, ValueError) as exc:
        log.error("GTK4/PyGObject is unavailable: %s", exc)
        return 2
    return app.run([sys.argv[0]])


if __name__ == "__main__":
    raise SystemExit(main())
