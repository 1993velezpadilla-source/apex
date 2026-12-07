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
const has = (name) => args.includes(name);

if (has('--help')) {
  console.log('Usage: node tools/apex-vst3-lab/silver-campaign.mjs [--host PATH] [--plugin PATH] [--out DIR]');
  console.log('Runs the authorized UADx Silver synthetic calibration matrix; WAVs are deleted after numeric analysis.');
  process.exit(0);
}

const host = path.resolve(option('--host', path.join(repo, 'build-apex-vst3-lab/ApexVst3Lab_artefacts/Release/ApexVst3Lab.exe')));
const plugin = path.resolve(option('--plugin', 'C:/Program Files/Common Files/VST3/uaudio_teletronix_la-2a_silver.vst3'));
const outputDir = path.resolve(option('--out', path.join(repo, 'research/la2a-silver/evidence/stage182-final')));
const binary = path.join(plugin, 'Contents/x86_64-win/uaudio_teletronix_la-2a_silver.vst3');
const sampleRates = [44100, 48000, 96000];
const frequencies = [20, 31, 50, 80, 100, 160, 250, 400, 630, 800, 1000, 1250, 2000, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 18000, 20000];
const steps = Array.from({ length: 11 }, (_, i) => i / 10);
const inputLevelsDb = [-60, -54, -48, -42, -36, -30, -24, -18, -12, -6, 0];
const modes = [
  { value: 0, name: 'Compress' },
  { value: 1, name: 'Limit' },
];
const blockSize = 512;
const durationSeconds = 4;
const rawRoot = path.join(outputDir, '.raw-captures');
const campaignOutputs = ['silver-campaign.csv', 'silver-campaign.json', 'frequency-response.csv', 'frequency-response.svg', 'harmonic-spectrum.svg', 'gain-saturation.svg'];
const rows = [];
let completed = 0;

function fail(message) {
  console.error(`ERROR: ${message}`);
  process.exit(1);
}

if (!fs.existsSync(host)) fail(`ApexVst3Lab executable not found: ${host}`);
if (!fs.existsSync(binary)) fail(`UADx Silver VST3 binary not found: ${binary}`);
const existingOutputs = campaignOutputs.filter((name) => fs.existsSync(path.join(outputDir, name)));
if (existingOutputs.length > 0)
  fail(`Campaign output already exists; preserving it: ${existingOutputs.join(', ')}`);
if (fs.existsSync(rawRoot)) fail(`Temporary capture directory already exists; preserving it: ${rawRoot}`);
fs.mkdirSync(outputDir, { recursive: true });
fs.mkdirSync(rawRoot, { recursive: true });

function sha256(file) {
  return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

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

function parseSummary(text) {
  const values = {};
  for (const line of text.split(/\r?\n/)) {
    const index = line.indexOf('=');
    if (index > 0) values[line.slice(0, index)] = line.slice(index + 1).trim();
  }
  for (const match of text.matchAll(/(?:^|\s)h(\d+)=([^\s]+)/g)) values[`h${match[1]}`] = match[2];
  return values;
}

function parseParameters(text) {
  const values = {};
  const pattern = /^param name="([^"]+)" label="([^"]*)" text="([^"]*)" value=([^\s]+)/gm;
  for (const match of text.matchAll(pattern))
    values[match[1]] = { text: match[3], normalized: Number(match[4]) };
  return values;
}

function readFloatWav(file) {
  const data = fs.readFileSync(file);
  let cursor = 12;
  let format = 0;
  let channels = 0;
  let sampleRate = 0;
  let bits = 0;
  let dataOffset = -1;
  let dataBytes = 0;
  while (cursor + 8 <= data.length) {
    const id = data.toString('ascii', cursor, cursor + 4);
    const length = data.readUInt32LE(cursor + 4);
    if (id === 'fmt ') {
      format = data.readUInt16LE(cursor + 8);
      channels = data.readUInt16LE(cursor + 10);
      sampleRate = data.readUInt32LE(cursor + 12);
      bits = data.readUInt16LE(cursor + 22);
    } else if (id === 'data') {
      dataOffset = cursor + 8;
      dataBytes = length;
      break;
    }
    cursor += 8 + length + (length & 1);
  }
  if (format !== 3 || bits !== 32 || channels < 1 || dataOffset < 0)
    throw new Error(`Expected IEEE float32 WAV: ${file}`);
  return {
    data,
    dataOffset,
    channels,
    sampleRate,
    frames: Math.floor(dataBytes / (channels * 4)),
    sample(frame, channel = 0) {
      return data.readFloatLE(dataOffset + (frame * channels + channel) * 4);
    },
  };
}

