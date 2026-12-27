"""Read and validate the existing user-editable TOML configuration."""

from dataclasses import dataclass
from pathlib import Path
import tomllib

from .audio.models import AudioDirection


class ConfigError(ValueError):
    pass


@dataclass(frozen=True, slots=True)
class ChannelConfig:
    key: str
    label: str
    # A display group is not necessarily the device's actual audio direction.
    direction_hint: AudioDirection


@dataclass(frozen=True, slots=True)
class MixerConfig:
    groups: tuple[tuple[str, tuple[ChannelConfig, ...]], ...]
    backend: str
    theme: str
    path: Path

    @property
    def channels(self) -> tuple[ChannelConfig, ...]:
        return tuple(channel for _, channels in self.groups for channel in channels)


def load_config(path: Path) -> MixerConfig:
    path = Path(path)
    try:
        with path.open("rb") as file:
            data = tomllib.load(file)
    except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
        raise ConfigError(f"Cannot load {path}: {exc}") from exc

    def channel(entry, location, direction):
        if not isinstance(entry, dict):
            raise ConfigError(f"{location} must be a table.")
        for key in ("name", "nice_name"):
            if not isinstance(entry.get(key), str) or not entry[key].strip():
                raise ConfigError(f"{location}.{key} must be a non-empty string.")
        return ChannelConfig(entry["name"], entry["nice_name"], direction)

    devices = data.get("devices")
    if not isinstance(devices, dict):
        raise ConfigError("[devices] is required.")

    output = AudioDirection.OUTPUT
    inputs = AudioDirection.INPUT
    mixes = tuple(channel(devices.get(key), f"devices.{key}", output)
                  for key in ("master_node", "stream_node"))

    def group(key, direction):
        entries = devices.get(key)
        if not isinstance(entries, list):
            raise ConfigError(f"devices.{key} must be an array.")
        return tuple(channel(entry, f"devices.{key}[{i}]", direction)
                     for i, entry in enumerate(entries))

    groups = (("Mix", mixes), ("Outputs", group("out_nodes", output)),
              ("Inputs", group("in_nodes", inputs)))
    keys = [ch.key for _, channels in groups for ch in channels]
    if len(keys) != len(set(keys)):
        duplicates = sorted({key for key in keys if keys.count(key) > 1})
        raise ConfigError(f"Duplicate device names: {', '.join(duplicates)}")

    audio = data.get("audio", {})
    if not isinstance(audio, dict):
        raise ConfigError("[audio] must be a table.")
    backend = audio.get("backend", "wpctl")
    if backend not in ("wpctl", "pulse", "mock"):
        raise ConfigError("audio.backend must be wpctl, pulse or mock.")

    customization = data.get("customization", {})
    if not isinstance(customization, dict):
        raise ConfigError("[customization] must be a table.")
    theme = customization.get("theme", "dark")
    if (not isinstance(theme, str) or not theme
            or not all(c.isalnum() or c in "-_" for c in theme)):
        raise ConfigError("customization.theme must be a CSS filename stem.")

    return MixerConfig(groups, backend, theme, path.resolve())
