# Continued functional and audio audit — 2026-11-30

Base: `f22fdeb6549197e09724d853655e2aa565c7a9ce`, PR #185. User requested
continued Melodyne-like manual editing and Antares-like automatic correction,
especially low pops and latency, with all progress retained in GitHub.

## Reproductions and changes

### Stereo detector instability

Production `DspCore` selected the right microphone afresh on every sample when
its envelope exceeded 1.2 times the left. When opposite-polarity channels hovered
around that ratio, the detector input repeatedly flipped phase. A stable detuned
voice lost voicing in **648 / 1875 observed blocks** after warmup, versus zero
with a stable microphone. The same repro after retaining the selected channel
with symmetric hysteresis had **0 / 1875** unvoiced blocks.

The original channel envelopes, pitch tracker and stereo audio remain intact.
`prepare` and `reset` explicitly clear channel-selection state. This fixes the
reproduced detector dropout; it does not certify all audible pops or device xruns.

### Manual note cuts changed gain and formants

`ApexFormantCore` independently ramped each note to neutral at both ends. A cut
therefore inserted a new gain dip and a formant excursion even when the user had
not changed either decision. With +6 dB and +2 semitones, splitting into two/four
notes produced maximum curve differences **0.995262 linear gain / 2 semitones**.
Notes entirely outside the source also modified the first or last control point.

The worker now coalesces adjacent equal-valued control spans before applying
outside ramps, clips spans in sample coordinates and ignores out-of-source
notes. Conflicting overlaps retain the previous note-order priority. The new
15-case continuity matrix passed at 44.1/48/96 kHz, including reversed note order
and repeated cuts. Existing renderer and note-edit suites also passed locally.

### Latency and whole-signal quality are independent gates

The existing `test_mobile_latency_frontier.cpp` was run against actual production
DSP. At 18 ms, the 4-hop spectral profiles passed only **8 / 12** tonal cases;
the 12/4 split profile passed **4 / 12**. One 48 kHz / 110 Hz / +35-cent case
retained approximately **21.5 cents** and source-carrier leakage ratio **0.787**.
Shorter PDC alone does not resolve doubled vocals. CPU timings from this shared
host, while other compilation was running, are diagnostic and not device evidence.

Package the existing Windows causal `RealtimeCore` as a distinct **Tracking VST3
preview**, alongside Studio, retaining both stable identities. Tracking has zero
reported PDC; a new-note correction still needs pitch acquisition. No invented
sub-millisecond wet-response or hardware-loopback claim is permitted. Test the
actual external module, its fine measured F0 and same-sample injected transient
before publishing it. Studio projects retain their existing 40-ms identity.

## REA actually used

Located official https://github.com/morluto/rea via the supplied GitHub topic.
Installed pinned **rea-agents 7.0.0**, MIT, from its official npm package in a
separate tool directory, with install scripts disabled. Package integrity:
`sha512-aIQx6EVG94lYF0B6CR9LZY0Su+rfhekljIgEdCrAvB/YwIeL9heJYgDDXvKn/2XIbuggNLAs512JmWmAodGMng==`.

Ran `rea inspect-elf-dependencies <compiled-stereo-baseline> --json`.
Evidence ID: `ev_914b901800e3827e2624a44345e56b66e2f56401c65820f69e9d6a08fa557dc4`.
Target SHA-256: `a1570df293702a2b7677471610c28cb23744543f27d46027c43a9a8425ce4728`.
Provider: `rea-elf-dependencies`. This establishes the inspected APEX repro
artifact and its native dependencies; it is **not** decompilation or runtime
comparison of Melodyne/Antares. Those company binaries/source were not supplied.
REA's own instructions direct ordinary source analysis to repository tools.
No registration, restart, company-code retrieval or license bypass was performed.

## Remaining behavior gaps

| Capability | Actual state |
| --- | --- |
| Pitch, drift/modulation, formant/gain note controls | Existing native implementation; limited measured coverage |
| Split note identity/selection and control continuity | Focused core/curve regressions now cover both |
| Full audio timing/stretch when moving a note | Not implemented; current gestures move correction regions |
| Note separation tonal-center reanalysis | Not equivalent to Celemony's documented behavior |
| Note merge | Existing first-settings/iterative-average behavior still needs replacement/audit |
| External manual editor / ARA / polyphonic editing | Not implemented by this checkpoint |
| Automatic correction | Studio and existing causal Tracking; no verified Antares equivalence |
| Pops / wet response / device latency | Detector dropout fixed in its repro; whole voice and physical device gates remain |

Primary behavioral reference for future separation work:
https://helpcenter.celemony.com/M5/doc/melodyneStudio5/en/M5tour_ToolSeparations_2?env=studioOne
Celemony documents new pitch centers after separation and actual timing behavior;
metadata-only edits must not be presented as that implementation.

Status: local focused fixes verified. External Tracking VST3 and exact-head CI
are pending at this initial checkpoint. Update this report with actual conclusions.
