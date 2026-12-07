import csv, hashlib, json, math, pathlib

ROOT = pathlib.Path(r"C:\APEX_WORK\rea-tools-evidence\rea-analysis-48000")
SILVER = ROOT / "silver"
APEX = ROOT / "apex"
OUT = ROOT / "comparison"
OUT.mkdir(exist_ok=True)

def load(path):
    return json.loads(path.read_text(encoding="utf-8"))

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def dbc(h, n):
    if not h or h[0] <= 0 or len(h) <= n or h[n] <= 0:
        return None
    return 20.0 * math.log10(h[n] / h[0])

def phase_delta(a, b):
    if a is None or b is None:
        return None
    return ((a - b + 180.0) % 360.0) - 180.0

def stats(values):
    values = [v for v in values if v is not None and math.isfinite(v)]
    if not values:
        return {"n": 0}
    return {
        "n": len(values),
        "mean": sum(values) / len(values),
        "mean_abs": sum(abs(v) for v in values) / len(values),
        "max_abs": max(abs(v) for v in values),
        "rms": math.sqrt(sum(v * v for v in values) / len(values)),
    }

cases = {}
for name in ("response-36", "response-18", "response-6"):
    s, a = load(SILVER / f"{name}.json"), load(APEX / f"{name}.json")
    tones = {}
    for ch in (0, 1):
        for st, at in zip(s["metrics"][ch]["tones"], a["metrics"][ch]["tones"]):
            tones.setdefault(st["id"], {
                "hz": st["hz"],
                "silver_gain_db": st["gain_db"], "apex_gain_db": at["gain_db"],
                "delta_gain_db": at["gain_db"] - st["gain_db"] if at["gain_db"] is not None and st["gain_db"] is not None else None,
                "silver_phase_deg": st["phase_deg"], "apex_phase_deg": at["phase_deg"],
                "delta_phase_deg": phase_delta(at["phase_deg"], st["phase_deg"]),
            })
    cases[name] = {"kind": "response", "tones": list(tones.values())}

for name in ("harmonic-36", "harmonic-18", "harmonic-6"):
    s, a = load(SILVER / f"{name}.json"), load(APEX / f"{name}.json")
    rows = []
    for ch in (0, 1):
        sm, am = s["metrics"][ch], a["metrics"][ch]
        st, at = sm["output_tone"], am["output_tone"]
        sh, ah = st["harmonics_peak"], at["harmonics_peak"]
        row = {
            "channel": ch + 1,
            "input_dbfs": sm["input"]["rms_dbfs"],
            "silver_gain_db": sm["gain_db"], "apex_gain_db": am["gain_db"],
            "delta_gain_db": am["gain_db"] - sm["gain_db"],
            "silver_thd_percent": st["thd_percent"], "apex_thd_percent": at["thd_percent"],
            "silver_h2_dbc": dbc(sh, 1), "apex_h2_dbc": dbc(ah, 1),
            "silver_h3_dbc": dbc(sh, 2), "apex_h3_dbc": dbc(ah, 2),
        }
        row["delta_h2_db"] = row["apex_h2_dbc"] - row["silver_h2_dbc"] if row["apex_h2_dbc"] is not None and row["silver_h2_dbc"] is not None else None
        row["delta_h3_db"] = row["apex_h3_dbc"] - row["silver_h3_dbc"] if row["apex_h3_dbc"] is not None and row["silver_h3_dbc"] is not None else None
        rows.append(row)
    cases[name] = {"kind": "harmonic", "rows": rows}

