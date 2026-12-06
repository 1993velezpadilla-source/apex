# Stage 128 — single-face Opto factory candidate

Base: Stage 127 calibrated Opto (feb0140).

- Main face only: Gain, Peak Reduction, Comp/Limit, Power and VU mode. No Advanced drawer, no separate Color activation in the editor.
- New instances use Color on, Gain +14.5 dB, Peak Reduction 25/100, Mix 100%, Classic voice, Comp and Power on. Nominal gain is grounded in Stage 116 captures with normalized Gain 0.5; PR 25 is a candidate based on recorded nominal display, not a verified authorized factory-state export.
- Parameter IDs, state schema and existing explicit saved values retained. This intentionally does not overwrite old sessions' Color or automation. Internal monitoring and other parameters remain host-accessible.
- No optical or nonlinear DSP coefficients changed: Stage 126.1 calibration is reused. Frequency-dependent harmonics and vocal ABX are still unqualified. Loud signals can exceed 0 dBFS; use Gain as appropriate.
- Host tests cover new-instance gain, Color activation, legacy recall, compact layout, no Advanced children, touch readout and screenshots.
- Await Windows CI; no new Silver render or vocal listening result claimed.
