# WAV playlist rename history — 2026-12-01

## Resume point

- Review: https://github.com/1993velezpadilla-source/apex/pull/188
- Source branch: `fix/playlist-wav-rename-history-20261201`.
- Android CI mirror: `feature/mobile-portrait-playlist-rename-20261201` (same source commit).
- Runtime source commit: `51832c8762def62030c83584e7b2be51e9450e48`.
- Reviewed source tree: `7400cdc99bb814ca3b76b15bb64470fd562f5c90`.
- Base: Radiant Wheel V4.35, `22321f714e96d1bd210efe8c41f31ebe3de14bf9`.
- Related audit: PR #187, `docs/APEX_PLAYLIST_VERIFICATION_20261201.md` on its audit branch.

## Trigger, cause and correction

Renaming from the WAV selector called `Track::renamePlaylist` directly. It bypassed `CommandManager`, allowed duplicate names and could invalidate the manifest recorded by a previous playlist creation command. The take panel already used the checked editor command.

`TrackRow::promptRenamePlaylist` now dispatches `onRenamePlaylistChecked` through `TrackList::onRenamePlaylistCheckedRequested` and MainComponent into `ArrangementViewCore::editPlaylistChecked`. That editor constructs `ClipCheckedRenamePlaylist`, which validates the previous name, rejects case-insensitive duplicates and participates in checked Undo/Redo. There is no direct Track mutation fallback.

The real asynchronous dialog captures a detached playlist manifest plus audition ID. It revalidates both and current edit permission before dispatch. A deleted row cannot apply the operation. The existing MainComponent recording/finalization/export guards remain authoritative; the checked editor also refuses transport-active mutations. Successful dispatch notifies the same existing playlist-state listener as before.

Ownership: Track owns names and stable playlist IDs; the message thread owns dialog/command execution. CommandManager owns reversible history. MainComponent's existing undo-history listener marks the project dirty on execute/undo/redo; Track listeners repaint the renamed lane. No callback, DSP, plugin lifecycle, Tools or project file format changes are introduced.

## Regression

`playlist.wav.rename.history.v1` is registered in the existing `Tests/Source/QuickTrack/QuickTrackClickThroughTests.cpp` translation unit, which already links the real TrackList and ArrangementViewCore hierarchy. It opens and completes the actual rename AlertWindow, forwards through the actual TrackList row callbacks and executes the actual checked editor/history. It does not synthesize menu selection or instantiate MainComponent.

Covered scenarios:

- Successful trimmed rename, Undo and Redo; stable Main/Target/audition.
- Case-insensitive duplicate rejection without destroying the existing redo branch.
- Cancel, blank and unchanged names without new history/notification.
- Stale dialog after external rename, Main/Target/audition changes or lane removal.
- Permission revocation while a dialog is open (recording/finalization/export boundary).
- Playback starting before submission, rejected by the checked editor.
- TrackList/row destruction before delayed submission.

Run from `My DAW/DAW_Core` on the supported pinned Windows toolchain:

```powershell
.\Scripts\run_apex_tests.ps1 -Configuration Release -Name playlist.wav.rename.history.v1 -Seed 0xA9E12026
```

## Validation — FOCUSED_VERIFIED

The Windows evidence ZIP and every manifest artifact size/SHA-256 were verified. The dedicated real-dialog regression passed **61 assertions / 8 groups / 0 failures**; all playlist suites total **4,182 passes / 0 failures**. The complete Release suite passed **2,581,757 assertions / 1,977 groups / 0 failures**. Real GUI startup and project new/save/new/load smoke also passed. Compact evidence is saved alongside this document as `APEX_PLAYLIST_RENAME_HISTORY_20261201.evidence.json`.


- Local `git diff --check` and selected-path/checked-route inspection: passed.
- Published Git tree matched the reviewed local source tree exactly.
- Repository checks: https://github.com/1993velezpadilla-source/apex/actions/runs/46728989872 — success.
- Portable navigation: https://github.com/1993velezpadilla-source/apex/actions/runs/46728989696 — success; geometry/navigation scope only.
- Windows Release app + complete test suite: https://github.com/1993velezpadilla-source/apex/actions/runs/46729110767 — success, exact source commit `51832c87`. The PR-triggered companion run is https://github.com/1993velezpadilla-source/apex/actions/runs/46728989762; its merge commit `2ed5425c` has the identical source tree `7400cdc9`.
- Debug test binary compilation and ExternalVST3 runtime suite: https://github.com/1993velezpadilla-source/apex/actions/runs/46728990175 — Debug job passed 2,208 assertions / 0 failures; this category does not execute the new rename test.
- Android full-shell compile: https://github.com/1993velezpadilla-source/apex/actions/runs/46729111003 — success.
- Android ARM64 release preview: https://github.com/1993velezpadilla-source/apex/actions/runs/46729110835 — success; optimized ARM64 APK was signed and uploaded (preview artifact `15533955979`).

The downloaded evidence manifest has `evidenceGrade: diagnostic` and both source dirty flags set, as generated CI projects/dependency materialization can modify the checkout. These results attest the reported execution, not an independent clean-tree release certification. No separate pre-fix GUI run was executed; the original bypass is documented by source inspection. This change has no physical Pixel Fold interaction, audio-quality or complete Pro Tools parity certification.

## Remaining playlist work

The other PR #187 findings remain open: partial promotion for mixed sample rates/processed clips, playback action feedback, retaining the phrase across take navigation, processed waveform presentation, paging more than 128 alternates and the broader alternate-lane editing workflow. Preserve existing safe rejection of unsupported comping cases.
