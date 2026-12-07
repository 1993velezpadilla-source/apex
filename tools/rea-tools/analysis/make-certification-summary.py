import hashlib, json, pathlib, platform, sys, datetime

REPO = pathlib.Path(r"C:\Users\1993v\OneDrive\Desktop\vst ports\la2a\apex")
EV = REPO / "research" / "rea-tools" / "evidence"
PORT = pathlib.Path(r"C:\APEX_WORK\rea-portable\root\kindria-rea-portable")
AUDIO = PORT / "extensions" / "audio"
BASE = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence")
V09 = pathlib.Path(r"C:\APEX_WORK\rea-audio-universal-host\REA-Audio-Universal-v0.9 (8)")
V010 = pathlib.Path(r"C:\APEX_WORK\rea-audio-universal-host\REA_Audio_Native_Capture_v0.10_candidate (1)")
NATIVE_HOST = pathlib.Path(r"C:\APEX_WORK\rea-audio-universal-host\native-host-46973362720")

def sha(p):
    p = pathlib.Path(p)
    h = hashlib.sha256()
    if p.is_dir():
        for f in sorted(x for x in p.rglob("*") if x.is_file()):
            h.update(f.relative_to(p).as_posix().encode())
            h.update(b"\0")
            h.update(f.read_bytes())
    else:
        h.update(p.read_bytes())
    return h.hexdigest()

def load(p):
    return json.loads(pathlib.Path(p).read_text(encoding="utf-8-sig"))

def compact_selftest(name, path, kind):
    d = load(path)
    return {"name": name, "kind": kind, "passed": d.get("passed"), "total": d.get("total"),
            "evidence": str(path.relative_to(REPO)).replace("\\", "/"), "sha256": sha(path)}

selftests = []
for name, f in [
    ("camino-render", "render-test-results.json"),
    ("host-check", "host-check-test-results.json"),
    ("campaign", "campaign-test-results.json"),
    ("suite", "suite-test-results.json"),
    ("probes", "probes-test-results.json"),
    ("response", "response-test-results.json"),
    ("dynamics", "dynamics-test-results.json"),
    ("v02", "selftest-results.json"),
]:
    selftests.append(compact_selftest(name, EV / "selftests" / f, "selftest"))
for name, passed, total, log in [
    ("v01", 11, 11, "selftest-v01.py.final.log"),
    ("native-suite-v0.10", 11, 11, "selftest-native-suite.py.final.log"),
    ("parameter-contract", 15, 15, "selftest-parameter-contract.py.final.log"),
]:
    path = EV / "selftests" / log
    selftests.append({"name": name, "kind": "selftest", "passed": passed, "total": total,
                      "evidence": str(path).replace("\\", "/"), "log": path.read_text(encoding="utf-8-sig").strip()})

host = load(BASE / "host-check-silver-2" / "host-check.json")
all_campaign = load(BASE / "campaign-silver-all-v2" / "campaign-index.json")
eq_campaign = load(BASE / "campaign-silver-eq-v2" / "campaign-index.json")
native = load(BASE / "native-silver-full-48000" / "native-campaign.json")
comparison = load(BASE / "rea-analysis-48000" / "comparison" / "comparison.json")
perf = load(BASE / "performance-final.json")
cap = load(BASE / "native-silver-full-48000" / "harmonic-6" / "capture.json")

def param(cap, idx, which):
    return cap["parameter_evidence"][which][idx]

params = {
    "schema": "apex.rea-tools.native-parameter-summary.v1",
    "source_capture": str(BASE / "native-silver-full-48000" / "harmonic-6" / "capture.json"),
    "plugin": cap["plugin"],
    "parameter_count": len(cap["parameter_evidence"]["initial"]),
    "initial": {
        "Peak Reduct": {"index": 0, "value": param(cap, 0, "initial")["value"], "text": param(cap, 0, "initial")["text"]},
        "Gain": {"index": 1, "value": param(cap, 1, "initial")["value"], "text": param(cap, 1, "initial")["text"]},
    },
    "final": {
        "Peak Reduct": {"index": 0, "value": param(cap, 0, "final")["value"], "text": param(cap, 0, "final")["text"]},
        "Gain": {"index": 1, "value": param(cap, 1, "final")["value"], "text": param(cap, 1, "final")["text"]},
    },
    "events": cap["parameter_evidence"]["events"],
    "requested_vs_readback_max": cap["parameter_evidence"]["requested_vs_readback_max"],
    "settings_status": cap["settings_status"],
    "capture_io": {"input_sha256": cap["input_sha256"], "output": cap["output"], "host_sha256": cap["host_sha256"], "host_log_sha256": cap["host_log_sha256"]},
}
(EV / "real-vst3" / "native-parameter-summary.json").write_text(json.dumps(params, indent=2) + "\n", encoding="utf-8")

