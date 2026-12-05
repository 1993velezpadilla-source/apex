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
      dataOff = off + 8;
      dataLen = len;
      break;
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

function rms(x, start, len) {
  let s = 0;
  for (let i = start; i < start + len; i++) s += x[i] * x[i];
  return Math.sqrt(s / Math.max(1, len));
}

function median(values) {
  const a = values.filter(Number.isFinite).sort((x, y) => x - y);
  if (!a.length) return NaN;
  const m = Math.floor(a.length / 2);
  return a.length % 2 ? a[m] : (a[m - 1] + a[m]) / 2;
}

function crossing(curve, t0, t1, from, to, frac, origin = t0) {
  const target = from + frac * (to - from);
  for (const p of curve) {
    if (p.t < t0 || p.t > t1) continue;
    if ((to >= from && p.gain_db >= target) || (to < from && p.gain_db <= target)) return p.t - origin;
  }
  return null;
}

function option(name, fallback) {
  const i = process.argv.indexOf(name);
  return i >= 0 ? Number(process.argv[i + 1]) : fallback;
}

function analyzeRun(runDir, opts) {
  const wavDir = path.join(runDir, "wav");
  const names = fs.readdirSync(wavDir);
  const dryName = names.find((n) => n.startsWith("dry_") && n.endsWith(".wav"));
  const wetName = names.find((n) => n.startsWith("wet_") && n.endsWith(".wav"));
  if (!dryName || !wetName) throw new Error(`missing dry/wet WAV in ${wavDir}`);
  const dry = readWav(path.join(wavDir, dryName));
  const wet = readWav(path.join(wavDir, wetName));
  if (dry.rate !== wet.rate) throw new Error("rate mismatch");

  const win = Math.max(16, Math.round(dry.rate * opts.windowMs / 1000));
  const hop = Math.max(1, Math.round(dry.rate * opts.hopMs / 1000));
  const latency = opts.latency;
  const curve = [];
  for (let start = 0; start + win + latency <= dry.frames; start += hop) {
    const d = rms(dry.ch0, start, win);
    const w = rms(wet.ch0, start + latency, win);
    if (d < 1e-9) continue;
    curve.push({
      t: (start + win / 2) / dry.rate,
      gain_db: 20 * Math.log10(Math.max(1e-12, w / d)),
      dry_rms: d,
      wet_rms: w,
    });
  }

  const between = (a, b) => curve.filter((p) => p.t >= a && p.t <= b);
  const level = (a, b) => {
    const rows = between(a, b);
    return {
      dry_rms: Number(median(rows.map((p) => p.dry_rms)).toFixed(9)),
      wet_rms: Number(median(rows.map((p) => p.wet_rms)).toFixed(9)),
    };
  };
  const pre = median(between(opts.gateOn - 0.4, opts.gateOn - 0.05).map((p) => p.gain_db));
  const high = median(between(opts.gateOff - 0.45, opts.gateOff - 0.05).map((p) => p.gain_db));
  const post = median(between(opts.seconds - 0.9, opts.seconds - 0.1).map((p) => p.gain_db));

  const attack = {
    t10_ms: crossing(curve, opts.gateOn, opts.gateOff, pre, high, 0.1),
    t50_ms: crossing(curve, opts.gateOn, opts.gateOff, pre, high, 0.5),
    t63_ms: crossing(curve, opts.gateOn, opts.gateOff, pre, high, 0.632),
    t90_ms: crossing(curve, opts.gateOn, opts.gateOff, pre, high, 0.9),
  };
  for (const k of Object.keys(attack)) if (attack[k] !== null) attack[k] = Number((attack[k] * 1000).toFixed(3));

  const release = {
    t50_ms: crossing(curve, opts.gateOff + 0.05, opts.seconds - 0.1, high, post, 0.5, opts.gateOff),
    t63_ms: crossing(curve, opts.gateOff + 0.05, opts.seconds - 0.1, high, post, 0.632, opts.gateOff),
    t90_ms: crossing(curve, opts.gateOff + 0.05, opts.seconds - 0.1, high, post, 0.9, opts.gateOff),
  };
  for (const k of Object.keys(release)) if (release[k] !== null) release[k] = Number((release[k] * 1000).toFixed(3));

  const finalStart = Math.max(0, Math.round((opts.seconds - 0.9) * wet.rate));
  const finalLen = Math.max(1, Math.round(0.8 * wet.rate));
  const baseline = rms(wet.ch0, finalStart, finalLen);
  const probeRel = {};
  for (const o of [0.05, 0.1, 0.25, 0.5, 1, 2, 5]) {
    const idx = Math.round((opts.gateOff + o) * wet.rate);
    if (idx + win > wet.frames) continue;
    const r = rms(wet.ch0, idx, win);
    probeRel[`${o}s`] = Number((20 * Math.log10(Math.max(1e-12, r / baseline))).toFixed(4));
  }

  return {
    schema: "apex.attack-release/1",
    run: path.basename(runDir),
    dry_wav: path.join(wavDir, dryName),
    wet_wav: path.join(wavDir, wetName),
    sample_rate: dry.rate,
    latency_samples: latency,
    window_ms: opts.windowMs,
    hop_ms: opts.hopMs,
    gate_on_s: opts.gateOn,
    gate_off_s: opts.gateOff,
    gain: {
      pre_db: Number(pre.toFixed(4)),
      high_steady_db: Number(high.toFixed(4)),
      final_probe_db: Number(post.toFixed(4)),
      attack_delta_db: Number((high - pre).toFixed(4)),
      release_delta_db: Number((post - high).toFixed(4)),
    },
    levels: {
      pre: level(opts.gateOn - 0.4, opts.gateOn - 0.05),
      high: level(opts.gateOff - 0.45, opts.gateOff - 0.05),
      post: level(opts.seconds - 0.9, opts.seconds - 0.1),
    },
    attack,
    release,
    probe_recovery_dB: probeRel,
    curve: curve.map((p) => ({ t_ms: Number((p.t * 1000).toFixed(1)), gain_db: Number(p.gain_db.toFixed(4)) })),
  };
}

