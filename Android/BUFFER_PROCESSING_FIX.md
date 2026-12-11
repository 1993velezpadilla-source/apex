# Android processing buffer and output queue

The Pixel Fold screenshots showed requests of 64, 256 and 512 being replaced
in the Buffer selector by 192, 288 and 576 respectively. The previous SDK patch
requested a burst-aligned output queue of at least two bursts, left callback
size unspecified, and copied `getBufferSizeInFrames()` into JUCE's reported
processing buffer size. That queue size is not the processing quantum.

The backend now calls Oboe's `setFramesPerDataCallback()` before opening its
output callback stream. Oboe adapts device bursts to the selected processing
size. The input stream remains a nonblocking read driven by the output stream.
JUCE reads back `getFramesPerCallback()` for the processing size, and refuses
an open that does not provide the requested callback size and sample rate.
DeviceSessionCore also checks the active processing size before accepting the
change; unsuccessful changes retain its existing rollback path.

The output queue now requests the selected size unchanged. The former APEX
minimum of two bursts is removed. Pinned Oboe device workarounds and Android's
native constraints remain authoritative; a driver may round or clamp the
request. An Android-only optional `AudioIODevice::getOutputQueueSizeSamples()`
reports the actual queue separately. The panel shows processing samples/time
and output samples/time on separate lines, with "Android adjusted" when the
output grant differs from the selection. The menu is restored from the actual
processing size after Apply.
Neither duration is a physical round-trip latency measurement. Oboe may execute
several small callbacks in a single device burst; 64 samples does not force
the Android scheduler or hardware to wake every 64 samples.

All conversion buffers are allocated during session construction, including
space for saved processing sizes exceeding 8192. The existing callback silence,
short-read continuity, monitoring ownership and bounded processing paths remain.

## Verification

Against pinned JUCE 8.0.12 (`29396c22c93392d6738e021b83196283d6e4d850`):

```
python3 Android/scripts/enable_oboe_low_buffer_requests.py <JUCE>
python3 Android/scripts/test_oboe_processing_buffers.py <JUCE>
g++ -std=c++17 -O2 -Wall -Wextra -Werror Android/Tests/ApexOboeInputContinuityTests.cpp -o <test>
<test>
```

Host regression passed 144 cases and 14,332,823 checks using Google's actual
`FixedBlockReader` and `FixedBlockAdapter` sources from that SDK: processing
sizes 32–4096, device bursts including 192/288/576, PCM16/float frame widths,
varying callback demand, sample continuity and reopening. Input-continuity
regression passed. The runner checks all SDK edits and reapplication without
changes. All three full-shell Android workflows run this focused check before
building their APK.

These results verify host-side block adaptation, not a physical Android audio
stream. APK compilation, installation on the Pixel Fold, 64/256/512 selection
after reopening the panel, playback/recording and route changes still need
device validation. No physical latency or xrun improvement is claimed.

## Output request follow-up — 2026-12-11

`OboeStream::open` submits the requested queue size directly, once during
control-thread stream setup. It checks the API result and logs rejection;
the UI continues to read the actual native queue rather than assuming success.
No queue resizing, allocation, lifecycle change or new work is added to the
realtime callback. Import decoding, Evo 6 DSP, recording and monitoring paths
are unchanged.

The host runner compiles the actual queue-request statements extracted from
the patched SDK against an endpoint model. It passed 36 cases / 219 checks:
32–4096 frame requests, 48/96/192/240 frame bursts, capacity clamping, rejected
requests, and exact forwarding without an APEX floor. With a modeled 96-frame
burst, a request of 64 can now grant 96 instead of APEX forcing 192; requests
128/256 can still grant 192/288 due to driver quantization. These are modeled
outcomes, not measurements on the Pixel Fold. The fixed-block signal regression
and input-continuity regression also pass.

This does not certify an exact 128-frame native queue, a lower measured physical
latency, or glitch-free one-burst operation on the user's phone. Those require
the new APK on that route. No device workaround is disabled to force a number.
