# Stage 182 — Direct UADx LA-2A Silver calibration

**Status:** real-reference capture and opt-in Stage180 comparison completed. No APEX DSP change is promoted. Stage180 remains the rollback/reference candidate.

## Reference and host verification

- Host OS: Windows 11 x64, build 10.0.26200; machine registry identifies the Lenovo Legion Go.
- Directly loaded VST3: `UADx LA-2A Silver Compressor`, VST3 UID `VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b`, version **1.3.16**.
- VST3 processor SHA-256: `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783` (11,493,672 bytes). The PE version-resource fields are blank; the version above is the VST3 class metadata returned by the host.
- Current `iloktool auths` reports **Teletronix LA-2A Leveler Collection — Authorized** in the local LicenseDb. No serial numbers, license files, or credentials are recorded here.
- Fresh JUCE-host probe discovered one class, instantiated 2,088 parameters, and negotiated stereo input/output. A fresh default-state render changed the audio: wet/dry RMS ratio 1.9077, dry/wet correlation 0.4016, fundamental gain +5.61 dB, H2 −55.08 dBc, and H3 −69.50 dBc. This rejects silent passthrough for the measured capture path.
- The no-state-load factory readbacks were: `Peak Reduct` normalized `0.277466`, display `25`; `Gain` normalized `0.321869`, display `30`; `Comp/Limit` `0 / Comp`; `Emphasis` `1 / 0`; `Meter` `0.5 / GR`; `Mix` `1 / 100`; `Power` `1 / On`; `Master Bypass` `0 / Off`.
- **REA availability:** REA Portable files are present; the bundled `rea` script reports 6.10.1 when invoked through its Node entry point. Its shell shim references a missing `.bin/rea` launcher. The registered REA Audio add-on / Universal Host is **absent** on this checkout, so reference audio was captured in the freshly built `ApexVst3Lab` JUCE host. The licensed Silver itself was not substituted or simulated.

The local host was built from the checked-out source and its fixture test passed:

```powershell
cmake -S tools/apex-vst3-lab -B build-apex-vst3-lab -G "Visual Studio 18 2026" -A x64
cmake --build build-apex-vst3-lab --config Release --parallel 4
ctest --test-dir build-apex-vst3-lab -C Release --output-on-failure
```

CTest: **1/1 passed**. The host now records `AudioProcessor::getLatencySamples()` and can generate a deterministic two-tone input for IMD analysis.

## Latency and factory processing

| Sample rate | Silver latency reported by host | Impulse peak delay measured | First significant impulse energy |
|---:|---:|---:|---:|
| 44.1 kHz | 87 samples | 87 samples | 50 samples |
| 48 kHz | 87 samples | 87 samples | 50 samples |
| 96 kHz | 119 samples | 119 samples | 80 samples |

Latency is the reported/main impulse peak, not the first nonzero impulse-response sample. The latter precedes the peak because the impulse response has a leading spread. These measurements agree with the prior Stage116 capture.

The Stage176 APEX wrapper adds 24 samples to the accepted core latency in reference mode (111 samples at 44.1/48 kHz; 143 at 96 kHz) and keeps the zero-latency path at 0. This is the wrapper/host latency contract, not a Silver latency measurement; the Windows integration gate is linked below.

## Reproduction matrix

`tools/apex-vst3-lab/silver-campaign.mjs` captured **340** real-plugin renders into IEEE float32 PCM, analyzed them, and deleted the temporary WAVs after measurement. The numeric results are in `evidence/stage182-final/silver-campaign.json` and `.csv`; frequency response, harmonic spectrum, and gain/color plots are adjacent SVGs.

- 23 frequencies from 20 Hz through 20 kHz; 44.1, 48, and 96 kHz; Compress and Limit; PR normalized 0 and 0.25.
- Independent normalized Gain sweep 0–1 by 0.1 at PR0.
- Independent normalized Peak Reduction sweep 0–1 by 0.1 in both modes.
- Independent input-level sweep −60 to 0 dBFS by 6 dB at PR0 and PR0.25.
- Two-tone 1 kHz + 1.1 kHz captures for both modes at PR0 and PR0.25.
- Factory-default capture and three impulse-rate cases.
- Calibration/validation labels were assigned before fitting: 13 calibration rows and 327 held-out rows. No coefficients were fitted by the campaign.
- Analysis uses a one-second window at dry time 3–4 s and wet time shifted by the host-reported latency. A separate five-window memory probe captures early-to-late drift.

