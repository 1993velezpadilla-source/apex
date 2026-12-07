import fs from "node:fs";
import path from "node:path";

function readWav(file) {
  const b = fs.readFileSync(file);
  if (b.toString("ascii", 0, 4) !== "RIFF" || b.toString("ascii", 8, 12) !== "WAVE") throw new Error("not RIFF/WAVE");
  let off = 12, fmt = null, dataOff = -1, dataLen = 0;
  while (off + 8 <= b.length) {
    const id = b.toString("ascii", off, off + 4);
    const len = b.readUInt32LE(off + 4);
    if (id === "fmt ") {
      fmt = {
        format: b.readUInt16LE(off + 8),
        channels: b.readUInt16LE(off + 10),
        rate: b.readUInt32LE(off + 12),
        bits: b.readUInt16LE(off + 22),
      };
    } else if (id === "data") {
      dataOff = off + 8; dataLen = len; break;
    }
    off += 8 + len + (len % 2);
  }
  if (!fmt || dataOff < 0) throw new Error("missing fmt/data");
  const bytesPer = fmt.bits / 8;
  const frameBytes = bytesPer * fmt.channels;
  const frames = Math.floor(Math.min(dataLen, b.length - dataOff) / frameBytes);
  const ch0 = new Float64Array(frames);
  for (let i = 0; i < frames; i++) {
    const p = dataOff + i * frameBytes;
    if (fmt.bits === 24) {
      let v = b[p] | (b[p + 1] << 8) | (b[p + 2] << 16);
      if (v & 0x800000) v -= 0x1000000;
      ch0[i] = v / 0x800000;
    } else if (fmt.bits === 16) {
      ch0[i] = b.readInt16LE(p) / 0x8000;
    } else if (fmt.bits === 32 && fmt.format === 3) {
      ch0[i] = b.readFloatLE(p);
    } else {
      throw new Error("unsupported wav " + JSON.stringify(fmt));
    }
  }
  return { ...fmt, frames, ch0 };
}

function argmaxAbs(x, start = 0, end = x.length) {
  let bi = -1, bv = 0;
  for (let i = start; i < end; i++) { const a = Math.abs(x[i]); if (a > bv) { bv = a; bi = i; } }
  return { index: bi, value: bv };
}

function corrAt(dry, wet, dryStart, lag, win) {
  let num = 0, dd = 0, ww = 0;
  for (let i = 0; i < win; i++) {
    const d = dry[dryStart + i] ?? 0;
    const w = wet[dryStart + i + lag] ?? 0;
    num += d * w; dd += d * d; ww += w * w;
  }
  return dd > 0 && ww > 0 ? num / Math.sqrt(dd * ww) : 0;
}

function latency(dryPath, wetPath) {
  const dry = readWav(dryPath), wet = readWav(wetPath);
  if (dry.rate !== wet.rate) throw new Error("rate mismatch");
  const dryPeak = argmaxAbs(dry.ch0, 0, Math.min(dry.frames, Math.round(dry.rate)));
  const wetPeak = argmaxAbs(wet.ch0, 0, Math.min(wet.frames, Math.round(wet.rate)));
  const win = 256, searchBack = 2048, searchFwd = 8192;
  let best = { lag: 0, corr: -2 };
  for (let lag = -searchBack; lag <= searchFwd; lag++) {
    const c = corrAt(dry.ch0, wet.ch0, dryPeak.index - win / 2, lag, win);
    if (c > best.corr) best = { lag, corr: c };
  }
  return {
    sampleRate: dry.rate,
    dry_peak_index: dryPeak.index,
    dry_peak_value: dryPeak.value,
    wet_peak_index: wetPeak.index,
    wet_peak_value: wetPeak.value,
    peak_delta_samples: wetPeak.index - dryPeak.index,
    xcorr_best_lag_samples: best.lag,
    xcorr_best_corr: best.corr,
    estimated_latency_ms: (best.lag / dry.rate) * 1000,
  };
}

function parsePairs(text) {
  const out = {};
  for (const m of text.matchAll(/([A-Za-z0-9_]+)=([^\s]+)/g)) out[m[1]] = m[2];
  return out;
}

function collect(dir) {
  const rows = [];
  const walk = (d) => {
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const p = path.join(d, e.name);
      if (e.isDirectory()) walk(p);
      else if (/^summary_.*\.txt$/.test(e.name)) {
        const pairs = parsePairs(fs.readFileSync(p, "utf8"));
        const rec = { run: path.relative(dir, path.dirname(p)), summary: p };
        for (const k of ["sampleRate","blockSize","seconds","signal","freq","amp","tone","render_ms","dry_rms","dry_peak","wet_rms","wet_peak","rms_ratio_wet_over_dry","correlation_dry_wet","thd","thd_dB"]) {
          if (pairs[k] !== undefined) rec[k] = Number(pairs[k]);
        }
        rows.push(rec);
      }
    }
  };
  walk(dir);
  rows.sort((a, b) => a.run.localeCompare(b.run));
  return rows;
}

const [, , cmd, a, b] = process.argv;
if (cmd === "latency") {
  const r = latency(a, b);
  console.log(JSON.stringify(r, null, 2));
  fs.writeFileSync(path.join(path.dirname(b), "latency.json"), JSON.stringify(r, null, 2));
} else if (cmd === "collect") {
  const rows = collect(a);
  fs.writeFileSync(b, JSON.stringify(rows, null, 2));
  console.log(`wrote ${rows.length} rows to ${b}`);
} else {
  console.error("usage: node analyze.mjs latency <dry.wav> <wet.wav> | collect <evidenceDir> <out.json>");
  process.exit(2);
}
