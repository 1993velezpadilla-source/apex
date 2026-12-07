import hashlib, json, pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
EV = ROOT / "research" / "rea-tools" / "evidence"
REPORT = ROOT / "research" / "rea-tools" / "REA_TOOLS_CERTIFICATION.md"
PATCH_DIR = ROOT / "tools" / "rea-tools" / "patched"

def sha(p):
    h = hashlib.sha256()
    h.update(pathlib.Path(p).read_bytes())
    return h.hexdigest()

def fail(msg):
    print("FAIL:", msg)
    raise SystemExit(1)

def check(ok, msg):
    if not ok:
        fail(msg)
    print("ok:", msg)

# 1. Evidence manifest
manifest = EV / "SHA256SUMS.txt"
check(manifest.is_file(), "evidence SHA256SUMS exists")
count = 0
for line in manifest.read_text(encoding="utf-8-sig").splitlines():
    if not line.strip():
        continue
    m = re.match(r"^([0-9a-f]{64})\s+(.+)$", line.strip())
    check(m is not None, "manifest line format: " + line[:80])
    expected, rel = m.group(1), m.group(2)
    p = ROOT / rel
    check(p.is_file(), "evidence file exists: " + rel)
    check(sha(p) == expected, "evidence hash: " + rel)
    count += 1
check(count >= 40, f"evidence file count >= 40 (got {count})")

# 2. Certification summary invariants
summary = json.loads((EV / "certification-summary.json").read_text(encoding="utf-8"))
check(summary.get("schema") == "apex.rea-tools.certification.v1", "summary schema")
check("NOT FULL GREEN" in summary.get("status", ""), "summary explicitly not FULL GREEN")
check(summary["selftests"]["all_pass"] is True, "all selftests pass")
check(summary["selftests"]["total"] >= 300, "selftest total >= 300")
host = summary["real_vst3"]["host_check"]
check(host["complete"] is True, "host-check complete")
check(host["windows_vst3_verified"] is True, "host-check real Windows VST3 verified")
for key in ("campaign_eq", "campaign_all"):
    c = summary["real_vst3"][key]
    check(c["complete"] is True, key + " complete")
    check(c["windows_vst3_verified"] is True, key + " real Windows VST3 verified")
native = summary["real_vst3"]["native_full"]
check(native["complete"] is True, "native suite complete")
check(native["captures"] == 9, "native suite 9 captures")
check(native["parameter_plan_sha256"], "native parameter plan hash present")
pe = summary["real_vst3"]["parameter_evidence"]
check(pe["parameter_count"] >= 2000, "parameter snapshot has >= 2000 params")
check(pe["requested_vs_readback_max"] == 0.0, "parameter readback exact")
cmp = summary["comparison_silver_vs_apex"]
check("measured-differences" in cmp["status"], "comparison status is measured-differences")
check(cmp["latencies"]["silver_samples"] == 87, "Silver latency 87")
check(cmp["latencies"]["apex_samples"] == 0, "APEX latency 0")
check(cmp["metrics"]["harmonic_h2_db"]["max_abs"] > 1, "H2 difference is reported")
check(cmp["counts_within_tolerance"]["response_gain"] < cmp["counts_within_tolerance"]["response_gain_total"], "response tolerance is not all-pass")
check(cmp["counts_within_tolerance"]["harmonic_h2"] < cmp["counts_within_tolerance"]["harmonic_h2_total"], "H2 tolerance is not all-pass")

# 3. Patched copies
patched_manifest = PATCH_DIR / "SHA256SUMS.txt"
check(patched_manifest.is_file(), "patched SHA256SUMS exists")
patched = {}
for line in patched_manifest.read_text(encoding="utf-8-sig").splitlines():
    if not line.strip():
        continue
    m = re.match(r"^([0-9a-f]{64})\s+(.+)$", line.strip())
    check(m is not None, "patched manifest line")
    expected, name = m.group(1), m.group(2)
    p = PATCH_DIR / name
    check(p.is_file(), "patched file exists: " + name)
    check(sha(p) == expected, "patched hash: " + name)
    patched[name] = expected
check(len(patched) >= 6, "at least 6 patched files")
for name, meta in summary["integration"]["patched_files"].items():
    check(name in patched, "summary patch present: " + name)
    check(meta["active_sha256"] == patched[name], "summary patch hash matches: " + name)
    check(meta["changed"] is True, "patch is actually changed: " + name)

# 4. Report content
report = REPORT.read_text(encoding="utf-8")
for needle in ["NOT FULL GREEN", "308/308", "APEX vs Silver", "Functional backup", "harmonic-6"]:
    check(needle in report, "report contains: " + needle)
print("REA Tools static certification checks passed.")
