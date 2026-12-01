# ARM64 component checkpoint

The native trace programs were cross-compiled as static **aarch64 Linux musl**
executables with Zig 0.15.2 / Clang 20.1.2 and executed with QEMU user 7.2.0.
The oracle independently executed the supplied original x86 instruction bytes
under Unicorn 2.1.4, selecting x87 PC53. This is not an Android APK or a
measurement on the Pixel Fold.

`EvoArithmetic.h` keeps the existing `long double` default. The explicit
`APEX_EVO_BINARY64=1` experiment instead uses IEEE binary64 arithmetic without
changing a host floating-point control register. Fused contraction is disabled.
It is not an exact replacement for x87's wider exponent range.

| Component | x86 extended PC53/PC64 | ARM64 binary64 / original PC53 |
| --- | --- | --- |
| Biquad normalization, prime, reset, sample recurrence | Both exact | Strict comparison **FAIL** in sample recurrence |
| LPC pre-emphasis, synthesis, restoration, bank rotation | Both exact | Exact for recorded fixtures |
| Four LPC coefficient routines | Both exact | Exact for recorded fixtures |
| Vector frame averaging | Both exact | Exact for recorded fixtures |
| Gain position configuration, scale setter and profile interpolation | Both exact | Exact for recorded fixtures |

The biquad failure reproduces on both x86 SSE binary64 and ARM64, with the
same output trace digest. There are 4,013 binary64 history differences, maximum
absolute error `1e-323`. The first is case 6, sample 2040: original
`4.838389541413986e-309`, native `4.83838954141399e-309`.
At sample 2140 there is one binary32 **signed-zero** difference: original
`0x80000000`, native `0x00000000`. Strict comparison remains failed; no tolerance,
zero-sign normalization or instruction patch conceals it. This measured
numerical difference alone establishes neither an audible problem nor audio
artifact freedom. Binary64 filter parity remains unresolved.

The other ARM64 fixtures compare 98,304 binary32 LPC outputs, 147,456 LPC
state values, 144 bank snapshots, 27,972 coefficient values, 36 statuses and
2,045,952 averaging values exactly. These controlled inputs are not universal
equivalence proof, a complete LPC estimator or a pitch-correction engine.

## Reproduce

Install `unicorn==2.1.4` and `ziglang==0.15.2`, provide the pinned QEMU adapter
from `.github/workflows/evo-native-components.yml`, then run:

```sh
python native_fixture_replay.py --precision 53 --binary64 \
  --native-target aarch64-linux-musl --runner /absolute/path/qemu-aarch64-static \
  --component lpc lpc_analysis frame_average lpc_gain lpc_gain_config --report arm64-replay.json
```

The replay needs no original DLL. It verifies input fixture digests and native
output against SHA-256 digests recorded from **original instruction execution**.
Changed fixtures, including possible host math-library changes, fail separately
and require a fresh original-byte comparison. Never replace reference digests
with results from the implementation under test.

Use `verify_*_original.py --dll ... --precision 53 --binary64` plus the same
target/runner options to execute a fresh independent comparison with the supplied
DLL. The full biquad check exits 1 for the documented failure. The public
workflow checks all six extended component adapters at PC53 and PC64, and the
five passing ARM64 adapters; it explicitly excludes the failing binary64 filter.

The gain mapper adds original routines `0x10031ef0`, `0x10031fc0` and
`0x10031fe0`: prepare positions, update rate scale and remap averaged gains.
Its 224 prepared-profile cases and 604 configuration-plus-remapping cases
per mode match 274,448 binary64 values and 4,072 integer values. Original
instruction execution includes both the actual SSE conversion helper path
and its x87 fallback, with no mathematical stub. The typed configuration
contract requires valid positive finite factors producing at least two
positions; unsafe original zero/one/negative-count behavior is outside scope.
Upper count clamping, exact endpoint assignment, cached bypass, extrapolation
and boundary-adjacent positions are covered. These three routines bring the
native total to 16 plus the history-offset leaf constant; 12 routines now
have passing emulated ARM64 PC53 fixtures.

Full-engine state, window construction, detector, retune policy, resampling,
host/UI integration, physical-device timing and continuity remain pending.
