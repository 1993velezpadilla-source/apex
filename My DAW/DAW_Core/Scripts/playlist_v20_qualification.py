#!/usr/bin/env python3
"""V12.20 experimental qualification; never authorizes production."""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import sys
# The validator itself must not create untracked bytecode before its audit.
sys.dont_write_bytecode = True
from playlist_activation_evidence import records, integer, number
from playlist_ci_source import verify_prepared

RATES = (44100, 48000)
BLOCKS = (64, 128, 256)
ACTIVE = (4, 8)


def assess(text):
    errors, holds = [], []
    totals = {}
    def need(ok, message, target=errors):
        if not ok:
            target.append(message)

    def matrix(tag, fields, axes, check):
        expected = set(itertools.product(*axes))
        seen = set()
        total = 0
        for row in records(text, tag):
            key = tuple(integer(row, f) for f in fields)
            if key not in expected or key in seen:
                errors.append(f"{tag}: unexpected or duplicate {key}")
                continue
            seen.add(key)
            count = integer(row, "compared")
            total += count
            need(integer(row, "failures") == 0, f"{tag} {key}: failures")
            check(row, key)
        need(seen == expected, f"{tag}: missing {len(expected-seen)} cells")
        totals[tag] = {"cells": len(seen), "expected": len(expected), "compared": total}

    def seek(r, k):
        rate, block, mode = k
        need(integer(r, "callbacks") == 48 and integer(r, "compared") == 96*block, f"seek {k}: count")
        need(number(r, "max_delta") <= (0 if mode >= 3 else 1e-5), f"seek {k}: PCM")
        for prefix in ("legacy", "reuse"):
            need(number(r, prefix+"_steady_us") <= number(r, prefix+"_total_us"), f"seek {k}: timing")

    def direct(r, k):
        rate, block, ch, mode, alias = k
        need(integer(r, "callbacks") == 24 and integer(r, "compared") == 24*block*ch, f"direct {k}: count")
        d, b = integer(r, "direct"), integer(r, "buffered")
        need(b > 0 if alias else d > 0 and b == 0, f"direct {k}: route witness")
        for name in ("baseline_steady_us", "candidate_steady_us"):
            number(r, name)

    def contention(r, k):
        rate, block, active, route = k
        cb = 9216//block
        need(integer(r, "callbacks") == cb and integer(r, "compared") == cb*block*2, f"worker {k}: count")
        need(number(r, "max_delta") == 0, f"worker {k}: PCM")
        need(integer(r, "workers") == (1 if route == 3 else 2) and integer(r, "backoff") == int(route == 4), f"worker {k}: policy")
        need(integer(r, "idle") <= integer(r, "scans"), f"worker {k}: poll count")
        need(integer(r, "submitted") == integer(r, "jobs") <= active*5, f"worker {k}: jobs")
        need(integer(r, "ready") + integer(r, "missed") == active*5, f"worker {k}: readiness")
        maximum = number(r, "owner_max_us")
        over, absolute = integer(r, "owner_overruns"), integer(r, "absolute_misses")
        need(number(r, "owner_p99_us") <= maximum and integer(r, "steady_overruns") <= over <= absolute <= cb, f"worker {k}: timing counts")
        need(over == absolute == 0 and integer(r, "missed") == 0 and maximum <= block*1e6/rate+0.001, f"worker {k}: deadline/readiness", holds)

    # V12.22.20 adds cost-ordered single/all-lane refusal routes 6/7.
    # Require all cells and apply the same PCM, witness and deadline gates.
    def fallback(r, k):
        rate, block, active, route = k
        cb = 36864//block
        need(integer(r, "callbacks") == cb and integer(r, "compared") == cb*block*2, f"fallback {k}: count")
        need(number(r, "max_delta") == 0, f"fallback {k}: PCM")
        forced = 11*(active if route in (3, 5, 7) else 1)
        need(integer(r, "optimized") == int(route >= 4) and integer(r, "forced_blocks") == 11 and integer(r, "forced") == forced, f"fallback {k}: injection")
        need(integer(r, "forced_ready") <= forced <= integer(r, "forced_startups"), f"fallback {k}: witnesses")
        d, b, fd = (integer(r, x) for x in ("native_direct", "native_buffered", "forced_native_direct"))
        need(0 < fd <= d if route >= 4 else d == b == fd == 0, f"fallback {k}: optimized witness")
        over, absolute = integer(r, "forced_owner_overruns"), integer(r, "forced_absolute_misses")
        need(over <= absolute <= 11 and absolute <= integer(r, "absolute_misses") <= cb, f"fallback {k}: timing counts")
        need(over == absolute == integer(r, "absolute_misses") == 0 and number(r, "forced_owner_max_us") <= block*1e6/rate+0.001, f"fallback {k}: deadline", holds)

    matrix("PLAYLIST-SEEK-PROOF", ("rate","block","mode"), (RATES,(64,256),range(6)), seek)
    matrix("PLAYLIST-DIRECT-BUFFERS", ("rate","block","channels","mode","alias"), (RATES,BLOCKS,(1,2),range(3),(0,1)), direct)
    matrix("PLAYLIST-WORKER-CONTENTION", ("rate","block","active","route"), (RATES,BLOCKS,ACTIVE,(2,3,4)), contention)
    matrix("PLAYLIST-NATIVE-FALLBACK-OPT", ("rate","block","active","route"), (RATES,BLOCKS,ACTIVE,(2,3,4,5,6,7)), fallback)
    return {"functional": "FAIL" if errors else "PASS",
            "timing": "HOLD" if errors or holds else "PASS",
            "errors": errors, "timing_holds": holds, "matrices": totals,
            "productionAuthorized": False, "status": "BLOCKED"}


