"""Coalesce only wake signals for the Android take writer in pinned JUCE."""
from pathlib import Path


def patch_writer(juce_root: Path) -> None:
    folder = Path(juce_root) / "modules/juce_audio_formats/format"
    source = folder / "juce_AudioFormatWriter.cpp"
    helper = (Path(__file__).resolve().parents[2] /
              "My DAW/DAW_Core/Source/RecordingCore/RecordingWriterWake.h")
    installed = folder / "ApexRecordingWriterWake.h"
    content = helper.read_bytes()
    edits = (
        ("namespace juce\n{",
         """#if JUCE_ANDROID
 #include "ApexRecordingWriterWake.h"
#endif

namespace juce
{"""),
        ("""        fifo.finishedWrite (size1 + size2);
        timeSliceThread.notify();
        return true;""",
         """        fifo.finishedWrite (size1 + size2);
       #if JUCE_ANDROID
        if (apexWriterWake.shouldNotify (size1 + size2, fifo.getTotalSize(), fifo.getNumReady()))
            timeSliceThread.notify();
       #else
        timeSliceThread.notify();
       #endif
        return true;"""),
        ("""    AbstractFifo fifo;
    AudioBuffer<float> buffer;""",
         """   #if JUCE_ANDROID
    ::DAW::RecordingWriterWake apexWriterWake;
   #endif
    AbstractFifo fifo;
    AudioBuffer<float> buffer;"""),
    )
    original = source.read_text(encoding="utf-8")
    updated = original
    for before, after in edits:
        if updated.count(after) == 1:
            continue
        if after in updated or updated.count(before) != 1:
            raise RuntimeError("Unexpected JUCE ThreadedWriter source: " + before[:70])
        updated = updated.replace(before, after)
    if not installed.exists() or installed.read_bytes() != content:
        installed.write_bytes(content)
    if original != updated:
        source.write_text(updated, encoding="utf-8")
