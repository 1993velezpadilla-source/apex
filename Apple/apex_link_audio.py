import json
from pathlib import Path
from yt_dlp import YoutubeDL


def download(url, directory):
    folder = Path(directory)
    metadata = folder / "media.json"
    last_percent = -1

    def save_metadata(info):
        fields = ("title", "duration", "filesize", "filesize_approx", "acodec", "vcodec", "ext")
        temporary = folder / "metadata.tmp"
        temporary.write_text(json.dumps({k: info.get(k) for k in fields}), encoding="utf-8")
        temporary.replace(metadata)

    def update(event):
        nonlocal last_percent
        if not metadata.exists() and event.get("info_dict"):
            save_metadata(event["info_dict"])
        total = event.get("total_bytes") or event.get("total_bytes_estimate")
        if total:
            pct = min(100, int(100 * event.get("downloaded_bytes", 0) / total))
        elif event.get("fragment_count"):
            pct = int(100 * event.get("fragment_index", 0) / event["fragment_count"])
        else:
            return
        if pct > last_percent:
            last_percent = pct
            (folder / "download.pct").write_text(str(pct))

    options = {
        "format": "bestaudio[ext=m4a][protocol^=http]/best[ext=mp4][protocol^=http]/bestaudio/best",
        "noplaylist": True,
        "socket_timeout": 25,
        "retries": 2,
        "concurrent_fragment_downloads": 4,
        "progress_hooks": [update],
        "cachedir": False,
        "quiet": True,
        "fixup": "never",
        "outtmpl": str(folder / "source.%(ext)s"),
    }
    with YoutubeDL(options) as client:
        save_metadata(client.extract_info(url, download=True))
