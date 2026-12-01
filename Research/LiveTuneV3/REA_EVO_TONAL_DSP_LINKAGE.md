# Live Tune V3 — tonal-table recipients and correction-state linkage (phase 29)
2026-12-01. Continuation of REA_EVO_SCALE_KEY_FLEXTUNE.md.

Verified original Evo SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Three local REA 6.10.1 / Ghidra 12.2 function probes with private checkpoint reuse completed with exit 0 and full JSON. The final probe was repeated after the outer tool interrupted its first invocation; the retry completed normally.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Scale/key DSP recipient A | 171 | 50 | 1 | 0 | 11.48 s |
| Scale/key DSP recipient B | 223 | 64 | 1 | 0 | 10.18 s |
| Detune DSP storage | 13 | 3 | 0 | 0 | 11.30 s |
| Total | 407 | 117 | 2 | 0 | 32.96 s |

The two scale/key recipients copy incoming tables into persistent DSP state and distinguish two internal modes, clear a selection-state flag and conditionally invoke a reset helper. The second mode copies an additional table. Reopening the existing phase 8 REA assembly confirms that the main processing candidate reads the same mode, table count, table fields and double-width Detune state. This establishes static state linkage between named controls and the previously identified correction path; exact target-selection behavior, parameter units and runtime transition quality remain unverified. It is not a verified implementation of the vendor algorithm.

Evidence ID / private JSON SHA-256:
- Recipient A: ev_edd65e4cf682b594c8b89c83c2de445b2fdf1e46dc295c8ec5540eca7f202e34 / fe1d9a39ee1927d0322fcd0ee0881034c9dcedffbe8e1c0b99edff189359e6ec
- Recipient B: ev_a5a32b8968cfb1a0ff11b321fd67af094fe0c9f97f12152fe40397f45f940704 / d43f410b562913381dbab0e570e00cca01499efa53c294046d422970ff182fb7
- Detune: ev_eef37ed0458103d13015eb0c5043d5f48542965c1fb2e141a44599a5e18709d1 / 365fa5840de6463eeb1360005f7bcfc19f1cfc4b74d461ce41ec4ee0ab7e698e
- Previously recovered parent: ev_5ca75f8883ffb7574c5127804de78f9f472c8a158e8815a59e505dd7032da3d3 (not a new query).

Next engineering gate: independently authored scale/key target-selection and audio-continuity tests, plus licensed reference-host behavioral measurements. FlexTune remains unverified. No proprietary implementation, table values, binaries, instructions or private checkpoints published. No native V3 engine or runtime equivalence established. No original product changes.
