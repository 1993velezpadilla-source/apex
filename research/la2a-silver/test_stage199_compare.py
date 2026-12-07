import copy
import json
import unittest
from pathlib import Path
from stage199_compare import compare

REFERENCE = Path(__file__).resolve().parents[1] / "rea-tools/evidence/comparison/comparison.json"

class ComparatorTests(unittest.TestCase):
    def setUp(self):
        self.ref = json.loads(REFERENCE.read_text(encoding="utf-8"))
    def test_archived_baseline_arithmetic(self):
        result = compare(self.ref, self.ref)
        for actual, archived in [("response_gain","response_gain_db"),("h2","harmonic_h2_db"),("h3","harmonic_h3_db"),("ladder_gain","ladder_gain_db")]:
            for field in ("n","mean_abs","max_abs"):
                self.assertAlmostEqual(result[actual][field], self.ref["metrics"][archived][field], places=8)
    def test_missing_tone_rejected(self):
        candidate = copy.deepcopy(self.ref)
        candidate["cases"]["response-36"]["tones"].pop()
        with self.assertRaises(ValueError):
            compare(self.ref, candidate)
    def test_nonfinite_rejected(self):
        candidate = copy.deepcopy(self.ref)
        candidate["cases"]["harmonic-6"]["rows"][0]["apex_h2_dbc"] = float("nan")
        with self.assertRaises(ValueError):
            compare(self.ref, candidate)
    def test_input_level_mismatch_rejected(self):
        candidate = copy.deepcopy(self.ref)
        candidate["cases"]["harmonic-6"]["rows"][0]["input_dbfs"] += 1
        with self.assertRaises(ValueError):
            compare(self.ref, candidate)

if __name__ == "__main__":
    unittest.main()
