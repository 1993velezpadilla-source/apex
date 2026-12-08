# Complete APEX playlist ecosystem — active implementation

User scope: finish the complete Pro Tools-style playlist ecosystem in APEX, optimize it and verify its real interactions. This is an ongoing implementation, not a claim that parity is complete. Keep Tools unchanged and preserve current audio, recording, persistence and checked history.

Reference: Avid's official Playlists View guide, retrieved 2026-12-01:
https://apps.avid.com/ProToolsHelp/versioncurrent/enu/Content/Pro%20Tools%20Reference%20Guide/Part5_Editing/Playlists_View.htm

## Resume

Source branch: `feature/mobile-portrait-playlist-ecosystem-20261201`, based on verified rename PR #188 (`028a14a4` documentation head, runtime `51832c87`). Previous audit is PR #187. Existing uncommitted AudioEngine/VST3 diagnostic edits predate this work and must not be staged or overwritten.

## Coverage and work remaining

| Workflow | Current status / next gate |
| --- | --- |
| Names and checked history | Rename WAV regression already verified: 61 assertions, zero failures. |
| Cursor/phrase navigation | Implemented preservation of the same project-sample phrase, batch isolation and selected-take reveal callback; actual panel keyboard regression passed in Windows Debug and Release. |
| Playback interaction | Implemented separate state/audition and structural-edit permissions, disabled structural menu entries, and failure feedback. Verify real controls, stopped/playing/recording/finalization/export transitions. |
| Live comping edits during playback | Still open: structural edits retain the stopped-transport gate. Add safe render-snapshot publication before permitting realtime composition; audition remains available. |
| Take visibility beyond 128 | Removed the 128-row cutoff consistently in view size, header, paint, hit testing and navigation; integer coordinate safety bound remains. 260-take geometry, hit testing and expanded-header bitmap suppression passed in the actual UI regression. |
| Waveform/time alignment | Replaced per-file thumbnails with immutable engine peak overviews; visible pixel windows reflect source crop, reverse, stretch duration, gain and fades. No source decode in paint. Portable geometry passed 63,069 checks in normal and UBSan builds; alternate-lane image regression passed in Windows Debug and Release. Not a full spectral visualization of arbitrary clip FX. |
| Paint cost | One track clip enumeration/index per paint, dirty-row culling and batched visible waveform columns. Measure runtime before claiming frame-rate improvement. |
| Main/target/audition identity | Existing separation preserved; new navigation test asserts unchanged identity. Continue save/reopen and export checks. |
| Copy/move phrase destinations | Added checked Move-to-Target using the same replacement planner: cut/source edges and target replacement form one history entry, with collision preflight on apply/undo/redo. Added real editor/PCM regression for forward/reverse and 1x/2x source stride, 8 redo cycles, stable IDs and newly recorded source material. Added Copy/Move to empty or duplicated Target via a checked generic transaction envelope. Metadata and all audio fragments publish together in one history entry; source and previous Target remain independently recoverable. Runtime regression includes both source/target identities, forward/reverse, two integral sample strides, repeated history and late destination recordings. Slicing restrictions remain. |
| Processed/mixed-rate comping | Still open. Preserve phase, fades, FX/automation and editable source state; retain safety guards until sample-equivalence tests pass. |
| Lane editing / clip transfer | Still open. Integrate existing trim/move/split/drag authorities rather than create competing edit models. |
| Ordering, rating and filters | Still open. Stable IDs and serialized metadata, checked commands, consistent header/panel ordering, undo and stale-menu protection are required. |
| View/role changes with history | Added role-aware history restoration for create/duplicate and new-destination transfers; changed lane metadata and late clips remain guarded. New runtime regressions pending. Removal/recording history need their own follow-up review. |
| Main versus alternate waveform | Compare the same impulse fixture through ClipRenderCore and the playlist panel, including stretch modes; inspect Main readRatio versus visualLength before claiming complete visual parity. |
| Keyboard compatibility | Verify native platform shortcuts and APEX equivalents without stealing global arranger commands. |
| Individual lane size | Still open; proportional group sizing exists. |
| Multiple unfolded tracks | Still open; current host owns one inline panel. |
| Empty insertion lane | Still open; requires checked clip drop/new-playlist transaction. |
| Recording and loop capture | Existing verified recording/history/recovery infrastructure must pass full regression; test interaction with navigation, finalization and unbounded take visibility. |
| Physical interaction | Windows mouse/keyboard and Pixel Fold touch acceptance remain required for full feature sign-off. |

## Current files and authority

Track owns stable playlist metadata. TrackPlaylistPanel owns phrase/batch UI selection; TrackList owns headers; ArrangementView/ArrangementViewCore own shared lane geometry, checked clip commands and viewport layout. MainComponent owns transport/export permission and viewport reveal. All new work is on the message/UI thread. Audio playback uses the existing published playlist visibility.

New `PlaylistWaveformGeometryCore.h` only maps project fractions to a bounded source window and fade envelope. The panel borrows the already-loaded immutable PCM overview; absent/loading audio remains undrawn until the engine supplies it. This avoids opening every take WAV and scanning all clips again for each lane. A new Windows workflow runs `APEX.Arrangement` in Debug/Release to exercise the actual panel and command suites before global app certification.

## Validation for this batch