for name in ("level-ladder", "recovery-1s", "recovery-10s"):
    s, a = load(SILVER / f"{name}.json"), load(APEX / f"{name}.json")
    plateaus = []
    for sp, ap in zip(s["metrics"][0]["plateaus"], a["metrics"][0]["plateaus"]):
        plateaus.append({
            "id": sp["id"], "input_dbfs": sp["input_dbfs"],
            "silver_output_dbfs": sp["output_dbfs"], "apex_output_dbfs": ap["output_dbfs"],
            "silver_gain_db": sp["gain_db"], "apex_gain_db": ap["gain_db"],
            "delta_gain_db": ap["gain_db"] - sp["gain_db"],
            "delta_output_db": ap["output_dbfs"] - sp["output_dbfs"],
        })
    transitions = []
    for st, at in zip(s["metrics"][0]["transitions"], a["metrics"][0]["transitions"]):
        sc = {c["fraction"]: c for c in st["crossings"]}
        ac = {c["fraction"]: c for c in at["crossings"]}
        crossings = []
        for frac in sorted(set(sc) | set(ac)):
            crossings.append({
                "fraction": frac,
                "silver_elapsed_ms": sc.get(frac, {}).get("elapsed_ms"),
                "apex_elapsed_ms": ac.get(frac, {}).get("elapsed_ms"),
                "delta_ms": (ac[frac]["elapsed_ms"] - sc[frac]["elapsed_ms"]) if sc.get(frac, {}).get("elapsed_ms") is not None and ac.get(frac, {}).get("elapsed_ms") is not None else None,
            })
        transitions.append({
            "id": st["id"], "at": st["at"], "until": st["until"],
            "silver_delta_gain_db": st["delta_gain_db"], "apex_delta_gain_db": at["delta_gain_db"],
            "delta_of_delta_db": at["delta_gain_db"] - st["delta_gain_db"],
            "crossings": crossings,
        })
    cases[name] = {"kind": "dynamics", "plateaus": plateaus, "transitions": transitions}

