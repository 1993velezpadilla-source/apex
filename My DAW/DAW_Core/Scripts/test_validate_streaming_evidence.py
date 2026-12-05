import hashlib
import json
import tempfile
import unittest
from decimal import Decimal
from pathlib import Path
from validate_streaming_evidence import CELLS, FIELDS, rows, evaluate, validate

COMMIT = "a"*40

def make_row(rate, n, **changes):
    d = dict(rate=rate, buffer=n, sources=8, exact_seek_pcm=48*n,
             callbacks=81920//n, compared=81920*16, missing=0, wrong=0,
             over=0, late_starts=0, late_completions=0, missing_callbacks=0,
             max_missing_source_frames=0, budget_us=f"{Decimal(n)*10**6/rate:.3f}",
             initial_prime_us="100.000", cold_seek_us="200.000")
    for kind in ("render","wake_late","completion_late"):
        for p in ("p50","p95","p99","max"):
            d[f"{p}_{kind}_us"] = "10.000" if kind == "render" else "0.000"
    d.update(changes)
    assert set(d) == FIELDS
    return "[STREAM_RT_MATRIX] "+" ".join(f"{k}={v}" for k,v in d.items())

def matrix(**changes):
    return "\n".join(make_row(*key,**changes) if key == (48000,32) else make_row(*key) for key in sorted(CELLS))

class Tests(unittest.TestCase):
    def test_matrix(self):
        parsed=rows(matrix())
        self.assertEqual(len(parsed),8)
        self.assertTrue(all(evaluate(d)["performance_candidate"] for d in parsed.values()))
        self.assertFalse(any(evaluate(d)["runtime_authorized"] for d in parsed.values()))

    def test_pacing_tags(self):
        standard=matrix()
        highres=matrix().replace("[STREAM_RT_MATRIX]", "[STREAM_RT_HIGHRES]")
        both=standard+"\n"+highres
        self.assertEqual(len(rows(both)),8)
        self.assertEqual(len(rows(both,"[STREAM_RT_HIGHRES]")),8)
        with self.assertRaises(ValueError):
            rows(standard,"[STREAM_RT_HIGHRES]")
        with self.assertRaises(ValueError):
            rows(both+"\n"+highres,"[STREAM_RT_HIGHRES]")

    def test_quality_failures(self):
        for changes in (
            {"wrong":1}, {"over":1}, {"late_starts":1,"late_completions":1},
            {"missing":1,"missing_callbacks":1,"max_missing_source_frames":1,"compared":81920*16-2},
            {"p99_render_us":"200.000","max_render_us":"210.000"},
            {"max_render_us":"340.000"},
        ):
            with self.subTest(changes=changes):
                self.assertFalse(evaluate(rows(matrix(**changes))[(48000,32)])["performance_candidate"])

    def test_malformed(self):
        for text in (matrix()+"\n"+make_row(48000,32),
                     "\n".join(matrix().splitlines()[:-1]),
                     matrix().replace("wrong=0","wrong=0 wrong=0",1),
                     matrix().replace("p99_render_us=10.000","p99_render_us=NaN",1)):
            with self.assertRaises(ValueError):
                rows(text)
        for changes in ({"sources":4},{"compared":1},{"callbacks":1},{"exact_seek_pcm":1},
                        {"p99_render_us":"1.000"},{"missing":1},{"late_starts":2}):
            with self.subTest(changes=changes):
                with self.assertRaises(ValueError):
                    evaluate(rows(matrix(**changes))[(48000,32)])

    def test_manifest_integrity(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            for name,data in {"stdout.txt":matrix(),"results.json":"{}","run-status.json":'{"status":"PASS"}'}.items():
                (p/name).write_text(data,encoding="utf-8")
            manifest={"schemaVersion":1,"runId":"fixture","environment":{},
                "source":{"outerCommit":COMMIT,"applicationCommit":COMMIT,"outerDirty":False,"applicationDirty":False},
                "build":{"configuration":"Release","platform":"x64","binarySha256":"b"*64},
                "execution":{"exitCode":0},"artifacts":[]}
            for f in p.iterdir():
                manifest["artifacts"].append({"path":f.name,"bytes":f.stat().st_size,
                    "sha256":hashlib.sha256(f.read_bytes()).hexdigest()})
            m=p/"manifest.json"
            def save(): m.write_text(json.dumps(manifest),encoding="utf-8")
            save()
            self.assertEqual(len(validate(p,COMMIT)["cells"]),8)
            self.assertFalse(validate(p,COMMIT)["runtime_authorized"])
            with self.assertRaises(ValueError): validate(p,COMMIT,True)
            path=p/"stdout.txt"
            path.write_text(matrix()+"\n"+matrix().replace("[STREAM_RT_MATRIX]","[STREAM_RT_HIGHRES]"),encoding="utf-8")
            for artifact in manifest["artifacts"]:
                if artifact["path"]=="stdout.txt":
                    artifact["bytes"]=path.stat().st_size
                    artifact["sha256"]=hashlib.sha256(path.read_bytes()).hexdigest()
            save()
            result=validate(p,COMMIT,True)
            self.assertEqual(len(result["pacing_comparison"]),8)
            self.assertFalse(any(c["runtime_authorized"] for c in result["pacing_comparison"]))
            with self.assertRaises(ValueError): validate(p,"c"*40)
            manifest["source"]["outerDirty"]=True;save()
            with self.assertRaises(ValueError): validate(p,COMMIT)
            diagnostic=validate(p,COMMIT,True,True)
            self.assertFalse(diagnostic["source_clean"])
            self.assertTrue(diagnostic["diagnostic_only"])
            self.assertTrue(all(c["numerical_limits_met"] for c in diagnostic["cells"]))
            self.assertFalse(any(c["performance_candidate"] or c["runtime_authorized"] for c in diagnostic["cells"]))
            self.assertFalse(any(c["high_resolution"]["performance_candidate"] for c in diagnostic["pacing_comparison"]))
            with self.assertRaises(ValueError): validate(p,"c"*40,True,True)
            with self.assertRaises(ValueError): validate(p,COMMIT,True,False)
            manifest["source"]["outerDirty"]=False;save()
            (p/"stdout.txt").write_text(matrix(wrong=1),encoding="utf-8")
            with self.assertRaises(ValueError): validate(p,COMMIT)

if __name__ == "__main__":
    unittest.main()
