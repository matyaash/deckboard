#!/usr/bin/env python3
"""Finds out where arrow keys come from while you scroll on the Deck's left trackpad.
Changes nothing. Run it in Konsole, scroll as usual in your apps, and close the Konsole
window when done. The file is always up to date. It notes only arrow keys sent by the Deck's own controls
and which of its parts were touched: no other keys, no text, no names of windows."""
import glob, os, select, struct, subprocess, time

LOG = os.path.expanduser("~/scroll-log.txt"); out = open(LOG, "w")
ARROWS = {0x4f: "right", 0x50: "left", 0x51: "down", 0x52: "up"}
def say(*a):
    line = f"{time.strftime('%H:%M:%S')}  " + " ".join(str(x) for x in a)
    print(line, flush=True); out.write(line + "\n"); out.flush()
def cmd(*a):
    try: return subprocess.run(a, capture_output=True, text=True, timeout=5).stdout.strip()
    except (OSError, subprocess.TimeoutExpired): return ""
def nodes():  # the controller, and the mouse and keyboard it pretends to be
    if "SCROLL_TEST" in os.environ: return os.environ["SCROLL_TEST"].split(",")
    found = [None] * 3
    for d in glob.glob("/sys/class/hidraw/hidraw*"):
        try:
            if "000028DE:00001205" not in open(d + "/device/uevent").read(): continue
            desc = open(d + "/device/report_descriptor", "rb").read(4)
        except OSError: continue
        kind = 0 if desc[0] == 6 and desc[2] == 0xff else {bytes([5, 1, 9, 2]): 1, bytes([5, 1, 9, 6]): 2}.get(desc)
        if kind is not None: found[kind] = "/dev/" + os.path.basename(d)
    return found
def holders(pad):  # programs that have the controller open
    found = set()
    for fd in glob.glob("/proc/[0-9]*/fd/*"):
        try:
            if os.readlink(fd) == pad and fd.split("/")[2] != str(os.getpid()): found.add(open(f"/proc/{fd.split('/')[2]}/comm").read().strip())
        except OSError: pass
    return ", ".join(sorted(found)) or "nobody"
def thumbdeck():
    try: return open(os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "thumbdeck.state")).read().strip()
    except OSError: return "not running"
def around(pad):
    state = thumbdeck()
    return f"Thumbdeck: {state}; Steam {'runs' if cmd('pgrep', '-x', 'steam') else 'is off'}; the controller is open in: {holders(pad)}"

names = nodes()
if None in names: raise SystemExit(f"Cannot find all of the Deck's controls: {names}")
fds = [os.open(n, os.O_RDONLY | os.O_NONBLOCK) for n in names]
say("Thumbdeck:", cmd(os.path.expanduser("~/.local/share/thumbdeck/current/thumbdeck"), "--version") or "-", "|", around(names[0]))
say("Watching. Scroll as usual. When something goes wrong, remember the time. To stop, just close this window.")
buttons, lx, ly, sx, sy = 0, 0, 0, 0, 0
held, swipe, arrows, swipes = set(), None, 0, 0
def end():
    global swipe, swipes
    if swipe and swipe["far"] > 6000:
        swipes += 1
        say(f"left trackpad: swipe of {time.time() - swipe['t']:.1f} s, {swipe['wheel']} mouse reports, {swipe['arrows']} arrow keys, "
            f"turned {swipe['turns']} times, left stick up to {swipe['stick'] / 327.67:.0f} %{' and touched' if swipe['rest'] else ''}; "
            f"Steam {'runs' if cmd('pgrep', '-x', 'steam') else 'is off'}, Thumbdeck {thumbdeck().split(' ')[0].replace('not', 'not running')}")
    swipe = None
try:
    while True:
        ready = select.select(fds, [], [])[0]
        for i, fd in enumerate(fds):
            if fd not in ready: continue
            r = os.read(fd, 64)
            if i == 0 and len(r) >= 60 and r[2] == 9:
                buttons, = struct.unpack_from("<Q", r, 8); lx, ly = struct.unpack_from("<hh", r, 16); sx, sy = struct.unpack_from("<hh", r, 48)
                if buttons >> 19 & 1:
                    swipe = swipe or dict(t=time.time(), x=lx, y=ly, far=0, wheel=0, arrows=0, turns=0, stick=0, rest=False, end=ly, way=0)
                    swipe["far"] = max(swipe["far"], abs(lx - swipe["x"]) + abs(ly - swipe["y"]))
                    swipe["stick"] = max(swipe["stick"], abs(sx), abs(sy)); swipe["rest"] |= bool(buttons >> 46 & 1)
                    step = ly - swipe["end"]  # end: how far the thumb got before it turned
                    if step * swipe["way"] >= 0: swipe["end"] = ly; swipe["way"] = swipe["way"] or (step > 0) - (step < 0)
                    elif abs(step) > 3000: swipe["turns"] += 1; swipe["end"] = ly; swipe["way"] = -swipe["way"]
                else: end()
            elif i == 1 and swipe and not buttons >> 20 & 1: swipe["wheel"] += 1
            elif i == 2:
                now = {ARROWS[k] for k in r[1:] if k in ARROWS}
                for k in sorted(now - held):
                    arrows += 1
                    if swipe: swipe["arrows"] += 1
                    dpad = [n for b, n in ((8, "up"), (9, "right"), (10, "left"), (11, "down")) if buttons >> b & 1]
                    say(f"ARROW KEY {k} from the Deck's controls: left trackpad {'touched' if buttons >> 19 & 1 else 'free'}, D-pad {'+'.join(dpad) or 'free'}, left stick {sx / 327.67:.0f}/{sy / 327.67:.0f} %; {around(names[0])}")
                held = now
except KeyboardInterrupt: pass
except OSError as e: say("The controls disappeared:", e)
end(); say(f"Done: {swipes} swipes, {arrows} arrow keys from the Deck's controls. {around(names[0])}")
print("Saved as", LOG)