resp_deltas = [t["delta_gain_db"] for n in ("response-36", "response-18", "response-6") for t in cases[n]["tones"] if t["delta_gain_db"] is not None]
resp_phase = [t["delta_phase_deg"] for n in ("response-36", "response-18", "response-6") for t in cases[n]["tones"] if t["delta_phase_deg"] is not None]
harm_gain = [r["delta_gain_db"] for n in ("harmonic-36", "harmonic-18", "harmonic-6") for r in cases[n]["rows"]]
harm_h2 = [r["delta_h2_db"] for n in ("harmonic-36", "harmonic-18", "harmonic-6") for r in cases[n]["rows"] if r["delta_h2_db"] is not None]
harm_h3 = [r["delta_h3_db"] for n in ("harmonic-36", "harmonic-18", "harmonic-6") for r in cases[n]["rows"] if r["delta_h3_db"] is not None]
ladder = [p["delta_gain_db"] for p in cases["level-ladder"]["plateaus"]]
tolerances = {"response_gain_db": 1.0, "response_phase_deg": 10.0, "harmonic_gain_db": 1.0, "harmonic_h2_db": 6.0, "harmonic_h3_db": 6.0, "ladder_gain_db": 1.0}
summary = {
    "schema": "apex.silver.rea-comparison.v1",
    "silver_analysis_dir": str(SILVER),
    "apex_analysis_dir": str(APEX),
    "input_identity": "Same REA probe manifest and dry hashes for both sets; verify analysis-manifest.json.",
    "silver_latency_samples": 87,
    "apex_latency_samples_measured_impulse": 0,
    "tolerances_exploratory": tolerances,
    "metrics": {
        "response_gain_db": stats(resp_deltas),
        "response_phase_deg": stats(resp_phase),
        "harmonic_gain_db": stats(harm_gain),
        "harmonic_h2_db": stats(harm_h2),
        "harmonic_h3_db": stats(harm_h3),
        "ladder_gain_db": stats(ladder),
    },
    "counts_within_tolerance": {
        "response_gain": sum(abs(v) <= tolerances["response_gain_db"] for v in resp_deltas),
        "response_gain_total": len(resp_deltas),
        "response_phase": sum(abs(v) <= tolerances["response_phase_deg"] for v in resp_phase),
        "response_phase_total": len(resp_phase),
        "harmonic_gain": sum(abs(v) <= tolerances["harmonic_gain_db"] for v in harm_gain),
        "harmonic_gain_total": len(harm_gain),
        "harmonic_h2": sum(abs(v) <= tolerances["harmonic_h2_db"] for v in harm_h2),
        "harmonic_h2_total": len(harm_h2),
        "harmonic_h3": sum(abs(v) <= tolerances["harmonic_h3_db"] for v in harm_h3),
        "harmonic_h3_total": len(harm_h3),
        "ladder_gain": sum(abs(v) <= tolerances["ladder_gain_db"] for v in ladder),
        "ladder_gain_total": len(ladder),
    },
    "status": "measured-differences; not a claim of PCM or commercial equivalence",
    "cases": cases,
    "evidence_sha256": {
        "silver": {p.name: sha(p) for p in sorted(SILVER.glob("*.json"))},
        "apex": {p.name: sha(p) for p in sorted(APEX.glob("*.json"))},
    },
}
(OUT / "comparison.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

with (OUT / "response.csv").open("w", newline="", encoding="utf-8") as f:
    w = csv.writer(f); w.writerow(["case", "hz", "silver_gain_db", "apex_gain_db", "delta_gain_db", "silver_phase_deg", "apex_phase_deg", "delta_phase_deg"])
    for n in ("response-36", "response-18", "response-6"):
        for t in cases[n]["tones"]:
            w.writerow([n, t["hz"], t["silver_gain_db"], t["apex_gain_db"], t["delta_gain_db"], t["silver_phase_deg"], t["apex_phase_deg"], t["delta_phase_deg"]])

with (OUT / "harmonics.csv").open("w", newline="", encoding="utf-8") as f:
    w = csv.writer(f); w.writerow(["case", "channel", "input_dbfs", "silver_gain_db", "apex_gain_db", "delta_gain_db", "silver_thd_percent", "apex_thd_percent", "silver_h2_dbc", "apex_h2_dbc", "delta_h2_db", "silver_h3_dbc", "apex_h3_dbc", "delta_h3_db"])
    for n in ("harmonic-36", "harmonic-18", "harmonic-6"):
        for r in cases[n]["rows"]:
            w.writerow([n, r["channel"], r["input_dbfs"], r["silver_gain_db"], r["apex_gain_db"], r["delta_gain_db"], r["silver_thd_percent"], r["apex_thd_percent"], r["silver_h2_dbc"], r["apex_h2_dbc"], r["delta_h2_db"], r["silver_h3_dbc"], r["apex_h3_dbc"], r["delta_h3_db"]])

with (OUT / "dynamics.csv").open("w", newline="", encoding="utf-8") as f:
    w = csv.writer(f); w.writerow(["case", "item", "input_dbfs_or_fraction", "silver_gain_or_ms", "apex_gain_or_ms", "delta"])
    for p in cases["level-ladder"]["plateaus"]:
        w.writerow(["level-ladder", p["id"], p["input_dbfs"], p["silver_gain_db"], p["apex_gain_db"], p["delta_gain_db"]])
    for n in ("recovery-1s", "recovery-10s"):
        for tr in cases[n]["transitions"]:
            w.writerow([n, tr["id"] + "-delta-gain", "", tr["silver_delta_gain_db"], tr["apex_delta_gain_db"], tr["delta_of_delta_db"]])
            for c in tr["crossings"]:
                w.writerow([n, tr["id"] + "-crossing-" + str(c["fraction"]), c["fraction"], c["silver_elapsed_ms"], c["apex_elapsed_ms"], c["delta_ms"]])

# Minimal SVG chart helpers.
def esc(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

def svg_line_chart(path, title, series, x_is_log=False, x_label="", y_label="", width=960, height=560):
    left, right, top, bottom = 90, 30, 70, 70
    pw, ph = width - left - right, height - top - bottom
    xs = [x for s in series for x, y in s["points"]]
    ys = [y for s in series for x, y in s["points"]]
    if not xs:
        return
    xmin, xmax = min(xs), max(xs)
    ymin, ymax = min(ys), max(ys)
    if x_is_log:
        xmin, xmax = math.log10(max(xmin, 1e-9)), math.log10(max(xmax, 1e-9))
    pad = (ymax - ymin) * 0.08 or 1.0
    ymin -= pad; ymax += pad
    def sx(v):
        v = math.log10(max(v, 1e-9)) if x_is_log else v
        return left + (v - xmin) / (xmax - xmin) * pw
    def sy(v):
        return top + (ymax - v) / (ymax - ymin) * ph
    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
             '<rect width="100%" height="100%" fill="#ffffff"/>',
             f'<text x="{width/2}" y="32" text-anchor="middle" font-family="Segoe UI, Arial" font-size="20" font-weight="600">{esc(title)}</text>']
    for i in range(6):
        y = ymin + (ymax - ymin) * i / 5
        yy = sy(y)
        parts.append(f'<line x1="{left}" y1="{yy:.1f}" x2="{left+pw}" y2="{yy:.1f}" stroke="#e6e6e6"/>')
        parts.append(f'<text x="{left-10}" y="{yy+4:.1f}" text-anchor="end" font-family="Consolas" font-size="12">{y:.2f}</text>')
    ticks = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] if x_is_log else None
    if ticks:
        for t in ticks:
            if xmin <= math.log10(t) <= xmax:
                xx = sx(t)
                parts.append(f'<line x1="{xx:.1f}" y1="{top}" x2="{xx:.1f}" y2="{top+ph}" stroke="#f0f0f0"/>')
                parts.append(f'<text x="{xx:.1f}" y="{top+ph+20}" text-anchor="middle" font-family="Consolas" font-size="11">{t}</text>')
    parts.append(f'<rect x="{left}" y="{top}" width="{pw}" height="{ph}" fill="none" stroke="#333"/>')
    parts.append(f'<text x="{left+pw/2}" y="{height-12}" text-anchor="middle" font-family="Segoe UI" font-size="13">{esc(x_label)}</text>')
    parts.append(f'<text x="18" y="{top+ph/2}" text-anchor="middle" transform="rotate(-90 18 {top+ph/2})" font-family="Segoe UI" font-size="13">{esc(y_label)}</text>')
    colors = ["#1f77b4", "#d62728", "#2ca02c", "#9467bd", "#8c564b", "#e377c2", "#7f7f7f", "#bcbd22"]
    for i, s in enumerate(series):
        pts = " ".join(f"{sx(x):.1f},{sy(y):.1f}" for x, y in s["points"])
        parts.append(f'<polyline points="{pts}" fill="none" stroke="{s.get("color", colors[i%len(colors)])}" stroke-width="{s.get("width", 2)}" stroke-dasharray="{s.get("dash","")}"/>')
    lx, ly = left + 14, top + 18
    for i, s in enumerate(series):
        parts.append(f'<line x1="{lx}" y1="{ly+i*20}" x2="{lx+26}" y2="{ly+i*20}" stroke="{s.get("color", colors[i%len(colors)])}" stroke-width="{s.get("width", 2)}" stroke-dasharray="{s.get("dash","")}"/>')
        parts.append(f'<text x="{lx+34}" y="{ly+i*20+4}" font-family="Segoe UI" font-size="12">{esc(s["label"])}</text>')
    parts.append("</svg>")
    path.write_text("\n".join(parts), encoding="utf-8")

