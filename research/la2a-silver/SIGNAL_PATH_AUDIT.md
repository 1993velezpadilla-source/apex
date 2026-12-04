# APEX Opto 2A Production Signal Path Audit

Source: `My DAW/DAW_Core/Source/CompressorCore`.

## Actual path

`OptoProcessor::processBlock`
-> `ApexOptoLevelerCore::process`
-> input sanitise
-> detector path (`detL/detR`, PR-dependent lookahead in reference mode)
-> sidechain high-pass/high-cut
-> peak envelope and adaptive attack/release
-> static reduction table (`staticReductionDb`)
-> optical state (`fastReduction_`, `slowReduction_`, `releaseState_`, `compressionMemory_`)
-> gain cell (`dbToGain(-gainReductionDb_)`)
-> optional Color (`color`, PR-dependent drive and makeup)
-> Gain parameter
-> optional Color-only post-gain soft clip + smoothed makeup
-> Mix / active bypass crossfade
-> output.

## Parameter mapping

`OptoProcessor::readParameters` maps Peak Reduction, Gain, Mix, Emphasis,
Color Drive, Limit, Color Enabled, Bypass, Voicing, and Monitoring into
`OptoParameters`. `Monitoring` is a host-automatable toggle (`opto.monitor`)
and now has an editor control; enabling it calls
`ApexOptoLevelerCore::setZeroLatencyMode(true)` and reports zero latency.

## Verified integration

- Full APEX Windows Debug + Release integration passed in GitHub Actions run
  `47242349675` (both jobs success).
- Standalone MSVC DSP tests 11/11 PASS.
- Core CI passes `47217630564`, `47217653954`, `47241027558`, `47273440348`. Stage 126.1 core CI is recorded after push.

## Remaining

- Full broad DAW regression certification and Android ARM64 qualification are
  still separate release gates.
- The Color-on path is partially calibrated; Color off is the reference default.
- Zero-latency monitoring remains below the `-15 dB` dynamic target.
