"""Apply the iOS-only input backport to a private build copy of JUCE 8.0.12."""
from pathlib import Path
import shutil
import subprocess
import sys


def prepare(source: Path, output: Path) -> None:
    source, output = source.resolve(), output.resolve()
    if source == output or source in output.parents or output in source.parents:
        raise ValueError("The iOS build copy must be separate from the JUCE checkout")
    shutil.copytree(source, output, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".git"))
    # JUCE release archives and git clones can use different newline formats.
    gui = output / "modules/juce_gui_basics"
    for name in ("native/juce_UIViewComponentPeer_ios.mm", "detail/juce_MouseInputSourceList.h",
                 "detail/juce_MouseInputSourceImpl.h", "mouse/juce_MouseInputSource.cpp"):
        path = gui / name
        path.write_text(path.read_text(encoding="utf-8"), encoding="utf-8")
    patch = Path(__file__).resolve().with_name("juce-ios-pencil.patch")
    # Restore the unified-diff prefix on blank context lines for BSD patch.
    lines = patch.read_text(encoding="utf-8").splitlines(keepends=True)
    diff = "".join(" \n" if line == "\n" else line for line in lines)
    subprocess.run(["patch", "-f", "-F", "0", "-p1"], input=diff, text=True, cwd=gui, check=True)
    shutil.copyfile(patch.with_name("ApexPencilContact.h"), gui / "native/ApexPencilContact.h")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
