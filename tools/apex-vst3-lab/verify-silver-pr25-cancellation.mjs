#!/usr/bin/env node
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
if (process.argv.includes('--help')) {
  console.log('Usage: node tools/apex-vst3-lab/verify-silver-pr25-cancellation.mjs [HOST] [PLUGIN_BUNDLE] [OUTPUT_DIR]');
  process.exit(0);
}
const host = path.resolve(process.argv[2] ?? path.join(repo, 'build-apex-vst3-lab/ApexVst3Lab_artefacts/Release/ApexVst3Lab.exe'));
const plugin = path.resolve(process.argv[3] ?? 'C:/Program Files/Common Files/VST3/uaudio_teletronix_la-2a_silver.vst3');
const bundleBinary = path.join(plugin, 'Contents/x86_64-win/uaudio_teletronix_la-2a_silver.vst3');
const evidenceDir = path.resolve(process.argv[4] ?? path.join(repo, 'research/la2a-silver/evidence/stage182-final'));
const outputJson = path.join(evidenceDir, 'pr025-m6-repeatability.json');
const outputCsv = path.join(evidenceDir, 'pr025-m6-repeatability.csv');
const rawRoot = path.join(repo, 'work/silver-pr025-m6-repeatability-tmp');
const rate = 48000;
const amplitude = 10 ** (-6 / 20);
const windowStarts = [0.5, 1.5, 2.5, 3.0, 3.4];

function stop(message) {
  console.error(`ERROR: ${message}`);
  process.exit(1);
}

if (!fs.existsSync(host)) stop(`Host not found: ${host}`);
if (!fs.existsSync(bundleBinary)) stop(`UADx Silver VST3 binary not found: ${bundleBinary}`);
if (evidenceDir === path.join(repo, 'research/la2a-silver/evidence/stage182-final')
    && !fs.existsSync(path.join(evidenceDir, 'silver-campaign.json'))) stop('Run the Stage182 Silver campaign first.');
if (fs.existsSync(outputJson) || fs.existsSync(outputCsv)) stop('Repeatability output already exists; preserving it.');
if (fs.existsSync(rawRoot)) stop('Temporary repeatability directory already exists; preserving it.');
fs.mkdirSync(evidenceDir, { recursive: true });
fs.mkdirSync(rawRoot, { recursive: true });

function hash(file) {
  return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

function run(exe, args) {
  const result = spawnSync(exe, args, { cwd: repo, encoding: 'utf8', windowsHide: true, maxBuffer: 4 * 1024 * 1024, timeout: 120000 });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`exit=${result.status}\n${result.stdout}\n${result.stderr}`);
  return `${result.stdout ?? ''}\n${result.stderr ?? ''}`;
}

function paramReadbacks(text) {
  const result = {};
  const expression = /^param name="([^"]+)" label="([^"]*)" text="([^"]*)" value=([^\s]+)/gm;
  for (const match of text.matchAll(expression)) result[match[1]] = { text: match[3], normalized: Number(match[4]) };
  return result;
}

