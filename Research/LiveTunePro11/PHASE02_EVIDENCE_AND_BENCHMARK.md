# Phase 02 — Evidence audit and independent benchmark inputs

2026-12-01. Frozen Evo baseline 423c12501b25540604a76276cc98c1a6af4f190f untouched.

Recovered private Phase 01 ZIP; SHA-256 verified against the published record: 5e716f50a05369e5730c466c6b3e3e82daed48c15781e7cd51a1e297ba8bbba5. Parsed all four REA JSON records locally. Pro: 27 named exports, 24 distinct target addresses, three pairs of aliases. The visible exported entry points primarily identify factory and UI boundaries, not DSP processing. Evo: five names, two distinct target addresses; the three named workaround exports share one address, and the two VST entry names share another. Do not treat exported names as evidence of separate implementations. Pro imports: 12 libraries, 287 entries, no delay imports. PE resource inventory: one manifest, no icon groups. No new binary analysis or decompilation was performed in this session; REA executable and original Pro binary were not mounted. The prior evidence remains private.

## Independent fixtures

Run python3 Research/LiveTunePro11/pro11_fixtures.py /private/output

Four cases at both 44100 and 48000 Hz: steady off-note tone, pitch step, vibrato, voiced/unvoiced transitions. 8 mono PCM16 WAV files, 3 seconds each, 1,105,200 total frames. Two local runs produced byte-identical files and manifests. All headers and round-trip samples validated, peak maximum 9739 / 32767, no clipping. Script SHA-256 3bf14f50a8a3995966c2b03071e2b3e30f4fde2d241f9ce108dc8068d4e743be. These are input-generation checks only, not plugin DSP results.

## Next experimental gates

1. Restore authorized reference binary and REA environment; independently establish product version if possible. Use only supported, authorized inspection; do not bypass licensing or protection.
2. Capture the same synthetic inputs through licensed Windows VST3 host and independent Apex DSP, with identical tuning scale and comparable settings. Record host version, sample rate, block size, reported latency, measured latency, parameter values, and output route. Retain private captures.
3. Compare settled pitch error in cents, transition timing, vibrato transfer, voicing reacquisition, clipping and discontinuity candidates. Test 100% wet, bypass, and dry separately; a spectral sideband or abrupt sample change alone is not proof of an artifact. Add controlled parameter automation and formant-bearing voice fixtures later.
4. Test blocks 64/128/256/512 and both rates, then independent Android ARM64 output and real Pixel Fold / Volt 1 monitoring. Do not claim 1:1, zero clicks/pops, formant parity, or latency certification without actual outputs.
5. Keep baseline and main untouched; do not include any vendor binaries, source or proprietary captures in this branch.

The exact product version and reference processing boundaries are still unverified. No new APK or native DSP change in this phase.