function project(wav, frequency, start, length) {
  let real = 0;
  let imaginary = 0;
  const increment = 2 * Math.PI * frequency / wav.sampleRate;
  for (let i = 0; i < length; ++i) {
    const value = wav.sample(start + i);
    const angle = increment * (start + i);
    real += value * Math.cos(angle);
    imaginary += value * Math.sin(angle);
  }
  return { amplitude: 2 * Math.hypot(real, imaginary) / length, real, imaginary };
}

const db = (value) => 20 * Math.log10(Math.max(1e-30, value));
const foldFrequency = (frequency, sampleRate) => {
  const wrapped = ((frequency % sampleRate) + sampleRate) % sampleRate;
  return Math.min(wrapped, sampleRate - wrapped);
};

function measureTone(dryPath, wetPath, frequency, reportedLatency, windowStartSeconds = 3) {
  const dry = readFloatWav(dryPath);
  const wet = readFloatWav(wetPath);
  const rate = wet.sampleRate;
  const start = Math.round(windowStartSeconds * rate);
  const outputStart = start + Math.max(0, reportedLatency);
  const length = rate;
  if (dry.sampleRate !== rate || start + length > dry.frames || outputStart + length > wet.frames)
    throw new Error('Tone analysis window is outside the float WAV capture.');
  const dryFundamental = project(dry, frequency, start, length).amplitude;
  const projections = new Map();
  const harmonics = {};
  const aliasProducts = [];
  const maxHarmonic = Math.min(10, Math.floor((rate / 2 - 1) / frequency));
  for (let order = 1; order <= maxHarmonic; ++order) {
    const p = project(wet, order * frequency, outputStart, length);
    projections.set(order * frequency, p);
    if (order > 1) harmonics[`h${order}Dbc`] = db(p.amplitude / Math.max(1e-30, project(wet, frequency, outputStart, length).amplitude));
  }
  const fundamental = projections.get(frequency) ?? project(wet, frequency, outputStart, length);
  let harmonicPower = 0;
  for (let order = 2; order <= maxHarmonic; ++order) {
    const amplitude = projections.get(order * frequency).amplitude;
    harmonicPower += amplitude * amplitude;
  }
  for (let order = 2; order <= 10; ++order) {
    const harmonicFrequency = order * frequency;
    if (harmonicFrequency < rate / 2) continue;
    const aliasFrequency = foldFrequency(harmonicFrequency, rate);
    if (aliasFrequency < 1 || Math.abs(aliasFrequency - frequency) < 1e-9) continue;
    const alias = project(wet, aliasFrequency, outputStart, length).amplitude;
    aliasProducts.push({ order, unaliasedHz: harmonicFrequency, foldedHz: aliasFrequency, levelDbc: db(alias / fundamental.amplitude) });
  }
  let mean = 0;
  let square = 0;
  let peak = 0;
  for (let i = 0; i < length; ++i) {
    const value = wet.sample(outputStart + i);
    mean += value;
    square += value * value;
  }
  mean /= length;
  let residualSquare = 0;
  const a = 2 * fundamental.real / length;
  const b = 2 * fundamental.imaginary / length;
  for (let i = 0; i < length; ++i) {
    const frame = outputStart + i;
    const value = wet.sample(frame);
    const fitted = a * Math.cos(2 * Math.PI * frequency * frame / rate)
                 + b * Math.sin(2 * Math.PI * frequency * frame / rate) + mean;
    const residual = value - fitted;
    residualSquare += residual * residual;
  }
  for (let i = 0; i < wet.frames; ++i) peak = Math.max(peak, Math.abs(wet.sample(i)));
  let drySquare = 0;
  for (let i = 0; i < length; ++i) {
    const value = dry.sample(start + i);
    drySquare += value * value;
  }
  let nullSquare = 0;
  const shift = Math.max(0, reportedLatency);
  for (let i = shift; i < wet.frames && i - shift < dry.frames; ++i) {
    const delta = wet.sample(i) - dry.sample(i - shift);
    nullSquare += delta * delta;
  }
  const nullRms = Math.sqrt(nullSquare / Math.max(1, Math.min(wet.frames - shift, dry.frames)));
  const wetRms = Math.sqrt(square / length);
  const dryRms = Math.sqrt(drySquare / length);
  return {
    fundamentalGainDb: db(fundamental.amplitude / Math.max(1e-30, dryFundamental)),
    fundamentalDbfs: db(fundamental.amplitude),
    harmonicsDbc: harmonics,
    thdDb: 10 * Math.log10(Math.max(1e-30, harmonicPower / (fundamental.amplitude * fundamental.amplitude))),
    thdnDb: 10 * Math.log10(Math.max(1e-30, residualSquare / length) / Math.max(1e-30, fundamental.amplitude ** 2 / 2)),
    rmsGainDb: db(wetRms / Math.max(1e-30, dryRms)),
    wetRmsDbfs: db(wetRms),
    wetPeakDbfs: db(peak),
    dcOffset: mean,
    nullRmsDbfs: db(nullRms),
    processingActive: nullRms > 1e-7,
    aliasProducts,
  };
}