colors = {"-36": "#1f77b4", "-18": "#2ca02c", "-6": "#d62728"}
series_gain, series_phase = [], []
for n, lvl in (("response-36", "-36"), ("response-18", "-18"), ("response-6", "-6")):
    for who, col, dash in (("silver", colors[lvl], ""), ("apex", colors[lvl], "5,4")):
        key = f"{who}_gain_db"
        pts = sorted((t["hz"], t[key]) for t in cases[n]["tones"] if t.get(key) is not None)
        series_gain.append({"label": f"{who} {lvl} dBFS", "points": pts, "color": col, "dash": dash})
        keyp = f"{who}_phase_deg"
        pts = sorted((t["hz"], t[keyp]) for t in cases[n]["tones"] if t.get(keyp) is not None)
        series_phase.append({"label": f"{who} {lvl} dBFS", "points": pts, "color": col, "dash": dash})
svg_line_chart(OUT / "frequency-response-gain.svg", "Silver vs APEX Opto - frequency response gain (48 kHz)", series_gain, True, "Frequency (Hz)", "Gain (dB)")
svg_line_chart(OUT / "frequency-response-phase.svg", "Silver vs APEX Opto - response phase (48 kHz)", series_phase, True, "Frequency (Hz)", "Phase (deg)")

drive = {n: cases[n]["rows"][0]["input_dbfs"] for n in ("harmonic-36", "harmonic-18", "harmonic-6")}
series_thd, series_h2, series_h3 = [], [], []
for who, dash in (("silver", ""), ("apex", "5,4")):
    pts = [(drive[n], cases[n]["rows"][0][f"{who}_thd_percent"]) for n in ("harmonic-36", "harmonic-18", "harmonic-6")]
    series_thd.append({"label": who, "points": pts, "dash": dash, "color": "#1f77b4" if who == "silver" else "#d62728"})
    pts = [(drive[n], cases[n]["rows"][0][f"{who}_h2_dbc"]) for n in ("harmonic-36", "harmonic-18", "harmonic-6") if cases[n]["rows"][0][f"{who}_h2_dbc"] is not None]
    series_h2.append({"label": who + " H2", "points": pts, "dash": dash, "color": "#2ca02c" if who == "silver" else "#9467bd"})
    pts = [(drive[n], cases[n]["rows"][0][f"{who}_h3_dbc"]) for n in ("harmonic-36", "harmonic-18", "harmonic-6") if cases[n]["rows"][0][f"{who}_h3_dbc"] is not None]
    series_h3.append({"label": who + " H3", "points": pts, "dash": dash, "color": "#8c564b" if who == "silver" else "#e377c2"})
