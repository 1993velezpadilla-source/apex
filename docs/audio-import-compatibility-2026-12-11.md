# APEX audio import: Android and Windows

The combined local branch includes the processing-buffer correction from
`2005a92`, the Android document-stream import/progress implementation from
`3fa469d`, the MP3 frame-length correction, and expanded format decoding.
It preserves the Evo 6 registration in the `f32e9d2` main baseline.

## Behavior

- Android reads Storage Access Framework documents through ContentResolver,
  copies them on its import worker into app-owned storage, then decodes them
  through the existing prepared-import transaction. Progress remains visible
  during copying/decoding. The provider picker accepts files whose MIME type
  was incorrectly marked as application/octet-stream.
- Windows offers the expanded audio extensions in Import Audio. Both platforms
  use the shared AudioImportFormatsCore registration for loading, playlist
  preparation and relevant source metadata reads.
- Ogg Opus voice notes use packaged libopusfile/libopus/libogg decoding, with
  pre-skip/end trimming and sample counts handled by the upstream library.
  They do not depend on installing a separate codec or FFmpeg on the phone/PC.
- M4A/AAC use Android MediaExtractor/MediaCodec and Windows Media Foundation.
  Additional native formats depend on the codecs available in that OS.
- File contents are inspected for extensionless/renamed documents. Basic
  content sniffing selects a matching container reader; it does not blindly
  run an MP3 parser over Opus packets.
- Empty, invalid and unsupported files produce a visible error. They do not
  silently create an empty clip. The source files and existing project state
  remain under the existing publication/Undo rules.

## Format coverage and verification

| Format | Implementation | Current evidence |
|---|---|---|
| WAV/WAVE PCM16, PCM24, float | JUCE WAV, including content sniffing | Host fixtures passed |
| AIFF PCM24 | JUCE AIFF | Host fixtures passed |
| FLAC | JUCE FLAC | Host fixtures passed |
| MP3 including MPEG-2/2.5 | JUCE portable decoder on Android; Windows readers | Host fixtures passed; native PC pending |
| Ogg Vorbis | JUCE Vorbis | Host fixtures passed |
| Opus in .opus/.ogg/.oga, including WhatsApp-shaped voice notes | Packaged Xiph decoder | Host fixtures passed |
| M4A/AAC and ADTS AAC | Platform media decoder | Implemented; Android/Windows native verification pending |
| ALAC in M4A, WMA, AMR/3GP and WebM audio | Platform media decoder where available | No blanket compatibility claim; Windows probe includes ALAC/WMA |

There is no claim that every codec that can be placed inside every container
is supported, or that an encrypted/corrupt attachment can be decoded.

## Ownership and lifecycle

The JUCE format manager owns its registered format factories. Reader creation
and complete decoding belong to the existing import/media worker. Extended
readers own decoded float PCM and their original input stream. Native decoder
resources, COM/Media Foundation startup, Android media handles and the Opus
library are released before handing PCM to the reader. The realtime callback
does not initialize codecs or perform file I/O. Drag-hover duration inspection
uses lightweight basic readers and does not fully decode an extended file.

The Windows package now includes `ApexImportOpus.dll` alongside `DAW_Core.exe`;
all existing full-app artifact publishers include the decoder and notices.
Android packages `libApexImportOpus.so` for its matching ABI and license texts
in assets. Packaging checks fail if the codec shared library is absent.
FFmpeg is used only to generate test fixtures, not by production import.

Codec source pins: libopus 1.5.2
`ddbe48383984d56acd9e1ab6a090c54ca6b735a6`, libogg 1.3.5
`e1774cd77f471443541596e09078e78fdc342e4f`, libopusfile 0.12
`a55c164e9891a9326188b7d4d216ec9a88373739`. The separate CMake build retains
their licenses and does not modify the pinned Windows JUCE dependency.

## Completed local checks

- Real audio import probe: 22 fixtures, 319 checks, zero failures. Covers
  mono/stereo, Unicode filenames, source sample rates 16/22.05/44.1/48 kHz,
  WAV/AIFF/FLAC/MP3/Vorbis/Opus, WhatsApp-style mono voice notes, renamed Ogg,
  extensionless Opus/WAV, uppercase WAV, whole-file decode, audible tails,
  finite samples, seeking and rejection of empty/invalid inputs.
- Portable MP3 regression: 74 fixtures, 1,041 checks, zero failures, including
  MPEG-1/2/2.5, mono/stereo, CBR/VBR, missing Xing metadata, duration/seek and
  a 158-second instrumental.
- Oboe processing-block regression: 144 cases, 14,332,823 checks, zero failures;
  existing short-input continuity regression passed.
- Android exporter/manifest regression: 24 tests passed.
- Runtime Opus package build/install passed with exactly its shared library
  and the three license notices. Modified project XML/workflow YAML parsed;
  Python syntax and Git whitespace checks passed.

## Remaining gates

No combined APK or Windows EXE has been compiled or published from this branch.
The preceding Git push was blocked by automatic approval review; no alternate
publication route was used. Native Windows M4A/AAC/ALAC/WMA tests are placed
before the expensive full app build. Android native compilation and physical
Pixel Fold playback/recording, reopening the buffer selector, project recall,
and device-route changes remain unverified.