def verified_stdout(folder, commit, configuration, audit=None):
    manifest = json.loads((folder/"manifest.json").read_text(encoding="utf-8-sig"))
    source, build = manifest["source"], manifest["build"]
    if source["outerCommit"].lower() != commit.lower() or build["configuration"] != configuration:
        raise ValueError("commit/configuration mismatch")
    if source["applicationCommit"].lower() != commit.lower():
        raise ValueError("application commit mismatch")
    expected_dirty = False if audit is None else audit["dirty"]
    if source["outerDirty"] is not expected_dirty or source["applicationDirty"] is not expected_dirty:
        raise ValueError("dirty source without matching preparation audit")
    def read_artifact(name):
        matches = [a for a in manifest["artifacts"] if a["path"] == name]
        if len(matches) != 1:
            raise ValueError("missing or duplicate artifact: "+name)
        data = (folder/name).read_bytes()
        a = matches[0]
        if len(data) != a["bytes"] or hashlib.sha256(data).hexdigest() != a["sha256"].lower():
            raise ValueError("artifact mismatch: "+name)
        return data.decode("utf-8-sig")
    if json.loads(read_artifact("run-status.json"))["status"] != "PASS":
        raise ValueError("underlying suite did not pass")
    return read_artifact("stdout.txt")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("--commit", required=True)
    p.add_argument("--configuration", choices=("Release","Debug"), required=True)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--prepared-source", type=Path)
    a = p.parse_args()
    try:
        audit = verify_prepared(a.prepared_source,a.commit) if a.prepared_source else None
        report = assess(verified_stdout(a.folder,a.commit,a.configuration,audit))
        if audit is not None:
            report["sourceAudit"] = audit
    except (OSError,ValueError,KeyError,TypeError) as exc:
        report = {"functional":"FAIL","timing":"HOLD","status":"BLOCKED","productionAuthorized":False,"errors":[str(exc)]}
    report.update(commit=a.commit,configuration=a.configuration)
    a.out.write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(json.dumps(report,indent=2))
    # A functional failure fails CI. Timing HOLD remains an explicit release blocker,
    # not a claim that a shared CI runner meets hardware deadlines.
    return int(report["functional"] != "PASS")


if __name__ == "__main__":
    raise SystemExit(main())
