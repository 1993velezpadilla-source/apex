#!/usr/bin/env node
// Offline level-matched ABX/preference laboratory. It does not generate or
// invent listening results; it only prepares randomized, identity-hidden trials.
import fs from "node:fs";
import path from "node:path";
import crypto from "node:crypto";

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const aPath = opt("--a", "");
const bPath = opt("--b", "");
const outDir = opt("--out", "");
const trials = Math.max(1, Number(opt("--trials", "10")));
const aLatency = Math.max(0, Number(opt("--a-latency", "0")));
const bLatency = Math.max(0, Number(opt("--b-latency", "0")));
const channel = Math.max(0, Number(opt("--channel", "0")));
const targetRmsDb = Number(opt("--target-rms-dbfs", "-23"));
if (!aPath || !bPath || !outDir) {
  console.error("usage: abx-lab.mjs --a <reference.wav> --b <candidate.wav> --out <dir> [--trials 10] [--a-latency 87] [--b-latency 87] [--target-rms-dbfs -23]");
  process.exit(2);
}

function readWav (p) {
  const b = fs.readFileSync(p);
  let o = 12, fmt = 1, ch = 0, sr = 0, bits = 0, off = 0, size = 0;
  while (o + 8 <= b.length) {
    const id = b.toString("ascii", o, o + 4);
    const sz = b.readUInt32LE(o + 4);
    if (id === "fmt ") {
      fmt = b.readUInt16LE(o + 8);
      ch = b.readUInt16LE(o + 10);
      sr = b.readUInt32LE(o + 12);
      bits = b.readUInt16LE(o + 22);
    }
    if (id === "data") { off = o + 8; size = sz; }
    o += 8 + sz + (sz & 1);
  }
  if (!ch || !sr || !bits || !size) throw new Error(`invalid WAV: ${p}`);
  const bytes = bits / 8;
  const n = Math.floor(size / (bytes * ch));
  const channels = [];
  for (let c = 0; c < ch; ++c) channels.push(new Float64Array(n));
  let integerFullScale = 0;
  for (let i = 0; i < n; ++i) {
    for (let c = 0; c < ch; ++c) {
      const q = off + (i * ch + c) * bytes;
      let v = 0;
      if (fmt === 3 && bits === 32) v = b.readFloatLE(q);
      else if (fmt === 3 && bits === 64) v = b.readDoubleLE(q);
      else if (bits === 16) v = b.readInt16LE(q) / 32768;
      else if (bits === 24) {
        v = b[q] | (b[q + 1] << 8) | (b[q + 2] << 16);
        if (v & 0x800000) v |= ~0xffffff;
        v = v / 8388608;
      } else if (bits === 32) v = b.readInt32LE(q) / 2147483648;
      if (fmt !== 3 && Math.abs(v) >= 0.99999) ++integerFullScale;
      channels[c][i] = v;
    }
  }
  const ci = Math.min(channel, ch - 1);
  return { data: channels[ci], channels, ch, sr, bits, fmt, integerFullScale };
}

function writeFloatWav (p, data, sr) {
  const n = data.length;
  const out = Buffer.alloc(44 + n * 8);
  out.write("RIFF", 0);
  out.writeUInt32LE(36 + n * 8, 4);
  out.write("WAVE", 8);
  out.write("fmt ", 12);
  out.writeUInt32LE(16, 16);
  out.writeUInt16LE(3, 20);
  out.writeUInt16LE(2, 22);
  out.writeUInt32LE(sr, 24);
  out.writeUInt32LE(sr * 8, 28);
  out.writeUInt16LE(8, 32);
  out.writeUInt16LE(32, 34);
  out.write("data", 36);
  out.writeUInt32LE(n * 8, 40);
  for (let i = 0; i < n; ++i) {
    out.writeFloatLE(data[i], 44 + i * 8);
    out.writeFloatLE(data[i], 48 + i * 8);
  }
  fs.writeFileSync(p, out);
}

function delay (data, samples) {
  if (samples <= 0) return data;
  const out = new Float64Array(data.length);
  for (let i = samples; i < data.length; ++i) out[i] = data[i - samples];
  return out;
}

function rms (data, start, end) {
  let s = 0;
  for (let i = start; i < end; ++i) s += data[i] * data[i];
  return Math.sqrt(s / Math.max(1, end - start));
}

