import subprocess
import unittest
from unittest.mock import Mock

from nice_mixer.audio.backend import AudioBackendError, DeviceUnavailable
from nice_mixer.audio.backends.wpctl import WpctlBackend
from nice_mixer.audio.models import AudioDirection


STATUS = """PipeWire 'pipewire-0' [1.2.7, user@pc, cookie:42]
 └─ Clients:
        33. Some client
Audio
 ├─ Devices:
 │      44. alsa_card.usb
 ├─ Sinks:
 │  *   42. game_sink [vol: 0.65]
 │      43. game_sink_aux [vol: 1.00 MUTED]
 │      44. device with spaces [vol: 1.20]
 ├─ Sources:
 │  *   57. mic_source [vol: 0.42]
 ├─ Filters:
 │      88. filter_sink [vol: 0.70]
 └─ Streams:
        64. Firefox
Video
 ├─ Sinks:
 │      70. video_sink
Settings
 └─ Default Configured Devices:
        0. Audio/Sink game_sink
"""


class WpctlTests(unittest.TestCase):
    def setUp(self):
        self.runner = Mock(side_effect=self.run_command)
        self.status = STATUS
        self.commands = []
        self.backend = WpctlBackend(runner=self.runner)
        self.backend.connect()
        self.addCleanup(self.backend.disconnect)

    def run_command(self, args, **kwargs):
        self.commands.append(args)
        if args[1] == "status":
            return subprocess.CompletedProcess(args, 0, self.status, "")
        if args[1] == "get-volume":
            return subprocess.CompletedProcess(args, 0, "Volume: 0.25 [MUTED]\n", "")
        return subprocess.CompletedProcess(args, 0, "", "")

    def test_status_parsing(self):
        devices = self.backend.get_devices()
        self.assertEqual([d.key for d in devices],
                         ["game_sink", "game_sink_aux", "device with spaces", "mic_source"])
        self.assertTrue(devices[0].is_default)
        self.assertTrue(devices[1].muted)
        self.assertEqual(devices[2].volume, 1.2)
        self.assertEqual(devices[3].direction, AudioDirection.INPUT)

    def test_command_arguments(self):
        self.backend.get_devices()
        self.backend.set_volume("42", 0.5)
        self.backend.set_mute("42", True)
        self.assertIn(["wpctl", "set-volume", "42", "0.500000"], self.commands)
        self.assertIn(["wpctl", "set-mute", "42", "1"], self.commands)
        self.assertTrue(all(call.kwargs["check"] for call in self.runner.call_args_list))
        self.assertTrue(all(call.kwargs["timeout"] == 3 for call in self.runner.call_args_list))

    def test_get_volume_fallback(self):
        self.status = STATUS.replace(" [vol: 0.65]", "")
        device = self.backend.get_devices()[0]
        self.assertEqual(device.key, "game_sink")
        self.assertEqual(device.volume, 0.25)
        self.assertTrue(device.muted)

    def test_reused_id_not_written(self):
        self.backend.get_devices()
        self.status = STATUS.replace("42. game_sink ", "42. different_sink ")
        with self.assertRaises(DeviceUnavailable):
            self.backend.set_volume("42", 0.5)
        self.assertFalse(any(cmd[1] == "set-volume" for cmd in self.commands))

    def test_verifying_one_id_does_not_overwrite_original_snapshot(self):
        self.backend.get_devices()
        self.status = STATUS.replace("43. game_sink_aux ", "43. different_sink ")
        self.backend.set_mute("42", True)
        with self.assertRaises(DeviceUnavailable):
            self.backend.set_volume("43", 0.5)

    def test_failed_process_is_reported(self):
        self.runner.side_effect = subprocess.CalledProcessError(
            1, ["wpctl", "status"], stderr="not connected"
        )
        with self.assertRaisesRegex(AudioBackendError, "not connected"):
            self.backend.get_devices()

    def test_timeout_is_reported(self):
        self.runner.side_effect = subprocess.TimeoutExpired(["wpctl"], 3)
        with self.assertRaises(AudioBackendError):
            self.backend.get_devices()

    def test_malformed_status_is_reported(self):
        self.status = "unrecognized format"
        with self.assertRaisesRegex(AudioBackendError, "missing Audio section"):
            self.backend.get_devices()


if __name__ == "__main__":
    unittest.main()
