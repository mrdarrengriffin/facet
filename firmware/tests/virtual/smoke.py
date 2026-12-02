"""Smoke test of one virtual panel binary (run.sh builds it): boot, draw, every screen, a toast, a tap, no crash.

Each check prints PASS/FAIL with what it measured; the screens it showed are saved as PNGs in --out for a look.
Pictures are compared only with themselves (drawn, changed), never with goldens: the renderer's own goldens cover
how screens look; this covers the firmware around them (ESPHome, the API actions, the deck, the screen stack).
"""
import argparse, asyncio, json, os, subprocess, sys, time

from aioesphomeapi import APIClient

ap = argparse.ArgumentParser()
ap.add_argument("--bin", required=True)
ap.add_argument("--size", type=int, required=True)
ap.add_argument("--api", type=int, required=True)
ap.add_argument("--display", type=int, required=True)
ap.add_argument("--out", required=True)
a = ap.parse_args()
os.makedirs(a.out, exist_ok=True)
DISP = f":{a.display}"
ENV = dict(os.environ, DISPLAY=DISP, SDL_VIDEODRIVER="x11", SDL_RENDER_DRIVER="software", SDL_FRAMEBUFFER_ACCELERATION="0")
fails = 0


def check(ok, what):
    global fails
    print(("PASS " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails += 1
    return ok


def grab(name=None):
    """The screen as raw RGB bytes (ImageMagick import); saved as <name>.png when named."""
    raw = subprocess.run(["import", "-display", DISP, "-window", "root", "-depth", "8", "rgb:-"],
                         capture_output=True, check=True).stdout
    if name:
        subprocess.run(["import", "-display", DISP, "-window", "root", os.path.join(a.out, name + ".png")], check=True)
    return raw


def lit(raw):
    """Share of sampled pixels unlike the most common colour (the background): 0 on a blank screen."""
    n = len(raw) // 3
    px = [raw[3 * i:3 * i + 3] for i in range(0, n, 97)]  # a sample is enough
    if not px:
        return 0.0
    bg = max(set(px), key=px.count)
    return sum(1 for p in px if p != bg) / len(px)


def differ(r1, r2):
    """Share of sampled pixels that changed."""
    n = min(len(r1), len(r2)) // 3
    idx = range(0, n, 53)
    return sum(1 for i in idx if r1[3 * i:3 * i + 3] != r2[3 * i:3 * i + 3]) / max(1, len(idx))


def alive(p):
    return p.poll() is None


async def call(c, svc, name, data, response=True):
    r = c.execute_service(svc[name], data, return_response=True) if response else c.execute_service(svc[name], data)
    r = await r if asyncio.iscoroutine(r) else r
    if not response:
        return None
    return json.loads(r.response_data or b"{}") if r and r.success else None


async def main():
    for f in (f"/tmp/.X{a.display}-lock", f"/tmp/.X11-unix/X{a.display}"):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    xvfb = subprocess.Popen(["Xvfb", DISP, "-screen", "0", f"{a.size}x{a.size}x24", "-nolisten", "tcp"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    log = open(os.path.join(a.out, "panel.log"), "w")
    panel = None
    try:
        for _ in range(50):
            if os.path.exists(f"/tmp/.X11-unix/X{a.display}"):
                break
            time.sleep(0.1)
        t0 = time.time()
        panel = subprocess.Popen([a.bin], env=ENV, stdout=log, stderr=subprocess.STDOUT)
        frame, drawn = b"", 0.0
        while time.time() - t0 < 15 and alive(panel):
            frame = grab()
            drawn = lit(frame)
            if drawn > 0.005:
                break
            time.sleep(0.1)
        check(alive(panel) and drawn > 0.005, f"boot: Home drawn in {(time.time() - t0) * 1000:.0f} ms ({drawn:.0%} lit)")
        grab("home")

        c = APIClient("127.0.0.1", a.api, None)
        for _ in range(50):
            try:
                await c.connect(login=True)
                break
            except Exception:
                await asyncio.sleep(0.2)
        else:
            check(False, f"api: connect to port {a.api}")
            return
        _, svcs = await c.list_entities_services()
        svc = {s.name: s for s in svcs}
        want = {"facet_show", "facet_toast", "facet_act", "facet_hello", "facet_screen", "facet_deck", "facet_timer_start"}
        check(want <= set(svc), f"api: actions {sorted(want - set(svc)) or 'all there'}")

        hello = await call(c, svc, "facet_hello", {}) or {}
        screens = sorted((hello.get("screens") or {}).keys())
        check(len(screens) >= 5, f"hello: {len(screens)} screens, {len(hello.get('components') or [])} components")

        prev = grab()
        for s in screens + ["settings"]:
            r = await call(c, svc, "facet_show", {"screen": s})
            await asyncio.sleep(0.8)
            f = grab(f"screen-{s}")
            check(bool(r and r.get("ok")) and alive(panel) and lit(f) > 0.005 and differ(prev, f) > 0.005,
                  f"show {s}: {json.dumps(r)}, {lit(f):.0%} lit, {differ(prev, f):.0%} changed")
            prev = f

        await call(c, svc, "facet_show", {"screen": "home"})
        await asyncio.sleep(0.8)
        before = grab()
        await call(c, svc, "facet_toast", {"title": "Smoke test", "body": "From the API", "icon": "check",
                                           "kind": "ok", "duration": 5000.0}, response=False)
        await asyncio.sleep(0.8)
        after = grab("toast")
        check(alive(panel) and differ(before, after) > 0.002, f"toast: {differ(before, after):.1%} of the screen changed")

        # a tap: the pointer moves onto the panel first, then press, hold 120 ms, release (SDL misses a bare click)
        x = y = a.size // 2
        subprocess.run(["xdotool", "mousemove", str(x), str(y)], env=ENV, check=True)
        time.sleep(0.1)
        subprocess.run(["xdotool", "mousedown", "1"], env=ENV, check=True)
        time.sleep(0.12)
        subprocess.run(["xdotool", "mouseup", "1"], env=ENV, check=True)
        await asyncio.sleep(1.0)
        grab("tap")
        check(alive(panel), "tap: the panel is still running after a tap on the middle")

        await c.disconnect()
        log.flush()
        text = open(os.path.join(a.out, "panel.log"), errors="replace").read()
        bad = [w for w in ("Segmentation", "Aborted", "AddressSanitizer", "terminate called", "[E][") if w in text]
        check(alive(panel) and not bad, f"log: no crash or error lines ({bad or 'none'})")
    finally:
        for p in (panel, xvfb):
            if p and alive(p):
                p.terminate()
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
        log.close()


asyncio.run(main())
print(f"virtual {a.size}: {'all passed' if fails == 0 else f'{fails} failed'} (pictures {a.out})")
sys.exit(1 if fails else 0)
