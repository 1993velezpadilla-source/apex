#!/usr/bin/env python3
"""Enable native Android immersive fullscreen for the REAL JUCE APEX Android export.

Only patches GENERATED Android Studio files after Projucer --resave. Never
changes the original Windows .jucer, JUCE Android Java source, or APEX DSP.
The old JUCE Component::setFullScreen(true) does not reliably hide native
status/navigation system bars on Android 15/16.
"""
from __future__ import annotations

from pathlib import Path
import argparse
import os
import xml.etree.ElementTree as ET

ANDROID_NS = "http://schemas.android.com/apk/res/android"
# The actual activity name is derived from the generated Projucer manifest.
# Portrait previews have a separate package from the existing landscape build.
ACTIVITY_SIMPLE_NAME = "ApexImmersiveActivity"
WINDOW_CHANGES = ("orientation", "screenSize", "smallestScreenSize", "screenLayout", "density")
JAVA_SOURCE = r"""package __APEX_PACKAGE__;

import android.os.Build;
import android.os.Bundle;
import android.content.ClipData;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.net.Uri;
import android.view.View;
import android.view.MotionEvent;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * Real JUCE activity with Android 11+ WindowInsetsController immersive mode.
 *
 * No global immersive polling timer (keeps the DAW UI thread free).
 * Reapply after focus/resume: opening plugin editors, Android permissions,
 * file picker dialogs, and returning from the notification shade can reset
 * system-bar visibility. Android's edge gestures still work normally.
 */
public final class ApexImmersiveActivity extends com.rmsl.juce.JuceActivity {
    private static final String PROJECT_MIME = "application/vnd.xziel.apex";
    private Intent consumedProjectIntent;

    // A unique URI for every snapshot, even on repeated shares of "Song.apex".
    // The manifest grants access only to the private snapshot cache.
    public static final class ApexProjectProvider extends androidx.core.content.FileProvider {
        @Override public String getType(Uri uri) { return PROJECT_MIME; }
    }

    public boolean apexShareProject(String path) {
        try {
            Uri uri = androidx.core.content.FileProvider.getUriForFile(this,
                getPackageName() + ".projectshare", new java.io.File(path));
            Intent send = new Intent(Intent.ACTION_SEND).setType(PROJECT_MIME);
            send.putExtra(Intent.EXTRA_STREAM, uri);
            send.setClipData(ClipData.newRawUri("APEX Project", uri));
            send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(Intent.createChooser(send, "Share Project"));
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    // Called once at boot, then on resume. JuceActivity sets the new intent
    // before resuming. Returning from a chooser must not reopen the project.
    public String apexTakeProjectUri() {
        Intent intent = getIntent();
        if (intent == null || intent == consumedProjectIntent
                || !Intent.ACTION_VIEW.equals(intent.getAction())) return null;
        consumedProjectIntent = intent;
        Uri uri = intent.getData();
        if (uri == null || !"content".equals(uri.getScheme()) || uri.getAuthority() == null
                || (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0) return null;
        String name = uri.getLastPathSegment();
        if (!PROJECT_MIME.equals(intent.getType()) && (name == null
                || !name.toLowerCase(java.util.Locale.ROOT).matches(".*\\.(apex|apexzip|dawproj)")))
            return null;
        return uri.toString();
    }

    // JUCE normalizes ACTION_CANCEL to mouseUp. Expose a genuine single-touch
    // lift only while JUCE dispatches it, without intercepting any event.
    private int apexReleasedPointer = -1;
    private boolean apexSingleContact;
    public int apexReleasedPointerId() { return apexReleasedPointer; }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) apexSingleContact = true;
        if (action == MotionEvent.ACTION_CANCEL || event.getPointerCount() != 1)
            apexSingleContact = false;
        int previous = apexReleasedPointer;
        apexReleasedPointer = action == MotionEvent.ACTION_UP && apexSingleContact
                ? com.rmsl.juce.ComponentPeerView.apexReleasedSource(event) : -1;
        if (action == MotionEvent.ACTION_UP) apexSingleContact = false;
        try {
            return super.dispatchTouchEvent(event);
        } finally {
            apexReleasedPointer = previous;
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Match JUCE 8 allOrientations: USER follows Android auto-rotate settings.
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_USER);
        applyApexImmersiveMode();
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyApexImmersiveMode();
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        // A fold or a density change can move a cutout without changing the
        // logical window size. JUCE owns the inset listener and safe area.
        if (hasWindowFocus()) applyApexImmersiveMode();
        getWindow().getDecorView().requestApplyInsets();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus)
            applyApexImmersiveMode();
    }

    // Same milestones as LinkAudio::readingStep. Never write the URL or raw logs.
    private static int linkReadingStep(String line) {
        if (!line.startsWith("[")) return 0;
        if (line.contains("Extracting URL:")) return 2;
        if (line.contains("Downloading webpage")) return 3;
        if (line.contains("client config")) return 4;
        if (line.contains("API JSON")) return 5;
        if (line.contains("Downloading player")) return 6;
        if (line.contains("Solving JS")) return 7;
        if (line.contains("manifest") || line.contains("m3u8 information")) return 8;
        if (line.startsWith("[info]") && line.contains("format(s):")) return 9;
        return 0;
    }

    // Called on the APEX conversion worker. Both extraction and encoding run in this app.
    public String generateLinkAudio(String url, String directory, String[] encoderArguments) {
        try {
            com.yausername.youtubedl_android.YoutubeDL extractor =
                com.yausername.youtubedl_android.YoutubeDL.getInstance();
            extractor.init(getApplicationContext());
            com.yausername.ffmpeg.FFmpeg.getInstance().init(getApplicationContext());
            com.yausername.youtubedl_android.YoutubeDLRequest request =
                new com.yausername.youtubedl_android.YoutubeDLRequest(url);
            request.addOption("--no-playlist");
            request.addOption("--socket-timeout", "25");
            request.addOption("--retries", "2");
            request.addOption("-f", "bestaudio/best");
            request.addOption("-o", directory + "/source.media");
            request.addOption("-N", "4");
            request.addOption("--newline");
            request.addOption("--progress");
            request.addOption("--no-quiet");
            request.addOption("--no-simulate");
            request.addCommands(java.util.Arrays.asList("--print-to-file",
                "before_dl:%(.{title,duration,filesize,filesize_approx,acodec})j", directory+"/media.json"));
            final java.io.File progress = new java.io.File(directory,"download.pct");
            final int[] lastPct = {-1};
            final int[] lastStep = {0};
            request.addOption("--progress-template", "download:APEXDL %(progress._percent_str)s");
            request.addOption("--cache-dir", new java.io.File(getCacheDir(),"apex-media-cache").getAbsolutePath());
            extractor.execute(request, null, true, (pct, eta, line) -> {
                if (!line.startsWith("APEXDL ")) {
                    int step = linkReadingStep(line.trim());
                    if (step > lastStep[0]) {
                        lastStep[0] = step;
                        try (java.io.FileWriter out = new java.io.FileWriter(new java.io.File(directory,"reading.step"))) {
                            out.write(Integer.toString(step));
                        } catch (java.io.IOException ignored) { }
                    }
                    return kotlin.Unit.INSTANCE;
                }
                String percent = line.substring(7).trim();
                if (!percent.endsWith("%")) return kotlin.Unit.INSTANCE;
                int value;
                try { value = (int) Float.parseFloat(percent.substring(0,percent.length()-1).trim()); }
                catch (NumberFormatException ignored) { return kotlin.Unit.INSTANCE; }
                if (value > lastPct[0]) {
                    lastPct[0] = value;
                    try (java.io.FileWriter out = new java.io.FileWriter(progress)) {
                        out.write(Integer.toString(value));
                    } catch (java.io.IOException ignored) { }
                }
                return kotlin.Unit.INSTANCE;
            });

            java.util.ArrayList<String> command = new java.util.ArrayList<>();
            command.add(new java.io.File(getApplicationInfo().nativeLibraryDir, "libffmpeg.so").getAbsolutePath());
            java.util.Collections.addAll(command, encoderArguments);
            int codecIndex=command.indexOf("-codec:a")+1;
            if (codecIndex>0) {
                java.io.File metadata=new java.io.File(directory,"media.json");
                if (metadata.isFile()) {
                    String json=new String(java.nio.file.Files.readAllBytes(metadata.toPath()),java.nio.charset.StandardCharsets.UTF_8);
                    String codec=new org.json.JSONObject(json).optString("acodec");
                    String requested=command.get(codecIndex);
                    if ((requested.equals("libmp3lame") && codec.equals("mp3"))
                            || (requested.equals("libopus") && codec.equals("opus"))
                            || (requested.equals("libvorbis") && codec.equals("vorbis"))
                            || (requested.equals("aac") && (codec.equals("aac") || codec.startsWith("mp4a.40.")))
                            || (requested.equals("flac") && codec.equals("flac"))) {
                        command.set(codecIndex,"copy");
                        if (command.size()>codecIndex+3) {command.remove(codecIndex+1);command.remove(codecIndex+1);}
                    }
                }
            }
            ProcessBuilder encoder = new ProcessBuilder(command);
            java.io.File packages = new java.io.File(getNoBackupFilesDir(), "youtubedl-android/packages");
            encoder.environment().put("LD_LIBRARY_PATH", new java.io.File(packages, "ffmpeg/usr/lib").getAbsolutePath()
                    + ":" + new java.io.File(packages, "python/usr/lib").getAbsolutePath());
            encoder.redirectErrorStream(true);
            encoder.redirectOutput(new java.io.File(directory,"encode.log"));
            Process process = encoder.start();
            if (!process.waitFor(30, java.util.concurrent.TimeUnit.MINUTES)) {
                process.destroyForcibly();
                return "Encoding timed out.";
            }
            if (process.exitValue() != 0) return "Could not encode the selected audio format.";
            return "";
        } catch (Exception failure) {
            android.util.Log.w("APEX", "Link audio conversion failed", failure);
            return "Could not read audio from this link. Check the connection and whether the media is publicly playable.";
        }
    }

    private void applyApexImmersiveMode() {
        final View decor = getWindow().getDecorView();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            final WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.setSystemBarsBehavior(
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                controller.hide(WindowInsets.Type.statusBars()
                                | WindowInsets.Type.navigationBars());
            }
        } else {
            // Project minSdk=26. Legacy flags are supported up to API 29.
            decor.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }
}
"""


