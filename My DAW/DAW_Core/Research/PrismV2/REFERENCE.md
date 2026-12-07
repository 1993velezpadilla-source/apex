# Prism V2 — REA reference reconstruction
Legacy DSP remains unchanged. No integration until competitive evidence.
Reference: authorized Pro-Q 4 Windows x64, REA Portable only for capture/measurement. No proprietary code copying, no guessed internal algorithms.
Existing evidence inventory:
- https://github.com/1993velezpadilla-source/hayuya-studio/actions/runs/47727876433 (reference performance, impulse response, 605 parameters; artifact 16020273503)
- https://github.com/1993velezpadilla-source/apex/actions/runs/47884316360 (legacy hosted baseline, 24 configurations, 120 trials)
- REA Portable 6.10.1 integration reported at commit 1aaac6c; locate and verify actual tools and capture files before use.
Gate 0: recover original REA capture files, hashes, tool versions, parameter mapping, impulse/PCM, latency, frequency response, dynamic behavior. Missing evidence stays UNKNOWN.
Gate 1: independent DSP implementation based on measured behavior, no legacy DSP reuse by default.
Gate 2: REA-only same-runner matched A/B, response and latency first, throughput second. 48 kHz, 1/8/16/24 bands, 64/128/512 blocks. No claim of equivalence until validated.
Gate 3: integrate only after explicit review of evidence.
