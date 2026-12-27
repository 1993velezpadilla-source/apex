#!/usr/bin/env python3
"""Exercise the real APEX APK on an emulator; never clear a physical device.

Record input, native arranger and Android Window timings separately.
"""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import time

PACKAGE = "com.xziel.apex.mobileportrait"
DIRECT_RENDERERS = ("direct-canvas", "optimized-canvas")
RULER_SCENES = ("ruler", "ruler-left")
PHASES = ("pan", "pinch", "unpinch", "idle", "reverse",
          "vertical-pan", "vertical-pinch", "vertical-unpinch")
COLD_SCROLL_TRAVERSALS = (
    ("pan", "return", "revisit", None),
    ("post-x-pan", "post-x-return", "post-x-revisit", "pinch"),
    ("post-y-pan", "post-y-return", "post-y-revisit", "vertical-pinch"),
)
COLD_SCROLL_PHASES = (
    *COLD_SCROLL_TRAVERSALS[0][:3], "pinch", *COLD_SCROLL_TRAVERSALS[1][:3],
    "unpinch", "idle", "reverse", "vertical-pan", "vertical-pinch",
    *COLD_SCROLL_TRAVERSALS[2][:3], "vertical-unpinch",
)


def adb(*args: str, binary: bool = False):
    result = subprocess.run(["adb", *args], capture_output=True, timeout=30, check=True)
    return result.stdout if binary else result.stdout.decode("utf-8", errors="replace")


def dump_logcat(*args: str) -> str:
    # Retry a transient logcat transport failure. The focus and gesture
    # checks still use the actual output and fail for an app that stops.
    try:
        return adb("logcat", "-d", *args)
    except subprocess.CalledProcessError as error:
        if error.returncode != 255:
            raise
        return adb("logcat", "-d", *args)


