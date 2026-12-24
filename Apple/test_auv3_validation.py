"""Exercise the simulator test driver without starting a device."""
from contextlib import redirect_stdout
from io import StringIO
import subprocess
import unittest
from unittest.mock import Mock, call, patch

import test_mobile_auv3 as au
import test_mobile_display as display


class SimulatorValidation(unittest.TestCase):
    wait = "WAIT Track FX registration\n"
    track = "Picker AUv3 AudioUnit:Effects/aumf,RgMu,RdgT Stereo Music Gain\n"
    master = "Picker AUv3 AudioUnit:Effects/aufx,AxHf,Xzil APEX Half Gain\n"
    editor = ("PASS outside control active with native editor open\n"
              "PASS native AU editor mounted and closed\n")
    audio = ("FX 0.250000 -0.125000\nBypass 0.500000 -0.250000\n"
             "Restored 0.250000 -0.125000\nPASS AUv3\n")

    def probe(self, messages, live=True):
        marker, data = Mock(), Mock()
        marker.read_text.side_effect = messages
        data.rglob.return_value = iter([marker])
        with redirect_stdout(StringIO()), patch.object(au, "time") as timer, \
                patch.object(au, "install_fixture") as install:
            timer.monotonic.side_effect = range(0, 1200, 60)
            au.wait_for_probe(data, "device", "model", live)
            return install

    def test_live_search_remains_open_while_installing_once(self):
        result = self.wait + self.track + self.audio
        self.probe([self.wait, self.wait, self.wait, result]).assert_called_once_with("device", live=True)

    def test_reject_preinstalled_or_duplicate_effect(self):
        with self.assertRaisesRegex(RuntimeError, "before fixture installation"):
            self.probe([self.wait + self.track + self.audio])
        with self.assertRaisesRegex(RuntimeError, "through the FX picker"):
            self.probe([self.wait, self.wait + self.track * 2 + self.audio])

    def test_no_registration_still_fails(self):
        with self.assertRaisesRegex(RuntimeError, "live registration.*scans 4"):
            self.probe([self.wait + "Catalog scans 4\n"] * 5)

    def test_reject_bad_audio_and_missing_view(self):
        with self.assertRaisesRegex(RuntimeError, "incomplete or duplicated"):
            self.probe([self.master + self.editor + "PASS AUv3\n"], live=False)
        with self.assertRaisesRegex(RuntimeError, "vendor editor"):
            self.probe([self.master + self.audio], live=False)
        self.probe([self.master + self.editor + self.audio], live=False).assert_not_called()

    @patch.object(display, "sim")
    def test_retry_only_boot_timeout_for_this_simulator(self, sim):
        sim.side_effect = [subprocess.TimeoutExpired("bootstatus", 480), "ready"]
        with redirect_stdout(StringIO()):
            display.boot_simulator("device")
        self.assertEqual(sim.call_args_list, [call("bootstatus", "device", "-b", timeout=480),
                                             call("bootstatus", "device", "-b", timeout=300)])
        sim.reset_mock()
        sim.side_effect = subprocess.CalledProcessError(1, "bootstatus")
        with self.assertRaises(subprocess.CalledProcessError):
            display.boot_simulator("device")
        self.assertEqual(sim.call_count, 1)


if __name__ == "__main__":
    unittest.main()
