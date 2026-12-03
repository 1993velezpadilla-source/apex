# Playlist V12.12.2 — Device callback admission review

Reviewed source: 20baab337b52599aefab1e82b7631e821ead98b0.
Scope: ApplicationCore::getNextAudioBlock, PlaylistCallbackSafetyCore,
PlaylistSegmentedMonitorProof. This is an integration contract, not activation.

| Existing device callback stage | Required integration invariant |
| --- | --- |
| Offline / project restore barrier | Preserve early silence and return semantics; do not touch shared engine. |
| Callback PPQ pin | Retain one immutable automation view across all segments. |
| RecordingEngine::AudioCallbackScope | Preserve whole hardware callback lifetime, including silent printed-take fallback. |
| Hardware input snapshot and recorder | Preserve input validity, channel tail clearing, raw capture and diagnostics exactly once. |
| Plugin reprepare / missing graph | Preserve recorder feed before returning silence; preserve distinct return values. |
| Count-in | Preserve click state and asynchronous record transition; do not use segmented candidate. |
| Live input / monitor trim | Keep legacy for input-active or uncertain input state; do not duplicate trim. |
| Engine and post-fader capture | No segmented recording yet; preserve existing capture enable/disable scope. |
| Master, render tap, click | Preserve master/render-before-click ordering and meter transaction. |
| Control room | Process hardware block once; never include monitor in export tap. |
| End of callback | Preserve telemetry, live input cleanup and count-in completion. |

## Candidate policy

All eleven admission facts default false. The first three model outer
silence conditions, NOT permission to return early before existing recorder
and cleanup work. The remaining eight model a conservative playback-only
candidate. Unknown or unsupported facts retain legacy. The production gate
remains false even when every fact is true.

After any stateful segmented stage begins, never replay the full callback
via legacy. On interruption silence the affected output and preserve required
outer cleanup. Only rejection before any stateful dispatch may use legacy once.

## Remaining acceptance requirements

- Wire facts to real callback-owned state with explicit consistency checks.
  In particular hardwareInputInactive must prove absence of both active
  hardware input and live-monitor work, not just absence of fresh samples.
- Demonstrate graph/transport stability, input offset semantics, PPQ lifetime,
  recording coverage, printed takes, and count-in on actual application paths.
- Qualify controlled publication and dense performance from PR #268 and
  validate raw evidence with PR #269; review deadline misses separately.
- Test physical device playback/recording and plugin latency on target Windows
  hardware. No hardware evidence is provided by this change.
- Retain compile-time production lock until a separately reviewed integration
  and activation change. No change to ApplicationCore.cpp in this PR.

Exhaustive policy tests cover 2048 combinations, but do not certify the
actual production callback integration.
