# First native Evo DSP component

`EvoBiquadPort.h` reconstructs the recurrence in the supplied binary's function
`0x10035000`. This is derived from the user's Evo binary and retains that
provenance; it is not described as original APEX algorithm code. It is a
standalone C++17 component outside the shipping APEX plugin registry.

The original subroutine returns an extended result in x87 ST0, despite the
initial Ghidra pseudocode inferring `void`. Its assembly stores four history
values in binary64. The C++ port preserves that store boundary and returns a
`long double` for the caller's eventual conversion to binary32 audio.

The test executes the supplied function's real 66 instruction bytes using
Unicorn 2.1.4, with initialized x87 state and caller-controlled coefficients
and history. It does not load the Windows plugin, execute activation code or
replace any original instructions. Eight impulse, changing-tone/noise,
silence/resume and nonzero-history scenarios cover 32,768 input samples.

Recorded x86_64 result: **zero bit differences** across 131,072 binary64
history values and 32,768 binary32 output values. The check fails on any bit
difference, nonfinite value or changed input DLL. Original PE mapping and
function boundaries are verified before emulation. `parity-x86_64.json`
records the DLL/code hashes, host, compiler and measured result.

```sh
python3 -m pip install unicorn==2.1.4
python3 verify_biquad_original.py --dll /path/to/Auto-Tune_Evo_VST.dll \
  --report /path/to/parity.json
```

The verifier compiles the C++ trace adapter with C++17, strict warnings and
`-ffp-contract=off`; it then compares all state and audio values against the
independent instruction trace. The component performs no allocation, locks,
I/O or GUI work. The trace adapter is an offline file-based test program.

This is one filter primitive, not an Auto-Tune replacement. Whole-engine
state/configuration, detector, retune policy, resampling and host integration
remain to reconstruct. ARM64 `long double` can differ from x87 extended
precision: rerun an independent architecture-specific check before making
an ARM64 bit-parity or performance claim. No physical Windows/Android,
end-to-end latency, full-plugin sound or click/pop certification is implied.
