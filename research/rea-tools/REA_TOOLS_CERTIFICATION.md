# REA Tools Windows certification

Status: **AMBER Ã¢â‚¬â€ real execution is verified; APEX-vs-Silver has measured differences; NOT FULL GREEN.**
This report certifies the REA tool integration and its measured outputs. It does
**not** claim PCM identity, factory-preset identity, or commercial equivalence
between APEX Opto and UADx LA-2A Silver.

- Date: 2026-12-06 (local), 2026-12-07 UTC
- Host: Windows 11 x64 (`Windows-11-10.0.26300-SP0`), MSVC 14.51
- Portable root: `C:\APEX_WORK\rea-portable\root\kindria-rea-portable`
- Branch: `research/stage116-la2a-silver-rea-bridge`
- Machine-readable summary: [`evidence/certification-summary.json`](evidence/certification-summary.json)

## 1. Verdict

| Gate | Result |
|---|---|
| REA tools execute on Windows with the packaged runtimes | PASS |
| Launcher (`bin\rea.exe`) dispatches Node, Python, and extensions | PASS |
| Real Windows VST3 host-check (Silver) | PASS Ã¢â‚¬â€ 4 captures, 2 real VST3 checks, latency 87 |
| Real eq campaign, 44.1 + 48 kHz | PASS Ã¢â‚¬â€ 6 captures |
| Real all-profile campaign, 44.1 + 48 kHz | PASS Ã¢â‚¬â€ 18 captures |
| Real native host suite, 48 kHz | PASS Ã¢â‚¬â€ 9/9 captures, parameter readback verified |
| Selftest matrix | PASS Ã¢â‚¬â€ 308/308 checks across 11 suites |
| Native suite and parameter-contract tests are synthetic | Explicitly labeled; no VST3 claimed |
| APEX vs Silver measurement | **DIFFERENCES MEASURED** Ã¢â‚¬â€ see section 5 |
| Vocal ABX / preference | **NOT RUN** Ã¢â‚¬â€ no authorized dry stems |
| APEX/Silver equivalence | **NOT CLAIMED** |

The tooling is usable. The comparison is not green: H2 at the loudest harmonic
probe, the low-frequency/20 kHz response at the `-6` response probe, and the
release timing require DSP work before any equivalence claim.

## 2. Components and hashes

| Component | Version | SHA-256 |
|---|---|---|
| `bin\rea.exe` | launcher built from `rea-launcher.c` | `e82494eaa5011435df048d7282a868b798794eb815c11108f98205e2673439d6` |
| Node | v24.22.3 | `86fc4785327db5f5c7558dc6156c543b433c313e813a222e088086222ab4afa6` |
| Python | 3.12.1 embeddable | `cfd05f0ad320310c4891a5fd297ec96e25f4a23fe64f3fb06df67004198c4ab5` |
| `pip.pyz` | bundled bootstrap | `be510f6d23d345eeabdd3eec2599a3ca2df3cbc98c4afbe2631561ca12e744d7` |
| `rea-native-host.exe` | commit `a4bb1cbf1795638fb37926470ac774663e4b1262` | `04e7d24f913771e1f7be3b5975c552f12a80da55e4b12e0f6aca920badb9955d` |
| REA v0.9 source | 58/58 manifest entries verified | manifest `fcde30a65a37f80758ee8d2c69a8469aa32200eda1f326c267b353ba031c8590` |
| REA v0.10 candidate | 5 pinned files verified | no upstream manifest |
| Silver inner binary | `uaudio_teletronix_la-2a_silver.vst3` | `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783` |
| APEX renderer | `opto-audition.exe` | `393a1ed6e1083361e8c9d132971334ca19c1b10c7af6a42b9a0d64beed6055ce` |

Python packages: pedalboard 0.9.23, numpy 2.3.5, soundfile 0.13.1.
The host manifest says `compiled-only; consult reference evidence`; the
project's reference evidence was reviewed separately.

## 3. Compatibility fixes

All patches are applied only to the active integration copy. `source-v0.9` is
pristine. Full hashes and reasons: [`../../tools/rea-tools/PATCHES.md`](../../tools/rea-tools/PATCHES.md).

