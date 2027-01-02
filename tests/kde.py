"""Thumbdeck as KDE's virtual keyboard, tested against a real KWin (Plasma 6).
Run as: dbus-run-session -- python3 tests/kde.py FOLDER_WITH_SETUP_SH [OLDER_FOLDER] [--languages | --steam | --overview | --lock]
  --switch=deck,plasma,maliit,none  change the keyboard at random for a minute and look for freezes
  --switch=plasma --quit            ask one keyboard to end while KWin is frozen (PLASMA_KEYBOARD: which build)
Needs kwin_wayland 6, systemsettings, qml6, kwriteconfig6, busctl, python3-jeepney, python3-pil, sway and grim."""
import glob, re, threading, os, signal, struct, subprocess, sys, tempfile, time
from jeepney import DBusAddress, new_method_call
from jeepney.io.blocking import open_dbus_connection
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANGUAGES = "--languages" in sys.argv
SWITCH = next((a[9:].split(",") for a in sys.argv if a.startswith("--switch=")), None) # e.g. deck,plasma
args = [a for a in sys.argv[1:] if not a.startswith("--")]
DIST = args[0]
os.makedirs(os.path.join(ROOT, "build/shots"), exist_ok=True)
SHOTS = tempfile.mkdtemp(prefix="kde-", dir=os.path.join(ROOT, "build/shots")) # own folder: runs may overlap
T = tempfile.mkdtemp(prefix="thumbdeck-kde-"); os.chmod(T, 0o700)
P = lambda n: os.path.join(T, n)
env = dict(os.environ, HOME=T, XDG_RUNTIME_DIR=T, XDG_CONFIG_HOME=P(".config"), XDG_CACHE_HOME=P(".cache"),
           XDG_CURRENT_DESKTOP="KDE", XDG_SESSION_TYPE="wayland", KDE_FULL_SESSION="true", KDE_SESSION_VERSION="6",
           XDG_MENU_PREFIX="plasma-", LIBGL_ALWAYS_SOFTWARE="1", KWIN_WAYLAND_NO_PERMISSION_CHECKS="1",
           LANG="C.UTF-8", LC_ALL="C.UTF-8", QT_QUICK_BACKEND="software",
           THUMBDECK_TEST_HID=P("hid"), THUMBDECK_TEST_KEYS=P("keys"), THUMBDECK_TEST_REPORTS=P("reports"),
           THUMBDECK_TEST_STEAM=P("steam"), THUMBDECK_TEST_WINDOW=P("window"), KWIN_IM_WAYLAND_DEBUG="1")
for v in ("WAYLAND_DISPLAY", "DISPLAY", "QT_QPA_PLATFORM"): env.pop(v, None)
if "--overview" in sys.argv: env["THUMBDECK_TEST_EFFECTS"] = "org.test.Effects"
env.update({k.replace("THUMBDECK", "DECKBOARD"): v for k, v in env.items() if k.startswith("THUMBDECK")}) # for versions up to 0.16.1
fails = 0
def check(name, got, want=True):
    global fails
    fails += got != want
    print(("ok   " if got == want else "FAIL ") + name + ("" if got == want else f"  (got {got!r}, want {want!r})"), flush=True)
def until(f, t=5):
    end = time.time() + t
    while time.time() < end:
        if f(): return True
        time.sleep(.05)
    return False

os.mkfifo(P("hid")); hid = os.open(P("hid"), os.O_RDWR)
open(P("keys"), "w").close(); open(P("reports"), "w").close()
bus = open_dbus_connection()
KW = DBusAddress("/VirtualKeyboard", "org.kde.KWin", "org.freedesktop.DBus.Properties")
def prop(n):
    return bus.send_and_get_reply(new_method_call(KW, "Get", "ss", ("org.kde.kwin.VirtualKeyboard", n)), timeout=70).body[0][1]
def shot(name):
    f = os.path.join(SHOTS, name + ".png")
    subprocess.run(["grim", f], env=dict(env, WAYLAND_DISPLAY=outer), check=True)
    return Image.open(f).convert("RGB")
def drawn():  # the keyboard's own border colour along its bottom edge
    im = shot("kde-now"); return im.getpixel((300, im.height - 1)) == (0x23, 0x26, 0x2e)
def pid(name="thumbdeck"):
    try: p = int(open(P(name + ".pid")).read()); return p if open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[0] != "Z" else 0
    except (OSError, ValueError): return 0
def parent(p): return int(open(f"/proc/{p}/stat").read().rsplit(")", 1)[1].split()[1])
BITS = dict(B=5, X=6, A=7, STEAM=13, MENU=14, LTOUCH=19, LCLICK=17)
held = set()
def pad(down=(), up=(), lx=0):
    held.update(down); held.difference_update(up)
    os.write(hid, (bytes([1, 0, 9, 60]) + struct.pack("<IQh", 0, sum(1 << BITS[b] for b in held), int(lx * 32767))).ljust(64, b"\0")); time.sleep(.1)
def tap(b): pad([b]); pad((), [b])
def chord(): pad(["STEAM"]); pad(["X"]); pad((), ["X"]); pad((), ["STEAM"]); time.sleep(.3)
pos = 0
def drain(): # a real controller does not store what nobody reads
    import select
    time.sleep(.3)
    while select.select([hid], [], [], 0)[0]: os.read(hid, 65536)
def unheard_chord(): # a real controller does not store what nobody reads
    chord(); os.read(hid, 65536)
def keys():
    global pos
    raw = open(P("keys"), "rb").read()[pos:]; pos += len(raw)
    return [c for i in range(0, len(raw), 24) for _, _, t, c, v in [struct.unpack("<qqHHi", raw[i:i + 24])] if t == 1 and v]
def grabbed(): return open(P("reports")).read().split()[-1:] != ["8e00"] and os.path.getsize(P("reports")) > 0

