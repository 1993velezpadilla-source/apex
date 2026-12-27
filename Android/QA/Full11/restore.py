"""Restore the original test session locally using its separate private file."""
import argparse
import hashlib
import json
from pathlib import Path

from cryptography.hazmat.primitives.ciphers.aead import AESGCM


def restore(keyfile: Path, output: Path) -> None:
    directory = Path(__file__).resolve().parent
    if output.exists():
        raise FileExistsError("Choose a new output path")
    if directory in output.resolve().parents:
        raise ValueError("Keep the restored session outside the fixture directory")
    config = json.loads(keyfile.read_text(encoding="utf-8"))
    encrypted = b"".join((directory / f"full11.{i:02d}.bin").read_bytes() for i in range(25))
    if hashlib.sha256(encrypted).hexdigest() != config["digest"]:
        raise ValueError("Incomplete or mismatched fixture")
    key = bytes.fromhex(config["key"])
    data = AESGCM(key).decrypt(encrypted[:12], encrypted[12:], b"APEX private QA v1")
    if hashlib.sha256(data).hexdigest() != config["expected"]:
        raise ValueError("Unexpected project digest")
    with output.open("xb") as stream:
        stream.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("keyfile", type=Path, help="Private JSON stored outside Git")
    parser.add_argument("output", type=Path, help="New .apexzip path outside Git")
    args = parser.parse_args()
    restore(args.keyfile, args.output)
    print("Verified and restored the original APEX archive")
