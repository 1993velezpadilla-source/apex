# Live Tune V3 — physical-device acceptance checkpoint

Candidate runtime: 85276307363612f7e44300c8125fae997eeadc31 (Premium GUI V2.3). Subsequent 2b3e69a and 222924c modify only emulator tests. The current Android ARM64 candidate build succeeded in run 46795781810; linked Windows run 46795782043 and repository checks 46795781809 succeeded. The x86_64 startup/interaction rerun is pending. Do not infer that its startup issue has been resolved until it passes.

## Physical acceptance — user/operator
Use the independent preview, not the production DAW. Keep the original verified baseline backed up. The preview signing key is disposable, so a signature conflict may require uninstalling the older research app; never uninstall the production DAW. Confirm correct app identity com.xziel.apex.livetunev3research.r2.

- With volume low, connect wired headphones, or connect Volt 1 and headphones to the interface. Turn hardware direct monitor off; do not use speakers. Start muted and explicitly confirm headphones before enabling the monitor.
- Record actual device route, sample rate and buffer shown by the app. Test 44.1 and 48 kHz only if offered by Android/JUCE; do not claim unsupported settings work. Begin with a stable buffer, then test smaller offered settings only if stable.
- For each supported configuration, listen to 20 seconds sustained vowels, 20 seconds natural phrases, and 20 seconds transitions from silence to singing. Compare at retune 0, 20 and 80 ms, with Humanize and Flex Tune initially zero; then vary each independently. Change one setting at a time. Note clicks, pops, zipper noise, doubling, dropouts, and perceived latency; these are listening observations, not instrumented latency or underrun metrics.
- Confirm Range, Key (enharmonic aliases), Scale and A4 controls are reachable in both orientations. Reset A4 to 440.00 Hz. Verify screen rotation, Stop/Mute, app suspend, and device interruption with low monitor volume. On unexpected loud audio or persistent dropouts, stop monitoring immediately.
- Report route, sample rate, buffer, settings, symptoms, and whether the user approves the GUI. Record unsupported configurations as such. Physical round-trip latency and variable-delay PDC need separate measurement; the nominal DSP transport is not physical round-trip latency.

## Pre-main scope
No main integration until explicit GUI/integration approval and the release gate. Keep exact Evo DLL parameter bounds marked unverified except the documented detune range; Flex Tune is an independent Apex control. Preserve the known-good algorithm. No claims of perfect audio, fixed PDC, or vendor parity from GUI tests. 
