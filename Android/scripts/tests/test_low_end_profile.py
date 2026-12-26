"""Validate the low-end emulator gate without a device or package reset."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

script = Path(__file__).resolve().parents[1] / "run_ui_runtime_benchmark.py"
spec = importlib.util.spec_from_file_location("runtime_benchmark", script)
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


class LowEndBenchmarkTest(unittest.TestCase):
    def profile(self, memory, cores, reject=False, requested=2048):
        data = {
            ("shell", "cat", "/proc/meminfo"): f"MemTotal:  {memory} kB\nMemFree: 9000 kB",
            ("shell", "nproc"): str(cores),
            ("shell", "getprop", "ro.build.version.sdk"): "33",
            ("shell", "getprop", "ro.product.cpu.abi"): "x86_64",
        }
        with tempfile.TemporaryDirectory() as directory, patch.object(
                bench, "adb", side_effect=lambda *args: data[args]):
            if reject:
                with self.assertRaisesRegex(RuntimeError, "CPU and memory limits"):
                    bench.capture_low_end_profile(Path(directory), requested)
            else:
                bench.capture_low_end_profile(Path(directory), requested)
            return json.loads((Path(directory) / "profile.json").read_text())

    def test_only_two_core_constrained_guest(self):
        self.assertEqual(self.profile(1999000, 2)["api_level"], 33)
        self.profile(1999000, 4, reject=True)
        self.profile(1000000, 2, reject=True)
        # Actual MemTotal from the previous auto-enlarged API 35 guest.
        self.assertEqual(self.profile(2532420, 2, reject=True)["guest_visible_KiB"], 2532420)

    def test_four_gib_guest_cannot_fall_back_to_two_or_three(self):
        for mib in (3584, 4000, 4096):
            profile = self.profile(mib * 1024, 2, requested=4096)
            self.assertEqual(profile["requested_MiB"], 4096)
            self.assertEqual(profile["guest_visible_KiB"], mib * 1024)
        for mib in (2048, 3072, 3583, 4097, 6144):
            self.profile(mib * 1024, 2, reject=True, requested=4096)
        self.profile(4000 * 1024, 4, reject=True, requested=4096)

    def test_no_physical_device_reset(self):
        with patch.object(bench, "adb", return_value="0") as adb, \
                patch("sys.argv", ["bench", "--low-end", "--apk", "test.apk"]):
            with self.assertRaisesRegex(RuntimeError, "not an emulator"):
                bench.main()
            adb.assert_called_once_with("shell", "getprop", "ro.kernel.qemu")

    def test_unknowns_and_reset_do_not_report_zero_xruns(self):
        for initial, final, expected in ((-1, 0, None), (7, 0, None), (2, 2, 0), (4, 7, 3)):
            row, = bench.profile_summary([dict(
                phase="pan", ui_interval_p95_ms=16.7, windowTotalMs=dict(count=0, p95=0),
                before=dict(audioCallbacks=10, audioXRuns=initial),
                after=dict(audioCallbacks=27, audioXRuns=final))])
            self.assertEqual(row["xruns"], expected)
            self.assertEqual(row["audio_callbacks"], 17)
            self.assertIsNone(row["window_p95_ms"])


if __name__ == "__main__":
    unittest.main()
