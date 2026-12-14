#!/usr/bin/env python3
"""Correct JUCE 8.0.12 MP3 duration and seek units for MPEG-2/2.5.

The portable decoder emits 576 samples per Layer III LSF frame, while its
reader assumes 1152. AudioFileManager correctly rejects the resulting read
past EOF. Keep that strict error handling and correct the frame units instead.
"""
from pathlib import Path
import sys


EDITS = (
    (
        "startSampleInFile / 1152 - 1",
        "startSampleInFile / getSamplesPerFrame() - 1",
    ),
    (
        "stream.currentFrameIndex * 1152",
        "stream.currentFrameIndex * (int64) getSamplesPerFrame()",
    ),
    (
        "    int64 findLength (int64 streamStartPos)\n",
        "    int getSamplesPerFrame() const noexcept\n"
        "    {\n"
        "        if (stream.frame.layer == 1)\n"
        "            return 384;\n"
        "\n"
        "        return stream.frame.layer == 3 && stream.frame.lsf != 0 ? 576 : 1152;\n"
        "    }\n"
        "\n"
        "    int64 findLength (int64 streamStartPos)\n",
    ),
    (
        "                const int bytesPerFrame = stream.frame.frameSize + 4;\n"
        "\n"
        "                if (bytesPerFrame == 417 || bytesPerFrame == 418)\n"
        "                    numFrames = roundToInt ((double) (streamSize - streamStartPos) / 417.95918); // more accurate for 128k\n"
        "                else\n"
        "                    numFrames = (streamSize - streamStartPos) / bytesPerFrame;",
        "                // Without Xing/VBRI, count frames rather than estimating from\n"
        "                // the first bitrate. Padding and headerless VBR otherwise\n"
        "                // overestimate duration and can still cause a read past EOF.\n"
        "                const auto originalInputPosition = input->getPosition();\n"
        "                input->setPosition (streamStartPos);\n"
        "                MP3Stream frameCounter (*input);\n"
        "                while (! frameCounter.stream.isExhausted())\n"
        "                {\n"
        "                    int unused = 0;\n"
        "                    if (frameCounter.decodeNextBlock (nullptr, nullptr, unused) < 0)\n"
        "                        break;\n"
        "                }\n"
        "\n"
        "                numFrames = frameCounter.currentFrameIndex;\n"
        "                input->setPosition (originalInputPosition);",
    ),
    (
        "return numFrames * 1152;",
        "return numFrames * getSamplesPerFrame();",
    ),
)


def patch(source: str) -> str:
    # Check the complete patched form first: this also makes re-runs safe.
    if all(new in source and (old in new or old not in source) for old, new in EDITS):
        return source
    for old, new in EDITS:
        if source.count(old) != 1:
            raise ValueError(f"Unexpected JUCE MP3 reader; expected one {old!r}")
        source = source.replace(old, new, 1)
    return source


def main() -> None:
    path = Path(sys.argv[1]) / "modules/juce_audio_formats/codecs/juce_MP3AudioFormat.cpp"
    source = path.read_text(encoding="utf-8")
    updated = patch(source)
    if updated != source:
        path.write_text(updated, encoding="utf-8")
    print("APEX MP3 frame units corrected: MPEG-1=1152, MPEG-2/2.5=576")


if __name__ == "__main__":
    main()
