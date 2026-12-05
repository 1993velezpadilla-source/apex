import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";

function option(name, fallback) {
  const i = process.argv.indexOf(name);
  return i >= 0 ? process.argv[i + 1] : fallback;
}

function readText(file) {
  const b = fs.readFileSync(file);
  if (b[0] === 0xff && b[1] === 0xfe) return b.toString("utf16le", 2);
  if (b[0] === 0xef && b[1] === 0xbb && b[2] === 0xbf) return b.toString("utf8", 3);
  return b.toString("utf8");
}

function readJson(file) {
  return JSON.parse(readText(file));
}

function readIf(dir, name) {
  const file = path.join(dir, name);
  return fs.existsSync(file) ? readJson(file) : null;
}

const pluginPath = path.resolve(option("--plugin", "C:\\Program Files\\Common Files\\VST3\\uaudio_teletronix_la-2a_silver.vst3\\Contents\\x86_64-win\\uaudio_teletronix_la-2a_silver.vst3"));
const evidenceDir = path.resolve(option("--evidence", "C:\\APEX_WORK\\evidence\\stage116"));
const outDir = path.resolve(option("--out", "C:\\APEX_WORK\\apex-rea-bridge"));
const publishDir = option("--publish", "");

const bytes = fs.readFileSync(pluginPath);
const sha256 = crypto.createHash("sha256").update(bytes).digest("hex");

const exportsEvidence = readIf(evidenceDir, "rea_exports.json");
const analyzeEvidence = readIf(evidenceDir, "rea_analyze.json");
const sweepRules = readIf(evidenceDir, "sweep_derived.json")?.rules ?? [];
const freq = readIf(evidenceDir, "freq.json") ?? [];
const emphasis = readIf(evidenceDir, "emphasis.json") ?? [];
const sweep = readIf(evidenceDir, "sweep.json") ?? [];
const attackRelease = readIf(evidenceDir, "ar.json") ?? [];
const factory = readIf(evidenceDir, "rea_factory.json");
const coreComparison = readIf(evidenceDir, "opto_core_comparison.json");
const coreBaselineComparison = readIf(evidenceDir, "opto_core_baseline_comparison.json");
const coreEmphasis = readIf(evidenceDir, "opto_core_emphasis.json");
const coreColor = readIf(evidenceDir, "opto_core_color.json");

const latencyRuns = fs.readdirSync(evidenceDir, { withFileTypes: true })
  .filter((e) => e.isDirectory() && e.name.startsWith("latency_"))
  .sort((a, b) => a.name.localeCompare(b.name))
  .map((e) => {
    const file = path.join(evidenceDir, e.name, "wav", "latency.json");
    if (!fs.existsSync(file)) return null;
    const r = readJson(file);
    return {
      run: e.name,
      sample_rate: r.sampleRate,
      latency_samples: r.xcorr_best_lag_samples,
      latency_ms: Number(r.estimated_latency_ms.toFixed(6)),
      peak_delta_samples: r.peak_delta_samples,
      xcorr: Number(r.xcorr_best_corr.toFixed(6)),
    };
  })
  .filter(Boolean);

const captureDirs = fs.readdirSync(evidenceDir, { withFileTypes: true })
  .filter((e) => e.isDirectory())
  .map((e) => e.name)
  .sort();

fs.mkdirSync(path.join(outDir, "evidence"), { recursive: true });
for (const name of ["sweep.json", "sweep_derived.json", "sweep_table.md", "freq.json", "emphasis.json", "ar.json", "rea_factory.json", "opto_core_baseline.json", "opto_core_calibrated.json", "opto_core_baseline_comparison.json", "opto_core_comparison.json", "opto_core_emphasis.json", "opto_core_color.json"]) {
  const src = path.join(evidenceDir, name);
  if (fs.existsSync(src)) fs.copyFileSync(src, path.join(outDir, "evidence", name));
}
fs.mkdirSync(path.join(outDir, "analysis"), { recursive: true });
for (const name of ["rea_exports.json", "rea_analyze.json"]) {
  const src = path.join(evidenceDir, name);
  if (fs.existsSync(src)) {
    fs.writeFileSync(path.join(outDir, "analysis", name), JSON.stringify(readJson(src), null, 2) + "\n");
  }
}

