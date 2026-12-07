# Stage 146 — factory evidence freeze and promotion gate

Stage145 run 47547115940 passed 56 finite cases; repository checks passed; general Windows build cancelled. Frozen machine-readable measured results accompany this note.

At PR25, 1 kHz, -12 dBFS, both modes are exactly unchanged from production in the measured H1/H2/H3 metrics. The largest reference error is H2 Comp +2.6913 dB. Do not claim factory color improvement at this anchor. At -18 dBFS dual tone Comp, 900 Hz product falls 24.948 dB while 100 Hz rises 9.051 dB. Without a Silver dual-tone reference neither change can be labeled improved emulation.

Promotion gate: keep production unchanged until the experimental core has independent reference coverage and full plugin integration qualification. Avoid fitting another level window to a single factory anchor. Capture authorized Silver float32 outputs at PR25 for the 48 single-tone and 8 dual-tone cases in the frozen matrix, with identical sample rate, gain, mode, emphasis, and input. Use 4 seconds and analyze final second, record latency, version, parameter readbacks, and input/output hashes. Include real dry vocal A/B when available. No license bypass, no proprietary binary redistribution.

The user currently has no PC; reference capture is blocked, but existing APEX-only tests and preparation can continue. This evidence freeze is not a DSP change or a new CI certification.