# Comparison extracts
metrics = comparison["metrics"]
counts = comparison["counts_within_tolerance"]
tones = comparison["cases"]["response-6"]["tones"]
worst_tones = sorted(tones, key=lambda t: abs(t.get("delta_gain_db") or 0), reverse=True)[:6]
worst_phase = sorted(tones, key=lambda t: abs(t.get("delta_phase_deg") or 0), reverse=True)[:6]
harmonics = {}
for cid in ["harmonic-36", "harmonic-18", "harmonic-6"]:
    row = comparison["cases"][cid]["rows"][0]
    harmonics[cid] = {k: row[k] for k in [
        "input_dbfs", "silver_gain_db", "apex_gain_db", "delta_gain_db",
        "silver_thd_percent", "apex_thd_percent", "silver_h2_dbc", "apex_h2_dbc",
        "silver_h3_dbc", "apex_h3_dbc", "delta_h2_db", "delta_h3_db"]}
ladder = [{
    "id": p["id"], "input_dbfs": p["input_dbfs"],
    "silver_gain_db": p["silver_gain_db"], "apex_gain_db": p["apex_gain_db"],
    "delta_gain_db": p["delta_gain_db"]} for p in comparison["cases"]["level-ladder"]["plateaus"]]
recovery = {}
for cid in ["recovery-1s", "recovery-10s"]:
    c = comparison["cases"][cid]
    rec = {"plateaus": c["plateaus"], "transitions": c["transitions"]}
    recovery[cid] = rec

patched = {}
for f in ["audio-render.py", "audio-suite.py", "audio-campaign.py", "selftest-render.py", "selftest-host-check.py", "selftest-campaign.py", "rea-audio.cmd"]:
    ap = AUDIO / f
    orig = V09 / f
    patched[f] = {
        "active_sha256": sha(ap),
        "original_sha256": sha(orig) if orig.exists() else None,
        "changed": (sha(ap) != sha(orig)) if orig.exists() else None,
        "repo_copy": f"tools/rea-tools/patched/{f}",
    }

