# V12.19.6 — physical ASIO native callback qualification

## Scope

Native device route only. The production predictive activation gate remains false.
Cloud Windows CI cannot establish physical ASIO delivery. Do not treat WASAPI,
a simulated callback, an installed driver without actual callbacks, or a manually
edited JSON document as physical evidence.

## Reproduce on a Windows x64 Release build

1. Build the exact reviewed commit and retain the executable SHA-256, commit SHA,
   dependency manifest, Windows version, CPU/power mode and ASIO driver version.
   Disconnect unnecessary plugins/inputs; document the actual routing.
2. In a fresh PowerShell session, from DAW_Core, set the existing diagnostics:
   ```powershell
   $env:APEX_CALLBACK_AUDIT = '1'
   $env:APEX_CALLBACK_AUDIT_OUTPUT = "$PWD\evidence\asio-live.json"
   # Use a fresh output path for each run; never reuse a stale capture.
   & 'C:\path\to\APEX.exe'
   ```
3. Choose the physical ASIO device in APEX, verify the actual rate/buffer and
   playback, and use a documented 64-track project with 4 or 8 independent DSP
   clips (pitch/stretch), a repeated loop and no recording. Preserve the project
   and input WAV hashes. The collector does not verify the project configuration.
4. From another shell, after playback is established, capture at least 60 s:
   ```powershell
   python Scripts/playlist_asio_qualification.py evidence/asio-live.json --exe 'C:\path\to\APEX.exe' --rate 48000 --block 64 --seconds 60 --out evidence/asio-48k-64-4dsp.json
   ```
5. Repeat for 44100/48000 Hz, 64/128/256 frames and 4/8 active DSP (12 cells).
   Fresh process and audit output per cell. Record unsupported hardware settings
   as unsupported, not pass. Keep independent repetitions, raw snapshots,
   executable and project hashes, audible observations and driver metadata.
   Do not turn a physical recording session into a test without consent.

## Interpretation

The report records observed device type/name, actual rate/buffer, stable stream
generation, callback progression, native DSP startup activity, driver xruns,
engine overruns, deadline flags and ring overflow. The service maximum is a
cumulative duration/period ratio, so an earlier spike may conservatively hold
a run. Delivery jitter is distinct from an engine overrun or driver xrun.

OBSERVED_NATIVE_PASS is a sampled diagnostic on the current native route only.
Snapshots may tear; no cryptographic attestation of process, continuous playback
or device is provided. The executable hash is of the supplied file. HOLD or
INVALID is not permission to activate. Actual predictive device PCM equivalence,
fallback timing, full production integration and independently reviewed evidence
are still required. Do not certify ASIO until physical observations are available.

## Corrected inherited regression

Initial priming admission accounting now separates the initial prepared hit
from repeated-loop worker readiness. Prior Release logs showed 72 initial hits
and exact PCM in 36 primed cells, but twelve incorrect assertions failed the
full suite. The correction requires new CI runs.
