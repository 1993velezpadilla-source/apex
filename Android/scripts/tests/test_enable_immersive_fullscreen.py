#!/usr/bin/env python3
"""Generated JUCE Android manifest / immersive Activity regressions."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

SCRIPT = Path(__file__).resolve().parents[1] / "enable_immersive_fullscreen.py"
ANDROID_NS = "http://schemas.android.com/apk/res/android"


class ImmersiveManifestTests(unittest.TestCase):
    def run_patch(self, bundle, manifest_package=None, extra_activity_first=False,
                  launcher_exported=None, decoy_launcher_only_first=False, rerun=False, duplicate_launcher=False, split_launcher_filters=False, launcher_name="com.rmsl.juce.JuceActivity", duplicate_target_activity=False,
                  champagne=False, bubblegum=False, ref_name=None, expected_preview=None,
                  initial_changes=None):
        with tempfile.TemporaryDirectory() as temporary:
            core = Path(temporary) / "DAW_Core"
            generated = core / "Builds" / "AndroidFull"
            manifest = generated / "app/src/main/AndroidManifest.xml"
            manifest.parent.mkdir(parents=True)

            project = ET.Element("JUCERPROJECT", bundleIdentifier=bundle)
            ET.ElementTree(project).write(
                core / "DAW_Core_AndroidFull.jucer", encoding="utf-8")

            attributes = {} if manifest_package is None else {"package": manifest_package}
            root = ET.Element("manifest", attributes)
            app = ET.SubElement(root, "application")
            ET.SubElement(app, "provider", {
                f"{{{ANDROID_NS}}}name": "com.rmsl.juce.JuceSharingContentProvider",
                f"{{{ANDROID_NS}}}authorities": bundle + ".sharingcontentprovider"})

            if extra_activity_first:
                ET.SubElement(app, "activity", {
                    f"{{{ANDROID_NS}}}name": "com.example.UnrelatedActivity"})
            if decoy_launcher_only_first:
                decoy = ET.SubElement(app, "activity", {
                    f"{{{ANDROID_NS}}}name": "com.example.CategoryOnlyDecoy"})
                decoy_filter = ET.SubElement(decoy, "intent-filter")
                ET.SubElement(decoy_filter, "category", {
                    f"{{{ANDROID_NS}}}name": "android.intent.category.LAUNCHER"})
            launcher_attributes = {
                f"{{{ANDROID_NS}}}name": launcher_name}
            if initial_changes is not None:
                launcher_attributes[f"{{{ANDROID_NS}}}configChanges"] = initial_changes
                launcher_attributes[f"{{{ANDROID_NS}}}resizeableActivity"] = "false"
            if launcher_exported is not None:
                launcher_attributes[f"{{{ANDROID_NS}}}exported"] = launcher_exported
            activity = ET.SubElement(app, "activity", launcher_attributes)
            filt = ET.SubElement(activity, "intent-filter")
            ET.SubElement(filt, "action", {
                f"{{{ANDROID_NS}}}name": "android.intent.action.MAIN"})
            ET.SubElement(filt, "category", {
                f"{{{ANDROID_NS}}}name": "android.intent.category.LAUNCHER"})
            if split_launcher_filters:
                # MAIN and LAUNCHER in different filters are not a launcher.
                filt.remove(filt.find("category"))
                other_filter = ET.SubElement(activity, "intent-filter")
                ET.SubElement(other_filter, "category", {
                    f"{{{ANDROID_NS}}}name": "android.intent.category.LAUNCHER"})
            if duplicate_target_activity:
                ET.SubElement(app, "activity", {
                    f"{{{ANDROID_NS}}}name": ("ApexImmersiveActivity" if duplicate_target_activity == "bare" else (".ApexImmersiveActivity" if duplicate_target_activity == "relative" else bundle + ".ApexImmersiveActivity"))})
            if duplicate_launcher:
                other = ET.SubElement(app, "activity", {
                    f"{{{ANDROID_NS}}}name": "com.example.OtherLauncher"})
                other_filter = ET.SubElement(other, "intent-filter")
                ET.SubElement(other_filter, "action", {
                    f"{{{ANDROID_NS}}}name": "android.intent.action.MAIN"})
                ET.SubElement(other_filter, "category", {
                    f"{{{ANDROID_NS}}}name": "android.intent.category.LAUNCHER"})
            ET.ElementTree(root).write(manifest, encoding="utf-8")
            original_manifest = manifest.read_bytes()
            env = os.environ.copy()
            if champagne or bubblegum or ref_name:
                env["GITHUB_REF_NAME"] = ref_name or ("feature/android-port-bubblegum-glass" if bubblegum
                                                     else "feature/android-port-mixer-studio-v2")
                gradle = generated / "app/build.gradle"
                gradle.write_text("android {}\n", encoding="utf-8")

            run = subprocess.run(
                [sys.executable, str(SCRIPT), "--project", str(generated)],
                capture_output=True, text=True, check=False, env=env)
            java = (generated / "app/src/main/java" /
                    bundle.replace(".", "/") / "ApexImmersiveActivity.java")
            if run.returncode == 0:
                root = ET.parse(manifest).getroot()
                self.assertEqual(root.find("./application/provider").get(f"{{{ANDROID_NS}}}authorities"),
                                 "${applicationId}.sharingcontentprovider")
                activities = root.findall("./application/activity")
                patched = next(a for a in activities
                               if a.get(f"{{{ANDROID_NS}}}name")
                               == bundle + ".ApexImmersiveActivity")
                if bundle == "com.xziel.apex.lite":
                    for node in (root.find("application"), patched):
                        self.assertEqual(node.get(f"{{{ANDROID_NS}}}label"), "APEX Lite")
                        self.assertEqual(node.get(f"{{{ANDROID_NS}}}icon"), "@mipmap/apex_lite_launcher")
                if extra_activity_first:
                    self.assertEqual(activities[0].get(f"{{{ANDROID_NS}}}name"),
                                     "com.example.UnrelatedActivity")
                    self.assertNotIn(f"{{{ANDROID_NS}}}configChanges", activities[0].attrib)
                    self.assertNotIn(f"{{{ANDROID_NS}}}resizeableActivity", activities[0].attrib)
                self.assertEqual(patched.get(f"{{{ANDROID_NS}}}name"),
                                 bundle + ".ApexImmersiveActivity")
                self.assertEqual(patched.get(f"{{{ANDROID_NS}}}screenOrientation"),
                                 "user")
                self.assertEqual(patched.get(f"{{{ANDROID_NS}}}resizeableActivity"), "true")
                previous = [v.strip() for v in (initial_changes or "").split("|") if v.strip()]
                required = {"screenLayout", "orientation", "screenSize", "smallestScreenSize", "density"}
                changes = patched.get(f"{{{ANDROID_NS}}}configChanges", "").split("|")
                self.assertCountEqual(changes, required.union(previous))
                self.assertEqual(patched.get(f"{{{ANDROID_NS}}}exported"),
                                 "true")
                ns = f"{{{ANDROID_NS}}}"
                providers = [node for node in root.findall("./application/provider")
                             if node.get(ns + "authorities") == "${applicationId}.projectshare"]
                self.assertEqual(len(providers), 1)
                provider = providers[0]
                self.assertEqual(provider.get(ns + "name"), bundle + ".ApexImmersiveActivity$ApexProjectProvider")
                self.assertEqual(provider.get(ns + "exported"), "false")
                self.assertEqual(provider.get(ns + "grantUriPermissions"), "true")
                self.assertEqual(provider.find("meta-data").get(ns + "resource"), "@xml/apex_project_paths")
                paths = ET.parse(generated / "app/src/main/res/xml/apex_project_paths.xml").getroot()
                self.assertEqual([(p.tag, p.get("path")) for p in paths],
                                 [("cache-path", "APEX-ProjectShares/")])
                project_types = [d for f in patched.findall("intent-filter")
                                 if any(a.get(ns + "name") == "android.intent.action.VIEW"
                                        for a in f.findall("action")) for d in f.findall("data")]
                self.assertEqual(len(project_types), 7)
                self.assertTrue(all(d.get(ns + "scheme") == "content" for d in project_types))
                self.assertEqual([d.get(ns + "mimeType") for d in project_types
                                  if d.get(ns + "pathPattern") is None], ["application/vnd.xziel.apex"])
                self.assertEqual({d.get(ns + "pathPattern") for d in project_types
                                  if d.get(ns + "mimeType") == "application/octet-stream"},
                                 {r".*\\.apex", r".*\\.apexzip", r".*\\.dawproj"})
                self.assertTrue(java.is_file())
                source = java.read_text(encoding="utf-8")
                self.assertIn("Intent.createChooser(send", source)
                self.assertIn("send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)", source)
                self.assertNotIn("Intent.FLAG_GRANT_WRITE_URI_PERMISSION", source)
                self.assertIn("intent == consumedProjectIntent", source)
                gradle_config = generated / "app/build.gradle"
                if gradle_config.is_file():
                    self.assertEqual(gradle_config.read_text().count("androidx.core:core:"), 1)
                    self.assertEqual(gradle_config.read_text().count("implementation platform('org.jetbrains.kotlin:kotlin-bom:1.8.22')"), 1)
                self.assertIn("WindowInsetsController", source)
                self.assertIn("public int apexReleasedPointerId()", source)
                self.assertIn("action == MotionEvent.ACTION_CANCEL || event.getPointerCount() != 1", source)
                self.assertIn("action == MotionEvent.ACTION_UP && apexSingleContact", source)
                self.assertIn("com.rmsl.juce.ComponentPeerView.apexReleasedSource(event)", source)
                self.assertIn("return super.dispatchTouchEvent(event);", source)
                self.assertIn("apexReleasedPointer = previous;", source)
                self.assertIn("SCREEN_ORIENTATION_USER", source)
                self.assertIn("super.onConfigurationChanged(newConfig);", source)
                self.assertIn("if (hasWindowFocus()) applyApexImmersiveMode();", source)
                self.assertIn("getWindow().getDecorView().requestApplyInsets();", source)
                self.assertNotIn("setOnApplyWindowInsetsListener", source)
                self.assertNotIn("setPadding(", source)
                # Fullscreen must survive permission dialogs, plugin editors,
                # notification shade and focus changes without a polling timer.
                self.assertIn("protected void onResume()", source)
                self.assertIn("onWindowFocusChanged(boolean hasFocus)", source)
                self.assertIn("if (hasFocus)", source)
                self.assertIn("BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE", source)
                self.assertIn("WindowInsets.Type.statusBars()", source)
                self.assertIn("WindowInsets.Type.navigationBars()", source)
                self.assertIn("SYSTEM_UI_FLAG_IMMERSIVE_STICKY", source)
                self.assertIn("SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION", source)
                self.assertNotIn("SCREEN_ORIENTATION_PORTRAIT", source)
                if rerun:
                    first_manifest = manifest.read_bytes()
                    first_java = java.read_bytes()
                    second = subprocess.run(
                        [sys.executable, str(SCRIPT), "--project", str(generated)],
                        capture_output=True, text=True, check=False, env=env)
                    self.assertEqual(second.returncode, 0, second.stderr)
                    self.assertEqual(manifest.read_bytes(), first_manifest)
                    self.assertEqual(java.read_bytes(), first_java)
                if ref_name:
                    config = gradle.read_text(encoding="utf-8")
                    if expected_preview:
                        suffix, label = expected_preview
                        self.assertEqual(patched.get(f"{{{ANDROID_NS}}}label"), label)
                        self.assertIn(f'applicationIdSuffix "{suffix}"', config)
                        self.assertEqual(config.count("applicationIdSuffix"), 1)
                    else:
                        self.assertIsNone(patched.get(f"{{{ANDROID_NS}}}label"))
                        self.assertNotIn("applicationIdSuffix", config)
                if bubblegum:
                    self.assertEqual(patched.get(f"{{{ANDROID_NS}}}label"), "APEX Bubblegum")
                    config = gradle.read_text(encoding="utf-8")
                    self.assertIn('applicationIdSuffix ".bubbleglass"', config)
                    self.assertEqual(config.count("applicationIdSuffix"), 1)
                if champagne:
                    self.assertEqual(patched.get(f"{{{ANDROID_NS}}}label"), "APEX Champagne 2")
                    config = gradle.read_text(encoding="utf-8")
                    self.assertIn('applicationIdSuffix ".champagne2"', config)
                    self.assertEqual(config.count("applicationIdSuffix"), 1)
                    self.assertNotIn(".mixerstudio", config)
                    self.assertNotIn('applicationIdSuffix ".champagne"', config)
            if run.returncode != 0:
                self.assertEqual(manifest.read_bytes(), original_manifest,
                                 "Rejected manifests must not be rewritten")
                self.assertFalse(java.exists(),
                                 "Rejected manifests must not create an Activity")
            return run

    def test_lite_rotates_without_recreating_the_activity(self):
        run = self.run_patch("com.xziel.apex.lite", initial_changes="keyboard|uiMode", rerun=True)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_adaptive_launcher_merges_juce_8_config_changes(self):
        juce = "keyboard|keyboardHidden|orientation|screenSize|navigation|smallestScreenSize|screenLayout|uiMode"
        for changes in (juce, juce + "|density", "orientation|keyboard|orientation", "screenSize"):
            with self.subTest(changes=changes):
                run = self.run_patch("com.xziel.apex.fulltest", extra_activity_first=True,
                                     initial_changes=changes, rerun=True)
                self.assertEqual(run.returncode, 0, run.stderr)

    def test_glass_previews_are_isolated_only_on_their_own_fulltest_exports(self):
        unified = "feature/android-port-universal-genesis-tuner-20261221"
        fx = "feature/android-port-fx-hologram"
        glass = "feature/android-port-floating-glass"
        pulse = "feature/android-port-pulse"
        flow = "feature/android-port-touch-flow"
        adaptive = "feature/android-port-adaptive-screen-20261220"
        dials = "feature/android-port-bubblegum-dials-20261220"
        tabs = "feature/android-port-bubblegum-side-tabs-20261220"
        magenta = "feature/android-port-master-magenta-20261220"
        for ref, bundle, expected in (
                (unified, "com.xziel.apex.fulltest", (".apexunified", "APEX Unified")),
                (unified, "com.xziel.apex.mobileportrait", None),
                (fx, "com.xziel.apex.fulltest", (".fxhologram", "APEX FX")),
                (glass, "com.xziel.apex.fulltest", (".floatingglass", "APEX Glass")),
                (pulse, "com.xziel.apex.fulltest", (".pulse", "APEX Pulse")),
                (pulse, "com.xziel.apex.mobileportrait", None),
                (flow, "com.xziel.apex.fulltest", (".touchflow", "APEX Touch Flow")),
                (flow, "com.xziel.apex.mobileportrait", None),
                (adaptive, "com.xziel.apex.fulltest", (".adaptivescreen", "APEX Adaptive")),
                (adaptive, "com.xziel.apex.mobileportrait", None),
                (dials, "com.xziel.apex.fulltest", (".apexdials", "APEX Dials")),
                (dials, "com.xziel.apex.mobileportrait", None),
                (tabs, "com.xziel.apex.fulltest", (".sidetabs", "APEX Side Tabs")),
                (tabs, "com.xziel.apex.mobileportrait", None),
                (magenta, "com.xziel.apex.fulltest", (".mastermagenta", "APEX Magenta")),
                (magenta, "com.xziel.apex.mobileportrait", None),
                (fx, "com.xziel.apex.mobileportrait", None),
                (glass, "com.xziel.apex.mobileportrait", None),
                ("main", "com.xziel.apex.fulltest", None)):
            with self.subTest(ref=ref, bundle=bundle):
                run = self.run_patch(bundle, rerun=True, ref_name=ref, expected_preview=expected)
                self.assertEqual(run.returncode, 0, run.stderr)

    def test_bubblegum_preview_coexists_with_champagne(self):
        run = self.run_patch("com.xziel.apex.fulltest", rerun=True, bubblegum=True)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_champagne_preview_coexists_with_mixer_studio(self):
        run = self.run_patch("com.xziel.apex.fulltest", rerun=True, champagne=True)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_juce8_manifest_without_package_uses_generated_project(self):
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(self.run_patch(bundle).returncode, 0)

    def test_unrelated_activity_before_launcher_is_allowed(self):
        # The generated manifest is not guaranteed to put JUCE's launcher first.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(
                    self.run_patch(bundle, extra_activity_first=True).returncode, 0)

    def test_launcher_category_without_main_action_is_ignored(self):
        # A decoy category must not trigger a false multiple-launcher error.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(
                    self.run_patch(bundle, decoy_launcher_only_first=True).returncode, 0)

    def test_reapplying_patch_preserves_generated_files(self):
        # Android exporter scripts may be rerun; patching must be idempotent.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(self.run_patch(bundle, rerun=True).returncode, 0)

    def test_duplicate_launcher_is_rejected_without_mutation(self):
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, duplicate_launcher=True)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Expected exactly one launcher Activity, found 2", run.stderr)

    def test_split_main_and_launcher_filters_are_rejected(self):
        # Android intent-filter matching requires action and category together.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, split_launcher_filters=True)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Expected exactly one launcher Activity, found 0", run.stderr)

    def test_unexpected_launcher_class_is_rejected_without_mutation(self):
        # Never replace an unrelated app entry point with the JUCE subclass.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, launcher_name="com.example.CustomActivity")
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Unexpected launcher activity; refuse unsafe patch", run.stderr)

    def test_existing_duplicate_immersive_activity_is_rejected(self):
        # A non-launcher duplicate would otherwise survive the patch and
        # make the final Android manifest ambiguous or fail its build.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, duplicate_target_activity=True)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Duplicate immersive Activity", run.stderr)

    def test_relative_duplicate_immersive_activity_is_rejected(self):
        # Android resolves .Class relative to the application package.
        # Reject a second declaration before touching generated files.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, duplicate_target_activity="relative")
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Duplicate immersive Activity", run.stderr)

    def test_bare_name_duplicate_immersive_activity_is_rejected(self):
        # A bare class name also resolves relative to the manifest package.
        # A duplicate must be rejected without changing generated files.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, duplicate_target_activity="bare")
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("Duplicate immersive Activity", run.stderr)

    def test_relative_immersive_launcher_is_normalized_idempotently(self):
        # Android permits relative activity names; a previously generated
        # manifest can use this form when the exporter is rerun.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, launcher_name=".ApexImmersiveActivity",
                                     rerun=True)
                self.assertEqual(run.returncode, 0, run.stderr)

    def test_bare_immersive_launcher_is_normalized_idempotently(self):
        # A class name without a leading dot is also package-relative.
        # Keep previously generated manifests patchable on repeated exports.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                run = self.run_patch(bundle, launcher_name="ApexImmersiveActivity",
                                     rerun=True)
                self.assertEqual(run.returncode, 0, run.stderr)

    def test_launcher_exported_false_is_repaired(self):
        # Android 12+ requires exported=true for both launchers. Reapplying
        # the patch must not regress the repaired manifest or Java activity.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(self.run_patch(bundle, launcher_exported="false",
                                                rerun=True).returncode, 0)

    def test_launcher_without_exported_is_repaired_idempotently(self):
        # Some JUCE exports omit android:exported entirely. Android 12+
        # requires it on launcher activities; patching twice must be stable.
        for bundle in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait"):
            with self.subTest(bundle=bundle):
                self.assertEqual(self.run_patch(bundle, rerun=True).returncode, 0)

    def test_isolated_frame_cache_preview_package_is_allowed(self):
        bundle = "com.xziel.apex.framecache"
        self.assertEqual(self.run_patch(bundle).returncode, 0)
        self.assertEqual(self.run_patch(bundle, rerun=True).returncode, 0)

    def test_manifest_package_matching_project_is_allowed(self):
        bundle = "com.xziel.apex.mobileportrait"
        self.assertEqual(self.run_patch(bundle, bundle).returncode, 0)

    def test_manifest_project_package_mismatch_is_rejected(self):
        run = self.run_patch("com.xziel.apex.mobileportrait", "com.xziel.apex.fulltest")
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("package mismatch", run.stderr)

    def test_unknown_project_package_is_rejected(self):
        run = self.run_patch("com.example.untrusted")
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("Unexpected APEX Android package", run.stderr)


if __name__ == "__main__":
    unittest.main()
