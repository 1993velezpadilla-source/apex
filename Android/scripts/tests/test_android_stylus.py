"""Exercise the peer fragment with host Java, plus the actual pinned JUCE when present."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ANDROID = Path(__file__).resolve().parents[2]
JUCE = Path(os.environ.get("JUCE_ROOT", ANDROID.parent / "third_party/JUCE"))
sys.path.insert(0, str(ANDROID / "scripts"))
from configure_android_stylus import configure_stylus


class StylusTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("java"), "Requires a JDK")
    def test_java_dispatch(self):
        fragment = (ANDROID / "Source/ApexAndroidStylus.java.inc").read_text()
        harness = (Path(__file__).parent / "StylusHarness.java.in").read_text()
        native = "private static native void handleApexPen(long host, int action, float x, float y, long time);"
        self.assertIn(native, fragment)
        harness = harness.replace("// PEER", fragment.replace(native, ""))
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "StylusHarness.java"
            source.write_text(harness)
            subprocess.run(["java", "-ea", str(source)], check=True)

    @unittest.skipUnless(JUCE.is_dir(), "Set JUCE_ROOT to test against JUCE 8.0.12")
    def test_pinned_peer_and_rerun(self):
        with tempfile.TemporaryDirectory() as tmp:
            gui = Path(tmp) / "juce_gui_basics"
            shutil.copytree(JUCE / "modules/juce_gui_basics", gui)
            configure_stylus(gui)
            java = gui / "native/javaopt/app/com/rmsl/juce/ComponentPeerView.java"
            native = gui / "native/juce_Windowing_android.cpp"
            first = (java.read_bytes(), native.read_bytes())
            configure_stylus(gui)
            self.assertEqual(first, (java.read_bytes(), native.read_bytes()))
            self.assertEqual(java.read_text().count("public boolean onTouchEvent"), 1)
            self.assertEqual(native.read_text().count('"handleApexPen", "(JIFFJ)V"'), 1)
            self.assertIn("apexForgetPen();", native.read_text())
            self.assertIn("apexPencilCancelled", (gui / "buttons/juce_Button.cpp").read_text())
            self.assertIn("addSource (100, MouseInputSource::InputSourceType::pen);",
                          (gui / "detail/juce_MouseInputSourceList.h").read_text())
            self.assertIn("return lastPointerState.position;",
                          (gui / "detail/juce_MouseInputSourceImpl.h").read_text())


if __name__ == "__main__":
    unittest.main()