1. **Pedalboard cannot load a `.vst3` bundle directory.** On Windows the plugin
   is a directory; `pb.load_plugin(bundle)` fails with a scan error. The patched
   renderer resolves the single inner `Contents/x86_64-win/*.vst3` before loading.
   The evidence manifest still hashes the whole bundle.
2. **UADx writes timer diagnostics to stdout after JSON.** The suite parser now
   decodes the first JSON object and ignores trailing `General@info` /
   `UAPW@info` lines.
3. **Bundled Node path.** On Windows the runtime is
   `runtime/node-win-x64/node.exe`; the campaign adapter now prefers it and falls
   back to `runtime/node/bin/node`.
4. **Windows VST3 is a directory for test hashing.** The host-check and campaign
   selftests now hash bundles recursively instead of assuming a file.
5. **Platform-specific selftest expectations.** The Windows branches now require
   real Windows VST3 verification instead of Linux-only negative-test messages.

## 4. Test matrix

Final run from the active portable folder. Logs and result JSON are in
[`evidence/selftests/`](evidence/selftests/).

| Suite | Result | Kind |
|---|---|---|
| `selftest-v01.py` | 11/11 | synthetic fixture |
| `selftest-v02.py` | 24/24 | synthetic |
| `selftest-native-suite.py` | 11/11 | synthetic adapter (no VST3) |
| `selftest-parameter-contract.py` | 15/15 | synthetic records (no VST3) |
| `selftest-render.py` | 20/20 | real Python render path |
| `selftest-probes.py` | 62/62 | real REA probes |
| `selftest-response.py` | 38/38 | real REA response |
| `selftest-suite.py` | 41/41 | real REA suite |
| `selftest-dynamics.py` | 24/24 | real REA dynamics |
| `selftest-host-check.py` | 24/24 | real Windows VST3 |
| `selftest-campaign.py` | 38/38 | real Windows VST3 campaign |
| **Total** | **308/308** | 11 suites |

Real VST3 evidence:

- Host check: 9 checks, 4 captures, `real_vst3_render_verified=true`,
  `windows_vst3_verified=true`, `complete=true`, latency 87.
  [`evidence/real-vst3/host-check.json`](evidence/real-vst3/host-check.json)
- Eq campaign: 3 captures per rate (44.1/48 kHz), `complete=true`,
  `windows_vst3_verified=true`, host report
  `ce57634ebf6fb2cba9f31094894ef5c95c12cbb79848340d72452e723ee8b32f`.
  [`evidence/real-vst3/campaign-index.json`](evidence/real-vst3/campaign-index.json)
- All-profile campaign: 9 captures per rate, 18 total, `complete=true`,
  `windows_vst3_verified=true`, host report
  `e98fb61d3fb04a0affbd5e91edf5d0229f5cc221b921b52ea97943f628977976`.
  [`evidence/real-vst3/campaign-all-index.json`](evidence/real-vst3/campaign-all-index.json)
- Native suite: 9/9 captures, 48 kHz, block 512, `UADx LA-2A Silver Compressor`,
  uid `-159212213`, reported latency 87. Probe manifest
  `bf8aef6194abd083fe48b71271e7ff9b6fe5ff3d20365232b14ae806f88e316e`.
  [`evidence/real-vst3/native-campaign.json`](evidence/real-vst3/native-campaign.json)

Parameter readback (harmonic-6 capture; full 2088-parameter snapshot in the
local evidence, compact summary in
[`evidence/real-vst3/native-parameter-summary.json`](evidence/real-vst3/native-parameter-summary.json)):

| Parameter | Initial | Final |
|---|---|---|
| Peak Reduct (index 0) | 0.2774658203125 (`25`) | 0.25 (`22`) |
| Gain (index 1) | 0.321868896484375 (`30`) | 0.5 (`50`) |

Two parameter events at sample 0; requested-vs-readback max error `0.0`.
The host reports 96,000 frames at 48 kHz for a 2 s probe; the native wet file
contains exactly the input frame count (no tail).

