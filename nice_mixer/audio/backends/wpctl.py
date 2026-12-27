"""Linux fallback that uses WirePlumber's wpctl command."""
import os
import re
import shutil
import subprocess
from collections.abc import Callable

from ..backend import AudioBackend, AudioBackendError, DeviceUnavailable, validate_volume
from ..models import AudioDevice, AudioDirection

# wpctl status -n is intended for people, not an IPC protocol. Keep its
# formatting assumptions here so the rest of the application is unaffected.
_NODE = re.compile(r"(?P<default>\*)?\s*(?P<id>\d+)\.\s+(?P<rest>.+)$")
_VOLUME = re.compile(r"\s+\[vol:\s*([0-9]+(?:\.[0-9]+)?)(?:\s+([A-Z]+))?\]\s*$", re.I)
_GET_VOLUME = re.compile(r"Volume:\s*([0-9]+(?:\.[0-9]+)?)", re.I)


class WpctlBackend(AudioBackend):
    def __init__(self, *, runner: Callable = subprocess.run):
        self._runner = runner
        self._connected = False
        self._known: dict[str, AudioDevice] = {}

    def _run(self, *args: str) -> str:
        try:
            result = self._runner(
                ["wpctl", *args],
                capture_output=True, text=True, timeout=3, check=True,
                env={**os.environ, "LC_ALL": "C"},
            )
        except subprocess.CalledProcessError as exc:
            detail = (exc.stderr or exc.stdout or str(exc)).strip()
            raise AudioBackendError(f"wpctl {' '.join(args)}: {detail}") from exc
        except (OSError, subprocess.TimeoutExpired) as exc:
            raise AudioBackendError(f"wpctl {' '.join(args)}: {exc}") from exc
        return result.stdout

    def connect(self) -> None:
        if self._runner is subprocess.run and shutil.which("wpctl") is None:
            raise AudioBackendError("wpctl is not installed. Install WirePlumber.")
        # Verify that the session manager is actually reachable.
        self._run("status", "-n")
        self._connected = True

    def disconnect(self) -> None:
        self._connected = False
        self._known.clear()

    def _read_volume(self, runtime_id: str) -> tuple[float, bool]:
        output = self._run("get-volume", runtime_id)
        match = _GET_VOLUME.search(output)
        if match is None:
            raise AudioBackendError(f"Unexpected wpctl volume response for {runtime_id}.")
        return float(match.group(1)), "MUTED" in output.upper()

    def _read_devices(self) -> list[AudioDevice]:
        if not self._connected:
            raise AudioBackendError("wpctl backend is disconnected.")
        devices: list[AudioDevice] = []
        direction = None
        in_audio = False
        saw_audio = False
        for line in self._run("status", "-n").splitlines():
            # Accept the Unicode tree drawing characters used by wpctl.
            body = line.lstrip(" \t│├└─")
            if body == "Audio":
                in_audio = True
                saw_audio = True
                direction = None
                continue
            if body in ("Video", "Settings"):
                in_audio = False
                direction = None
                continue
            if not in_audio:
                continue
            if body.endswith(":"):
                direction = {
                    "Sinks:": AudioDirection.OUTPUT,
                    "Sources:": AudioDirection.INPUT,
                }.get(body)
                continue
            if direction is None:
                continue
            match = _NODE.fullmatch(body)
            if not match:
                continue
            runtime_id = match.group("id")
            rest = match.group("rest")
            # Strip the trailing volume annotation, not arbitrary name prefixes.
            volume_match = _VOLUME.search(rest)
            key = rest[:volume_match.start()].strip() if volume_match else rest.strip()
            if volume_match:
                volume = float(volume_match.group(1))
                muted = (volume_match.group(2) or "").upper() == "MUTED"
            else:
                volume, muted = self._read_volume(runtime_id)
            devices.append(AudioDevice(
                runtime_id, key, key, direction, volume, muted,
                is_default=bool(match.group("default")),
            ))
        if not saw_audio:
            raise AudioBackendError("Unexpected wpctl status output: missing Audio section.")
        return devices

    def get_devices(self) -> list[AudioDevice]:
        devices = self._read_devices()
        self._known = {device.id: device for device in devices}
        return devices

    def _verify_device(self, device_id: str) -> None:
        # Re-read the registry immediately before writes to reduce the risk of
        # addressing a different device after a hotplug or daemon restart.
        expected = self._known.get(device_id)
        if expected is None:
            raise DeviceUnavailable(f"Unknown wpctl device: {device_id}")
        matches = [device for device in self._read_devices() if device.key == expected.key]
        if (len(matches) != 1 or matches[0].id != device_id
                or matches[0].direction != expected.direction):
            raise DeviceUnavailable(f"Device changed or disappeared: {expected.key}")

    def set_volume(self, device_id: str, volume: float) -> None:
        value = validate_volume(volume)
        self._verify_device(device_id)
        self._run("set-volume", device_id, f"{value:.6f}")

    def set_mute(self, device_id: str, muted: bool) -> None:
        self._verify_device(device_id)
        self._run("set-mute", device_id, "1" if muted else "0")
