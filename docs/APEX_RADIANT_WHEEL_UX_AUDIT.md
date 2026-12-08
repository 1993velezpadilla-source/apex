# APEX Radiant Wheel — UX audit, 2026-11-30
Scope: radial context menus and playlist access only. Do not modify Tools panel or its edit gestures. Preserve existing canonical operations, history, and audio engine.

## Sources and implications
- Avid Playlists View: https://apps.avid.com/ProToolsHelp/versioncurrent/enu/Content/Pro%20Tools%20Reference%20Guide/Part5_Editing/Playlists_View.htm — main vs audition vs target are separate; Copy To and Move To are distinct. Promote copies at the original time. Avid explicitly overwrites occupied target ranges for target copy/move. APEX currently refuses occupied destinations for whole-clip copy/move; this is a known parity gap, not a completed feature.
- Apple Logic Pro iPad shortcut menu gestures: https://support.apple.com/en-mt/guide/logicpro-ipad/lpip57e16d92/ipados — long press for contextual menu; support touch, stylus and secondary click without changing the active edit mode.
- Kurtenbach/Buxton: https://www.research.autodesk.com/publications/the-design-and-evaluation-of-marking-menus/ and https://www.billbuxton.com/MMUserLearn.html — visible menu for learning, repeatable direction for experts.
- NN/g: https://www.nngroup.com/articles/expandable-menus/ — radial interaction requires familiarity, touch occlusion and target reach matter; retain Classic mode.
- Blender community: https://devtalk.blender.org/t/pie-menu-development-for-blender/6171 — reports about invisible timeouts and inconsistent directional placement. https://devtalk.blender.org/t/header-menus-pie-menus-inconsistency/9479 — inconsistent controls.
- Pro Tools community: https://www.reddit.com/r/protools/comments/ge255h — accidental resize instead of audition/promote; https://www.reddit.com/r/protools/comments/1dm2m4x — value of quick take audition and promotion; https://www.reddit.com/r/protools/comments/1heavnw — learning barrier when coming from another DAW. Anecdotes, not representative surveys.
- Earlier APEX Tools audit principles: stable controls, no unintended mode changes, explicit feedback, no unexpected dismissal, touch/mouse/stylus support. Apply to wheel only.

## Implemented in this milestone
Fixed eight positions across paginated levels, neutral empty slots and visible seams, disabled slots cannot activate, keyboard traversal, safe tap fallback when edge-clamped wheel invalidates flick direction, Main/Target roles on copy/move destinations. Preserve existing commands and Classic mode.

## Acceptance gates and remaining work
- Build Android and Windows; run portable page/geometry regressions.
- Device tests: tap/hold/right-click, drag-release, edge-clamped menu, outside dismiss, back from every depth, rapid reopen, cancellation, disabled commands, long names, 128 takes, and no accidental arranger changes.
- Verify rendered menu opening/closing/submenu frame latency under audio load on real devices; configured animations are not measured performance.
- Verify all playlist actions, save/reopen, undo/redo, current audition vs Main, and target arrows, without changing Tools. No claim of full Pro Tools parity until occupied target replacement (with checked history), range edits and other unsupported operations are verified. Do not silently overwrite in this milestone.


## Follow-up — playlist replacement and FX continuity
- Checked whole-clip Copy/Move now replaces fully covered destination clips in one history entry. Partial replacement is implemented for certified identity reads, including integral source strides and compatible retained fades, committed Vocal Tune snapshots, clip gain/pan envelopes, and inactive/missing FX chains. Unsupported cases reject rather than discard audio or processing.
- Destination Undo retains the original prepared FX objects while engine preparation remains unchanged; otherwise it falls back to detached preset restoration. The history preserves processor ownership, not a frozen arbitrary VST3 internal state snapshot.
- Regression additions: 32 detach/restore cycles of an active deterministic delay with nonserialized memory against an uninterrupted reference; 8 cycles with real external WetReverb/WetDelay instances and finite output. These are tests to execute, not a claim that CI has passed.
- Active partial FX remains a release gate. A preset clone is not sufficient: delay/reverb/dynamics can depend on past inputs and transport context. Do not infer a stateless contract from zero reported latency or tail length. Require a verified processing/seek/pre-roll contract and sample-domain comparison before allowing active partial replacements. Generic third-party effects may not provide a reproducible state. Keep existing guard until this is resolved.
- Remaining release gates: range promotion uses the older command path; attachment preservation, mixed-rate fractional phase, time stretch, active crossfades, locked material, undo failure injection, session persistence and Windows/Android device behavior require end-to-end verification.