function measureDualTone(dryPath, wetPath, f1, f2, reportedLatency) {
  const dry = readFloatWav(dryPath);
  const wet = readFloatWav(wetPath);
  const rate = wet.sampleRate;
  const start = Math.round(3 * rate);
  const outputStart = start + Math.max(0, reportedLatency);
  const length = rate;
  const fundamental1 = project(wet, f1, outputStart, length);
  const fundamental2 = project(wet, f2, outputStart, length);
  const reference = Math.max(fundamental1.amplitude, fundamental2.amplitude);
  const products = [
    { name: 'difference_f2_minus_f1', hz: Math.abs(f2 - f1), order: 2 },
    { name: 'sum_f1_plus_f2', hz: f1 + f2, order: 2 },
    { name: 'second_f1', hz: 2 * f1, order: 2 },
    { name: 'second_f2', hz: 2 * f2, order: 2 },
    { name: 'imd_2f1_minus_f2', hz: Math.abs(2 * f1 - f2), order: 3 },
    { name: 'imd_2f2_minus_f1', hz: Math.abs(2 * f2 - f1), order: 3 },
    { name: 'third_f1', hz: 3 * f1, order: 3 },
    { name: 'third_f2', hz: 3 * f2, order: 3 },
  ].map((product) => {
    const foldedHz = foldFrequency(product.hz, rate);
    const amplitude = foldedHz > 0 && foldedHz < rate / 2 ? project(wet, foldedHz, outputStart, length).amplitude : 0;
    return { ...product, foldedHz, levelDbc: db(amplitude / Math.max(1e-30, reference)) };
  });
  let mean = 0;
  for (let i = 0; i < length; ++i) mean += wet.sample(outputStart + i);
  mean /= length;
  const fit1 = { a: 2 * fundamental1.real / length, b: 2 * fundamental1.imaginary / length };
  const fit2 = { a: 2 * fundamental2.real / length, b: 2 * fundamental2.imaginary / length };
  let residualPower = 0;
  for (let i = 0; i < length; ++i) {
    const frame = outputStart + i;
    const fitted = fit1.a * Math.cos(2 * Math.PI * f1 * frame / rate)
      + fit1.b * Math.sin(2 * Math.PI * f1 * frame / rate)
      + fit2.a * Math.cos(2 * Math.PI * f2 * frame / rate)
      + fit2.b * Math.sin(2 * Math.PI * f2 * frame / rate) + mean;
    const residual = wet.sample(frame) - fitted;
    residualPower += residual * residual;
  }
  const dry1 = project(dry, f1, start, length).amplitude;
  const dry2 = project(dry, f2, start, length).amplitude;
  let nullPower = 0;
  const shift = Math.max(0, reportedLatency);
  for (let i = shift; i < wet.frames && i - shift < dry.frames; ++i) {
    const delta = wet.sample(i) - dry.sample(i - shift);
    nullPower += delta * delta;
  }
  const nullRms = Math.sqrt(nullPower / Math.max(1, Math.min(wet.frames - shift, dry.frames)));
  return {
    fundamental1GainDb: db(fundamental1.amplitude / Math.max(1e-30, dry1)),
    fundamental2GainDb: db(fundamental2.amplitude / Math.max(1e-30, dry2)),
    thdnDb: 10 * Math.log10(Math.max(1e-30, residualPower / length)
      / Math.max(1e-30, (fundamental1.amplitude ** 2 + fundamental2.amplitude ** 2) / 2)),
    nullRmsDbfs: db(nullRms),
    processingActive: nullRms > 1e-7,
    intermodProducts: products,
  };
}

function measureImpulse(wetPath, sampleRate) {
  const wet = readFloatWav(wetPath);
  const expected = Math.round(0.1 * sampleRate);
  const end = Math.min(wet.frames, expected + 512);
  let peak = 0;
  let peakFrame = -1;
  for (let i = expected; i < end; ++i) {
    const value = Math.abs(wet.sample(i));
    if (value > peak) { peak = value; peakFrame = i; }
  }
  const threshold = Math.max(1e-8, peak * 1e-5);
  let firstArrival = -1;
  for (let i = expected; i < end; ++i) {
    if (Math.abs(wet.sample(i)) > threshold) { firstArrival = i; break; }
  }
  return {
    firstArrivalSamples: firstArrival - expected,
    impulsePeakDelaySamples: peakFrame - expected,
    impulsePeakAmplitude: peak,
  };
}

