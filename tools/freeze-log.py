#!/usr/bin/env python3
"""Records freezes of the trackpads, of KDE and of System Settings. Changes nothing.
Run it in Konsole, use the Deck until something freezes and recovers, then press Ctrl+C.
Records only names of programs and of the questions they ask each other, never contents."""
import glob, os, re, select, shutil, struct, subprocess, sys, threading, time

SLOW = 2.0  # seconds without an answer that count as a freeze
LOG = os.path.expanduser("~/freeze-log.txt")
os.environ["QT_QPA_PLATFORM"] = "offscreen"  # for asking versions
out = open(LOG, "w"); lock = threading.Lock(); start = time.time()
def say(*a):
    with lock:
        line = f"{time.strftime('%H:%M:%S')}  " + " ".join(str(x) for x in a)
        print(line, flush=True); out.write(line + "\n"); out.flush()
def cmd(*a, t=70):
    try: return subprocess.run(a, capture_output=True, text=True, timeout=t).stdout.strip()
    except (OSError, subprocess.TimeoutExpired): return ""
def process(name):
    return (cmd("pgrep", "-u", str(os.getuid()), "-x", name).split() or [""])[0]
def owner(dest):  # which program is behind a bus name
    m = re.search(r"^PID=(\d+)", cmd("busctl", "--user", "status", dest, t=3), re.M)
    try: return open(f"/proc/{m[1]}/comm").read().strip() if m else "?"
    except OSError: return "?"
def state(pid):
    try:
        s = dict(l.split(":\t", 1) for l in open(f"/proc/{pid}/status").read().splitlines() if ":\t" in l)
        return f"{s['Name']} ({s['State']}, waits in {open(f'/proc/{pid}/wchan').read() or '-'})"
    except (OSError, KeyError, ValueError): return "gone"

