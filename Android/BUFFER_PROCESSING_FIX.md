# Audio buffers and output queues

## Current Android contract

The device panel offers 32, 64, 128, 256, 512, 1024 and 2048 frames. A new
Oboe stream opens with 128 if there is no saved preference. When that stream
actually gets a standard AAudio mixer with 512 frames or more per burst
(up to 25 ms) and the device reports at most 4096 MiB, the initial processing
maximum becomes 256 before client preparation. A 960-frame delivery then
takes four graph calls instead of eight, without waiting for another delivery.
Explicit preferences, including 128, still win. The output queue and capture
negotiation are unchanged by this post-open decision. `apex_oboe::processingPreference` maps legacy
positive preferences to the nearest entry, choosing the larger on a tie.
`androidPreferredTiming` and `saveAndroidTiming` in `Source/MainComponent.cpp`
carry the preferred size and client rate across sessions. Startup retries with
native timing if the saved setup fails.

Read these values separately in `AudioDevicePanelUI::captureIoSummary`:

- **Max / Auto** is the selected processing preference. The runtime can group
  32 or 64 up to 96 under sustained pressure. **DSP cap** shows that limit.
- **CB** is the most recent native output callback length. Android chooses its
  cadence. APEX does not request a fixed Oboe packet. A 96-frame delivery at
  64 normally produces 64 + 32 in the same delivery.
- **Q** is the granted output queue. Oboe may round or clamp it. Low-latency
  AAudio can add a bounded safety margin at startup or a live change, and
  output protection can request another burst after repeated underruns.
- **I/O** estimates input and output timing. Only hardware loopback can measure
  end-to-end latency.

The Android SDK patch is `Android/scripts/enable_oboe_low_buffer_requests.py`.
It exposes route rates and also requests 44.1/48 kHz using Oboe conversion when
needed. The opened client streams must agree with the requested sample rate.
`DeviceSessionCore::commit` validates a live Oboe device, requested processing
preference and input availability, rolling back on failure.

A size-only edit can change the running AAudio queue on the control thread.
The audio thread picks up the requested limit in `acceptBlockChange`. No graph
resize occurs there. If the fast path fails, JUCE uses normal device setup.
`CallbackMaxSizeEnforcer` splits native deliveries within prepared capacity.
Only a single compatible client may opt into larger groups, capped at 512.
For example, switching from 32 to 2048 without reopening may still produce
512-frame slices. `MainComponent::audioDeviceAboutToStart` reserves at least
512 for Oboe. `AudioDeviceBlockAdapterCore::forEachPreparedChunk` bounds the
final graph calls. Short tails stay in the current delivery.

## Other platforms

The desktop and iOS picker intersects reported buffers with the same seven
sizes. Rates are the reported subset of 32, 44.1, 48, 88.2, 96, 176.4 and
192 kHz. ASIO recovery also respects nonstandard driver grants. The Windows
standard shared WASAPI patch requests one client block plus one engine period
when the client block exceeds that period. The separate exclusive and
low-latency modes have different negotiation rules. See
[the hardware probe](../My%20DAW/DAW_Core/evidence/wasapi-shared-buffer-2048-root-cause-2026-10-05.md)
for historical output measurements.

JUCE 8.0.12 on iOS 18 and later uses a suggested range of 64–4096 and returns
the requested size after setting a preferred duration. Earlier iOS versions
probe a range. APEX filters either list. In particular a displayed 2048
does not establish the actual iPhone or iPad callback length.

## Regression checks

From the checkout root, use a disposable JUCE 8.0.12 tree at commit
`29396c22c93392d6738e021b83196283d6e4d850`. The Android patch modifies that tree.

```sh
python3 Android/scripts/enable_oboe_low_buffer_requests.py "$JUCE"
python3 Android/scripts/test_oboe_processing_buffers.py "$JUCE"
for name in AudioDeviceBlockAdapterCoreTests ApexOboeInputContinuityTests; do
  g++ -std=c++17 -O2 -Wall -Wextra -Werror "Android/Tests/$name.cpp" -o "/tmp/$name"
  "/tmp/$name"
done
```

The 2026-12-20 Linux host run passed 2,100 running-size deliveries, 1,728
record-to-mix deliveries, 324 duplex configurations, 64 modeled output queue
cases and 238 native cadence cases. The 216 fixed-block adapter cases are
additional library regression coverage. Live Oboe uses variable deliveries.
The separate callback-adapter and input-continuity tests also passed.

For device validation, change 32 → 2048 → 64 → 128 where available, repeat
Apply, switch output, reopen settings and repeat at 44.1 and 48 kHz. Check
monitor gain, dim, mute, recording, XRuns and actual callbacks on each route.
Host tests do not establish scheduling, physical latency, or glitch-free
operation on a phone, tablet, USB interface or Windows endpoint.
