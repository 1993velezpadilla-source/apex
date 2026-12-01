#!/usr/bin/env python3
"""Compare default Tracking PCM metrics on all 40 pinned Vocadito excerpts.

The executable arguments name independently built baseline and candidate copies
of tune_live_phase_human_ab.cpp. PCM derivatives flag possible discontinuities;
nearest-tempered pitch is a tuning proxy, not annotated accuracy or an ABX test.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tempfile
import wave
import zipfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    digest = hashlib.md5(args.archive.read_bytes()).hexdigest()
    if digest != "dea40fd18f14d899643c4ba221b33a46":
        raise ValueError("Vocadito checksum differs from pinned archive")
    rows, failures = [], []
    with zipfile.ZipFile(args.archive) as archive, tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        names = sorted(n for n in archive.namelist()
                       if n.startswith("Audio/") and n.endswith(".wav"))
        if len(names) != 40:
            raise ValueError(f"Expected all 40 singers, found {len(names)}")
        for name in names:
            source = root / "source.wav"
            with wave.open(io.BytesIO(archive.read(name)), "rb") as inp:
                params = inp.getparams()
                audio = inp.readframes(min(inp.getnframes(), inp.getframerate() * 15))
            with wave.open(str(source), "wb") as out:
                out.setparams(params)
                out.writeframes(audio)
            measurements = []
            for binary in (args.baseline, args.candidate):
                result = subprocess.run(
                    [str(binary.resolve()), "--input", str(source),
                     "--prefix", str(root / "render")],
                    check=True, text=True, capture_output=True, timeout=120)
                reports = [json.loads(line) for line in result.stdout.splitlines()]
                if len(reports) != 2 or reports[0]["mode"] != "original":
                    raise ValueError("Unexpected renderer reports")
                measurements.append(reports[0])
            before, after = measurements
            checks = {
                "same_source": all(before[k] == after[k]
                                   for k in ("frames", "rate", "channels", "dry_max_step")),
                "finite": before["nonfinite"] == after["nonfinite"] == 0,
                "added_step": after["max_added_step_over_dry"] <=
                              before["max_added_step_over_dry"] + 0.003,
                "event_count": after["likely_added_click_steps"] <=
                               before["likely_added_click_steps"] * 1.10 + 3,
                "level": .85 <= after["rms"] / max(before["rms"], 1e-9) <= 1.15,
                "peak": after["peak"] <= before["peak"] * 1.10 + .003,
                "pitch_proxy": after["nearest_tet_cents_median"] <=
                               before["nearest_tet_cents_median"] + 3.0,
            }
            row = {"source": name, "before": before, "after": after, "checks": checks}
            rows.append(row)
            failed = [k for k, passed in checks.items() if not passed]
            if failed:
                failures.append({"source": name, "failed": failed})
            print(name, "events", before["likely_added_click_steps"], "->",
                  after["likely_added_click_steps"], "failed", failed, flush=True)
    totals = [sum(r[key]["likely_added_click_steps"] for r in rows)
              for key in ("before", "after")]
    # Require an actual improvement as well as avoiding per-singer regressions.
    if totals[1] > totals[0] * .50:
        failures.append({"source": "aggregate", "failed": ["event_reduction"]})
    report = {
        "dataset": "https://zenodo.org/records/5578807",
        "license": "CC BY 4.0",
        "creators": "Bittner, Pasalo, Bosch, Meseguer-Brocal, Rubinstein",
        "archive_md5": digest, "crop_seconds": 15,
        "scope": "Default Tracking, chromatic, A440, full correction; 40 excerpts",
        "limitations": ["Derivative events are not confirmed audible clicks",
                        "Nearest-tempered pitch is not annotated accuracy",
                        "No Antares comparison, hardware loopback or xrun certification"],
        "events_before": totals[0], "events_after": totals[1],
        "failures": failures, "voices": rows,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print("TRANSITION_GUARD_CORPUS", len(rows), "events", totals, "failures", len(failures))
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
