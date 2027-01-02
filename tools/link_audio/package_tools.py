"""Install pinned local MP3 conversion tools into an APEX application bundle."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import platform
import shutil
import urllib.request
import zipfile

ASSETS = {'deno-mac-arm': ('https://github.com/denoland/deno/releases/download/v2.9.9/deno-aarch64-apple-darwin.zip',
                  '09a92f9c78ae8f6215631156dd5585f038aa81f9e20d185d6f8a7dcfe925e17f'),
 'deno-mac-intel': ('https://github.com/denoland/deno/releases/download/v2.9.9/deno-x86_64-apple-darwin.zip',
                    'a9b39ef1fb1839eb3a5c37573f3967ce43be4ea0cc0592cacec7a924b2f9e6cb'),
 'deno-win': ('https://github.com/denoland/deno/releases/download/v2.9.9/deno-x86_64-pc-windows-msvc.zip',
              'efdeb5d780faba02b4af2dddaaae6b360c188f97f0e43774df56e0240b7aeade'),
 'ffmpeg-mac-arm': ('https://files.pythonhosted.org/packages/40/5c/f3d8a657d362cc93b81aab8feda487317da5b5d31c0e1fdfd5e986e55d17/imageio_ffmpeg-0.6.0-py3-none-macosx_11_0_arm64.whl',
                    'b1ae3173414b5fc5f538a726c4e48ea97edc0d2cdc11f103afee655c463fa742'),
 'ffmpeg-mac-intel': ('https://files.pythonhosted.org/packages/da/58/87ef68ac83f4c7690961bce288fd8e382bc5f1513860fc7f90a9c1c1c6bf/imageio_ffmpeg-0.6.0-py3-none-macosx_10_9_intel.macosx_10_9_x86_64.whl',
                      '9d2baaf867088508d4a3458e61eeb30e945c4ad8016025545f66c4b5aaef0a61'),
 'ffmpeg-win': ('https://files.pythonhosted.org/packages/2c/c6/fa760e12a2483469e2bf5058c5faff664acf66cadb4df2ad6205b016a73d/imageio_ffmpeg-0.6.0-py3-none-win_amd64.whl',
                '02fa47c83703c37df6bfe4896aab339013f62bf02c5ebf2dce6da56af04ffc0a'),
 'yt-dlp': ('https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp',
            '64dc23fcd1838b1c085d20b4e60c63add7d8847f93348f58f28dc91ddf9a07cf'),
 'yt-dlp.exe': ('https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp.exe',
                '4ecf269cf8d492df9a1e5c8b52658a2b531bb18cb7739045229707fa3d8c76b6'),
 'yt-dlp_macos': ('https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp_macos',
                  '1f5896e8d8f6a29c97ce1b9831923284cbe852d086a52b9d7286065e5bbed619')}


def download(name):
    url, digest = ASSETS[name]
    with urllib.request.urlopen(url, timeout=180) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Incorrect SHA-256 for {name}")
    return data


def install(target, folder):
    folder.mkdir(parents=True, exist_ok=True)
    if target == "android":
        (folder / "ytdlp").write_bytes(download("yt-dlp"))
        return
    windows = target == "windows"
    # A cross-build needs helpers for the target Mac, independent of the host.
    if windows:
        arch = "win"
    else:
        cpu = os.environ.get("APEX_MAC_TARGET_ARCH") or platform.machine()
        arch = {"arm64": "mac-arm", "x86_64": "mac-intel"}[cpu]
    suffix = ".exe" if windows else ""
    extractor = folder / ("yt-dlp" + suffix)
    extractor.write_bytes(download("yt-dlp.exe" if windows else "yt-dlp_macos"))
    extractor.chmod(0o755)
    for name in ("deno", "ffmpeg"):
        with zipfile.ZipFile(io.BytesIO(download(name + "-" + arch))) as archive:
            if name == "deno":
                member = name + suffix
            else:
                member = next(m for m in archive.namelist() if m.startswith("imageio_ffmpeg/binaries/ffmpeg-"))
                for lic in (m for m in archive.namelist() if "license" in m.lower() and not m.endswith("/")):
                    (folder / ("ffmpeg-" + Path(lic).name)).write_bytes(archive.read(lic))
            dest = folder / (name + suffix)
            with archive.open(member) as src, dest.open("wb") as out:
                shutil.copyfileobj(src, out)
            dest.chmod(0o755)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("target", choices=["windows", "mac", "android"])
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    install(args.target, args.folder)
