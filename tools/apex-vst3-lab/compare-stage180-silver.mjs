#!/usr/bin/env node
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const args = process.argv.slice(2);
const option = (name, fallback) => {
  const index = args.indexOf(name);
  return index >= 0 ? args[index + 1] : fallback;
};
if (args.includes('--help')) {
  console.log('Usage: node tools/apex-vst3-lab/compare-stage180-silver.mjs --apex-audition PATH [--host PATH] [--plugin PATH] [--out DIR]');
  console.log('Compares direct Silver captures with Stage157 (Air) and Stage176 (integrated residual) on identical float32 synthetic inputs.');
  process.exit(0);
}

const host = path.resolve(option('--host', path.join(repo, 'build-apex-vst3-lab/ApexVst3Lab_artefacts/Release/ApexVst3Lab.exe')));
const apexAudition = path.resolve(option('--apex-audition', ''));
const plugin = path.resolve(option('--plugin', 'C:/Program Files/Common Files/VST3/uaudio_teletronix_la-2a_silver.vst3'));
const binary = path.join(plugin, 'Contents/x86_64-win/uaudio_teletronix_la-2a_silver.vst3');
const campaignPath = path.resolve(option('--campaign', path.join(repo, 'research/la2a-silver/evidence/stage182-final/silver-campaign.json')));
const outputDir = path.resolve(option('--out', path.join(repo, 'research/la2a-silver/evidence/stage182-apex-final')));
const rawRoot = path.join(outputDir, '.raw-captures');
const fingerprintScript = path.join(repo, 'tools/apex-analysis/fingerprint.mjs');
const blockSize = 512;
const durationSeconds = 4;
const sampleRate = 48000;
const comparisons = [];

function fail(message) {
  console.error(`ERROR: ${message}`);
  process.exit(1);
}

if (!fs.existsSync(host)) fail(`ApexVst3Lab executable not found: ${host}`);
if (!apexAudition || !fs.existsSync(apexAudition)) fail('Pass --apex-audition with the Stage181/Stage178 offline candidate executable.');
if (!fs.existsSync(binary)) fail(`UADx Silver VST3 binary not found: ${binary}`);
if (!fs.existsSync(campaignPath)) fail(`Silver gain calibration file not found: ${campaignPath}`);
if (fs.existsSync(outputDir) && fs.readdirSync(outputDir).length > 0)
  fail(`Output directory is not empty; preserving existing evidence: ${outputDir}`);
if (fs.existsSync(rawRoot)) fail(`Temporary directory already exists; preserving it: ${rawRoot}`);
fs.mkdirSync(outputDir, { recursive: true });
fs.mkdirSync(rawRoot, { recursive: true });

function run(executable, parameters) {
  const result = spawnSync(executable, parameters, {
    cwd: repo,
    encoding: 'utf8',
    windowsHide: true,
    maxBuffer: 4 * 1024 * 1024,
    timeout: 120000,
  });
  if (result.error) throw result.error;
  if (result.status !== 0)
    throw new Error(`Command exited ${result.status}: ${[result.stdout, result.stderr].join('\n').slice(-6000)}`);
  return `${result.stdout ?? ''}\n${result.stderr ?? ''}`;
}

function sha256(file) {
  return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

function paramsFromFile(file) {
  const found = {};
  const content = fs.readFileSync(file, 'utf8');
  const pattern = /^param name="([^"]+)" label="([^"]*)" text="([^"]*)" value=([^\s]+)/gm;
  for (const match of content.matchAll(pattern)) found[match[1]] = { text: match[3], normalized: Number(match[4]) };
  return found;
}

function fingerprint(dry, wet, frequency, latency) {
  const output = run(process.execPath, [fingerprintScript, '--dry', dry, '--wet', wet, '--freq', String(frequency), '--latency', String(latency), '--window-start', '3', '--window-seconds', '1']);
  return JSON.parse(output);
}

function dbDelta(a, b) {
  return Number.isFinite(a) && Number.isFinite(b) ? a - b : null;
}

const campaign = JSON.parse(fs.readFileSync(campaignPath, 'utf8'));
const gainRows = campaign.cases.filter((row) => row.kind === 'gain' && row.sampleRate === sampleRate && row.mode === 'Compress' && row.peakReductionNormalized === 0 && row.inputDbfs === -30);
if (gainRows.length < 3) fail('Campaign is missing the predeclared PR0 low-level Gain calibration sweep.');