### Parameter normalization and historical anchor

The archived “PR25” calibration uses **normalized Peak Reduction `0.25`**, which this Silver reports as display `22`. It is not the same as the factory knob display `25` (`0.277466`). The corresponding Silver `Gain=0.5` reads display `50`; its low-level PR0 fundamental gain is approximately **+14.50 dB**, matching the APEX `Gain +14.5 dB` comparison point. Normalized plugin values and displayed knob values are both retained in the CSV.

At 48 kHz, 1 kHz, input −12 dBFS, PR normalized 0.25, Gain normalized 0.5, Compress, and latency-aligned analysis:

| Metric | Historical Silver | Fresh Silver, 0.5–1.5 s | Fresh Silver, 3–4 s | APEX Stage157 | Stage176 integrated |
|---|---:|---:|---:|---:|---:|
| Fundamental gain | +13.82 dB | +13.832 dB | +13.770 dB | +13.779 dB | +13.779 dB |
| H2 | −57.27 dBc | −57.531 dBc | −56.446 dBc | −54.577 dBc | −54.577 dBc |
| H3 | −39.40 dBc | −39.336 dBc | −39.623 dBc | −39.195 dBc | −39.195 dBc |

The early aligned window reproduces the historical anchor closely (H2 differs by about 0.26 dB); the late window has H2 about 0.82 dB higher. Two additional bit-identical host renders at 1 kHz, −6 dBFS, PR normalized 0.25, Gain normalized 0.5 reproduce the same window-dependent curve: H2 moves from −65.361 dBc at 0.5–1.5 s to −88.495 dBc at 3–4 s, while H3 moves from −25.836 to −26.317 dBc. The repeatability hashes and window measurements are in `pr025-m6-repeatability.json`/`.csv`. This is measured time dependence; it does not establish an internal circuit topology.

The crossed Gain, PR, and input-level sweeps establish observable color dependence on those controls and signal level. They do **not** uniquely establish whether the physical color stage is before or after gain reduction or the Gain control; no internal topology is inferred from these output-only tests.

At the historical 1 kHz anchor, Stage157/Stage176 fundamental is within 0.01 dB of the fresh late Silver result, but APEX H2 is about **1.87 dB higher** and H3 about **0.43 dB higher**. The Stage176 residual is inactive at Gain 14.5 dB, so both APEX candidates are equal here.

## Color, frequency response, and residual policy

The installed Silver shows active color at PR minimum. At normalized Gain 0.5 and PR0, its measured THD changes from roughly −62.2 dB at −30 dBFS to −15.0 dB at −6 dBFS. At −6 dBFS, Silver H2/H3 are −28.719/−15.325 dBc; Stage157/Stage176 give −29.669/−18.254 dBc. Thus the APEX path is active and broadly close at this case, while H3 remains about 2.93 dB low. At current HEAD, `OptoParameters::colorEnabled` defaults true and `ApexOptoLevelerProcessor` initializes `opto.color` to on. This supersedes the Color-off-default note in the historical Stage126.1 snapshot; no IDs or UI controls were changed in Stage182.

At PR0, Gain +14.5 dB, −30 dBFS, 48 kHz, measured level relative to 1 kHz is:

| Frequency | Silver | Stage157/Stage176 | APEX minus Silver |
|---:|---:|---:|---:|
| 8 kHz | +0.145 dB | +0.250 dB | +0.104 dB |
| 10 kHz | +0.235 dB | +0.379 dB | +0.143 dB |
| 16 kHz | +0.617 dB | +0.494 dB | −0.123 dB |
| 20 kHz | +0.807 dB | +0.500 dB | −0.307 dB |

The current Stage157 Air-enabled output differs from Silver by +0.104 dB at 8 kHz, +0.143 dB at 10 kHz, −0.123 dB at 16 kHz, and −0.307 dB at 20 kHz. This measures the current candidate fit; it does not isolate the Air shelf’s benefit versus a fresh Stage143/no-Air render. The measured candidate does not reproduce the Silver’s full top-octave slope, so no fixed shelf retune is promoted from this one level/rate. The separate sample-rate and mode sweeps are available in the evidence files.

