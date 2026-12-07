import argparse, hashlib, json, os, pathlib, sys, time, zipfile

def sha_bytes(b):
    return hashlib.sha256(b).hexdigest()

def sha_file(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()

def excluded(rel):
    parts = pathlib.PurePosixPath(rel).parts
    if "__pycache__" in parts:
        return True
    if rel.endswith(".pyc") or rel.endswith(".pyo"):
        return True
    if "/out/" in ("/" + rel) or rel.startswith("out/"):
        return True
    return False

def tree_hash(root):
    root = pathlib.Path(root)
    h = hashlib.sha256()
    count = 0
    for p in sorted(x for x in root.rglob("*") if x.is_file()):
        rel = p.relative_to(root).as_posix()
        if excluded(rel):
            continue
        h.update(rel.encode())
        h.update(b"\0")
        h.update(p.read_bytes())
        count += 1
    return h.hexdigest(), count

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--portable", required=True)
    ap.add_argument("--repo", required=True)
    ap.add_argument("--output", required=True)
    args = ap.parse_args()
    portable = pathlib.Path(args.portable)
    repo = pathlib.Path(args.repo)
    output = pathlib.Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        raise SystemExit(f"refusing to overwrite existing backup: {output}")

    overlay_dirs = [("overlay/extensions/audio", portable / "extensions" / "audio"),
                    ("overlay/bin", portable / "bin")]
    runtime_dirs = [("runtime/python312", portable / "runtime" / "python312"),
                    ("runtime/node-win-x64", portable / "runtime" / "node-win-x64"),
                    ("runtime/npm", portable / "runtime" / "npm")]
    tools_dirs = [("tools/rea-tools", repo / "tools" / "rea-tools"),
                  ("research/rea-tools", repo / "research" / "rea-tools")]

    overlay_hash, overlay_count = tree_hash(portable / "extensions" / "audio")
    bin_hash, bin_count = tree_hash(portable / "bin")
    python_hash, python_count = tree_hash(portable / "runtime" / "python312")
    node_hash, node_count = tree_hash(portable / "runtime" / "node-win-x64")
    npm_hash, npm_count = tree_hash(portable / "runtime" / "npm")
    tools_hash, tools_count = tree_hash(repo / "tools" / "rea-tools")
    research_hash, research_count = tree_hash(repo / "research" / "rea-tools")

    key_files = {
        "launcher": portable / "bin" / "rea.exe",
        "native_host": portable / "extensions" / "audio" / "native-host" / "rea-native-host.exe",
        "node": portable / "runtime" / "node-win-x64" / "node.exe",
        "python": portable / "runtime" / "python312" / "python.exe",
        "pip": portable / "extensions" / "audio" / "bootstrap" / "pip.pyz",
        "integration_manifest": portable / "extensions" / "audio" / "INTEGRATION_MANIFEST.json",
    }
    key_hashes = {}
    for name, p in key_files.items():
        if p.is_file():
            key_hashes[name] = {"path": p.relative_to(portable).as_posix(), "sha256": sha_file(p)}
    patched_dir = repo / "tools" / "rea-tools" / "patched"
    patched = {}
    if patched_dir.is_dir():
        for p in sorted(patched_dir.glob("*.py")) + sorted(patched_dir.glob("*.cmd")):
            patched[p.name] = sha_file(p)

    manifest = {
        "schema": "apex.rea-tools.backup.v1",
        "created_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "source_portable": str(portable),
        "restore_script": "restore-backup.py",
        "tree_hashes": {
            "overlay/extensions/audio": {"sha256": overlay_hash, "files": overlay_count},
            "overlay/bin": {"sha256": bin_hash, "files": bin_count},
            "runtime/python312": {"sha256": python_hash, "files": python_count},
            "runtime/node-win-x64": {"sha256": node_hash, "files": node_count},
            "runtime/npm": {"sha256": npm_hash, "files": npm_count},
            "tools/rea-tools": {"sha256": tools_hash, "files": tools_count},
            "research/rea-tools": {"sha256": research_hash, "files": research_count},
        },
        "key_hashes": key_hashes,
        "patched_files": patched,
        "notes": [
            "Backup is functional, not a Git artifact.",
            "It contains proprietary third-party binaries only where they were already present on this machine.",
            "Do not publish this ZIP or the UAD binaries. It is for local disaster recovery.",
        ],
    }
    manifest_bytes = (json.dumps(manifest, indent=2) + "\n").encode()
    restore = (pathlib.Path(__file__).resolve().parent / "restore-backup.py").read_bytes()
    readme = b"""REA Tools functional backup
===========================

Contents
  overlay/                Integrated portable overlay (extensions/audio + bin)
  runtime/python312/      Embedded Python runtime and site-packages
  runtime/node-win-x64/   Embedded Node runtime
  tools/rea-tools/        Launcher source, patches, reports scripts
  research/rea-tools/     Certification report and evidence
  MANIFEST.json           Tree hashes + key file hashes
  restore-backup.py       Verifier/restorer

Restore on Windows
  python restore-backup.py --zip <this.zip> --destination <portable-root>

The destination is not deleted. Existing files with the same names are overwritten.
Verify only:
  python restore-backup.py --zip <this.zip> --destination <portable-root> --verify-only

SECURITY
  This backup contains authorized third-party binaries (UADx VST3 host support,
  Node, Python). Do not upload it to GitHub or any public location.
"""
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for prefix, root in overlay_dirs + runtime_dirs + tools_dirs:
            if not root.is_dir():
                continue
            for p in sorted(x for x in root.rglob("*") if x.is_file()):
                rel = p.relative_to(root).as_posix()
                if excluded(rel):
                    continue
                z.write(p, f"{prefix}/{rel}")
        z.writestr("MANIFEST.json", manifest_bytes)
        z.writestr("RESTORE.md", readme)
        z.writestr("restore-backup.py", restore)
    outer = sha_file(output)
    (output.with_suffix(output.suffix + ".sha256")).write_text(outer + "  " + output.name + "\n", encoding="ascii")
    print(json.dumps({"zip": str(output), "bytes": output.stat().st_size, "sha256": outer,
                      "tree_hashes": manifest["tree_hashes"]}, indent=2))

if __name__ == "__main__":
    main()
