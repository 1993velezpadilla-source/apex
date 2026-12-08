#!/usr/bin/env python3
"""Read raw APEXTests stdout; an evidence gate, not an activation command."""
import argparse
import json
import math
import re
import sys
from pathlib import Path

MATRIX = {(t, b) for t in (16, 32) for b in (64, 256, 512)}
TOL = 1e-5


def records(text, tag):
    prefix = "[" + tag + "] "
    result = []
    for line in text.splitlines():
        if not line.startswith(prefix):
            continue
        fields = {}
        for token in line[len(prefix):].split():
            key, sep, value = token.partition("=")
            if not sep or not key or key in fields:
                raise ValueError("Malformed " + tag)
            fields[key] = value
        result.append(fields)
    return result


def integer(row, key):
    value = row[key]
    if not re.fullmatch(r"[0-9]+", value):
        raise ValueError("Invalid integer: " + key)
    return int(value)


def number(row, key):
    value = row[key]
    if not re.fullmatch(r"[0-9]+(?:[.,][0-9]+)?", value):
        raise ValueError("Invalid numeric value: " + key)
    result = float(value.replace(",", "."))
    if not math.isfinite(result):
        raise ValueError("Nonfinite " + key)
    return result


def assess(text):
    functional, timing, observed = [], [], []
    def require(condition, message, target=functional):
        if not condition:
            target.append(message)

    controlled = records(text, "PLAYLIST-CONTROLLED-PUBLICATION")
    require(len(controlled) == 1, "Expected one controlled-publication row")
    if len(controlled) == 1:
        row = controlled[0]
        for key, expected in (("rounds", 32), ("forced", 32), ("writes", 128),
                              ("compared", 16384), ("publication_failures", 0),
                              ("pcm_failures", 0)):
            require(integer(row, key) == expected, "Controlled: " + key)
        require(number(row, "max_delta") <= TOL, "Controlled PCM tolerance")

    natural = records(text, "PLAYLIST-CACHE-STRESS")
    require(len(natural) == 1, "Expected one natural stress row")
    if len(natural) == 1:
        row = natural[0]
        for key, expected in (("rounds", 128), ("writes", 512), ("callbacks", 256),
                              ("publication_failures", 0), ("pcm_failures", 0)):
            require(integer(row, key) == expected, "Natural: " + key)
        overlap = integer(row, "overlap")
        require(overlap <= 128, "Invalid natural overlap count")
        if overlap == 0:
            observed.append("Natural overlap absent; do not infer simultaneous cache read/write")
        budget = number(row, "budget_us")
        require(abs(budget - 64e6/44100) <= 0.01, "Natural budget mismatch")
        for phase in ("contended", "settled"):
            p99, maximum = number(row, phase+"_p99_us"), number(row, phase+"_max_us")
            require(0 <= p99 <= maximum, "Natural timing order: "+phase)
            require(integer(row, phase+"_overruns") == 0 and maximum <= budget+0.001,
                    "Natural deadline: "+phase, timing)

    pcm = records(text, "PLAYLIST-CACHE-PCM")
    require(len(pcm) == 1, "Expected one natural PCM row")
    if len(pcm) == 1:
        require(integer(pcm[0], "settled_samples") == 16384, "Natural PCM count")
        require(integer(pcm[0], "sign_failures") == 0, "Natural PCM sign")
        require(number(pcm[0], "max_delta") <= TOL, "Natural PCM tolerance")

    dense = records(text, "PLAYLIST-DENSE-STRESS")
    require(len(dense) == 6, "Expected six dense rows")
    seen, details = set(), []
    for row in dense:
        tracks, block = integer(row, "tracks"), integer(row, "block")
        key = tracks, block
        require(key in MATRIX and key not in seen, "Unexpected/duplicate matrix cell: "+str(key))
        seen.add(key)
        callbacks = integer(row, "callbacks")
        require(callbacks == 128 and integer(row, "segments") >= callbacks,
                "Dense callback/segment count: "+str(key))
        require(integer(row, "failures") == 0 and integer(row, "nonfinite") == 0,
                "Dense functional failure: "+str(key))
        require(number(row, "peak") > TOL, "Dense output silent: "+str(key))
        p50, p99, maximum, budget = (number(row,k) for k in
                                      ("p50_us","p99_us","max_us","budget_us"))
        require(0 <= p50 <= p99 <= maximum, "Dense timing order: "+str(key))
        require(abs(budget-block*1e6/44100) <= 0.01, "Dense budget mismatch: "+str(key))
        overruns = integer(row, "overruns")
        require(overruns <= callbacks, "Invalid overrun count: "+str(key))
        require(overruns == 0 and maximum <= budget+0.001,
                "Dense deadline: "+str(key), timing)
        details.append({"tracks": tracks, "block": block, "p99_us": p99,
                        "max_us": maximum, "budget_us": budget, "overruns": overruns})
    require(seen == MATRIX, "Dense matrix incomplete")
    return {"functional": "PASS" if not functional else "FAIL",
            "timing": "PASS" if not timing and not functional else "HOLD",
            "functional_failures": functional, "timing_holds": timing,
            "observations": observed, "dense": details}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stdout", type=Path, help="Raw stdout.txt, not decorated CI log")
    args = parser.parse_args()
    try:
        result = assess(args.stdout.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeError, ValueError, KeyError) as exc:
        print(json.dumps({"functional": "FAIL", "timing": "HOLD", "error": str(exc)}))
        return 2
    print(json.dumps(result, indent=2))
    # A green diagnostic is not permission to activate. Verify source/binary
    # manifest, Release/Debug results, hardware and integration separately.
    return 0 if result["functional"] == result["timing"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
