import math
from dataclasses import replace
import unittest

from nice_mixer.audio.backend import AudioBackendError, DeviceUnavailable, validate_volume
from nice_mixer.audio.backends.mock import MockBackend
from nice_mixer.audio.manager import AudioManager
from nice_mixer.audio.models import AudioDevice, AudioDirection, ControlChange


class AudioManagerTests(unittest.TestCase):
    def setUp(self):
        self.device = AudioDevice("42", "game_sink", "Game",
                                  AudioDirection.OUTPUT, 0.7, False)
        self.backend = MockBackend([self.device])
        self.manager = AudioManager(self.backend)
        self.addCleanup(self.manager.close)

    def test_common_controls(self):
        self.manager.set_volume("game_sink", 0.4)
        self.manager.set_mute("game_sink", True)
        device, = self.manager.get_devices()
        self.assertEqual(device.volume, 0.4)
        self.assertTrue(device.muted)

    def test_live_state_refresh(self):
        self.manager.refresh()
        self.backend.set_volume("42", 0.2)
        self.assertEqual(self.manager.refresh().devices[0].volume, 0.2)

    def test_reconnect_resolves_new_id(self):
        self.manager.refresh()
        self.backend.remove_device("42")
        self.backend.add_device(replace(self.device, id="50"))
        self.manager.set_volume("game_sink", 0.3)
        self.assertEqual(self.manager.get_devices()[0].id, "50")
        self.assertEqual(self.manager.get_devices()[0].volume, 0.3)

    def test_missing_device_does_not_stop_other_changes(self):
        result = self.manager.apply_changes({
            "missing": ControlChange(volume=0.5),
            "game_sink": ControlChange(muted=True),
        })
        self.assertIn("missing", result.errors[0])
        self.assertTrue(result.devices[0].muted)

    def test_duplicate_selector_is_ambiguous(self):
        self.backend.add_device(replace(self.device, id="55"))
        with self.assertRaises(DeviceUnavailable):
            self.manager.set_volume("game_sink", 0.5)
        self.assertEqual([device.volume for device in self.manager.get_devices()], [0.7, 0.7])

    def test_invalid_volume_rejected_without_writes(self):
        for value in (-0.1, 1.1, math.nan, math.inf):
            with self.subTest(value=value):
                with self.assertRaises(ValueError):
                    self.manager.set_volume("game_sink", value)
        self.assertEqual(self.manager.get_devices()[0].volume, 0.7)
        self.assertEqual(validate_volume(1), 1.0)

    def test_combined_changes(self):
        result = self.manager.apply_changes({
            "game_sink": ControlChange(volume=0.25, muted=True)
        })
        self.assertFalse(result.errors)
        self.assertEqual(result.devices[0].volume, 0.25)
        self.assertTrue(result.devices[0].muted)

    def test_disconnect_reconnect(self):
        self.manager.refresh()
        self.manager.close()
        with self.assertRaises(AudioBackendError):
            self.backend.get_devices()
        self.assertEqual(self.manager.refresh().devices, (self.device,))


if __name__ == "__main__":
    unittest.main()
