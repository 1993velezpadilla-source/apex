"""Exercise the release EXE on a fresh, disposable GitHub-hosted Windows runner.
Run from the checkout with one unpacked build in new/ and Pillow >=11.2.1.
All pointer messages target windows of the launched process. No global input.
"""
import ctypes as C
import ctypes.wintypes as W
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

if (sys.platform != "win32" or os.getenv("GITHUB_ACTIONS") != "true"
        or os.getenv("RUNNER_OS") != "Windows"
        or os.getenv("RUNNER_ENVIRONMENT") != "github-hosted"):
    raise SystemExit("Requires a fresh GitHub-hosted Windows runner")

from PIL import ImageGrab

out = Path("results")
out.mkdir(exist_ok=True)
root = Path("new").resolve(strict=True)
exe, = root.rglob("DAW_Core.exe")
if not exe.resolve().is_relative_to(root):
    raise SystemExit("Unexpected executable path")
pref = Path(os.environ["APPDATA"]) / "APEX" / "APEX Graphics.settings"
if pref.exists():
    raise SystemExit("This test requires an unused runner profile")
events = []


def log(**entry):
    print(entry, flush=True)
    events.append(entry)
    (out / "desktop-lite.json").write_text(json.dumps(events, indent=2), encoding="utf-8")


user = C.WinDLL("user32", use_last_error=True)
EnumProc = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)


def fn(name, ret, *args):
    api = getattr(user, name)
    api.argtypes, api.restype = args, ret
    return api


fn("SetProcessDpiAwarenessContext", W.BOOL, W.HANDLE)(-4)
enum = fn("EnumWindows", W.BOOL, EnumProc, W.LPARAM)
visible = fn("IsWindowVisible", W.BOOL, W.HWND)
owner = fn("GetWindowThreadProcessId", W.DWORD, W.HWND, C.POINTER(W.DWORD))
client = fn("GetClientRect", W.BOOL, W.HWND, C.POINTER(W.RECT))
frame = fn("GetWindowRect", W.BOOL, W.HWND, C.POINTER(W.RECT))
origin = fn("ClientToScreen", W.BOOL, W.HWND, C.POINTER(W.POINT))
dpi = fn("GetDpiForWindow", W.UINT, W.HWND)
title = fn("GetWindowTextW", C.c_int, W.HWND, W.LPWSTR, C.c_int)
post = fn("PostMessageW", W.BOOL, W.HWND, W.UINT, W.WPARAM, W.LPARAM)


def owned(hwnd):
    pid = W.DWORD()
    return (app.poll() is None and hwnd and owner(hwnd, C.byref(pid))
            and pid.value == app.pid and visible(hwnd))


def dimensions(hwnd):
    rect = W.RECT()
    if not owned(hwnd) or not client(hwnd, C.byref(rect)):
        raise RuntimeError("APEX client window is gone")
    return rect.right, rect.bottom, (dpi(hwnd) or 96) / 96.0


def windows():
    found = []

    @EnumProc
    def collect(hwnd, _):
        if owned(hwnd):
            found.append(hwnd)
        return True

    if not enum(collect, 0):
        raise C.WinError(C.get_last_error())
    for hwnd in found:
        if not owned(hwnd):
            continue
        w, h, scale = dimensions(hwnd)
        # APEX main window or temporary picker. Ignore splash and tooltips.
        if w >= 880*scale and h >= 530*scale:
            yield hwnd


def main_window():
    for hwnd in windows():
        name = C.create_unicode_buffer(256)
        title(hwnd, name, len(name))
        if name.value.lower() in ("daw_core", "apex", "untitled - daw_core", "untitled - apex"):
            return hwnd