function normalizedSplit(config) {
  if (config.kind === 'frequency')
    return config.rate === 48000 && config.mode === 0 && config.pr === 0.25 && [100, 1000, 5000].includes(config.frequency)
      ? 'calibration' : 'validation';
  if (config.kind === 'peak-reduction')
    return config.rate === 48000 && config.mode === 0 && [0, 0.25, 0.5, 0.75, 1].includes(config.pr)
      ? 'calibration' : 'validation';
  if (config.kind === 'gain')
    return config.rate === 48000 && config.mode === 0 && [0, 0.5, 1].includes(config.gain)
      ? 'calibration' : 'validation';
  if (config.kind === 'input-level')
    return config.rate === 48000 && config.mode === 0 && config.pr === 0.25 && [-60, -36, -12, 0].includes(config.inputDb)
      ? 'calibration' : 'validation';
  return 'validation';
}

function safeName(value) {
  return String(value).replaceAll('.', 'p').replaceAll('-', 'm').replace(/[^a-zA-Z0-9_]+/g, '_');
}

function capture(config) {
  const id = `${String(++completed).padStart(3, '0')}_${safeName(config.id)}`;
  const dir = path.join(rawRoot, id);
  fs.mkdirSync(dir, { recursive: true });
  const amplitude = 10 ** (config.inputDb / 20);
  const signal = config.kind === 'impulse' ? 'impulse' : config.kind === 'dualtone' ? 'dualtone' : 'sine';
  const command = [
    '--capture', plugin, dir,
    '--rate', String(config.rate), '--block', String(blockSize),
    '--seconds', String(durationSeconds), '--signal', signal,
    '--freq', String(config.frequency ?? 1000), '--amp', String(amplitude),
  ];
  if (config.kind !== 'factory') command.push(
    '--set', `Peak Reduct=${config.pr ?? 0}`,
    '--set', `Gain=${config.gain ?? 0.5}`,
    '--set', `Comp/Limit=${config.mode ?? 0}`,
    '--set', 'Emphasis=1', '--set', 'Mix=1', '--set', 'Power=1', '--set', 'Master Bypass=0',
  );
  if (signal === 'dualtone') command.push('--tonefreq', String(config.secondFrequency));
  const output = run(host, command);
  const stem = `${Math.round(config.rate)}Hz_${signal}_${blockSize}blk`;
  const summaryPath = path.join(dir, `summary_${stem}.txt`);
  const parameterPath = path.join(dir, 'parameters.txt');
  const summary = parseSummary(fs.readFileSync(summaryPath, 'utf8'));
  const parameters = parseParameters(fs.readFileSync(parameterPath, 'utf8'));
  const dryPath = path.join(dir, 'wav', `dry_${stem}.wav`);
  const wetPath = path.join(dir, 'wav', `wet_${stem}.wav`);
  const row = {
    id,
    kind: config.kind,
    split: normalizedSplit(config),
    sampleRate: config.rate,
    blockSize,
    mode: config.kind === 'factory' ? parameters['Comp/Limit']?.text : modes[config.mode ?? 0].name,
    modeValue: config.kind === 'factory' ? parameters['Comp/Limit']?.normalized : (config.mode ?? 0),
    peakReductionNormalized: config.kind === 'factory' ? parameters['Peak Reduct']?.normalized : (config.pr ?? 0),
    peakReductionDisplay: parameters['Peak Reduct']?.text ?? '',
    gainNormalized: config.kind === 'factory' ? parameters.Gain?.normalized : (config.gain ?? 0.5),
    gainDisplay: parameters.Gain?.text ?? '',
    emphasisDisplay: parameters.Emphasis?.text ?? '',
    inputDbfs: config.inputDb,
    frequencyHz: config.frequency ?? null,
    secondFrequencyHz: config.secondFrequency ?? null,
    inputAmplitude: amplitude,
    reportedLatencySamples: Number(summary.host_reported_latency_samples),
    parameterState: Object.fromEntries(['Comp/Limit', 'Emphasis', 'Gain', 'Master Bypass', 'Mix', 'Peak Reduct', 'Power']
      .map((key) => [key, parameters[key] ?? null])),
  };
  if (config.kind === 'impulse') Object.assign(row, measureImpulse(wetPath, config.rate));
  else if (config.kind === 'dualtone') Object.assign(row, measureDualTone(dryPath, wetPath, config.frequency, config.secondFrequency, row.reportedLatencySamples));
  else {
    Object.assign(row, measureTone(dryPath, wetPath, config.frequency ?? 1000, row.reportedLatencySamples));
    if (config.kind === 'memory')
      row.memoryWindows = [0.5, 1.5, 2.5, 3.0, 3.4].map((windowStartSeconds) => ({
        ...measureTone(dryPath, wetPath, config.frequency, row.reportedLatencySamples, windowStartSeconds),
        windowStartSeconds,
        windowSeconds: 1,
      }));
  }
  row.reportedProcessingWasInvoked = output.includes('INSTANCE_CREATED;') && output.includes('CAPTURE_DONE');
  fs.rmSync(dir, { recursive: true, force: true });
  if (completed % 20 === 0 || completed === totalCases)
    console.log(`[${completed}/${totalCases}] ${row.kind}: ${row.sampleRate} Hz, ${row.mode}, PR=${row.peakReductionNormalized}, Gain=${row.gainNormalized}, input=${row.inputDbfs} dBFS, f=${row.frequencyHz ?? 'impulse'} Hz`);
  return row;
}

