#!/usr/bin/env node
import fs from "node:fs";
import path from "node:path";

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const dryPath = opt("--dry", "");
const wetPath = opt("--wet", "");
const freq = Number(opt("--freq", "1000"));
const outPath = opt("--out", "");
const channel = Number(opt("--channel", "0"));
const latency = Number(opt("--latency", "0"));
const windowStartSeconds = Number(opt("--window-start", "0.5"));
const requestedWindowSeconds = Number(opt("--window-seconds", "0"));

function readWav (p) {
  const b = fs.readFileSync(p);
  let o = 12, ch = 0, sr = 0, bits = 0, fmt = 1, off = 0, data = 0;
  while (o + 8 <= b.length) {
    const id = b.toString("ascii", o, o + 4);
    const sz = b.readUInt32LE(o + 4);
    if (id === "fmt ") {
      fmt = b.readUInt16LE(o + 8);
      ch = b.readUInt16LE(o + 10);
      sr = b.readUInt32LE(o + 12);
      bits = b.readUInt16LE(o + 22);
    }
    if (id === "data") { off = o + 8; data = sz; }
    o += 8 + sz + (sz & 1);
  }
  const bytes = bits / 8;
  const n = Math.floor(data / (bytes * ch));
  const all = [];
  for (let c = 0; c < ch; ++c) all.push(new Float64Array(n));
  let clipped = 0;
  for (let i = 0; i < n; ++i) {
    for (let c = 0; c < ch; ++c) {
      const p = off + (i * ch + c) * bytes;
      let v = 0;
      if (fmt === 3 && bits === 32) {
        v = b.readFloatLE(p);
      } else if (fmt === 3 && bits === 64) {
        v = b.readDoubleLE(p);
      } else if (bits === 24) {
        v = (b[p] | (b[p + 1] << 8) | (b[p + 2] << 16));
        if (v & 0x800000) v |= ~0xffffff;
        v = v / 8388608;
      } else if (bits === 16) {
        v = b.readInt16LE(p) / 32768;
      } else if (bits === 32) {
        v = b.readInt32LE(p) / 2147483648;
      }
      if (fmt !== 3 && Math.abs(v) >= 0.99999) ++clipped;
      all[c][i] = v;
    }
  }
  const ci = Math.max(0, Math.min(ch - 1, channel));
  return { a: all[ci], channels: all, ch, sr, bits, fmt, clipped };
}
function stats (a) {
  let peak = 0, sum = 0, dc = 0;
  for (const v of a) { const x = Math.abs(v); if (x > peak) peak = x; sum += v * v; dc += v; }
  return { peak, peak_dbfs: 20 * Math.log10(Math.max(peak, 1e-30)),
           rms_dbfs: 10 * Math.log10(Math.max(sum / Math.max(1, a.length), 1e-30)),
           dc_offset: dc / Math.max(1, a.length) };
}

const dry = readWav(dryPath);
const wet = readWav(wetPath);
const sr = wet.sr;
if (!Number.isFinite(windowStartSeconds) || windowStartSeconds < 0
    || !Number.isFinite(requestedWindowSeconds) || requestedWindowSeconds < 0)
  throw new Error("invalid analysis window");
const start = Math.floor(sr * windowStartSeconds);
const shift = Math.max(0, Math.round(latency));
const available = Math.min(dry.a.length, wet.a.length - shift) - start;
const n = requestedWindowSeconds > 0
  ? Math.min(Math.floor(sr * requestedWindowSeconds), available)
  : available;
if (n < sr * 0.5) throw new Error("short signal");

const win = (i) => 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (n - 1));
const proj = (sig, h, off = 0) => {
  let re = 0, im = 0;
  for (let i = 0; i < n; ++i) {
    const w = win(i);
    const v = sig[start + i + off] * w;
    re += v * Math.cos((2 * Math.PI * h * freq * i) / sr);
    im += v * Math.sin((2 * Math.PI * h * freq * i) / sr);
  }
  return { amp: 2 * Math.hypot(re, im) / n, phase: Math.atan2(im, re) };
};

const rows = [];
const d1 = proj(dry.a, 1);
const w1 = proj(wet.a, 1, shift);
for (let h = 1; h <= 15; ++h) {
  if (h * freq >= sr / 2) break;
  const d = proj(dry.a, h);
  const w = proj(wet.a, h, shift);
  const referenceAmp = h === 1 ? d1.amp : w1.amp;
  rows.push({
    h,
    dry_amp: d.amp,
    wet_amp: w.amp,
    amp_db: 20 * Math.log10(w.amp / Math.max(1e-12, referenceAmp)),
    wet_phase: w.phase,
    rel_phase_deg: ((w.phase - h * d.phase) * 180) / Math.PI,
  });
}

const wetStats = stats(wet.a);
const dryStats = stats(dry.a);
let dc = 0;
for (let i = 0; i < n; ++i) dc += wet.a[start + i + shift];
dc /= n;

const h1 = rows[0].wet_amp;
let thd2 = 0;
for (const r of rows.slice(1)) thd2 += r.wet_amp * r.wet_amp;
const report = {
  schema: "apex.harmonic-fingerprint/1",
  freq,
  sample_rate: sr,
  window_samples: n,
  window_start_seconds: start / sr,
  window_seconds: n / sr,
  fundamental_gain_db: rows[0].amp_db,
  channels: wet.ch,
  format: wet.fmt === 3 ? "float" : "pcm",
  bits: wet.bits,
  latency_samples: shift,
  peak_dbfs: Number(wetStats.peak_dbfs.toFixed(3)),
  rms_dbfs: Number(wetStats.rms_dbfs.toFixed(3)),
  dry_peak_dbfs: Number(dryStats.peak_dbfs.toFixed(3)),
  dry_rms_dbfs: Number(dryStats.rms_dbfs.toFixed(3)),
  full_scale_integer_samples: wet.clipped,
  dc_offset: dc,
  thd_db: 10 * Math.log10(thd2 / Math.max(1e-30, h1 * h1)),
  harmonics: rows.map((r) => ({
    h: r.h,
    amp_db: Number(r.amp_db.toFixed(3)),
    rel_phase_deg: Number((((r.rel_phase_deg % 360) + 360) % 360).toFixed(2)),
  })),
};
if (outPath) fs.writeFileSync(outPath, JSON.stringify(report, null, 2) + "\n");
console.log(JSON.stringify(report, null, 2));
