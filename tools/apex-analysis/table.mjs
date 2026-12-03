import fs from "node:fs";
import path from "node:path";

const rows = JSON.parse(fs.readFileSync(process.argv[2], "utf8"));
const num = (v) => (v === null || v === undefined || Number.isNaN(v) ? NaN : Number(v));
const db = (x) => (x > 0 ? 20 * Math.log10(x) : NaN);

const enriched = rows.map((r) => ({
  ...r,
  input_peak_dBFS: db(num(r.amp)),
  input_rms_dBFS: db(num(r.amp)) - 3.0103,
  output_rms_dBFS: db(num(r.wet_rms)),
  applied_gain_dB: db(num(r.rms_ratio_wet_over_dry)),
  thd_dB: num(r.thd_dB),
}));

const fmt = (x, d = 2) => (Number.isFinite(x) ? x.toFixed(d) : "n/a");
const lines = [];
lines.push("| PR | In peak dBFS | Mode | Out RMS dBFS | Applied gain dB | THD dB |");
lines.push("|---:|---:|:---|---:|---:|---:|");
for (const r of enriched.sort((a, b) => a.input_peak_dBFS - b.input_peak_dBFS || a.run.localeCompare(b.run))) {
  const pr = r.run.match(/^pr(\d+)/)?.[1] ?? "";
  const mode = r.run.endsWith("_limit") ? "Limit" : "Comp";
  lines.push(`| ${Number(pr) / 100} | ${fmt(r.input_peak_dBFS)} | ${mode} | ${fmt(r.output_rms_dBFS)} | ${fmt(r.applied_gain_dB)} | ${fmt(r.thd_dB)} |`);
}
const md = lines.join("\n") + "\n";
const out = path.join(path.dirname(process.argv[2]), "sweep_table.md");
fs.writeFileSync(out, md);
console.log(md);

const comp = enriched.filter((r) => !r.run.endsWith("_limit"));
const summary = { rules: [] };
for (const pr of [0, 0.25, 0.5, 0.75, 1]) {
  const g = comp.filter((r) => r.run.startsWith(`pr${String(Math.round(pr * 100)).padStart(3, "0")}_`));
  if (!g.length) continue;
  const low = g.reduce((a, b) => (a.input_peak_dBFS < b.input_peak_dBFS ? a : b));
  const high = g.reduce((a, b) => (a.input_peak_dBFS > b.input_peak_dBFS ? a : b));
  summary.rules.push({
    peak_reduction: pr,
    low_input_dBFS: Number(fmt(low.input_peak_dBFS)),
    low_applied_gain_dB: Number(fmt(low.applied_gain_dB)),
    high_input_dBFS: Number(fmt(high.input_peak_dBFS)),
    high_applied_gain_dB: Number(fmt(high.applied_gain_dB)),
    gain_reduction_change_dB: Number(fmt(high.applied_gain_dB - low.applied_gain_dB)),
  });
}
const js = path.join(path.dirname(process.argv[2]), "sweep_derived.json");
fs.writeFileSync(js, JSON.stringify(summary, null, 2));
console.log(JSON.stringify(summary, null, 2));
