"""Models that do not depend on a particular operating system."""
from dataclasses import dataclass
from enum import Enum


class AudioDirection(str, Enum):
    INPUT = "input"
    OUTPUT = "output"


@dataclass(frozen=True, slots=True)
class AudioDevice:
    # id is opaque and valid only for the backend's current connection.
    id: str
    # key is the backend's persistent selector (e.g. node.name on Linux).
    key: str
    name: str
    direction: AudioDirection
    volume: float
    muted: bool
    is_default: bool = False
    # None means that the backend cannot reliably identify virtual devices.
    is_virtual: bool | None = None


@dataclass(frozen=True, slots=True)
class ControlChange:
    volume: float | None = None
    muted: bool | None = None


@dataclass(frozen=True, slots=True)
class MixerResult:
    devices: tuple[AudioDevice, ...]
    errors: tuple[str, ...] = ()
