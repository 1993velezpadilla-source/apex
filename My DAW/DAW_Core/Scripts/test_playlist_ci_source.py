"""Source audit controls use disposable real Git repositories."""
import json
import os
import shutil
import sys
from pathlib import Path
import subprocess
import tempfile
import unittest
from playlist_ci_source import snapshot,verify_prepared,generated_path,TESTS


class SourceAuditTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)/"repo"
        self.root.mkdir()
        self.git("init","-q")
        self.git("config","user.email","ci@example.invalid")
        self.git("config","user.name","CI")
        self.header=TESTS+"JuceLibraryCode/JuceHeader.h"
        self.project=TESTS+"APEXTests.jucer"
        self.source=TESTS+"Source/engine.cpp"
        for path,data in ((self.header,"generated"),(self.project,'<JUCERPROJECT a="1" b="2"/>'),(self.source,"original")):
            self.write(path,data)
        self.git("add",".")
        self.git("commit","-qm","fixture")
        self.commit=self.git("rev-parse","HEAD").strip()
        self.attestation=Path(self.temp.name)/"prepared.json"

    def git(self,*args):
        return subprocess.check_output(["git","-C",str(self.root),*args]).decode()

    def write(self,path,data):
        p=self.root/path
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_text(data,encoding="utf-8")

    def save(self):
        self.attestation.write_text(json.dumps({"checkout":{"commit":self.commit,"entries":[]},"prepared":snapshot(self.root,self.commit)}))

    def test_clean(self):
        self.assertEqual(snapshot(self.root,self.commit,clean=True)["entries"],[])

    def test_prepared_verified(self):
        self.write(self.header,"regenerated")
        self.save()
        self.assertTrue(verify_prepared(self.attestation,self.commit,self.root)["dirty"])

    def test_initial_dirty_rejected(self):
        self.write(self.header,"regenerated")
        with self.assertRaises(ValueError): snapshot(self.root,self.commit,clean=True)

    def test_source_rejected(self):
        self.write(self.source,"changed")
        with self.assertRaises(ValueError): snapshot(self.root,self.commit)

    def test_changed_after_preparation_rejected(self):
        self.write(self.header,"regenerated")
        self.save()
        self.write(self.header,"changed later")
        with self.assertRaises(ValueError): verify_prepared(self.attestation,self.commit,self.root)

    def test_semantic_project_change_rejected(self):
        self.write(self.project,'<JUCERPROJECT a="9" b="2"/>')
        with self.assertRaises(ValueError): snapshot(self.root,self.commit)

    def test_xml_format_only(self):
        self.write(self.project,'<JUCERPROJECT b="2" a="1" />\n')
        self.assertEqual(len(snapshot(self.root,self.commit)["entries"]),1)

    def test_untracked_source_rejected(self):
        self.write(TESTS+"Source/other.cpp","x")
        with self.assertRaises(ValueError): snapshot(self.root,self.commit)

    def test_staged_generated_rejected(self):
        self.write(self.header,"regenerated")
        self.git("add",self.header)
        with self.assertRaises(ValueError): snapshot(self.root,self.commit)

    def test_validator_import_preserves_clean_source(self):
        scripts = self.root / "Scripts"
        scripts.mkdir()
        for name in ("playlist_v20_qualification.py", "playlist_activation_evidence.py", "playlist_ci_source.py"):
            shutil.copyfile(Path(__file__).resolve().parent / name, scripts / name)
        self.git("add","Scripts")
        self.git("commit","-qm","validator fixture")
        commit = self.git("rev-parse","HEAD").strip()
        env = dict(os.environ)
        env.pop("PYTHONDONTWRITEBYTECODE", None)
        env.pop("PYTHONPYCACHEPREFIX", None)
        subprocess.run([sys.executable, str(scripts / "playlist_v20_qualification.py"), "--help"],
                       cwd=self.root, env=env, check=True, capture_output=True)
        self.assertFalse((scripts / "__pycache__").exists())
        self.assertEqual(snapshot(self.root,commit,clean=True)["entries"],[])

    def test_scope(self):
        self.assertFalse(generated_path(TESTS+"Builds/VisualStudio2026/evidence/other.cpp"))
        self.assertFalse(generated_path(TESTS+"JuceLibraryCode/Other.cpp"))
        self.assertTrue(generated_path(TESTS+"Fixtures/VST3/Builds/VisualStudio2026Mono/APEXTestVST3Mono_VST3.vcxproj"))


if __name__=="__main__":
    unittest.main()