- Local source-window/reverse/fade regression: 63,069 checks passed; same result with UBSan and no recovery.
- XML project parse and diff whitespace checks passed before initial publication.
- Follow-up uses the engine source-bounds contract for legacy sourceOffset and the shared audio fade curves; fractional source windows are tested without rounding their endpoints.
- Added `playlist.move.target.history.v1` against the real checked editor/history and shared identity renderer; runtime passed in Windows Debug and Release. It supplies explicit steady initial clip gain for sample comparisons and does not certify device monitoring transitions.
- New `playlist.workflow.interaction.v1` exercises real mouse phrase gestures, keyboard navigation, promotion dispatch, >128 row hit tests, playback-safe audition, failure feedback and rendered reverse/stretch impulses.
- Verified runtime source: `fb3ab42cc646fa19bf7c277fceddecf478f7b755`, tree `e4625bfacf8d8f75d2df4fe07575d741d6e1a150`. CI merge `9a76c3d1ebbe45e10a21c6920842564d2ea19e16` has the same tree (GitHub Git commit API checked).
- Full Windows Release: [run 46744259683](https://github.com/1993velezpadilla-source/apex/actions/runs/46744259683), **2,752,552 assertions / 2,021 groups / zero failures**. Application build and new/save/new/load startup probe also passed.
- Focused Windows Debug/Release: [run 46744259765](https://github.com/1993velezpadilla-source/apex/actions/runs/46744259765), both passed. Debug arrangement category: **200,807 assertions / 240 groups / zero failures**.
- New suites: interaction 847/8 groups, Move-to-Target 13,116/4 groups, transfer-to-new/duplicate 156,832/32 groups: **170,795 new passing assertions**. Full suite additionally covers batch, management, touch, session and WAV rename.
- Evidence archives and every manifest-listed artifact were verified against recorded SHA-256 and size. Compact manifests, suite totals, archive digests and provenance are committed in `APEX_PLAYLIST_ECOSYSTEM_20261201.evidence.json`. CI evidence grade is diagnostic; generated build trees report dirty. This is not an independently clean release attestation.
- Optimized Android Release [run 46744243883](https://github.com/1993velezpadilla-source/apex/actions/runs/46744243883) built and generated the APK. Full-shell audit [run 46744243839](https://github.com/1993velezpadilla-source/apex/actions/runs/46744243839) first failed before native compile because Maven Central returned HTTP 429; only the failed job was retried; **attempt 2 passed**, unchanged runtime source.

Complete the remaining rows, update their evidence and keep the branch/source/evidence recoverable in GitHub. Do not stop at a visual facelift or equate a passing build with full ecosystem parity.

Follow-up local validation: `PlaylistWorkflowTests.cpp` and `ArrangementViewCore.cpp` passed GCC C++17 syntax checks against JUCE 8.0.12 headers. The first Windows app attempt exposed an ambiguous integer/float `getLocalArea` call; this was corrected to an explicit integer rectangle. The initial image fixture also used a private overview builder and unsupported uint32 test formatting; both were replaced with public rendering and Colour comparisons. MainComponent local syntax is blocked by absent Signalsmith Linear headers; Windows/Android remain its authority.

New-destination checkpoint: `ClipCheckedCreatePlaylist` now accepts a generic checked child transaction. Copy and Move into a fresh or duplicated target run without child UI publication; metadata becomes Main/Target after successful audio staging. The source may itself be the old Target. Missing duplication references, unsupported processing and invalid modes reject before mutation. Dedicated new-destination regression covers all four action variants, 1x/2x source stride, reverse, own-target duplication, exact retained PCM, stable IDs and late material blocking Undo. All 32 new-destination runtime scenarios passed in Windows Debug and Release (156,832 assertions).

Large-take paint/memory follow-up: expanded TrackRow headers now bypass their full-component bitmap cache, including after height-zoom cache restoration; collapsing preserves the caller's requested buffering state. This prevents virtual take count from forcing a single very tall cached image. Actual cached-component presence is covered by the UI regression; no device FPS number is claimed.

## Main/alternate waveform follow-up (runtime pending)

`ClipRenderCore` previously applied inverse stretch after its component width already reflected the stretched timeline, shifting or truncating source transients. It also treated the fixed 16,384-column source overview as integer-sized buckets: for a 200-sample source that rounded 0.0122 samples/column up to one, and for non-divisible larger sources it distorted crop positions. Main now maps the retained source interval over its displayed width once, uses fractional overview density, and honors legacy Source Offset alongside explicit source bounds and reverse. File/buffer integer peak buckets retain their own geometry. This is a UI mapping change; source audio and processing are unchanged.

New `playlist.waveform.main.alternate.v1` uses the real Main and alternate renderers with known high/low impulse sources across **108 scenarios**: source lengths 200/65,536/65,539, explicit and legacy crops, forward/reverse, 0.5x/1x/2x stretch and Stretch/Vocal modes. It compares waveform-only image changes against no-waveform baselines and known source positions. Both modified implementation translation units and the test translation unit passed local GCC C++17 syntax checks against JUCE 8.0.12. Windows runtime is pending; earlier passing assertion counts apply only to the fb3ab42c checkpoint. No arbitrary-FX spectral or PitchOnly duration parity is claimed.

## Navigation and structural history follow-up (runtime pending)

Creating/duplicating a playlist or transferring into a new destination previously required the entire Main/Target snapshot and an exact audition state to match before Undo. A later listening/view choice could therefore block an otherwise valid audio transaction. `playlistMetadataMatches` now keeps ordered lane membership, names and all other metadata guarded while treating Main/Target separately. Create history restores roles owned by the command, preserves later explicit role choices when their lanes survive, and falls back to valid prior roles/audition when removing the created lane. Membership and audible state publish together through the existing track authority. The transfer child guard uses the same metadata comparison.

The 32 existing PCM transfer scenarios now exercise role/audition changes, repeated Undo/Redo, the currently auditioned created lane disappearing, stale metadata rejection, and the existing late-recording protection. New `playlist.create.role.history.v1` covers the actual New/Duplicate entry points, initial audition restoration, subsequent Main/Target/audition navigation and playback rejection over repeated history. Both the real editor and tests passed GCC C++17 syntax checks; Windows runtime pending. This change does not relax project, transport, clip processing, source snapshot or new-recording checks.

## Removal history and host-key routing follow-up (runtime pending)

Removal now uses the same role-aware metadata restoration. Undo/Redo can retain a later Main/Target/audition choice on surviving lanes. Redo still refuses to delete the current Main, Comp Target or auditioned lane, and exact clip membership and source snapshots remain checked. The real management regression retains its 32 audio-cache identity cycles and adds navigation across removal history, protected roles, and late-material rejection.

Playlist-local shortcuts no longer consume Ctrl/Command chords. The concrete conflict was Ctrl+Shift+S: all current host key-binding profiles assign it to Project Save As, but the panel previously accepted any Shift+S lacking Alt and could audition instead. The UI regression now checks host combinations return unconsumed and cause no playlist mutation. Existing Shift+S, Shift+Alt+Up and Shift+Alt+M APEX equivalents remain. The official Avid guide uses Start-based Windows commands and Control-based Mac commands; native platform shortcut parity remains open and these equivalents are not labeled identical Pro Tools shortcuts.

Live structural comping remains gated deliberately: `ClipManager::getLock()` documents a message-thread mutation lock and audio-thread try-lock around the render loop. Allowing compound create/delete edits during playback without staged immutable publication risks skipping render blocks. Implement publication/lifetime protection and callback continuity tests before changing that permission.

## Work continuation — Main/alternate fade envelope (runtime pending)

Resumed directly from `d4f876d0` in PR #189. Main waveform columns now use `PlaylistWaveformGeometryCore::fadeGain` with the processed timeline length, project-pixel centre and actual engine curve indices, mirrored through `ArrangementView`. Reverse still applies only to the source window. Audio DSP, history and Tools are unchanged. The existing Main fade-handle overlay is not modified or certified by this waveform correction.

The actual-renderer parity suite retains 108 impulse fixtures and adds 24 constant-amplitude envelope scenarios (four curve pairs, forward/reverse, 0.5x/1x/2x Stretch). The constant-amplitude source is dense enough that both painters aggregate many samples per column, avoiding a sub-sample waveform artifact. Tests compare image differences with the no-PCM baseline and normalized envelope with the engine curve oracle. Runtime and device results remain pending; do not reuse earlier assertion counts for this commit.

Next gate: focused Windows Debug/Release and full regression; inspect any failed fixture before allowing advanced processed/mixed-rate comping, lane editing or realtime structural changes. Keep Main untouched until the original roadmap and physical acceptance are satisfied.

## Processed comping prerequisite — snapshot timeline collision parity (runtime pending)

Advanced comping audit identified dry-duration reads in persisted replacement spans, destination collision guards, duplicate-target planning and overlap checks. The live and snapshot paths now share a bounded, rounded processed-duration calculation. Added `playlist.processed.span.v1` covering 48 live/state combinations, half-open stretched-tail collisions, and invalid/overflowed durations. The current processed-range and fractional-stride rejection gates remain in place: this is a safety prerequisite, not permission to slice processed audio. No realtime mutation, DSP, Tools or original files changed. Next: certify this gate and design an exact retained-reader/DSP phase contract.

## Mixed-rate identity comping — exact source-index proof (runtime pending)

The stopped-transport checked slice planner no longer categorically rejects fractional source strides. Candidate retained windows are rounded to integer source bounds and compared against the real identity fallback reader at every retained project sample; mismatched or invalid reads reject the entire transaction. Integral strides retain their constant-time path. Fractional proofs are bounded to 262,144 samples per retained fragment to avoid unbounded UI-thread work; longer fractional fragments remain gated. Active processing, partial fades, unsupported automation and crossfade protections remain. Added seven-rate forward/reverse source-index tests and expanded the existing real checked Move/Undo/Redo PCM fixture to 44.1/48/72/96 kHz source audio at 48 kHz project rate. This is not a general resampler or processed-DSP slicing implementation, and runtime certification remains pending.

## Mixed-rate optimization — staged checkpoint (runtime pending)

While PR #189's `80cae4da` Windows CI runs, stage an independent follow-up branch without advancing that PR head. Prefix cuts have identical reader coordinates; aligned dyadic and bounded odd-denominator rational ratios admit a mathematical translation proof. Monotonic endpoint checks ensure valid source bounds. Other fractional cuts retain the 262,144-sample proof cap. Isolated C++17/UBSan harness using the proposed proof and the engine reader's rounded-index formula: 11,888 scenarios, 4,194 accepted (4,081 fast path), 6,181,267 compared source indices, zero mismatches in accepted cases, including eight long 588,000-sample cuts. The actual JUCE suite adds those long cases; full integration remains pending. No DSP/Tools changes.

## Whole processed transfer — staged checkpoint (runtime pending)

On the independent mixed-rate phase optimization branch, relax the blanket processed-duration rejection only for complete clips with no additional clip FX, Vocal Tune state, automation or active normalization. Whole clip transfer and off-range duplicate preservation use the processed timeline span and retain the exact editable source state and immutable cache. Partial stretched selections still fail before mutation. Added six checked editor workflows (three stretch ratios, Copy/Move, reverse, shaped fades, shared source cache, eight history cycles and partial-cut rejection). These are state/history assertions, not processed audio sample-equivalence certification. Do not promote the staged branch until Windows Debug/Release and full regression have passed and the processed renderer has been separately verified.

## Alternate lane interaction — whole-region selection (staged, runtime pending)

Independent follow-up branch adds desktop double-click whole-region selection in the alternate playlist timeline. It uses the actual processed extent, rejects ambiguous overlaps, preserves the existing header rename action and leaves direct touch behavior unchanged. The actual panel regression exercises selecting beyond the dry clip end, promoting exact bounds through the existing checked callback, half-open boundaries and overlap rejection. No new destructive editor, no live comping permission changes. Windows runtime and Android touch acceptance remain pending; do not describe this as full direct lane editing.

## Alternate lane Split at Cursor — staged (runtime pending)

Added an explicit Split Clip at Cursor action inside the existing Navigate / Transfer submenu, preserving the 14 primary radial slots. Mouse or touch can position a zero-width cursor; the action goes through MainComponent and ArrangementView to the checked clip transaction. The stopped-transport path uses the existing exact source-window, fade, attachment, collision and project-lifetime guards, and one global Undo/Redo entry. No partial processed cuts, live edits, ambiguous overlaps, locked clips or audition edits are enabled. Six forward/reverse and source-rate integration fixtures compare exact static PCM, reject invalid cuts and exercise eight history cycles. Full runtime and physical touch acceptance remain pending. Split generates two new clip identities; original identity is restored by Undo. No original WAV mutation.

## Alternate lane Trim to Highlight — staged (runtime pending)

Added an explicit non-destructive Trim Clip to Highlight action in the existing Navigate / Transfer submenu. It shares the stopped-transport checked Split transaction and retains exactly one source interval. The source WAV is untouched; undo restores the original clip ID and complete metadata. No-op, multi-clip, overlapping original, active audition, locked, unsupported processed and partial-fade selections fail before mutation. Expanded six split fixtures into 24 split/left/right/both-edge PCM/history scenarios, plus real panel callback selection tests. The interaction uses a range highlight, not direct edge handles; edge drag, timeline Move and physical Android validation remain pending. The trimmed clip receives a new ID, stable during redo. Runtime tests not yet executed.

## Alternate lane timeline Move — staged (runtime pending)

Alt+mouse drag moves an identity-path clip horizontally within its own alternate lane, with a preview and a single checked command on release. It preserves the live clip ID and cache, rejects changed drag context, overlaps, stale history, locked clips, audition/recording/export/playback and unsupported DSP/automation. Escape cancels the preview. Direct touch, cross-lane drag and snap-grid integration remain pending. Expanded editor fixture to 30 split/trim/move scenarios; six new move scenarios check shifted static PCM, same live ID, rejected late-recording collision and eight history cycles. No runtime result claimed. No Tools, Main or original WAV changes.

## Alternate lane Move — arranger snap and one-shot touch gesture (staged)

Share the native arranger grid and horizontal lock with alternate timeline movement; Free remains sample-exact. Preview and release use the same snap callback. ClipEdge retains existing main drag behavior (not a new edge snap system). A one-shot Arm Touch Move action in Navigate / Transfer reserves the next direct touch drag on the chosen lane, without changing ordinary phrase selection. Multi-touch cancels through the existing touch gate, Escape cancels, and stale project/layout/state/transport conditions reject release. Physical Android acceptance remains required; do not claim device certification. Added actual panel mouse preview/commit and cancellation regression plus native snap/lock tests. Direct edge trimming and cross-lane drag remain pending. No new DSP or Tools changes.

## Alternate lane direct edge Trim — staged (runtime pending)

Shift+Alt+drag near an alternate clip edge or the one-shot Arm Touch Trim action previews an inward trim. The existing checked Trim callback commits only on release, with the native snap/horizontal-lock policy, source context guard, single history entry, multitouch cancellation and Escape. Outward extension is intentionally not enabled. Tests simulate actual mouse edge drags for both edges, cancellation, no mutation during preview and outward no-op. Device touch and Windows integration remain pending. No DSP/Tools or original WAV changes.

## Cross-playlist drag — staged (runtime pending)

Extend existing identity-preserving stopped-transport movement to a different visible alternate lane of the same track. Preview follows the destination row, vertical-only drops preserve sample start, diagonal drops use existing snap, and the same checked command validates source/destination collisions and stable history. Both lanes must remain alternate, with no audition, incompatible DSP or automation. Main, other tracks and occupied intervals are excluded. Added 12 cross-lane PCM/history scenarios, including same-time and shifted moves, destination collision rejection and late-source recording protection. No runtime or physical Android certification claimed. No changes to Tools or source WAVs.

## Direct edge extension — staged (runtime pending)

Allow one-edge outward trim for integer-stride identity audio, preserving original reader indices in forward/reverse. Clamp preview to available cached source samples and timeline zero; a fade on the expanded edge, legacy inconsistent offsets, fractional stride, active normalization, additional DSP or automation fail closed. Extension shares the existing checked replacement/history transaction and collision preflight. Added 12 source-index fixtures and actual panel outward clamp test. The new clip receives a new ID, original restored by Undo. Physical touch, real PCM/history extension and Windows validation remain pending. No source WAV writes or DSP/Tools changes.

## Live comping — publication groundwork (staged, not connected)

Audit: AudioEngine.h uses ScopedTryLock around ClipManager list traversal/render in processTrackNodeExt and processFlat, and pattern rendering; the graph path explicitly logs skipped clip rendering on contention. ClipManager owns raw clip pointers in an OwnedArray and deletes them under its lock. Playlist visibility also holds that lock. Merely relaxing the transport guard can therefore lose audio blocks or expose inconsistent lifetime. Added a standalone bounded single-writer/multiple-reader immutable snapshot exchange with three preallocated slots, lock-free atomic pin counters, explicit saturation, move-only read leases and writer-side reclamation. JUCE arrangement tests cover pinned generations, saturation, and four concurrent readers. This is not an AudioEngine integration: renderer state, PCM/FX lifetime, block-boundary selection, retained lease fallback, timeline publication and device callback continuity require a separate verified implementation. No live structural edit guard changed. No DSP changes.

### Live publication V2 — block lease contract

Standalone Linux C++17 UBSan stress of the exchange algorithm (transcribed header, not linked JUCE): eight readers, 200,000 publication attempts, 89,818 accepted, 110,182 deferred, 3,760,667 retained-generation reads, 481,365,376 word checks, 2,356 bounded acquisition fallbacks, zero coherence/order errors and zero destructors on reader threads. This is not ThreadSanitizer or a hardware/audio dropout benchmark. Added a block-coordinator reader which retains the last lease when acquisition fails and resets on exchange change; workers must finish before advancing. Added block-boundary and project-isolation tests, reader startup barrier and monotonic-generation check. Renderer audit: renderClip uses per-ID tuned PCM, cache generation, smoothing/DSP maps, clip automation, region plug-ins, Tape Stop and crossfade state. A cloned raw Clip pointer alone cannot safely replace all these lifetimes. Next gate: publish immutable render descriptors with pinned PCM and explicit attachment lifetime, then verify actual callback output. Existing engine remains unchanged and structural edits remain stopped-only.

### Live publication V3 — detached identity render descriptor (staged)

New experimental immutable descriptor captures clip ID, track/lane, source window, project-time extent, reverse, steady gain/pan and fade shape while pinning CachedAudio PCM. The render path uses the existing source read and gain/fade cores, no live Clip pointer, cache lookup, allocation or ownership mutation. Capture requires explicit proof of no attachments and settled gain/pan; unsupported stretch/pitch/normalization/crossfades fail closed. A whole snapshot can render one track into preallocated stereo blocks. Added 24 JUCE fixture cases comparing to existing static identity renderer across mono/stereo, forward/reverse, 44.1/48/96 kHz and 31/128-sample block partitioning, including cache unload and clip destruction. The oracle is offline, not the device callback; dynamic gain/pan state, real-time effects, Vocal Tune, automation, transition smoothing and production routing remain unresolved. Runtime tests pending. No AudioEngine integration or structural playback gate changes.

### Live publication V4 — constant-sum transition (staged)

Added a 5 ms smoothstep constant-sum generation handover using two pinned leases. Equal correlated samples remain unchanged, and endpoints select the old/new generation exactly. The block coordinator holds both generations until workers finish the block; rapid publication is deferred/coalesced rather than restarting a partially completed fade. The experimental identity renderer uses caller-owned preallocated stereo scratch per worker and only mixes the outgoing generation over the remaining transition samples. Tests cover endpoints, monotonic weights, correlated copies, actual detached PCM under seven block partitions, saturation, rapid publication and project isolation. No device/engine integration, real-time plugin state, dynamic smoothing, transport discontinuity policy or CPU measurement yet. Five milliseconds is an initial engineering default, not a validated listening result. Existing transport guard remains active. New tests pending CI.


### Live publication V5 — transport discontinuity contract (staged)

Added an opt-in transport-aware segment coordinator around the immutable transition reader. Contiguous project-sample segments at the same rate and epoch preserve fade progression; seek, loop wrap, explicit restart epoch, sample-rate change, project/exchange change and reset discard the outgoing lease and reacquire the latest generation. Invalid or overflowing ranges fail closed. The future callback caller must segment loop wraps and join workers before advancing, and supply explicit transport epochs. Added six discontinuity fixtures and invalid-segment/project-isolation coverage. This is not a production AudioEngine integration or an audible seek/loop smoothing guarantee. Existing structural edit gate remains active. CI pending.


### Live publication V6 — actual callback shadow audit (staged)

Opt-in research/QA attachment to the sequential live routing callback before live input, track FX, fader and routing. The caller supplies one complete identity-track snapshot and prepared capacity, with setup/teardown after callbacks drain. The coordinator follows the existing effective transport and explicit plugin seeks. Preallocated scratch renders the shadow signal without modifying the audible legacy buffer; steady blocks count parity mismatches above 1e-6, transition blocks are counted separately, and failed clip-lock reads or insufficient capacity reject comparison. No UI or shipping code enables the attachment. The current engine wraps loops between callbacks; within-block loop segmentation, explicit UI restart epoch, snapshot production/eligibility, actual callback fixture and physical continuity/performance still require certification. Tests added for shadow audit logic, not yet executed. No change to DSP, structural edit permission, original files or Main.


### Live publication V7 — real routed callback parity fixture (staged)

Added a JUCE arrangement-category regression in the existing production AudioEngine harness. Deterministic 44.1 kHz stereo WAV, actual ClipManager/cache/routing/transport, warm-up of existing ramps, five callback sizes (31/64/128/256/512), twelve successive immutable publications, and an intentionally empty shadow snapshot to prove mismatch detection while the audible master buffer remains unchanged. The steady pre-track parity and output invariance assertions use 1e-6 tolerance. This is a deterministic sequential callback regression, not simultaneous publication stress, CPU timing, hardware dropout certification, or a production playback edit feature. CI pending. No audio engine or Tools changes in this phase.


### Live publication V8 — concurrent callback publication stress fixture (staged)

Extended the real engine fixture with 768 prebuilt immutable snapshots, a single publisher thread issuing eight attempts per round, and 96 actual routed callbacks cycling through 31/64/128/256/512 samples. All live clip and PCM capture occurs before the writer starts. Control/test-thread round coordination bounds workload; scheduling may serialize individual attempts, so this does not prove simultaneous execution at each publication. Assert accepted/deferred ownership, total attempts, complete steady/transition accounting, finite and unchanged Master PCM, no additional mismatches or rejects, and drain retained/coalesced generations before the existing deliberate mismatch. CI has not yet executed this fixture. Not a deadline benchmark, ThreadSanitizer result, hardware dropout test or shipping playback edit feature. No DSP or production engine modifications in this phase.


### Live publication V9 prerequisite — complete track capture contract (staged)

Added a control-thread all-or-nothing identity track snapshot builder. It requires a complete stable enumeration in legacy order and explicit attachment/settled gain-pan proof per audible clip; rejects duplicate IDs, foreign track entries, missing PCM, incompatible clip processing and excessive list sizes. Hidden alternate takes and muted clips are omitted exactly as in the legacy render loop. No partial generation is returned. Empty audible tracks are legitimate silent snapshots. Tests cover order, hidden takes, invalid context, duplicate and foreign IDs, missing PCM and unsupported DSP. This helper does not acquire the clip-manager lock, prove caller enumeration completeness or establish attachment eligibility itself, nor authorize live structural edits. Current V6–V8 recovery CI is pending; audible activation remains gated. No production DSP or Tools changes.


### Live publication V9.1 — coalescing control-thread publisher (staged)

Added a single-writer revision-gated publisher with one pending immutable generation. Newer committed edits supersede older pending snapshots, failed capture invalidates pending work, stale revisions cannot overwrite newer staged revisions, and a saturated exchange retains pending ownership for one retry per control tick. Tests use the actual three-slot exchange and pinned generations to verify saturation, coalescing, retry and stale/invalid capture rejection. The caller must supply monotonic project revisions, stable capture, tick scheduling and the downstream sink lifetime; no editor notifications or audible activation are wired yet. Previously published generations remain valid immutable snapshots but may be obsolete after a failed capture; do not enable audible substitution without a separate invalidation/fallback policy. CI pending. No production DSP or Tools changes.


### Live publication V9.2 — checked editor commit notifications (staged)

Added a message-thread dirty notification with track ID, monotonically increasing view-lifetime revision and applied/undo direction to the five outer checked playlist transaction callbacks (rename/delete, create/duplicate, alternate move, split/trim, transfer). Notifications follow playback visibility and crossfade refresh, and nested child transactions remain silent. The listener contract is mark-dirty only; no capture under command execution. Expanded create/duplicate role-history fixture to assert exact revision increments on successful apply, Undo/Redo and no increment for rejected playback edits across four variants and eight history cycles. No listener wired to the publisher yet. Direct Main/Target/Audition navigation, recording, general edits, project/session lifecycle and eligibility invalidation still need coverage before audible activation. CI pending; existing stopped-transport guards intact.


### Live publication V9.3 — visibility publication revisions (staged)

Added a runtime-only control-thread revision per track, advanced after the shared publishPlaybackVisibility pass has updated all clip flags. This covers the existing Main/Target/Audition UI publication routes and RecordCommands Undo/Redo publication; conservative all-track invalidation also covers repeated publication with unchanged visibility. No callbacks, capture or publication of audio under this lock. Tests exercise navigation, repeated visibility publication and playlist-state restoration without revision rollback. Recording-style republication is simulated, not a physical recording test. The actual recording finalization and every non-playlist clip mutation still require end-to-end coverage; the snapshot consumer must coalesce these revisions and respect project lifetime. CI pending. No audible activation or structural guard changes.


### Live publication V9.4 — track synchronization adapter (staged)

Added a control-thread per-track synchronizer that observes visibility revision, committed edit revision, PCM cache generation and sample rate. A stable tick captures the complete track under the existing clip lock, stages a new immutable generation and attempts one publication; unchanged ticks do not recapture, saturation defers, suspension discards stale pending work, and cache revision changes detected during capture reject the candidate. Explicit invalidation supports attachment changes. The caller must establish a quiescent stable capture window, own project/track/sink lifetimes and schedule ticks; no shipping timer, audible substitution or live structural edit permission is enabled. Tests exercise initial capture, coalescing, unchanged ticks, deferred retries, suspension and sample-rate changes with a controlled sink. Actual application ownership and callback invalidation gating are still required; CI pending.


### Live publication V9.5 — shadow audit safety gate (staged)

Added a lock-free 32-bit permission/epoch token to the opt-in audit, with single control-thread suspend and resume requiring a fresh successful publication. Callback resets its transition reader on epoch changes; comparison ignores stale block permissions. This is diagnostic only and does not guarantee atomic revocation of audible playback. Invalid/missing routing resets the shadow transition coordinator. Tests exercise suspend, stale resume rejection, fresh publication, and suspend/publish/resume between begin and compare. Application owner must still wire lifecycle invalidation and synchronizer ticks; no audible route or structural playback editing is enabled. CI pending.


### Live publication V9.6 — engine-owned diagnostic session (staged)

AudioEngine now owns the optional synchronizer/session alongside its shadow audit, with explicit test-only configuration, control tick and invalidation APIs. Suspend before changed-stamp capture, resume only following fresh publication, retire session before audit destruction on subsystem replacement, releaseResources or device prepare (including same rate). Existing standalone audit fixtures remain supported. Caller must drain callbacks before configuration or destruction, invalidate before track deletion and supply stable attachment proof. Added engine lifecycle fixture covering capture, suspension, explicit invalidation, device restart and project replacement. No application timer or shipping enablement, no audible replacement. CI pending.


### Live publication V9.7 — drained engine eligibility resolver (staged)

Added a test-only control tick that rejects unproven callback drain/stability and inspects actual legacy gain/pan ramp state only during a caller-certified drained interval. Initial ordinary clip gain ramps from zero, so a new nonzero gain clip is rejected until settled. Exact gain/pan equality is deliberately conservative. Any connected clip-region plugin, automation or vocal-tune subsystem is rejected for audible clips until a race-free per-clip absence proof exists. Added actual callback warmup and gain change regression. Caller revisions must advance or explicitly invalidate when proof changes. No automatic application timer, shipping audio substitution or live structural guard change; the ordinary full application has connected subsystems and is not yet eligible. CI pending.


### Live publication V9.8 — individual clip attachment eligibility (staged)

Replace global subsystem rejection with per-clip checks during the caller-certified stable drained diagnostic tick: region plugin published entries, Vocal Tune editing state and rendered source, immutable automation lanes for gain/pan/fades/pitch/stretch/Tape Stop and legacy track Tape Stop. Disabled matching automation lanes are conservatively rejected. Unrelated lanes and connected empty region host no longer prevent identity capture. Added engine fixture for unrelated automation, disabled clip-local lane, legacy Tape Stop and eligibility recovery after removal. No actual Vocal Tune or loaded-region-plugin attachment fixture in this phase. Caller still must invalidate on every relevant attachment or gain/pan change; automatic application control tick and audible substitution remain disabled. CI pending.


### Live publication V9.9 — automatic eligibility invalidation on drained ticks (staged)

Re-evaluate all audible clips of the diagnostic track on each caller-certified stable drained tick. A change in aggregate attachment/steady-ramp eligibility forces suspension and fresh capture without requiring an editor revision increment; unchanged eligibility avoids redundant snapshot publication. Explicit invalidation and session teardown clear remembered proof. Tests reuse identical revisions across initial gain warmup, gain edits, attachment addition/removal and unrelated automation; assert idle once stable. This is a control-tick check, not immediate event delivery or a realtime safety gate: the caller must still provide a stable interval and schedule ticks, and ordinary clip edits must publish their existing revisions. No shipping timer, physical device certification or audible substitution. CI pending.


### V10.1 — certification hardening (staged)

Reject delayed edit revisions within a diagnostic session even across suspension; stale ticks discard pending candidates without publishing. Recheck the source stamp after successful exchange publication before certifying the generation as current. Regression fixtures cover stale pending work, suspended revision ordering and a source visibility change during publication. This does not revoke an already stored exchange slot; the managed audit must remain suspended until a fresh valid tick. V9.4 focused regression passed. V8.2 Debug retry and latest integration CI remain pending. Do not enable production rendering or periodically drain device callbacks.


### V10.2 — exact audible render-state detection (staged)

Drained diagnostic ticks compare ordered audible clip stamps (stable identity/lane, timeline and source bounds, fade lengths/curves, time-pitch mode, gain/pan/pitch/stretch/fine/formant and processing flags). Direct edits that leave the aggregate proof unchanged now invalidate capture without an editor revision increment; UI-only rename is ignored. Tests cover direct move, fade, reverse, atomic pitch target, mute and playlist visibility at a fixed revision. Cache generation remains a separate stamp. This is a control-thread vector scan, not an RT detector; it does not guarantee immediate invalidation between ticks or certify active DSP histories. V9.1 full Windows and focused regression passed. Latest accumulated CI pending; no shipping timer or audible activation.


### V10.3 — explicit transport command epoch (staged)

V10.2 bb13aa1 passed all seven workflows; focused Debug and Release each report 842,973 passed assertions, zero failures. Retain that certified base unchanged. Introduce a lock-free 32-bit explicit transport command epoch for play, pause, record and message-thread setPosition (including stop), independent of normal audio-thread sample progression. Feed it into the actual shadow callback coordinator so same-position seeks discard previous generation history. Existing plugin seek and positional discontinuity handling remain. Real routed regression verifies identical master PCM, direct adoption after same-position seek, and no epoch changes during ordinary advancement. The epoch is diagnostic metadata, not an atomic position/command transaction; cross-thread commands can still straddle a callback. Loop segmentation, shipping control integration and audible substitution remain disabled. CI pending for V10.3.


### V10.4 — loop-boundary diagnostic coverage (staged)

The existing AudioEngine renders the entire graph callback at one contiguous position and wraps the transport cursor afterward. This is not sample-accurate loop audio. Detect blocks that cross the end (including short loops requiring multiple wraps), reset shadow history and count them separately from parity comparisons/rejections. Blocks ending exactly at the loop end remain eligible; the subsequent position jump resets transition history. Tests exercise exact edge, multiple-wrap exclusion, recovery and signed boundary arithmetic using real routed engine callbacks. No change to production loop PCM, graph segmentation, transport advance or master fade. V10.3 certification pending; V10.4 certification pending.


### V10.5 — sample-accurate segment preflight (staged)

Allocation-free loop planner preflights the entire callback in constant time before any dispatch, including normalized out-of-range cursors, exact exclusive loop end, short loops, output offsets, discontinuity flags, next cursor and caller-defined segment budget. Reject overflow/invalid contexts and refuse partial dispatch on budget exhaustion. The real shadow coverage gate uses a one-segment budget to preserve V10.4 conservative behavior. Exhaustive small-loop tests compare every sample to a per-sample cursor oracle; edge tests cover signed maximum and extreme short-loop work budgets. Actual graph segmentation remains blocked: live input currently requires full callback sample count and reads offset zero; automation clock, plugin playhead, PDC and master contract require an explicit segmented dispatch design. No audible changes. V10.3 focused Debug/Release, PDC and repository checks passed; V10.4/V10.5 CI pending.


### V10.6 — bounded hardware input windows (staged)

AudioEngine supports an explicit non-owning hardware input window with offset/count validated against the actual valid input extent and buffer capacity. Existing full-buffer setter resets offset to zero; legacy callback length matching remains. Monitoring and trim-meter eligibility share the window guard; monitor mixing reads the requested offset for both channels. Invalid windows clear the input view; missing physical channels still reject routing. Real routed regression uses nonuniform mono/stereo PCM and compares three separate contiguous callback windows with the full callback, plus invalid bounds and channel rejection. This does not yet split a production graph callback, record taps, automation or plugin playhead. Caller must retain input lifetime and reset the view after dispatch. CI pending.


### V10.7 — per-take hardware callback coverage (staged)

V10.3–V10.6 all workflow conclusions are successful. Replace the wet-take boolean with a bounded monotonic sample coverage ledger initialized by AudioCallbackScope. Legacy full-block tap delegates to offset zero; segmented callers may offer segment-local stereo with chronological callback offsets. Duplicate/overlapping/out-of-bounds claims are rejected; missing preceding samples and final tail are filled with silence, before/after real PCM in order. Claims precede writer enqueue; writer failure stops the take rather than retrying the same samples. Monitor-Off dry fallback claims its original zero-based span, never overlaps a prior wet segment. Dry capture continues once per device callback. Exhaustive coverage arithmetic tests added; focused CI watches RecordingEngine. No production segmented graph dispatch or loop-take routing changes. Actual segmented disk recording and callback integration require further end-to-end evidence; V10.7 CI pending.


### V10.8 — shared live segment timeline (staged)

Publish automation PPQ, PPQ-per-sample, rolling state and hosted plugin playhead from a single captured transport snapshot before live graph dispatch. The existing callback calls this once, using real transport state even during the legacy stop-fade continuation. Real engine tests compare both clock consumers across variable callback sizes, tempo changes, exact loop wrap, seek and stopped callbacks. Offline bounce is unchanged. This does not make asynchronous playhead field reads transactional and does not implement per-segment graph dispatch, record tap integration or sample-accurate audible loop rendering. V10.7 repository checks passed; focused and full Windows CI pending at authoring. V10.8 CI pending.


### V10.9 — bounded real graph dispatch proof (staged)

V10.7 and V10.8 all workflows passed. QA-only explicit AudioEngine entry point preflights entire output and loop plan, refuses active recording/hardware input/post-fader capture, and dispatches each segment through the existing real process path using nonzero output offsets. Each segment receives existing graph routing, PDC, automation/playhead and discontinuity handling. An outer automation lane pin spans subcallbacks. Fixture owns transport and graph; no concurrent edits. Tests verify unchanged output on budget rejection, sentinel preservation, audible finite PCM, exact wrap cursor and short multiple wraps. This is not the production ApplicationCore callback: meters, master bus FX, recording, graph generation pinning, PDC authority consistency and RT deadline require dedicated integration evidence. No new PDC algorithm or measured latency claim. V10.9 CI pending.


### V11.0 — segmented master PDC sample proof (staged)

Add independent chronological PCM oracle for the actual MasterPdcCore at 1, 73, 733 and 4097 samples of declared latency, 100,000 stereo frames per delay, variable partitions, scratch chunking and repeated ring wraps. Add routed AudioEngine fixture with a silent track reporting 73 samples of latency and a newly audible source: prewarm the compensation ring, dispatch a 512-sample output across 192/192/128-sample loop segments, verify initial silent delayed history, subsequent audible signal, finite PCM and exact final cursor. This fixture tests legacy master compensation with synthetic latency metadata, not an actual external plugin or V2 graph authority handoff. No production PDC or loop changes. V10.9 workflow list was empty at initial check; V11.0 certification pending.


### V11.1 — hosted physical latency fixture (staged)

Under existing APEX_ENABLE_TEST_HOOKS, add a real JUCE AudioPluginInstance with a fixed 73-sample stereo delay ring and matching reported latency. Exercise the production PluginChainCore host path across 48 variable blocks and compare every output sample to a chronological delay oracle. Publish the actual chain and reported latency into the AudioEngine and verify the hosted processor consumes exactly 512 frames across 192/192/128 loop segments; budget rejection consumes no frames. No external VST binary, no production plugin code changes and no graph PDC V2 authority handoff proof. V10.9/V11.0 workflow lists still empty when checked; V11.1 pending.


### V11.4 — master and click segment prerequisites (staged)

Fix ClickRoutingCore using active slice length instead of prepared capacity when copying and carrying tails, reject negative offsets, reset pending state on prepare. Preserve existing latest-tail-wins policy when clicks overlap; no polyphonic click-tail redesign. RenderSourceEngine supports checked callback-relative capture offsets; MasterBusEngine forwards an optional offset (default zero preserves existing callers). QA-only stage hooks preserve actual graph preflight, clock, PDC and transport checks; fixture exercises real master plugin chain, click generation before each slice, master capture before click sum and slice-specific fade. Tests also cover short-buffer PCM oracle and tap offsets. Production ApplicationCore segmentation remains disabled; count-in, overlapping click bursts, meter aggregation, control room, recording and deadline/physical-device certification remain outstanding. CI pending. Based on verified PR #227 HEAD bd76e817 (seven workflows successful), not independently identified V11.2/V11.3 commits.


### V11.5 — chronological overlapping click tails (staged)

Replace latest-tail-wins with a prepared mono future-sample accumulation ring shared by the stereo click mix. All overlapping bursts sum in chronological order, with no retained source pointers, per-voice scan, or callback allocation. Capacity is established from the actual prepared sound bank; oversized tails reject the whole event before mixing, invalid blocks do not advance the ring, and duplicate tail consumption within one valid block is idempotent. Add production ClickRoutingCore PCM oracle across five prepared capacities (1/7/31/192/512), varying block lengths, dense overlapping accent/regular events, final drain and reset. No normalization/limiting of extreme repeated clicks, no count-in or production loop activation. CI pending; V11.4 had 2/7 green and five running at branch creation.


### V11.6 — complete-callback master metering (staged)

Add explicit audio-thread segmented meter transaction to MasterBusEngine. Two prepared stereo buffers capture pre/post-fader samples at chronological callback offsets; the existing render tap retains post-ceiling/dither samples for legacy peak/clip publication. Only complete coverage commits all three meters, exactly once per callback, preserving sample-peak decay, true-peak interpolation at original block boundaries, rolling RMS and LUFS histories. Reject duplicate/out-of-order/oversized coverage without publishing, cancel clears transaction metadata (not already processed DSP). Ordinary master calls retain the prior path; no production segmented caller. Fixture compares actual full versus 192/192/128 MasterBusEngine processing over 96 callbacks (49,152 frames each), with ceiling/dither off and settled gain, plus incomplete/duplicate/cancel cases and actual graph stage integration. No claim of BS.1770 conformance, cross-thread atomic meter snapshots, limiter gain-reduction aggregation, or physical-device/RT timing certification. CI pending.


### V11.7 — independent count-in sample clock (staged)

Count-in advances on a chronological sample clock independent of the stopped project cursor. Freeze tempo, beats/bar and denominator at arming; generate accented beat zero and rounded beat positions in half-open slices, cap final step to remaining duration, report completion once. Packed atomic generation/remaining prevents stale audio updates overwriting newly armed/cancelled countdown; single control writer and drained prepare required. Actual ClickEngine uses count-in clock for its clicks; ordinary playback click grid unchanged. Fixtures compare beat positions, duration, completion and cancel/rearm across 4/8/16 denominators and four partitions, plus two actual click engines with different stationary project cursors. Existing application asynchronous record handoff and UI mirror are not made generation-transactional here; no sample-accurate record start, no production loop segmentation, no concurrent control stress or target lock-free qualification. CI pending.


### V11.8 — full callback monitor composition proof (staged)

Add QA-only PlaylistSegmentedMonitorProof composing actual AudioEngine graph slices, click generation, master bus, complete-callback master meter transaction and one ControlRoomEngine call after successful full coverage. Preserve render tap before click/monitor; scope cancels incomplete meter transaction on failure. Active count-in is rejected (record/input already excluded by graph proof), no partial graph replay. Fixture uses actual nonzero stereo clip, variable wrap partitions, nonzero hardware offset, rejected budget/count-in, mono/dim independent PCM oracle, monitor peaks, mute with click enabled, untouched sentinel regions and nonzero stereo render tap. No shipping caller, monitor algorithm changes, hardware routing certification or concurrent control mutation support. CI pending.


### V11.9 — full callback certification coverage (staged)

QA composition rejects mismatched prepared click/control-room capacities before graph or master processing. Invalid click block clears stale current mix without consuming tails. Add real nonzero stereo graph with hosted 73-sample master processor over 96 variable callbacks and 32/192/509-sample loops, independent per-frame cursor arithmetic and direct full-block ControlRoomEngine reference, monitor peaks, phase/width and sentinels. Explicit reject tests for undersized stages, live input, post-fader capture, and injected master-plugin transport restart after first slice; incomplete meter/monitor publication rejected, subsequent explicit seek permits new callback. No rollback of partial DSP, no physical device or realtime deadline measurement, no active recording/count-in or production callback activation. CI pending. Earlier V11.4–V11.8 runs 9 successful, 14 running at authoring.


### V12.0 — production safety gate (NOT release activation)

Add a compile-time disabled production gate, asserted in ApplicationCore's existing device path, and explicit QA dispatch outcomes (preflight rejection, interruption after dispatch, complete). Mark dispatch before click generation; a partial execution must never trigger a second graph/master pass. Existing bool QA API remains compatible. Add outcome regression to real fixture and policy checks. ApplicationCore signal flow is unchanged.

Release blockers: all stacked CI must pass; real callback ownership (record/input/count-in including stale async handoff), graph/plugin adoption and partial-failure recovery policy, master/monitor DSP partition equivalence including ceiling/dither, physical Windows/Android device timing and dropout budgets, and regression of editing/comping/recording workflows must be verified before opt-in production dispatch. A no-input playback-only QA proof cannot certify recording. No runtime bypass or shipping opt-in. At authoring 11/27 prior workflows passed, 16 pending, no reported failures.


### V12.1 — recording callback ownership (staged)

Apply existing chronological per-take coverage to every dry and printed recording, not only post-fader/monitor-off fallback. All admitted take scopes initialize and finish coverage. Dry source length is bounded to real input and prepared scratch before reading; duplicate dry submissions reject before queueing; missing tail or absent dry submission receives silence once, using the same failed-write stop policy. Wet diagnostic counter remains wet-only. Real recorder WAV regression adds duplicate dry delivery, short input prefix, absent/invalid input, recovery, plus wet duplicate/gap/tail segments. Production segmented dispatch remains disabled, dry capture remains one outer callback submission, active graph recording windows and punch-in boundary certification remain pending. CI pending; no actual disk regression run at authoring.


### V12.2 — sample-accurate punch capture window (staged, non-looping QA)

Audit found no dedicated punch transport or capture implementation in the current tree. Add allocation-free half-open intersection planner for linear device timeline and punch range; validates overflow, identifies hardware offset, timeline position, take-relative offset and punch-out boundary. Test per-frame membership and partition invariance over five block sizes. Real RecordingEngine dry WAV fixture uses explicitly controlled lifecycle and bounded zero-copy input views, with duplicate delivery checks; expected 876 frames from [173,1049). This is a prerequisite, not a shipping punch feature: no pre-roll transport, punch UI, post-fader punch windows, loop interaction, latency compensation or sample-accurate asynchronous REC activation certified. Production safety gate unchanged. CI pending.


### V12.3 — loop take batch finalization (staged)

Existing loop take planner now has no JUCE dependency. New message-thread batch finalizer validates canonical contiguous source windows against finalized WAV frames before changing metadata, then creates each playlist/clip sharing one source. Failure rolls back all created clips/cache bindings and restores original playlist metadata/audition; RecordingEngine attempts whole-file fallback on the REC-time playlist. Media is never deleted. Regression injects a second-pass failure after real first clip publication, checks rollback, then retries all four partial/full windows over a real 256-frame WAV. This is metadata rollback, not atomic graph publication. No live segmented recording, transport seek/loop edit certification, punch interaction, hardware or concurrent graph certification. CI pending.


### V12.4 — QA immutable graph publication pin (staged)

Pin routing snapshot, plugin-chain map and latency map for the QA graph slices; main graph acquisition, chain lookup and legacy PDC synchronization consume the pinned references during this scope. Single-control-writer odd/even publication counters detect in-flight and same-pointer chain/latency republish. Recheck after the before hook, before graph DSP; invalidate remaining slices on changed generation and restore master PDC dirty on aborted scope. Deterministic separate-thread same-pointer publication tests before graph and after first slice, sentinel checks and subsequent callback recovery. This is not an atomic multi-publisher transaction, full object lifetime/retirement protocol, mutable track/plugin state protection, V2 prepared-bank pin, or RT timing proof. Production segmentation remains disabled. CI pending.


### V12.5 — callback performance qualification harness (staged)

Add actual AudioEngine/MasterBus/Click/ControlRoom comparative benchmark in the arrangement test category. 1 and 8 stereo PCM tracks, one hosted 73-sample plugin per case, 44.1 kHz, 64/128/256/512 samples, 192-sample loop, 24 warmup and 256 timed callbacks per path and case. Timing excludes verification, sorting and logging; fixed-size timing array and existing CallbackAuditAccumulator record exact nearest-rank p50/p95/p99/max, nominal deadline and overrun count in PLAYLIST-PERF logs. Verify completion, finite PCM, plugin sample ownership and diagnostic counters, not wall-clock thresholds on shared CI. Legacy path reproduces stage order but not ApplicationCore outer input/recording overhead, and wrap semantics differ; no PCM equivalence or device xrun claim. No global allocation proof (existing shared_ptr and mutable DSP paths require separate audit). No production activation. CI pending.


### V12.6.3 — remote evidence visibility (staged)

Remote review: #238 and #239 all workflows passed. #239 full Windows Release 4,927,943 assertions, zero failures. #236 full Windows failed only a missing PluginCreate worker response-send diagnostic assertion; retry requested. #232 retry still running. The previous audit synchronization proposal was not published; root cause remains unproven. Existing evidence publication prints only the last 25 stdout/stderr lines, hiding earlier benchmark rows. Surface up to 16 strictly formatted numeric Playlist timing records in the ordinary CI log while preserving the raw stdout and unchanged manifest and test exit semantics. This is evidence visibility, not a benchmark result or physical device certification. Production segmented gate remains disabled; no main changes.


### V12.8 — remote performance requalification checkpoint (evidence only)

Verified 48 unique per-run timing records from three successful full Windows Release jobs (16 per run, 256 timed callbacks per record, 12,288 total). All three report 4,927,943 passing assertions, zero failed, and zero observed benchmark overruns/failures; all percentile orders, case coverage, rates, callback counts and maxima versus budgets checked. Maximum observed callback/budget ratio across both paths per run: 17.34%, 14.02%, 17.90% respectively. Sources: [V12.6.4 run 47002515318](https://github.com/1993velezpadilla-source/apex/actions/runs/47002515318/job/143898735830), [V12.7 run 47003403993](https://github.com/1993velezpadilla-source/apex/actions/runs/47003403993/job/143901942178), [V12.7.1 run 47003902511](https://github.com/1993velezpadilla-source/apex/actions/runs/47003902511/job/143903671654).

| Tracks | Frames | V12.6.4 L/S P99 (us) | V12.7 L/S P99 (us) | V12.7.1 L/S P99 (us) | Within-run S/L ratios (three runs) |
|---:|---:|---:|---:|---:|---:|
| 1 | 64 | 64.6 / 63.3 | 40.8 / 40.2 | 57.1 / 50.3 | 0.980 / 0.985 / 0.881 |
| 1 | 128 | 84.8 / 102.4 | 64.1 / 81.3 | 104.3 / 116.0 | 1.208 / 1.268 / 1.112 |
| 1 | 256 | 132.6 / 165.1 | 114.4 / 121.1 | 141.2 / 158.6 | 1.245 / 1.059 / 1.123 |
| 1 | 512 | 229.3 / 293.4 | 173.8 / 225.7 | 228.2 / 301.3 | 1.280 / 1.299 / 1.320 |
| 8 | 64 | 244.4 / 240.1 | 200.9 / 201.2 | 243.3 / 246.0 | 0.982 / 1.001 / 1.011 |
| 8 | 128 | 298.8 / 398.5 | 234.2 / 321.0 | 341.4 / 411.2 | 1.334 / 1.371 / 1.204 |
| 8 | 256 | 369.2 / 549.2 | 323.4 / 449.1 | 378.3 / 551.8 | 1.488 / 1.389 / 1.459 |
| 8 | 512 | 813.3 / 1024.5 | 589.4 / 818.2 | 757.9 / 1018.5 | 1.260 / 1.388 / 1.344 |

L/S = legacy/segmented. Different hosted runs have variable scheduling and CPU availability. P99 ratios are descriptive within a run, not causal proof of an optimization; paths have different wrap semantics and omit ApplicationCore device, recorder and input work. No device xrun, physical timing or global heap certification. The eight optimizations V12.7 through V12.7.7 are staged across #241–#248; only #241 and #242 are fully green at this checkpoint. Do not extrapolate their measurements to #248. V12.6.4 (#240) evidence fix is fully green. V12.2 (#236) retry [46991304071](https://github.com/1993velezpadilla-source/apex/actions/runs/46991304071) passed 4,925,498 assertions, zero failures; the original missing sandbox diagnostic root cause remains unresolved.

Next qualification gate: finish latest stacked Windows Release and focused Debug/Release tests, verify all 16 rows and allocation-audit assertions from the exact tested merge SHA; repeat the same case matrix on a consistent machine, at least three trials with alternating path order and fixed project/sample rate/buffer/warmup. Capture CPU/device/power/driver identity, callback tails and worst budget ratio; compare paired ratios and dispersion, not one cross-run number. Keep recording/count-in/monitor ownership and real hardware qualification as separate blockers. Production segmented path remains disabled. No new DSP change in this checkpoint.
