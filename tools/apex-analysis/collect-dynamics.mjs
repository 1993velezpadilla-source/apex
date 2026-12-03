#!/usr/bin/env node
import fs from "node:fs";
import path from "node:path";

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const root = path.resolve(opt("--root", "C:/APEX_WORK/evidence/stage117/dynamic"));
const kind = opt("--kind", "duration");
const outPath = path.resolve(opt("--out", "C:/APEX_WORK/evidence/stage117/dynamics.json"));

const rows = [];
for (const entry of fs.readdirSync(root, { withFileTypes: true })) {
  if (!entry.isDirectory()) continue;
  const dir = path.join(root, entry.name);
  const envPath = path.join(dir, "envelope.json");
  if (!fs.existsSync(envPath)) continue;
  const env = JSON.parse(fs.readFileSync(envPath, "utf8"));
  let pr = null, mode = null, durationMs = null, inputDbfs = null;
  if (kind === "attack_level") {
    const m = /^pr(\d+)_(comp|limit)_m(\d+)$/.exec(entry.name);
    if (!m) continue;
    pr = Number(m[1]) / 100;
    mode = m[2];
    inputDbfs = -Number(m[3]);
  } else {
    const m = /^pr(\d+)_(comp|limit)_t(\d+)ms$/.exec(entry.name);
    if (!m) continue;
    pr = Number(m[1]) / 100;
    mode = m[2];
    durationMs = Number(m[3]);
  }
  rows.push({
    tag: entry.name,
    peak_reduction: pr,
    mode,
    duration_ms: durationMs,
    input_dbfs: inputDbfs,
    high_reduction_db: env.gain.pre_db - env.gain.high_steady_db,
    gain_high_db: env.gain.high_steady_db,
    attack: env.attack,
    release: env.release,
    probe_recovery_db: env.probe_recovery_dB,
  });
}
rows.sort((a, b) => a.tag.localeCompare(b.tag));
const report = {
  schema: "apex.silver.dynamics/1",
  generated_utc: new Date().toISOString(),
  kind,
  root,
  rows,
};
fs.writeFileSync(outPath, JSON.stringify(report, null, 2) + "\n");
console.log(JSON.stringify({ out: outPath, rows: rows.length }, null, 2));
