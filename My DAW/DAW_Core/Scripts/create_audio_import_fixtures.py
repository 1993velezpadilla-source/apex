#!/usr/bin/env python3
"""Real audio fixture corpus shared by host and native Android regressions."""
import argparse
from pathlib import Path
import subprocess


def create_fixtures(root: Path, platform="portable", long=False):
    root.mkdir(parents=True, exist_ok=True)
    rows = []

    def fixture(name, rate, channels, codec, container, duration=6):
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                        f"sine=frequency=437:sample_rate={rate}:duration={duration}", "-ac", str(channels),
                        "-c:a", codec, "-f", container, "-y", str(root / name)], check=True)
        decoded_rate = 48000 if codec == "libopus" else rate
        frame_samples = 0 if codec in ("pcm_s16le", "pcm_s24le", "pcm_f32le", "pcm_s24be", "flac", "alac", "libopus") else 1024 if codec == "aac" else 576 if codec == "libmp3lame" and rate < 32000 else 1152
        if codec == "wmav2":
            # WMA v2 encodes whole blocks. The encoded six-second fixture
            # decodes to fewer samples than its uncompressed source. Derive
            # the expected count with an independent decoder, not a tolerance
            # change or a value copied from the APEX reader under test.
            pcm = subprocess.check_output(["ffmpeg", "-hide_banner", "-loglevel", "error",
                "-i", str(root / name), "-f", "f32le", "-acodec", "pcm_f32le", "-"])
            duration = len(pcm) / (4 * channels * rate)
            frame_samples = 0
        rows.append(f"{name}\t{decoded_rate}\t{channels}\t{duration}\t{frame_samples}\n")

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
    if platform in ("android", "windows"):
        for channels in (1, 2):
            fixture(f"voice-{channels}.m4a", 44100, channels, "aac", "ipod")
            fixture(f"voice-{channels}.aac", 48000, channels, "aac", "adts")
            if platform == "windows":
                fixture(f"voice-{channels}-lossless.m4a", 44100, channels, "alac", "ipod")
                fixture(f"voice-{channels}.wma", 44100, channels, "wmav2", "asf")
    if long:
        for rate in (22050, 44100):
            fixture(f"instrumental-158s-{rate}.mp3", rate, 2, "libmp3lame", "mp3", 158)
    (root / "fixtures.tsv").write_text("".join(rows), encoding="utf-8")
    for extension in ("mp3", "wav", "opus", "ogg", "m4a", "aac"):
        (root / f"empty.{extension}").touch()
        (root / f"invalid.{extension}").write_bytes(b"This is not an audio file.\n" * 512)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--platform", choices=("android", "windows", "portable"), default="portable")
    parser.add_argument("--long", action="store_true")
    args = parser.parse_args()
    create_fixtures(args.output.resolve(), args.platform, args.long)