## 5. APEX vs Silver measurement

Method: the same 9 REA probes, 48 kHz, 2 channels. Silver was loaded with
Peak Reduct `0.25`, Gain `0.5` (normalized); APEX was rendered with Peak Reduct
`25`, Gain `14.5 dB`. Silver was analyzed with `--latency 87`; APEX impulse
latency measured 0. Silver's wet files have no tail, so an analysis-only copy
with `+87` zero samples was used; the native evidence was not modified.

Evidence: [`evidence/comparison/`](evidence/comparison/) and
`rea-analysis-48000/comparison/comparison.json` on the build machine.

### 5.1 Aggregate metrics

Exploratory tolerances: gain 1 dB, phase 10 deg, harmonic gain 1 dB,
H2/H3 6 dB, ladder gain 1 dB.

| Metric | Mean abs | Max abs | Within tolerance |
|---|---:|---:|---:|
| Response gain (54 points) | 0.279 dB | 1.561 dB | 48/54 |
| Response phase (54 points) | 7.81 deg | 34.40 deg | 39/54 |
| Harmonic fundamental gain | 0.090 dB | 0.263 dB | 6/6 |
| H2 | 14.88 dB | 41.13 dB | 4/6 |
| H3 | 7.72 dB | 11.60 dB | 2/6 |
| Level-ladder gain (8 points) | 0.102 dB | 0.490 dB | 8/8 |

### 5.2 Harmonics

Input levels are dBFS **peak**. `-36/-18/-6` peak = `-39.01/-21.01/-9.01`
dBFS RMS, so these are not directly interchangeable with other level
conventions.

| Probe | Silver gain | APEX gain | Silver THD | APEX THD | Silver H2 | APEX H2 | Silver H3 | APEX H3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| harmonic-36 | 14.494 dB | 14.498 dB | 0.0472% | 0.0372% | -67.16 dBc | -68.61 dBc | -80.45 dBc | -90.37 dBc |
| harmonic-18 | 14.488 dB | 14.485 dB | 0.3775% | 0.2950% | -48.57 dBc | -50.61 dBc | -64.93 dBc | -76.53 dBc |
| harmonic-6 | 9.757 dB | 10.020 dB | 5.156% | 7.214% | **-71.68 dBc** | **-30.55 dBc** | -26.09 dBc | -24.46 dBc |

The loudest probe is the decisive mismatch: APEX produces about 41 dB more H2
than Silver, while H3 and fundamental gain are close. At moderate and low
levels APEX is slightly *cleaner* in H3 than Silver (about 10-12 dB lower).

### 5.3 Response at the `-6` probe (worst gain/phase)

| Frequency | Delta gain | Silver gain | APEX gain | Delta phase |
|---:|---:|---:|---:|---:|
| 20 kHz | +1.561 dB | 10.923 dB | 12.484 dB | +34.40 deg |
| 160 Hz | +1.514 dB | 8.311 dB | 9.825 dB | -0.95 deg |
| 100 Hz | +1.323 dB | 8.430 dB | 9.752 dB | -1.71 deg |
| 250 Hz | +1.257 dB | 8.625 dB | 9.883 dB | -0.36 deg |
| 80 Hz | +1.141 dB | 8.580 dB | 9.720 dB | -2.16 deg |
| 12.5 kHz | +1.005 dB | 10.923 dB | 11.927 dB | +19.51 deg |

Additional phase outliers: 16 kHz `+27.34 deg`, 10 kHz `+16.04 deg`,
6.3 kHz `+10.61 deg`, 20 Hz `-8.20 deg`. APEX is above Silver across the
low-frequency shelf at this drive level and has a different high-frequency
phase trend.

### 5.4 Level ladder

| Input peak | Silver gain | APEX gain | Delta |
|---:|---:|---:|---:|
| -48 | 14.501 dB | 14.500 dB | -0.002 dB |
| -36 | 14.502 dB | 14.498 dB | -0.004 dB |
| -30 | 14.505 dB | 14.497 dB | -0.007 dB |
| -24 | 14.505 dB | 14.495 dB | -0.010 dB |
| -18 | 14.496 dB | 14.485 dB | -0.011 dB |
| -12 | 13.771 dB | 13.779 dB | +0.009 dB |
| -6 | 9.740 dB | 10.020 dB | +0.280 dB |
| -3 | 7.156 dB | 7.647 dB | +0.490 dB |