function activeWindow (data) {
  const block = Math.max(1, Math.round(data.length / 100));
  const levels = [];
  for (let i = 0; i + block <= data.length; i += block)
    levels.push(rms(data, i, i + block));
  const peak = Math.max(...levels, 1e-12);
  const threshold = peak * 0.05;
  let first = 0, last = data.length;
  for (let i = 0; i < levels.length; ++i)
    if (levels[i] >= threshold) { first = i * block; break; }
  for (let i = levels.length - 1; i >= 0; --i)
    if (levels[i] >= threshold) { last = Math.min(data.length, (i + 1) * block); break; }
  return { start: first, end: Math.max(first + 1, last) };
}

function sha256 (p) {
  return crypto.createHash("sha256").update(fs.readFileSync(p)).digest("hex");
}

const a = readWav(aPath);
const b = readWav(bPath);
if (a.sr !== b.sr) throw new Error(`sample-rate mismatch: ${a.sr} vs ${b.sr}`);

const delayB = Math.max(0, aLatency - bLatency);
let alignedA = a.data;
let alignedB = delay(b.data, delayB);
const extra = Math.max(alignedA.length, alignedB.length);
if (alignedA.length !== extra) {
  const p = new Float64Array(extra); p.set(alignedA); alignedA = p;
}
if (alignedB.length !== extra) {
  const p = new Float64Array(extra); p.set(alignedB); alignedB = p;
}

const aw = activeWindow(alignedA);
const bWindow = activeWindow(alignedB);
const referenceRms = rms(alignedA, aw.start, aw.end);
const candidateRms = rms(alignedB, bWindow.start, bWindow.end);
const targetRms = Math.pow(10, targetRmsDb / 20);
const scaleB = targetRms / Math.max(candidateRms, 1e-12);
const scaleA = targetRms / Math.max(referenceRms, 1e-12);
const aOut = new Float64Array(extra);
const bOut = new Float64Array(extra);
for (let i = 0; i < extra; ++i) {
  aOut[i] = alignedA[i] * scaleA;
  bOut[i] = alignedB[i] * scaleB;
}

fs.mkdirSync(outDir, { recursive: true });
const trialsDir = path.join(outDir, "trials");
fs.mkdirSync(trialsDir, { recursive: true });
const key = {
  schema: "apex.abx-key/1",
  created_utc: new Date().toISOString(),
  source: {
    a: { path: path.resolve(aPath), sha256: sha256(aPath), latency_samples: aLatency },
    b: { path: path.resolve(bPath), sha256: sha256(bPath), latency_samples: bLatency }
  },
  alignment: { delay_b_samples: delayB },
  loudness: {
    method: "active-region RMS",
    target_rms_dbfs: targetRmsDb,
    a_gain_db: 20 * Math.log10(scaleA),
    b_gain_db: 20 * Math.log10(scaleB)
  },
  trials: []
};

for (let t = 1; t <= trials; ++t) {
  const dir = path.join(trialsDir, `trial_${String(t).padStart(3, "0")}`);
  fs.mkdirSync(dir, { recursive: true });
  const xIsA = crypto.randomInt(0, 2) === 0;
  writeFloatWav(path.join(dir, "A.wav"), aOut, a.sr);
  writeFloatWav(path.join(dir, "B.wav"), bOut, a.sr);
  writeFloatWav(path.join(dir, "X.wav"), xIsA ? aOut : bOut, a.sr);
  key.trials.push({ trial: t, x_is: xIsA ? "A" : "B", expected_answer: xIsA ? "A" : "B" });
}

const manifest = {
  schema: "apex.abx-manifest/1",
  instructions: "Compare A and B, then identify X as A or B. Keep identities hidden until all trials are complete.",
  sample_rate: a.sr,
  samples: extra,
  trials,
  loudness_method: "active-region RMS",
  target_rms_dbfs: targetRmsDb,
  files: {
    a_duration_seconds: extra / a.sr,
    x_randomized_per_trial: true
  }
};
fs.writeFileSync(path.join(outDir, "manifest.json"), JSON.stringify(manifest, null, 2) + "\n");
fs.writeFileSync(path.join(outDir, "answer_key.local.json"), JSON.stringify(key, null, 2) + "\n");
console.log(JSON.stringify({
  status: "PREPARED",
  trials,
  sample_rate: a.sr,
  samples: extra,
  target_rms_dbfs: targetRmsDb,
  a_gain_db: Number((20 * Math.log10(scaleA)).toFixed(3)),
  b_gain_db: Number((20 * Math.log10(scaleB)).toFixed(3)),
  delay_b_samples: delayB,
  note: "No listening result is generated. Keep answer_key.local.json local."
}, null, 2));
