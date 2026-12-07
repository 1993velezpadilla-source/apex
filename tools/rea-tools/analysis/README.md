# REA / APEX analysis scripts

Build-machine scripts used for the 48 kHz certification. They contain absolute
paths from the build machine at the top of each file; edit those constants when
running elsewhere.

| Script | Purpose |
|---|---|
| `apex-latency-probe.py` | Writes a 1 s impulse, renders it with APEX, measures first nonzero/argmax latency. |
| `apex-render-probes.py` | Renders the 9 REA probes with `opto-audition.exe` (`PR=25`, `Gain=14.5`) and writes `apex-render-manifest.json`. |
| `rea-analyze-sets.py` | Runs `rea audio response`/`dynamics` on Silver (`--latency 87`) and APEX (`--latency 0`); creates the +87-zero analysis copies for Silver. |
| `compare-silver-apex.py` | Builds `comparison.json`, CSVs, and SVGs from the two analysis sets. |
| `make-certification-summary.py` | Regenerates the compact certification JSON from the evidence directories. |

Expected order:

```powershell
python apex-latency-probe.py
python apex-render-probes.py
python rea-analyze-sets.py
python compare-silver-apex.py
python make-certification-summary.py
```

Defaults used for the certified run:

- Probes: `C:\APEX_WORK\rea-tools-evidence\probes-native-48000`
- Native Silver: `C:\APEX_WORK\rea-tools-evidence\native-silver-full-48000`
- APEX renders: `C:\APEX_WORK\rea-tools-evidence\apex-renders-48000`
- Analysis: `C:\APEX_WORK\rea-tools-evidence\rea-analysis-48000`
- Comparison: `<analysis>\comparison`

These scripts do not activate, license, or redistribute any third-party plugin.
They read local authorized installations and local evidence only.
