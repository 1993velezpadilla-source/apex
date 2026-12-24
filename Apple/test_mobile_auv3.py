"""Install a real standalone AUv3 and prove APEX processes and restores it."""
import os
import signal
from pathlib import Path
import subprocess
import sys
import time

from test_mobile_autosave import sim, BUNDLE
from test_mobile_display import boot_simulator, devices, create, PROFILES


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
        boot_simulator(udid)
        sim("install", udid, app, timeout=360)
        sim("privacy", udid, "grant", "microphone", BUNDLE, timeout=120)
        # iPad refreshes a stale Master FX list with a preinstalled effect.
        # iPhone sees a different vendor's music effect arrive during a Track FX search.
        live = family == "phones"
        if not live:
            install_fixture(udid)
        data = Path(sim("get_app_container", udid, BUNDLE, "data", timeout=90))
        sim("launch", udid, BUNDLE, timeout=180,
            env={**os.environ, "SIMCTL_CHILD_APEX_AUV3_TEST": "1",
                 "SIMCTL_CHILD_APEX_AUV3_LATE": "1" if live else "0"})
        wait_for_probe(data, udid, model, live)
    except Exception:
        # Limit diagnostics so a slow log service cannot hide the original failure.
        try:
            subprocess.run(["xcrun", "simctl", "spawn", udid, "log", "show", "--last", "3m",
                            "--style", "compact", "--predicate",
                            'process == "HalfGain" OR (process == "APEX" AND '
                            '(subsystem CONTAINS[c] "audio" OR subsystem CONTAINS[c] "pluginkit" '
                            'OR subsystem CONTAINS[c] "extension")) '
                            'OR eventMessage CONTAINS "org.example.ridgetest.fixture.HalfGain" '
                            'OR eventMessage CONTAINS "com.xziel.apex.fixture.HalfGain"'], timeout=90)
        except subprocess.TimeoutExpired:
            print("Simulator logs timed out on", model)
        raise
    finally:
        try:
            subprocess.run(["xcrun", "simctl", "shutdown", udid], timeout=90)
        finally:
            sim("delete", udid, timeout=90)


def wait_for_probe(data, udid, model, live):
    component = "aumf,RgMu,RdgT" if live else "aufx,AxHf,Xzil"
    installed = not live
    picked = False
    marker = None
    last = ""
    phase = "opening the FX picker"
    deadline = time.monotonic() + 180
    while time.monotonic() < deadline:
        if marker is None:
            marker = next(data.rglob("apex-auv3-result"), None)
        if marker:
            result = marker.read_text(encoding="utf-8-sig")
            if result != last:
                print(result[len(last):].strip(), flush=True)
                last = result
            if "FAIL" in result:
                raise RuntimeError(model + " AUv3 test failed")
            if not installed and "WAIT Track FX registration" in result:
                if "Picker AUv3" in result or "PASS AUv3" in result:
                    raise RuntimeError(model + " selected an AUv3 before fixture installation")
                install_fixture(udid, live=True)
                installed = True
                phase = "waiting for live registration in the filtered Track FX picker"
                deadline = time.monotonic() + 240
            if not picked and "Picker AUv3 " in result:
                picked = True
                phase = "processing and restoring the effect"
                deadline = time.monotonic() + 120
            lines = result.splitlines()
            if "PASS AUv3" in lines:
                picks = [line.split()[2] for line in lines if line.startswith("Picker AUv3 ")]
                if not installed or picks != ["AudioUnit:Effects/" + component]:
                    raise RuntimeError(model + " AUv3 didn't pass through the FX picker")
                if any(sum(line.startswith(stage) for line in lines) != 1
                       for stage in ("FX ", "Bypass ", "Restored ")):
                    raise RuntimeError(model + " incomplete or duplicated audio checks")
                if live and result.count("WAIT Track FX registration") != 1:
                    raise RuntimeError(model + " did not verify live AUv3 registration")
                if not live and result.count("PASS native AU editor mounted and closed") != 1:
                    raise RuntimeError(model + " did not verify the vendor editor")
                if not live and result.count("PASS outside control active with native editor open") != 1:
                    raise RuntimeError(model + " did not verify the editor after an outside control gained focus")
                return
        time.sleep(0.5)
    detail = last.strip().splitlines()[-1] if last.strip() else "no probe marker"
    raise RuntimeError(f"{model} AUv3 timeout while {phase} ({detail})")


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
