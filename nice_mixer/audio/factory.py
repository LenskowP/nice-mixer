"""Only import platform-specific implementations for the selected backend."""

import sys

from .backend import AudioBackend, AudioBackendError
from .models import AudioDevice
from ..config import MixerConfig


def create_backend(config: MixerConfig, override: str | None = None) -> AudioBackend:
    name = override or config.backend
    if name == "mock":
        from .backends.mock import MockBackend
        return MockBackend(
            AudioDevice(str(i), channel.key, channel.label,
                        channel.direction_hint, 0.65, False)
            for i, channel in enumerate(config.channels, start=1)
        )

    if name in ("wpctl", "pulse") and sys.platform != "linux":
        raise AudioBackendError(
            f"The {name} backend is Linux-only. Use --backend mock "
            "until a native backend exists for this operating system."
        )

    if name == "wpctl":
        from .backends.wpctl import WpctlBackend
        return WpctlBackend()
    if name == "pulse":
        from .backends.pulse import PulseBackend
        return PulseBackend()
    raise AudioBackendError(f"Unsupported audio backend: {name}")