summary = {
    "schema": "apex.rea-tools.certification.v1",
    "generated_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
    "platform": platform.platform(),
    "status": "AMBER: real execution verified; measured APEX-vs-Silver differences remain; NOT FULL GREEN; no PCM/commercial equivalence claimed.",
    "integration": {
        "portable_root": str(PORT),
        "extension_dir": str(AUDIO),
        "launcher": {"path": str(PORT / "bin" / "rea.exe"), "sha256": sha(PORT / "bin" / "rea.exe")},
        "runtime": {
            "node": {"path": str(PORT / "runtime" / "node-win-x64" / "node.exe"), "sha256": sha(PORT / "runtime" / "node-win-x64" / "node.exe"), "version": "v24.22.3"},
            "python": {"path": str(PORT / "runtime" / "python312" / "python.exe"), "sha256": sha(PORT / "runtime" / "python312" / "python.exe"), "version": "3.12.1"},
            "pip_pyz": {"path": str(AUDIO / "bootstrap" / "pip.pyz"), "sha256": sha(AUDIO / "bootstrap" / "pip.pyz")},
        },
        "native_host": {"path": str(AUDIO / "native-host" / "rea-native-host.exe"), "sha256": sha(AUDIO / "native-host" / "rea-native-host.exe")},
        "packages": {
            "v0.9": {"source_dir": str(V09), "sha256sums_sha256": sha(V09 / "SHA256SUMS.txt") if (V09 / "SHA256SUMS.txt").exists() else None},
            "v0.10": {"source_dir": str(V010), "sha256sums_sha256": sha(V010 / "SHA256SUMS.txt") if (V010 / "SHA256SUMS.txt").exists() else None},
        },
        "patched_files": patched,
    },
    "plugins": {
        "silver": {"bundle": r"C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3", "inner_binary_sha256": sha(r"C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3\Contents\x86_64-win\uaudio_teletronix_la-2a_silver.vst3"), "class_name": native["class_name"], "reported_latency_samples": 87, "uid": -159212213},
        "apex": {"renderer": r"C:\Users\1993v\OneDrive\Desktop\vst ports\la2a\apex\work\stage181-kit\opto-audition.exe", "renderer_sha256": sha(r"C:\Users\1993v\OneDrive\Desktop\vst ports\la2a\apex\work\stage181-kit\opto-audition.exe"), "measured_latency_samples_impulse": 0, "mapping": {"silver_peak_reduct_normalized": 0.25, "silver_gain_normalized": 0.5, "apex_peak_reduct_percent": 25, "apex_gain_db": 14.5}},
    },
    "selftests": {"passed": sum(x["passed"] for x in selftests), "total": sum(x["total"] for x in selftests), "all_pass": all(x["passed"] == x["total"] for x in selftests), "items": selftests},
    "real_vst3": {
        "host_check": {k: host[k] for k in ["schema", "platform", "python", "pointer_bits", "synthetic_ready", "real_vst3_render_verified", "windows_vst3_verified", "complete"]} | {"checks": len(host["checks"]), "captures": len(host["captures"]), "evidence": "research/rea-tools/evidence/real-vst3/host-check.json"},
        "campaign_eq": {"schema": eq_campaign["schema"], "profile": eq_campaign["profile"], "complete": eq_campaign["complete"], "windows_vst3_verified": eq_campaign["windows_vst3_verified"], "rates": eq_campaign["rates"], "host_report_sha256": eq_campaign["host_report_sha256"], "evidence": "research/rea-tools/evidence/real-vst3/campaign-index.json"},
        "campaign_all": {"schema": all_campaign["schema"], "profile": all_campaign["profile"], "complete": all_campaign["complete"], "windows_vst3_verified": all_campaign["windows_vst3_verified"], "rates": all_campaign["rates"], "host_report_sha256": all_campaign["host_report_sha256"], "evidence": "research/rea-tools/evidence/real-vst3/campaign-all-index.json"},
        "native_full": {"schema": native["schema"], "backend": native["backend"], "class_name": native["class_name"], "complete": native["complete"], "selected": native["selected"], "captures": len(native["results"]), "sample_rate": native["sample_rate"], "block_size": native["block_size"], "probe_manifest_sha256": native["probe_manifest_sha256"], "parameter_plan_sha256": native["parameter_plan_sha256"], "host": native["host"], "evidence": "research/rea-tools/evidence/real-vst3/native-campaign.json"},
        "parameter_evidence": params,
    },
    "comparison_silver_vs_apex": {
        "schema": comparison["schema"],
        "status": comparison["status"],
        "latencies": {"silver_samples": 87, "apex_samples": 0},
        "tolerances_exploratory": comparison["tolerances_exploratory"],
        "metrics": metrics,
        "counts_within_tolerance": counts,
        "response_6_worst_gain": worst_tones,
        "response_6_worst_phase": worst_phase,
        "harmonics": harmonics,
        "ladder": ladder,
        "recovery": recovery,
        "evidence": "research/rea-tools/evidence/comparison/comparison.json",
    },
    "performance": perf,
    "limitations": [
        "No authorized dry vocal stems were available; voice ABX/preference testing was not run.",
        "APEX vs Silver is a measured comparison, not PCM or commercial equivalence.",
        "Silver streamed wet files contain exactly the input frame count (no tail); aligned analysis used a +87-zero-sample analysis copy only. Original native evidence is unchanged.",
        "APEX latency was measured as 0 samples with an impulse; Silver reports 87 samples and was analyzed with --latency 87.",
        "Harmonic probes use dBFS peak levels (-36/-18/-6 peak = -39.01/-21.01/-9.01 RMS); results are not directly interchangeable with other level conventions.",
        "Performance wall/peak/CPU sampled at 5-10 ms; short-lived APEX process shows only 5 modules at peak, so module count for APEX is not a full load inventory.",
        "UADx/Pedalboard rendering does not prove licensing, factory preset defaults, or commercial equivalence.",
        "Proprietary UAD binaries and host artifacts are not published in the repository or CI.",
    ],
}
(EV / "certification-summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
print("selftests", summary["selftests"]["passed"], "/", summary["selftests"]["total"], "all_pass", summary["selftests"]["all_pass"])
print("wrote", EV / "certification-summary.json")
print("wrote", EV / "real-vst3" / "native-parameter-summary.json")
