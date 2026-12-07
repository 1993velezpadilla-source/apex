# Stage 120 Evidence

Sanitized detector/gain-cell reconstruction evidence. No raw WAVs, plugin binaries, or
disassembly are published.

## Accepted DSP changes

- Reference mode detector lookahead: 60 samples (detector sees input 60 samples ahead
  of the delayed output path).
- Gain-cell attack stages slowed to 1.5 ms (Comp) / 1.5-2 ms (Limit) to remove
  audio-rate gain modulation.
- Limit release: slower PR 1.0 row plus a 4 s, 3% long optical tail.
- Zero-latency mode keeps a fast 0.3 ms fallback attack because it has no lookahead.

## Verified results

- Static grid: mean `0.112 dB`, max `0.492 dB` (baseline `0.114/0.487`).
- Reference latency `87/87/119`; zero-latency `0`.
- Core harness `52.46 ns/sample`; block benchmark mean `53.88 ns/sample`, zero overruns.
- Nulls (reference mode): PR 0.5 Comp sine `-23.26 dB`; PR 1.0 Limit sine `-27.13 dB`
  (Color on `-29.14`); PR 0.5 Comp recgate `-25.82 dB`; PR 1.0 Limit recgate
  `-18.19 dB` (Color off; was `-11.23 dB` at Stage 118).
- Zero-latency nulls: PR 1.0 Limit recgate `-11.31 dB` (Color off) / `-13.19 dB`
  (Color on); PR 0.5 Comp recgate `-26.26 dB`.
- PR 1.0 Limit recgate segment attribution after the fix: attack `-9.1 dB`,
  sustained high `-29.8 dB`, release `-26.4 dB`, probe `-31.5 dB`.

## Target status

- Initial dynamic target below `-20 dB`: PR 1.0 Limit recgate reached `-18.19 dB`
  (not met, +6.96 dB improvement over Stage 118).
- `-25 dB` and `-35 dB` stretch targets remain open.
- The harness envelope is detector-state based; output-based nulls above are the
  authoritative transient comparison.
