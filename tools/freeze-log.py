#!/usr/bin/env python3
"""Finds out what System Settings waits for when it freezes. Changes nothing.
Run it in Konsole, use System Settings until it freezes and recovers, then press Ctrl+C.
Records only names of programs and of the questions they ask each other, never contents."""
import os, re, shutil, subprocess, sys, threading, time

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
    for n in ("systemsettings", "kwin_wayland", "deckboard", "plasma-keyboard", "plasmashell", "kded6"):
        if process(n): say("   ", state(process(n)))
    say("    KWin's own programs:", ", ".join(state(c) for c in cmd("pgrep", "-P", kwin).split()) if kwin else "-")
    for (asker, _), (t, dest, what) in sorted(pending.items(), key=lambda x: x[1][0]):
        if 1 < time.time() - t < 60 and "busctl" not in (a := owner(asker)): say(f"    {a} waits {time.time() - t:.0f} s for {dest} [{owner(dest)}]: {what}")

def watch(who, name, path, iface, prop):
    while True:
        if who == "System Settings" and not process("systemsettings"): time.sleep(1); continue
        t = time.time(); timer = threading.Timer(SLOW, report, (who, t)); timer.daemon = True; timer.start()
        cmd("busctl", "--user", "--timeout=60", "get-property", name, path, iface, prop)
        timer.cancel(); t = time.time() - t
        if t > SLOW: froze.append((who, t)); say(f"    {who} is back after {t:.0f} s")
        time.sleep(.5)

for tool in ("busctl", "dbus-monitor", "pgrep"):
    if not shutil.which(tool): sys.exit(f"needs {tool}")
say("System:", cmd("sh", "-c", ". /etc/os-release; echo $PRETTY_NAME $VERSION_ID"), "| KWin:", cmd("kwin_wayland", "--version", t=5), "| Plasma Keyboard:", cmd("plasma-keyboard", "--version", t=5))
say("Deckboard:", cmd(os.path.expanduser("~/.local/share/deckboard/current/deckboard"), "--version", t=5) or "-", "| picked:", os.path.basename(cmd("kreadconfig6", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod")) or "None")
threading.Thread(target=listen, daemon=True).start(); time.sleep(.5)
threading.Thread(target=watch, args=("KWin", "org.kde.KWin", "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", "available"), daemon=True).start()
threading.Thread(target=watch, args=("System Settings", "org.kde.systemsettings", "/MainApplication", "org.qtproject.Qt.QCoreApplication", "applicationName"), daemon=True).start()
say("Watching. Use System Settings until it freezes and recovers, then press Ctrl+C here.")
try:
    while True: time.sleep(1)
except KeyboardInterrupt: pass
say(f"Watched {time.time() - start:.0f} s, freezes:", ", ".join(f"{w} {t:.0f} s" for w, t in froze) or "none")
print("Saved as", LOG)
