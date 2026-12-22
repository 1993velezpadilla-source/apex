"""Apply iOS-only input and Audio Unit fixes to a private copy of JUCE 8.0.12."""
from pathlib import Path
import shutil
import subprocess
import sys


def apply_patch(folder: Path, patch_name: str, files: tuple[str, ...]) -> None:
    # JUCE release archives and git clones can use different newline formats.
    for name in files:
        path = folder / name
        path.write_text(path.read_text(encoding="utf-8"), encoding="utf-8")
    patch = Path(__file__).resolve().with_name(patch_name)
    # Restore the unified-diff prefix on blank context lines for BSD patch.
    lines = patch.read_text(encoding="utf-8").splitlines(keepends=True)
    diff = "".join(" \n" if line == "\n" else line for line in lines)
    subprocess.run(["patch", "-f", "-F", "0", "-p1"], input=diff, text=True, cwd=folder, check=True)


def prepare(source: Path, output: Path) -> None:
    source, output = source.resolve(), output.resolve()
    if source == output or source in output.parents or output in source.parents:
        raise ValueError("The iOS build copy must be separate from the JUCE checkout")
    shutil.copytree(source, output, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".git"))
    gui = output / "modules/juce_gui_basics"
    apply_patch(gui, "juce-ios-pencil.patch",
                ("native/juce_UIViewComponentPeer_ios.mm", "detail/juce_MouseInputSourceList.h",
                 "detail/juce_MouseInputSourceImpl.h", "mouse/juce_MouseInputSource.cpp"))
    shutil.copyfile(Path(__file__).resolve().with_name("ApexPencilContact.h"), gui / "native/ApexPencilContact.h")
    apply_patch(output / "modules/juce_audio_processors_headless/format_types", "juce-ios-au-host.patch",
                ("juce_AudioUnitPluginFormatImpl.h", "juce_AudioUnitPluginFormatHeadless.mm"))


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
