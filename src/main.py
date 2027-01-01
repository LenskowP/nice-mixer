
import sys

import gi
gi.require_version("Gtk", "4.0")
from gi.repository import Gtk, Gdk

from window import MainWindow
from audio import AudioBackend


class App():
    args = []

    config = None
    cache = {}

    backend = None
    window = None

    exit_status = 1

    def __init__(self, args):
        self.args = args

    def start(self):
        # Load user settings?
        # Load saved configuration?
        print("Stopping")
        # Wp Backend Start
        self.backend = AudioBackend()
        print("Stopping")
        # Gtk UI Start
        self.window = MainWindow()

        self.backend.connect("ready", self.on_backend_ready)

        try:
            self.backend.start()

            self.window.run()

        finally:
            self.window.stop()

            self.backend.stop()

            return 0


    def on_backend_ready(self, backend):
        print("Poge")
        mic = self.backend.get_node("mic_sink")
        vol = self.backend.get_node_volume("mic_sink")


        print(f"{mic["name"]}\nVolume{vol}")

        exit()


app = App(sys.argv)

exit_status = app.start()

sys.exit(exit_status)
