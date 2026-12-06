# CHATGPT Handoff - APEX Opto 2A Silver

Updated 2026-12-04, Stage 126.1.

## State

- Branch `research/stage116-la2a-silver-rea-bridge`, repo
  `1993velezpadilla-source/apex`.
- Stage 126 baseline commits: `eea1402`, `9a0d609`, `b5aee2d`.
- Stage 126.1 corrected the measurement lab and Color model. Read
  `CURRENT_STATE.md`, `FINAL_SONIC_QUALIFICATION.md` and
  `evidence/stage126_1/summary.json` first. Do not trust Stage 126 H2 values
  measured from 24-bit WAVs.

## Key corrected numbers

- Silver PR0 1 kHz -6 dBFS H2 is `-28.72 dB`, not `-35.10`; H3 `-15.32`.
- Silver PR0 1 kHz -12 dBFS H2 is `-57.95 dB`, not `-77.91`; H3 `-38.72`.
- APEX Stage 126.1: PR0 -6 H2 `-29.67`, H3 `-18.26`; PR0 -12 H2 `-58.01`,
  H3 `-38.20`; PR0.5 H2 `-50.96`; PR1 Limit H2 `-37.67`; H3 `-52.24`.
- Static/dynamic optical baseline preserved: `0.112/0.492 dB`, recgate
  Color-off `-20.13 dB`, latency `87/87/119`, zero monitoring latency `0`.
- Color-on 1 kHz null: PR0 -12 `-32.47`, PR0 -6 `-21.05`, PR0.5 `-28.60`,
  PR1 Limit `-21.45`. PR1 Limit recgate improved to `-15.25`; do not trade the
  Color-off baseline for it.
- Performance: Color off `53.5 ns/sample`, Color on `94.6 ns/sample`, zero
  overruns.

## Tools

- `ApexVst3Lab` writes float32 WAV and preserves >0 dBFS.
- `opto-wav-compare` writes float32 and accepts float/PCM.
- `fingerprint.mjs` reports float/PCM, channels, peak/RMS/DC, clipping,
  Nyquist, latency alignment, H2-H15 phase.
- Synthetic validation peak `3.505 dBFS`, H2 `-40.00`, H3 `-46.02`.

## Do next

1. Record CI on the Stage 126.1 push; do not declare FULL GREEN before all gates.
2. Authorized-vocal ABX, Android ARM64, like-for-like complete-plugin CPU remain
   pending. Never fabricate listening or hardware results.
3. Only targeted follow-up: low/high-frequency H3 interaction, H2 cancellation near
   -9 dBFS, H4-H7 at extreme Limit, Color-on recgate envelope/timing.
4. Avoid more generic REA wrapper/string work; no actionable DSP constant found.