function campaignCases() {
  const result = [];
  result.push({ id: 'factory_default_state', kind: 'factory', rate: 48000, mode: 0, inputDb: -20, frequency: 1000 });
  for (const rate of sampleRates)
    result.push({ id: `impulse_${rate}`, kind: 'impulse', rate, mode: 0, pr: 0, gain: 0.5, inputDb: -20 });
  for (const rate of sampleRates)
    for (const mode of modes)
      for (const pr of [0, 0.25])
        for (const frequency of frequencies)
          result.push({ id: `freq_${rate}_${mode.name}_${pr}_${frequency}`, kind: 'frequency', rate, mode: mode.value, pr, gain: 0.5, inputDb: -30, frequency });
  for (const gain of steps)
    result.push({ id: `gain_${gain}`, kind: 'gain', rate: 48000, mode: 0, pr: 0, gain, inputDb: -30, frequency: 1000 });
  for (const mode of modes)
    for (const pr of steps)
      result.push({ id: `pr_${mode.name}_${pr}`, kind: 'peak-reduction', rate: 48000, mode: mode.value, pr, gain: 0.5, inputDb: -12, frequency: 1000 });
  for (const pr of [0, 0.25])
    for (const inputDb of inputLevelsDb)
      result.push({ id: `input_${pr}_${inputDb}`, kind: 'input-level', rate: 48000, mode: 0, pr, gain: 0.5, inputDb, frequency: 1000 });
  for (const mode of modes)
    for (const pr of [0, 0.25])
      result.push({ id: `dualtone_${mode.name}_${pr}`, kind: 'dualtone', rate: 48000, mode: mode.value, pr, gain: 0.5, inputDb: -18, frequency: 1000, secondFrequency: 1100 });
  result.push({ id: 'memory_pr025_m12', kind: 'memory', rate: 48000, mode: 0, pr: 0.25, gain: 0.5, inputDb: -12, frequency: 1000 });
  return result;
}

