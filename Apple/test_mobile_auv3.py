"""Install a real standalone AUv3 and prove APEX processes and restores it."""
import os
import signal
from pathlib import Path
import subprocess
import sys
import time

from test_mobile_autosave import sim, BUNDLE
from test_mobile_display import devices, create, PROFILES


def install_fixture(udid, live=False):
    # A cold simulator can spend minutes in LaunchServices even after the
    # app has copied. Stop the helper process group before a fresh attempt.
    command = ["bash", "Apple/AUv3Fixture/install.sh", udid]
    env = {**os.environ, "APEX_AUV3_LIVE_INSTALL": "1" if live else "0"}
    for attempt in range(2):
        with subprocess.Popen(command, env=env, start_new_session=True) as job:
            try:
                job.wait(timeout=360)
            except subprocess.TimeoutExpired:
                os.killpg(job.pid, signal.SIGKILL)
                job.wait()
                if attempt:
                    raise
                print("Retrying stalled fixture installation on", udid, flush=True)
                continue
            if job.returncode:
                raise subprocess.CalledProcessError(job.returncode, command)
            return


def test(app, family, profile):
    udid, model, runtime = create("fx-" + profile, PROFILES[family][profile], *devices())
    print(model, runtime)
    try:
        sim("bootstatus", udid, "-b", timeout=480)
        sim("install", udid, app)
        sim("privacy", udid, "grant", "microphone", BUNDLE)
        # iPad refreshes a stale Master FX list with a preinstalled effect.
        # iPhone sees a different vendor's music effect arrive during a Track FX search.
        live = family == "phones"
        component = "aumf,RgMu,RdgT" if live else "aufx,AxHf,Xzil"
        installed = False
        if not live:
            install_fixture(udid)
            installed = True
        data = Path(sim("get_app_container", udid, BUNDLE, "data"))
        sim("launch", udid, BUNDLE, env={**os.environ, "SIMCTL_CHILD_APEX_AUV3_TEST": "1",
                                        "SIMCTL_CHILD_APEX_AUV3_LATE": "1" if live else "0"})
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
                if not installed and "WAIT Track FX registration" in result:
                    if "Picker AUv3" in result or "PASS AUv3" in result:
                        raise RuntimeError(model + " selected an AUv3 before fixture installation")
                    install_fixture(udid, live=True)
                    installed = True
                if "PASS AUv3" in result:
                    picks = [line.split()[2] for line in result.splitlines() if line.startswith("Picker AUv3 ")]
                    if not installed or picks != ["AudioUnit:Effects/" + component]:
                        raise RuntimeError(model + " AUv3 didn't pass through the FX picker")
                    if live and result.count("WAIT Track FX registration") != 1:
                        raise RuntimeError(model + " did not verify live AUv3 registration")
                    if not live and result.count("PASS native AU editor mounted and closed") != 1:
                        raise RuntimeError(model + " did not verify the vendor editor")
                    if not live and result.count("PASS outside control active with native editor open") != 1:
                        raise RuntimeError(model + " did not verify the editor after an outside control gained focus")
                    return
            time.sleep(0.5)
        raise RuntimeError(model + " AUv3 test timeout")
    except Exception:
        subprocess.run(["xcrun", "simctl", "spawn", udid, "log", "show", "--last", "3m",
                        "--style", "compact", "--predicate",
                        'process == "APEX" OR process == "HalfGain" OR eventMessage CONTAINS "com.xziel.apex" '
                        'OR eventMessage CONTAINS "org.example.ridgetest.fixture"'])
        raise
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", udid])
        sim("delete", udid)


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[2] not in ("phones", "tablets"):
        raise ValueError("Invalid device family")
    failures = []
    for family, name in (("tablets", "pro11"), ("phones", "regular")):
        if len(sys.argv) > 2 and family != sys.argv[2]:
            continue
        try:
            test(sys.argv[1], family, name)
        except Exception as exc:
            failures.append(str(exc))
            print("FAIL", family, exc)
    if failures:
        raise RuntimeError(failures)
