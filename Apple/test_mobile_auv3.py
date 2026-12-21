"""Install a real standalone AUv3 and prove APEX processes and restores it."""
import os
from pathlib import Path
import subprocess
import sys
import time

from test_mobile_autosave import sim, BUNDLE
from test_mobile_display import devices, create, PROFILES


def test(app, family, profile):
    udid, model, runtime = create("fx-" + profile, PROFILES[family][profile], *devices())
    print(model, runtime)
    try:
        sim("bootstatus", udid, "-b", timeout=300)
        sim("install", udid, app)
        sim("privacy", udid, "grant", "microphone", BUNDLE)
        subprocess.run(["bash", "Apple/AUv3Fixture/install.sh", udid], check=True, timeout=180)
        data = Path(sim("get_app_container", udid, BUNDLE, "data"))
        sim("launch", udid, BUNDLE, env={**os.environ, "SIMCTL_CHILD_APEX_AUV3_TEST": "1"})
        last = ""
        for _ in range(240):
            marker = next(data.rglob("apex-auv3-result"), None)
            if marker:
                result = marker.read_text(encoding="utf-8-sig")
                if result != last:
                    print(result[len(last):].strip())
                    last = result
                if "FAIL" in result:
                    raise RuntimeError(model + " AUv3 test failed")
                if "PASS AUv3" in result:
                    return
            time.sleep(0.5)
        raise RuntimeError(model + " AUv3 test timeout")
    except Exception:
        subprocess.run(["xcrun", "simctl", "spawn", udid, "log", "show", "--last", "3m",
                        "--style", "compact", "--predicate",
                        'process == "APEX" OR process == "HalfGain" OR eventMessage CONTAINS "com.xziel.apex"'])
        raise
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", udid])
        sim("delete", udid)


if __name__ == "__main__":
    failures = []
    for family, name in (("tablets", "pro11"), ("phones", "regular")):
        try:
            test(sys.argv[1], family, name)
        except Exception as exc:
            failures.append(str(exc))
            print("FAIL", family, exc)
    if failures:
        raise RuntimeError(failures)
