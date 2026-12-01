# Native Evo filter component

`EvoBiquadPort.h` reconstructs four routines from the supplied binary. This
is derived from the user's Evo binary and retains that provenance; it is
not described as original APEX algorithm code. It remains outside the
shipping APEX plugin registry.

| Original address | Reconstructed operation |
| --- | --- |
| `0x10035000` | Process one sample, update history, return x87 result |
| `0x10024400` | Normalize coefficients by a0 |
| `0x10024440` | Reset filter history |
| `0x10024450` | Prime history to the DC response |

The sample routine returns an extended result in x87 ST0, despite the
initial Ghidra pseudocode inferring `void`. The assembly stores history in
binary64. The C++ port preserves that store boundary and returns a
`long double` for the caller's conversion to binary32 audio. This is a typed
math component, not a binary-compatible replacement of the entire original
object's memory layout or filter-type dispatcher.

The verifier executes 185 original code bytes across the four routines using
Unicorn 2.1.4. It does not load the Windows plugin, execute activation code or
replace instructions. Eight scenarios exercise normalized coefficients,
impulses, changing-tone/noise, silence/resume, nonzero history, reset and DC
priming. The original coefficient setter's custom-filter tag and a0=1 are
also checked before processing.

Both 53-bit and 64-bit x87 significand modes pass on the recorded x86_64
host. Across the two runs, **65,536 binary32 output values, 262,144 binary64
streaming history values and 272 coefficient/initial-history values matched
bit for bit**. Each mode has a separate JSON report; any bit difference,
nonfinite value or changed input DLL fails the check.

```sh
python3 -m pip install unicorn==2.1.4
python3 verify_biquad_original.py --dll /path/to/Auto-Tune_Evo_VST.dll \
  --precision 64 --report /path/to/parity-64.json
python3 verify_biquad_original.py --dll /path/to/Auto-Tune_Evo_VST.dll \
  --precision 53 --report /path/to/parity-53.json
```

The verifier compiles the trace adapter with C++17, strict warnings and
`-ffp-contract=off`, then compares coefficients, histories and audio with the
independent instruction trace. Its GNU x86 test subprocess selects the same
x87 precision as the oracle; the filter component never changes a host's
precision or rounding controls. The component performs no allocation, locks, I/O or
GUI work. The adapter is an offline file-based test program.

This is one filter component, not an Auto-Tune replacement. Whole-engine
state/configuration, detector, retune policy, resampling and host integration
remain to reconstruct. ARM64 and Windows x64 `long double` can differ from
Linux x87 extended precision: add a host-specific test adapter and rerun the
independent check before claiming parity or performance on those targets.
No physical Windows/Android, end-to-end latency, full-plugin sound or
click/pop certification is implied.

## LPC reconstruction

The native source now also contains `EvoLpcPort.h`, `EvoLpcAnalysisPort.h`
and `EvoFrameAveragerPort.h`. These reconstruct the LPC sample stages,
coefficient recursion/transforms, and frame-vector averaging from the
supplied instruction bytes. `LPC_LAYOUT.md` records the verified state
layout and the difference between the decompiler's regrouped arithmetic
and the original sequential x87 operations.

Across separate 53-bit and 64-bit tests:

- LPC stages matched 196,608 binary32 output values, 294,912 binary64 state
  values and 288 complete bank-rotation snapshots.
- Coefficient routines matched 55,944 binary64 values and 72 status results,
  including invalid order, nonpositive energy and unstable-coefficient exits.
- Frame averaging matched 3,072 vector updates with changing dimensions,
  reset requests, history wrap and windows of 1, 2 and 10 frames; all output,
  sum, history and index snapshots matched exactly.

Every comparison is bit-exact for these controlled fixtures. The tests run
original supplied instructions under Unicorn without math stubs. This is
component-level evidence, not full-program, physical CPU or ARM64 evidence.

```sh
python3 verify_lpc_original.py --dll /path/to/Evo.dll --precision 64 --report lpc64.json
python3 verify_lpc_analysis_original.py --dll /path/to/Evo.dll --precision 64 --report analysis64.json
python3 verify_frame_average_original.py --dll /path/to/Evo.dll --precision 64 --report average64.json
```

Repeat with `--precision 53` for the other recorded mode. Reports are saved
beside the verifiers. The original analysis-window builder, pitch detector,
retune/scale policy, rate conversion and complete host state are still needed
before these components can form an APEX pitch-correction plugin.

## ARM64 and repeatable regression

`ARM64_STATUS.md` documents the new native aarch64 Linux/QEMU comparison.
The LPC components pass the recorded PC53 fixtures. The binary64 biquad
recurrence has a measured subnormal/signed-zero mismatch and remains failed.
No complete ARM64 plugin is implied.

`native_fixture_replay.py` verifies compiled output against original-instruction
trace digests without requiring the original DLL. The dedicated GitHub workflow
runs both extended precision modes and the passing ARM64 LPC components.
Input hashes protect the recorded oracle when fixture generators change.

`EvoLpcGainMapperPort.h` adds the original position/configuration setters and
gain interpolation (`0x10031ef0`, `0x10031fc0`, `0x10031fe0`). Both original
integer-conversion branches execute in the oracle. The prepared-profile and
configuration-plus-remapping fixtures pass in extended PC53/PC64 and binary64
host/ARM64 modes. See `ARM64_STATUS.md` for the exact valid-input contract and
case/value counts; the full LPC window builder is still missing.
