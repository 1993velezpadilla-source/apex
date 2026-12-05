import unittest
from playlist_fallback_attribution import attribute
from test_playlist_v20_qualification import fixture


def evidence():
    return fixture().replace("forced_owner_max_us=100",
                             "forced_owner_max_us=100 forced_startup_us=220")


class AttributionTests(unittest.TestCase):
    def test_pairs(self):
        report = attribute(evidence())
        self.assertEqual(len(report["pairs"]), 24)
        self.assertFalse(report["productionAuthorized"])
        self.assertTrue(all(p["owner_max_delta_us"] == 0 for p in report["pairs"]))
        self.assertTrue(all(p["startup_mean_delta_us"] == 0 for p in report["pairs"]))

    def test_missing(self):
        with self.assertRaises(ValueError):
            attribute(evidence().rsplit("\n", 1)[0])

    def test_timing_hold(self):
        report = attribute(evidence().replace("forced_owner_max_us=100", "forced_owner_max_us=20000"))
        self.assertEqual(report["timing"], "HOLD")
        self.assertFalse(report["productionAuthorized"])

    def test_missing_startup(self):
        with self.assertRaises((ValueError, KeyError)):
            attribute(fixture())


if __name__ == "__main__":
    unittest.main()
