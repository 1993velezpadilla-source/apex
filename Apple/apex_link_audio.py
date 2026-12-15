from pathlib import Path
from yt_dlp import YoutubeDL


def download(url, directory):
    # Prefer native HTTP audio that Core Audio can decode.
    options = {
        "format": "bestaudio[ext=m4a][protocol^=http]/best[ext=mp4][protocol^=http]/bestaudio/best",
        "noplaylist": True,
        "socket_timeout": 25,
        "retries": 2,
        "cachedir": False,
        "quiet": True,
        "fixup": "never",
        "outtmpl": str(Path(directory) / "source.%(ext)s"),
    }
    with YoutubeDL(options) as client:
        client.extract_info(url, download=True)