function csvEscape(value) {
  if (value === null || value === undefined) return '';
  const text = typeof value === 'object' ? JSON.stringify(value) : String(value);
  return /[",\r\n]/.test(text) ? `"${text.replaceAll('"', '""')}"` : text;
}

function writeCsv(file, records, columns) {
  const lines = [columns.join(',')];
  for (const record of records) lines.push(columns.map((column) => csvEscape(record[column])).join(','));
  fs.writeFileSync(file, `${lines.join('\n')}\n`);
}

function airShelfDb(frequency, rate) {
  const A = 10 ** (0.5 / 40);
  const w0 = 2 * Math.PI * Math.min(8000, 0.4 * rate) / rate;
  const c = Math.cos(w0);
  const q = Math.sin(w0) * Math.sqrt(2 * A);
  const a0 = (A + 1) - (A - 1) * c + q;
  const b0 = A * ((A + 1) + (A - 1) * c + q) / a0;
  const b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0;
  const b2 = A * ((A + 1) + (A - 1) * c - q) / a0;
  const a1 = 2 * ((A - 1) - (A + 1) * c) / a0;
  const a2 = ((A + 1) - (A - 1) * c - q) / a0;
  const angle = 2 * Math.PI * frequency / rate;
  const nr = b0 + b1 * Math.cos(angle) + b2 * Math.cos(2 * angle);
  const ni = -b1 * Math.sin(angle) - b2 * Math.sin(2 * angle);
  const dr = 1 + a1 * Math.cos(angle) + a2 * Math.cos(2 * angle);
  const di = -a1 * Math.sin(angle) - a2 * Math.sin(2 * angle);
  const magnitude = Math.hypot(nr, ni) / Math.hypot(dr, di);
  return db(magnitude);
}

function esc(value) {
  return String(value).replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;').replaceAll('"', '&quot;');
}

const palette = ['#2364aa', '#ef476f', '#06a77d', '#f4a261', '#7656a7', '#1b9aaa', '#b23a48', '#6b705c', '#006d77', '#9c6644', '#5a189a', '#d00000'];

function plotSvg(title, subtitle, yLabel, yMin, yMax, series, xMode = 'linear') {
  const width = 1180, height = 720, left = 92, right = 340, top = 92, bottom = 92;
  const plotW = width - left - right, plotH = height - top - bottom;
  const xMin = xMode === 'log' ? Math.log10(20) : 0;
  const xMax = xMode === 'log' ? Math.log10(20000) : 1;
  const sx = (value) => left + ((xMode === 'log' ? Math.log10(value) : value) - xMin) / (xMax - xMin) * plotW;
  const sy = (value) => top + (yMax - value) / (yMax - yMin) * plotH;
  const xTicks = xMode === 'log' ? [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] : [0, 0.2, 0.4, 0.6, 0.8, 1];
  const yTicks = [];
  const yStep = yMax - yMin <= 5 ? 0.25 : 10;
  for (let y = Math.ceil(yMin / yStep) * yStep; y <= yMax + 1e-9; y += yStep) yTicks.push(Number(y.toFixed(4)));
  const grid = [
    ...xTicks.map((x) => `<line x1="${sx(x)}" y1="${top}" x2="${sx(x)}" y2="${top + plotH}" stroke="#d9dee5"/><text x="${sx(x)}" y="${top + plotH + 26}" text-anchor="middle" font-size="12" fill="#344054">${xMode === 'log' ? x : x.toFixed(1)}</text>`),
    ...yTicks.map((y) => `<line x1="${left}" y1="${sy(y)}" x2="${left + plotW}" y2="${sy(y)}" stroke="#d9dee5"/><text x="${left - 14}" y="${sy(y) + 4}" text-anchor="end" font-size="12" fill="#344054">${yStep < 1 ? y.toFixed(2) : y}</text>`),
  ].join('');
  const lines = series.map((s, index) => {
    const points = s.points.filter((p) => Number.isFinite(p.x) && Number.isFinite(p.y));
    const coords = points.map((p) => `${sx(p.x).toFixed(2)},${sy(Math.max(yMin, Math.min(yMax, p.y))).toFixed(2)}`).join(' ');
    const y = top + 18 + (index % 28) * 18;
    const x = left + plotW + 18;
    return `<polyline points="${coords}" fill="none" stroke="${s.color ?? palette[index % palette.length]}" stroke-width="2"/><line x1="${x}" y1="${y - 4}" x2="${x + 20}" y2="${y - 4}" stroke="${s.color ?? palette[index % palette.length]}" stroke-width="3"/><text x="${x + 28}" y="${y}" font-size="11" fill="#344054">${esc(s.label)}</text>`;
  }).join('');
  return `<?xml version="1.0" encoding="UTF-8"?>\n<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 ${width} ${height}"><rect width="100%" height="100%" fill="#fff"/><text x="${left}" y="36" font-size="24" font-weight="700" fill="#101828">${esc(title)}</text><text x="${left}" y="60" font-size="13" fill="#475467">${esc(subtitle)}</text>${grid}<rect x="${left}" y="${top}" width="${plotW}" height="${plotH}" fill="none" stroke="#667085"/><text x="${left + plotW / 2}" y="${height - 24}" text-anchor="middle" font-size="14" fill="#101828">${xMode === 'log' ? 'Frequency (Hz, log scale)' : 'Normalized control (0–1)'}</text><text transform="translate(24 ${top + plotH / 2}) rotate(-90)" text-anchor="middle" font-size="14" fill="#101828">${esc(yLabel)}</text>${lines}</svg>\n`;
}

const totalCases = 4 + frequencies.length * sampleRates.length * 2 * 2 + steps.length + steps.length * 2 + inputLevelsDb.length * 2 + 4 + 1;
let captureOutput;
try {
  captureOutput = run(host, ['--probe', plugin]);
} catch (error) {
  fail(`UADx VST3 probe failed: ${error.message}`);
}
const versionMatch = captureOutput.match(/version=([^\s|]+)/);
const classMatch = captureOutput.match(/CLASS\[0\]=([^|]+)/);
if (!versionMatch || !classMatch) fail('The host did not return plugin class and version metadata.');

const configs = campaignCases();
if (configs.length !== totalCases) fail(`Internal campaign count mismatch (${configs.length} vs ${totalCases}).`);
console.log(`UADx Silver ${versionMatch[1]}: ${totalCases} captures; host-reported latency and PCM analysis enabled.`);
for (const config of configs) {
  try {
    rows.push(capture(config));
  } catch (error) {
    fail(`Capture ${config.id} failed after ${completed}/${totalCases}: ${error.message}`);
  }
}

fs.rmSync(rawRoot, { recursive: true, force: true });

const frequencyRows = rows.filter((row) => row.kind === 'frequency');
const responseGroups = new Map();
for (const row of frequencyRows) {
  const key = `${row.sampleRate}|${row.mode}|${row.peakReductionNormalized}|${row.gainNormalized}|${row.inputDbfs}`;
  if (!responseGroups.has(key)) responseGroups.set(key, []);
  responseGroups.get(key).push(row);
}
const responseRows = [];
for (const group of responseGroups.values()) {
  const reference = group.find((row) => row.frequencyHz === 1000)?.fundamentalGainDb;
  for (const row of group) responseRows.push({ ...row, relativeTo1kDb: Number.isFinite(reference) ? row.fundamentalGainDb - reference : null });
}

const columns = [
  'id', 'kind', 'split', 'sampleRate', 'blockSize', 'mode', 'modeValue',
  'peakReductionNormalized', 'peakReductionDisplay', 'gainNormalized', 'gainDisplay',
  'inputDbfs', 'frequencyHz', 'secondFrequencyHz', 'inputAmplitude',
  'reportedLatencySamples', 'firstArrivalSamples', 'impulsePeakDelaySamples', 'impulsePeakAmplitude',
  'fundamentalGainDb', 'fundamental1GainDb', 'fundamental2GainDb', 'h2Dbc', 'h3Dbc', 'h4Dbc',
  'h5Dbc', 'h6Dbc', 'h7Dbc', 'h8Dbc', 'h9Dbc', 'h10Dbc', 'thdDb', 'thdnDb', 'rmsGainDb',
  'wetRmsDbfs', 'wetPeakDbfs', 'dcOffset', 'nullRmsDbfs', 'processingActive', 'aliasProducts', 'intermodProducts', 'memoryWindows',
];
const flatRows = rows.map((row) => ({
  ...row,
  ...row.harmonicsDbc,
  aliasProducts: row.aliasProducts ?? '',
  intermodProducts: row.intermodProducts ?? '',
  memoryWindows: row.memoryWindows ?? '',
}));
writeCsv(path.join(outputDir, 'silver-campaign.csv'), flatRows, columns);
writeCsv(path.join(outputDir, 'frequency-response.csv'), responseRows, [
  'id', 'split', 'sampleRate', 'mode', 'peakReductionNormalized', 'peakReductionDisplay',
  'gainNormalized', 'inputDbfs', 'frequencyHz', 'fundamentalGainDb', 'relativeTo1kDb',
  'h2Dbc', 'h3Dbc', 'thdDb', 'thdnDb', 'wetPeakDbfs', 'reportedLatencySamples', 'aliasProducts',
]);

const calibrationFrequencies = frequencyRows.filter((row) => row.sampleRate === 48000 && row.mode === 'Compress' && row.peakReductionNormalized === 0.25);
const responseSeries = [...responseGroups.entries()].map(([key, group], index) => {
  const [rate, mode, pr] = key.split('|');
  const reference = group.find((row) => row.frequencyHz === 1000)?.fundamentalGainDb ?? 0;
  return {
    label: `${rate} Hz · ${mode} · PR norm ${pr}`,
    color: palette[index % palette.length],
    points: group.sort((a, b) => a.frequencyHz - b.frequencyHz).map((row) => ({ x: row.frequencyHz, y: row.fundamentalGainDb - reference })),
  };
});
const airPoints = frequencies.map((frequency) => ({ x: frequency, y: airShelfDb(frequency, 48000) - airShelfDb(1000, 48000) }));
responseSeries.push({ label: 'Stage157 nominal shelf only (not Silver)', color: '#111827', points: airPoints });
fs.writeFileSync(path.join(outputDir, 'frequency-response.svg'), plotSvg(
  'UADx LA-2A Silver · PR0/25 frequency response',
  'Measured direct from the licensed VST3 at −30 dBFS; curves normalized to 1 kHz. Black line is the Stage157 shelf transfer function only.',
  'Relative output level (dB vs 1 kHz)', -1, 1.5, responseSeries, 'log'));

const prRows = rows.filter((row) => row.kind === 'peak-reduction' && row.inputDbfs === -12 && row.gainNormalized === 0.5);
const harmonicSeries = [];
for (const mode of ['Compress', 'Limit']) {
  for (const harmonic of [2, 3, 4, 5, 6, 7, 8, 9, 10]) {
    const points = prRows.filter((row) => row.mode === mode && Number.isFinite(row.harmonicsDbc?.[`h${harmonic}Dbc`]))
      .sort((a, b) => a.peakReductionNormalized - b.peakReductionNormalized)
      .map((row) => ({ x: row.peakReductionNormalized, y: row.harmonicsDbc[`h${harmonic}Dbc`] }));
    harmonicSeries.push({ label: `${mode} H${harmonic}`, points });
  }
}
fs.writeFileSync(path.join(outputDir, 'harmonic-spectrum.svg'), plotSvg(
  'UADx LA-2A Silver · harmonic spectrum vs Peak Reduction',
  '1 kHz, −12 dBFS, Gain normalized 0.5; each component is relative to the measured fundamental. The split is declared before DSP fitting.',
  'Harmonic level (dBc)', -120, 0, harmonicSeries, 'linear'));

const gainRows = rows.filter((row) => row.kind === 'gain').sort((a, b) => a.gainNormalized - b.gainNormalized);
const inputRows = rows.filter((row) => row.kind === 'input-level' && row.peakReductionNormalized === 0.25).sort((a, b) => a.inputDbfs - b.inputDbfs);
const transferSeries = [
  { label: 'Gain sweep · output fundamental gain', color: '#2364aa', points: gainRows.map((row) => ({ x: row.gainNormalized, y: row.fundamentalGainDb })) },
  { label: 'Gain sweep · THD', color: '#ef476f', points: gainRows.map((row) => ({ x: row.gainNormalized, y: row.thdDb })) },
];
fs.writeFileSync(path.join(outputDir, 'gain-saturation.svg'), plotSvg(
  'UADx LA-2A Silver · Gain control and distortion',
  'PR normalized 0, 1 kHz and −30 dBFS input; same-condition input-level sweep is preserved in the CSV.',
  'dB', -120, 30, transferSeries, 'linear'));

const gitResult = spawnSync('git', ['rev-parse', 'HEAD'], { cwd: repo, encoding: 'utf8', windowsHide: true });
const manifest = {
  schema: 'apex.uadx-silver-campaign/1',
  capturedAtUtc: new Date().toISOString(),
  repositoryCommit: gitResult.status === 0 ? gitResult.stdout.trim() : null,
  plugin: {
    class: classMatch[1].trim(),
    version: versionMatch[1],
    bundlePath: plugin,
    binaryPath: binary,
    sha256: sha256(binary),
    authorization: 'Verified locally with iLok License Manager auths; no license identifiers or secrets recorded.',
  },
  host: { executableSha256: sha256(host), framework: 'JUCE VST3 host', offline: true, reportedLatencyInstrumented: true },
  factoryState: rows.find((row) => row.kind === 'factory')?.parameterState ?? null,
    capture: {
    sampleRates,
    modes: modes.map((mode) => mode.name),
    frequencyGridHz: frequencies,
    peakReductionNormalizedGrid: steps,
    gainNormalizedGrid: steps,
    inputLevelGridDbfs: inputLevelsDb,
    blockSize,
    toneDurationSeconds: durationSeconds,
    analysisWindow: { dryStartSeconds: 3, wetStartSeconds: 'dryStart + reportedLatency / sampleRate', durationSeconds: 1 },
    memoryProbe: { kind: 'continuous_sine', frequencyHz: 1000, inputDbfs: -12, peakReductionNormalized: 0.25, gainNormalized: 0.5, alignedWindowsStartSeconds: [0.5, 1.5, 2.5, 3.0, 3.4], windowDurationSeconds: 1 },
    floatFormat: 'IEEE float32 PCM',
    rawWavsRetained: false,
    assertion: 'Factory and tone cases record host-reported latency, parameter readbacks and active-processing/null metrics; impulse cases record measured output energy and peak delay.',
    calibrationSplit: 'Predeclared sparse anchor subset; all other frequency, mode, rate, intermediate-control and crossed-level rows are held-out validation. No parameter fitting is performed by this script.',
  },
  cases: rows,
};
fs.writeFileSync(path.join(outputDir, 'silver-campaign.json'), `${JSON.stringify(manifest, null, 2)}\n`);
console.log(`Completed ${rows.length} captures. Numeric evidence and SVG plots: ${outputDir}`);
