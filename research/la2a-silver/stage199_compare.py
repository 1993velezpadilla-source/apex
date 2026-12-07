"""Compare fresh APEX measurement rows against archived Silver; no plugin needed.
Candidate JSON uses cases/tones/rows/plateaus as in comparison.json, with apex_* fields.
Caller must reproduce original probe manifest, settings and analysis before scoring.
"""
import argparse
import json
import math
import statistics
from pathlib import Path

def compare(ref, candidate):
    errors = {}
    def add(metric, value):
        if not math.isfinite(value):
            raise ValueError("Nonfinite " + metric)
        errors.setdefault(metric, []).append(value)
    for name, case in ref["cases"].items():
        fresh = candidate["cases"][name]
        for group, key, fields in [
            ("tones", "hz", [("response_gain", "gain_db"), ("response_phase", "phase_deg")]),
            ("rows", "channel", [("harmonic_gain", "gain_db"), ("h2", "h2_dbc"), ("h3", "h3_dbc")]),
            ("plateaus", "id", [("ladder_gain" if name == "level-ladder" else "recovery_gain", "gain_db")])
        ]:
            if group not in case:
                continue
            rows = fresh[group]
            indexed = {row[key]: row for row in rows}
            if len(indexed) != len(rows) or set(indexed) != {row[key] for row in case[group]}:
                raise ValueError("Mismatched rows: " + name)
            for row in case[group]:
                measured = indexed[row[key]]
                if "input_dbfs" in row and abs(measured["input_dbfs"] - row["input_dbfs"]) > 1e-5:
                    raise ValueError("Input level mismatch: " + name)
                for metric, field in fields:
                    delta = measured["apex_" + field] - row["silver_" + field]
                    if metric == "response_phase":
                        delta = (delta + 180) % 360 - 180
                    add(metric, delta)
                    if name == "level-ladder" and row[key] == "-12":
                        add("ladder_minus12", delta)
    return {k: {"n": len(v), "mean_abs": statistics.mean(map(abs, v)), "max_abs": max(map(abs, v))} for k,v in errors.items()}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("reference", type=Path)
    p.add_argument("candidate", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    ref = json.loads(a.reference.read_text(encoding="utf-8"))
    candidate = json.loads(a.candidate.read_text(encoding="utf-8"))
    if a.reference.resolve() == a.candidate.resolve() or ref == candidate:
        raise ValueError("Fresh candidate required; archived baseline is not a new render")
    metrics = compare(ref, candidate)
    limits = {"response_gain": (0.05, 0.25), "h2": (1.0, 3.0), "h3": (0.665, 0.930), "ladder_minus12": (0.1, 0.1)}
    gates = {k: metrics[k]["mean_abs"] <= m and metrics[k]["max_abs"] <= x for k,(m,x) in limits.items()}
    a.output.write_text(json.dumps({"metrics": metrics, "proposed_gates": gates, "scope": "metric comparison only; probe identity, release, latency and realtime require separate validation"}, indent=2), encoding="utf-8")
    return 0 if all(gates.values()) else 1

if __name__ == "__main__":
    raise SystemExit(main())