def validate_result(result: dict, scene: str, renderer: str,
                    suppress_master_preview: bool = False,
                    reuse_horizontal_bitmaps: bool = False,
                    precise_arranger_damage: bool = False,
                    retain_translated_timeline: bool = False,
                    legacy_full_tree_raster: bool = False) -> None:
    if result.get("error"):
        raise ValueError("Native benchmark error: " + str(result["error"]))
    expected = COLD_SCROLL_PHASES if result.get("cold_scroll_replay") else PHASES
    if tuple(p.get("phase") for p in result.get("phases", [])) != expected:
        raise ValueError("Missing real gesture phases")
    measured = {p["phase"]: p for p in result["phases"]}
    phases = [measured[name] for name in PHASES]
    if result.get("events", 0) < 20:
        raise ValueError("Insufficient delivered touch events")
    if not result.get("hardware_canvas"):
        raise ValueError("Activity did not use the production accelerated Android Canvas")
    gpu = renderer == "gpu"
    direct = renderer in DIRECT_RENDERERS
    optimized = renderer == "optimized-canvas"
    if result.get("renderer_requested") != renderer:
        raise ValueError("The requested renderer was not selected")
    if bool(result.get("master_preview_suppressed")) != suppress_master_preview:
        raise ValueError("Java master preview diagnostic switch mismatch")
    if bool(result.get("horizontal_bitmap_reuse")) != reuse_horizontal_bitmaps:
        raise ValueError("Java horizontal bitmap reuse switch mismatch")
    if bool(result.get("precise_arranger_damage")) != precise_arranger_damage:
        raise ValueError("Java arranger damage clipping switch mismatch")
    if bool(result.get("retain_translated_timeline")) != retain_translated_timeline:
        raise ValueError("Java retained timeline translation switch mismatch")
    if bool(result.get("legacy_full_tree_raster")) != legacy_full_tree_raster:
        raise ValueError("Java peer traversal comparison switch mismatch")
    for phase in result["phases"]:
        if phase.get("ui_callback_samples", 0) < 2:
            raise ValueError("Insufficient UI callback timing samples")
        if phase["phase"] != "idle" and phase["inputWallMs"]["count"] < 2:
            raise ValueError("No measured gesture dispatches")
        peer_count = phase["peerWallMs"]["count"]
        if (phase["peerRasterCpuMs"]["count"] != peer_count or phase["peerRasterWaitMs"]["count"] != peer_count):
            raise ValueError("Missing raster CPU versus wall-time profiling samples")
        if not gpu and phase["phase"] != "idle" and peer_count < 2:
            raise ValueError("No measured Android native window paints")
        if phase["peerTiledFrames"] != (0 if renderer == "int-array" else peer_count):
            raise ValueError("The requested native presentation path was not used")
        if phase["peerDirectFrames"] != (peer_count if direct else 0):
            raise ValueError(f"{phase['phase']} did not stay on the requested renderer "
                             f"({phase['peerDirectFrames']}/{peer_count} direct frames)")
        if direct and (phase["peerScrollTileFrames"] or phase["peerRetainedScrollFrames"]):
            raise ValueError("The direct timeline used moving bitmaps")
        if phase["peerOptimizedFrames"] != (peer_count if optimized else 0):
            raise ValueError(f"{phase['phase']} did not stay on the optimized Canvas")
        if not optimized and phase.get("peerMeanSkippedChromePixels", 0):
            raise ValueError(f"{phase['phase']} unexpectedly skipped uploads in the control")
        if phase["peerReducedTimelineFrames"] != 0:
            raise ValueError("The comparison requires native physical density")
        multi_raster = phase["peerMultiRasterFrames"]
        if not legacy_full_tree_raster and multi_raster:
            raise ValueError(f"{phase['phase']} painted the window tree more than once per frame")
        if (legacy_full_tree_raster and scene != "deep"
                and phase["phase"] in ("pan", "reverse") and not multi_raster):
            raise ValueError(f"{scene} {phase['phase']} did not exercise the 9.9.3 double traversal")
        before, after = phase["before"], phase["after"]
        if bool(after.get("masterPreviewSuppressedForBenchmark")) != suppress_master_preview:
            raise ValueError("Native master preview diagnostic switch mismatch")
        if gpu and phase["phase"] != "idle" and after.get("gpuFrames", 0) <= before.get("gpuFrames", 0):
            raise ValueError(f"OpenGL renderer did not advance during {phase['phase']}")
        if scene in ("playback", "recording"):
            if not after.get("playing") or after["playheadFrames"] <= before["playheadFrames"]:
                raise ValueError(f"Playback did not advance during {phase['phase']}")
            if after["audioCallbacks"] <= before["audioCallbacks"]:
                raise ValueError(f"Audio device callbacks did not advance during {phase['phase']}")
        for state in (before, after):
            if state.get("framePacing") != (direct or renderer == "frame-paced"):
                raise ValueError("The requested frame pacing policy did not become active")
            if state.get("tracksWindowBuffered") or state.get("timelineWindowBuffered"):
                raise ValueError("The Android navigation comparison requires direct window painting")
            if renderer == "reference" and state.get("directRowPaint"):
                raise ValueError("Reference case unexpectedly disabled row caching")
            if state.get("trackHeaderHeight") != state["laneHeight"]:
                raise ValueError("Track headers and arranger lanes are different heights")
            # Verify the REAL JNI-backed MainComponent reserved enough
            # horizontal runway to scroll past the historic 30-second edge.
            # Old 9.x APKs passed short pan tests while REC became trapped
            # near bar 15 at 120 BPM because the content stopped at 30s.
            if state.get("timelineContentSeconds", 0) < 600.0:
                raise ValueError("Android arranger still uses a short/chunked 30-second timeline")
            if state.get("timelineContentWidth", 0) < state["pps"] * 600.0 - 1.0:
                raise ValueError("Android arranged content width does not cover the reserved runway")
            if (state.get("clips", 0) > 0) != (scene not in ("empty", *RULER_SCENES)):
                raise ValueError("Requested clip/empty scene was not actually loaded")
            if state.get("backend") != ("OpenGL" if gpu else "software"):
                raise ValueError("The requested arranger backend did not become active")
    if optimized and not any(p.get("peerMeanSkippedChromePixels", 0) for p in result["phases"]):
        raise ValueError("The control textures never exercised the unchanged-pixel check")
    if phases[0]["before"]["scrollX"] == phases[0]["after"]["scrollX"]:
        raise ValueError("Pan did not move the production Viewport")
    if not reuse_horizontal_bitmaps and any(p.get("peerMeanReusedTilePixels", 0) for p in phases):
        raise ValueError("Baseline unexpectedly reused compositor bitmaps")
    if reuse_horizontal_bitmaps and any(not phases[i].get("peerScrollTileFrames") for i in (0, 4)):
        raise ValueError("Horizontal gestures did not exercise the compositor bitmap reuse path")
    retained = sum(phase["peerRetainedScrollFrames"] for phase in phases)
    if not retain_translated_timeline and retained:
        raise ValueError("Control case unexpectedly skipped the timeline body raster")
    if retain_translated_timeline and scene != "deep":
        for i in (0, 4):
            if not phases[i]["peerRetainedScrollFrames"]:
                raise ValueError(
                    f"{scene} {phases[i]['phase']} reused no precomposited timeline pixels")
    if scene == "recording":
        # The old 30-second extent trapped REC pans near bar 15 even while
        # the audio callback continued to write new samples. The benchmark
        # now starts an active take at 29s and drags right past 30s.
        if phases[0]["after"]["scrollX"] / phases[0]["after"]["pps"] <= 30.0:
            raise ValueError("Live REC scroll still clamps at the historic 30-second edge")
    for phase, direction in zip(phases[1:3], (1, -1)):
        if (phase["after"]["pps"] - phase["before"]["pps"]) * direction <= 0:
            raise ValueError(f"{phase['phase']} did not change production zoom in the expected direction")
        if phase["after"]["zoomMs"]["count"] == 0:
            raise ValueError(f"{phase['phase']} did not time the native zoom transaction")
    if phases[4]["before"]["scrollX"] == phases[4]["after"]["scrollX"]:
        raise ValueError("Reverse pan did not move the production Viewport")
    if phases[5]["after"]["scrollY"] <= phases[5]["before"]["scrollY"]:
        raise ValueError("Vertical pan did not scroll tracks")
    if renderer in ("retained", "frame-paced"):
        for phase in (phases[0], phases[4], phases[5]):
            before, after = phase["before"], phase["after"]
            if after["arrangerReusePixels"] <= before["arrangerReusePixels"]:
                raise ValueError(f"{phase['phase']} reused no rasterized arranger pixels")
            if after["arrangerRasterPixels"] <= before["arrangerRasterPixels"]:
                raise ValueError(f"{phase['phase']} drew no newly exposed arranger pixels")
            # The Android compositor previously moved a full native-density
            # cache on every horizontal scroll callback. The retained halo
            # must avoid that. Even if the viewport crosses a storage edge,
            # one rebase must serve multiple scroll events.
            if phase["phase"] in ("pan", "reverse"):
                moves = after.get("scrollEvents", 0) - before.get("scrollEvents", 0)
                rebases = after.get("arrangerCacheRebases", 0) - before.get("arrangerCacheRebases", 0)
                if moves >= 6 and rebases > max(2, moves // 3):
                    raise ValueError(
                        f"Excessive Android arranger bitmap rebases during {phase['phase']}: "
                        f"{rebases} for {moves} viewport changes")
    for phase, direction in zip(phases[6:], (1, -1)):
        if (phase["after"]["laneHeight"] - phase["before"]["laneHeight"]) * direction <= 0:
            raise ValueError(f"{phase['phase']} did not change lane height")
    for phase in phases[5:]:
        if phase["before"]["pps"] != phase["after"]["pps"]:
            raise ValueError(f"{phase['phase']} unexpectedly changed horizontal zoom")
    for phase in phases:
        for key in ("rebuilds", "waveformRefreshes"):
            if phase["before"][key] != phase["after"][key]:
                raise ValueError(f"{phase['phase']} unexpectedly changed {key}")
    before, after = phases[0]["before"], phases[0]["after"]
    # The master is a mixer channel now. Check every phase, with and
    # without the diagnostic override, for regressions in the arranger.
    for phase in phases:
        for metric in ("masterPreviewDirtyPixels", "masterPreviewUpdateCalls",
                       "masterPreviewPaintCalls", "masterPreviewBinsDrawn"):
            if phase["after"][metric] != phase["before"][metric]:
                raise ValueError(f"Master waveform still active in {phase['phase']} ({metric})")
    if scene == "recording":
        if (not before.get("recording") or not after.get("recording")
                or not after.get("recordingInputAvailable")
                or after["recordedFrames"] <= before["recordedFrames"]
                or after["liveWaveformPaints"] <= before["liveWaveformPaints"]):
            raise ValueError("The live take did not draw new waveform columns before stopping")
    if scene == "deep":
        if phases[1]["after"]["pps"] != 16_000 or phases[6]["after"]["laneHeight"] != 360:
            raise ValueError("Pinches did not reach both new zoom limits")
        if phases[2]["after"]["pps"] <= 4_000:
            raise ValueError("Pinch out did not remain in the expanded horizontal range")
    if scene not in ("empty", *RULER_SCENES):
        for phase in phases[:3]:
            if phase["after"].get("waveformPaints", 0) <= phase["before"].get("waveformPaints", 0):
                raise ValueError(f"No production waveform draw observed during {phase['phase']}")
            if phase["after"].get("waveformPeaksWalked", 0) <= phase["before"].get("waveformPeaksWalked", 0):
                raise ValueError(f"Waveform paint returned without usable cached audio peaks during {phase['phase']}")
        if phases[0]["before"].get("visibleAudioWaveforms", 0) < 1:
            raise ValueError("Benchmark began with no viewport-visible source audio clip")
        if phases[0]["before"].get("readyAudioWaveforms", 0) < 1:
            raise ValueError("Benchmark began before source waveform peaks were ready")
        # The batching optimization must be exercised by at least one broad
        # repaint (usually the horizontal pinch), not merely compiled in.
        if phases[2]["after"].get("waveformBatchedPaints", 0) <= phases[0]["before"].get("waveformBatchedPaints", 0):
            raise ValueError("Grouped waveform drawing was never exercised during horizontal navigation")


def validate_cold_scroll(result: dict) -> None:
    measured = {p["phase"]: p for p in result["phases"]}
    preparation = result["prepare_edges"]
    direction = -1 if result["scene"] == "ruler-left" else 1
    for first_name, return_name, revisit_name, zoom_name in COLD_SCROLL_TRAVERSALS:
        first, returned, revisit = (measured[name] for name in
                                    (first_name, return_name, revisit_name))
        start, end = first["before"], first["after"]
        if direction * (end["scrollX"] - start["scrollX"]) < 50:
            raise ValueError(f"{first_name} did not travel through a new part of the arranger")
        if direction * (returned["after"]["scrollX"] - returned["before"]["scrollX"]) >= 0:
            raise ValueError(f"{return_name} did not return along the horizontal timeline")
        for moment in ("before", "after"):
            a, b = first[moment], revisit[moment]
            if abs(a["scrollX"] - b["scrollX"]) > 8:
                raise ValueError(f"{revisit_name} did not revisit the measured interval")
        for phase in (first, returned, revisit):
            before, after = phase["before"], phase["after"]
            for state in (before, after):
                if any(state[key] != start[key] for key in ("scrollY", "pps", "laneHeight")):
                    raise ValueError(f"{phase['phase']} changed zoom or moved vertically")
            if result["renderer_requested"] in DIRECT_RENDERERS:
                frames = phase["peerWallMs"]["count"]
                if frames < 2 or phase["peerDirectFrames"] != frames:
                    raise ValueError(f"{phase['phase']} did not stay on the direct Canvas")
                if phase["peerScrollTileFrames"] or phase["peerRetainedScrollFrames"]:
                    raise ValueError(f"{phase['phase']} used moving timeline bitmaps")
                for state in (before, after):
                    if any(state[key] for key in ("arrangerPreparedPixels", "arrangerReusePixels",
                                                  "arrangerRasterPixels", "arrangerCacheRebases")):
                        raise ValueError(f"{phase['phase']} used the arranger bitmap cache")
            elif phase["peerRetainedScrollFrames"] < 2:
                raise ValueError(f"{phase['phase']} did not exercise the retained renderer")
            if after["rebuilds"] != before["rebuilds"]:
                raise ValueError(f"{phase['phase']} unexpectedly rebuilt clip renderers")
            if not preparation and after["arrangerPreparedPixels"]:
                raise ValueError(f"{phase['phase']} prepared pixels with the baseline switch")
        previous = measured[zoom_name]["after"]["arrangerPreparedPixels"] if zoom_name else 0
        prepared = start["arrangerPreparedPixels"] - previous
        if preparation and prepared <= 0:
            raise ValueError(f"No offscreen cache preparation before {first_name}")
        for phase in (first, revisit):
            after = phase["after"]
            print(f"[FIRST/REPEAT] {result['scene']} {result['renderer_requested']} {phase['phase']} "
                  f"x={phase['before']['scrollX']}..{after['scrollX']} "
                  f"callback p95/worst={phase['ui_interval_p95_ms']:.1f}/"
                  f"{phase['ui_interval_worst_ms']:.1f}ms "
                  f"peer CPU p95/worst={phase['peerCpuMs']['p95']:.1f}/"
                  f"{phase['peerCpuMs']['worst']:.1f}ms "
                  f"direct frames={phase['peerDirectFrames']}/{phase['peerWallMs']['count']} "
                  f"pixels prepared before first pass={prepared:,}", flush=True)


def validate_ruler_reveals(result: dict, scene: str, use_atlas: bool) -> None:
    phases = {p["phase"]: p for p in result["phases"]}
    targets = (33,) if scene == "ruler-left" else (38, 39)
    mask = sum(1 << (bar - 33) for bar in targets)
    start = phases["pan"]["before"]
    for bar in targets:
        label_x = 2.0 * (bar - 1) * start["pps"] - start["scrollX"] + 2
        if 0 <= label_x < start["viewWidth"]:
            raise ValueError(f"Bar {bar} started inside the viewport")
    for name in ("pan", "revisit", "post-x-pan", "post-y-pan"):
        ruler = phases[name]["ruler"]
        if name in ("pan", "revisit") and ruler["seen"] & mask != mask:
            raise ValueError(f"{name} did not paint the requested bars {targets}: {ruler['seen']}")
        if use_atlas and ruler["atlas"] <= 0:
            raise ValueError(f"{name} drew no ruler labels from the fixed digits")
        if not use_atlas and ruler["atlas"]:
            raise ValueError(f"{name} used fixed digits in the original-renderer control")
    if use_atlas and any(p["ruler"]["builds"] for p in result["phases"][1:]):
        raise ValueError("Navigation or zoom rebuilt the ruler's digits")


def validate_focus(window_dump: str) -> None:
    focus = re.search(r"mCurrentFocus=([^\n]+)", window_dump)
    if focus is None or PACKAGE + "/" not in focus.group(1):
        raise ValueError("APEX does not own the focused window; runtime evidence is obstructed")


def record_focus(path: Path) -> None:
    # The `windows` subcommand omits DisplayContent's mCurrentFocus on API 35.
    # Android's activity-focus handoff is asynchronous even after am start -W.
    # Preserve a hard failure if another app really owns the window, but
    # tolerate the short transition immediately after the native READY marker.
    # Never synthesize focus or silently accept an obstructed screenshot.
    for attempt in range(4):
        # The full dump can put a historical LAST ANR from the launcher
        # before current focus. Query the live display section directly.
        dump = adb("shell", "dumpsys", "window", "displays")
        path.write_text(dump)
        try:
            validate_focus(dump)
            return
        except ValueError:
            if attempt == 3:
                raise
            time.sleep(0.5)


def screenshot(path: Path) -> None:
    data = adb("exec-out", "screencap", "-p", binary=True)
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("No real Android screenshot")
    width, height = struct.unpack(">II", data[16:24])
    if width < 300 or height < 500 or len(data) < 12000:
        raise ValueError("Blank/trivial or incorrectly sized Android surface")
    path.write_bytes(data)


# Keep the original eight runs in order. G10 modes are absent, active, bypassed.
PLAYBACK_CASES = (
    (44100, "Auto", 0), (44100, "High", 0), (44100, "Auto", 1), (44100, "Auto", 2),
    (44100, "Auto", 2), (44100, "Auto", 1), (44100, "High", 0), (44100, "Auto", 0),
    (48000, "Auto", 0), (48000, "Auto", 1), (48000, "Auto", 2), (48000, "Auto", 0),
)


def run_case(output: Path, renderer: str, scene: str, repeat: int,
             suppress_master_preview: bool = False,
             reuse_horizontal_bitmaps: bool = False,
             precise_arranger_damage: bool = False,
             retain_translated_timeline: bool = False,
             legacy_full_tree_raster: bool = False,
             pan_replay: str = "normal", cold_scroll_replay: bool = False,
             prepare_edges: bool = True, ruler_atlas: bool = False, quality: str = "",
             rate: int = 44100, g10: int = 0) -> dict:
    variant = "retained-scroll" if retain_translated_timeline else (
        "precise-damage" if precise_arranger_damage else (
            "horizontal-reuse" if reuse_horizontal_bitmaps else renderer))
    if legacy_full_tree_raster:
        variant = "legacy-split"
    if pan_replay != "normal":
        variant = pan_replay
    if renderer in DIRECT_RENDERERS:
        variant = renderer if pan_replay == "normal" else f"{renderer}-{pan_replay}"
    elif cold_scroll_replay:
        variant = "cold-scroll-prepared" if prepare_edges else "cold-scroll-baseline"
    suffix = "-atlas" if ruler_atlas else ""
    name = f"{scene}-{variant}{suffix}{'-master-off' if suppress_master_preview else ''}-{repeat}"
    adb("shell", "am", "force-stop", PACKAGE)
    adb("shell", "pm", "clear", PACKAGE)  # emulator-only guard is mandatory in main()
    adb("shell", "pm", "grant", PACKAGE, "android.permission.RECORD_AUDIO")
    adb("logcat", "-c")
    adb("shell", "am", "start", "-W", "-n", PACKAGE + "/.ApexImmersiveActivity",
        "--es", "apex_test_rate", str(rate), "--es", "apex_test_g10", str(g10),
        "--es", "apex_test_graphics", quality, "--es", "apex_renderer", renderer, "--es", "apex_scene", scene,
        "--ez", "apex_master_preview_suppressed",
        "true" if suppress_master_preview else "false",
        "--ez", "apex_horizontal_bitmap_reuse",
        "true" if reuse_horizontal_bitmaps else "false",
        "--ez", "apex_precise_arranger_damage",
        "true" if precise_arranger_damage else "false",
        "--ez", "apex_retain_translated_timeline",
        "true" if retain_translated_timeline else "false",
        "--ez", "apex_legacy_full_tree_raster",
        "true" if legacy_full_tree_raster else "false",
        "--es", "apex_pan_replay", pan_replay,
        "--ez", "apex_cold_scroll_replay", str(cold_scroll_replay).lower(),
        "--ez", "apex_prepare_edges", str(prepare_edges).lower(),
        "--ez", "apex_ruler_atlas", str(ruler_atlas).lower())
    deadline = time.monotonic() + 100
    ready = None
    before = False
    peak = False
    result = None
    phases = {}
    windows = {}
    while time.monotonic() < deadline:
        log = dump_logcat("-v", "raw", "APEX_UI_BENCH:I", "*:S")
        if "READY " in log and ready is None:
            ready = time.monotonic()
        if ready is not None and not before:
            screenshot(output / f"{name}-before.png")
            record_focus(output / f"{name}-before-window.txt")
            before = True
        if not peak and "PEAK horizontal" in log:
            screenshot(output / f"{name}-peak.png")
            peak = True
        for line in log.splitlines():
            if line.startswith("PHASE "):
                phase = json.loads(line[len("PHASE "):])
                phases[phase["phase"]] = phase
            elif line.startswith("WINDOW "):
                window = json.loads(line[len("WINDOW "):])
                windows[window["phase"]] = window
            elif line.startswith("RESULT "):
                result = json.loads(line[len("RESULT "):])
        if result is not None:
            break
        time.sleep(0.5)
    full_log = dump_logcat("-v", "threadtime")
    (output / f"{name}-logcat.txt").write_text(full_log)
    if quality and "QUALITY " + ("Low" if quality == "Auto" else quality) not in full_log:
        raise RuntimeError(f"Graphics preference not confirmed for {quality}")
    if retain_translated_timeline and scene == "empty" and repeat == 1:
        for line in [x for x in full_log.splitlines() if "TIMELINE_COVERAGE_BLOCK " in x][:8]:
            print(f"[TIMELINE-COVERAGE] {name} {line.split('TIMELINE_COVERAGE_BLOCK ', 1)[1]}", flush=True)
        for line in [x for x in full_log.splitlines() if "TRANSLATED_TIMELINE " in x][:12]:
            print(f"[TRANSLATED-TIMELINE] {name} {line.split('TRANSLATED_TIMELINE ', 1)[1]}", flush=True)
    # 9.5 proved frame-time wait dominates CPU raster (~38ms off-CPU
    # versus ~9ms CPU). Make the native per-component profiler VISIBLE in
    # the Actions log; retaining it only in a zipped logcat left the
    # adversarial loop without actionable component attribution.
    # Keep the complete trace in the artifact, summarize one independent
    # playback and recording run per renderer to avoid log flooding.
    if scene in ("playback", "recording") and repeat == 1:
        worst_wait = {}
        for line in full_log.splitlines():
            matched = re.search(
                r"PEER_PAINT_WAIT (\S+) calls=(\d+) cpu_ms=([\d.]+) "
                r"wall_ms=([\d.]+) wait_ms=([\d.]+)", line)
            if matched:
                part = matched.group(1)
                cpu, wall, wait = map(float, matched.groups()[2:])
                if part not in worst_wait or wait > worst_wait[part][0]:
                    worst_wait[part] = (wait, cpu, wall)
        for part, (wait, cpu, wall) in sorted(
                worst_wait.items(), key=lambda item: item[1][0], reverse=True)[:10]:
            print(f"[PEER-WAIT] {name} component={part} total_wait_ms={wait:.2f} "
                  f"total_cpu_ms={cpu:.2f} total_wall_ms={wall:.2f}", flush=True)
        timeline_clips = [line for line in full_log.splitlines()
                          if "TIMELINE_CLIP " in line]
        for line in timeline_clips[:6]:
            print(f"[TIMELINE-CLIP] {name} {line.split('TIMELINE_CLIP ', 1)[-1]}", flush=True)
        damage_origins = [line.split("DAMAGE_ORIGIN ", 1)[-1]
                          for line in full_log.splitlines() if "DAMAGE_ORIGIN " in line]
        for line in damage_origins[:24]:
            print(f"[DAMAGE-ORIGIN] {name} {line}", flush=True)
        bitmap_submits = [line.split("BITMAP_SUBMIT ", 1)[-1]
                          for line in full_log.splitlines() if "BITMAP_SUBMIT " in line]
        for line in bitmap_submits[:12]:
            print(f"[BITMAP-SUBMIT] {name} {line}", flush=True)
    if result is None:
        raise RuntimeError(f"{name}: no native runtime result within 100 seconds")
    expected = COLD_SCROLL_PHASES if cold_scroll_replay else PHASES
    if not all(key in phases and key in windows for key in expected):
        raise ValueError(f"{name}: incomplete gesture or Android window metrics")
    result["phases"] = [dict(phases[key], **windows[key]) for key in expected]
    if (result.get("pan_replay") != pan_replay
            or result.get("cold_scroll_replay") != cold_scroll_replay
            or result.get("prepare_edges") != prepare_edges
            or result.get("ruler_atlas") != ruler_atlas):
        raise ValueError(f"{name}: wrong pan replay configuration")
    if pan_replay != "normal":
        cadence = re.findall(r"PAN_CADENCE x=(\d+),(\d+),(\d+) y=(\d+),(\d+),(\d+)", full_log)
        if len(cadence) != len(PHASES):
            raise ValueError(f"{name}: missing native slow pan observations")
        for phase, counts in zip(result["phases"], cadence):
            steps = [int(count) for count in counts]
            phase["unitPanSteps"] = {"x": steps[:3], "y": steps[3:]}
        for key, axis in (("pan", "x"), ("reverse", "x"), ("vertical-pan", "y")):
            if not sum(phases[key]["unitPanSteps"][axis]):
                raise ValueError(f"{name}: no unit steps observed in {key}")
    (output / f"{name}.json").write_text(json.dumps(result, indent=2))
    screenshot(output / f"{name}-after.png")
    record_focus(output / f"{name}-after-window.txt")
    validate_result(result, scene, renderer, suppress_master_preview,
                    reuse_horizontal_bitmaps, precise_arranger_damage, retain_translated_timeline,
                    legacy_full_tree_raster)
    if cold_scroll_replay:
        validate_cold_scroll(result)
    if scene in RULER_SCENES:
        validate_ruler_reveals(result, scene, ruler_atlas)
    first = (output / f"{name}-before.png").read_bytes()
    last = (output / f"{name}-after.png").read_bytes()
    if hashlib.sha256(first).digest() == hashlib.sha256(last).digest():
        raise RuntimeError(f"{name}: production screen did not change")
    result["repeat"] = repeat
    result["variant"] = variant
    result["master_preview_suppressed"] = suppress_master_preview
    return result


def capture_low_end_profile(output: Path, requested_mib: int = 2048) -> None:
    memory = adb("shell", "cat", "/proc/meminfo")
    match = re.search(r"^MemTotal:\s+(\d+)\s+kB", memory, re.MULTILINE)
    if not match:
        raise RuntimeError("No guest MemTotal available to verify the requested RAM limit")
    ram_kib = int(match[1])
    cores = int(adb("shell", "nproc").strip())
    profile = {"requested_MiB": requested_mib, "guest_visible_KiB": ram_kib, "guest_online_cpus": cores,
               "api_level": int(adb("shell", "getprop", "ro.build.version.sdk").strip()),
               "architecture": adb("shell", "getprop", "ro.product.cpu.abi").strip()}
    print("Guest profile", profile, flush=True)
    (output / "profile.json").write_text(json.dumps(profile, indent=2))
    # Android reserves some guest RAM. Reject an auto-enlarged device and
    # never report a 2 or 3 GiB guest as a 4 GiB measurement.
    minimum = {2048: 1450, 4096: 3584}[requested_mib]
    if cores != 2 or not minimum * 1024 <= ram_kib <= requested_mib * 1024:
        raise RuntimeError("AVD did not boot with the requested CPU and memory limits")


def profile_summary(phases):
    rows = []
    for phase in phases:
        start, end = phase["before"], phase["after"]
        a, b = start.get("audioXRuns", -1), end.get("audioXRuns", -1)
        # A negative count or a reset between samples means the delta is unknown.
        rows.append({"phase": phase["phase"], "ui_p95_ms": phase["ui_interval_p95_ms"],
                     "window_p95_ms": phase["windowTotalMs"]["p95"] if phase["windowTotalMs"]["count"] else None,
                     "audio_callbacks": end["audioCallbacks"] - start["audioCallbacks"],
                     "xruns": b - a if b >= a >= 0 else None})
    return rows


def playback_summary(phases, rate):
    # Keep the output endpoint counter separate from JUCE's mixed XRun total.
    # Use the same Late counter as the device panel, plus native callback overruns.
    first = phases[0]["before"]
    counters = ("playbackXRuns", "callbackOverruns", "nativeLate", "inputGaps", "nativeCalls")
    rows = profile_summary(phases)
    previous = first
    for phase, row in zip(phases, rows):
        start, end = phase["before"], phase["after"]
        for state in (start, end):
            if state["audioRate"] != rate or state["audioBlock"] != 2048:
                raise ValueError(f"Expected {rate}/2048, got {state['audioRate']}/{state['audioBlock']}")
            if any(state[key] <= 0 or state[key] != first[key] for key in ("audioGeneration", "audioStream")):
                raise ValueError("Audio device or stream changed during playback")
            if state["audioQueue"] <= 0 or state["nativeFrames"] <= 0:
                raise ValueError("Unavailable queue or native callback size")
            if state["audioPoll"] <= 0 or state["audioPoll"] % 2:
                raise ValueError("Incomplete output endpoint poll")
            if any(not 0 <= previous[key] <= state[key] for key in counters):
                raise ValueError("Unavailable or reset audio counters")
            previous = state
        if end["audioPoll"] <= start["audioPoll"] or end["nativeCalls"] <= start["nativeCalls"]:
            raise ValueError("No new output poll or native callback during gesture")
        row["combined_xruns"] = row.pop("xruns")
        row.update(rate=start["audioRate"], block=start["audioBlock"],
                   cb_start=start["nativeFrames"], cb_end=end["nativeFrames"],
                   q_start=start["audioQueue"], q_end=end["audioQueue"],
                   out_start=start["playbackXRuns"], out_end=end["playbackXRuns"],
                   late_start=start["callbackOverruns"], late_end=end["callbackOverruns"])
        row.update({key: end[key] - start[key] for key in counters})
    return rows


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=Path("android-ui-runtime-evidence"))
    profile = parser.add_mutually_exclusive_group()
    profile.add_argument("--low-end", dest="memory_mib", action="store_const", const=2048)
    profile.add_argument("--memory-mib", type=int, choices=(2048, 4096))
    args = parser.parse_args()
    if adb("shell", "getprop", "ro.kernel.qemu").strip() != "1":
        raise RuntimeError("Refusing benchmark data reset: target is not an emulator")
    args.output.mkdir(parents=True, exist_ok=True)
    if args.memory_mib:
        capture_low_end_profile(args.output, args.memory_mib)
    # AOSP's first immersive-mode tutorial and Pixel Launcher's cold-boot ANR
    # obscured the first run. This disposable emulator has no home-screen task
    # under test. Do not suppress APEX ANRs or dismiss errors from the app.
    adb("shell", "settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
    packages = set(adb("shell", "pm", "list", "packages").splitlines())
    for launcher in ("com.google.android.apps.nexuslauncher", "com.android.launcher3"):
        if "package:" + launcher in packages:
            adb("shell", "am", "force-stop", launcher)
            adb("shell", "pm", "disable-user", "--user", "0", launcher)
    adb("install", "-r", "-g", str(args.apk.resolve()))
    time.sleep(15)  # cold-boot system setup is outside the measurement
    if args.memory_mib == 4096 and __import__("os").getenv("APEX_GRAPHICS_TEST") == "1":
        failures = []
        for n, (rate, quality, g10) in enumerate(PLAYBACK_CASES, 1):
            dest = args.output / f"{n}-{quality}"
            dest.mkdir(exist_ok=True)
            try:
                result = run_case(dest, "optimized-canvas", "playback", n, precise_arranger_damage=True,
                                  cold_scroll_replay=False, prepare_edges=False, ruler_atlas=True,
                                  quality=quality, rate=rate, g10=g10)
                for phase in result["phases"]:
                    for state in (phase["before"], phase["after"]):
                        if state.get("graphicsAuto") != (quality=="Auto") or state.get("graphicsQuality") != ("Low" if quality=="Auto" else quality):
                            raise RuntimeError(f"Incorrect graphics profile for {quality}")
                        if state.get("seq") is not False or state.get("eq") != g10:
                            raise RuntimeError("Unexpected sequencer or live G10 load")
                if g10 == 1 and not any(q["after"].get("g10dB",-180)>-90 for q in result["phases"]):
                    raise RuntimeError("No G10 output measured")
                summary = playback_summary(result["phases"], rate)
                (dest / "summary.json").write_text(json.dumps(summary, indent=2))
                first, last = result["phases"][0]["before"], result["phases"][-1]["after"]
                totals = {"rate": rate, "quality": quality, "g10": g10,
                          "q_start": first["audioQueue"], "q_end": last["audioQueue"],
                          "before_gestures": {k: first[k] for k in ("playbackXRuns", "callbackOverruns", "inputGaps")},
                          "during_test": {k: last[k] - first[k] for k in ("playbackXRuns", "callbackOverruns", "inputGaps")}}
                (dest / "audio-totals.json").write_text(json.dumps(totals, indent=2))
                print(n, totals, flush=True)
                for row in summary:
                    print(n, row, flush=True)
            except Exception as error:
                print(n, quality, str(error), flush=True)
                failures.append(str(error))
                (dest / "failure.txt").write_text(str(error))
                (dest / "diagnostic.txt").write_text(dump_logcat("-v", "threadtime"))
        return int(bool(failures))
    results = []
    failures = []
    try:
        # Isolate the ruler change: both variants use exactly the 9.9.9
        # compositor. Start at the reported bars with and without the atlas.
        scenes = (("ruler", 1, False), ("clip", 1, True), ("playback", 1, False),
                  ("recording", 1, True), ("ruler-left", 1, True), ("deep", 1, False))
        for scene, repeat, atlas_first in scenes:
            for atlas in (atlas_first, not atlas_first):
                cold = scene != "deep"
                renderer = "optimized-canvas"
                name = f"{scene}-{renderer}{'-atlas' if atlas else ''}-{repeat}"
                try:
                    result = run_case(args.output, renderer, scene, repeat,
                                      precise_arranger_damage=True,
                                      cold_scroll_replay=cold, prepare_edges=False, ruler_atlas=atlas)
                    if args.memory_mib:
                        summary = profile_summary(result["phases"])
                        (args.output / f"{name}-metrics.json").write_text(json.dumps(summary, indent=2))
                        (args.output / f"{name}-memory.txt").write_text(adb("shell", "dumpsys", "meminfo", PACKAGE))
                        print(name, "virtual device counters", summary, flush=True)
                    results.append(result)
                    print(f"Runtime gesture/surface checks passed: {name}", flush=True)
                except Exception as error:
                    failures.append({"case": name, "error": str(error)})
                    print(f"Runtime check FAILED: {name}: {error}", flush=True)
                    try:
                        (args.output / f"{name}-logcat.txt").write_text(dump_logcat("-v", "threadtime"))
                        screenshot(args.output / f"{name}-failure.png")
                    except Exception as evidence_error:
                        print(f"Runtime failure capture unavailable: {evidence_error}", flush=True)
    finally:
        (args.output / "runtime-results.json").write_text(json.dumps({
            "hardware": "CI x86_64 Android emulator; not Pixel Fold",
            "metric": "UI Choreographer callback intervals; not presented FPS",
            "results": results,
            "failures": failures,
        }, indent=2))
    for result in results:
        for phase in result["phases"]:
            before, after = phase["before"], phase["after"]
            reused = after["arrangerReusePixels"] - before["arrangerReusePixels"]
            redrawn = after["arrangerRasterPixels"] - before["arrangerRasterPixels"]
            copied = after.get("arrangerCacheCopyPixels", 0) - before.get("arrangerCacheCopyPixels", 0)
            rebased = after.get("arrangerCacheRebases", 0) - before.get("arrangerCacheRebases", 0)
            # Attribution of the reported "Minecraft chunk-load" horizontal
            # stalls: the native arranger counts actual full-clip-loop
            # iterations, not just renderer rebuilds or painted waveforms.
            # Log counts relative to real viewport movement so a retained
            # bitmap cannot mask expensive visibility work on the UI thread.
            scroll_events = after.get("scrollEvents", 0) - before.get("scrollEvents", 0)
            clip_checks = after.get("scrollClipChecks", 0) - before.get("scrollClipChecks", 0)
            if scroll_events < 0 or clip_checks < 0:
                raise RuntimeError("Non-monotonic native viewport/clip-scan counters")
            scans_per_scroll = clip_checks / scroll_events if scroll_events else 0.0
            print(f"{result['scene']} {result['variant']} "
                  f"pass {result['repeat']} "
                  "master-preview=absent "
                  f"{phase['phase']} "
                  f"p95={phase['ui_interval_p95_ms']:.1f} ms, "
                  f"worst={phase['ui_interval_worst_ms']:.1f} ms, "
                  f"peer draw p95={phase['peerWallMs']['p95']:.2f} ms, "
                  f"peer outside software raster p95={phase['peerTransferMs']['p95']:.2f} ms, "
                  f"repeated window rasters={phase['peerMultiRasterFrames']}, "
                  f"window draw p95={phase['windowDrawMs']['p95']:.2f} ms, "
                  f"GPU p95={phase['windowGpuMs']['p95']:.2f} ms, "
                  f"bitmap pixels updated/reused={phase.get('peerMeanUpdatedTilePixels', 0):,}/"
                  f"{phase.get('peerMeanReusedTilePixels', 0):,}, "
                  f"scroll events={scroll_events} clip iterations={clip_checks} "
                  f"checks/event={scans_per_scroll:.2f}, "
                  f"arranger pixels reused={reused:,}/redrawn={redrawn:,} "
                  f"cache pixels shifted={copied:,} rebases={rebased}")
    for scene, repeat, _ in scenes:
        cases = {r["ruler_atlas"]: r for r in results
                 if r["scene"] == scene and r["repeat"] == repeat}
        if len(cases) != 2:
            continue
        for baseline, optimized in zip(cases[False]["phases"], cases[True]["phases"]):
            if baseline["phase"] not in ("pan", "revisit", "post-x-pan", "post-y-pan", "pinch", "vertical-pinch"):
                continue
            print(f"[RULER-A/B] {scene} repeat={repeat} {optimized['phase']} "
                  f"callback p95={baseline['ui_interval_p95_ms']:.1f}/{optimized['ui_interval_p95_ms']:.1f} ms "
                  f"worst={baseline['ui_interval_worst_ms']:.1f}/{optimized['ui_interval_worst_ms']:.1f} ms "
                  f"whole frame p95={baseline['windowTotalMs']['p95']:.1f}/{optimized['windowTotalMs']['p95']:.1f} ms "
                  f"deadlines missed={baseline['windowMissedDeadlines']}/{baseline['windowKnownDeadlines']}"
                  f" → {optimized['windowMissedDeadlines']}/{optimized['windowKnownDeadlines']} "
                  f"peer CPU p95={baseline['peerCpuMs']['p95']:.1f}/{optimized['peerCpuMs']['p95']:.1f} ms "
                  f"software px/frame={baseline.get('peerMeanPixels', 0):,}/{optimized.get('peerMeanPixels', 0):,} "
                  f"label draws={optimized['ruler']['atlas']}/{optimized['ruler']['labels']} "
                  f"digit atlas builds={optimized['ruler']['builds']}", flush=True)
            if scene in RULER_SCENES:
                for bar in ((33,) if scene == "ruler-left" else (38, 39)):
                    old_ms, new_ms = (p["ruler"]["first_ms"][bar - 33] for p in (baseline, optimized))
                    if old_ms[0] and new_ms[0]:
                        print(f"[RULER-REVEAL] bar={bar} phase={optimized['phase']} "
                              f"peer wall={old_ms[0]:.2f}/{new_ms[0]:.2f} ms "
                              f"CPU={old_ms[1]:.2f}/{new_ms[1]:.2f} ms", flush=True)
    # This job validates gesture correctness, NOT 60fps presentation.
    # The x86_64 SwiftShader emulator reports Choreographer callback spacing,
    # not SurfaceFlinger-presented frame intervals. Report misses explicitly
    # so GREEN functional checks cannot be mistaken for a physical-phone fix.
    target_60hz_ms = 1000.0 / 60.0
    slow = [(result["scene"], result["variant"], result["repeat"],
             phase["phase"], phase["ui_interval_p95_ms"])
            for result in results for phase in result["phases"]
            if phase["ui_interval_p95_ms"] > target_60hz_ms]
    if slow:
        print(f"[PERFORMANCE-NOT-PROVEN] {len(slow)} of "
              f"{sum(len(x['phases']) for x in results)} emulator phases "
              f"exceeded a 60Hz callback interval at p95; "
              "functional checks alone do not certify smooth scrolling",
              flush=True)
        for scene, renderer, repeat, phase, value in sorted(
                slow, key=lambda entry: entry[4], reverse=True)[:12]:
            print(f"[SLOW-UI-CALLBACK] {scene} {renderer} pass={repeat} "
                  f"phase={phase} p95={value:.1f}ms", flush=True)
    elif results:
        print("[PERFORMANCE-NOT-PROVEN] 60Hz callback intervals met in the "
              "emulator; actual Pixel Fold frame presentation still untested",
              flush=True)
    if failures:
        raise RuntimeError(f"{len(failures)} runtime cases failed; review retained evidence")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
