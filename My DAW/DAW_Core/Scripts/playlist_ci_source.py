"""Audit pinned Projucer output without treating arbitrary dirty source as clean."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import xml.etree.ElementTree as ET

TESTS = "My DAW/DAW_Core/Tests/"
PROJECTS = {
    "": ("APEXTests", "VisualStudio2026"),
    "Fixtures/VST3/": ("APEXTestVST3", "VisualStudio2026"),
    "Fixtures/VST3/DenseE2B/": ("APEXTestVST3DenseE2B", "VisualStudio2026DenseE2B"),
}
FIXTURE = "Fixtures/VST3/"
VARIANTS = ("Mono", "Automation", "Fault", "State")


def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args])


def repository():
    return Path(git(Path(__file__).resolve().parent, "rev-parse", "--show-toplevel").decode().strip())


def generated_path(path):
    if not path.startswith(TESTS):
        return False
    relative = path[len(TESTS):]
    projects = [(d, n, b) for d, (n, b) in PROJECTS.items()]
    projects += [(FIXTURE, "APEXTestVST3"+v, "VisualStudio2026"+v) for v in VARIANTS]
    for directory, name, build in projects:
        prefix = directory+"Builds/"+build+"/"
        if relative.startswith(prefix):
            leaf = relative[len(prefix):]
            if leaf in (name+".sln", "resources.rc"):
                return True
            if any(leaf == name+s+e for s in ("_ConsoleApp","_SharedCode","_VST3","_VST3ManifestHelper") for e in (".vcxproj",".vcxproj.filters")):
                return True
        prefix = directory+"JuceLibraryCode/"
        if relative.startswith(prefix):
            leaf = relative[len(prefix):]
            if leaf in ("JuceHeader.h","JucePluginDefines.h","AppConfig.h","ReadMe.txt"):
                return True
            if re.fullmatch(r"include_juce_[A-Za-z0-9_]+\.(?:cpp|c|mm)",leaf):
                return True
    return False


def project_input(path):
    return path in {TESTS+d+n+".jucer" for d,(n,b) in PROJECTS.items()} | {
        TESTS+FIXTURE+"APEXTestVST3"+v+".jucer" for v in VARIANTS}


def xml_identity(data):
    def node(e):
        return (e.tag, tuple(sorted(e.attrib.items())), (e.text or "").strip(),
                (e.tail or "").strip(), tuple(node(c) for c in e))
    return node(ET.fromstring(data))


def snapshot(root, commit, clean=False):
    head = git(root,"rev-parse","HEAD").decode().strip()
    if head != commit or not re.fullmatch(r"[0-9a-f]{40}",commit):
        raise ValueError("source commit mismatch")
    raw = git(root,"status","--porcelain=v1","-z","--untracked-files=all","--ignore-submodules=none","--no-renames")
    entries = []
    rejected = []
    for item in raw.split(b"\0"):
        if not item:
            continue
        status, path = item[:2].decode("ascii"), item[3:].decode("utf-8")
        print(f"[PLAYLIST-SOURCE-AUDIT] {status} {path}",flush=True)
        # No staged changes, deletes, renames, submodule changes or arbitrary inputs.
        if clean or status not in (" M","??"):
            rejected.append(path)
            continue
        p = root / PurePosixPath(path)
        if p.is_symlink() or not p.is_file() or not p.resolve().is_relative_to(root.resolve()):
            rejected.append(path)
            continue
        data = p.read_bytes()
        if project_input(path) and status == " M":
            try:
                allowed = xml_identity(data) == xml_identity(git(root,"show","HEAD:"+path))
            except (ET.ParseError, subprocess.CalledProcessError):
                allowed = False
        else:
            allowed = generated_path(path)
        if not allowed:
            rejected.append(path)
            continue
        entries.append({"path":path,"status":status,"sha256":hashlib.sha256(data).hexdigest(),"bytes":len(data)})
    if rejected:
        raise ValueError("unexpected source changes: "+", ".join(rejected))
    return {"commit":head,"entries":sorted(entries,key=lambda e:e["path"])}


def verify_prepared(path, commit, root=None):
    saved = json.loads(Path(path).read_text(encoding="utf-8"))
    if saved["checkout"] != {"commit":commit,"entries":[]}:
        raise ValueError("missing clean checkout witness")
    final = snapshot(root or repository(),commit)
    if final != saved["prepared"]:
        raise ValueError("source changed after Projucer preparation")
    return {"checkout":saved["checkout"],"prepared":saved["prepared"],"final":final,
            "dirty":bool(final["entries"]),"policy":"pinned-projucer-generated-only"}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("phase",choices=("checkout","prepared"))
    p.add_argument("--commit",required=True)
    p.add_argument("--out",required=True,type=Path)
    p.add_argument("--baseline",type=Path)
    a=p.parse_args()
    root=repository()
    if a.phase=="checkout":
        result={"checkout":snapshot(root,a.commit,clean=True)}
    else:
        if a.baseline is None:
            p.error("--baseline required")
        result=json.loads(a.baseline.read_text(encoding="utf-8"))
        if result != {"checkout":{"commit":a.commit,"entries":[]}}:
            raise ValueError("missing clean checkout witness")
        result["prepared"]=snapshot(root,a.commit)
    a.out.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print("[PLAYLIST-SOURCE-AUDIT] "+a.phase+" PASS")


if __name__=="__main__":
    main()
