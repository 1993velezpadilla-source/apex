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

Status: Linux and Windows passed all three manual suites (72 renderer + 11
note identity/selection + 15 control continuity cases = 98 focused checks) in
run 46515307556, code checkpoint `8c5fdf03e1420bd2e3b0bb721aafdf5c724a45a7`.
The live DSP job passed parameter/bypass, no-allocation, stereo handoff and
extended causal Tracking tests. External VST3 build/host test is still pending.

Local extended Tracking telemetry: 20 rate/register cases up to 192 kHz, maximum
observed pitch error about 2.37 cents; changed-PCM onset 6.94–32.31 ms. Fastest
post-detection retune reached its target within 0.995 ms. These are different
measurements from zero PDC. Eight stereo instances at 48 kHz / 128 samples had
0 observed C++ new allocations and approximately 0.493 ms p95 on this host;
this does not establish device deadlines or microphone roundtrip.

Existing actual DSP matrix also passed right-channel-only wet correction,
44.1/48/96 kHz mono/stereo exact bypass PDC, oversized callbacks, invalid-input
recovery, neutral vowel PCM and sibilant return. Update this report with actual
external VST3 and human-voice CI conclusions when available.

## Human-voice validation repair

Run 46515307634 passed the pinned human F0 guard and the low/high-register
singer checks, but later failed because the offline variant generator expected
one fixed-clock exp2 call and an obsolete private-section anchor. Current DSP
has both a control-tick and a silence-resume exp2 site. The generator now
requires exactly two such sites and locates the unique tracker member. It
continues to reject unexpected source structure. No production source is
modified by this generator. The compensation remains OFF unless explicitly
enabled in a separate, non-shipping research renderer.

A new actual-audio identity matrix compared the production renderer with its
OFF twin at 44.1/48 kHz, mono/stereo, 40/18-ms profiles, both control clocks,
phase offsets, long silence/resume and 1..521-sample callbacks: **8 / 8 exact
output comparisons passed**. The human CI keeps its original bit-exact PCM24
and audio-quality guards, and now runs this additional identity matrix first.

## Verified external VST3 result

All four focused jobs passed in run 46515307556 at runtime code checkpoint
`8c5fdf03e1420bd2e3b0bb721aafdf5c724a45a7`: Linux/Windows manual suites,
live DSP regressions, and both compiled external VST3 modules through the
real JUCE VST3 host.

| Module | Reported PDC at 48 kHz | Independent interpolated crossing result for 447.69 Hz input targeting A440 |
| --- | --- | --- |
| Studio | 1920 samples / 40 ms | 443.785 Hz, +14.8301 cents |
| Tracking | 0 samples | 440.035 Hz, +0.1385 cents |

Tracking's injected 0.25-FS transient had **same-sample gain 1.0** during active
tuning. Both modules passed scan/load, parameter/state restoration and actual
editor construction. These are specified synthetic tests, not a listening,
end-to-end latency or commercial equivalence certificate.

Download both preview modules:
https://github.com/1993velezpadilla-source/apex/actions/runs/46515307556/artifacts/15426051989

Archive: 5,707,050 bytes. GitHub SHA-256:
`0d9fad45301307f96e424dd9b8e5d5ede0f8330d0217fa650056f51dba63d6f5`.
Expires 2026-12-30. Source and rebuild instructions remain in Git. The subsequent
generator/QA repair does not change the DSP or VST3 modules in this archive.

Local ASan/UBSan passed the new gain/formant continuity and stereo handoff
reproductions; leak detection remained disabled due to the environment's
ptrace/LSan limitation documented in VALIDATION.md.

## Final real-singer CI result

**PASS** in run https://github.com/1993velezpadilla-source/apex/actions/runs/46517113105
at QA checkpoint `609d55bc9576f0c5f23de47bb4a593dbd7c080ba`. This follow-up
changes the generator/QA only; production DSP and both preview modules remain
the verified runtime checkpoint above. All human-job steps completed, including
pinned singer #24, low/high register excerpts, the eight-case OFF identity test,
real-voice processing/metric reports and `HUMAN_HQ40_BIT_EXACT_GOLDEN_PASS`.
The first guard's source/processed pitch metrics and research comparisons are
retained in the CI artifacts; the selected success evidence is committed beside
this report. These checks do not compare audio against Antares or Celemony.

Licensed singer A/B artifact (includes attribution, research outputs and reports):
https://github.com/1993velezpadilla-source/apex/actions/runs/46517113105/artifacts/15424244233

Do not interpret a research renderer's descriptive metrics as promotion to the
production plugin. Current delivery: reproducible fixes, focused verified
Studio/Tracking VST3 previews, real-singer regression evidence and a durable
remaining-feature checklist. Melodyne/Antares full functional and perceptual
equivalence, true manual timing/ARA/polyphonic work and physical device
certification remain open.
