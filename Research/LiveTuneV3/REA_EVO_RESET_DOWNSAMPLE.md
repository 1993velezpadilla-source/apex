# Live Tune V3 — reset and downsampling lifecycle (phase 17)
2026-12-01. Continuation of REA_EVO_CORRECTION_PATH.md.

The local Evo reference SHA-256 was reverified as 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. REA 6.10.1 with Ghidra 12.2 and private checkpoint mode completed four function queries (exit 0, complete JSON).

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Elapsed |
|---|---:|---:|---:|---:|---:|
| History reset | 756 | 162 | 2 | 0 | 10.658 s |
| Downsample_DSP initialization | 127 | 38 | 0 | 0 | 9.473 s |
| Coordinated reset | 21 | 7 | 3 | 0 | 10.073 s |
| Auxiliary state initialization | 95 | 29 | 1 | 0 | 9.001 s |

The history reset clears seven double-width history arrays, initializes state including a unity-valued field and invokes additional reset routines. The second probe explicitly assigns the Downsample_DSP virtual table, initializes fields and clears filter history. The third calls history reset and two additional helpers; the fourth initializes small state fields, with no established user-parameter semantics. These are lifecycle observations, not confirmed scale or retune mapping.

Evidence IDs and private JSON SHA-256:
- History: ev_d9675c6641ef3b7f7b4cf5f3839dd9a7b46cd0c5a97a358b9e944a3bdb077e2a / 5168706974e862a553e4cd5b0f5b9f7c88bbab19b382c9a1570a848f5f8cd063
- Downsample: ev_0ff66eceaa89bc50df6b58f193a96921a3f6ee900abf4d6a7ddf61046667f249 / 107cb84e9e657d57caca70d86be3010a8a73bed1b7e00826c695138f0ed00098
- Coordinated reset: ev_80abe4a6f6cff543a46587f84f98f5c77ee780da8985566b972e4c03aacdc279 / 23e013d9c9f1d8ee405ffdc7efafd2f20cff5f1f5d15ae4cda9b2b5455587d9d
- Auxiliary: ev_6d2532fde1dcbdf8cada3ace71f27d0e1f990a0ea360eeb168509b349abb17fa / c3eee5281b5b17999bf5339aa4c1a58b955b247df1108a50bf9bca8acb511ee3

Independent APEX acceptance requirements: no ordinary-block resets; explicit lifecycle reset tests; test sample-rate transitions, filter initialization, and buffer partition invariance. Still no verified Retune Speed, Humanize, scale mapping, audio measurements or native V3 implementation. No vendor pseudocode, instructions, binaries or private checkpoints committed. No product code changed.
