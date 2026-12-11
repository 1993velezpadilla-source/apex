#!/usr/bin/env python3
"""Generate real files and test the same registration/reader used by APEX.

FFmpeg only generates regression fixtures. It is not a production dependency.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--juce", required=True, type=Path)
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--codecs-dir", required=True, type=Path)
    args = parser.parse_args()
    core = Path(__file__).resolve().parents[1]
    sdk = args.juce.resolve()
    with tempfile.TemporaryDirectory(prefix="apex-audio-import-") as directory:
        root = Path(directory)
        rows = []

        def fixture(name, rate, channels, codec, container, duration=6):
            subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                            f"sine=frequency=437:sample_rate={rate}:duration={duration}", "-ac", str(channels),
                            "-c:a", codec, "-f", container, "-y", str(root / name)], check=True)
            decoded_rate = 48000 if codec == "libopus" else rate
            rows.append(f"{name}\t{decoded_rate}\t{channels}\t{duration}\t1152\n")

        for channels in (1, 2):
            for extension, codec, container in (("wav", "pcm_s16le", "wav"), ("wave", "pcm_f32le", "wav"),
                    ("aiff", "pcm_s24be", "aiff"), ("flac", "flac", "flac"), ("ogg", "libvorbis", "ogg"),
                    ("opus", "libopus", "opus"), ("oga", "libopus", "opus"), ("mp3", "libmp3lame", "mp3")):
                fixture(f"audio-{channels}-café.{extension}", 48000, channels, codec, container)
        fixture("WhatsApp PTT voice note.opus", 16000, 1, "libopus", "opus")
        fixture("voice-note-renamed.ogg", 48000, 1, "libopus", "opus")
        fixture("voice-note-no-extension", 48000, 1, "libopus", "opus")
        fixture("instrumental-lsf.mp3", 22050, 2, "libmp3lame", "mp3")
        fixture("INSTRUMENTAL.WAV", 44100, 2, "pcm_s24le", "wav")
        fixture("audio-file-without-extension", 44100, 1, "pcm_s16le", "wav")
        if sys.platform == "win32":
            for channels in (1, 2):
                fixture(f"voice-{channels}.m4a", 44100, channels, "aac", "ipod")
                fixture(f"voice-{channels}.aac", 48000, channels, "aac", "adts")
                fixture(f"voice-{channels}-lossless.m4a", 44100, channels, "alac", "ipod")
                fixture(f"voice-{channels}.wma", 44100, channels, "wmav2", "asf")
        (root / "fixtures.tsv").write_text("".join(rows), encoding="utf-8")
        for extension in ("mp3", "wav", "opus", "ogg", "m4a", "aac"):
            (root / f"empty.{extension}").touch()
            (root / f"invalid.{extension}").write_bytes(b"This is not an audio file.\n" * 512)

        binary = args.binary.resolve() if args.binary else root / "ApexAudioImportProbe"
        if args.binary is None:
            if sys.platform == "win32":
                build = root / "build"
                subprocess.run(["cmake", "-S", str(core / "Tests/AudioImportProbe"), "-B", str(build),
                                "-DJUCE_ROOT=" + str(sdk)], check=True)
                subprocess.run(["cmake", "--build", str(build), "--config", "Release", "--target", "ApexAudioImportProbe", "--parallel", "2"], check=True)
                binary = build / "Release/ApexAudioImportProbe.exe"
            else:
                modules = sdk / "modules"
                subprocess.run(["g++", "-std=c++17", "-O1", "-pthread", "-DNDEBUG=1",
                    "-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1", "-DJUCE_STANDALONE_APPLICATION=1",
                    "-DJUCE_USE_CURL=0", "-DJUCE_USE_MP3AUDIOFORMAT=1", "-I", str(modules),
                    str(core / "Tests/AudioImportFormatProbe.cpp"), str(core / "Source/AudioEngineCore/AudioImportFormatsCore.cpp"),
                    str(modules / "juce_core/juce_core.cpp"), str(modules / "juce_core/juce_core_CompilationTime.cpp"),
                    str(modules / "juce_audio_basics/juce_audio_basics.cpp"), str(modules / "juce_audio_formats/juce_audio_formats.cpp"),
                    "-ldl", "-lrt", "-lz", "-o", str(binary)], check=True)
        name = "ApexImportOpus.dll" if sys.platform == "win32" else "libApexImportOpus.so"
        source = args.codecs_dir.resolve() / name
        destination = binary.parent / name
        if source != destination:
            shutil.copyfile(source, destination)
        subprocess.run([str(binary), str(root)], check=True)


if __name__ == "__main__":
    main()
