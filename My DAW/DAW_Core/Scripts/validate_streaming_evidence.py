"""Offline streaming qualification report. Never grants runtime authority.

Input must be a trusted CI extraction, not a user-controlled runtime file.
Manifest hashes verify integrity, not authenticity. Each cell is independently
qualified, with no extrapolation to other hardware, stream counts or sessions.
"""
import argparse
import hashlib
import json
import re
from decimal import Decimal, InvalidOperation
from pathlib import Path

CELLS = {(r, b) for r in (44100, 48000) for b in (32, 64, 128, 256)}
INTS = set("rate sources exact_seek_pcm buffer callbacks compared missing wrong over late_starts late_completions missing_callbacks max_missing_source_frames".split())
TIMES = {"budget_us", "initial_prime_us", "cold_seek_us"} | {
    f"{p}_{kind}_us" for p in ("p50", "p95", "p99", "max")
    for kind in ("render", "wake_late", "completion_late")
}
FIELDS = INTS | TIMES
HEX = re.compile(r"[0-9a-fA-F]{64}")

def require(ok, message):
    if not ok:
        raise ValueError(message)

def unique_object(pairs):
    obj = {}
    for k, v in pairs:
        require(k not in obj, "duplicate JSON field")
        obj[k] = v
    return obj

def rows(text, tag='[STREAM_RT_MATRIX]'):
    out = {}
    for line in text.splitlines():
        if not line.startswith(tag + " "):
            continue
        d = {}
        for item in line.split()[1:]:
            k, sep, value = item.partition("=")
            require(sep and k in FIELDS and k not in d, "invalid/duplicate metric")
            require(len(value) <= 32, "metric too long")
            if k in INTS:
                require(re.fullmatch(r"[0-9]+", value), "invalid integer")
                d[k] = int(value)
            else:
                require(re.fullmatch(r"[0-9]+[.,][0-9]+", value), "invalid timing")
                d[k] = Decimal(value.replace(",", "."))
        require(set(d) == FIELDS, "missing metrics")
        key = (d["rate"], d["buffer"])
        require(key in CELLS and key not in out, "unexpected/duplicate matrix cell")
        out[key] = d
    require(set(out) == CELLS, "incomplete matrix")
    return out

def evaluate(d):
    rate, n = d["rate"], d["buffer"]
    callbacks = 81920 // n
    budget_ns = n * 10**9 // rate
    expected = callbacks * n * 8 * 2
    require(d["sources"] == 8 and d["callbacks"] == callbacks, "unexpected workload")
    require(d["exact_seek_pcm"] == 3 * 8 * n * 2, "incomplete seek oracle")
    require(d["compared"] + 2*d["missing"] == expected, "PCM accounting mismatch")
    require(abs(d["budget_us"] - Decimal(n)*10**6/rate) <= Decimal("0.001"), "incorrect budget")
    for kind in ("render", "wake_late", "completion_late"):
        ordered = [d[f"{p}_{kind}_us"] for p in ("p50","p95","p99","max")]
        require(ordered == sorted(ordered), "unordered percentiles")
    for field in ("over", "late_starts", "late_completions", "missing_callbacks"):
        require(d[field] <= callbacks, "callback count outside workload")
    require(d["max_missing_source_frames"] <= 8*n, "missing count outside block")
    require(d["missing_callbacks"] <= d["missing"] <= d["missing_callbacks"]*8*n, "missing callback accounting")
    require((d["missing"] == 0) == (d["max_missing_source_frames"] == 0), "missing maximum accounting")
    require(d["max_missing_source_frames"] <= d["missing"], "missing maximum exceeds total")
    require(d["late_starts"] <= d["late_completions"], "deadline accounting")
    reasons = [k for k in ("missing","wrong","over","late_starts","late_completions","missing_callbacks") if d[k]]
    # Log rounding is to 0.001 us. Use the conservative upper bound +1 ns.
    p99_ns = int(d["p99_render_us"]*1000) + 1
    max_ns = int(d["max_render_us"]*1000) + 1
    if d["p99_render_us"] == 0 or p99_ns > budget_ns//4:
        reasons.append("p99_budget")
    if max_ns > budget_ns//2:
        reasons.append("max_budget")
    return {"rate":rate,"buffer":n,"streams":8,"callbacks":callbacks,
            "pcm_compared":d["compared"],"p99_ns_upper":p99_ns,
            "max_ns_upper":max_ns,"budget_ns":budget_ns,
            "performance_candidate":not reasons,"reasons":reasons,
            "runtime_authorized":False}