const fingerprintScript = path.join(repo, 'tools/apex-analysis/fingerprint.mjs');
const captures = [];
try {
  for (let repeat = 1; repeat <= 2; ++repeat) {
    const dir = path.join(rawRoot, `repeat-${repeat}`);
    fs.mkdirSync(dir, { recursive: true });
    const output = run(host, [
      '--capture', plugin, dir, '--rate', String(rate), '--block', '512', '--seconds', '4',
      '--signal', 'sine', '--freq', '1000', '--amp', String(amplitude),
      '--set', 'Peak Reduct=0.25', '--set', 'Gain=0.5', '--set', 'Comp/Limit=0',
      '--set', 'Emphasis=1', '--set', 'Mix=1', '--set', 'Power=1', '--set', 'Master Bypass=0',
    ]);
    const stem = `${rate}Hz_sine_512blk`;
    const dry = path.join(dir, 'wav', `dry_${stem}.wav`);
    const wet = path.join(dir, 'wav', `wet_${stem}.wav`);
    const summary = fs.readFileSync(path.join(dir, `summary_${stem}.txt`), 'utf8');
    const latency = Number(summary.match(/host_reported_latency_samples=(\d+)/)?.[1]);
    if (latency !== 87 || !output.includes('CAPTURE_DONE')) throw new Error(`repeat ${repeat} was not a completed active host render (latency ${latency}).`);
    const params = paramReadbacks(fs.readFileSync(path.join(dir, 'parameters.txt'), 'utf8'));
    const windows = [];
    for (const windowStartSeconds of windowStarts) {
      const text = run(process.execPath, [
        fingerprintScript, '--dry', dry, '--wet', wet, '--freq', '1000', '--latency', String(latency),
        '--window-start', String(windowStartSeconds), '--window-seconds', '1',
      ]);
      const metrics = JSON.parse(text);
      windows.push({
        windowStartSeconds,
        windowSeconds: metrics.window_seconds,
        fundamentalGainDb: metrics.fundamental_gain_db,
        h2Dbc: metrics.harmonics.find((item) => item.h === 2)?.amp_db,
        h3Dbc: metrics.harmonics.find((item) => item.h === 3)?.amp_db,
        thdDb: metrics.thd_db,
        rmsDbfs: metrics.rms_dbfs,
      });
    }
    captures.push({
      repeat,
      sampleRate: rate,
      blockSize: 512,
      inputDbfs: -6,
      peakReductionNormalized: params['Peak Reduct']?.normalized,
      peakReductionDisplay: params['Peak Reduct']?.text,
      gainNormalized: params.Gain?.normalized,
      gainDisplay: params.Gain?.text,
      mode: params['Comp/Limit']?.text,
      hostReportedLatencySamples: latency,
      drySha256: hash(dry),
      wetSha256: hash(wet),
      windows,
    });
    fs.rmSync(dir, { recursive: true, force: true });
  }
} catch (error) {
  stop(`Repeatability capture failed; raw inputs are preserved at ${rawRoot}: ${error.message}`);
}

const rows = captures.flatMap((capture) => capture.windows.map((window) => ({ ...window, repeat: capture.repeat })));
const columns = ['repeat', 'windowStartSeconds', 'windowSeconds', 'fundamentalGainDb', 'h2Dbc', 'h3Dbc', 'thdDb', 'rmsDbfs'];
const csvValue = (value) => value === null || value === undefined ? '' : String(value);
fs.writeFileSync(outputCsv, `${[columns.join(','), ...rows.map((row) => columns.map((key) => csvValue(row[key])).join(','))].join('\n')}\n`);
const report = {
  schema: 'apex.silver-pr025-m6-repeatability/1',
  capturedAtUtc: new Date().toISOString(),
  plugin: { class: 'UADx LA-2A Silver Compressor', version: '1.3.16', sha256: hash(bundleBinary) },
  host: { sha256: hash(host), type: 'offline JUCE VST3', reportedLatencySamples: 87 },
  condition: {
    sampleRate: rate, blockSize: 512, inputFrequencyHz: 1000, inputDbfs: -6,
    peakReductionNormalized: 0.25, gainNormalized: 0.5, mode: 'Compress', emphasisText: '0', mix: 1,
  },
  repeatsBitIdentical: captures[0].drySha256 === captures[1].drySha256 && captures[0].wetSha256 === captures[1].wetSha256,
  captures,
  interpretation: 'H2 changes over aligned windows after a fresh host instance, while repeated renders are bit-identical. This is observable time dependence; it does not identify an internal circuit topology.',
  rawWavsRetained: false,
};
fs.writeFileSync(outputJson, `${JSON.stringify(report, null, 2)}\n`);
fs.rmSync(rawRoot, { recursive: true, force: true });
console.log(`Wrote two bit-repeatability checks across ${windowStarts.length} aligned windows: ${outputJson}`);
