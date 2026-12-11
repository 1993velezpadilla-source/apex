# Android native import v2 and PC Evo 6 host expectations

The user installed the signed Android preview and still observed
`PCM decode failed: 6970752 samples`. The new error title confirms the updated
import path ran. Document selection/copy/open succeeded, but JUCE's portable
MP3 reader returned false on the complete PCM read. A successful APK build and
the host fixture corpus did not establish that the user's file decoded.

On Android, register WAV/AIFF/FLAC/Vorbis first, then the existing extended
reader. MP3/AAC/M4A now use the already-implemented MediaExtractor/MediaCodec
decoder, as Windows uses Media Foundation. Opus continues to use the bundled
Xiph decoder. The native reader publishes actual decoded PCM length and uses
PCM frame indices for subsequent reads; a failed stream is not published as
a partially decoded clip. This change does not affect the DSP graph, the
buffer-selection fix, or any Tune Live GUI/DSP source.

The optimized APK workflow now requires a real Android x86_64 emulator test
before compiling the ARM64 app. A small NDK probe links the same reader source
and JUCE modules. It checks the full PCM decode, sample rate/channel count,
duration, finite audio, audible tails, seek agreement, and malformed inputs.
The corpus includes WhatsApp-like Opus, WAV/AIFF/FLAC/Vorbis/MP3, native AAC/M4A,
and 158-second MP3 instrumentals at 22.05 and 44.1 kHz. This is an Android
decoder test, distinct from the host-only decoder test and from physical Pixel
Fold/scoped-storage validation. The original failing file was not supplied.

For Windows, run #7709 passed all MP3/WMA seeks after selecting the new reader.
Only the two WMA duration assertions failed: expected 264,600 uncompressed
source samples, decoded 264,192. Independent FFmpeg decoding of the encoded
WMA fixture also produced exactly 264,192 samples. The generator now derives
WMA's expected length from that independent decoded reference, with zero
duration tolerance. No assertion is disabled or broadened. Lossless and Opus
fixtures now require exact duration; MP3 uses its MPEG version's frame size.

The C4.FormatHost test was still expecting the previous Tune Live processor,
14 parameters, 1,920-frame latency and 14 tagged automation controls. It now
checks Evo 6, its eight actual stable IDs and 1,200-frame latency at 48 kHz.
State round-trip is tested by ID for all eight controls, replacing use of an
index from the obsolete processor. Existing G10 real track/DSP pitch and
project-restore checks remain intact. This does not certify conversion of
binary state previously saved by the old processor; its different state schema
still requires separate migration work if that compatibility is needed.

Local validation: the expanded portable corpus passed 24 fixtures / 349
checks, including both long MP3 rates. The WMA independent-reference result
was reproduced locally. Workflow YAML, Python syntax and whitespace checks
passed. Native Android emulator, full APK and updated PC host tests remain
pending their new runs; no physical-device success is claimed.
