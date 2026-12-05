#!/usr/bin/env node
import fs from "node:fs";
import path from "node:path";

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const root = path.resolve(opt("--root", "C:/APEX_WORK/evidence/stage117/harmonics"));
const outPath = path.resolve(opt("--out", "C:/APEX_WORK/evidence/stage117/harmonics.json"));

const dirs = fs.readdirSync(root, { withFileTypes: true }).filter((e) => e.isDirectory()).map((e) => path.join(root, e.name));
const rows = [];
for (const dir of dirs) {
  const files = fs.readdirSync(dir).filter((f) => /^summary_.*\.txt$/.test(f));
  if (files.length !== 1) continue;
  const text = fs.readFileSync(path.join(dir, files[0]), "utf8");
  const kv = {};
  for (const line of text.split(/\r?\n/)) {
    const m = /^([^=]+)=(.*)$/.exec(line);
    if (m) kv[m[1].trim()] = m[2].trim();
  }
  const harmonics = {};
  for (const m of text.matchAll(/\bh(10|[1-9])=([0-9.eE+\-]+)/g)) {
    const v = Number(m[2]);
    if (Number.isFinite(v)) harmonics[`h${m[1]}`] = v;
  }
  const thdMatch = /\bthd_dB=([0-9.eE+\-]+)/.exec(text);
  const h1 = harmonics.h1;
  const ratios = {};
  for (let h = 2; h <= 10; ++h) {
    if (h1 > 0 && harmonics[`h${h}`] > 0)
      ratios[`h${h}_db`] = 20 * Math.log10(harmonics[`h${h}`] / h1);
  }
  const tag = path.basename(dir);
  const m = /^pr(\d+)_(\d+)k_m(\d+)_(comp|limit)$/.exec(tag);
  rows.push({
    tag,
    peak_reduction: m ? Number(m[1]) / 100 : null,
    frequency_hz: m ? Number(m[2]) : Number(kv.freq),
    input_dbfs: m ? -Number(m[3]) : null,
    mode: m ? m[4] : null,
    applied_gain_db: Number.isFinite(Number(kv.rms_ratio_wet_over_dry))
      ? 20 * Math.log10(Number(kv.rms_ratio_wet_over_dry))
      : null,
    thd_db: thdMatch ? Number(thdMatch[1]) : null,
    harmonics,
    harmonic_ratios_db: ratios,
    summary: path.relative(root, path.join(dir, files[0])).replaceAll("\\", "/"),
  });
}
rows.sort((a, b) => (a.tag < b.tag ? -1 : a.tag > b.tag ? 1 : 0));
const byMode = {};
for (const row of rows) {
  const k = `${row.mode}_${row.peak_reduction}`;
  byMode[k] ??= [];
  byMode[k].push({
    input_dbfs: row.input_dbfs,
    frequency_hz: row.frequency_hz,
    thd_db: Number(row.thd_db?.toFixed?.(2) ?? row.thd_db),
    h2_db: Number(row.harmonic_ratios_db.h2_db?.toFixed?.(2)),
    h3_db: Number(row.harmonic_ratios_db.h3_db?.toFixed?.(2)),
    h4_db: Number(row.harmonic_ratios_db.h4_db?.toFixed?.(2)),
    h5_db: Number(row.harmonic_ratios_db.h5_db?.toFixed?.(2)),
  });
}
const report = {
  schema: "apex.silver.harmonics/1",
  generated_utc: new Date().toISOString(),
  root,
  row_count: rows.length,
  rows,
  by_mode: byMode,
  note: "Individual harmonics are extracted from the Silver host summary h1..h10 values; ratios are dB relative to h1.",
};
fs.writeFileSync(outPath, JSON.stringify(report, null, 2) + "\n");
console.log(JSON.stringify({ out: outPath, rows: rows.length }, null, 2));