function silverGainNormalizedFor(targetDb) {
  const points = gainRows.slice().sort((a, b) => a.fundamentalGainDb - b.fundamentalGainDb);
  for (let i = 1; i < points.length; ++i) {
    const lower = points[i - 1], upper = points[i];
    if (targetDb <= upper.fundamentalGainDb) {
      const mix = (targetDb - lower.fundamentalGainDb) / (upper.fundamentalGainDb - lower.fundamentalGainDb);
      return {
        normalized: lower.gainNormalized + mix * (upper.gainNormalized - lower.gainNormalized),
        lowerDb: lower.fundamentalGainDb,
        upperDb: upper.fundamentalGainDb,
      };
    }
  }
  throw new Error(`Silver Gain calibration does not cover +${targetDb} dB.`);
}

const gainTargets = [16, 19, 22].map((gainDb) => ({ gainDb, silver: silverGainNormalizedFor(gainDb) }));
const plan = [
  ...[1000, 8000, 10000, 16000, 20000].map((frequency) => ({
    id: `response_pr0_${frequency}`, kind: 'frequency-response', frequency, inputDb: -30,
    prNormalized: 0, apexPr: 0, targetGainDb: 14.5, silverGain: 0.5,
  })),
  { id: 'anchor_pr25_m12', kind: 'historical-anchor', frequency: 1000, inputDb: -12, prNormalized: 0.25, apexPr: 25, targetGainDb: 14.5, silverGain: 0.5 },
  { id: 'color_pr0_m12', kind: 'input-level', frequency: 1000, inputDb: -12, prNormalized: 0, apexPr: 0, targetGainDb: 14.5, silverGain: 0.5 },
  { id: 'color_pr0_m6', kind: 'input-level', frequency: 1000, inputDb: -6, prNormalized: 0, apexPr: 0, targetGainDb: 14.5, silverGain: 0.5 },
  { id: 'color_pr25_m6', kind: 'input-level', frequency: 1000, inputDb: -6, prNormalized: 0.25, apexPr: 25, targetGainDb: 14.5, silverGain: 0.5 },
  ...gainTargets.flatMap(({ gainDb, silver }) => [
    { prNormalized: 0, inputDb: -30, suffix: 'pr0_low' },
    { prNormalized: 0.25, inputDb: -12, suffix: 'pr25_mid' },
    { prNormalized: 0, inputDb: -12, suffix: 'pr0_mid' },
    { prNormalized: 0, inputDb: -6, suffix: 'pr0_hot' },
    { prNormalized: 0.25, inputDb: -6, suffix: 'pr25_hot' },
  ].map(({ prNormalized, inputDb, suffix }) => ({
    id: `gain_threshold_${gainDb}_${suffix}`,
    kind: 'gain-threshold', frequency: 1000, inputDb,
    prNormalized, apexPr: prNormalized * 100, targetGainDb: gainDb, silverGain: silver.normalized,
    silverGainCalibrationBoundsDb: [silver.lowerDb, silver.upperDb],
  }))),
];

function numericRecord(fingerprintReport, inputDbfs) {
  const harmonics = Object.fromEntries(fingerprintReport.harmonics.map((entry) => [`h${entry.h}`, entry.amp_db]));
  return {
    fundamentalGainDb: fingerprintReport.fundamental_gain_db,
    fundamentalDbfs: inputDbfs + fingerprintReport.fundamental_gain_db,
    thdDb: fingerprintReport.thd_db,
    peakDbfs: fingerprintReport.peak_dbfs,
    rmsDbfs: fingerprintReport.rms_dbfs,
    dcOffset: fingerprintReport.dc_offset,
    harmonicsDbc: harmonics,
  };
}