At PR normalized 0.25, input −6 dBFS and Gain +14.5 dB, the late aligned Silver H2 is −88.5 dBc versus Stage157 H2 −30.55 dBc; two fresh Silver instances produce bit-identical float WAVs. Silver H2 is −65.36 dBc in the first aligned second and falls through −85 dBc by the second second, while H3 stays near −26 dBc. This pronounced cancellation is a real, time-dependent measured point, but it is not a stable single-number target for fitting a static color stage. At the adjacent PR0/−6 dBFS case, the APEX candidate H3 is about 2.93 dB below Silver.

The Stage176 8×, 193-coefficient residual with a 24-sample alignment and smooth Gain activation (16–22 dB) does **not** show a robust improvement across crossed input/PR cases:

- It changes nothing at low output levels even at high Gain.
- At PR0, −12 dBFS and Gain 19 dB, the residual lowers H2 by 3.61 dB but also lowers the fundamental by 2.44 dB and raises H3 by 1.78 dB versus Stage157.
- At PR0.25, −12 dBFS and Gain 19 dB, H2 moves closer to Silver, but H1 is 1.35 dB low, H3 is 5.57 dB high, and THD is 5.51 dB high.
- At Gain 22 dB, the residual suppresses H2 by roughly 33–38 dB relative to Stage157, leaving it about 39–44 dB below Silver, and reduces the fundamental by about 5–6.5 dB in the measured −12/−6 dBFS cases. H3 remains high.

These crossed results do not justify the present Gain-only activation as a general Silver color model. Stage176 stays an opt-in experiment; the clean baseline, optical detector, parameter IDs, automation, project compatibility, and latency contracts remain untouched. No single-frequency correction was promoted.

## Current release and listening status

- Stage180 integrated Windows workflow run [`47591292528`](https://github.com/1993velezpadilla-source/apex/actions/runs/47591292528): **success**.
- Latest Windows build/tests on the Stage181 head `9ba63b6`: [`47597013165`](https://github.com/1993velezpadilla-source/apex/actions/runs/47597013165) **success**; compressor integration [`47597013160`](https://github.com/1993velezpadilla-source/apex/actions/runs/47597013160) **success**; repository checks [`47597013198`](https://github.com/1993velezpadilla-source/apex/actions/runs/47597013198) **success**.
- Stage181 listening-kit workflow [`47597008890`](https://github.com/1993velezpadilla-source/apex/actions/runs/47597008890): **success**. Its offline renderer was used for these synthetic Stage157/Stage176 comparisons; the kit’s public recording was not treated as authorized vocal material.
- The new comparison is synthetic only. No authorized dry vocal recordings or human ABX participant were available, so male/female vocals, rap, singing, breaths, sibilance, transients, loudness-matched blind trials, LUFS, and true-peak comparisons remain unmeasured.
- Stage182 did not modify APEX DSP. Existing Stage180 remains the rollback/reference. Existing Windows suite results remain relevant, but this stage does not claim fresh sanitizer, audio-callback-allocation, complete-plugin CPU, Android, or human ABX certification.

## Files and reproducible commands

- `tools/apex-vst3-lab/main.cpp` — host-reported latency, dual-tone stimulus, float32 WAV capture.
- `tools/apex-vst3-lab/silver-campaign.mjs` — direct Silver grid, metrics, and SVG generation.
- `tools/apex-vst3-lab/compare-stage180-silver.mjs` — paired direct Silver / Stage157 / Stage176 comparison; Gain mapping is interpolated from the independent low-level PR0 sweep.
- `tools/apex-vst3-lab/verify-silver-pr25-cancellation.mjs` — two bit-identical repeat captures across aligned memory windows.
- `tools/apex-analysis/fingerprint.mjs` — optional `--window-start` and `--window-seconds`; defaults preserve previous behavior.

```powershell
node tools/apex-vst3-lab/silver-campaign.mjs --out work/stage182-reproduction
node tools/apex-vst3-lab/verify-silver-pr25-cancellation.mjs PATH_TO_APEX_VST3_LAB PATH_TO_UADX_BUNDLE work/stage182-repeatability
node tools/apex-vst3-lab/compare-stage180-silver.mjs --apex-audition PATH_TO_STAGE181_OPTO_AUDITION_EXE --campaign research/la2a-silver/evidence/stage182-final/silver-campaign.json --out work/stage182-comparison
```

No proprietary UADx binary, license data, vocal recording, or generated WAV render is included in the evidence commit.
