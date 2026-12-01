# Live Tune V3 — named formant and transpose parameter paths (phase 27)
2026-12-01. Continuation of REA_EVO_INPUT_TRACKING.md.

Local Evo SHA-256 verified again: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Reopened phase 21 parameter-write evidence and phase 23 name mapping. Six local REA 6.10.1 function queries with Ghidra 12.2 and private checkpoint reuse completed with exit 0 and complete JSON. One of the six revisits a previously analyzed function from phase 14; five are new function targets.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Use Formants host forwarding | 23 | 6 | 1 | 0 | 10.25 s |
| Throat Length host forwarding | 30 | 7 | 1 | 0 | 9.50 s |
| Use Formants DSP state | 13 | 3 | 0 | 0 | 11.33 s |
| Throat Length DSP update (repeat of phase 14) | 201 | 48 | 1 | 0 | 10.15 s |
| Transpose host forwarding | 22 | 5 | 1 | 0 | 12.14 s |
| Transpose DSP update | 65 | 18 | 2 | 0 | 10.07 s |
| Total | 354 | 87 | 6 | 0 | 63.44 s |

Use Formants (70) is forwarded as a boolean and stored in the DSP. Throat Length (71) is normalized to a double-precision ratio and forwarded to the same table-coordinate preparation routine previously identified in phase 14; it refreshes interpolation coordinates. Transpose (74) is forwarded to a separate routine containing logarithm and exponential calls and a double-width state store. Implicit x87 arguments and exact semitone mapping are not established. These are static parameter paths, not proof of which runtime branch uses each state or of measured formant preservation.

Evidence IDs / private JSON SHA-256:
- Formants host: ev_c3a15267d141ed90be71a017d8f6d6b386684992ac123f4764c790872ac400c8 / 3d16d706602991f193448df5dccf85c9037a3aae9f3bdbf91531c278e1279ee1
- Throat host: ev_ac50ffe3ed142f109ee5305ea351addb26f3dcb704fd38027bbfd82d2700ee3a / 87202dbbd417ee573d43e925ffb49850d14191a38f495959d0439f506f00bc64
- Formants DSP: ev_3e4c44a1ecbbbe7912936114eba4a98d20b667ea19d89eef4145704c1555ec4a / 51c11dc67dc9aa61fda022a6d3fba2ad054d340c9eb2460fbd40320317646cd1
- Throat DSP: ev_dc8932762bd0cd1f290dba51aa8441889724ca95fad26a350a7173839380612a / 1ac5de0d4daccb084f35c53e2908fa894e343dbd5d07664c8246bd5b05f78869
- Transpose host: ev_86734612bd654fc4e60b2e7f0c5259e6a99f6bffe27f9473667525a974a71cbe / 25b905b5621b8943bec85f0d799974ceee885531a255f2c9378f5e5efa893510
- Transpose DSP: ev_0ef3d50728fd059da94919147094a8888a2390049b1c6bc1ef527e5fad2eeddc / 979f4ad1ecb077f30c94522ad2c2feee55ea03f343c8444e2438e586416bdca2

Next gate: validate formant behavior using controlled voiced signals with known resonances, compare shifted fundamental and envelope peaks, and test transitions for discontinuities on a licensed reference host. No vendor pseudocode, instructions, binaries or private checkpoints published. No native V3 implementation, runtime audio parity, or original product changes.
