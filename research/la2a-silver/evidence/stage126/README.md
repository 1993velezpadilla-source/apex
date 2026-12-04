# Stage 126 Evidence

Final analog harmonic campaign. No raw WAVs, plugin binaries, or disassembly are
published.

- `fpsilver.json` - Silver H2-H15 fingerprint (frequencies 100/1k/5k, levels -20/-12/-6,
  PR minimum plus PR 1.0 Limit).
- `fpapex.json` - APEX Color-on fingerprint for the compared cases.
- `fpcompare.json` - Silver vs APEX H2/H3 amplitude and H3 phase comparison.

## Conclusions

- H3 is matched within 1-4 dB and about 22 degrees of phase.
- Accepted level-dependent Color bias: H2 at PR minimum -12 dBFS now -76.7 vs
  Silver -77.9 (1.2 dB); H3 within 1 dB. PR0.5 Color-on null improved to -26.99.
- Color off remains the production-calibrated default. Color on is a creative option.
- New tool: `tools/apex-analysis/fingerprint.mjs`.
