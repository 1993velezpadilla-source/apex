"""Synthetic contract tests; never substitute these rows for real run evidence."""
import unittest
from playlist_activation_evidence import assess


def fixture():
    rows = [
        "[PLAYLIST-CONTROLLED-PUBLICATION] rounds=32 forced=32 writes=128 compared=16384 max_delta=0.000000000 publication_failures=0 pcm_failures=0",
        "[PLAYLIST-CACHE-STRESS] rounds=128 writes=512 callbacks=256 overlap=0 contended_p99_us=100.000 contended_max_us=120.000 settled_p99_us=90.000 settled_max_us=110.000 budget_us=1451.247 contended_overruns=0 settled_overruns=0 publication_failures=0 pcm_failures=0",
        "[PLAYLIST-CACHE-PCM] settled_samples=16384 max_delta=0.000000000 sign_failures=0",
    ]
    for tracks in (16,32):
        for block in (64,256,512):
            rows.append(f"[PLAYLIST-DENSE-STRESS] tracks={tracks} block={block} callbacks=128 segments=256 p50_us=50.000 p99_us=100.000 max_us=120.000 budget_us={block*1e6/44100:.3f} overruns=0 failures=0 nonfinite=0 peak=0.200000000")
    return "\n".join(rows)


class GateTests(unittest.TestCase):
    def test_complete(self):
        result = assess(fixture())
        self.assertEqual((result["functional"], result["timing"]), ("PASS", "PASS"))
        self.assertEqual(len(result["dense"]), 6)
        self.assertTrue(result["observations"])

    def test_missing_row(self):
        result = assess("\n".join(fixture().splitlines()[:-1]))
        self.assertEqual(result["functional"], "FAIL")

    def test_duplicate_cell(self):
        result = assess(fixture().replace("tracks=32 block=512", "tracks=16 block=512"))
        self.assertEqual(result["functional"], "FAIL")

    def test_missing_forced_overlap(self):
        self.assertEqual(assess(fixture().replace("forced=32", "forced=0"))["functional"], "FAIL")

    def test_pcm_error(self):
        self.assertEqual(assess(fixture().replace("max_delta=0.000000000", "max_delta=0.001"))["functional"], "FAIL")

    def test_deadline_overrun(self):
        result = assess(fixture().replace("overruns=0 failures=0", "overruns=1 failures=0", 1))
        self.assertEqual((result["functional"], result["timing"]), ("PASS", "HOLD"))

    def test_max_above_budget(self):
        result = assess(fixture().replace("max_us=120.000 budget_us=1451.247", "max_us=1600.000 budget_us=1451.247", 1))
        self.assertEqual(result["timing"], "HOLD")

    def test_decimal_comma(self):
        self.assertEqual(assess(fixture().replace("0.200000000", "0,200000000"))["functional"], "PASS")

    def test_nonfinite_rejected(self):
        with self.assertRaises(ValueError):
            assess(fixture().replace("peak=0.200000000", "peak=nan"))

    def test_duplicate_field_rejected(self):
        with self.assertRaises(ValueError):
            assess(fixture().replace("forced=32", "forced=32 forced=0"))


if __name__ == "__main__":
    unittest.main()