BENCHMARK_ACTIVITY = """
    private ApexUiBenchmark uiBenchmark;
    public native String nativeNavigationState(boolean finishPhase);

    public void startApexUiBenchmark(int x, int y, int width, int height) {
        if (uiBenchmark != null) uiBenchmark.stop();
        uiBenchmark = new ApexUiBenchmark(this, x, y, width, height);
        uiBenchmark.start();
    }

    @Override protected void onDestroy() {
        if (uiBenchmark != null) uiBenchmark.stop();
        super.onDestroy();
    }
"""


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--project", type=Path,
        default=Path("My DAW/DAW_Core/Builds/AndroidFull"))
    parser.add_argument("--benchmark", action="store_true")
    args = parser.parse_args()
    generated = args.project.resolve()
    manifest = generated / "app/src/main/AndroidManifest.xml"
    if not manifest.is_file():
        raise RuntimeError("Projucer must export the original Android app first: " + str(manifest))

    ET.register_namespace("android", ANDROID_NS)
    tree = ET.parse(manifest)
    root = tree.getroot()
    candidates = root.findall("./application/activity")
    # A LAUNCHER category alone does not make an activity launchable: the
    # MAIN action must appear in the same intent-filter. Ignore decoys.
    launcher = [
        a for a in candidates
        if any(
            any(action.get(f"{{{ANDROID_NS}}}name")
                    == "android.intent.action.MAIN"
                    for action in filt.findall("action"))
            and any(category.get(f"{{{ANDROID_NS}}}name")
                    == "android.intent.category.LAUNCHER"
                    for category in filt.findall("category"))
            for filt in a.findall("intent-filter"))
    ]
    if len(launcher) != 1:
        raise RuntimeError(f"Expected exactly one launcher Activity, found {len(launcher)}")
    activity = launcher[0]
    app = root.find("application")
    app.set(f"{{{ANDROID_NS}}}extractNativeLibs", "true")
    if not any(node.get(f"{{{ANDROID_NS}}}name") == "android.permission.INTERNET"
               for node in root.findall("uses-permission")):
        ET.SubElement(root, "uses-permission", {f"{{{ANDROID_NS}}}name": "android.permission.INTERNET"})
    app.set(f"{{{ANDROID_NS}}}icon", "@mipmap/apex_launcher")
    app.set(f"{{{ANDROID_NS}}}roundIcon", "@mipmap/apex_launcher")
    # JUCE 8/modern Android Gradle Plugin may omit the manifest's package
    # attribute entirely. Read the generated .jucer bundleIdentifier instead;
    # never guess a package or silently accept a mismatch.
    generated_jucer = generated.parent.parent / "DAW_Core_AndroidFull.jucer"
    if not generated_jucer.is_file():
        raise RuntimeError("Missing generated APEX Android .jucer: " + str(generated_jucer))
    project_package = ET.parse(generated_jucer).getroot().get("bundleIdentifier", "")
    manifest_package = root.get("package", "").strip()
    if manifest_package and manifest_package != project_package:
        raise RuntimeError("Android manifest/.jucer package mismatch: "
                           + manifest_package + " != " + project_package)
    package = manifest_package or project_package
    if package not in ("com.xziel.apex.fulltest", "com.xziel.apex.mobileportrait",
                       "com.xziel.apex.zoomrewrite", "com.xziel.apex.framecache",
                       "com.xziel.apex.tunelivepreview", "com.xziel.apex.lite"):
        raise RuntimeError("Unexpected APEX Android package: " + package)
    if package == "com.xziel.apex.lite":
        for node in (app, activity):
            node.set(f"{{{ANDROID_NS}}}label", "APEX Lite")
            node.set(f"{{{ANDROID_NS}}}icon", "@mipmap/apex_lite_launcher")
        app.set(f"{{{ANDROID_NS}}}roundIcon", "@mipmap/apex_lite_launcher")
    # Preview application IDs can differ from their Java namespace. Bind JUCE's
    # share provider to the installed package so the legacy app can coexist.
    for provider in root.findall("./application/provider"):
        if provider.get(f"{{{ANDROID_NS}}}name") == "com.rmsl.juce.JuceSharingContentProvider":
            provider.set(f"{{{ANDROID_NS}}}authorities", "${applicationId}.sharingcontentprovider")
    android_activity = package + "." + ACTIVITY_SIMPLE_NAME
    old = activity.get(f"{{{ANDROID_NS}}}name", "")
    if old not in ("com.rmsl.juce.JuceActivity", android_activity,
                   "." + ACTIVITY_SIMPLE_NAME, ACTIVITY_SIMPLE_NAME):
        raise RuntimeError("Unexpected launcher activity; refuse unsafe patch: " + old)
    # Do not leave a second non-launcher Activity with the same class name.
    # Validate before writing the manifest or generating Java source.
    if any(a is not activity and a.get(f"{{{ANDROID_NS}}}name") in
           (android_activity, "." + ACTIVITY_SIMPLE_NAME, ACTIVITY_SIMPLE_NAME)
           for a in candidates):
        raise RuntimeError("Duplicate immersive Activity in generated manifest")
    activity.set(f"{{{ANDROID_NS}}}name", android_activity)
    activity.set(f"{{{ANDROID_NS}}}screenOrientation", "user")
    # Keep JUCE's live window across fold, split-screen and density changes.
    # Extend the exporter flags without dropping keyboard or navigation support.
    changes_key = f"{{{ANDROID_NS}}}configChanges"
    existing = activity.get(changes_key, "").split("|")
    changes = dict.fromkeys(value.strip() for value in existing if value.strip())
    changes.update(dict.fromkeys(WINDOW_CHANGES))
    activity.set(changes_key, "|".join(changes))
    activity.set(f"{{{ANDROID_NS}}}resizeableActivity", "true")
    # Android 12+ requires an explicit exported launcher. An existing false
    # value also makes the home-screen entry unable to start this Activity.
    activity.set(f"{{{ANDROID_NS}}}exported", "true")
    # Do not register APEX for generic ZIPs or unknown content. Legacy
    # archives remain selectable in the in-app picker even with opaque URIs.
    ns = f"{{{ANDROID_NS}}}"
    provider_class = android_activity + "$ApexProjectProvider"
    if not any(p.get(ns + "name") == provider_class for p in app.findall("provider")):
        provider = ET.SubElement(app, "provider", {
            ns + "name": provider_class, ns + "authorities": "${applicationId}.projectshare",
            ns + "exported": "false", ns + "grantUriPermissions": "true"})
        ET.SubElement(provider, "meta-data", {
            ns + "name": "android.support.FILE_PROVIDER_PATHS", ns + "resource": "@xml/apex_project_paths"})
    if not any(d.get(ns + "mimeType") == "application/vnd.xziel.apex"
               for d in activity.findall("./intent-filter/data")):
        for mime in ("application/vnd.xziel.apex", "application/octet-stream", "application/zip"):
            view = ET.SubElement(activity, "intent-filter")
            ET.SubElement(view, "action", {ns + "name": "android.intent.action.VIEW"})
            ET.SubElement(view, "category", {ns + "name": "android.intent.category.DEFAULT"})
            data = {ns + "scheme": "content", ns + "mimeType": mime}
            if mime == "application/vnd.xziel.apex":
                ET.SubElement(view, "data", data)
            else:
                for ext in ("apex", "apexzip", "dawproj"):
                    ET.SubElement(view, "data", {**data, ns + "host": "*",
                        ns + "pathPattern": r".*\\." + ext})
    # This comparison build uses an ephemeral signing key. Isolate its
    # storage so testing Apply never requires removing FullTest or Portrait.
    preview = {
        "feature/android-port-universal-genesis-tuner-20261221": (".apexunified", "APEX Unified"),
        "feature/ios-magenta-universal-20261221": (".magentauniversal", "APEX Universal"),
        "feature/android-port-bubblegum-dials-20261220": (".apexdials", "APEX Dials"),
        "feature/android-port-bubblegum-side-tabs-20261220": (".sidetabs", "APEX Side Tabs"),
        "feature/android-port-master-magenta-20261220": (".mastermagenta", "APEX Magenta"),
        "feature/android-port-bubblegum-current-20261220": (".apexcables", "APEX Cables"),
        "feature/android-port-adaptive-screen-20261220": (".adaptivescreen", "APEX Adaptive"),
        "feature/android-port-pulse": (".pulse", "APEX Pulse"),
        "feature/android-port-touch-flow": (".touchflow", "APEX Touch Flow"),
        "feature/android-port-floating-glass": (".floatingglass", "APEX Glass"),
        "feature/android-port-fx-hologram": (".fxhologram", "APEX FX"),
        "feature/android-port-bubblegum-glass": (".bubbleglass", "APEX Bubblegum"),
        # Builds 992 and 994 use .mixerstudio and .champagne with disposable keys.
        "feature/android-port-mixer-studio-v2": (".champagne2", "APEX Champagne 2"),
        "feature/android-port-mixer-hardware-v1": (".mixerhardware", "APEX Mixer"),
        "feature/android-port-vocal-glide": (".vocalglide", "APEX Vocal Glide"),
        "feature/android-port-studio-touch": (".studiotouch", "APEX Studio Touch"),
        "feature/android-port-buffer-output-level": (".leveltest", "APEX Level Test"),
        "feature/android-port-vocal-focus": (".vocalfocus", "APEX Vocal Focus"),
        "feature/android-port-vocal-clip-power": (".vocalpower", "APEX Vocal Power"),
        "feature/android-port-vocal-scale-controls": (".vocalscale", "APEX Vocal Scale"),
        "feature/android-port-notes-fx-copy": (".notesfx", "APEX Notes FX"),
    }.get(os.environ.get("GITHUB_REF_NAME"))
    if (preview
            and package == "com.xziel.apex.fulltest" and not args.benchmark
            and (generated / "app/build.gradle").is_file()):
        gradle = generated / "app/build.gradle"
        config = gradle.read_text(encoding="utf-8")
        suffix = 'android { defaultConfig { applicationIdSuffix "%s" } }' % preview[0]
        if suffix not in config:
            gradle.write_text(config + "\n" + suffix + "\n", encoding="utf-8")
        activity.set(f"{{{ANDROID_NS}}}label", preview[1])
    java = (generated / "app/src/main/java" / package.replace(".", "/")
            / (ACTIVITY_SIMPLE_NAME + ".java"))
    java.parent.mkdir(parents=True, exist_ok=True)
    source = JAVA_SOURCE.replace("__APEX_PACKAGE__", package)
    if args.benchmark:
        if package != "com.xziel.apex.mobileportrait":
            raise RuntimeError("The runtime benchmark requires the portrait preview")
        benchmark = Path(__file__).resolve().parents[1] / "Source/ApexUiBenchmark.java"
        (java.parent / "ApexUiBenchmark.java").write_text(
            benchmark.read_text(encoding="utf-8").replace("__APEX_PACKAGE__", package),
            encoding="utf-8")
        marker = "    @Override\n    protected void onCreate"
        source = source.replace(marker, BENCHMARK_ACTIVITY + marker, 1)
    if args.benchmark or package in ("com.xziel.apex.zoomrewrite",
                                     "com.xziel.apex.framecache",
                                     "com.xziel.apex.tunelivepreview"):
        activity.set(f"{{{ANDROID_NS}}}hardwareAccelerated", "true")
    gradle = generated / "app/build.gradle"
    if gradle.is_file():
        config = gradle.read_text(encoding="utf-8")
        # FileProvider pulls in the merged Kotlin runtime. Resolve the old
        # JDK7/JDK8 shims pulled in by other dependencies at that same version.
        deps = []
        if "androidx.core:core:" not in config:
            deps.append("implementation 'androidx.core:core:1.13.1'")
        if "org.jetbrains.kotlin:kotlin-bom:" not in config:
            deps.append("implementation platform('org.jetbrains.kotlin:kotlin-bom:1.8.22')")
        if deps:
            gradle.write_text(config + "\ndependencies {\n    " + "\n    ".join(deps) + "\n}\n",
                              encoding="utf-8")
    paths = generated / "app/src/main/res/xml/apex_project_paths.xml"
    paths.parent.mkdir(parents=True, exist_ok=True)
    paths.write_text('<paths><cache-path name="project" path="APEX-ProjectShares/" /></paths>\n',
                     encoding="utf-8")
    tree.write(manifest, encoding="utf-8", xml_declaration=True)
    java.write_text(source, encoding="utf-8")

    # Audit checks: both manifest and full generated class MUST agree.
    again = ET.parse(manifest)
    # A generated manifest can contain other activities before the launcher.
    # Verify the patched activity by its exact name, never by XML position.
    matching = [
        a for a in again.getroot().findall("./application/activity")
        if a.get(f"{{{ANDROID_NS}}}name") == android_activity
    ]
    if (len(matching) != 1
            or matching[0].get(f"{{{ANDROID_NS}}}screenOrientation") != "user"
            or matching[0].get(f"{{{ANDROID_NS}}}resizeableActivity") != "true"
            or matching[0].get(changes_key) != "|".join(changes)
            or matching[0].get(f"{{{ANDROID_NS}}}exported") != "true"):
        raise RuntimeError("Immersive launcher verification failed")
    if "WindowInsetsController" not in java.read_text(encoding="utf-8"):
        raise RuntimeError("Immersive activity Java verification failed")
    print(f"[APEX ANDROID IMMERSIVE] activity {old} -> {android_activity}")
    print("[APEX ANDROID ROTATION] manifest=user; Java=user; JUCE=allOrientations")
    print(f"[APEX ANDROID IMMERSIVE] manifest={manifest}")
    print(f"[APEX ANDROID IMMERSIVE] source={java}")
    print("[APEX ANDROID IMMERSIVE] lifecycle: onCreate/onResume/onWindowFocusChanged")
    print("[APEX ANDROID IMMERSIVE] Android >=30 native system bars, 26-29 fallback")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
