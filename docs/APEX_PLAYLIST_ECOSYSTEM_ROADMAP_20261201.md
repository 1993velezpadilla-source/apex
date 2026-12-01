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
| Cursor/phrase navigation | Implemented preservation of the same project-sample phrase, batch isolation and selected-take reveal callback; actual panel keyboard regression pending. |
| Playback interaction | Implemented separate state/audition and structural-edit permissions, disabled structural menu entries, and failure feedback. Verify real controls, stopped/playing/recording/finalization/export transitions. |
| Take visibility beyond 128 | Removed the 128-row cutoff consistently in view size, header, paint, hit testing and navigation; integer coordinate safety bound remains. Verify 260 takes and viewport culling. |
| Waveform/time alignment | Replaced per-file thumbnails with immutable engine peak overviews; visible pixel windows reflect source crop, reverse, stretch duration, gain and fades. No source decode in paint. Portable geometry passed 61,452 checks in normal and UBSan builds; image regression pending. Not a full spectral visualization of arbitrary clip FX. |
| Paint cost | One track clip enumeration/index per paint, dirty-row culling and batched visible waveform columns. Measure runtime before claiming frame-rate improvement. |
| Main/target/audition identity | Existing separation preserved; new navigation test asserts unchanged identity. Continue save/reopen and export checks. |
| Copy/move phrase destinations | Existing checked target replacement has restricted slicing. Add explicit destination/new/duplicate workflow transactions with one Undo step. |
| Processed/mixed-rate comping | Still open. Preserve phase, fades, FX/automation and editable source state; retain safety guards until sample-equivalence tests pass. |
| Lane editing / clip transfer | Still open. Integrate existing trim/move/split/drag authorities rather than create competing edit models. |
| Ordering, rating and filters | Still open. Stable IDs and serialized metadata, checked commands, consistent header/panel ordering, undo and stale-menu protection are required. |
| Individual lane size | Still open; proportional group sizing exists. |
| Multiple unfolded tracks | Still open; current host owns one inline panel. |
| Empty insertion lane | Still open; requires checked clip drop/new-playlist transaction. |
| Recording and loop capture | Existing verified recording/history/recovery infrastructure must pass full regression; test interaction with navigation, finalization and unbounded take visibility. |
| Physical interaction | Windows mouse/keyboard and Pixel Fold touch acceptance remain required for full feature sign-off. |

## Current files and authority

Track owns stable playlist metadata. TrackPlaylistPanel owns phrase/batch UI selection; TrackList owns headers; ArrangementView/ArrangementViewCore own shared lane geometry, checked clip commands and viewport layout. MainComponent owns transport/export permission and viewport reveal. All new work is on the message/UI thread. Audio playback uses the existing published playlist visibility.

New `PlaylistWaveformGeometryCore.h` only maps project fractions to a bounded source window and fade envelope. The panel borrows the already-loaded immutable PCM overview; absent/loading audio remains undrawn until the engine supplies it. This avoids opening every take WAV and scanning all clips again for each lane. A new Windows workflow runs `APEX.Arrangement` in Debug/Release to exercise the actual panel and command suites before global app certification.

## Validation for this batch

- Local source-window/reverse/fade regression: 61,452 checks passed; same result with UBSan and no recovery.
- XML project parse and diff whitespace checks required before publication.
- New `playlist.workflow.interaction.v1` exercises real mouse phrase gestures, keyboard navigation, promotion dispatch, >128 row hit tests, playback-safe audition, failure feedback and rendered reverse/stretch impulses.
- CI runtime, full Windows app/test builds and Android compile/APK results: pending. Do not label this batch verified from portable math alone.

Complete the remaining rows, update their evidence and keep the branch/source/evidence recoverable in GitHub. Do not stop at a visual facelift or equate a passing build with full ecosystem parity.