def validate(directory, expected_commit, require_highres=False, diagnostic_only=False):
    require(re.fullmatch(r"[0-9a-f]{40}", expected_commit), "invalid expected commit")
    root = Path(directory)
    manifest = json.loads((root/"manifest.json").read_text(encoding="utf-8-sig"),
                          object_pairs_hook=unique_object)
    require(manifest["schemaVersion"] == 1, "manifest schema")
    source = manifest["source"]
    require(source["outerCommit"] == expected_commit and source["applicationCommit"] == expected_commit, "source mismatch")
    require(type(source["outerDirty"]) is bool and type(source["applicationDirty"]) is bool, "invalid dirty flags")
    clean = not source["outerDirty"] and not source["applicationDirty"]
    require(clean or diagnostic_only, "source dirty")
    # Diagnostic mode never promotes a cell to a qualified candidate,
    # even if its numerical performance checks pass.
    def classify(d):
        result = evaluate(d)
        if diagnostic_only:
            result["numerical_limits_met"] = result["performance_candidate"]
            result["performance_candidate"] = False
            result["reasons"].append("diagnostic_only")
            if not clean:
                result["reasons"].append("source_dirty")
        return result
    require(manifest["build"]["configuration"] == "Release" and manifest["build"]["platform"] == "x64"
            and HEX.fullmatch(manifest["build"]["binarySha256"]), "build mismatch")
    require(type(manifest["execution"]["exitCode"]) is int and manifest["execution"]["exitCode"] == 0, "failed execution")
    artifacts = {}
    for a in manifest["artifacts"]:
        name = a["path"]
        require(name in ("stdout.txt","stderr.txt","results.json","run-status.json","native-crash.dmp") and name not in artifacts,
                "unexpected or duplicate artifact")
        path = root/name
        require(path.is_file() and not path.is_symlink(), "missing or linked artifact")
        require(0 <= a["bytes"] <= 128*1024*1024 and path.stat().st_size == a["bytes"], "artifact length mismatch")
        require(HEX.fullmatch(a["sha256"]) and hashlib.sha256(path.read_bytes()).hexdigest() == a["sha256"].lower(),
                "artifact hash mismatch")
        artifacts[name] = path
    require({"stdout.txt","results.json","run-status.json"} <= artifacts.keys() and "native-crash.dmp" not in artifacts,
            "missing required evidence or crash")
    status = json.loads(artifacts["run-status.json"].read_text(encoding="utf-8-sig"),object_pairs_hook=unique_object)
    require(status["status"] == "PASS", "run not PASS")
    stdout = artifacts["stdout.txt"].read_text(encoding="utf-8-sig")
    matrix = rows(stdout)
    comparison = None
    has_highres = any(line.startswith("[STREAM_RT_HIGHRES]") for line in stdout.splitlines())
    require(not require_highres or has_highres, "missing high-resolution matrix")
    if has_highres:
        highres = rows(stdout, "[STREAM_RT_HIGHRES]")
        comparison = []
        for k in sorted(CELLS):
            baseline = classify(matrix[k])
            improved = classify(highres[k])
            comparison.append({"rate":k[0],"buffer":k[1],
                "standard":baseline,"high_resolution":improved,
                "standard_wake_p99_us":str(matrix[k]["p99_wake_late_us"]),
                "high_resolution_wake_p99_us":str(highres[k]["p99_wake_late_us"]),
                "standard_late_completions":matrix[k]["late_completions"],
                "high_resolution_late_completions":highres[k]["late_completions"],
                "runtime_authorized":False})
    return {"schema":1,"commit":expected_commit,"binary_sha256":manifest["build"]["binarySha256"],
            "run_id":manifest["runId"],"environment":manifest["environment"],
            "source_clean":clean,"diagnostic_only":diagnostic_only,
            "cells":[classify(matrix[k]) for k in sorted(CELLS)],"pacing_comparison":comparison,"runtime_authorized":False}

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("directory")
    parser.add_argument("--commit", required=True)
    parser.add_argument("--require-highres", action="store_true")
    parser.add_argument("--diagnostic-only", action="store_true")
    args = parser.parse_args()
    try:
        print(json.dumps(validate(args.directory,args.commit,args.require_highres,args.diagnostic_only),indent=2))
    except (ValueError, KeyError, TypeError, OSError, InvalidOperation) as exc:
        parser.exit(2, f"STREAM_EVIDENCE rejected: {exc}\n")
