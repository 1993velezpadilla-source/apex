#!/usr/bin/env python3
"""Capture native device diagnostics; never authorize production activation."""
import argparse
import hashlib
import json
import math
import sys
import time
from pathlib import Path

COUNTERS = ("callbacks", "deadlineMisses", "engineOverruns", "lateDeliveries",
            "ringOverflows", "xruns", "nativeShadowCallbacks",
            "nativeShadowIndependent", "nativeShadowStartups", "nativeShadowSamples")
IDENTITY = ("deviceType", "deviceName", "sampleRate", "blockSize", "streamGeneration")
RATIOS = ("p50", "p95", "p99", "p999", "p9999", "maximum", "intervalMaximum")


def assess(snapshots, rate, block, seconds):
    errors, holds = [], []
    if len(snapshots) < 10 or seconds < 60:
        errors.append("Need at least 60 seconds and ten distinct audit snapshots")
    first, last = snapshots[0], snapshots[-1]
    identity = {k: first[k] for k in IDENTITY}
    previous = None
    for row in snapshots:
        if any(row[k] != identity[k] for k in IDENTITY):
            errors.append("Device or stream identity changed")
        if (row["sampleRate"] != rate or row["blockSize"] != block
                or row["deviceType"].strip().lower() != "asio"
                or not row["deviceName"].strip()):
            errors.append("Actual device configuration is not the requested ASIO configuration")
        if any(row[k] is not True for k in ("deviceOpen", "devicePlaying", "transportPlaying")):
            errors.append("Device or transport inactive at a sampled observation")
        if row["transportRecording"] is not False or row["productionEnabled"] is not False:
            errors.append("Not a native playback-only diagnostic")
        for key in COUNTERS:
            v = row[key]
            if type(v) is not int or v < 0:
                errors.append("Invalid or unsupported counter: " + key)
            if previous is not None and v < previous[key]:
                errors.append("Counter reset/wrap: " + key)
        for key in RATIOS:
            v = row[key]
            if type(v) not in (int, float) or not math.isfinite(v) or v < 0:
                errors.append("Invalid ratio: " + key)
        if previous is not None and row["callbacks"] <= previous["callbacks"]:
            errors.append("No new device callbacks")
        previous = row
    delta = {k: last[k] - first[k] for k in COUNTERS}
    if delta["callbacks"] < 0.8 * seconds * rate / block:
        errors.append("Insufficient device callback progress")
    if any(delta[k] <= 0 for k in ("nativeShadowCallbacks", "nativeShadowIndependent",
                                  "nativeShadowStartups", "nativeShadowSamples")):
        errors.append("Native DSP startup activity not demonstrated")
    for key in ("deadlineMisses", "engineOverruns", "ringOverflows", "xruns"):
        if delta[key] != 0:
            holds.append(key + " increased")
    if last["maximum"] > 1.0:
        holds.append("Cumulative service maximum exceeded nominal period")
    return {"status": "INVALID" if errors else "HOLD" if holds else "OBSERVED_NATIVE_PASS",
            "productionAuthorized": False, "identity": identity,
            "observedSeconds": seconds, "snapshots": len(snapshots), "counterDelta": delta,
            "maximumServiceRatio": last["maximum"], "errors": sorted(set(errors)),
            "holds": holds,
            "limitations": ["Snapshots are diagnostic, not synchronized or signed.",
                            "Playback/workload identity between snapshots is not attested.",
                            "Executable hash is supplied-file identity, not process attestation.",
                            "Late delivery jitter alone is not an engine overrun.",
                            "Native route only; no predictive device PCM or fallback certification."]}


def collect(path, seconds):
    # Read the existing atomic JSON replacement, never write into the DAW.
    start = time.monotonic()
    first_time = None
    snapshots = []
    while True:
        now = time.monotonic()
        try:
            row = json.loads(path.read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            row = None
        if row is not None and (not snapshots or row["callbacks"] != snapshots[-1]["callbacks"]):
            snapshots.append(row)
            if first_time is None:
                first_time = now
            if now - first_time >= seconds:
                return snapshots, now - first_time
        if now - start > seconds + 20:
            raise ValueError("Audit snapshots missing/stalled; verify live playback and output path")
        time.sleep(0.5)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("audit_json", type=Path)
    p.add_argument("--exe", required=True, type=Path)
    p.add_argument("--rate", type=int, choices=(44100, 48000), required=True)
    p.add_argument("--block", type=int, choices=(64, 128, 256), required=True)
    p.add_argument("--seconds", type=int, default=60)
    p.add_argument("--out", type=Path, required=True)
    a = p.parse_args()
    try:
        if a.seconds < 60 or a.out.exists() or a.out.resolve() == a.audit_json.resolve():
            raise ValueError("Use at least 60 seconds and a new output path")
        with a.exe.open("rb") as f:
            digest = hashlib.file_digest(f, "sha256").hexdigest()
        rows, elapsed = collect(a.audit_json, a.seconds)
        result = assess(rows, a.rate, a.block, elapsed)
        result["suppliedExecutableSha256"] = digest
        result["rawSnapshots"] = rows
        with a.out.open("x", encoding="utf-8") as f:
            json.dump(result, f, indent=2, allow_nan=False)
        print(json.dumps({k: v for k, v in result.items() if k != "rawSnapshots"}, indent=2))
        return 0 if result["status"] == "OBSERVED_NATIVE_PASS" else 1
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as exc:
        print(json.dumps({"status": "INVALID", "productionAuthorized": False, "error": str(exc)}))
        return 2


if __name__ == "__main__":
    sys.exit(main())
