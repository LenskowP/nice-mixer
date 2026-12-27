"""GTK mixer layout and asynchronous dispatch of blocking audio operations."""

from concurrent.futures import ThreadPoolExecutor
import logging

from gi.repository import Gtk, GLib

from ..audio.backend import AudioBackendError, DeviceUnavailable
from ..audio.manager import AudioManager, resolve_device
from ..audio.models import ControlChange, MixerResult
from ..config import MixerConfig
from .slider import Slider

log = logging.getLogger(__name__)


class MixerWindow(Gtk.ApplicationWindow):
    def __init__(self, application: Gtk.Application, config: MixerConfig,
                 manager: AudioManager):
        super().__init__(application=application, title="Nice Mixer")
        self.set_default_size(700, 400)
        self.set_resizable(True)
        self.manager = manager
        self._executor = ThreadPoolExecutor(max_workers=1, thread_name_prefix="audio")
        self._busy = False
        self._closed = False
        self._pending: dict[str, ControlChange] = {}
        self._flush_source = 0
        self._poll_source = 0
        self._sliders: dict[str, Slider] = {}
        self._last_error = None

        root = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        for side in ("top", "bottom", "start", "end"):
            getattr(box, f"set_margin_{side}")(20)
        box.set_vexpand(True)
        box.set_hexpand(True)
        box.add_css_class("main")

        for name, channels in config.groups:
            group = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
            group.add_css_class("slider_group")
            for side in ("top", "bottom", "start", "end"):
                getattr(group, f"set_margin_{side}")(10)
            label = Gtk.Label(label=name)
            label.add_css_class("slider_group")
            group.append(label)
            slider_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
            slider_box.add_css_class("slider_group")
            for side in ("top", "bottom", "start", "end"):
                getattr(slider_box, f"set_margin_{side}")(5)
            for channel in channels:
                slider = Slider(channel, self._queue_change)
                self._sliders[channel.key] = slider
                slider_box.append(slider)
            group.append(slider_box)
            box.append(group)

        scroll = Gtk.ScrolledWindow()
        scroll.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.NEVER)
        scroll.set_vexpand(True)
        scroll.set_child(box)
        root.append(scroll)

        self.status = Gtk.Label(label="Connecting to audio backend…", wrap=True)
        self.status.set_margin_bottom(10)
        self.status.set_margin_start(10)
        self.status.set_margin_end(10)
        root.append(self.status)
        self.set_child(root)

        self.connect("close-request", self._on_close)
        self._poll_source = GLib.timeout_add(1000, self._poll)
        self._poll()

    def _submit(self, operation):
        if self._closed or self._busy:
            return
        self._busy = True
        future = self._executor.submit(operation)
        # The worker never accesses widgets; UI updates run on GTK's main loop.
        future.add_done_callback(lambda completed: GLib.idle_add(self._completed, completed))

    def _completed(self, future):
        if self._closed:
            return GLib.SOURCE_REMOVE
        self._busy = False
        try:
            result: MixerResult = future.result()
        except AudioBackendError as exc:
            result = MixerResult((), (str(exc),))
        except Exception as exc:
            log.exception("Unexpected audio worker error")
            result = MixerResult((), (f"Audio error: {exc}",))
        self._show_result(result)
        if self._pending and not self._flush_source:
            self._flush_source = GLib.timeout_add(100, self._flush_pending)
        return GLib.SOURCE_REMOVE

    def _show_result(self, result: MixerResult) -> None:
        missing: list[str] = []
        for key, slider in self._sliders.items():
            try:
                device = resolve_device(result.devices, key)
                slider.update_device(device, preserve_controls=key in self._pending)
            except DeviceUnavailable as exc:
                slider.update_device(None, str(exc))
                missing.append(key)
                # Never apply a stale slider interaction after a device vanishes.
                self._pending.pop(key, None)
        message = " | ".join(result.errors)
        if missing:
            message += (" | " if message else "") + "Unavailable: " + ", ".join(missing)
        self.status.set_text(message or "Audio connected")
        error = tuple(result.errors)
        if error and error != self._last_error:
            log.warning("%s", " | ".join(error))
        self._last_error = error

    def _queue_change(self, key: str, change: ControlChange):
        if self._closed:
            return
        previous = self._pending.get(key, ControlChange())
        self._pending[key] = ControlChange(
            volume=change.volume if change.volume is not None else previous.volume,
            muted=change.muted if change.muted is not None else previous.muted,
        )
        # Coalesce rapid slider events; there is never a queue of native calls
        # accumulating as the user drags a slider.
        if not self._flush_source:
            self._flush_source = GLib.timeout_add(100, self._flush_pending)

    def _flush_pending(self):
        if self._closed:
            self._flush_source = 0
            return GLib.SOURCE_REMOVE
        if self._busy:
            return GLib.SOURCE_CONTINUE
        self._flush_source = 0
        if self._pending:
            changes, self._pending = self._pending, {}
            self._submit(lambda: self.manager.apply_changes(changes))
        return GLib.SOURCE_REMOVE

    def _poll(self):
        if not self._busy and not self._pending:
            self._submit(self.manager.refresh)
        return GLib.SOURCE_CONTINUE

    def _on_close(self, _window):
        self._closed = True
        if self._poll_source:
            GLib.source_remove(self._poll_source)
        if self._flush_source:
            GLib.source_remove(self._flush_source)
        # Close the backend on the same worker as other operations.
        self._executor.submit(self.manager.close)
        self._executor.shutdown(wait=False)
        return False
