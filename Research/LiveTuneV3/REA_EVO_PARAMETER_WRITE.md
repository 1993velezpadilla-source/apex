# Live Tune V3 — VST parameter-write dispatch (phase 21)
2026-12-01. Continuation of REA_EVO_HOST_CONFIG_HELPERS.md.

Local Evo SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. REA 6.10.1, Ghidra 12.2. Six new substantive probes completed with exit 0 and complete JSON; a duplicate instruction status-only probe is excluded from the count.

| Probe | Result | REA time |
|---|---|---:|
| Parameter-read candidate instruction | Decoded, one incoming DATA reference from the base initializer, no containing procedure | 9.119 s |
| Parameter-write candidate instruction | Decoded, one incoming DATA reference from the base initializer, no containing procedure | 9.938 s |
| Host virtual table read | 632/632 bytes returned | 11.012 s |
| Seeded parameter-write wrapper | 28 body bytes, 11 assembly entries, 0 direct callees, 1 computed call | 37.306 s |
| Static host parameter-write target | 820 body bytes, 252 assembly entries, 20 direct callees, 23 computed calls | 10.465 s |
| Parameter conversion helper | 1078 body bytes, 289 assembly entries, 3 direct callees, 4 computed calls | 10.158 s |

The VST interface layout and previously observed base initialization identify candidate parameter-read/write callbacks. The seeded write wrapper forwards two arguments by virtual dispatch. Using the existing host constructor evidence and the complete table read resolves its static target. The target checks an index against an upper bound of 75, converts an incoming value through a helper, stores the result and dispatches index-dependent updates and notifications. This is a bound, not proof that all 75 indices are exposed to users. The conversion helper has index-dependent normalized-value transformations, including discrete rounding, inverted ranges and a nonlinear helper; exact control names and units remain unverified. No named Retune Speed, Humanize, FlexTune, or calibration mapping is asserted. Static dispatch depends on runtime object identity. The parameter-read wrapper has not yet been decompiled.

Private evidence IDs / file SHA-256:
- Read instruction: ev_8f365c8e451e0ad614abbc124837921eccab2f05713c1bd329a08d58e57afdb6 / 3f32fc2ef1fa3de68d48773cb500741ff9f9c6fd6a053d2bcb542c6b8acd9693
- Write instruction: ev_65393c4b259f306ef7d0453c123b50d65f510bb2364c85a1328371fd283dbb6c / d67b7c5c54925642669330176afc332a55a6f2a974069e510f2895b5649e6487
- Table: ev_65b4618369f3b5f9aceffa60d0e05addfc1babc64d66f263875e3ccbf52a8c41 / 7d4074521ba685d0883e8a937ab0cef2af23d41a5fd9a47a2396229032ce9188
- Wrapper: ev_eec2099b2a47f5d7d5b3e923ad5ffa5cd53dc521afff7ddc82c1b8e2a2fdbf9f / add94e1bfacafb3fc844cc4a528d8cb085fd9b891fffc77dbb5df937b24533ca
- Target: ev_ed8c4b3a3fa32fc6ab87cfdbdb5d7ba96947c6745cb4010adc03653ea9884d35 / d9fb1167f942c74e6aa1c6f8ce5b69d145bae1a4b003729635169f8f5fddc0c1
- Conversion: ev_d639c55b53252dfeaadc1e43253d606b1b8f5d788ae6f9935f2e1e446de4601a / 0030923b3ab189cad72b1c7afd023eeba771122f918f51e0545961bcdab693fd

Next gate: obtain parameter names through the VST interface or a licensed reference host, then trace named controls to observable DSP effects. No proprietary pseudocode, instructions, table contents, binaries or private checkpoints published. No native V3 implementation or runtime parity yet. No original product code changed.