pending = {}  # (asker, number) -> (when, asked, question)
def listen():
    p = subprocess.Popen(["dbus-monitor", "--session", "--profile"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    for l in p.stdout:
        f = l.rstrip("\n").split("\t")
        if f[0] == "mc" and len(f) >= 8: pending[(f[3], f[2])] = (time.time(), f[4], f"{f[6]}.{f[7]}")
        elif f[0] in ("mr", "err") and len(f) >= 6: pending.pop((f[4], f[5]), None)
        if len(pending) > 5000:
            for k in [k for k, v in list(pending.items()) if v[0] < time.time() - 90]: pending.pop(k, None)

froze = []
def report(who, since):
    say(f"FREEZE: {who} has not answered for {SLOW:.0f} s")
    kwin = process("kwin_wayland")
    for n in ("systemsettings", "kwin_wayland", "thumbdeck", "plasma-keyboard", "plasmashell", "kded6"):
        if process(n): say("   ", state(process(n)))
    say("    KWin's own programs:", ", ".join(state(c) for c in cmd("pgrep", "-P", kwin).split()) if kwin else "-")
    for (asker, _), (t, dest, what) in sorted(pending.items(), key=lambda x: x[1][0]):
        if 1 < time.time() - t < 60 and "busctl" not in (a := owner(asker)): say(f"    {a} waits {time.time() - t:.0f} s for {dest} [{owner(dest)}]: {what}")

def watch(who, name, path, iface, prop):
    seen = False
    while True:
        if who == "System Settings" and not process("systemsettings"): seen = False; time.sleep(1); continue
        t = time.time(); timer = threading.Timer(SLOW, report, (who, t)); timer.daemon = True; timer.start()
        answer = cmd("busctl", "--user", "--timeout=60", "get-property", name, path, iface, prop)
        if answer and not seen: seen = True; say(f"    {who} is running and answers.")
        timer.cancel(); t = time.time() - t
        if t > SLOW: froze.append((who, t)); say(f"    {who} is back after {t:.0f} s")
        time.sleep(.5)

def thumbdeck():
    try: return open(os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "thumbdeck.state")).read().strip()
    except OSError: return "not running, or older than 0.5.1"
def holders(pad):  # programs that have the controller open
    found = set()
    for fd in glob.glob("/proc/[0-9]*/fd/*"):
        try:
            if os.readlink(fd) == pad and fd.split("/")[2] != str(os.getpid()): found.add(open(f"/proc/{fd.split('/')[2]}/comm").read().strip())
        except OSError: pass
    return ", ".join(sorted(found)) or "nobody"
def nodes():  # the Deck's controller, and the mouse it pretends to be
    if "FREEZE_TEST" in os.environ: return os.environ["FREEZE_TEST"].split(",")
    pad = mouse = None
    for d in glob.glob("/sys/class/hidraw/hidraw*"):
        try:
            if "000028DE:00001205" not in open(d + "/device/uevent").read(): continue
            desc = open(d + "/device/report_descriptor", "rb").read(4)
        except OSError: continue
        if desc[0] == 6 and desc[2] == 0xff: pad = "/dev/" + os.path.basename(d)
        elif desc == bytes([5, 1, 9, 2]): mouse = "/dev/" + os.path.basename(d)
    return pad, mouse
def trackpad():
    """A thumb moving on the right trackpad must move the mouse."""
    pad, mouse = nodes()
    try: fds = [os.open(n, os.O_RDONLY | os.O_NONBLOCK) for n in (pad, mouse)]
    except (OSError, TypeError) as e: say("Cannot watch the trackpads:", e if pad else "no Steam Deck controls found"); return
    say("Watching the trackpads too."); moved = 0; last = first = since = None; told = False
    while True:
        ready = select.select(fds, [], [], 1)[0]; now = time.time(); report = None
        try:
            if fds[1] in ready:
                os.read(fds[1], 4096); first = since = None
                if told: froze.append(("trackpads", now - told)); say(f"    The trackpads are back after {now - told:.1f} s. Thumbdeck: {thumbdeck()}")
                told = False
            if fds[0] in ready: report = os.read(fds[0], 64)
        except OSError as e: say("The controls disappeared:", e); return
        if not report or len(report) < 60 or report[2] != 9: continue
        buttons, = struct.unpack_from("<Q", report, 8); x, y = struct.unpack_from("<hh", report, 20)
        if not buttons >> 20 & 1: last = None; continue
        if not last: first = since = None
        last = x, y; first = first or last; since = since or now; moved = abs(x - first[0]) + abs(y - first[1])
        if not told and now - since > .7 and moved > 6000:
            state = thumbdeck()
            if state.startswith("open"): first = since = None; continue  # then they move the keyboard's cursors
            told = since
            say(f"FREEZE: the right trackpad is used but the mouse does not move. Thumbdeck: {state}; buttons and touch: {buttons:x}; the controller is open in: {holders(pad)}")

for tool in ("busctl", "dbus-monitor", "pgrep"):
    if not shutil.which(tool): sys.exit(f"needs {tool}")
say("System:", cmd("sh", "-c", ". /etc/os-release; echo $PRETTY_NAME $VERSION_ID"), "| KWin:", cmd("kwin_wayland", "--version", t=5), "| Plasma Keyboard:", cmd("plasma-keyboard", "--version", t=5))
say("Thumbdeck:", cmd(os.path.expanduser("~/.local/share/thumbdeck/current/thumbdeck"), "--version", t=5) or "-", "| picked:", os.path.basename(cmd("kreadconfig6", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod")) or "None")
threading.Thread(target=listen, daemon=True).start(); time.sleep(.5)
threading.Thread(target=watch, args=("KWin", "org.kde.KWin", "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", "available"), daemon=True).start()
threading.Thread(target=watch, args=("System Settings", "org.kde.systemsettings", "/MainApplication", "org.qtproject.Qt.QCoreApplication", "applicationName"), daemon=True).start()
threading.Thread(target=trackpad, daemon=True).start(); time.sleep(.2)
say("Watching. Use the Deck until something freezes and recovers, then press Ctrl+C here.")
try:
    while True: time.sleep(1)
except KeyboardInterrupt: pass
say(f"Watched {time.time() - start:.0f} s, freezes:", ", ".join(f"{w} {t:.0f} s" for w, t in froze) or "none")
print("Saved as", LOG)