The static ladder is excellent up to -12 dBFS peak. The mismatch grows in the
top 6 dB of the ladder, consistent with the harmonic-6 H2 finding.

### 5.5 Recovery / release

1 s recovery probe:

| Transition | Silver delta | APEX delta | 50% crossing | 63.2% crossing | 90% crossing |
|---|---:|---:|---:|---:|---:|
| Attack | -4.672 dB | -4.478 dB | n/a | n/a | Silver 17.3 ms, APEX not reached |
| Release | +4.664 dB | +4.478 dB | Silver 48.4 ms / APEX 106.2 ms | 129.7 / 209.6 ms | 1218.5 / 1274.1 ms |

10 s recovery probe release crossings: 50% Silver 63.1 ms / APEX 106.3 ms;
63.2% 161.7 / 209.6 ms; 90% 1372.6 / 1274.1 ms. APEX releases later at the
start and earlier at the tail; the one-pole time constant is close but not equal.

### 5.6 Comparison conclusion

- Fundamental gain and the static level ladder are close.
- H3 is systematically lower in APEX at low/moderate levels.
- H2 at the loudest probe is the largest single discrepancy (about 41 dB).
- The `-6` response has a low-frequency shelf offset of about 1.1-1.5 dB and a
  20 kHz phase error of about 34 degrees.
- Release timing differs at the 50%/63% points, while the 90% tail is closer.

These are measured differences, not proof of a defect in either plugin. They are
blocking for any claim of 1:1 or PCM equivalence.

## 6. Performance

Source: [`evidence/performance.json`](evidence/performance.json). Startup is
included; no realtime/UI. APEX CPU was re-measured with 5 ms polling after an
initial sampling race.

| Tool | Runs | Wall median | Peak WS | CPU median | Modules at peak |
|---|---:|---:|---:|---:|---:|
| `opto-audition.exe` | 3 | 1481.6 ms | 27.7 MB | 1453.1 ms | 5 |
| native host + Silver | 3 | 2369.7 ms | 104.4 MB | 2359.4 ms | 80 |
| Node measure | 3 | 253.8 ms | 105.7 MB | 234.4 ms | 35 |
| Python host-check | 3 | 1019.3 ms | 40.1 MB | 250.0 ms | 60 |

APEX's module count of 5 is a sampling artifact for a short-lived process, not a
full load inventory. The native host log confirms loading
`uaudio_teletronix_la-2a_silver.vst3`, `uaudio_teletronix_la-2a_silver.x64.dll`,
`MSVCP140.dll`, `VCRUNTIME140.dll`, and `VCRUNTIME140_1.dll`.

## 7. Limitations

1. No authorized dry vocal stems; no ABX, preference, or voice-specific test.
2. APEX vs Silver is a measured comparison, not PCM or commercial equivalence.
3. Silver native wets have no tail; the analysis copy adds 87 zeros. This is an
   analysis method, not a claim about the plugin's internal latency.
4. Probe levels are peak dBFS; they are not interchangeable with RMS-based
   calibrations.
5. APEX module count is under-sampled; use wall/CPU/peak WS for performance.
6. The native host artifact is qualified `compiled-only`; this run exercises it
   but does not turn it into a vendor-supported release.
7. The UADx binary and native host are proprietary; they are not part of the
   public repo or CI.
8. `audio-host-check` and the real campaigns require an authorized installation.

## 8. Reproduction

```powershell
# Rebuild the overlay from pristine v0.9/v0.10 and apply the recorded patches
.\tools\rea-tools\install-rea-tools.ps1 -RunSmoke

# Run all selftests, including real Silver tests
.\tools\rea-tools\run-selftests.ps1

# Real native campaign (48 kHz, 9 probes, PR25/Gain14.5)
.\tools\rea-tools\run-native-campaign.ps1 `
  -Probes C:\APEX_WORK\rea-tools-evidence\probes-native-48000 `
  -ParameterPlan C:\APEX_WORK\rea-tools-evidence\silver-plan-peak25-gain50.json `
  -Output C:\APEX_WORK\rea-tools-evidence\native-silver-rerun

