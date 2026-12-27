"""Common contract for platform audio implementations."""

from abc import ABC, abstractmethod
from dataclasses import dataclass
import math

from .models import AudioDevice


class AudioBackendError(RuntimeError):
    """An audio operation could not be completed."""


class DeviceUnavailable(AudioBackendError):
    """A configured device is absent or ambiguous."""


@dataclass(frozen=True, slots=True)
class BackendCapabilities:
    device_volume: bool = True
    device_mute: bool = True
    stream_volume: bool = False
    stream_routing: bool = False
    virtual_devices: bool = False
    peak_metering: bool = False


def validate_volume(volume: float) -> float:
    """The common control range is 0–1 (0–100%), without software boost."""
    if not math.isfinite(volume) or not 0.0 <= volume <= 1.0:
        raise ValueError("Volume must be between 0 and 1.")
    return float(volume)


class AudioBackend(ABC):
    """Synchronous interface. All calls are serialized by the application."""

    capabilities = BackendCapabilities()

    @abstractmethod
    def connect(self) -> None:
        """Establish a connection; raise AudioBackendError on failure."""

    @abstractmethod
    def disconnect(self) -> None:
        """Release resources; safe to call if already disconnected."""

    @abstractmethod
    def get_devices(self) -> list[AudioDevice]:
        """Return a fresh snapshot of controllable devices."""

    @abstractmethod
    def set_volume(self, device_id: str, volume: float) -> None:
        """Set the volume of a currently enumerated device."""

    @abstractmethod
    def set_mute(self, device_id: str, muted: bool) -> None:
        """Set the mute state of a currently enumerated device."""
