import hashlib, json, pathlib, shutil, subprocess, sys
import soundfile as sf

EXE = pathlib.Path(r"C:\Users\1993v\OneDrive\Desktop\vst ports\la2a\apex\work\stage181-kit\opto-audition.exe")
PROBES = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\probes-native-48000")
OUT = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\apex-renders-48000")
PR = "25"
GAIN = "14.5"

def sha(p):
    h = hashlib.sha256()
    with p.open("rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()

manifest = json.loads((PROBES / "manifest.json").read_text(encoding="utf-8"))
OUT.mkdir(exist_ok=True)
rows = []
for e in manifest["entries"]:
    dry = PROBES / e["dry"]
    if sha(dry) != e["dry_sha256"]:
        raise SystemExit("dry hash mismatch: " + e["id"])
    d = OUT / e["id"]
    if d.exists():
        shutil.rmtree(d)
    r = subprocess.run([str(EXE), str(dry), str(d), PR, GAIN], capture_output=True, text=True, timeout=300)
    if r.returncode != 0:
        raise SystemExit(f"render failed {e['id']}: {r.returncode} {r.stderr}")
    wet = d / "integrated.wav"
    info = sf.info(wet)
    if info.frames != e["frames"] or info.samplerate != manifest["sample_rate"] or info.channels != manifest["channels"]:
        raise SystemExit(f"shape mismatch {e['id']}: {info}")
    rows.append({
        "id": e["id"],
        "kind": e["kind"],
        "dry": str(dry),
        "dry_sha256": e["dry_sha256"],
        "wet": str(wet),
        "wet_sha256": sha(wet),
        "frames": e["frames"],
        "sample_rate": info.samplerate,
        "channels": info.channels,
        "pr": PR,
        "gain_db": GAIN,
        "renderer_sha256": sha(EXE),
    })
    print(e["id"], rows[-1]["wet_sha256"])
report = {
    "schema": "apex.opto.probe-renders.v1",
    "renderer": str(EXE),
    "renderer_sha256": sha(EXE),
    "pr": PR,
    "gain_db": GAIN,
    "probe_manifest_sha256": sha(PROBES / "manifest.json"),
    "complete": len(rows) == len(manifest["entries"]),
    "results": rows,
}
(OUT / "apex-render-manifest.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print("complete", report["complete"], "entries", len(rows))
sys.exit(0 if report["complete"] else 1)
