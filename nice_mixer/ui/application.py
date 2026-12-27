"""GTK application and theme handling."""

import logging
from pathlib import Path

import gi

gi.require_version("Gtk", "4.0")
from gi.repository import Gtk, Gdk

from .window import MixerWindow
from ..audio.manager import AudioManager
from ..config import MixerConfig

log = logging.getLogger(__name__)


class MixerApplication(Gtk.Application):
    def __init__(self, config: MixerConfig, manager: AudioManager, theme_dir: Path):
        super().__init__(application_id="com.lenskowp.NiceMixer")
        self.config = config
        self.manager = manager
        self.theme_dir = theme_dir

    def do_activate(self):
        if self.get_active_window():
            self.get_active_window().present()
            return
        self._apply_css()
        window = MixerWindow(self, self.config, self.manager)
        window.present()

    def _apply_css(self):
        path = self.theme_dir / f"{self.config.theme}.css"
        if not path.is_file():
            log.warning("Theme %s not found; using dark theme.", path)
            path = self.theme_dir / "dark.css"
        if not path.is_file():
            log.warning("No dark theme found; using GTK defaults.")
            return
        provider = Gtk.CssProvider()
        provider.load_from_path(str(path))
        display = Gdk.Display.get_default()
        if display is not None:
            Gtk.StyleContext.add_provider_for_display(
                display, provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
            )
