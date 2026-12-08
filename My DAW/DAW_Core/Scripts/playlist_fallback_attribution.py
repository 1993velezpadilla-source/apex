"""Offline attribution of verified V12.20 evidence; never enables production."""
import argparse
import json
from pathlib import Path
import sys
sys.dont_write_bytecode = True
from playlist_v20_qualification import assess, verified_stdout
from playlist_activation_evidence import records, integer, number
from playlist_ci_source import verify_prepared


def attribute(text):
    qualification = assess(text)
    if qualification["functional"] != "PASS":
        raise ValueError("V12.20 functional evidence failed")
    rows = {}
    for row in records(text, "PLAYLIST-NATIVE-FALLBACK-OPT"):
        key = tuple(integer(row, f) for f in ("rate", "block", "active", "route"))
        rows[key] = row
    pairs = []
    for rate, block, active, route in sorted(rows):
        if route not in (2, 3):
            continue
        budget = block * 1e6 / rate
        def metrics(r):
            starts = integer(r, "forced_startups")
            startup = number(r, "forced_startup_us")
            maximum = number(r, "forced_owner_max_us")
            return dict(startups=starts, startup_total_us=startup,
                        startup_mean_us=startup / starts,
                        owner_max_us=maximum, budget_ratio=maximum / budget,
                        owner_overruns=integer(r, "forced_owner_overruns"),
                        absolute_misses=integer(r, "forced_absolute_misses"))
        baseline = metrics(rows[rate, block, active, route])
        candidate = metrics(rows[rate, block, active, route + 2])
        pairs.append(dict(rate=rate, block=block, active=active,
                          refusal="single" if route == 2 else "all",
                          budget_us=budget, baseline=baseline, candidate=candidate,
                          owner_max_delta_us=candidate["owner_max_us"]-baseline["owner_max_us"],
                          startup_mean_delta_us=candidate["startup_mean_us"]-baseline["startup_mean_us"]))
    return dict(pairs=pairs, functional="PASS", timing=qualification["timing"],
                productionAuthorized=False,
                caveat="Startup mean and owner maximum are distinct aggregates; do not subtract them to infer residual callback cost.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("--commit", required=True)
    p.add_argument("--configuration", choices=("Release", "Debug"), required=True)
    p.add_argument("--prepared-source", type=Path, required=True)
    a = p.parse_args()
    audit = verify_prepared(a.prepared_source, a.commit)
    report = attribute(verified_stdout(a.folder, a.commit, a.configuration, audit))
    report.update(commit=a.commit, configuration=a.configuration)
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
