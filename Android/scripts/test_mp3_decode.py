#!/usr/bin/env python3
"""Build and exercise the same portable JUCE MP3 decoder as the Android APK."""
from pathlib import Path
import subprocess
import sys
import tempfile


def run(*args: str) -> None:
    subprocess.run(args, check=True)


def main() -> None:
    juce = Path(sys.argv[1]).resolve()
    repo = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix="apex-mp3-") as directory:
        root = Path(directory)
        rows = []
        for rate in (8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000):
            for channels in (1, 2):
                for mode in ("cbr", "vbr", "no-xing", "vbr-no-xing"):
                    name = f"{rate}-{channels}-{mode}.mp3"
                    options = ("-q:a", "2") if mode.startswith("vbr") else ("-b:a", "64k" if rate < 32000 else "192k")
                    run("ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                        f"sine=frequency=437:sample_rate={rate}:duration=6", "-ac", str(channels),
                        *options, "-write_xing", "0" if mode.endswith("no-xing") else "1",
                        "-metadata", "title=APEX MP3 regression", "-y", str(root / name))
                    rows.append(f"{name}\t{rate}\t{channels}\t6\t{576 if rate < 32000 else 1152}\n")
        # Instrumental-length reproduction at the sample rate that failed.
        run("ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "sine=frequency=437:sample_rate=22050:duration=158", "-ac", "2", "-b:a", "64k",
            "-y", str(root / "instrumental-22050.mp3"))
        rows.append("instrumental-22050.mp3\t22050\t2\t158\t576\n")
        # WAV uses a different reader and must retain its exact duration.
        run("ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
            "sine=frequency=437:sample_rate=48000:duration=6", "-ac", "2", "-y", str(root / "control.wav"))
        rows.append("control.wav\t48000\t2\t6\t0\n")
        (root / "fixtures.tsv").write_text("".join(rows), encoding="utf-8")
        (root / "empty.mp3").touch()
        (root / "invalid.mp3").write_bytes(b"This is not an MP3 file.\n" * 512)
        modules = juce / "modules"
        binary = root / "mp3-tests"
        run("g++", "-std=c++17", "-O1", "-pthread", "-DNDEBUG=1",
            "-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1",
            "-DJUCE_USE_CURL=0", "-DJUCE_USE_FLAC=0", "-DJUCE_USE_OGGVORBIS=0",
            "-DJUCE_USE_MP3AUDIOFORMAT=1", "-I", str(modules),
            str(repo / "Android/Tests/Mp3AudioFormatTests.cpp"),
            str(modules / "juce_core/juce_core.cpp"),
            str(modules / "juce_core/juce_core_CompilationTime.cpp"),
            str(modules / "juce_audio_basics/juce_audio_basics.cpp"),
            str(modules / "juce_audio_formats/juce_audio_formats.cpp"),
            "-ldl", "-lrt", "-lz", "-o", str(binary))
        run(str(binary), str(root))


if __name__ == "__main__":
    main()
