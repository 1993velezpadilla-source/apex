import json
from pathlib import Path
from yt_dlp import YoutubeDL


class ReadingProgress:
    """Translate extractor events into the same milestones as LinkAudio::readingStep."""
    def __init__(self, folder):
        self.path = folder / "reading.step"
        self.last = 0

    def debug(self, message):
        if not message.startswith("["):
            return
        for step, token in ((2, "Extracting URL:"), (3, "Downloading webpage"),
                            (4, "client config"), (5, "API JSON"), (6, "Downloading player"),
                            (7, "Solving JS"), (8, "manifest"), (8, "m3u8 information"),
                            (9, "format(s):")):
            if token not in message or (step == 9 and not message.startswith("[info]")):
                continue
            if step > self.last:
                self.last = step
                try:
                    self.path.write_text(str(step), encoding="ascii")
                except OSError:
                    pass
            break

    info = debug

    def warning(self, message):
        pass

    def error(self, message):
        pass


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
        "logger": ReadingProgress(folder),
        "noprogress": True,
        "fixup": "never",
        "outtmpl": str(folder / "source.%(ext)s"),
    }
    with YoutubeDL(options) as client:
        save_metadata(client.extract_info(url, download=True))