const plugin = {
  schema: "apex.rea.target/1",
  generated_utc: new Date().toISOString(),
  name: "UADx LA-2A Silver Compressor",
  plugin_uid: "VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b",
  version: "1.3.16",
  bundle: "C:\\Program Files\\Common Files\\VST3\\uaudio_teletronix_la-2a_silver.vst3",
  binary: {
    path: pluginPath,
    sha256,
    bytes: bytes.length,
    format: "pe",
    architecture: "x86_64",
  },
  exports: exportsEvidence?.normalized_result?.exports ?? [],
};

const stage116 = {
  schema: "apex.rea.evidence/1",
  generated_utc: new Date().toISOString(),
  stage: 116,
  target_sha256: sha256,
  plugin_uid: plugin.plugin_uid,
  static_analysis: analyzeEvidence ? {
    evidence_id: analyzeEvidence.evidence_id,
    provider: analyzeEvidence.analysis_profile?.parameters?.upstream_analysis_profile?.provider
      ?? analyzeEvidence.analysis_profile?.provider
      ?? null,
    image_base: analyzeEvidence.normalized_result?.image_base ?? null,
    procedure_count: analyzeEvidence.normalized_result?.procedure_count ?? null,
    string_count: analyzeEvidence.normalized_result?.string_count ?? null,
    segment_count: analyzeEvidence.normalized_result?.segment_count ?? null,
  } : null,
  latency_runs: latencyRuns,
  sweep_rules: sweepRules,
  sweep_row_count: sweep.length,
  frequency_response: freq.map((r) => ({
    frequency_hz: r.freq,
    peak_reduction: Number(r.run.slice(2, 5)) / 100,
    applied_gain_db: Number((20 * Math.log10(r.rms_ratio_wet_over_dry)).toFixed(4)),
    thd_db: Number(r.thd_dB.toFixed(4)),
    note: "correlation field is not phase; latency is 87 samples at 48 kHz",
  })),
  emphasis: emphasis.map((r) => ({
    emphasis: Number(r.run.slice(2, 5)) / 100,
    frequency_hz: r.freq,
    applied_gain_db: Number((20 * Math.log10(r.rms_ratio_wet_over_dry)).toFixed(4)),
    thd_db: Number(r.thd_dB.toFixed(4)),
  })),
  attack_release_runs: attackRelease.length,
  attack_release: attackRelease,
  factory_parameter_registration: factory,
  opto_core: {
    comparison: coreComparison,
    baseline_comparison: coreBaselineComparison,
    emphasis: coreEmphasis,
    color: coreColor,
  },
  captures: {
    evidence_root: evidenceDir,
    directories: captureDirs,
    note: "WAV renders remain local and are not published. REA should read summaries and the local WAVs referenced by them.",
  },
};

const commands = {
  env: {
    JAVA_HOME: "C:\\APEX_WORK\\rea-tools\\jdk-25.0.5.1+2",
    GHIDRA_INSTALL_DIR: "C:\\APEX_WORK\\rea-portable\\root\\kindria-rea-portable\\runtime\\ghidra\\ghidra_12.2_PUBLIC",
    node: "C:\\APEX_WORK\\rea-tools\\node-v24.22.3-win-x64\\node.exe",
    rea_workdir: "C:\\APEX_WORK\\rea-portable\\root\\kindria-rea-portable\\runtime\\npm\\node_modules\\rea-agents",
  },
  inspect_exports: "node .\\scripts\\rea.mjs inspect-native-exports \"<target.dll>\" --json",
  analyze: "node .\\scripts\\rea.mjs analyze \"<target.dll>\" --provider ghidra --json",
  search: "node .\\scripts\\rea.mjs search \"<target.dll>\" \"<pattern>\" --provider ghidra --json",
  decompile: "node .\\scripts\\rea.mjs decompile \"<target.dll>\" --procedure \"<name>\" --provider ghidra --json",
};

