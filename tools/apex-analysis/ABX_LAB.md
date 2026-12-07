# APEX ABX / preference laboratory

`abx-lab.mjs` prepares identity-hidden, level-matched, latency-corrected trials.
It does not generate or claim listening results.

## Usage

```powershell
node tools/apex-analysis/abx-lab.mjs `
  --a "C:\path\uad-silver.wav" `
  --b "C:\path\apex-final.wav" `
  --out "C:\path\abx-session" `
  --trials 10 `
  --a-latency 87 --b-latency 87 `
  --target-rms-dbfs -23
```

Use `--b-latency 0` when comparing the zero-latency monitoring render against
the 87-sample Reference render; the lab delays B by the latency difference.

## Outputs

- `trials/trial_NNN/A.wav`, `B.wav`, `X.wav` in float32.
- `manifest.json`: instructions and randomization metadata without identities.
- `answer_key.local.json`: identities; keep local and do not publish.

Loudness matching uses active-region RMS, not broadcast LUFS. For formal
preference testing, repeat with the intended vocal corpus and multiple compression
settings. No result is valid until a human has completed the trials.
