"""Synthetic validator controls; not audio or hardware evidence."""
import itertools
import unittest
from playlist_v20_qualification import assess, RATES, BLOCKS, ACTIVE


def row(tag, **fields):
    return "["+tag+"] "+" ".join(f"{k}={v}" for k,v in fields.items())


def fixture():
    rows=[]
    for r,b,m in itertools.product(RATES,(64,256),range(6)):
        rows.append(row("PLAYLIST-SEEK-PROOF",rate=r,block=b,mode=m,callbacks=48,compared=96*b,failures=0,max_delta=0,legacy_steady_us=10,reuse_steady_us=9,legacy_total_us=20,reuse_total_us=19))
    for r,b,c,m,a in itertools.product(RATES,BLOCKS,(1,2),range(3),(0,1)):
        rows.append(row("PLAYLIST-DIRECT-BUFFERS",rate=r,block=b,channels=c,mode=m,alias=a,callbacks=24,compared=24*b*c,failures=0,direct=24*(1-a),buffered=24*a,baseline_steady_us=10,candidate_steady_us=9))
    for r,b,a,t in itertools.product(RATES,BLOCKS,ACTIVE,(2,3,4)):
        rows.append(row("PLAYLIST-WORKER-CONTENTION",rate=r,block=b,active=a,route=t,callbacks=9216//b,compared=18432,failures=0,max_delta=0,workers=1 if t==3 else 2,backoff=int(t==4),idle=5,scans=10,submitted=a*5,jobs=a*5,ready=a*5,missed=0,owner_max_us=100,owner_p99_us=90,steady_overruns=0,owner_overruns=0,absolute_misses=0))
    for r,b,a,t in itertools.product(RATES,BLOCKS,ACTIVE,(2,3,4,5,6,7)):
        f=11*(a if t in (3,5,7) else 1)
        rows.append(row("PLAYLIST-NATIVE-FALLBACK-OPT",rate=r,block=b,active=a,route=t,callbacks=36864//b,compared=73728,failures=0,max_delta=0,optimized=int(t>=4),forced_blocks=11,forced=f,forced_ready=f,forced_startups=f,native_direct=24 if t>=4 else 0,native_buffered=0,forced_native_direct=12 if t>=4 else 0,forced_owner_overruns=0,forced_absolute_misses=0,absolute_misses=0,forced_owner_max_us=100))
    return "\n".join(rows)


class QualificationTests(unittest.TestCase):
    def test_complete(self):
        x=assess(fixture())
        self.assertEqual((x["functional"],x["timing"]),("PASS","PASS"))
        self.assertFalse(x["productionAuthorized"])
        self.assertEqual(sum(m["cells"] for m in x["matrices"].values()),204)
    def test_cost_ordered_routes_required(self):
        rows=fixture().splitlines()
        new=[r for r in rows if r.startswith("[PLAYLIST-NATIVE-FALLBACK-OPT]") and (" route=6 " in r or " route=7 " in r)]
        self.assertEqual(len(new),24)
        for route in (6,7):
            sample=next(r for r in new if f" route={route} " in r)
            with self.subTest(route=route):
                self.assertEqual(assess("\n".join(r for r in rows if r != sample))["functional"],"FAIL")
                self.assertEqual(assess(fixture()+"\n"+sample)["functional"],"FAIL")
                self.assertEqual(assess(fixture().replace(sample,sample.replace("max_delta=0","max_delta=0.001")))["functional"],"FAIL")
                self.assertEqual(assess(fixture().replace(sample,sample.replace("forced_native_direct=12","forced_native_direct=0")))["functional"],"FAIL")
                late=sample.replace("forced_absolute_misses=0 absolute_misses=0","forced_absolute_misses=1 absolute_misses=1")
                result=assess(fixture().replace(sample,late))
                self.assertEqual((result["functional"],result["timing"]),("PASS","HOLD"))
                self.assertFalse(result["productionAuthorized"])
    def test_cost_ordered_all_lane_witness(self):
        sample=next(r for r in fixture().splitlines() if r.startswith("[PLAYLIST-NATIVE-FALLBACK-OPT]") and " route=7 " in r)
        self.assertIn(" forced=44 ",sample)
        self.assertEqual(assess(fixture().replace(sample,sample.replace(" forced=44 "," forced=11 ")))["functional"],"FAIL")
    def test_missing(self):
        self.assertEqual(assess(fixture().split("\n",1)[1])["functional"],"FAIL")
    def test_duplicate(self):
        s=fixture()
        self.assertEqual(assess(s+"\n"+s.splitlines()[0])["functional"],"FAIL")
    def test_pcm(self):
        self.assertEqual(assess(fixture().replace("max_delta=0","max_delta=0.01"))["functional"],"FAIL")
    def test_bad_count(self):
        self.assertEqual(assess(fixture().replace("compared=18432","compared=1",1))["functional"],"FAIL")
    def test_lost_route(self):
        self.assertEqual(assess(fixture().replace("direct=24 buffered=0","direct=0 buffered=0",1))["functional"],"FAIL")
    def test_deadline(self):
        x=assess(fixture().replace("owner_max_us=100","owner_max_us=20000",1))
        self.assertEqual((x["functional"],x["timing"]),("PASS","HOLD"))
        self.assertFalse(x["productionAuthorized"])
    def test_bad_numeric(self):
        with self.assertRaises(ValueError):
            assess(fixture().replace("owner_max_us=100","owner_max_us=nan",1))
    def test_forced_witness(self):
        self.assertEqual(assess(fixture().replace("forced_native_direct=12","forced_native_direct=0",1))["functional"],"FAIL")


if __name__=="__main__":
    unittest.main()