window_at = fn("WindowFromPoint", W.HWND, W.POINT)
def capture(hwnd):
    w, h, scale = dimensions(hwnd)
    pos, bounds = W.POINT(), W.RECT()
    if not origin(hwnd, C.byref(pos)) or not frame(hwnd, C.byref(bounds)):
        raise RuntimeError("Missing APEX client geometry")
    # HWND-only capture. Never fall back to grabbing the desktop.
    im = ImageGrab.grab(window=int(hwnd)).convert("RGB")
    if im.size != (w, h):
        x, y = pos.x - bounds.left, pos.y - bounds.top
        im = im.crop((x, y, x + w, y + h))
    # Transparent temporary JUCE HWNDs render in the desktop compositor.
    # When PrintWindow returns black, capture just the visible APEX client.
    # All four corners and the centre must belong to our disposable child.
    if im.getbbox() is None and owned(hwnd):
        bounds = (pos.x, pos.y, pos.x+w, pos.y+h)
        if all(owned(window_at(W.POINT(pos.x+x,pos.y+y))) for x,y in
               [(8,8),(w-9,8),(8,h-9),(w-9,h-9),(w//2,h//2)]):
            im = ImageGrab.grab(bbox=bounds, include_layered_windows=True,
                                all_screens=True).convert('RGB')
    if scale != 1:
        im = im.resize((round(w / scale), round(h / scale)))
    return im


def click(hwnd, x, y):
    w, h, scale = dimensions(hwnd)
    px, py = round(x * scale), round(y * scale)
    if not (0 < px < w and 0 < py < h):
        raise RuntimeError("Target outside the APEX client")
    for msg, flags in ((0x200, 0), (0x201, 1), (0x202, 0)):
        if not owned(hwnd) or not post(hwnd, msg, flags, px | (py << 16)):
            raise RuntimeError("Cannot deliver pointer input to APEX")
    time.sleep(.4)


def wait(get, seconds, why):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if app.poll() is not None:
            raise RuntimeError(f"APEX exited unexpectedly ({app.returncode}) during {why}")
        result = get()
        if result:
            return result
        time.sleep(.25)
    raise TimeoutError(why)


def close_to(pix, rgb):
    return max(abs(a-b) for a, b in zip(pix, rgb)) <= 16


def inspect_sheet(kind):
    # ApexSelectionSheet uses a separate HWND on Windows. Each visible row
    # has a 3x20 stripe and a selected-row background with a distinct fill.
    for hwnd in windows():
        if hwnd == main:
            continue
        try:
            im = capture(hwnd)
        except (OSError, RuntimeError):
            continue
        x, y = im.width//2, im.height//2
        if kind == "settings":
            dx, dy, stripe, count = -288, -164, (255, 56, 158), 3
        else:
            dx, dy, stripe, count = -138, -52, (174, 130, 244), 4
        ys = [y + dy + 48*i for i in range(count)]
        # Permit border and noninteger-DPI rounding.
        # In the absence of DWM (noninteractive sessions), the only sheet
        # has the application's exact content bounds. Hit targets come from
        # ApexSelectionSheet::resized, and writing the new value must succeed.
        mw,mh,ms = dimensions(main)
        if im.getbbox() is None and abs(im.width - mw/ms + 12) < 3 and abs(im.height - mh/ms + 12) < 3:
            return hwnd, im, ys, None
        if not all(any(close_to(im.getpixel((x+dx+k, cy)), stripe)
                       for k in range(-4, 5)) for cy in ys):
            continue
        selected = [i for i, cy in enumerate(ys)
                    if close_to(im.getpixel((x+96, cy)), (56,37,66))]
        return hwnd, im, ys, selected


def read_profile():
    try:
        return ET.parse(pref).find("./VALUE[@name='graphicsQuality']").get("val")
    except (OSError, ET.ParseError, AttributeError):
        return None


def exercise(tag, expected, target):
    global app, main
    main = None
    app = subprocess.Popen([str(exe)], cwd=exe.parent)
    try:
        main = wait(main_window, 95, "main window")
        time.sleep(3.5)  # cinematic handoff and StartupPanel entrance
        log(step=tag, pid=app.pid, geometry=dimensions(main))
        capture(main).save(out / f"{tag}-startup.png")
        view = capture(main)
        click(main, view.width//2+228, view.height//2-206)  # StartupPanel Close
        time.sleep(.8)
        capture(main).save(out / f"{tag}-workspace.png")
        click(main, 520, 20)
        time.sleep(1)
        settings = wait(lambda: inspect_sheet("settings"), 12, "desktop Settings rows")
        wnd, im, rows, _ = settings
        im.save(out / f"{tag}-settings.png")
        click(wnd, im.width//2, rows[1])  # Graphics Quality
        wait(lambda: not owned(wnd), 8, "close settings")
        time.sleep(.8)
        wnd, im, rows, selected = wait(lambda: inspect_sheet("quality"), 15, "four graphics profiles")
        im.save(out / f"{tag}-graphics.png")
        log(step=tag, expected=expected, selected=selected, persisted=read_profile(), screenshot_verified=(selected is not None))
        modes = ["Lite", "Low", "Medium", "High"]
        if selected is not None and selected != [modes.index(expected)]:
            raise AssertionError("Unexpected graphics highlight at startup")
        if tag == "reopen" and read_profile() != expected:
            raise AssertionError("Graphics preference did not survive restart")
        click(wnd, im.width//2, rows[modes.index(target)])
        wait(lambda: read_profile() == target and not owned(wnd), 15, "persist " + target)
        capture(main).save(out / f"{tag}-applied-{target}.png")
        log(step=tag, saved=read_profile())
    except Exception:
        for i, hwnd in enumerate(windows()):
            try:
                capture(hwnd).save(out / f"{tag}-failure-{i}.png")
            except (OSError, RuntimeError):
                pass
        raise
    finally:
        if owned(main):
            post(main, 0x10, 0, 0)  # WM_CLOSE, no edits or open projects
        try:
            app.wait(timeout=30)
        except subprocess.TimeoutExpired:
            # This is our own child on a disposable CI image, never another PID.
            app.terminate()
            app.wait(timeout=10)
    if app.returncode:
        raise RuntimeError(f"APEX closed with {app.returncode}")


log(sha256=hashlib.sha256(exe.read_bytes()).hexdigest())
exercise("first", "High", "Lite")
exercise("reopen", "Lite", "High")
log(result="PASS", sequence=["High", "Lite", "restart", "Lite", "High"])
