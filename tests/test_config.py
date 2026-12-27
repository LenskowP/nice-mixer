from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from nice_mixer.audio.backend import AudioBackendError
from nice_mixer.audio.factory import create_backend
from nice_mixer.audio.manager import AudioManager
from nice_mixer.config import ConfigError, load_config


ROOT = Path(__file__).resolve().parents[1]
CONFIG = (ROOT / "config.toml").read_text()


class ConfigTests(unittest.TestCase):
    def setUp(self):
        self.folder = TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.path = Path(self.folder.name) / "config.toml"

    def load(self, text):
        self.path.write_text(text)
        return load_config(self.path)

    def test_existing_config(self):
        config = self.load(CONFIG)
        self.assertEqual(config.backend, "wpctl")
        self.assertEqual(config.theme, "dark")
        self.assertEqual(len(config.channels), 8)

    def test_legacy_config_defaults(self):
        config = self.load(CONFIG.split("[audio]")[0])
        self.assertEqual((config.backend, config.theme), ("wpctl", "dark"))

    def test_missing_file(self):
        with self.assertRaises(ConfigError):
            load_config(self.path)

    def test_malformed_toml(self):
        with self.assertRaises(ConfigError):
            self.load("[devices")

    def test_missing_section(self):
        with self.assertRaisesRegex(ConfigError, "devices"):
            self.load("")

    def test_duplicate_device(self):
        with self.assertRaisesRegex(ConfigError, "Duplicate"):
            self.load(CONFIG.replace("stream_mix", "master_mix"))

    def test_bad_backend(self):
        with self.assertRaisesRegex(ConfigError, "audio.backend"):
            self.load(CONFIG.replace('backend = "wpctl"', 'backend = "unknown"'))

    def test_bad_theme(self):
        with self.assertRaisesRegex(ConfigError, "customization.theme"):
            self.load(CONFIG.replace('theme = "dark"', 'theme = "../bad"'))

    def test_mock_on_all_platforms(self):
        config = self.load(CONFIG)
        for platform in ("linux", "win32", "darwin"):
            with self.subTest(platform=platform), patch("sys.platform", platform):
                manager = AudioManager(create_backend(config, "mock"))
                try:
                    self.assertEqual(len(manager.get_devices()), 8)
                finally:
                    manager.close()
                if platform != "linux":
                    with self.assertRaisesRegex(AudioBackendError, "Linux-only"):
                        create_backend(config, "wpctl")


if __name__ == "__main__":
    unittest.main()
