#!/usr/bin/env python3
"""Sign an aligned APEX Preview package offline using its permanent identity."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

CERT_SHA256 = "90586cfe329fa73d1335a2c6f7085a04a3ad1184a93d01ea5ce8c4f562f42c55"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--keystore", required=True, type=Path)
    parser.add_argument("--password-file", required=True, type=Path)
    parser.add_argument("--apksigner", default="apksigner")
    args = parser.parse_args()
    if args.source.suffix != ".unsigned" or args.output.suffix != ".apk":
        parser.error("Expected an aligned .unsigned input and an .apk output")
    with tempfile.TemporaryDirectory(dir=args.output.parent) as directory:
        signed = Path(directory) / "APEX-Preview.apk"
        subprocess.run([args.apksigner, "sign", "--ks", args.keystore,
                        "--ks-key-alias", "apex-preview", "--ks-pass",
                        "file:" + str(args.password_file), "--v4-signing-enabled", "false",
                        "--out", signed, args.source], check=True)
        result = subprocess.check_output([args.apksigner, "verify", "--verbose",
                                         "--print-certs", signed], text=True)
        digests = re.findall(r"^Signer #\d+ certificate SHA-256 digest: (\w+)$", result, re.M)
        if digests != [CERT_SHA256] or "Verified using v2 scheme (APK Signature Scheme v2): true" not in result:
            raise SystemExit("The signed package failed the APEX Preview certificate check")
        os.replace(signed, args.output)
    print(f"Verified APEX Preview signer {CERT_SHA256} and wrote {args.output.name}")


if __name__ == "__main__":
    main()