def layouts(*names):
    os.makedirs(P(".config"), exist_ok=True)
    open(P(".config/kxkbrc"), "w").write(f"[Layout]\nUse=true\nLayoutList={','.join(names)}\nVariantList={',' * (len(names) - 1)}\n")
if LANGUAGES: layouts("us", "cz", "gr", "ua")

# As Valve sets up the window of Steam's keyboard, plus a place that leaves the text field free
os.makedirs(P(".config"), exist_ok=True)
if "--steam" in sys.argv:
    os.makedirs(P(".config/thumbdeck")); open(P(".config/thumbdeck/config"), "w").write("with_steam = 1\n")
open(P(".config/kwinrulesrc"), "w").write("""[General]
count=1
rules=1
[1]
Description=Steam keyboard
above=true
aboverule=2
acceptfocus=false
acceptfocusrule=2
position=0,440
positionrule=2
noborder=true
noborderrule=2
wmclass=steamwebhelper
wmclasscomplete=true
wmclassmatch=2
""")
# KWin runs as a window of a headless sway, whose screen we can photograph.
open(P("sway.conf"), "w").write("output HEADLESS-1 mode 1280x800\ndefault_border none\n")
sway = subprocess.Popen(["sway", "-c", P("sway.conf")], env=dict(env, WLR_BACKENDS="headless", WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1"),
                        stdout=subprocess.DEVNULL, stderr=open(P("sway.log"), "w"))
socks = lambda: [f for f in os.listdir(T) if f.startswith("wayland-") and not f.endswith(".lock")]
assert until(socks, 10), open(P("sway.log")).read()
outer = socks()[0]
kwin = subprocess.Popen([os.environ.get("KWIN", "kwin_wayland"), "--wayland-display", P(outer), "--width", "1280", "--height", "800",
                         "--socket", "wl-k", "--xwayland"], env=env, stdout=subprocess.DEVNULL, stderr=open(P("kwin.log"), "w"))
assert until(lambda: os.path.exists(P("wl-k")), 15), open(P("kwin.log")).read()
env.update(WAYLAND_DISPLAY="wl-k", XDG_CURRENT_DESKTOP="KDE", QT_QPA_PLATFORM="wayland")
try:
    def select(path):
        subprocess.run(["kwriteconfig6", "--notify", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod", path], env=env, check=True)
        # kwriteconfig6 sometimes ends before its message is out, see pick() in setup.sh
        subprocess.run(["busctl", "--user", "emit", "/kwinrc", "org.kde.kconfig.notify", "ConfigChanged", "a{saay}", "1", "Wayland", "1", "11", *map(str, b"InputMethod")])
    listing = P(".local/share/applications/thumbdeck-virtual-keyboard.desktop")
    if len(args) > 1: # upgrade from an older version; up to 0.16.1 it was called Deckboard
        name = "deckboard" if os.path.exists(args[1] + "/deckboard") else "thumbdeck"; before = lambda: pid(name)
        subprocess.run([args[1] + "/setup.sh"], env=env, capture_output=True, stdin=subprocess.DEVNULL); subprocess.run(["kbuildsycoca6"], env=env, capture_output=True); old = until(before, 2) and before()
        if not old: # it only runs when picked
            select(listing.replace("thumbdeck-virtual", name + "-virtual")); check("older version runs once picked", until(before)); time.sleep(.5); old = before()
            r = subprocess.run([DIST + "/setup.sh"], env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
            check("upgrading while picked goes straight to the new one", until(lambda: pid() not in (0, old) and parent(pid()) == kwin.pid
                  and os.path.realpath(f"/proc/{pid()}/exe").endswith(open(DIST + "/VERSION").read().strip() + "/thumbdeck")))
            icon = P(".local/share/thumbdeck/current/thumbdeck.svg").encode("utf-16-be")
            check("KDE's list of apps has the new icon", any(icon in open(f, "rb").read() for f in glob.glob(P(".cache/ksycoca6*"))))
            check("nothing of the older one still runs", os.path.exists(f"/proc/{old}") and open(f"/proc/{old}/stat").read().rsplit(")", 1)[1].split()[0] != "Z", False)
            check("and the one picked is ours", open(P(".config/kwinrc")).read().count("/thumbdeck-virtual-keyboard.desktop"), 1)
            select(""); check("and lets go of it", until(lambda: not pid()))
    print(subprocess.run([DIST + "/setup.sh"], env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout)
    auto = P(".config/autostart/thumbdeck.desktop")
    time.sleep(1)
    if pid(): print("still there:", open(f"/proc/{pid()}/stat").read()[:60], open(f"/proc/{pid()}/cmdline").read(), os.path.realpath(f"/proc/{pid()}/exe"))
    check("not picked yet: it is off, the older one too", (pid(), os.path.exists(auto)), (0, False))
    unheard_chord(); check("and STEAM+X opens nothing", drawn(), False)
    fi = subprocess.Popen([os.path.join(ROOT, "build/test-fakeinput")], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    def ev(*lines):
        for l in lines: fi.stdin.write(l + "\n"); fi.stdin.flush(); assert fi.stdout.readline() == "ok\n"; time.sleep(.05)

    kcm = subprocess.Popen(["systemsettings", "kcm_virtualkeyboard"], env=env, stderr=open(P("kcm.log"), "w"))
    time.sleep(6); shot("kde-settings"); kcm.terminate(); kcm.wait()

    first = pid()
    select(listing)
    check("selecting it hands over to KWin", until(lambda: pid() not in (0, first) and parent(pid()) == kwin.pid))
    time.sleep(.5)
    open(P("a.qml"), "w").write("""import QtQuick; import QtQuick.Window
Window { visible: true; visibility: Window.Maximized; color: "#3a6ea5"; onHeightChanged: console.warn("HEIGHT " + height)
 component F: Rectangle { property alias t: i; width: 600; height: 60; x: 100; color: "white"
  TextInput { id: i; anchors.fill: parent; font.pixelSize: 30; activeFocusOnTab: true
   onTextChanged: console.warn("TEXT " + parent.y + " " + text) } }
 MouseArea { anchors.fill: parent; onClicked: console.warn("CLICK") }
 F { y: 100 } F { y: 700 } }""")
    def start():
        a = subprocess.Popen(["qml6", P("a.qml")], env=env, stderr=open(P("app.log"), "w")); time.sleep(2.5); return a
    app = start()
    def touch(x, y): ev(f"td {x} {y}", "tu"); time.sleep(.6)
    frozen = [0] # 1 while a test holds KWin still on purpose
    def watchdog(): # shows what everybody is doing when KWin stops answering
        b = open_dbus_connection(); told = 0
        while kwin.poll() is None:
            t = time.time(); done = []
            def look():
                time.sleep(3)
                if done or frozen[0] or told: return
                kids = [str(kwin.pid)] + subprocess.run(["ps", "--ppid", str(kwin.pid), "-o", "pid="], capture_output=True, text=True).stdout.split()
                for k in kids: print("FROZEN", subprocess.run(["ps", "-p", k, "-o", "pid=,stat=,wchan:28=,args="], capture_output=True, text=True).stdout.strip()[:120], "\n" + subprocess.run(["gdb", "-p", k, "-batch", "-ex", "thread apply all bt 40"], capture_output=True, text=True).stdout[-14000:], flush=True)
            threading.Thread(target=look, daemon=True).start()
            try: b.send_and_get_reply(new_method_call(KW, "Get", "ss", ("org.kde.kwin.VirtualKeyboard", "available")), timeout=100)
            except Exception as e: print("watchdog", e); return
            done.append(1); t = time.time() - t
            if t > 3 and not frozen[0]: told = 1; print(f"KWIN DID NOT ANSWER for {t:.1f} s", flush=True)
            time.sleep(.3)
    if SWITCH: threading.Thread(target=watchdog, daemon=True).start()
    def opengl(name, cmd): # KWin itself draws in software here, the keyboards should not
        open(P(name + ".desktop"), "w").write(f"[Desktop Entry]\nType=Application\nName={name}\nExec=/usr/bin/env -u QT_QUICK_BACKEND {cmd}\nX-KDE-Wayland-VirtualKeyboard=true\n")
        return P(name + ".desktop")
    plasma, maliit = opengl("plasma", os.environ.get("PLASMA_KEYBOARD", "plasma-keyboard")), opengl("maliit", "maliit-keyboard")
    if "--quit" in sys.argv: # must end while KWin does not answer: KWin waits for it, frozen, up to 30 s
        import random
        which = SWITCH[0]; path = dict(deck=listing, plasma=plasma, maliit=maliit)[which]
        def kid():
            for l in subprocess.run(["ps", "--ppid", str(kwin.pid), "-o", "pid=,stat="], capture_output=True, text=True).stdout.splitlines():
                if "Z" not in l: return int(l.split()[0])
        touch(1000, 400); end = time.time() + 60; n = shown = 0; stuck = []
        while time.time() < end:
            select(""); until(lambda: not kid()); select(path); k = None; t0 = time.time()
            while not k and time.time() < t0 + 3: k = kid(); time.sleep(.002)
            if not k: continue
            at = random.choice((random.uniform(0, 1.2), 1.5, 1.5, 1.5)); time.sleep(at); vis = False
            if at == 1.5: ev(f"td 300 {random.choice((130, 330))}", "tu"); time.sleep(random.uniform(0, 1)); vis = prop("visible")
            frozen[0] = 1; os.kill(kwin.pid, signal.SIGSTOP); shown += bool(vis)
            time.sleep(random.choice((0, .03, .15, .4))) # KWin is busy with the new settings before it says so
            try: os.kill(k, signal.SIGTERM)
            except OSError: pass
            state = lambda: open(f"/proc/{k}/stat").read().rsplit(")", 1)[1].split()[0]
            def gone():
                try: return state() == "Z"
                except OSError: return True
            ok = until(gone, 4); n += 1
            if not ok:
                stuck.append((round(at, 2), "visible" if vis else "hidden"))
                if len(stuck) < 4: print("STUCK", stuck[-1], subprocess.run(["gdb", "-p", str(k), "-batch", "-ex", "thread apply all bt 30"], capture_output=True, text=True).stdout[-9000:])
                os.kill(k, signal.SIGKILL)
            os.kill(kwin.pid, signal.SIGCONT); frozen[0] = 0
        print(which, "tries", n, "visible", shown, "stuck", len(stuck), stuck); check("always ends at once", len(stuck), 0); sys.exit(bool(fails))
    if SWITCH: # change the keyboard again and again; KWin freezes while it waits for one to end
        import random
        files = dict(deck=listing, plasma=plasma, maliit=maliit, none="")
        touch(1000, 400); end = time.time() + 55; n = shown = 0; stalls = []; cur = ""
        while time.time() < end:
            new = random.choice([x for x in SWITCH if x != cur]); old, cur = cur, new; done = []
            def watch():
                time.sleep(1.5)
                if done: return
                for l in subprocess.run(["ps", "--ppid", str(kwin.pid), "-o", "pid=,stat=,wchan:28=,args="], capture_output=True, text=True).stdout.splitlines():
                    print("WAITING FOR", l)
                    if len(stalls) < 2: print(subprocess.run(["gdb", "-p", l.split()[0], "-batch", "-ex", "thread apply all bt 22"], capture_output=True, text=True).stdout[-7000:])
            threading.Thread(target=watch, daemon=True).start()
            select(files[new]); t = time.time(); prop("available"); t = time.time() - t; done.append(1); n += 1
            if t > 1.5: stalls.append((old, new, round(t, 1))); print("STALL", stalls[-1], flush=True)
            time.sleep(random.choice((0, .05, .1, .2, .4, .8, 1.2)) * random.uniform(.7, 1.3))
            if random.random() < .6:
                ev(f"td 300 {random.choice((130, 330))}", "tu"); time.sleep(random.choice((0, .05, .15, .4, .8))); shown += prop("visible")
        print(SWITCH, "switches", n, "keyboard visible", shown, "stalls", stalls)
        check("switching keyboards does not freeze KDE", stalls, []); sys.exit(bool(fails))
    if LANGUAGES:
        KB = DBusAddress("/Layouts", "org.kde.keyboard", "org.kde.KeyboardLayouts")
        active = lambda: bus.send_and_get_reply(new_method_call(KB, "getLayout")).body[0]
        typed = lambda: open(P("app.log")).read().split("TEXT")[-1].split(maxsplit=1)[1:]
        text = lambda: "".join(typed()).strip()
        row = lambda n: 800 - 239 + 26 + 47 * n
        def hold(x, y, name, to=None):
            ev(f"td {x} {y}"); time.sleep(.7); shot(name)
            if to: ev(f"tm {to} {y}"); time.sleep(.1)
            ev("tu"); time.sleep(.3)
        touch(1000, 400) # the simulated touchscreen is only plugged in by its first tap
        touch(300, 130); check("opens", drawn()); space = lambda im: im.crop((230, 755, 750, 795)).tobytes()
        us = shot("lang-us"); touch(160, row(4)); cz = shot("lang-cz")
        check("globe key switches KDE's layout", active(), 1); check("and the name on the space bar", space(us) != space(cz))
        ev("k 3"); time.sleep(.2); check("Czech key types", text(), "ě")
        hold(640 + 45, row(3), "lang-accents", to=640 + 45 + 40 - 48 * 4); print("     field:", text())
        check("an accent this layout lacks reaches the field", text()[1:] in list("ñńňņǹṅ"))
        check("without key presses", keys(), [])
        for i, n in ((2, "gr"), (3, "ua")):
            bus.send_and_get_reply(new_method_call(KB, "setLayout", "u", (i,))); time.sleep(.5)
            check(f"layout changed elsewhere: {n} labels appear", us.tobytes() != shot("lang-" + n).tobytes())
        ev("k 33"); time.sleep(.2); check("Ukrainian key types", text()[-1:], "а")
        touch(160, row(4)); check("globe goes round to the first", active(), 0)
        check("and shows it again", space(shot("lang-now")) == space(us))
        layouts("de", "ara", "fr", "il")
        from jeepney import new_signal
        def layouts_changed(): # as System Settings of Plasma 6.7 tells KWin
            bus.send(new_signal(DBusAddress("/kxkbrc", interface="org.kde.kconfig.notify"), "ConfigChanged", "a{saay}", ({"Layout": [b"LayoutList", b"VariantList"]},))); time.sleep(1)
        layouts_changed()
        de = shot("lang-de"); check("new layouts picked in System Settings appear at once", space(de) != space(us))
        for n in ("ara", "fr", "il"): touch(160, row(4)); shot("lang-" + n)
        check("all four reachable", active(), 3); check("still running", bool(pid()))
        layouts("us", "cz", "de", "gr", "ua", "ara")
        layouts_changed()
        n = []
        for i in range(7): n.append(active()); touch(160, row(4))
        check("six layouts: KDE itself only uses the first four", n, [0, 1, 2, 3, 0, 1, 2])
        print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
    if "--lock" in sys.argv: # KDE's real lock screen
        saver = lambda do: subprocess.run(["busctl", "--user", "call", "org.freedesktop.ScreenSaver", "/ScreenSaver", "org.freedesktop.ScreenSaver", do], env=env, capture_output=True, text=True).stdout
        if drawn(): chord()
        chord(); check("open before locking", (drawn(), until(grabbed)), (True, True))
        saver("Lock"); check("KDE locks the screen", until(lambda: "true" in saver("GetActive"), 10)); time.sleep(3); keys()
        check("the open keyboard has let go of the controls", grabbed(), False); tap("A"); tap("A"); check("and types nothing", keys(), [])
        chord(); time.sleep(.4); seen = drawn(); tap("A"); tap("A"); check("STEAM+X: never open without being seen", (seen or not grabbed(), seen or keys() == []), (True, True)); shot("kde-lock-chord")
        ev("m 600 300", "m 640 420"); time.sleep(1.5); shot("kde-lock-awake") # brings the password field
        for y in range(380, 620, 20):
            touch(640, y); time.sleep(.3)
            if drawn(): break
        shot("kde-lock-tapped"); check("tapping the password field opens it, to be seen", (drawn(), until(grabbed)), (True, True))
        keys(); tap("A"); tap("A"); check("and it types", keys(), [34])
        # the password is not known here, so only the message of unlocking
        if drawn(): chord()
        subprocess.run(["busctl", "--user", "emit", "/ScreenSaver", "org.freedesktop.ScreenSaver", "ActiveChanged", "b", "false"], env=env); time.sleep(.4)
        chord(); check("told that it is unlocked, STEAM+X works again", until(grabbed))
        print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
    if "--steam" in sys.argv:
        height = lambda: int(open(P("app.log")).read().split("HEIGHT")[-1].split()[0])
        touch(1000, 400); touch(300, 130); low = height()
        open(P("steam"), "w").close(); time.sleep(.6); check("Steam starts: it closes and lets go of the controls", (drawn(), grabbed()), (False, False))
        chord(); check("side by side: STEAM+X is Steam's", drawn(), False); drain()
        touch(300, 130); check("Steam running: a tap opens it, windows make room", (drawn(), grabbed(), height()), (True, False, low))
        clicks = lambda: open(P("app.log")).read().count("CLICK")
        sent = lambda: open(P("reports")).read().split(); n = len(sent()); ev("m 1000 250"); c = clicks(); time.sleep(.4)
        pad(["LTOUCH"], lx=-.5); ev("m 1000 300", "c"); pad(["LCLICK"]); pad((), ["LCLICK"]); time.sleep(.3)
        check("a trackpad types next to Steam", len(keys()), 1); check("Steam's own click does not get through", clicks() - c, 0)
        check("only vibration is sent", {r[:2] for r in sent()[n:]}, {"8f"})
        # an action on the top left corner, as KDE has by default
        open(P("corner.js"), "w").write('registerScreenEdge(KWin.ElectricTopLeft, () => callDBus("org.test", "/", "org.test", "CORNER"));\n'
            'workspace.cursorPosChanged.connect(() => callDBus("org.test", "/", "org.test", "AT", workspace.cursorPos.x + " " + workspace.cursorPos.y));')
        mon = subprocess.Popen(["dbus-monitor", "--session", "interface='org.test'"], env=env, stdout=open(P("corner.log"), "w")); time.sleep(.3)
        SC = DBusAddress("/Scripting", "org.kde.KWin", "org.kde.kwin.Scripting")
        bus.send_and_get_reply(new_method_call(SC, "loadScript", "ss", (P("corner.js"), "corner"))); bus.send_and_get_reply(new_method_call(SC, "start"))
        corners = lambda: open(P("corner.log")).read().count("member=CORNER")
        at = lambda: tuple(round(float(v)) for v in open(P("corner.log")).read().split('string "')[-1].split('"')[0].split())
        def to_corner():
            for i in range(9, -1, -1): ev(f"m {i * 100} {i * 30}"); time.sleep(.03)
            for i in range(8): ev(f"m {i % 2} 0"); time.sleep(.05)
            time.sleep(.3)
        time.sleep(.6); ev("m 1000 300")
        pad((), ["LTOUCH"]); time.sleep(.8); ev("m 1000 280"); pad(["LTOUCH"]); ev("m 1000 285"); to_corner()
        check("typing never sets off a screen corner", corners(), 0)
        check("and leaves the pointer where it was", at(), (1000, 285))
        pad((), ["LTOUCH"]); time.sleep(.9); to_corner(); check("without a thumb the corner works", corners() > 0); mon.kill()
        ev("m 1000 280"); time.sleep(.3); c = clicks(); pad(["LTOUCH"], lx=-.5)
        pad((), ["LTOUCH"]); time.sleep(.6); ev("m 1000 310", "c"); time.sleep(.3); check("without a thumb a click does", clicks() - c, 1); check("and it stays open", drawn())
        chord(); check("closed again", drawn(), False); drain()
        # Steam's keyboard: typing on it by touch makes KDE ask for ours after every letter
        def x11(): # Steam's keyboard is an X11 window. KWin starts X11 when the first one comes.
            n = next(f for f in glob.glob("/tmp/.X*-lock") if open(f).read().strip() == str(kwin.pid))
            return dict(env, DISPLAY=":" + re.search(r"X(\d+)-", n)[1], XAUTHORITY=(glob.glob(P("xauth_*")) or [""])[0])
        steam_opens = lambda: subprocess.Popen(["xmessage", "-name", "steamwebhelper", "-title", title, "-geometry", "1280x330+0+440", "-bg", "#112233", "keys"], env=x11(), stderr=subprocess.DEVNULL)
        for title, how in (("Steam Input On-screen Keyboard", "by its title"), ("Klavesnice Steam", "by its shape, whatever the language")):
            skb = steam_opens()
            if not until(lambda: "shows its keyboard" in open(P("thumbdeck.state")).read()): # what KWin makes of it
                subprocess.run("busctl --user call org.kde.KWin /KWin org.kde.KWin supportInformation | sed 's/\\\\n/\\n/g' | grep -i -A3 steam", shell=True, env=env)
            time.sleep(.5); touch(300, 130); check(f"Steam's keyboard is seen {how}: ours stays away", drawn(), False)
            for i in range(3): touch(640, 600); ev("k 34"); time.sleep(.2)
            check("typing on it does not open ours", drawn(), False); shot("kde-steam-keyboard")
            skb.terminate(); skb.wait(); time.sleep(.6); check("closing it does not open ours", drawn(), False)
            touch(300, 130); check("the next tap does", drawn())
            skb = steam_opens(); check("Steam's opens: ours goes", until(lambda: open(P("thumbdeck.state")).read().startswith("hidden")))
            skb.terminate(); skb.wait(); time.sleep(.5)
        # Thumbdeck only: a stand-in for Steam's own tool writes down what it is told
        tool = P(".steam/root/ubuntu12_32/steam-runtime/amd64/usr/bin/steam-runtime-steam-remote"); os.makedirs(os.path.dirname(tool))
        open(tool, "w").write(f'#!/bin/sh\nprintf "%s " "${{1##*/}}" >>"{P("told")}"\n[ "$1" != steam://close/keyboard ] || [ -e "{P("stuck")}" ] || {{ sleep .2; kill $(cat "{P("skb")}"); }}\n'); os.chmod(tool, 0o755)
        told = lambda: open(P("told")).read().split() if os.path.exists(P("told")) else []
        conf = P(".config/thumbdeck/config"); before = open(conf).read()
        open(conf, "w").write(re.sub(r"(?m)^with_steam.*$", "", before) + "\nwith_steam = 3\n"); os.kill(pid(), signal.SIGHUP); time.sleep(.8)
        if drawn(): tap("B"); time.sleep(.6)
        def comes():
            s = steam_opens(); open(P("skb"), "w").write(str(s.pid)); return s
        title = "Steam Input On-screen Keyboard"; subprocess.run(["pkill", "-KILL", "-P", str(pid())]); n = len(told()) # as after the login: nobody has told Steam anything yet
        pad(["STEAM"]); pad(["X"]); pad((), ["X"]); skb = comes(); time.sleep(1.2); check("the very first STEAM+X: no new layout while STEAM is held", (drawn(), skb.poll() is not None, told()[n:]), (True, True, ["keyboard"]))
        pad((), ["STEAM"]); time.sleep(.4); tap("B"); time.sleep(.6); check("only then", told()[n:], ["keyboard", "769", "413080", "0"])
        n = len(told()); keys(); chord(); time.sleep(.5); check("Thumbdeck only: STEAM+X opens ours and Steam is told", (drawn(), told()[n:]), (True, ["769"]))
        tap("A"); tap("A"); check("the buttons type", keys(), [34]); shot("kde-steam-all")
        tap("B"); time.sleep(.6); check("B closes it and Steam gets its own back", (drawn(), told()[n:]), (False, ["769", "413080", "0"]))
        seen = lambda: shot("kde-now").getpixel((640, 455)) == (0x11, 0x22, 0x33)
        title = "Steam Input On-screen Keyboard"; n = len(told()); skb = comes(); check("X alone, Steam's keyboard comes: ours opens instead", until(drawn)); flashed = seen()
        check("Steam's is closed, and then told", (until(lambda: skb.poll() is not None), until(lambda: told()[n:] == ["keyboard", "769"])), (True, True)); print("     Steam's could be seen meanwhile:", flashed)
        time.sleep(.4); tap("A"); tap("A"); check("and ours types", keys(), [34]); tap("B"); time.sleep(.6)
        n = len(told()); pad(["STEAM"]); pad(["X"]); pad((), ["X"]); skb = comes(); time.sleep(.8); check("STEAM+X: ours stays, Steam's goes, the layout waits for STEAM", (drawn(), skb.poll() is not None, told()[n:]), (True, True, ["keyboard"]))
        pad((), ["STEAM"]); time.sleep(.4); check("and then it changes", told()[n:], ["keyboard", "769"])
        pad(["STEAM"]); pad(["X"]); pad((), ["X"]); skb = comes(); time.sleep(.8); pad((), ["STEAM"]); time.sleep(.6); check("closed with STEAM+X: neither stays", (drawn(), skb.poll() is not None), (False, True)); time.sleep(1)
        open(P("stuck"), "w").close(); skb = comes(); until(drawn); time.sleep(.3); a = seen(); time.sleep(1.8); check("Steam's does not close: not seen at first, then it stays and ours goes", (a, seen(), drawn()), (False, True, False)); shot("kde-steam-stuck")
        skb.terminate(); skb.wait(); os.unlink(P("stuck")); time.sleep(.6); check("Steam has its own layout", told()[-2:], ["413080", "0"])
        open(conf, "w").write(before); os.kill(pid(), signal.SIGHUP); time.sleep(.8)
        os.unlink(P("steam")); time.sleep(.5); touch(300, 130); check("Steam closed: it works again", (drawn(), until(grabbed)), (True, True))
        print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
    if "--overview" in sys.argv:
        # KDE's Overview needs a graphics card, so this only says that it is open; the focus moves for real
        from jeepney import MessageType, new_method_return
        effects, e = [], open_dbus_connection(); e.send_and_get_reply(new_method_call(DBusAddress("/org/freedesktop/DBus", "org.freedesktop.DBus", "org.freedesktop.DBus"), "RequestName", "su", ("org.test.Effects", 4)))
        def serve():
            while True:
                m = e.receive()
                if m.header.message_type == MessageType.method_call: e.send(new_method_return(m, "v", (("as", list(effects)),)))
        threading.Thread(target=serve, daemon=True).start()
        subprocess.run(["busctl", "--user", "set-property", "org.kde.KWin", "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", "mode", "i", "2"], env=env, check=True) # a mouse click opens it too
        open(P("b.qml"), "w").write('import QtQuick; import QtQuick.Window\nWindow { visible: true; width: 500; height: 200; TextInput { focus: true; anchors.fill: parent } }')
        def click(): ev("m 700 400", "m 300 130", "c"); time.sleep(.8); return drawn()
        def trip(open_, closed=True): # the focus goes elsewhere and comes back
            if open_: effects.append("overview")
            b = subprocess.Popen(["qml6", P("b.qml")], env=env, stderr=subprocess.DEVNULL); time.sleep(2.2); there = drawn()
            if there and closed: tap("B"); time.sleep(.3)
            time.sleep(.3); effects.clear(); b.terminate(); b.wait(); time.sleep(1.2); return there, drawn(), prop("visible")
        check("a click opens it, with this setting", click()); tap("B"); time.sleep(.3)
        check("another window: KDE opens it there and back again", trip(False), (True, True, True)); tap("B"); time.sleep(.3)
        check("the Overview: it stays closed, there and back", trip(True), (False, False, False))
        check("a click in the field still opens it", click())
        check("open before the Overview: it closes", trip(True), (False, False, False)); time.sleep(.5)
        check("and a click opens it again", click()); tap("B"); time.sleep(.3); effects.append("overview"); time.sleep(.3); effects.clear()
        chord(); check("STEAM+X opens it as always", drawn()); chord()
        print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
    check("nothing shown yet", (drawn(), prop("visible")), (False, False))
    ev("m 300 130", "c"); time.sleep(.6)
    check("a mouse click in a field does not open it", (drawn(), grabbed()), (False, False))
    touch(1000, 400); touch(300, 130); shot("kde-tapped")
    check("tapping a field opens it", (drawn(), prop("visible")), (True, True))
    check("and it takes the trackpads", grabbed())
    check("the window makes room for it", int(open(P("app.log")).read().split("HEIGHT")[-1].split()[0]) <= 800 - 239)
    tap("A"); check("A first shows the highlight", keys(), []); tap("A"); check("buttons type", keys(), [34])
    touch(130, 800 - 239 + 73); check("a finger on a key types", keys(), [16])
    check("and leaves the field active", (drawn(), prop("active")), (True, True))
    ev("k 34"); time.sleep(.3); check("typing keeps it open", drawn())
    check("text reaches the field", "g" in open(P("app.log")).read().split("TEXT")[-1])
    ev("k 15"); time.sleep(.6); check("Tab to the next field keeps it open", drawn())
    ev("m 300 600"); ev("m 340 620"); hot = shot("kde-hover").getpixel((355, 618))
    pad(["LTOUCH"]); pad(lx=.5); pad((), ["LTOUCH"]); time.sleep(.2)
    check("a mouse lights the key, trackpads put it out", hot != shot("kde-hover").getpixel((355, 618)))
    log = [l for l in open(P("kwin.log"), errors="replace") if "set_cursor(" in l or "set_shape(" in l]
    check("and hide the cursor", ["nil" in l for l in log[-2:]], [False, True])
    tap("B"); time.sleep(.3)
    check("B closes it and frees the trackpads", (drawn(), prop("visible"), grabbed()), (False, False, False))
    touch(300, 130); check("tapping the same field reopens it", (drawn(), grabbed()), (True, True))
    chord(); check("STEAM+X closes it", (drawn(), grabbed()), (False, False))
    cursor = lambda: ["nil" in l for l in open(P("kwin.log"), errors="replace") if "set_cursor(" in l or "set_shape(" in l][-1]
    clicked = lambda: open(P("app.log")).read().count("CLICK")
    ev("m 1000 280")
    chord(); check("STEAM+X opens it", (drawn(), grabbed()), (True, True))
    time.sleep(.5); check("the cursor hides, though it is far from the keyboard", cursor())
    n = clicked(); ev("m 1000 310", "c"); time.sleep(.3); check("a mouse gets through to the app again", clicked() - n, 1)
    pad(["LTOUCH"]); pad(lx=.5); pad((), ["LTOUCH"]); time.sleep(.5); check("a trackpad hides it again", cursor())
    chord(); check("and closes it", drawn(), False)
    touch(1000, 400); open(P("steam"), "w").close(); time.sleep(2.4); n = os.path.getsize(P("reports")); touch(300, 130)
    check("Steam runs: a tap does not open it, the controller is left alone", (drawn(), os.path.getsize(P("reports")) - n), (False, 0))
    touch(1000, 400); os.unlink(P("steam")); time.sleep(2.4)
    touch(300, 130); check("tap works after that", drawn())
    height = lambda: int(open(P("app.log")).read().split("HEIGHT")[-1].split()[0])
    low = height()
    top = lambda: shot("kde-top").getpixel((300, 0)) == (0x23, 0x26, 0x2e)
    def window(): # Shift + globe
        if os.path.exists(P("window")): os.unlink(P("window"))
        touch(90, 561 + 167); touch(158, 561 + 214); until(lambda: os.path.exists(P("window")) and len(open(P("window")).read().splitlines()) > 2); time.sleep(.6)
    steered = lambda: [int(x) for x in open(P("window")).readline().split()[1:]]
    closed = lambda: subprocess.run(["pgrep", "-f", "^thumbdeck settings now"], capture_output=True).returncode != 0
    def size(*more): # with the keys that the Deck's D-pad, A and B send: to "Settings", a size, Save
        for c in (106, 103, 103, 106, 106, 106, 106, 103, 28, 108, *more, 28, 1, 28): ev(f"k {c}"); time.sleep(.12)
        until(closed); time.sleep(.5)
    window(); shot("kde-window"); check("Shift + globe: the window opens, the keyboard closes", (steered(), drawn(), grabbed()), ([11, 0], False, False))
    ev("k 106"); time.sleep(.2); check("it is in front and gets the D-pad", steered(), [11, 50]); ev("k 1"); until(closed); check("and B closes it", closed())
    time.sleep(.5); touch(1000, 400); touch(300, 130); check("tapping the field again opens the keyboard", drawn()); window(); size()
    touch(1000, 400); touch(300, 130); time.sleep(.4); shot("kde-standard"); check("standard size picked there: windows make the room it needs", (drawn(), height()), (True, low - 120))
    chord(); open(P(".config/thumbdeck/config"), "a").close(); subprocess.run(["sed", "-i", "s/^size = .*/size = compact/", P(".config/thumbdeck/config")]); subprocess.run(["kill", "-HUP", str(pid())]); time.sleep(.3)
    touch(1000, 400); touch(300, 130); time.sleep(.4); check("and compact again", (drawn(), height()), (True, low))
    row = lambda name: (subprocess.run(["sed", "-i", f"s/^bottom_row = .*/bottom_row = {name}/", P(".config/thumbdeck/config")]), os.kill(pid(), signal.SIGHUP), time.sleep(.3), touch(1000, 400), touch(300, 130), time.sleep(.4))
    def still_down(): # pressed and not let go
        raw = open(P("keys"), "rb").read(); last = {}
        for i in range(0, len(raw), 24):
            _, _, t, c, v = struct.unpack("<qqHHi", raw[i:i + 24])
            if t == 1: last[c] = v
        return [c for c in last if last[c]]
    row("desktop"); ev("td 50 775", "tu", "td 50 775", "tc"); time.sleep(.3); check("desktop row: KDE takes the finger over while it locks Ctrl, and Ctrl is not left held down", still_down(), [])
    ev("td 50 775", "tu", "td 50 775", "tu"); time.sleep(.2); check("tapped twice it really is", still_down(), [29])
    ev("td 50 775", "tc"); time.sleep(.3); check("and a finger taken over then lets it go", still_down(), []); row("steam"); keys()
    tap("MENU"); time.sleep(.3); check("the menu button moves it to the top", (top(), drawn()), (True, False))
    full = height(); check("windows get their space back", full - low, 239)
    tap("A"); tap("A"); check("it types at the top", keys(), [34])
    tap("MENU"); time.sleep(.4); check("moved down again: windows make room again", (top(), drawn(), height()), (False, True, low))
    tap("A"); check("and it types", keys(), [34])
    tap("MENU"); time.sleep(.3)
    tap("B"); check("B closes it there", top(), False)
    touch(300, 330); touch(1000, 400); touch(300, 130) # any tap
    ev("m 300 700"); touch(300, 130); check("a tap opens it at the top now", (top(), drawn(), grabbed()), (True, False, True))
    tap("MENU"); time.sleep(.3); check("and back to the bottom", (top(), drawn(), height()), (False, True, low))
    tap("MENU"); time.sleep(.3); touch(1000, 700); app.terminate(); app.wait(); time.sleep(.6); pad()
    check("closing the app closes it at the top too", (top(), grabbed()), (False, False))
    app = start(); chord(); check("overlay opens at the top", top()); tap("MENU"); time.sleep(.3)
    check("overlay stays an overlay when moved down", (top(), drawn(), height()), (False, True, full)); chord()
    touch(300, 130)
    # KDE 6.6+: X on a gamepad makes KWin ask for the keyboard like this
    kde_x = lambda: subprocess.run(["busctl", "--user", "call", "org.kde.KWin", "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", "forceActivate"], env=env, check=True)
    tap("B"); time.sleep(.3); check("B closes it", drawn(), False)
    kde_x(); check("KDE's own gamepad button opens it", until(grabbed) and until(drawn)); tap("B"); time.sleep(.3)
    pad(["STEAM"]); kde_x(); until(grabbed); pad(["X"]); pad((), ["X"]); pad((), ["STEAM"]); time.sleep(.3)
    check("KDE and Thumbdeck reacting to the same press leaves it open", drawn())
    app.terminate(); app.wait(); time.sleep(.6); pad(); check("closing the app closes it", (drawn(), grabbed()), (False, False))
    chord(); check("STEAM+X works with no text field", (drawn(), grabbed()), (True, True))
    idle = subprocess.Popen([os.path.join(ROOT, "build/test-idle")], env=env, stdout=open(P("idle"), "w"))
    seen = lambda: open(P("idle")).read().split()
    pad(["LTOUCH"])
    for i in range(60): pad(lx=.6 * (i % 2)) # 6 s of nothing but thumb movement
    check("moving on the trackpads keeps the Deck awake", seen(), [])
    for i in range(35): pad() # thumb at rest
    check("a resting thumb does not", seen(), ["idle"])
    pad(lx=.6); time.sleep(.2); check("moving again wakes it", seen(), ["idle", "active"])
    idle.terminate(); pad((), ["LTOUCH"]); chord()

    p = pid(); r = subprocess.run([P(".local/share/thumbdeck/current/setup.sh"), "restart"], env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    check("restart does so inside KWin", until(lambda: pid() not in (0, p) and parent(pid()) == kwin.pid)); time.sleep(.5)
    p = pid(); select("")
    check("picking None turns it off", until(lambda: not pid())); time.sleep(1)
    unheard_chord(); check("STEAM+X opens nothing then", (pid(), drawn()), (0, False))
    select(listing); check("picking it again brings it back", until(pid)); time.sleep(.5); chord(); check("with STEAM+X", drawn())
    rival = P(".local/share/applications/rival.desktop")
    open(rival, "w").write("[Desktop Entry]\nType=Application\nName=Rival\nExec=sleep 1000\nX-KDE-Wayland-VirtualKeyboard=true\n")
    select(rival); check("picking another keyboard while open closes it", until(lambda: not pid())); time.sleep(1)
    unheard_chord(); touch(300, 130); check("the other keyboard is left alone", (pid(), drawn()), (0, False))
    D = P(".local/share/thumbdeck/current/thumbdeck")
    menu = subprocess.Popen([D, "toggle"], env=env, stdin=subprocess.DEVNULL)
    check("the app menu still shows it", until(drawn)); subprocess.run([D, "toggle"], env=env)
    check("once: closing it ends it", until(lambda: menu.poll() is not None and not pid())); check("cleanly", menu.returncode, 0)
    setup = P(".local/share/thumbdeck/current/setup.sh")
    run = lambda *a: subprocess.run([setup, *a], env=env, capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
    # KWin waits for a keyboard it stops: also when that has only just started
    select(listing); until(pid); time.sleep(.5); slow = 0
    def enable(on):
        t = time.time()
        bus.send_and_get_reply(new_method_call(KW, "Set", "ssv", ("org.kde.kwin.VirtualKeyboard", "enabled", ("b", on))), timeout=40)
        return time.time() - t
    for ms in range(0, 60, 2):
        enable(True); time.sleep(ms / 1000); slow = max(slow, enable(False))
        if slow > 2: break
    enable(True); check("stopping it while it starts does not freeze KDE", slow < 2 or f"{slow:.0f} s")
    select(listing); until(pid); time.sleep(1); run("disable")
    check("disable stops it and takes it off the list", (until(lambda: not pid()), os.path.exists(listing)), (True, False))
    run("enable"); check("enable brings both back", (until(pid), os.path.exists(listing)), (True, True))
    print(run("uninstall")); rc = subprocess.run(["kreadconfig6", "--file", "kwinrc", "--group", "Wayland", "--key", "InputMethod"], env=env, capture_output=True, text=True).stdout.strip()
    check("uninstall stops it, unpicks it and removes it", (until(lambda: not pid()), rc, os.path.exists(P(".local/share/thumbdeck")), os.path.exists(listing)), (True, "", False, False))
    subprocess.run([DIST + "/setup.sh"], env=env, capture_output=True, stdin=subprocess.DEVNULL); select(listing)
    check("it can be installed again", until(pid)); time.sleep(.5)
    p = pid(); kwin.terminate()
    try: kwin.wait(10)
    except subprocess.TimeoutExpired:
        print("KWin does not end; its children and threads:"); subprocess.run(["ps", "-eLo", "pid,ppid,stat,wchan:30,args"])
    check("the desktop session ends", kwin.poll() is not None); check("ends with the desktop session", until(lambda: not pid()))
finally:
    for p in (kwin, sway):
        if p.poll() is None: p.kill()
    for f in ("kwin.log", ".local/share/thumbdeck/log", "app.log"):
        if fails and os.path.exists(P(f)): print("==", f); print("".join(l for l in open(P(f), errors="replace") if not l.startswith("["))[-1800:])
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
