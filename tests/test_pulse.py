from types import SimpleNamespace
import unittest
from unittest.mock import Mock

from nice_mixer.audio.backend import AudioBackendError, DeviceUnavailable
from nice_mixer.audio.backends.pulse import PulseBackend
from nice_mixer.audio.models import AudioDirection


class PulseError(RuntimeError):
    pass


def device(name, index, volume=0.5, mute=False):
    return SimpleNamespace(name=name, index=index, description=name.title(),
                           volume=SimpleNamespace(value_flat=volume), mute=mute)


class PulseTests(unittest.TestCase):
    def setUp(self):
        self.pulse = Mock()
        self.module = SimpleNamespace(PulseError=PulseError, Pulse=Mock(return_value=self.pulse))
        self.sink = device("game_sink", 9)
        self.source = device("mic_source", 9, 0.2, True)
        self.pulse.sink_list.return_value = [self.sink]
        self.pulse.source_list.return_value = [self.source]
        self.pulse.server_info.return_value = SimpleNamespace(
            default_sink_name="game_sink", default_source_name="mic_source"
        )
        self.backend = PulseBackend(pulse_module=self.module)
        self.backend.connect()
        self.addCleanup(self.backend.disconnect)

    def test_namespaced_ids(self):
        sink, source = self.backend.get_devices()
        self.assertEqual(sink.id, "output:9")
        self.assertEqual(source.id, "input:9")
        self.assertEqual(source.direction, AudioDirection.INPUT)
        self.assertTrue(source.is_default)
        self.assertTrue(source.muted)

    def test_volume_and_mute(self):
        self.backend.get_devices()
        self.backend.set_volume("output:9", 0.3)
        self.pulse.volume_set_all_chans.assert_called_once_with(self.sink, 0.3)
        self.backend.set_mute("output:9", True)
        self.pulse.sink_mute.assert_called_once_with(9, True)
        self.backend.set_mute("input:9", False)
        self.pulse.source_mute.assert_called_once_with(9, False)

    def test_reused_index_not_written(self):
        self.backend.get_devices()
        self.pulse.sink_list.return_value = [device("different_sink", 9)]
        with self.assertRaises(DeviceUnavailable):
            self.backend.set_volume("output:9", 0.4)
        self.pulse.volume_set_all_chans.assert_not_called()

    def test_ambiguous_selector_not_written(self):
        self.backend.get_devices()
        self.pulse.source_list.return_value = [device("game_sink", 12)]
        with self.assertRaises(DeviceUnavailable):
            self.backend.set_mute("output:9", True)
        self.pulse.sink_mute.assert_not_called()

    def test_api_error_wrapped(self):
        self.pulse.server_info.side_effect = PulseError("disconnected")
        with self.assertRaisesRegex(AudioBackendError, "disconnected"):
            self.backend.get_devices()

    def test_disconnect(self):
        self.backend.disconnect()
        self.pulse.close.assert_called_once()
        with self.assertRaises(AudioBackendError):
            self.backend.get_devices()


if __name__ == "__main__":
    unittest.main()