for (const [index, test] of plan.entries()) {
  const dir = path.join(rawRoot, `${String(index + 1).padStart(2, '0')}_${test.id}`);
  fs.mkdirSync(dir, { recursive: true });
  const amp = 10 ** (test.inputDb / 20);
  run(host, [
    '--capture', plugin, dir, '--rate', String(sampleRate), '--block', String(blockSize), '--seconds', String(durationSeconds),
    '--signal', 'sine', '--freq', String(test.frequency), '--amp', String(amp),
    '--set', `Peak Reduct=${test.prNormalized}`, '--set', `Gain=${test.silverGain}`,
    '--set', 'Comp/Limit=0', '--set', 'Emphasis=1', '--set', 'Mix=1', '--set', 'Power=1', '--set', 'Master Bypass=0',
  ]);
  const stem = `${sampleRate}Hz_sine_${blockSize}blk`;
  const dry = path.join(dir, 'wav', `dry_${stem}.wav`);
  const silverWet = path.join(dir, 'wav', `wet_${stem}.wav`);
  const silverParameters = paramsFromFile(path.join(dir, 'parameters.txt'));
  const silverLatency = Number(fs.readFileSync(path.join(dir, `summary_${stem}.txt`), 'utf8').match(/host_reported_latency_samples=(\d+)/)?.[1]);
  const apexDirectory = path.join(dir, 'apex');
  run(apexAudition, [dry, apexDirectory, String(test.apexPr), String(test.targetGainDb)]);
  const silver = numericRecord(fingerprint(dry, silverWet, test.frequency, silverLatency), test.inputDb);
  const stage157 = numericRecord(fingerprint(dry, path.join(apexDirectory, 'full.wav'), test.frequency, 0), test.inputDb);
  const stage176 = numericRecord(fingerprint(dry, path.join(apexDirectory, 'integrated.wav'), test.frequency, 0), test.inputDb);
  const row = {
    id: test.id,
    kind: test.kind,
    sampleRate,
    blockSize,
    frequencyHz: test.frequency,
    inputDbfs: test.inputDb,
    peakReductionNormalized: test.prNormalized,
    silverPeakReductionDisplay: silverParameters['Peak Reduct']?.text ?? '',
    apexPeakReduction: test.apexPr,
    silverGainNormalized: test.silverGain,
    silverGainDisplay: silverParameters.Gain?.text ?? '',
    apexGainDb: test.targetGainDb,
    silverReportedLatencySamples: silverLatency,
    stage157ReportedLatencySamples: 87,
    stage176ReportedLatencySamples: 111,
    apexRenderLatencySamples: 0,
    silverGainCalibrationBoundsDb: test.silverGainCalibrationBoundsDb ?? [14.5, 14.5],
    silver,
    stage157,
    stage176,
    deltaStage157VsSilver: {
      fundamentalDb: dbDelta(stage157.fundamentalGainDb, silver.fundamentalGainDb),
      h2Db: dbDelta(stage157.harmonicsDbc.h2, silver.harmonicsDbc.h2),
      h3Db: dbDelta(stage157.harmonicsDbc.h3, silver.harmonicsDbc.h3),
      thdDb: dbDelta(stage157.thdDb, silver.thdDb),
    },
    deltaStage176VsSilver: {
      fundamentalDb: dbDelta(stage176.fundamentalGainDb, silver.fundamentalGainDb),
      h2Db: dbDelta(stage176.harmonicsDbc.h2, silver.harmonicsDbc.h2),
      h3Db: dbDelta(stage176.harmonicsDbc.h3, silver.harmonicsDbc.h3),
      thdDb: dbDelta(stage176.thdDb, silver.thdDb),
    },
  };
  comparisons.push(row);
  fs.rmSync(dir, { recursive: true, force: true });
  console.log(`[${index + 1}/${plan.length}] ${test.id}: Silver PR=${test.prNormalized}, Gain norm=${test.silverGain.toFixed(4)}; APEX gain=${test.targetGainDb} dB`);
}

fs.rmSync(rawRoot, { recursive: true, force: true });

const frequencyCases = comparisons.filter((row) => row.kind === 'frequency-response');
const frequencyReference = frequencyCases.find((row) => row.frequencyHz === 1000);
for (const row of frequencyCases) {
  row.relativeResponseDb = {
    silver: row.silver.fundamentalGainDb - frequencyReference.silver.fundamentalGainDb,
    stage157: row.stage157.fundamentalGainDb - frequencyReference.stage157.fundamentalGainDb,
    stage176: row.stage176.fundamentalGainDb - frequencyReference.stage176.fundamentalGainDb,
  };
  row.relativeResponseDeltaDb = {
    stage157VsSilver: row.relativeResponseDb.stage157 - row.relativeResponseDb.silver,
    stage176VsSilver: row.relativeResponseDb.stage176 - row.relativeResponseDb.silver,
  };
}

