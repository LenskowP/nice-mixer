"""Optional libpulse backend (PulseAudio or pipewire-pulse)."""

from ..backend import AudioBackend, AudioBackendError, DeviceUnavailable, validate_volume
from ..models import AudioDevice, AudioDirection


class PulseBackend(AudioBackend):
    def __init__(self, *, pulse_module=None):
        self._module = pulse_module
        self._pulse = None
        self._known: dict[str, AudioDevice] = {}

    def connect(self) -> None:
        if self._pulse is not None:
            return
        if self._module is None:
            try:
                import pulsectl
            except (ImportError, OSError) as exc:
                raise AudioBackendError(
                    "Cannot load pulsectl/libpulse; install requirements-pulse.txt and libpulse."
                ) from exc
            self._module = pulsectl
        try:
            self._pulse = self._module.Pulse("nice-mixer")
        except (self._module.PulseError, OSError) as exc:
            raise AudioBackendError(f"Cannot connect to PulseAudio: {exc}") from exc

    def disconnect(self) -> None:
        pulse, self._pulse = self._pulse, None
        self._known.clear()
        if pulse is not None:
            try:
                pulse.close()
            except (self._module.PulseError, OSError) as exc:
                raise AudioBackendError(f"Cannot close PulseAudio connection: {exc}") from exc

    def _require_connection(self):
        if self._pulse is None:
            raise AudioBackendError("PulseAudio backend is disconnected.")
        return self._pulse

    @staticmethod
    def _model(info, direction, default_name) -> AudioDevice:
        return AudioDevice(
            id=f"{direction.value}:{info.index}",
            key=info.name,
            name=info.description or info.name,
            direction=direction,
            volume=float(info.volume.value_flat),
            muted=bool(info.mute),
            is_default=info.name == default_name,
        )

    def get_devices(self) -> list[AudioDevice]:
        pulse = self._require_connection()
        try:
            server = pulse.server_info()
            devices = [
                self._model(info, AudioDirection.OUTPUT, server.default_sink_name)
                for info in pulse.sink_list()
            ] + [
                self._model(info, AudioDirection.INPUT, server.default_source_name)
                for info in pulse.source_list()
            ]
            self._known = {device.id: device for device in devices}
            return devices
        except (self._module.PulseError, OSError) as exc:
            raise AudioBackendError(f"Cannot enumerate PulseAudio devices: {exc}") from exc

    def _device_info(self, device_id: str):
        pulse = self._require_connection()
        expected = self._known.get(device_id)
        if expected is None:
            raise DeviceUnavailable(f"Unknown PulseAudio device: {device_id}")
        index = int(device_id.split(":", 1)[1])
        is_output = expected.direction == AudioDirection.OUTPUT
        devices = pulse.sink_list() if is_output else pulse.source_list()
        other_devices = pulse.source_list() if is_output else pulse.sink_list()
        matches = [item for item in devices if item.name == expected.key]
        if (len(matches) != 1 or matches[0].index != index
                or any(item.name == expected.key for item in other_devices)):
            raise DeviceUnavailable(f"Device changed or disappeared: {expected.key}")
        return matches[0], is_output

    def set_volume(self, device_id: str, volume: float) -> None:
        value = validate_volume(volume)
        pulse = self._require_connection()
        try:
            info, _ = self._device_info(device_id)
            pulse.volume_set_all_chans(info, value)
        except (self._module.PulseError, OSError) as exc:
            raise AudioBackendError(f"Cannot set PulseAudio volume: {exc}") from exc

    def set_mute(self, device_id: str, muted: bool) -> None:
        pulse = self._require_connection()
        try:
            info, is_output = self._device_info(device_id)
            if is_output:
                pulse.sink_mute(info.index, bool(muted))
            else:
                pulse.source_mute(info.index, bool(muted))
        except (self._module.PulseError, OSError) as exc:
            raise AudioBackendError(f"Cannot set PulseAudio mute: {exc}") from exc
