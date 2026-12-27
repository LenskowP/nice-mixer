"""Application-level mixer controls, independent of the GUI."""
from collections.abc import Mapping
import logging

from .backend import AudioBackend, AudioBackendError, DeviceUnavailable, validate_volume
from .models import AudioDevice, ControlChange, MixerResult

log = logging.getLogger(__name__)


def resolve_device(devices: list[AudioDevice] | tuple[AudioDevice, ...],
                   key: str) -> AudioDevice:
    matches = [device for device in devices if device.key == key]
    if not matches:
        raise DeviceUnavailable(f"Device not found: {key}")
    if len(matches) > 1:
        raise DeviceUnavailable(f"Ambiguous device name: {key}")
    return matches[0]


class AudioManager:
    def __init__(self, backend: AudioBackend):
        self.backend = backend
        self._connected = False

    def close(self) -> None:
        try:
            self.backend.disconnect()
        except AudioBackendError as exc:
            log.warning("Error disconnecting audio backend: %s", exc)
        finally:
            self._connected = False

    def get_devices(self) -> list[AudioDevice]:
        try:
            if not self._connected:
                self.backend.connect()
                self._connected = True
            return self.backend.get_devices()
        except AudioBackendError:
            self.close()
            raise

    def refresh(self) -> MixerResult:
        return MixerResult(tuple(self.get_devices()))

    def set_volume(self, key: str, volume: float) -> None:
        volume = validate_volume(volume)
        self.apply_changes({key: ControlChange(volume=volume)}, raise_errors=True)

    def set_mute(self, key: str, muted: bool) -> None:
        self.apply_changes({key: ControlChange(muted=muted)}, raise_errors=True)

    def apply_changes(self, changes: Mapping[str, ControlChange],
                      *, raise_errors: bool = False) -> MixerResult:
        # Resolve configured keys afresh: never store a transient device ID in config.
        # Validate the batch before writing anything.
        for change in changes.values():
            if change.volume is not None:
                validate_volume(change.volume)
        devices = self.get_devices()
        errors = []
        for key, change in changes.items():
            try:
                device = resolve_device(devices, key)
                if change.volume is not None:
                    self.backend.set_volume(device.id, change.volume)
                if change.muted is not None:
                    self.backend.set_mute(device.id, change.muted)
            except DeviceUnavailable as exc:
                if raise_errors:
                    raise
                errors.append(str(exc))
            except AudioBackendError as exc:
                # Do not continue writing stale IDs after a backend failure.
                self.close()
                if raise_errors:
                    raise
                errors.append(str(exc))
                break
        try:
            return MixerResult(tuple(self.get_devices()), tuple(errors))
        except AudioBackendError as exc:
            if raise_errors:
                raise
            return MixerResult((), (*errors, str(exc)))