function csvValue(value) {
  if (value === null || value === undefined) return '';
  const text = typeof value === 'object' ? JSON.stringify(value) : String(value);
  return /[",\r\n]/.test(text) ? `"${text.replaceAll('"', '""')}"` : text;
}
const csvColumns = [
  'id', 'kind', 'frequencyHz', 'inputDbfs', 'peakReductionNormalized', 'silverPeakReductionDisplay', 'apexPeakReduction',
  'silverGainNormalized', 'silverGainDisplay', 'apexGainDb', 'silverReportedLatencySamples',
  'stage157ReportedLatencySamples', 'stage176ReportedLatencySamples',
  'silverFundamentalGainDb', 'stage157FundamentalGainDb', 'stage176FundamentalGainDb',
  'silverRelativeResponseDb', 'stage157RelativeResponseDb', 'stage176RelativeResponseDb',
  'relativeDeltaStage157VsSilverDb', 'relativeDeltaStage176VsSilverDb',
  'silverH2Dbc', 'stage157H2Dbc', 'stage176H2Dbc', 'deltaStage157H2Db', 'deltaStage176H2Db',
  'silverH3Dbc', 'stage157H3Dbc', 'stage176H3Dbc', 'deltaStage157H3Db', 'deltaStage176H3Db',
  'silverThdDb', 'stage157ThdDb', 'stage176ThdDb', 'deltaStage157ThdDb', 'deltaStage176ThdDb',
];
const csvRows = comparisons.map((row) => ({
  id: row.id, kind: row.kind, frequencyHz: row.frequencyHz, inputDbfs: row.inputDbfs,
  peakReductionNormalized: row.peakReductionNormalized, silverPeakReductionDisplay: row.silverPeakReductionDisplay,
  apexPeakReduction: row.apexPeakReduction, silverGainNormalized: row.silverGainNormalized,
  silverGainDisplay: row.silverGainDisplay, apexGainDb: row.apexGainDb,
  silverReportedLatencySamples: row.silverReportedLatencySamples,
  stage157ReportedLatencySamples: row.stage157ReportedLatencySamples,
  stage176ReportedLatencySamples: row.stage176ReportedLatencySamples,
  silverFundamentalGainDb: row.silver.fundamentalGainDb, stage157FundamentalGainDb: row.stage157.fundamentalGainDb,
  stage176FundamentalGainDb: row.stage176.fundamentalGainDb,
  silverRelativeResponseDb: row.relativeResponseDb?.silver,
  stage157RelativeResponseDb: row.relativeResponseDb?.stage157,
  stage176RelativeResponseDb: row.relativeResponseDb?.stage176,
  relativeDeltaStage157VsSilverDb: row.relativeResponseDeltaDb?.stage157VsSilver,
  relativeDeltaStage176VsSilverDb: row.relativeResponseDeltaDb?.stage176VsSilver,
  silverH2Dbc: row.silver.harmonicsDbc.h2, stage157H2Dbc: row.stage157.harmonicsDbc.h2,
  stage176H2Dbc: row.stage176.harmonicsDbc.h2, deltaStage157H2Db: row.deltaStage157VsSilver.h2Db,
  deltaStage176H2Db: row.deltaStage176VsSilver.h2Db,
  silverH3Dbc: row.silver.harmonicsDbc.h3, stage157H3Dbc: row.stage157.harmonicsDbc.h3,
  stage176H3Dbc: row.stage176.harmonicsDbc.h3, deltaStage157H3Db: row.deltaStage157VsSilver.h3Db,
  deltaStage176H3Db: row.deltaStage176VsSilver.h3Db,
  silverThdDb: row.silver.thdDb, stage157ThdDb: row.stage157.thdDb, stage176ThdDb: row.stage176.thdDb,
  deltaStage157ThdDb: row.deltaStage157VsSilver.thdDb, deltaStage176ThdDb: row.deltaStage176VsSilver.thdDb,
}));
fs.writeFileSync(path.join(outputDir, 'stage180-vs-silver.csv'), `${[csvColumns.join(','), ...csvRows.map((row) => csvColumns.map((key) => csvValue(row[key])).join(','))].join('\n')}\n`);

const freqSeries = [
  { name: 'UADx Silver', color: '#111827', field: 'silver' },
  { name: 'APEX Stage157 (Air)', color: '#2364aa', field: 'stage157' },
  { name: 'APEX Stage176 (Air + residual)', color: '#ef476f', field: 'stage176' },
].map((series) => ({
  ...series,
  points: frequencyCases.slice().sort((a, b) => a.frequencyHz - b.frequencyHz)
    .map((row) => ({ x: row.frequencyHz, y: row.relativeResponseDb[series.field] })),
}));
const width = 1040, height = 560, left = 82, top = 80, plotW = 860, plotH = 380;
const x = (f) => left + (Math.log10(f) - Math.log10(1000)) / (Math.log10(20000) - Math.log10(1000)) * plotW;
const yMin = -0.5, yMax = 1.0;
const y = (v) => top + (yMax - v) / (yMax - yMin) * plotH;
const xTicks = [1000, 2000, 4000, 8000, 10000, 16000, 20000];
const yTicks = [-0.5, -0.25, 0, 0.25, 0.5, 0.75, 1];
const grid = [
  ...xTicks.map((v) => `<line x1="${x(v)}" y1="${top}" x2="${x(v)}" y2="${top + plotH}" stroke="#d9dee5"/><text x="${x(v)}" y="${top + plotH + 22}" text-anchor="middle" font-size="12">${v}</text>`),
  ...yTicks.map((v) => `<line x1="${left}" y1="${y(v)}" x2="${left + plotW}" y2="${y(v)}" stroke="#d9dee5"/><text x="${left - 12}" y="${y(v) + 4}" text-anchor="end" font-size="12">${v.toFixed(2)}</text>`),
].join('');
const lines = freqSeries.map((series, index) => {
  const points = series.points.map((point) => `${x(point.x).toFixed(2)},${y(Math.max(yMin, Math.min(yMax, point.y))).toFixed(2)}`).join(' ');
  const ly = 125 + index * 24;
  return `<polyline points="${points}" fill="none" stroke="${series.color}" stroke-width="3"/><line x1="705" y1="${ly - 4}" x2="730" y2="${ly - 4}" stroke="${series.color}" stroke-width="3"/><text x="738" y="${ly}" font-size="12" fill="#344054">${series.name}</text>`;
}).join('');
const svg = `<?xml version="1.0" encoding="UTF-8"?>\n<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 ${width} ${height}"><rect width="100%" height="100%" fill="white"/><text x="${left}" y="34" font-size="21" font-weight="700">PR0 frequency response · normalized to 1 kHz</text><text x="${left}" y="57" font-size="12" fill="#475467">48 kHz, 1 kHz fundamental, −30 dBFS; same generated dry signal for Silver and APEX. APEX latency is removed by offline audition; Silver is aligned by 87 samples.</text>${grid}<rect x="${left}" y="${top}" width="${plotW}" height="${plotH}" fill="none" stroke="#667085"/>${lines}<text x="${left + plotW / 2}" y="${height - 28}" text-anchor="middle" font-size="14">Frequency (Hz, log scale)</text><text transform="translate(22 ${top + plotH / 2}) rotate(-90)" text-anchor="middle" font-size="14">Relative output level (dB vs 1 kHz)</text></svg>\n`;
fs.writeFileSync(path.join(outputDir, 'stage180-frequency-response.svg'), svg);

const metadata = {
  schema: 'apex.stage180-silver-comparison/1',
  capturedAtUtc: new Date().toISOString(),
  plugin: { path: plugin, version: campaign.plugin.version, sha256: campaign.plugin.sha256 },
  captureHostSha256: sha256(host),
  apexAuditionSha256: sha256(apexAudition),
  apexAuditionSourceCommit: '9ba63b6a17079dceb406ab976ab41b461214f4ba',
  comparisonScope: 'Stage157 full output (Air shelf) and Stage176 integrated output (Air shelf plus gain-conditioned residual) vs direct authorized Silver. Same generated dry signal; APEX offline render latency is already trimmed, Silver captures use host-reported latency alignment. Reported APEX reference latencies are 87 samples (Stage157) and 111 samples (Stage176); the offline renderer trims these delays before the PCM comparison.',
  gainMapping: 'Silver Gain normalized values are interpolated from the independent PR0/−30 dBFS 1 kHz sweep in silver-campaign.json to match APEX Gain dB. Peak Reduction is separately matched by normalized APEX value and actual Silver readback is preserved.',
  rawWavsRetained: false,
  cases: comparisons,
};
fs.writeFileSync(path.join(outputDir, 'stage180-vs-silver.json'), `${JSON.stringify(metadata, null, 2)}\n`);
console.log(`Completed ${comparisons.length} direct Silver/APEX comparisons. Evidence: ${outputDir}`);
