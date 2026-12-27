"""In-memory backend for desktop development and tests."""

from collections.abc import Iterable
from dataclasses import replace

from ..backend import AudioBackend, AudioBackendError, DeviceUnavailable, validate_volume
from ..models import AudioDevice


class MockBackend(AudioBackend):
    def __init__(self, devices: Iterable[AudioDevice] = ()):
        self._devices = {device.id: device for device in devices}
        self._connected = False

    def connect(self) -> None:
        self._connected = True

    def disconnect(self) -> None:
        self._connected = False

    def _require_connection(self) -> None:
        if not self._connected:
            raise AudioBackendError("Mock backend is disconnected.")

    def get_devices(self) -> list[AudioDevice]:
        self._require_connection()
        return list(self._devices.values())

    def _get(self, device_id: str) -> AudioDevice:
        self._require_connection()
        try:
            return self._devices[device_id]
        except KeyError as exc:
            raise DeviceUnavailable(f"Unknown mock device: {device_id}") from exc

    def set_volume(self, device_id: str, volume: float) -> None:
        self._devices[device_id] = replace(
            self._get(device_id), volume=validate_volume(volume)
        )

    def set_mute(self, device_id: str, muted: bool) -> None:
        self._devices[device_id] = replace(self._get(device_id), muted=bool(muted))

    def add_device(self, device: AudioDevice) -> None:
        self._devices[device.id] = device

    def remove_device(self, device_id: str) -> None:
        self._devices.pop(device_id, None)