# Functional backup / verify / restore
.\tools\rea-tools\make-backup.ps1
python .\tools\rea-tools\restore-backup.py --zip <backup.zip> --destination <portable-root> --verify-only
```

Comparison regeneration is documented in the build-machine evidence README;
the analysis scripts are preserved under `tools/rea-tools/analysis/`.

## 9. Evidence index

| Path | Contents |
|---|---|
| `evidence/certification-summary.json` | All counts, hashes, comparison metrics |
| `evidence/selftests/` | 11 result JSONs and final logs |
| `evidence/real-vst3/` | Host-check, eq/all campaigns, native campaign, parameter summary |
| `evidence/comparison/comparison.json` | Full 9-case comparison, tolerances, status |
| `evidence/comparison/*.csv` | Response, harmonics, dynamics tables |
| `evidence/comparison/*.svg` | Frequency response, phase, THD, harmonics, ladder, recovery |
| `evidence/performance.json` | Wall/peak/CPU/modules |
| `evidence/SHA256SUMS.txt` | Hashes of every committed evidence file |
| `../../.github/workflows/rea-tools.yml` | CI: static evidence checks + MSVC launcher build (no proprietary plugin) |
| CI verification | [push run 47745910432](https://github.com/1993velezpadilla-source/apex/actions/runs/47745910432) PASS; [PR run 47745915369](https://github.com/1993velezpadilla-source/apex/actions/runs/47745915369) PASS |

Local evidence (not committed; large or proprietary):

- `C:\APEX_WORK\rea-tools-evidence\probes-native-48000\`
- `C:\APEX_WORK\rea-tools-evidence\native-silver-full-48000\`
- `C:\APEX_WORK\rea-tools-evidence\apex-renders-48000\`
- `C:\APEX_WORK\rea-tools-evidence\rea-analysis-48000\`
- `C:\APEX_WORK\rea-tools-evidence\campaign-silver-eq-v2\`
- `C:\APEX_WORK\rea-tools-evidence\campaign-silver-all-v2\`
- `C:\APEX_WORK\rea-tools-evidence\host-check-silver-2\`
- `C:\APEX_WORK\rea-tools-evidence\performance-final.json`

## 10. Functional backup

The local disaster-recovery ZIP is **not committed** because it contains
authorized third-party binaries.

- Path: `C:\APEX_WORK\rea-backups\kindria-rea-portable-rea-tools-20261207.zip`
- Sidecar: `...zip.sha256` (ZIP SHA-256)
- Contents: integrated `extensions/audio`, `bin`, embedded Python, Node, the
  `runtime/npm` REA CLI tree, `tools/rea-tools`, `research/rea-tools`,
  `MANIFEST.json` tree hashes, and `restore-backup.py`.
- Verified: all tree hashes and key hashes; full restore into a clean temporary
  root; restored `bin\rea.exe --version` returned `6.10.1`; restored
  `audio-host-check` completed a synthetic 44.1/48 kHz run.
- The backup omits Ghidra and unrelated evidence; it is scoped to the REA audio
  integration, not a full REA distribution.

Restore:

```powershell
python .\tools\rea-tools\restore-backup.py --zip <backup.zip> --destination <portable-root>
```

## 11. Required next work

1. Correct APEX H2 at high signal (the `harmonic-6`/upper-ladder behavior) and
   re-run the same 9-probe suite.
2. Re-check the `-6` response shelf and high-frequency phase; decide whether the
   difference is an intended voicing or an error.
3. Align the release time constant; remeasure 50%/63.2%/90% crossings.
4. Run a licensed vocal ABX/preference test before any subjective claim.
5. Re-issue this report with a new evidence hash set after DSP changes. Do not
   flip to FULL GREEN until all gates and the vocal test are complete.
