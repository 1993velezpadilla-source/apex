#!/usr/bin/env node
import fs from "node:fs";
import path from "node:path";

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};

const targetDir = opt("--target", "C:/APEX_WORK/apex/research/la2a-silver/evidence/stage116");
const corePath = opt("--core", "C:/APEX_WORK/evidence/stage116/opto_core_calibrated.json");
const outPath = opt("--out", "C:/APEX_WORK/evidence/stage116/opto_core_comparison.json");

const targetSweep = JSON.parse(fs.readFileSync(path.join(targetDir, "sweep.json"), "utf8"));
const targetAr = JSON.parse(fs.readFileSync(path.join(targetDir, "ar.json"), "utf8"));
const core = JSON.parse(fs.readFileSync(corePath, "utf8"));

const key = (pr, limit, input) => `${Math.round(pr * 100)}|${limit ? 1 : 0}|${Math.abs(input).toFixed(0)}`;
const targetByKey = new Map();
for (const row of targetSweep) {
  const m = /^pr(\d+)_inm(\d+)_(comp|limit)$/.exec(row.run);
  if (!m) continue;
  const pr = Number(m[1]) / 100;
  const input = -Number(m[2]);
  const limit = m[3] === "limit";
  targetByKey.set(key(pr, limit, input), {
    pr, limit, input_dbfs: input,
    applied_gain_db: 20 * Math.log10(row.rms_ratio_wet_over_dry),
    thd_db: row.thd_dB,
  });
}

const staticRows = [];
for (const row of core.static) {
  const target = targetByKey.get(key(row.pr, row.limit, row.input_dbfs));
  if (!target) continue;
  staticRows.push({
    pr: row.pr,
    limit: row.limit,
    input_dbfs: row.input_dbfs,
    target_gain_db: Number(target.applied_gain_db.toFixed(3)),
    core_gain_db: Number(row.applied_gain_db.toFixed(3)),
    error_db: Number((row.applied_gain_db - target.applied_gain_db).toFixed(3)),
  });
}

const abs = staticRows.map((r) => Math.abs(r.error_db));
const summary = {
  rows: staticRows.length,
  mean_abs_error_db: Number((abs.reduce((a, b) => a + b, 0) / Math.max(1, abs.length)).toFixed(3)),
  max_abs_error_db: Number(Math.max(...abs).toFixed(3)),
  max_abs_error: staticRows[abs.indexOf(Math.max(...abs))] ?? null,
  by_pr: [...new Set(staticRows.map((r) => r.pr))].map((pr) => {
    const e = staticRows.filter((r) => r.pr === pr).map((r) => Math.abs(r.error_db));
    return { pr, mean_abs_error_db: Number((e.reduce((a, b) => a + b, 0) / e.length).toFixed(3)), max_abs_error_db: Number(Math.max(...e).toFixed(3)) };
  }),
};

const targetArByKey = new Map();
for (const row of targetAr) {
  const m = /^ar_pr(\d+)_(comp|limit)$/.exec(row.run);
  if (!m) continue;
  targetArByKey.set(`${Number(m[1]) / 100}|${m[2] === "limit" ? 1 : 0}`, row);
}
const envelope = [];
for (const row of core.envelope) {
  const t = targetArByKey.get(`${row.pr}|${row.limit ? 1 : 0}`);
  if (!t) continue;
  envelope.push({
    pr: row.pr,
    limit: row.limit,
    target: { a63: t.attack.t63_ms, a90: t.attack.t90_ms, t50: t.release.t50_ms, t63: t.release.t63_ms, t90: t.release.t90_ms },
    core: { a63: row.a63_ms, a90: row.a90_ms, t50: row.t50_ms, t63: row.t63_ms, t90: row.t90_ms },
  });
}

const report = {
  schema: "apex.opto.core-comparison/1",
  generated_utc: new Date().toISOString(),
  target: path.join(targetDir, "sweep.json"),
  core: corePath,
  latency: {
    target_samples: { "44100": 87, "48000": 87, "96000": 119 },
    core_samples: {
      "44100": core.latency_samples_44100,
      "48000": core.latency_samples_48000,
      "96000": core.latency_samples_96000,
    },
  },
  cpu_ns_per_sample: core.cpu_ns_per_sample,
  stability_finite: core.stability_finite,
  static_summary: summary,
  static_rows: staticRows,
  envelope,
};
fs.writeFileSync(outPath, JSON.stringify(report, null, 2) + "\n");
console.log(JSON.stringify({ out: outPath, summary, envelope_rows: envelope.length }, null, 2));

