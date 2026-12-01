# Verified LPC component layout and data flow

These offsets belong to the supplied x86 DT_DSPObject. The typed C++ port
uses owned arrays and explicit selection values; it does not expose this raw
32-bit object layout as a native ABI.

| Original byte offset | Observed use | Typed component |
| --- | --- | --- |
| `0x11ec` / `0x11f0` | Current / previous analysis-bank index | `analysisSelection` |
| `0x11f8` | Analysis-bank interpolation amount | `analysisSelection.blend` |
| `0x1218` / `0x121c` | Two synthesis-history ring pointers | `synthesisHistory` |
| `0x1224` / `0x1228` | Current / previous synthesis-bank metadata per ring position | Explicit `Selection` argument |
| `0x122c` / `0x1230` | Two pre-emphasized history-ring pointers | `analysisHistory` |
| `0x1238` / `0x1240` | Two de-emphasis feedback values | `outputHistory` |
| `0x1248` | Synthesis-bank blend metadata per ring position | Explicit `Selection.blend` |
| `0x124c` | Fifteen synthesis-bank orders | `orders` |
| `0x1288` | Fifteen synthesis coefficient banks, 110 doubles each | `synthesisBanks` |
| `0x4618` | Fifteen analysis coefficient banks, 110 doubles each | `analysisBanks` |
| `0x79a8` | Shared coefficient interpolation scratch, 110 doubles | `scratch` |
| `0x7d38` | Analysis filter order | `analysisOrder` |

Evidence: constructor `0x10032070` allocates two `0xb200`-byte ring buffers
for each relevant history pair; `0xb200 / 8 = 5696`. Bank stride is `0x370`
bytes (`110 * 8`); `0x4618 - 0x1288 = 15 * 0x370`. Rotation routine
`0x10031d30` wraps the bank index at 15 and clears both selected banks plus
its order. Constants are verified from the supplied bytes, not guessed.

`0x100318d0` writes the current raw sample minus 0.95 times the preceding
ring sample. `0x10031ac0` interpolates synthesis coefficients when required,
then accumulates their products with preceding synthesis history. Contrary
to the decompiler's regrouped four-tap expression, the original assembly
adds each tap sequentially in extended precision; the native port follows
the instructions and stores rounded binary64 history only at the end.

`0x10031910` reads pre-emphasized history 1280 samples behind the selected
position, subtracts analysis-filter tap products, and adds 0.95 times its
previous output. The 1280 constant comes from original virtual leaf
`0x100318c0`. This is an internal history offset; it is not a measurement
of full-plugin PDC, wet response or physical device round-trip latency.

The analysis-window/coefficient estimator `0x10032410`, pitch detection,
retune policy, rate conversion, state construction and host integration
remain separate reconstruction work. Supplying controlled coefficients to
the parity test does not validate those missing stages or real vocal tone.

The component owns fixed-size storage and performs no allocation or I/O
inside its four operations. A future native host must construct/prepare the
owner off the audio thread and provide valid bounded channel, ring, bank
and order values. Windows/ARM64 precision equivalence remains unverified.
