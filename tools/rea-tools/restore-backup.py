import argparse, hashlib, json, pathlib, shutil, sys, tempfile, zipfile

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
    if rel.startswith("out/"):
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

def safe_extract(z, dest):
    dest = pathlib.Path(dest).resolve()
    for info in z.infolist():
        target = (dest / info.filename).resolve()
        if target != dest and dest not in target.parents:
            raise RuntimeError(f"unsafe zip entry: {info.filename}")
    z.extractall(dest)

def copy_tree(src, dst):
    src = pathlib.Path(src)
    dst = pathlib.Path(dst)
    for p in sorted(x for x in src.rglob("*") if x.is_file()):
        rel = p.relative_to(src)
        if excluded(rel.as_posix()):
            continue
        out = dst / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(p, out)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zip", required=True)
    ap.add_argument("--destination", required=True, help="Portable root, e.g. ...\\kindria-rea-portable")
    ap.add_argument("--repo-destination", default="", help="Optional repo root to restore tools/research")
    ap.add_argument("--verify-only", action="store_true")
    args = ap.parse_args()
    zpath = pathlib.Path(args.zip).resolve()
    dest = pathlib.Path(args.destination).resolve()
    with tempfile.TemporaryDirectory(prefix="rea-restore-") as td:
        tmp = pathlib.Path(td)
        with zipfile.ZipFile(zpath) as z:
            safe_extract(z, tmp)
        manifest_path = tmp / "MANIFEST.json"
        if not manifest_path.is_file():
            raise SystemExit("MANIFEST.json missing from backup")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        errors = []
        for prefix, expected in manifest["tree_hashes"].items():
            root = tmp / prefix
            if not root.is_dir():
                errors.append(f"missing tree in backup: {prefix}")
                continue
            actual, count = tree_hash(root)
            if actual != expected["sha256"] or count != expected["files"]:
                errors.append(f"tree mismatch: {prefix} expected={expected['sha256']}/{expected['files']} actual={actual}/{count}")
            else:
                print(f"OK tree {prefix} files={count}")
        if errors:
            print("\n".join(errors))
            raise SystemExit("backup verification failed")
        print("Backup tree hashes verified.")
        if args.verify_only:
            return
        if not dest.is_dir():
            raise SystemExit(f"destination does not exist: {dest}")
        copy_tree(tmp / "overlay" / "extensions" / "audio", dest / "extensions" / "audio")
        copy_tree(tmp / "overlay" / "bin", dest / "bin")
        copy_tree(tmp / "runtime" / "python312", dest / "runtime" / "python312")
        copy_tree(tmp / "runtime" / "node-win-x64", dest / "runtime" / "node-win-x64")
        copy_tree(tmp / "runtime" / "npm", dest / "runtime" / "npm")
        for name, meta in manifest["key_hashes"].items():
            p = dest / meta["path"]
            if not p.is_file():
                raise SystemExit(f"restored key missing: {p}")
            actual = sha_file(p)
            if actual != meta["sha256"]:
                raise SystemExit(f"restored key hash mismatch: {name} {p}")
            print(f"OK key {name} {meta['sha256']}")
        if args.repo_destination:
            repo = pathlib.Path(args.repo_destination).resolve()
            copy_tree(tmp / "tools" / "rea-tools", repo / "tools" / "rea-tools")
            copy_tree(tmp / "research" / "rea-tools", repo / "research" / "rea-tools")
            print(f"Restored tools/report into {repo}")
        print(f"Restored portable overlay and runtimes into {dest}")

if __name__ == "__main__":
    main()