function collect(root, outFile) {
  const rows = [];
  const walk = (dir) => {
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
      const p = path.join(dir, e.name);
      if (e.isDirectory()) walk(p);
      else if (e.name === "envelope.json") {
        const row = JSON.parse(fs.readFileSync(p, "utf8"));
        delete row.curve;
        rows.push(row);
      }
    }
  };
  walk(root);
  rows.sort((a, b) => a.run.localeCompare(b.run));
  fs.writeFileSync(outFile, JSON.stringify(rows, null, 2) + "\n");
  console.log(`wrote ${rows.length} runs to ${outFile}`);
}

const cmd = process.argv[2];
if (cmd === "collect") {
  collect(path.resolve(process.argv[3]), path.resolve(process.argv[4]));
} else {
  const runDir = path.resolve(cmd);
  const opts = {
    windowMs: option("--window-ms", 5),
    hopMs: option("--hop-ms", 1),
    latency: option("--latency", 87),
    gateOn: option("--gate-on", 0.5),
    gateOff: option("--gate-off", 1.5),
    seconds: option("--seconds", 6.5),
  };
  const r = analyzeRun(runDir, opts);
  fs.writeFileSync(path.join(runDir, "envelope.json"), JSON.stringify(r, null, 2) + "\n");
  const summary = {
    run: r.run,
    gain_pre_db: r.gain.pre_db,
    gain_high_db: r.gain.high_steady_db,
    gain_final_db: r.gain.final_probe_db,
    attack_t63_ms: r.attack.t63_ms,
    attack_t90_ms: r.attack.t90_ms,
    release_t63_ms: r.release.t63_ms,
    release_t90_ms: r.release.t90_ms,
    probe_rel_dB: r.probe_recovery_dB,
  };
  console.log(JSON.stringify(summary, null, 2));
}
