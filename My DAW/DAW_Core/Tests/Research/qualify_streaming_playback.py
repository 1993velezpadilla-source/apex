#!/usr/bin/env python3
"""Fail-closed gate for the synthetic playback evidence, never production approval."""
import argparse
import json
import math
from pathlib import Path

SIZES = (32, 64, 128, 256)
DELAYS = (0, 1000, 10000)
EXPECTED = {(n, delay) for n in SIZES for delay in DELAYS}
INT_FIELDS = set("frames delay_us callbacks pcm hit missing forced_missing startup_steady_missing miss_callbacks serviced over failures".split())
FLOAT_FIELDS = {"p99_us", "max_us"}
FIELDS = INT_FIELDS | FLOAT_FIELDS

def require(ok, reason):
    if not ok:
        raise ValueError(reason)

def qualify(lines):
    rows = {}
    for line in lines:
        if not line.startswith("STREAM_PLAYBACK "):
            continue
        raw = {}
        for word in line.split()[1:]:
            require(word.count("=") == 1, "malformed evidence token")
            k, v = word.split("=")
            require(k in FIELDS and k not in raw, "unknown or duplicate field: " + k)
            raw[k] = v
        require(set(raw) == FIELDS, "incomplete evidence row")
        for k in INT_FIELDS:
            require(raw[k].isascii() and raw[k].isdecimal(), "invalid integer: " + k)
        x = {k: int(raw[k]) for k in INT_FIELDS}
        for k in FLOAT_FIELDS:
            x[k] = float(raw[k])
            require(math.isfinite(x[k]) and x[k] >= 0, "invalid timing: " + k)
        n, delay = x["frames"], x["delay_us"]
        key = (n, delay)
        require(key in EXPECTED and key not in rows, "unexpected or duplicate cell")
        total = 512 * n
        require(x["callbacks"] == 512 and x["pcm"] == total * 2, "incomplete PCM coverage")
        require(x["hit"] + x["missing"] == total, "frame accounting mismatch")
        require(x["forced_missing"] == 8 * n <= x["missing"], "forced stall not exercised")
        require(x["startup_steady_missing"] == 0, "initial steady-state dropout")
        require(0 < x["miss_callbacks"] <= 512 and
                x["miss_callbacks"] <= x["missing"] <= n * x["miss_callbacks"], "miss callback accounting")
        require(x["serviced"] >= 4, "worker never primed")
        require(x["failures"] == 0 and x["over"] == 0, "PCM or timing failure")
        budget = n * 1e6 / 44100
        require(x["p99_us"] <= x["max_us"] <= budget, "callback budget exceeded")
        rows[key] = x
    require(set(rows) == EXPECTED, "missing matrix cells")
    totals = {k: sum(x[k] for x in rows.values()) for k in
              ("callbacks", "pcm", "hit", "missing", "forced_missing", "over", "failures")}
    totals["unforced_missing"] = totals["missing"] - totals["forced_missing"]
    totals["coverage_percent"] = 100 * totals["hit"] / (totals["hit"] + totals["missing"])
    return {"research_gate": "PASS", "production_gate": "HOLD",
            "cells": len(rows), "totals": totals,
            "production_blockers": ["native playback integration", "physical device and disk qualification",
                                    "seek recovery without unexpected gaps", "REA Portable audit"],
            "max_p99_us": max(x["p99_us"] for x in rows.values()),
            "max_callback_us": max(x["max_us"] for x in rows.values())}

def selftest():
    def row(n, d):
        return (f"STREAM_PLAYBACK frames={n} delay_us={d} callbacks=512 pcm={1024*n} "
                f"hit={504*n} missing={8*n} forced_missing={8*n} startup_steady_missing=0 "
                "miss_callbacks=8 serviced=4 p99_us=1.0 max_us=2.0 over=0 failures=0")
    good = [row(n,d) for n in SIZES for d in DELAYS]
    require(qualify(good)["cells"] == 12, "valid fixture rejected")
    cases = [good[:-1], good+[good[0]]]
    for old,new in [("failures=0","failures=1"), ("over=0","over=1"),
                    ("max_us=2.0","max_us=nan"), ("max_us=2.0","max_us=9000"),
                    ("pcm=32768","pcm=1"), ("startup_steady_missing=0","startup_steady_missing=1"),
                    ("forced_missing=256","forced_missing=0"), ("hit=16128","hit=0"),
                    ("serviced=4","serviced=0"), ("delay_us=0","delay_us=999"),
                    ("max_us=2.0","p99_us=2.0"), ("over=0","over=0 over=0")]:
        cases.append([good[0].replace(old,new)] + good[1:])
    for bad in cases:
        try:
            qualify(bad)
        except ValueError:
            continue
        raise RuntimeError("negative fixture accepted")
    print(f"STREAM_GATE_SELFTEST positive=1 negative={len(cases)} failures=0")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("log", nargs="?")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        selftest()
    if args.log:
        print(json.dumps(qualify(Path(args.log).read_text(encoding="utf-8").splitlines()), indent=2))
    if not args.selftest and not args.log:
        parser.error("provide a log or --selftest")

if __name__ == "__main__":
    main()