fs.writeFileSync(path.join(outDir, "plugin.json"), JSON.stringify(plugin, null, 2) + "\n");
fs.writeFileSync(path.join(outDir, "stage116.json"), JSON.stringify(stage116, null, 2) + "\n");
fs.writeFileSync(path.join(outDir, "commands.json"), JSON.stringify(commands, null, 2) + "\n");

if (publishDir) {
  const publish = path.resolve(publishDir);
  fs.mkdirSync(publish, { recursive: true });
  for (const name of ["sweep.json", "sweep_derived.json", "sweep_table.md", "freq.json", "emphasis.json", "ar.json", "rea_factory.json", "opto_core_baseline.json", "opto_core_calibrated.json", "opto_core_baseline_comparison.json", "opto_core_comparison.json", "opto_core_emphasis.json", "opto_core_color.json"]) {
    const src = path.join(evidenceDir, name);
    if (fs.existsSync(src)) fs.copyFileSync(src, path.join(publish, name));
  }
  fs.writeFileSync(path.join(publish, "latency.json"), JSON.stringify({
    schema: "apex.stage116.latency/1",
    target_sha256: sha256,
    runs: latencyRuns,
  }, null, 2) + "\n");
  fs.writeFileSync(path.join(publish, "rea_static.json"), JSON.stringify({
    schema: "apex.stage116.rea-static/1",
    generated_utc: new Date().toISOString(),
    target: {
      path: pluginPath,
      sha256,
      bytes: bytes.length,
      format: "pe",
      architecture: "x86_64",
    },
    exports: exportsEvidence?.normalized_result?.exports ?? [],
    analysis: stage116.static_analysis,
    analysis_evidence_id: analyzeEvidence?.evidence_id ?? null,
    exports_evidence_id: exportsEvidence?.evidence_id ?? null,
    note: "Static counts and export identities only. No proprietary disassembly or strings are published.",
  }, null, 2) + "\n");
}

const readme = `# APEX REA Bridge

Local exchange surface between the APEX measurement harness and REA 6.10.1 + Ghidra 12.2.

## Read first

- \`plugin.json\` â€” target binary identity, SHA-256, exports.
- \`stage116.json\` â€” Stage 116 numeric evidence: latency, Peak Reduction transfer, frequency response, Emphasis, attack/release, and factory/parameter registration.
- \`commands.json\` â€” exact Windows-native REA invocation paths.

## Evidence

- \`evidence/\` â€” sanitized numeric JSON/Markdown; no proprietary binaries or WAV renders.
- \`analysis/\` â€” raw REA Evidence JSON for the target; keep local, do not publish wholesale.

## Local-only inputs

- DLL: \`${pluginPath}\`
- WAV captures: \`${evidenceDir}\\sweep\`, \`freq\`, \`emphasis\`, \`ar\`, \`latency_*\`
- Target SHA-256: \`${sha256}\`

## Rules

- Never modify the installed plugin bundle.
- Never publish the DLL, plugin audio renders, iLok data, or licenses.
- Publish only APEX-owned code, manifests, and numeric measurements.
`;

fs.writeFileSync(path.join(outDir, "README.md"), readme);

console.log(JSON.stringify({
  out: outDir,
  sha256,
  bytes: bytes.length,
  procedures: stage116.static_analysis?.procedure_count ?? null,
  strings: stage116.static_analysis?.string_count ?? null,
  latency_runs: latencyRuns.length,
  sweep_rows: sweep.length,
  attack_release_runs: attackRelease.length,
}, null, 2));