svg_line_chart(OUT / "harmonic-thd.svg", "Silver vs APEX Opto - THD at 1 kHz", series_thd, False, "Input level (dBFS RMS)", "THD (%)")
svg_line_chart(OUT / "harmonic-components.svg", "Silver vs APEX Opto - H2/H3 (dBc)", series_h2 + series_h3, False, "Input level (dBFS RMS)", "dBc")

series_transfer = []
for who, col, dash in (("silver", "#1f77b4", ""), ("apex", "#d62728", "5,4")):
    pts = [(p["input_dbfs"], p[f"{who}_output_dbfs"]) for p in cases["level-ladder"]["plateaus"]]
    series_transfer.append({"label": who, "points": pts, "color": col, "dash": dash})
svg_line_chart(OUT / "level-ladder-transfer.svg", "Silver vs APEX Opto - level ladder transfer (48 kHz)", series_transfer, False, "Input (dBFS RMS)", "Output (dBFS RMS)")

# Recovery envelope from trace (downsample every 200 windows).
series_rec = []
for who, col, dash in (("silver", "#1f77b4", ""), ("apex", "#d62728", "5,4")):
    d = load((SILVER if who == "silver" else APEX) / "recovery-1s.json")
    tr = [t for t in d["metrics"][0]["trace"] if t["start_frame"] <= 240000]
    pts = [(t["center_frame"] / 48000.0, t["gain_db"]) for t in tr[::200]]
    series_rec.append({"label": who, "points": pts, "color": col, "dash": dash})
svg_line_chart(OUT / "recovery-attack.svg", "Silver vs APEX Opto - attack/release gain trace (first 5 s)", series_rec, False, "Time (s)", "Gain (dB)")

print(json.dumps(summary["counts_within_tolerance"], indent=2))
print(json.dumps(summary["metrics"], indent=2)[:2000])
print("outputs", OUT)
