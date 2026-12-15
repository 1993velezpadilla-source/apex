#!/usr/bin/env python3
"""Check the pinned JNI edit and its fail-closed/idempotent behavior."""
from pathlib import Path
import importlib.util
import sys
import unittest

script = Path(__file__).resolve().parents[1] / "enable_document_truncation.py"
spec = importlib.util.spec_from_file_location("document_truncation", script)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
source = module.SIGNATURE_BEFORE + "\n" + module.CALL_BEFORE


class DocumentTruncationTest(unittest.TestCase):
    def test_pinned_source_and_only_intended_changes(self):
        updated = module.patch(source)
        self.assertEqual(updated.count(module.SIGNATURE_AFTER), 1)
        self.assertEqual(updated.count(module.CALL_AFTER), 1)
        # The edit leaves all other file, input, provider and JNI logic intact.
        restored = updated.replace(module.SIGNATURE_AFTER, module.SIGNATURE_BEFORE).replace(module.CALL_AFTER, module.CALL_BEFORE)
        original = source.replace(module.SIGNATURE_AFTER, module.SIGNATURE_BEFORE).replace(module.CALL_AFTER, module.CALL_BEFORE)
        self.assertEqual(restored, original)

    def test_idempotent(self):
        updated = module.patch(source)
        self.assertEqual(module.patch(updated), updated)

    def test_unknown_signature_rejected(self):
        with self.assertRaises(ValueError):
            module.patch("unexpected dependency")

    def test_ambiguous_match_rejected(self):
        original = source.replace(module.SIGNATURE_AFTER, module.SIGNATURE_BEFORE).replace(module.CALL_AFTER, module.CALL_BEFORE)
        with self.assertRaises(ValueError):
            module.patch(original + "\n" + module.CALL_BEFORE)


if __name__ == "__main__":
    if len(sys.argv)>1:
        source = (Path(sys.argv.pop(1)) / "modules/juce_core/native/juce_Files_android.cpp").read_text(encoding="utf-8")
    unittest.main()
