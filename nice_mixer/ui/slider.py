"""Pure presentation: no subprocesses or platform audio API calls."""

from gi.repository import Gtk

from ..audio.models import AudioDevice, ControlChange
from ..config import ChannelConfig


class Slider(Gtk.Box):
    def __init__(self, channel: ChannelConfig, on_change):
        super().__init__(orientation=Gtk.Orientation.VERTICAL, spacing=10)
        self.channel = channel
        self._on_change = on_change
        self._updating = False
        self.set_vexpand(True)
        self.add_css_class("slider")
        for side in ("top", "bottom", "start", "end"):
            getattr(self, f"set_margin_{side}")(10)

        self.scale = Gtk.Scale.new_with_range(Gtk.Orientation.VERTICAL, 0, 100, 1)
        self.scale.set_draw_value(True)
        self.scale.set_format_value_func(lambda _scale, value, *_: f"{value:.0f}%")
        self.scale.set_value_pos(Gtk.PositionType.BOTTOM)
        self.scale.set_inverted(True)
        self.scale.set_vexpand(True)
        self.scale.set_hexpand(True)
        self.scale.set_margin_top(20)
        self.scale.set_margin_bottom(20)
        self.scale.add_css_class("slider")
        self.scale.connect("value-changed", self._volume_changed)

        label = Gtk.Label(label=channel.label)
        label.add_css_class("slider")

        self.mute = Gtk.CheckButton(label="Mute")
        self.mute.connect("toggled", self._mute_changed)

        self.append(self.scale)
        self.append(label)
        self.append(self.mute)
        self.update_device(None, "Waiting for audio devices…")

    def _volume_changed(self, scale):
        if not self._updating:
            self._on_change(self.channel.key,
                            ControlChange(volume=scale.get_value() / 100))

    def _mute_changed(self, button):
        if not self._updating:
            self._on_change(self.channel.key, ControlChange(muted=button.get_active()))

    def update_device(self, device: AudioDevice | None, error: str = "",
                      *, preserve_controls: bool = False) -> None:
        self._updating = True
        try:
            self.scale.set_sensitive(device is not None)
            self.mute.set_sensitive(device is not None)
            self.set_tooltip_text(error or (device.name if device else "Unavailable"))
            if device is not None and not preserve_controls:
                # The normal control range is 0–100%. Do not write a clamped
                # value back to the system for devices that are boosted.
                self.scale.set_value(min(100.0, max(0.0, device.volume * 100)))
                self.mute.set_active(device.muted)
                if device.volume > 1.0:
                    self.set_tooltip_text(f"{device.name}: {device.volume * 100:.0f}% "
                                          "(above the UI's 100% range)")
        finally:
            self._updating = False
