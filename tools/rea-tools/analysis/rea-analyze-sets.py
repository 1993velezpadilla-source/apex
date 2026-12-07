import hashlib, json, pathlib, subprocess, sys
import numpy as np, soundfile as sf

REA = pathlib.Path(r"C:\APEX_WORK\rea-portable\root\kindria-rea-portable\bin\rea.exe")
PROBES = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\probes-native-48000")
SILVER = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\native-silver-full-48000")
APEX = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\apex-renders-48000")
OUT = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\rea-analysis-48000")
SILVER_LATENCY = 87
APEX_LATENCY = 0

def sha(p):
    h = hashlib.sha256()
    with p.open("rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()

def pad_wet(src, dst, latency, rate, channels):
    x, sr = sf.read(src, dtype="float32", always_2d=True)
    if sr != rate or x.shape[1] != channels:
        raise SystemExit(f"unexpected wet format {src}: {sr} {x.shape}")
    if latency:
        x = np.concatenate([x, np.zeros((latency, channels), dtype=np.float32)], axis=0)
    sf.write(dst, x, rate, subtype="FLOAT")
    return sha(dst)

manifest = json.loads((PROBES / "manifest.json").read_text(encoding="utf-8"))
entries = manifest["entries"]
OUT.mkdir(exist_ok=True)
summary = {"schema": "rea.analysis.sets.v1", "probe_manifest_sha256": sha(PROBES / "manifest.json"), "sets": {}}
for set_name, root, latency in (("silver", SILVER, SILVER_LATENCY), ("apex", APEX, APEX_LATENCY)):
    dest = OUT / set_name
    dest.mkdir(exist_ok=True)
    rows = []
    for e in entries:
        dry = PROBES / e["dry"]
        if set_name == "silver":
            src = root / e["id"] / "wet.wav"
            wet = dest / (e["id"] + "-wet-padded.wav")
            wet_sha = pad_wet(src, wet, latency, manifest["sample_rate"], manifest["channels"])
            source_sha = sha(src)
        else:
            wet = root / e["id"] / "integrated.wav"
            source_sha = wet_sha = sha(wet)
        if e["kind"] == "audio-measure":
            cmd = [str(REA), "audio-measure", "--input", str(dry), "--output", str(wet),
                   "--tone-hz", "1000", "--start", "48000", "--frames", "48000", "--latency", str(latency)]
        elif e["kind"] == "audio-response":
            cmd = [str(REA), "audio-response", "--input", str(dry), "--output", str(wet),
                   "--plan", str(PROBES / e["plan"]), "--latency", str(latency)]
        else:
            cmd = [str(REA), "audio-dynamics", "--input", str(dry), "--output", str(wet),
                   "--plan", str(PROBES / e["plan"]), "--latency", str(latency)]
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            raise SystemExit(f"{set_name}/{e['id']} analysis failed: {r.stderr[-4000:]}")
        report = json.loads(r.stdout)
        out = dest / (e["id"] + ".json")
        out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        rows.append({
            "id": e["id"], "kind": e["kind"], "latency_samples": latency,
            "dry_sha256": e["dry_sha256"], "wet_source_sha256": source_sha,
            "wet_analyzed_sha256": wet_sha, "wet_analyzed_path": str(wet),
            "analysis_sha256": sha(out), "analysis_path": str(out),
        })
        print(set_name, e["id"], "ok")
    summary["sets"][set_name] = {"root": str(root), "latency_samples": latency, "results": rows}
(OUT / "analysis-manifest.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
print("complete", sum(len(v["results"]) for v in summary["sets"].values()), "of", 2 * len(entries))
