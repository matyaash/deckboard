"""End-to-end tests: a headless Wayland desktop, simulated controller reports in,
real key events out. Needs sway and grim. Screenshots go to build/shots."""
import os, shutil, signal, struct, subprocess, sys, tempfile, time

from PIL import Image
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("THUMBDECK_BIN", os.path.join(ROOT, "build/thumbdeck"))
POINTER = os.path.join(ROOT, "build/test-pointer")
SHOTS = os.path.join(ROOT, "build/shots")
os.makedirs(SHOTS, exist_ok=True)
T = tempfile.mkdtemp(prefix="thumbdeck-test-")
os.chmod(T, 0o700)
P = lambda n: os.path.join(T, n)

BITS = dict(R2=0, L2=1, R1=2, L1=3, Y=4, B=5, X=6, A=7, UP=8, RIGHT=9, LEFT=10, DOWN=11, STEAM=13,
            MENU=14, L5=15, R5=16, LCLICK=17, RCLICK=18, LTOUCH=19, RTOUCH=20, L3=22, L4=41, R4=42, LSTICK_TOUCH=46, RSTICK_TOUCH=47)
NAMES = {1: "Esc", 14: "Bksp", 15: "Tab", 28: "Enter", 29: "Ctrl", 42: "Shift", 56: "Alt", 57: "Space", 58: "Caps",
         100: "AltGr", 103: "Up", 105: "Left", 106: "Right", 108: "Down", 125: "Meta", 87: "F11", 88: "F12", 99: "PrtSc", 102: "Home", 104: "PgUp", 107: "End", 109: "PgDn", 110: "Ins", 111: "Del", 127: "Menu", **{58 + i: f"F{i}" for i in range(1, 11)}}
for row, first in (("1234567890-=", 2), ("qwertyuiop[]", 16), ("asdfghjkl;'`", 30), ("\\zxcvbnm,./", 43)):
    for i, ch in enumerate(row):
        NAMES[first + i] = ch

env = dict(os.environ, XDG_RUNTIME_DIR=T, HOME=T, XDG_CONFIG_HOME=P("cfg"), WLR_BACKENDS="headless",
           WLR_LIBINPUT_NO_DEVICES="1", WLR_RENDERER="pixman", THUMBDECK_TEST_HID=P("hid"),
           THUMBDECK_TEST_KEYS=P("keys"), THUMBDECK_TEST_REPORTS=P("reports"), THUMBDECK_TEST_STEAM=P("steam"), THUMBDECK_TEST_REAPER=f"reap{os.getpid()}",
           THUMBDECK_TEST_MOUSE=P("mouse"), THUMBDECK_TEST_IGNORE=str(os.getpid()))
fails = 0

def check(name, got, want):
    global fails
    ok = got == want
    fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"\n     got  {got}\n     want {want}"), flush=True)

class Desk:
    def __init__(self, layout="us", size="1280x800", scale="1", config="", group=None, variant="", pad=None):
        for n in ("keys", "reports", "steam", "hid", "mouse"):
            if os.path.exists(P(n)): os.unlink(P(n))
        os.makedirs(P("cfg/thumbdeck"), exist_ok=True)
        open(P("cfg/thumbdeck/config"), "w").write(config)
        if os.path.exists(P("pad")): os.unlink(P("pad"))
        os.mkfifo(P("hid" if pad is None else "pad")); os.mkfifo(P("mouse"))
        open(P("keys"), "w").close(); open(P("reports"), "w").close()
        open(P("sway.conf"), "w").write(
            f"output HEADLESS-1 mode {size} scale {scale}\noutput * bg #3a6ea5 solid_color\n"
            f"input * xkb_layout {layout}\nseat seat0 fallback true\ndefault_border none\n")
        for f in os.listdir(T):
            if f.startswith(("wayland-", "sway-ipc")): os.unlink(P(f))
        self.sway = subprocess.Popen(["sway", "-c", P("sway.conf")], env=env, stdout=subprocess.DEVNULL,
                                     stderr=open(P("sway.log"), "w"))
        self.wait(lambda: any(f.startswith("sway-ipc") for f in os.listdir(T))
                  and any(f.startswith("wayland-") and not f.endswith(".lock") for f in os.listdir(T)))
        self.env = dict(env, WAYLAND_DISPLAY=[f for f in os.listdir(T) if f.startswith("wayland-") and not f.endswith(".lock")][0],
                        SWAYSOCK=P([f for f in os.listdir(T) if f.startswith("sway-ipc")][0]), XKB_DEFAULT_LAYOUT=layout, XKB_DEFAULT_VARIANT=variant)
        if group is not None: self.env["THUMBDECK_TEST_GROUP"] = str(group)
        if pad is not None: self.env.update(THUMBDECK_TEST_PAD=P("pad"), THUMBDECK_TEST_PAD_KIND=str(pad))
        self.hid = os.open(P("hid" if pad is None else "pad"), os.O_RDWR)
        self.mouse = os.open(P("mouse"), os.O_RDWR)
        self.proc = subprocess.Popen([BIN, "daemon"], env=self.env, stderr=open(P("log"), "a"))
        time.sleep(.5)
        self.pos = 0
        self.held, self.l, self.r, self.stick, self.force = set(), None, None, (0, 0), (0, 0)
    def wait(self, f, t=5):
        end = time.time() + t
        while not f():
            assert time.time() < end, "timeout: " + open(P("sway.log")).read()[-800:]
            time.sleep(.02)
    def send(self, settle=.06):
        bits = sum(1 << BITS[b] for b in self.held)
        if self.l: bits |= 1 << 19
        if self.r: bits |= 1 << 20
        ax = lambda v: int(v * 32767)
        l, r = self.l or (0, 0), self.r or (0, 0)
        d = bytes([1, 0, 9, 60]) + struct.pack("<IQ4h", 0, bits, *map(ax, l), *map(ax, r))
        d = d.ljust(48, b"\0") + struct.pack("<2h", *map(ax, self.stick))
        d = d.ljust(56, b"\0") + struct.pack("<2H", *self.force)
        os.write(self.hid, d.ljust(64, b"\0"))
        time.sleep(settle)
    def ev(self, *events, settle=.09):
        """Raw events of an ordinary gamepad: (type, code, value)."""
        os.write(self.hid, b"".join(struct.pack("<qqHHi", 0, 0, *e) for e in (*events, (0, 0, 0)))); time.sleep(settle)
    def pad(self, *names):
        for n in names: self.ev((1, PAD[n], 1)); self.ev((1, PAD[n], 0))
    def axis(self, code, v): self.ev((3, code, v))
    def pad_chord(self): self.ev((1, PAD["GUIDE"], 1)); self.pad("NORTH"); self.ev((1, PAD["GUIDE"], 0)); time.sleep(.15)
    def down(self, *b): self.held |= set(b); self.send()
    def up(self, *b): self.held -= set(b); self.send()
    def tap(self, *b):
        for x in b: self.down(x); self.up(x)
    def chord(self): self.down("STEAM"); self.down("X"); self.up("X"); self.up("STEAM"); time.sleep(.15)
    def left(self, x=None, y=0): self.l = None if x is None else (x, y); self.send()
    def right(self, x=None, y=0): self.r = None if x is None else (x, y); self.send()
    def keys(self):
        """New key events: '+' down, '-' up; a plain tap collapses to its name."""
        time.sleep(.03)
        raw = open(P("keys"), "rb").read()[self.pos:]; self.pos += len(raw)
        ev = []
        for i in range(0, len(raw), 24):
            _, _, t, c, v = struct.unpack("<qqHHi", raw[i:i + 24])
            if t == 1: ev.append(("+" if v else "-") + NAMES.get(c, str(c)))
        out = []
        for e in ev:
            if out and e[0] == "-" and out[-1] == "+" + e[1:]: out[-1] = e[1:]
            else: out.append(e)
        return " ".join(out)
    def pixel(self, x, y):
        ppm = subprocess.run(["grim", "-t", "ppm", "-g", f"{x},{y} 1x1", "-"], env=self.env, capture_output=True, check=True).stdout
        return ppm[-3:].hex()
    def shot(self, name):
        subprocess.run(["grim", os.path.join(SHOTS, name + ".png")], env=self.env, check=True)
    def reports(self): return open(P("reports")).read().split()
    def msg(self, *a): subprocess.run(["swaymsg", *a], env=self.env, check=True, stdout=subprocess.DEVNULL); time.sleep(.1)
    def visible(self): return self.pixel(3, 797) != "3a6ea5"
    def close(self):
        self.proc.send_signal(signal.SIGTERM)
        code = self.proc.wait(3)
        self.sway.terminate(); self.sway.wait(5); os.close(self.hid)
        return code

# Trackpad position that points at panel coordinates (px, py) on a 1280 px panel.
def L(px, py): return (2 * px / 704 - 1, 1 - 2 * py / 239)
def R(px, py): return (2 * (px - 576) / 704 - 1, 1 - 2 * py / 239)
ROW = [26, 73, 120, 167, 214]
KX = {"q": 130, "a": 160, "w": 215, "l": 900, "p": 970, "b": 640, "1": 90, "=": 1080}

def test_controls():
    d = Desk()
    check("hidden at start", d.visible(), False)
    check("controller untouched while hidden", d.reports(), [])
    d.chord()
    check("STEAM+X opens", d.visible(), True)
    check("opening types nothing", d.keys(), "")
    check("built-in mouse emulation paused", d.reports()[:2], ["8100", "8706090000470000"])
    d.shot("us")
    d.left(*L(KX["w"], ROW[1])); d.right(*R(KX["l"], ROW[2])); time.sleep(.1)
    check("no stray marks between the two cursors", {d.pixel(655, y) for y in range(664, 700, 2)}, {"0e141b"})
    d.left(); d.right()
    def lit(): # the white keys of the middle row, by where they start
        im = [d.pixel(x, 561 + round(ROW[2]) - 15) == "ffffff" for x in range(300, 900, 12)]; return [x for x in range(1, len(im)) if im[x] and not im[x - 1]]
    check("no highlight before the D-pad or A is used", lit(), []); d.tap("A"); check("A first only shows it", (d.keys(), len(lit())), ("", 1))
    d.tap("A"); check("A types the focused key (g)", d.keys(), "g")
    d.tap("RIGHT", "A"); check("d-pad moves right", d.keys(), "h")
    d.tap("UP", "A"); k = d.keys(); check("d-pad moves up", k in ("y", "u"), True)
    d.stick = (0, -1); d.send(); d.stick = (0, 0); d.send(); d.tap("A")
    check("stick moves down", d.keys() in ("g", "h"), True)
    d.tap("RIGHT"); d.tap("LEFT"); time.sleep(3); d.shot("lit"); before = lit(); d.left(*L(KX["w"], ROW[1])); during = lit(); d.left(); check("it stays until a trackpad is used, and is gone then", (len(before), during, lit()), (1, [], []))
    d.tap("LEFT"); back = lit(); d.tap("A"); check("the D-pad brings it back where it was, without moving", (back == before, d.keys() in ("g", "h")), (True, True))
    d.right(*R(KX["l"], ROW[2])); time.sleep(.1); d.tap("LEFT"); check("it also shows with a thumb resting on a pad, next to the key under that", (len(lit()), before[0] in lit()), (2, True)); d.right(); check("and lifting that changes nothing", lit(), before)
    d.tap("RIGHT"); d.tap("MENU"); d.tap("A"); there = d.keys(); d.tap("MENU"); d.tap("A"); check("moving the keyboard keeps it", (there != "", d.keys()), (True, there)); d.tap("LEFT")
    d.tap("Y"); check("Y is Space", d.keys(), "Space")
    d.tap("X"); check("X is Backspace", d.keys(), "Bksp")
    d.down("X"); time.sleep(.75); d.up("X"); n = d.keys().split()
    check("holding X repeats", 2 <= len(n) <= 4 and set(n) == {"Bksp"}, True)
    d.tap("R2"); check("R2 is Enter", d.keys(), "Enter")
    d.down("L2"); d.shot("us-shift"); d.tap("A"); d.up("L2"); d.tap("A"); k = d.keys().split()
    check("L2 is Shift only while held", len(k) == 4 and k == ["+Shift", k[3], "-Shift", k[3]], True)
    d.tap("L3"); d.shot("us-caps"); d.tap("L3"); check("L3 is Caps Lock", d.keys().replace("+", ""), "Caps Caps")
    d.down("L4"); d.left(*L(*[285, ROW[3]])); d.tap("LCLICK"); d.left(); d.up("L4")
    check("L4 held is Ctrl", d.keys(), "+Ctrl x -Ctrl")
    d.down("R4"); d.tap("Y"); d.up("R4"); check("R4 held is Alt", d.keys(), "+Alt Space -Alt")
    d.tap("R5"); check("R5 is Escape", d.keys(), "Esc")
    n = len(d.reports()); d.down("B"); time.sleep(.1)
    check("B closes", d.visible(), False)
    check("emulation stays paused while B is held", d.reports()[n:].count("8500"), 0)
    d.up("B"); check("then it is given back", d.reports()[-2:], ["8500", "8e00"])
    d.chord(); d.down("LSTICK_TOUCH", "RSTICK_TOUCH", "LTOUCH"); n = len(d.reports()); d.tap("B"); time.sleep(.1)
    check("thumbs resting on the sticks do not delay that", d.reports()[n:][-2:], ["8500", "8e00"]); d.up("LSTICK_TOUCH", "RSTICK_TOUCH", "LTOUCH"); d.keys()
    d.tap("A", "Y", "R2"); check("hidden: buttons type nothing", d.keys(), "")
    d.chord(); d.chord(); check("STEAM+X closes too", d.visible(), False); check("without typing", d.keys(), "")
    check("quits cleanly", d.close(), 0)

def test_trackpads():
    d = Desk(); d.chord()
    d.left(*L(KX["w"], ROW[1])); d.right(*R(KX["l"], ROW[2])); d.shot("us-trackpads")
    d.tap("LCLICK"); check("left pad click", d.keys(), "w")
    d.tap("RCLICK"); check("right pad click", d.keys(), "l")
    d.tap("L2"); check("L2 clicks while the left pad is touched", d.keys(), "w")
    d.tap("R2"); check("R2 clicks while the right pad is touched", d.keys(), "l")
    d.down("LCLICK"); d.down("RCLICK"); d.up("LCLICK"); d.up("RCLICK")
    check("overlapping thumbs keep their order", d.keys(), "w l")
    d.left(); d.down("L2"); d.tap("RCLICK"); d.up("L2")
    check("left pad free: L2 is Shift", d.keys(), "+Shift l -Shift")
    # As Steam does: a trigger that presses the key under the cursor is not Shift or Enter
    hints = lambda: tuple(d.pixel(*p) == "b8bcbf" for p in ((152, 735), (1139, 691)))
    d.left(); d.right(); check("L2 and R2 hints with the pads free", hints(), (True, True))
    d.left(0, 0); check("left pad touched hides only L2", hints(), (False, True))
    d.left(); d.right(0, 0); check("right pad touched hides only R2", hints(), (True, False))
    d.right(); d.tap("R2"); check("right pad free: R2 is Enter", d.keys(), "Enter")
    d.left(-1, 1); d.tap("LCLICK"); check("pad corner reaches the outer key", d.keys(), "`")
    d.left(*L(60, ROW[3])); d.tap("LCLICK"); d.shot("us-oneshot"); d.left(*L(KX["q"], ROW[1])); d.tap("LCLICK", "LCLICK")
    check("Shift key applies to one letter", d.keys(), "+Shift q -Shift q")
    d.left(*L(60, ROW[3])); d.tap("LCLICK", "LCLICK"); d.left(*L(KX["q"], ROW[1])); d.tap("LCLICK", "LCLICK")
    check("Shift twice locks", d.keys(), "+Shift q -Shift +Shift q -Shift")
    d.left(*L(60, ROW[3])); d.tap("LCLICK"); d.keys()
    d.left(*L(KX["1"], ROW[0])); d.down("LCLICK"); time.sleep(.5); d.shot("us-longpress"); d.left(.5, 0); d.up("LCLICK")
    check("long press picks the alternative", d.keys(), "+Shift 1 -Shift")
    d.left(); d.right(*R(1230, ROW[4])); d.tap("RCLICK"); time.sleep(.1)
    check("close key", d.visible(), False)
    check("haptic ticks were sent", any(r.startswith("8f08") for r in d.reports()), True)
    d.close()

def test_modifiers_and_layer():
    d = Desk(); d.chord(); d.shot("us-hints")
    SMILE, GLOBE, PASTE, LEFT_KEY, RIGHT_KEY = 55, 155, 1125, 915, 1020
    def lp(x, row, hold=0): d.left(*L(x, ROW[row])); d.down("LCLICK"); time.sleep(hold); d.up("LCLICK"); d.left()
    def rp(x, row, hold=0): d.right(*R(x, ROW[row])); d.down("RCLICK"); time.sleep(hold); d.up("RCLICK"); d.right()
    lp(SMILE, 4, .55); d.shot("us-ctrl")
    ctrl = Image.open(os.path.join(SHOTS, "us-ctrl.png")).convert("RGB").crop((20, 755, 75, 798))
    check("the key says Ctrl in blue", (0x1a, 0x9f, 0xff) in {c for _, c in ctrl.getcolors(9999)}, True)
    check("holding the smiley types nothing yet", d.keys(), "")
    lp(KX["q"], 1); lp(KX["q"], 1); check("and is Ctrl for one key", d.keys(), "+Ctrl q -Ctrl q")
    lp(SMILE, 4, .55); lp(GLOBE, 4, .55); lp(KX["q"], 1); check("Ctrl and Alt add up", d.keys(), "+Ctrl +Alt q -Ctrl -Alt")
    rp(PASTE, 4, .55); rp(KX["l"], 2); check("holding Paste is Super", d.keys(), "+Meta l -Meta")
    lp(SMILE, 4, .55); lp(SMILE, 4); lp(KX["q"], 1); lp(KX["w"], 1); lp(SMILE, 4); lp(KX["q"], 1)
    check("pressed again it locks, once more is off", d.keys(), "+Ctrl q w -Ctrl q")
    d.left(*L(SMILE, ROW[4])); d.down("LCLICK"); rp(KX["l"], 2); d.up("LCLICK"); d.left(); rp(KX["l"], 2)
    check("held together with another key it is Ctrl at once", d.keys(), "+Ctrl l -Ctrl l")
    lp(60, 3); lp(SMILE, 4, .55); lp(KX["q"], 1); check("adds up with Shift", d.keys(), "+Ctrl +Shift q -Shift -Ctrl")
    rp(PASTE, 4); check("a short press still pastes", d.keys(), "+Ctrl v -Ctrl")
    lp(50, 1); check("Tab", d.keys(), "Tab"); lp(50, 1, .55); check("holding Tab is Escape", d.keys(), "Esc")

    d.right(*R(KX["l"], ROW[2])); d.down("L4"); d.down("RCLICK"); d.up("L4"); d.up("RCLICK")
    check("L4 let go before the letter still counts", d.keys(), "+Ctrl l -Ctrl")
    d.down("L4"); d.down("RCLICK"); time.sleep(.55); d.up("RCLICK"); d.up("L4"); d.right(); k = d.keys().split()
    check("L4 and a letter held long: no accents", (k[0], k[-1], set(k[1:-1])), ("+Ctrl", "-Ctrl", {"l"}))
    d.down("L5"); d.tap("Y"); d.up("L5"); check("L5 is Super", d.keys(), "+Meta Space -Meta")
    d.down("R5"); d.shot("us-esc"); d.up("R5"); d.keys(); d.down("L4", "R4"); d.shot("us-grips"); d.tap("R5"); d.up("L4", "R4")
    check("back buttons add up", d.keys(), "+Ctrl +Alt Esc -Ctrl -Alt")

    lp(60, 3); rp(PASTE, 4); d.shot("us-fn"); check("Shift + Paste types nothing", d.keys(), "")
    lp(20, 0); lp(KX["1"], 0); rp(KX["="], 0); check("Fn: Esc and F keys", d.keys(), "Esc F1 F12")
    lp(300, 1); lp(300, 1); lp(KX["q"], 1); lp(215, 1); check("Fn: stays for Delete twice, PrtSc, Insert", d.keys(), "Del Del PrtSc Ins")
    rp(KX["p"], 1); rp(KX["l"], 2); check("Fn: Page Up and arrow", d.keys(), "PgUp Right")
    lp(KX["a"], 2); check("Fn: a key without a job does nothing", d.keys(), "")
    lp(GLOBE, 4); lp(385, 0); check("Fn: a press is enough for Alt, Alt+F4", d.keys(), "+Alt F4 -Alt")
    rp(LEFT_KEY, 4); rp(KX["l"], 2); rp(RIGHT_KEY, 4); check("Fn: Super and Menu", d.keys(), "+Meta Right -Meta Menu")
    rp(PASTE, 4); lp(KX["1"], 0); check("Fn again leaves the layer", d.keys(), "1")
    lp(60, 3); rp(PASTE, 4); lp(SMILE, 4); lp(SMILE, 4); check("locked Ctrl is really held", d.keys(), "+Ctrl")
    d.tap("B"); check("closing lets it go", d.keys(), "-Ctrl")
    d.chord(); lp(KX["1"], 0); check("and opens without the layer", d.keys(), "1")
    d.close()

def test_held_after_oneshot():
    """Ctrl once is for one key press, however long that is held."""
    d = Desk(); d.chord(); d.keys()
    def press(x, row, sec):
        d.left(*L(x, ROW[row])) if x < 640 else d.right(*R(x, ROW[row])); b = "LCLICK" if x < 640 else "RCLICK"
        d.down(b); time.sleep(sec); d.up(b); d.left(); d.right()
    for x, row, name in ((385, 3, "c"), (1180, 0, "Bksp"), (905, 4, "Left")):
        press(55, 4, .55); press(x, row, 1); check(f"Ctrl once, then {name} held", d.keys(), f"+Ctrl {name} -Ctrl")
    for b, x, row, name in (("X", 55, 4, "+Ctrl Bksp -Ctrl"), ("X", 55, 3, "+Shift Bksp -Shift")): # Ctrl needs a long press, Shift does not
        press(x, row, .55); d.keys(); d.down(b); time.sleep(1); d.up(b); check(f"on for one key, then the {b} button held", d.keys(), name)
    press(905, 4, 1); n = d.keys().split(); check("without it an arrow repeats", len(n) > 2 and set(n) == {"Left"}, True)
    d.down("L4"); press(1180, 0, 1); d.up("L4"); n = d.keys().split(); check("and with the back button held it repeats with Ctrl", (n[0], n[-1], len(n) > 4), ("+Ctrl", "-Ctrl", True))
    d.close()

def test_reopened_at_once():
    """steam_x = 0: the controller is only held while open."""
    d = Desk(config="steam_x = 0\n"); toggle = lambda: (subprocess.run([BIN, "toggle"], env=d.env), time.sleep(.3))
    toggle(); d.tap("Y"); check("opened from the menu it types", d.keys(), "Space"); d.tap("B"); time.sleep(.2)
    toggle(); d.tap("Y"); check("closed and opened again, at once too", d.keys(), "Space"); d.close()

def test_steam_and_failures():
    fds = lambda: [os.readlink(f"/proc/{d.proc.pid}/fd/{f}") for f in os.listdir(f"/proc/{d.proc.pid}/fd")]
    env["WAYLAND_DEBUG"] = "client"; d = Desk(config="with_steam=1\n"); del env["WAYLAND_DEBUG"]; d.chord(); d.shot("us")
    open(P("steam"), "w").close(); time.sleep(.5); check("Steam starts: it closes", d.visible(), False); d.held = set(); d.send()
    toggle = lambda: (subprocess.run([BIN, "toggle"], env=d.env, timeout=3), time.sleep(.5))
    d.chord(); check("side by side: STEAM+X is Steam's", d.visible(), False); check("closed: the controller is left alone", P("hid") in fds(), False)
    os.read(d.hid, 65536) # a real controller does not store what nobody reads
    shields = lambda: sum('"thumbdeck-shield"' in l for l in open(P("log"))); n = shields(); d.proc.send_signal(signal.SIGHUP); time.sleep(.5); check("settings saved while closed: nothing is laid over the screen", shields() - n, 0)
    n = len(d.reports()); toggle(); check("the app menu opens it", d.visible(), True); d.shot("with-steam")
    d.tap("Y", "X", "R2"); check("with all controls", d.keys(), "Space Bksp Enter")
    d.left(*L(KX["w"], ROW[1])); d.right(*R(KX["l"], ROW[2])); d.tap("LCLICK"); d.tap("R2"); d.tap("L2"); check("the trackpads type, clicked or with L2 and R2", d.keys(), "w l w")
    check("nothing but vibration is sent", set(r[:2] for r in d.reports()[n:]), {"8f"})
    d.down("STEAM"); d.tap("LCLICK"); d.up("STEAM"); check("not with STEAM held", d.keys(), ""); d.left(); d.right()
    ptr = subprocess.Popen([POINTER], env=env | {"WAYLAND_DISPLAY": d.env["WAYLAND_DISPLAY"]}, stdin=subprocess.PIPE, text=True); time.sleep(1.5)
    def ev(*ls):
        for l in ls: ptr.stdin.write(l + "\n"); ptr.stdin.flush(); time.sleep(.08)
    ev(f"m {KX['a']} {800 - 239 + ROW[2]}", "d", "u"); check("a click types", d.keys(), "a")
    clicks = lambda: sum("wl_pointer" in l and "button(" in l for l in open(P("log")))
    # Steam may go on moving the mouse with the trackpads
    d.left(*L(KX["w"], ROW[1])); c = clicks(); ev(f"m {KX['a']} {800 - 239 + ROW[2]}", "d", "u"); check("the thumb's own mouse types nothing", d.keys(), "")
    ev("m 640 100", "d", "u"); check("and does not click what is below", clicks() - c, 4)
    d.left(); c = clicks(); time.sleep(.6); ev("m 640 110", "d", "u"); check("without a thumb clicks go through", (clicks() - c, d.keys()), (0, ""))
    ptr.stdin.close(); ptr.wait(3)
    d.chord(); time.sleep(.3); check("STEAM+X closes it here too", d.visible(), False); d.chord(); check("and does not open it again", d.visible(), False)
    os.read(d.hid, 65536); toggle(); n = len(d.reports()); os.unlink(P("steam")); time.sleep(2.4)
    check("Steam exits: it takes the controls again", (d.visible(), "8100" in d.reports()[n:]), (True, True))
    d.held = set(); d.send(); d.keys(); d.tap("Y"); check("and they type", d.keys(), "Space"); d.close()

    d = Desk(); d.chord(); d.down("L4"); d.keys()
    open(P("steam"), "w").close(); time.sleep(.5)
    check("starting Steam closes the keyboard", d.visible(), False)
    check("held Ctrl is let go", d.keys(), "-Ctrl")
    check("controller handed back", d.reports()[-1], "8e00")
    d.held = set(); w = subprocess.Popen([BIN, "toggle"], env=d.env); time.sleep(.6)
    check("does not open while Steam runs", (d.visible(), w.poll()), (False, None)); w.terminate(); w.wait(3) # only the settings, see menu_while_steam_runs
    check("controller closed while Steam runs", P("hid") in fds(), False)
    os.unlink(P("steam")); time.sleep(2.4); d.chord()
    end = time.time() + 3 # a busy machine takes its time to draw
    while not d.visible() and time.time() < end: time.sleep(.1)
    check("works again after Steam exits", d.visible(), True)
    subprocess.run([BIN, "toggle"], env=d.env); time.sleep(.2)
    check("toggle command closes", d.visible(), False)
    r = subprocess.run([BIN, "daemon"], env=d.env, capture_output=True, text=True)
    check("second copy refuses", "already running" in r.stderr, True)
    d.close()

def test_click_force():
    """With Steam the pads click only when pressed harder, so the usual force is learned without it."""
    store = P(".local/share/thumbdeck/click-force"); os.makedirs(os.path.dirname(store), exist_ok=True)
    def press(d, *steps):
        for f, click in steps:
            d.force = (f, 0); d.held = {"LCLICK"} if click else set(); d.send()
        d.force = (0, 0); d.held = set(); d.send()
    d = Desk(); d.chord(); d.left(*L(KX["w"], ROW[1])); d.keys()
    for f in (2100, 2000, 2300): press(d, (900, 0), (f, 1), (1500, 1), (1200, 0))
    check("without Steam the pad's own click types", d.keys(), "w w w"); d.left(); d.chord()
    lo, hi = map(int, open(store).read().split()); check("and its force is kept", (2000 <= lo <= 2100, 1100 <= hi <= 1200), (True, True))
    d.close(); d = Desk(config="with_steam=1\n"); open(P("steam"), "w").close(); time.sleep(2.4)
    subprocess.run([BIN, "toggle"], env=d.env); time.sleep(.4); d.left(*L(KX["w"], ROW[1])); d.keys()
    press(d, (900, 0), (1700, 0)); check("with Steam a light touch types nothing", d.keys(), "")
    press(d, (900, 0), (2200, 0), (1000, 0)); check("the usual force types, before Steam's click", d.keys(), "w")
    press(d, (2200, 0), (5000, 1), (3000, 0), (1000, 0)); check("pressing on to Steam's click is still one", d.keys(), "w")
    press(d, (2200, 0), (1950, 0), (2200, 0), (500, 0)); check("a wavering thumb is one press", d.keys(), "w")
    d.left(); os.unlink(P("steam")); d.close(); os.unlink(store)

def test_thumbdeck_only():
    """with_steam=3: STEAM + X is ours, and while open Steam is told to use a layout that does nothing."""
    tool = P(".steam/root/ubuntu12_32/steam-runtime/amd64/usr/bin/steam-runtime-steam-remote"); os.makedirs(os.path.dirname(tool), exist_ok=True)
    open(tool, "w").write(f'#!/bin/sh\nsleep .05\nprintf "%s " "${{1##*/}}" >>"{P("told")}"\n'); os.chmod(tool, 0o755)
    told = lambda: open(P("told")).read().split() if os.path.exists(P("told")) else []
    def toggle(d): subprocess.run([BIN, "toggle"], env=d.env, timeout=3); time.sleep(.3)
    d = Desk(config="with_steam=3\n"); d.chord(); open(P("steam"), "w").close(); time.sleep(.5)
    check("Thumbdeck only: Steam starts, it closes", (d.visible(), told()), (False, [])); d.held = set(); d.send(); n = len(d.reports())
    d.down("A"); toggle(d); d.up("A"); d.keys(); check("Thumbdeck only: it opens, and Steam is told", (d.visible(), told()), (True, ["769"])); time.sleep(.3); d.shot("steam-all")
    d.tap("Y", "X", "R2"); check("the buttons type", d.keys(), "Space Bksp Enter")
    d.tap("A"); d.tap("A"); d.tap("RIGHT"); d.tap("A"); check("A and the D-pad", d.keys(), "g h")
    d.left(*L(KX["w"], ROW[1])); d.tap("LCLICK"); d.tap("L2"); d.left(); check("the trackpads", d.keys(), "w w")
    d.down("L4"); d.tap("Y"); d.up("L4"); check("the back buttons", d.keys(), "+Ctrl Space -Ctrl")
    d.down("STEAM"); d.tap("RIGHT", "R2", "Y"); d.up("STEAM"); check("with STEAM held they are Steam's", d.keys(), "")
    check("only vibration is sent to the controller", {r[:2] for r in d.reports()[n:]}, {"8f"})
    d.down("B"); time.sleep(.3); check("B closes it, Steam gets nothing back while it is held", (d.visible(), told()), (False, ["769"]))
    d.up("B"); time.sleep(.4); check("but then", told(), ["769", "413080", "0"]); d.tap("Y"); check("closed: nothing types", d.keys(), "")
    d.down("STEAM", "X"); time.sleep(.3); d.up("X"); time.sleep(.3); check("STEAM + X opens it, Steam's layout stays while STEAM is held", (d.visible(), told()[3:]), (True, [])); d.up("STEAM"); time.sleep(.2); check("but then", told()[3:], ["769"]); time.sleep(.3); d.tap("Y"); check("and it types", d.keys(), "Space")
    d.down("STEAM", "X"); time.sleep(.2); d.up("X"); time.sleep(.3); check("STEAM + X closes it too, again waiting for STEAM", (d.visible(), d.keys(), told()[3:]), (False, "", ["769"]))
    d.up("STEAM"); time.sleep(.4); check("and then", told()[3:], ["769", "413080", "0"])
    n = len(told()); d.down("STEAM", "X"); d.up("X"); time.sleep(.2); d.down("X"); d.up("X"); time.sleep(.2); d.up("STEAM"); time.sleep(.3); check("twice while STEAM is held: open and closed, Steam's layout never changes", (d.visible(), d.keys(), told()[n:]), (False, "", []))
    REAPER = P(env["THUMBDECK_TEST_REAPER"]); shutil.copy("/bin/sleep", REAPER); music = subprocess.Popen([REAPER, "30"]); time.sleep(.5); d.chord(); time.sleep(.3); check("a music program called reaper is no Steam game", d.visible(), True); d.chord(); time.sleep(.5); music.kill(); music.wait()
    game = subprocess.Popen(["SteamLaunch", "30"], executable=REAPER); time.sleep(.5); n2 = len(told()); d.chord(); time.sleep(.3); check("a Steam game runs: STEAM + X is Steam's", (d.visible(), told()[n2:]), (False, [])); os.read(d.hid, 65536) # a real controller does not store what nobody reads
    w = subprocess.Popen([BIN, "toggle"], env=d.env); time.sleep(.8); check("the app menu only says why", (d.visible(), w.poll(), told()[n2:]), (False, None, [])); d.shot("menu-steam-game"); w.terminate(); w.wait(3)
    game.kill(); game.wait(); time.sleep(.5); d.held = set(); d.send(); d.keys()
    toggle(d); game = subprocess.Popen(["SteamLaunch", "30"], executable=REAPER); time.sleep(.8); check("a Steam game starts while it is open: it closes, Steam gets its own back", (d.visible(), told()[-3:]), (False, ["769", "413080", "0"])); game.kill(); game.wait(); time.sleep(.5)
    for i in range(5): toggle(d)
    time.sleep(.9); check("opened and closed quickly: the last one counts", (d.visible(), told()[-1]), (True, "769"))
    helper = lambda: int(subprocess.run(["pgrep", "-P", str(d.proc.pid)], capture_output=True, text=True).stdout.split()[0])
    os.kill(helper(), signal.SIGKILL); time.sleep(.1); d.tap("B"); time.sleep(.5); check("its helper ended by somebody: it goes on, and Steam gets its own back", (d.proc.poll(), told()[-3:]), (None, ["769", "413080", "0"]))
    toggle(d); os.kill(helper(), signal.SIGTERM); d.proc.kill(); d.proc.wait(3); time.sleep(.5); check("a crash gives Steam its own back", told()[-3:], ["769", "413080", "0"])
    d.proc = subprocess.Popen([BIN, "daemon"], env=d.env, stderr=open(P("log"), "a")); time.sleep(.5); toggle(d); time.sleep(.3); n = len(told())
    os.unlink(P("steam")); time.sleep(.5); d.held = set(); d.send(); d.keys(); d.tap("Y"); check("Steam ends while it is open: it goes on alone", (d.visible(), d.keys()), (True, "Space"))
    n = len(told()); d.tap("B"); time.sleep(.4); check("and nobody is told any more", told()[n:], [])
    open(P("steam"), "w").close(); time.sleep(.5); toggle(d); time.sleep(.2); check("a new Steam is told again", told()[n:], ["769"]); d.close(); time.sleep(.4); check("and gets its own back when we end", told()[n:], ["769", "413080", "0"]); os.unlink(P("steam"))
    d = Desk(config="with_steam=3\n", pad=1); open(P("steam"), "w").close(); time.sleep(.5); toggle(d); time.sleep(.3); d.keys()
    d.pad("WEST", "NORTH"); d.axis(5, 255); d.axis(5, 0); check("a gamepad types next to Steam too", d.keys(), "Space Bksp Enter")
    d.pad("EAST"); time.sleep(.5); check("and B closes it", (d.visible(), told()[-3:]), (False, ["769", "413080", "0"])); os.unlink(P("steam")); d.close(); shutil.rmtree(P(".steam"))

def test_menu_while_steam_runs():
    """Opened from the app menu while it stays away because of Steam: the settings say why."""
    d = Desk(config=""); conf = P("cfg/thumbdeck/config"); e = d.env | dict(THUMBDECK_TEST_WINDOW=P("window")); cfgd = lambda: open(conf).read()
    def start():
        if os.path.exists(P("window")): os.unlink(P("window"))
        w = subprocess.Popen([BIN, "toggle"], env=e); d.wait(lambda: os.path.exists(P("window")) and len(open(P("window")).read().splitlines()) > 2); time.sleep(.3); return w
    k = subprocess.Popen([ROOT + "/build/test-keyboard"], env=d.env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True); k.stdout.readline()
    def press(*c):
        for x in c: k.stdin.write(f"{x}\n"); k.stdin.flush(); time.sleep(.12)
    state = lambda: [int(x) for x in open(P("window")).readline().split()[1:]]
    subprocess.run([BIN, "toggle"], env=d.env, timeout=3); time.sleep(.2); check("menu: without Steam it opens the keyboard", d.visible(), True); subprocess.run([BIN, "toggle"], env=d.env); time.sleep(.2)
    open(P("steam"), "w").close(); time.sleep(2.4); w = start(); d.shot("menu-steam"); check("menu: with Steam the settings", (state(), d.visible()), ([4, 0], False))
    press(106); check("menu: the highlight is on what it is about", state()[1], 100 + 4 * 16 + 1); press(1); check("menu: leaving it changes nothing", (w.wait(3), "with_steam" in cfgd(), d.visible()), (0, False, False))
    w = start(); press(106, 28); d.msg('[title="Thumbdeck Keyboard"]', "kill"); check("menu: closed without saving, neither", (w.wait(3), "with_steam" in cfgd(), d.visible()), (0, False, False))
    w = start(); press(106, 28); d.shot("menu-steam-on"); press(1, 28); w.wait(3); time.sleep(.4); check("menu: allowed and saved, the keyboard opens", ("with_steam = 1" in cfgd(), d.visible()), (True, True))
    subprocess.run([BIN, "toggle"], env=d.env, timeout=3); time.sleep(.2); check("menu: from then on it opens and closes as usual", d.visible(), False); subprocess.run([BIN, "toggle"], env=d.env, timeout=3); time.sleep(.2); check("menu: no settings any more", d.visible(), True)
    os.unlink(P("steam")); k.stdin.close(); k.wait(3); d.close()

def test_cursor_everywhere():
    """The cursor is hidden by a surface right below it, which must not get in the way of anything else."""
    env["WAYLAND_DEBUG"] = "client"; d = Desk(); del env["WAYLAND_DEBUG"]
    ptr = subprocess.Popen([POINTER], env=env | {"WAYLAND_DISPLAY": d.env["WAYLAND_DISPLAY"]}, stdin=subprocess.PIPE, text=True); time.sleep(.6)
    def ev(*ls):
        for l in ls: ptr.stdin.write(l + "\n"); ptr.stdin.flush(); time.sleep(.08)
    log = lambda: open(P("log")).read()
    hides = lambda: sum("set_cursor(" in l and "nil" in l for l in log().splitlines())
    clicks = lambda: sum("wl_pointer" in l and "button(" in l for l in log().splitlines())
    ev("m 640 100"); n = hides(); d.chord(); time.sleep(.5); check("opening hides the cursor away from the keyboard", hides() > n, True)
    c = clicks(); ev("m 700 200", "d", "u"); check("a real mouse gets it back and clicks", clicks() - c, 0)
    n = hides(); d.left(0, 0); d.left(.5, 0); time.sleep(.5); check("a trackpad hides it again", hides() > n, True); d.left()
    n = hides(); d.chord(); ev("m 640 120"); check("closed: nothing is hidden", hides() - n, 0)
    ptr.stdin.close(); ptr.wait(3); d.close()

def test_stuck_controller():
    """KDE is frozen while it waits for us to end, so a controller that does not answer must not matter."""
    d = Desk(); d.chord(); check("open before the controller hangs", d.visible(), True)
    os.unlink(P("reports")); os.mkfifo(P("reports")) # nobody reads: the next command never returns
    time.sleep(1.5)
    d.proc.send_signal(signal.SIGTERM); t = time.time()
    try: code = d.proc.wait(5)
    except subprocess.TimeoutExpired: code = "still there"; d.proc.kill()
    check("ends all the same", (code, time.time() - t < 1.5), (0, True))
    r = os.open(P("reports"), os.O_RDONLY | os.O_NONBLOCK); os.close(r)
    d.sway.terminate(); d.sway.wait(5); os.close(d.hid); os.unlink(P("reports"))

    d = Desk(); d.chord()
    os.unlink(P("reports")); os.mkfifo(P("reports")); t = time.time()
    d.proc.send_signal(signal.SIGTERM)
    try: code = d.proc.wait(5)
    except subprocess.TimeoutExpired: code = "still there"; d.proc.kill()
    check("ends before the controller is back to normal", (code, time.time() - t < .6), (0, True))
    r = os.open(P("reports"), os.O_RDONLY); got = b""; end = time.time() + 2
    while b"8e00" not in got and time.time() < end: got += os.read(r, 4096)
    check("which still happens", got.split()[-1:], [b"8e00"]); os.close(r)
    d.sway.terminate(); d.sway.wait(5); os.close(d.hid); os.unlink(P("reports"))

def test_mouse_and_position():
    env["WAYLAND_DEBUG"] = "client"; d = Desk(config="grips=0\nhaptics=0\n"); del env["WAYLAND_DEBUG"]; d.chord()
    top = 800 - 239
    ptr = subprocess.Popen([POINTER], env=env | {"WAYLAND_DISPLAY": d.env["WAYLAND_DISPLAY"]}, stdin=subprocess.PIPE, text=True); time.sleep(.2)
    def ev(line): ptr.stdin.write(line + "\n"); ptr.stdin.flush(); time.sleep(.08)
    def click(x, y): ev(f"m {x} {top + y}"); ev("d"); ev("u")
    click(KX["a"], ROW[2]); check("mouse click", d.keys(), "a")
    click(1010, ROW[4]); check("arrow key", d.keys(), "Right")
    click(1130, ROW[4]); check("Paste sends Ctrl+V", d.keys(), "+Ctrl v -Ctrl")
    ev("m 640 50")
    top_ = lambda: d.pixel(KX["a"], top + ROW[2] - 14) # a corner of the key, clear of the letter
    plain = top_(); d.chord(); ev(f"m {KX['a']} {top + ROW[2]}"); d.chord()
    # headless pictures never contain a cursor, so look at what was asked of the desktop
    def cursor():
        q = [l for l in open(P("log")) if "set_cursor(" in l or "set_shape(" in l]
        return q and ("hidden" if ", nil," in q[-1] else "shown")
    check("opening under a parked cursor lights no key", top_(), plain)
    check("and hides the cursor", cursor(), "hidden")
    ev(f"m {KX['a'] + 6} {top + ROW[2]}"); check("moving the mouse brings both back", (top_() != plain, cursor()), (True, "shown"))
    d.left(0, 0); d.left(.5, .5); check("a trackpad puts them away again", (top_(), cursor()), (plain, "hidden")); d.left()
    ev("m 640 50")
    d.tap("L4"); check("grips can be turned off", d.keys(), "")
    d.tap("MENU"); time.sleep(.15); check("menu button moves it to the top", (d.pixel(3, 3) != "3a6ea5", d.visible()), (True, False))
    ptr.stdin.close(); ptr.wait(3)
    check("haptics can be turned off", any(r.startswith("8f") for r in d.reports()), False)
    d.close()

def test_dead_trackpads():
    """Another program switched the trackpads' mouse off, as System Settings does through SDL.
    Not at the same time as tests/kde.py: that opens the real System Settings, which counts."""
    d = Desk(); given = lambda: d.reports().count("8500")
    def rub(sec, mouse, far=.5):
        n = given(); steps = int(sec / .02)
        for i in range(steps):
            d.r = (far * i / steps, .1 + .01 * (i % 2)); d.send(settle=.02)
            if mouse: os.write(d.mouse, b"\0\1\0\0")
        d.right(); return given() - n
    def program(name, flags):
        shutil.copy("/bin/sleep", P(name)); fd = os.open(P("hid"), flags)
        p = subprocess.Popen([P(name), "30"], pass_fds=[fd]); os.close(fd); return p
    def scroll(sec, mouse, far=.9):
        n = given(); steps = int(sec / .02)
        for i in range(steps):
            d.l = (.1, far * i / steps); d.send(settle=.02)
            if mouse and i % 5 == 0: os.write(d.mouse, b"\0\0\0\1")
        d.left(); return given() - n
    check("nothing is sent without System Settings, whatever the thumbs do", (rub(.8, False), scroll(.8, False), rub(1, True), scroll(1, True), d.reports()), (0, 0, 0, 0, []))
    p = program("systemsettings", os.O_RDWR)
    check("System Settings open: trackpads that work are left alone", (rub(1, True), scroll(1, True)), (0, 0))
    check("a resting thumb is left alone", rub(1, False, far=.02), 0)
    check("dead trackpads are switched on again", rub(.8, False), 1)
    check("both settings are restored", d.reports()[-2:], ["8500", "8e00"])
    check("and it is noted who did it", open(P("thumbdeck.state")).read().strip(), "hidden 0, revived 1, left off 0, last taken by systemsettings")
    time.sleep(1); check("dead scrolling too", scroll(.8, False), 1); p.kill(); p.wait()
    time.sleep(1); check("also just after Settings was closed", rub(.8, False), 1)
    time.sleep(1); p = program("some-game", os.O_RDWR)
    check("a game keeps the controller", rub(.8, False), 0); p.kill(); p.wait()
    time.sleep(1); p = program("just-reads", os.O_RDONLY | os.O_NONBLOCK)
    check("a program that only reads does not count", rub(.8, False), 1); p.kill(); p.wait()
    d.chord(); time.sleep(1); n = d.reports().count("8e00"); rub(.8, False)
    check("not while the keyboard is open", d.reports().count("8e00") - n, 0)
    d.tap("B"); d.keys(); check("nothing was typed", d.close(), 0)

def test_czech():
    d = Desk("us,cz", group=1); d.chord(); d.shot("cz")
    d.left(*L(KX["1"], ROW[0])); d.tap("LCLICK"); check("key codes stay physical", d.keys(), "1")
    d.close()

def test_accents():
    """No KDE text field here: only what the layout can type, directly or with its accent keys."""
    d = Desk("de"); d.chord()
    d.right(*R(685, ROW[3])); d.down("RCLICK"); time.sleep(.6); d.shot("accents-de"); d.right(-1, 0); d.up("RCLICK")
    check("slide to the last one: accent key (dot below), then the letter", d.keys(), "+AltGr j -AltGr n")
    d.right(*R(685, ROW[3])); d.down("RCLICK"); time.sleep(.6); d.up("RCLICK"); check("no slide: the letter itself", d.keys(), "n")
    d.close(); d = Desk("us"); d.chord()
    d.right(*R(685, ROW[3])); d.down("RCLICK"); time.sleep(.6); d.shot("accents-us"); d.right(-1, 0); d.up("RCLICK")
    check("a layout without accent keys offers none", d.keys(), "+Shift n -Shift"); d.close()
    d = Desk("us", variant="dvorak"); d.chord(); d.left(); d.right(*R(1130, ROW[4])); d.tap("RCLICK")
    check("Paste finds V on Dvorak", d.keys(), "+Ctrl . -Ctrl"); d.close()

PAD = dict(SOUTH=0x130, EAST=0x131, NORTH=0x133, WEST=0x134, SELECT=0x13a, START=0x13b, GUIDE=0x13c, LS=0x13d, RS=0x13e, LB=0x136, RB=0x137)
def test_gamepad():
    d = Desk(pad=1)
    d.pad("SOUTH", "NORTH", "EAST"); check("xbox: nothing happens while hidden", (d.keys(), d.visible()), ("", False))
    d.pad_chord(); check("xbox: Xbox button + X opens", (d.visible(), d.keys()), (True, "")); d.shot("pad-xbox")
    d.pad("SOUTH"); d.pad("SOUTH"); check("xbox: A shows the highlight, then types", d.keys(), "g")
    d.axis(16, 1); d.axis(16, 0); d.pad("SOUTH"); check("xbox: d-pad moves right", d.keys(), "h")
    d.axis(17, -1); d.axis(17, 0); d.pad("SOUTH"); check("xbox: d-pad moves up", d.keys() in ("y", "u"), True)
    d.axis(17, 1); d.axis(17, 0); d.axis(16, -1); d.axis(16, 0); d.pad("SOUTH"); check("xbox: d-pad moves down and left", d.keys() in ("g", "f"), True)
    d.pad("RS", "LB", "SELECT")
    check("xbox: spare buttons do nothing", d.keys(), "")
    d.pad("NORTH"); d.pad("WEST"); check("xbox: X Backspace, Y Space", d.keys(), "Bksp Space")
    d.axis(5, 255); d.axis(5, 0); check("xbox: RT is Enter", d.keys(), "Enter")
    d.axis(2, 255); d.pad("SOUTH"); d.axis(2, 0); d.pad("SOUTH"); k = d.keys().split()
    check("xbox: LT is Shift only while held", len(k) == 4 and k == ["+Shift", k[3], "-Shift", k[3]], True)
    d.pad("LS"); d.pad("LS"); check("xbox: LS is Caps Lock", d.keys().replace("+", ""), "Caps Caps")
    d.ev((1, PAD["SOUTH"], 1)); time.sleep(.6); d.ev((1, PAD["SOUTH"], 0)); d.keys()
    d.pad("START"); check("xbox: Menu moves to the top", (d.pixel(3, 3) != "3a6ea5", d.visible()), (True, False)); d.pad("START")
    d.ev((1, PAD["EAST"], 1)); d.ev((1, PAD["EAST"], 0)); check("xbox: B closes", d.visible(), False)
    d.keys(); d.pad("SOUTH"); check("xbox: typing stops once closed", d.keys(), "")
    d.pad_chord(); time.sleep(.6); check("xbox: opens again", d.visible(), True)
    d.pad_chord(); check("xbox: same buttons close", d.visible(), False)
    open(P("steam"), "w").close(); time.sleep(.5); d.pad_chord(); check("xbox: stays away while Steam runs", d.visible(), False)
    os.read(d.hid, 65536) # a real gamepad does not store what nobody reads
    os.unlink(P("steam")); time.sleep(.5); d.pad_chord(); check("xbox: back after Steam", d.visible(), True)
    d.close()
    d = Desk(pad=2)
    d.ev((1, PAD["GUIDE"], 1)); d.pad("WEST"); d.ev((1, PAD["GUIDE"], 0)); time.sleep(.15)
    check("playstation: PS + square opens", d.visible(), True); d.shot("pad-sony")
    d.pad("WEST"); d.pad("NORTH"); check("playstation: square Backspace, triangle Space", d.keys(), "Bksp Space"); d.close()

def test_sticks():
    LEFT = ["` 1 2 3 4 5 6", "Tab q w e r t y", "Caps a s d f g", "Shift z x c v b"]
    RIGHT = ["7 8 9 0 - = Bksp", "u i o p [ ] \\", "h j k l ; ' Enter", "n m , . / Shift"]
    d = Desk(pad=1); d.pad_chord(); d.keys()
    def stick(i, x, y):
        v = lambda a: int(max(-1, min(1, a)) * 32767)
        d.ev((3, 3 * i, v(x)), (3, 3 * i + 1, v(-y)))
    def point(name, off=0): # the stick's way: a tenth of a half for the outer key, an eighth for the inner one
        for i, rows in enumerate((LEFT, RIGHT)):
            for row, keys in enumerate(rows):
                keys = keys.split()
                if name not in keys or name == "Shift": continue
                n = keys.index(name); last = len(keys) - 1; out, inn = (0, last) if i == 0 else (last, 0)
                ways = [.1 if k == out else .25 if k == inn else 1.65 / (last - 1) for k in range(last + 1)]
                x = -1 + sum(ways[:n]) + ways[n] * (.5 + off); y = 1 - 2 * ROW[row] / 239
                m = max(abs(x), abs(y)); r = m / max(1e-9, (x * x + y * y) ** .5)
                r = r if r * (x * x + y * y) ** .5 / 1.04 > .1 else 1.04
                stick(i, x * r / 1.04, y * r / 1.04); return i
    def rt(v=255): d.axis(5, v)
    def lt(v=255): d.axis(2, v)
    def rts(): rt(); rt(0)
    def lts(): lt(); lt(0)
    def press(i): (rts if i else lts)()
    def home(): stick(0, 0, 0); stick(1, 0, 0); d.pad("SELECT"); d.keys() # any button ends the resting
    point("w"); point("p"); d.shot("pad-sticks"); lts(); rts(); lts()
    check("sticks: each has its cursor, its trigger presses the key", d.keys(), "w p w")
    got = []
    for rows in (LEFT, RIGHT):
        for row in rows:
            for k in row.split():
                if k in ("Shift", "Caps"): continue
                press(point(k)); got.append((k, d.keys()))
    check("sticks: every key is reached, by one of them", [g for g in got if g[0] != g[1]], [])
    home(); stick(0, 1, -.005); lts(); stick(1, -1, -.005); rts(); check("sticks: they meet in the middle", d.keys(), "g h")
    stick(0, 1, -1); lts(); stick(1, -1, -1); rts(); check("sticks: both reach the space bar", d.keys(), "Space Space")
    home(); point("w"); d.pad("SOUTH"); check("sticks: A presses the left one's key", d.keys(), "w")
    stick(0, 0, 0); point("p"); stick(1, 0, 0); time.sleep(1.2); lts(); rts(); lts(); check("sticks: let go, they rest on D and L", d.keys(), "d l d")
    time.sleep(1.4)
    time.sleep(1); rts(); lts(); d.pad("SOUTH"); check("sticks: then RT is Enter and LT Shift", d.keys().split()[0], "Enter")
    for b, want in (("NORTH", "Bksp"), ("WEST", "Space")):
        point("w"); lts(); stick(0, 0, 0); point("o"); rts(); stick(1, 0, 0); d.keys(); d.pad(b); rts()
        check(f"sticks: {want} ends the resting", d.keys(), want + " Enter")
    point("w"); lts(); stick(0, 0, 0); d.keys(); d.pad("SOUTH"); check("sticks: A too, and shows the last key", d.keys(), ""); d.pad("SOUTH"); check("sticks: then types it", d.keys(), "w")
    point("w"); lts(); stick(0, 0, 0); d.axis(16, 1); d.axis(16, 0); d.axis(16, 1); d.axis(16, 0); d.keys(); d.pad("SOUTH"); check("sticks: the D-pad too, and goes on from there", d.keys(), "e")
    point("t"); d.pad("NORTH"); d.keys(); lts(); check("sticks: a stick that points somewhere stays", d.keys(), "t"); home()
    stick(0, .14, .12); stick(0, .3, 0); stick(0, .14, .05); time.sleep(2.3); d.keys(); rts(); lts(); d.pad("SOUTH")
    check("sticks: two seconds also when it stops beside the middle", d.keys().split()[0], "Enter"); home()
    point("e", .4); lts(); a = d.keys()
    for i in range(12): point("e", .45 if i % 2 else .55)
    lts(); point("r", -.47); lts(); check("sticks: trembling at an edge stays on one key", set(d.keys().split()), {a}); home()
    point("t"); lt(); stick(0, 0, 0); lt(0); check("sticks: letting go while pressing types once", len(d.keys().split()), 1); home()
    stick(0, .06, .05); rts(); check("sticks: a worn stick at rest is ignored", d.keys(), "Enter")
    # the D-pad wins over a stick that has not come to rest
    point("w"); d.axis(16, 1); d.axis(16, 0); rts(); d.pad("SOUTH"); check("sticks: the D-pad takes over from the cursor", d.keys(), "Enter e")
    point("w", .2); d.pad("SOUTH"); check("sticks: and the stick stays out of it", d.keys(), "e")
    point("a"); lts(); check("sticks: until it is moved", d.keys(), "a"); home()
    point("w"); d.pad("EAST"); check("sticks: B closes", d.visible(), False); d.close()
    d = Desk(pad=1, config="sticks=0\n"); d.pad_chord(); d.keys()
    d.axis(0, 32767); d.axis(0, 0); d.axis(0, 32767); d.axis(0, 0); d.pad("SOUTH"); check("sticks=0: left stick moves the highlight", d.keys(), "h")
    d.axis(3, 32767); d.axis(5, 255); d.axis(5, 0); d.axis(3, 0); check("sticks=0: right stick does nothing", d.keys(), "Enter"); d.close()
    d = Desk(layout="de", pad=1); d.pad_chord(); d.keys(); found = []
    for i in (0, 1):
        for n in range(-24, 25):
            x, y = n / 24, -.4; m = max(abs(x), abs(y)); r = m / (x * x + y * y) ** .5; stick(i, x * r, y * r); (rts if i else lts)()
        found.append(set(d.keys().replace("+", "").replace("-Shift", "").split()) - {"Shift"})
    check("sticks: a German row, with its extra key, is shared too", (found[0] | found[1], found[0] & found[1]), (set("zxcvbnm,./") | {"86"}, set())); d.close()

def test_desktop_row():
    """The other bottom row: real Ctrl, Super and Alt, Fn instead of Paste, and a globe to hold."""
    os.makedirs(P("bin"), exist_ok=True); open(P("bin/plasma-emojier"), "w").write(f'#!/bin/sh\necho x >> "{P("emoji")}"\n'); os.chmod(P("bin/plasma-emojier"), 0o755)
    env["PATH"] = P("bin") + ":" + os.environ["PATH"]; env["THUMBDECK_TEST_WINDOW"] = P("window")
    emoji = lambda: (time.sleep(.3), len(open(P("emoji")).read().split()) if os.path.exists(P("emoji")) else 0)[1]
    gone = lambda: not os.path.exists(P("window")) # only our own: another test may have one open
    CTRL, SUPER, ALT, GLOBE, LEFT_KEY, RIGHT_KEY, FN = 51, 162, 269, 368, 911, 1015, 1120
    def lp(x, row, hold=0, to=None):
        d.left(*L(x, ROW[row])); d.down("LCLICK"); time.sleep(hold)
        if to: d.left(*L(to, ROW[row])); time.sleep(.1); d.shot("desktop-globe")
        d.up("LCLICK"); d.left()
    def rp(x, row, hold=0): d.right(*R(x, ROW[row])); d.down("RCLICK"); time.sleep(hold); d.up("RCLICK"); d.right()
    d = Desk(config="bottom_row = desktop\n"); d.chord(); d.shot("desktop"); d.keys()
    lp(CTRL, 4); d.shot("desktop-ctrl"); lp(KX["q"], 1); lp(KX["q"], 1); check("desktop row: a press is Ctrl for one key", d.keys(), "+Ctrl q -Ctrl q")
    lp(SUPER, 4); rp(KX["l"], 2); lp(ALT, 4); lp(50, 1); check("desktop row: Super and Alt", d.keys(), "+Meta l -Meta +Alt Tab -Alt")
    lp(CTRL, 4); lp(CTRL, 4); lp(KX["q"], 1); lp(KX["w"], 1); lp(CTRL, 4); lp(KX["q"], 1); check("desktop row: twice locks, a third time is off", d.keys(), "+Ctrl q w -Ctrl q")
    d.left(*L(CTRL, ROW[4])); d.down("LCLICK"); rp(KX["l"], 2); rp(KX["p"], 1); d.up("LCLICK"); d.left(); rp(KX["l"], 2)
    check("desktop row: held, it is for as long as that", d.keys(), "+Ctrl l -Ctrl +Ctrl p -Ctrl l")
    for on in 1, 2: # for the next key, or locked
        for _ in range(on): lp(CTRL, 4)
        d.left(*L(CTRL, ROW[4])); d.down("LCLICK"); rp(KX["l"], 2); d.up("LCLICK"); d.left(); rp(KX["p"], 1); check("desktop row: held while it is " + ("on" if on == 1 else "locked") + ", it is off afterwards", d.keys(), "+Ctrl l -Ctrl p")
    lp(CTRL, 4, .6); lp(KX["q"], 1); check("desktop row: a long press alone is still for the next key", d.keys(), "+Ctrl q -Ctrl")
    d.down("L4"); rp(KX["l"], 2); d.up("L4"); check("desktop row: back buttons as before", d.keys(), "+Ctrl l -Ctrl")
    rp(FN, 4); d.shot("desktop-fn"); lp(KX["1"], 0); rp(LEFT_KEY, 4); rp(RIGHT_KEY, 4); lp(ALT, 4); lp(385, 0); rp(FN, 4); lp(KX["1"], 0)
    check("desktop row: Fn with a plain press, and out again", d.keys(), "F1 Left Menu +Alt F4 -Alt 1")
    lp(60, 3); d.shot("desktop-shift"); rp(FN, 4); lp(KX["q"], 1); check("desktop row: Shift + Fn pastes", d.keys(), "+Ctrl v -Ctrl q")
    lp(GLOBE, 4); check("desktop row: a tap on the globe opens nothing", (d.keys(), emoji(), gone()), ("", 0, True))
    lp(GLOBE, 4, .6); check("desktop row: holding it and letting go is emoji", (d.keys(), emoji(), gone()), ("", 1, True))
    d.tap("RIGHT"); d.tap("DOWN", "DOWN"); d.shot("desktop-dpad")
    for _ in range(12): d.tap("LEFT")
    for _ in range(4): d.tap("RIGHT")
    d.down("A"); time.sleep(.1); d.up("A"); check("desktop row: the D-pad walks over all of it, to the space bar", d.keys(), "Space")
    d.tap("LEFT"); d.down("A"); time.sleep(.6); d.up("A"); check("desktop row: and holds the globe too", (d.keys(), emoji()), ("", 2))
    lp(GLOBE, 4, .6, 480); d.wait(lambda: os.path.exists(P("window")) and len(open(P("window")).read().splitlines()) > 2); check("desktop row: slid to the cogwheel it is the settings", (d.keys(), emoji(), gone()), ("", 2, False))
    d.close()
    d = Desk(config="bottom_row = desktop\nsize = standard\n", layout="cz"); d.chord(); d.down("L5"); d.shot("desktop-standard"); d.up("L5"); d.close()
    d = Desk(config="bottom_row = desktop\n", layout="us"); d.chord(); d.keys()
    for _ in range(2): d.tap("DOWN")
    for _ in range(14): d.tap("LEFT")
    d.tap("RIGHT"); d.tap("A"); check("the D-pad passes the keys a layout does not have", d.keys() != "", True); d.close()
    del env["PATH"]; env["PATH"] = os.environ["PATH"]

def test_window_scaled():
    """At 170 % Pango once put lines twice as far apart, so that text fell out of its box."""
    d = Desk(size="1920x1200", scale="1.7", config="with_steam = 1\nsize = standard\n")
    w = subprocess.Popen([BIN, "window", "steam"], env=d.env | {"THUMBDECK_TEST_WINDOW": P("window")}); time.sleep(1.5)
    d.shot("window-scaled"); page = open(P("window")).readline().split()[1]
    im = Image.open(os.path.join(SHOTS, "window-scaled.png")).convert("L"); x0, y0 = (1920 - 960 * 1.7) / 2, (1200 - 650 * 1.7) / 2
    row = lambda y: max(im.crop((round(x0 + 45 * 1.7), round(y0 + y * 1.7), round(x0 + 250 * 1.7), round(y0 + y * 1.7) + 1)).tobytes())
    lit = [y for y in range(100, 155) if row(y) > 110]; gaps = [b - a for a, b in zip(lit, lit[1:]) if b - a > 4]
    check("scaled: the settings page", page, "4"); check("scaled: both lines are in the box, close together", (len(gaps), max(gaps) < 20, max(lit) < 150), (1, True, True))
    w.kill(); w.wait(); d.close()

def test_settings():
    """Shift + globe closes the keyboard and opens the window, which a gamepad and arrow keys can use too."""
    conf = lambda: open(P("cfg/thumbdeck/config")).read(); G = (158, ROW[4]); SH = (90, ROW[3])
    os.environ["THUMBDECK_TEST_WINDOW"] = env["THUMBDECK_TEST_WINDOW"] = P("window")
    def state():
        l = open(P("window")).readline().split(); return PAGES.get(int(l[1]), l[1]), int(l[2])
    PAGES = {0: "intro", 4: "settings", 6: "manage", 11: "themes", 12: "editor"}; gone = lambda: subprocess.run(["pgrep", "-f", "^thumbdeck settings now"], capture_output=True).returncode != 0
    def forget():
        if os.path.exists(P("window")): os.unlink(P("window"))
    def opened(): d.wait(lambda: os.path.exists(P("window")) and len(open(P("window")).read().splitlines()) > 2); time.sleep(.3); return state()[0]
    kbd = lambda: subprocess.Popen([ROOT + "/build/test-keyboard"], env=d.env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    LEFT, RIGHT, UP, DOWN, ENTER, ESC = 105, 106, 103, 108, 28, 1
    def press(*c):
        for x in c: k.stdin.write(f"{x}\n"); k.stdin.flush(); time.sleep(.1)
        return state()
    d = Desk(config="# mine\nhaptics = 3 \npad_scale = 1.0\nhaptics=1"); d.chord(); d.keys(); forget()
    def at(x, y): d.left(*L(x, y)); d.tap("LCLICK"); d.left()
    at(*SH); d.shot("us-shift"); at(*G); check("settings: Shift + globe opens the window at the themes", opened(), "themes"); d.shot("settings")
    check("settings: the keyboard closes and types nothing", (d.keys(), d.reports()[-2:]), ("", ["8500", "8e00"]))
    k = kbd(); k.stdout.readline(); time.sleep(.2)
    check("keys: no highlight at first", state()[1], 0); check("keys: the first press shows it, on the theme in use", press(RIGHT), ("themes", 50)); d.shot("settings-highlight")
    check("keys: then it moves", (press(RIGHT, RIGHT), press(DOWN), press(LEFT), press(UP)), (("themes", 52), ("themes", 57), ("themes", 56), ("themes", 51)))
    press(DOWN, ENTER); check("keys: Enter picks a theme, not saved yet", (state(), "theme" in conf()), (("themes", 56), False))
    check("keys: up to the hands, the custom ones and the tabs", (press(UP, UP)[1] in (40, 41, 42), press(RIGHT, RIGHT, RIGHT, RIGHT)[1], press(UP)[1]), (True, 65, 16))
    check("keys: the settings", press(ENTER), ("settings", 16)); seen = set()
    for c in (DOWN,) * 5: seen.add((press(c)[1] - 100) // 16)
    check("keys: each row can be reached", len(seen), 5); d.shot("settings-rows"); press(RIGHT, ENTER)
    check("keys: Esc does not lose the choices, it goes to Save", press(ESC), ("settings", 5)); k.stdin.write("28\n"); k.stdin.flush(); d.wait(gone)
    new = [l for l in conf().splitlines() if l.startswith("theme")]; check("keys: saved, the rest of the file is kept", (new, conf().startswith("# mine\nhaptics"), "pad_scale = 1.0" in conf()), (["theme_left = solarized", "theme_right = solarized"], True, True))
    d.chord(); check("settings: the keyboard has them at once", d.pixel(450, 800 - 239 + ROW[4] + 12), "002b36"); d.left(*L(KX["w"], ROW[1])); d.tap("LCLICK"); d.left(); check("settings: and types", d.keys(), "w")
    forget(); at(*SH); at(*G); opened(); was = conf(); k.stdin.write("1\n"); k.stdin.flush(); d.wait(gone); check("keys: Esc closes it when nothing changed", conf() == was, True)
    k.stdin.close(); k.wait(3); d.close()
    # the size and two themes, on the keyboard itself
    d = Desk(config="theme_left = system\ntheme_right = everforest\n"); d.chord(); d.left(*L(KX["w"], ROW[1])); d.right(*R(KX["p"], ROW[1])); d.shot("two-deck"); d.left(); d.right()
    check("two themes: each side has its own", [d.pixel(x, 800 - 239 + ROW[1] + 15) for x in (115, 750)], ["202326", "2d353b"]); d.close()
    d = Desk(config="size = standard\ntheme_left = abyss\ntheme_right = ember\n"); d.chord(); d.keys()
    big = lambda: (d.pixel(3, 443) != "3a6ea5", d.pixel(3, 438) == "3a6ea5"); check("standard: one and a half times as high", big(), (True, True)); d.shot("standard")
    at(KX["w"], ROW[1]); d.right(*R(KX["p"], ROW[1])); d.tap("RCLICK"); d.right(); check("standard: the trackpads reach the same keys", d.keys(), "w p")
    ptr = subprocess.Popen([POINTER], env=env | {"WAYLAND_DISPLAY": d.env["WAYLAND_DISPLAY"]}, stdin=subprocess.PIPE, text=True); time.sleep(.6)
    def click(x, row):
        for l in (f"m {x:.0f} {800 - 359 + 1.5 * ROW[row]:.0f}", "d", "u"): ptr.stdin.write(l + "\n"); ptr.stdin.flush(); time.sleep(.08)
    click(KX["a"], 2); click(KX["l"], 2); check("standard: and so does a mouse", d.keys(), "a l")
    open(P("cfg/thumbdeck/config"), "w").write("size = compact\n"); d.proc.send_signal(signal.SIGHUP); time.sleep(.3); check("size: new settings close it", d.pixel(3, 797), "3a6ea5")
    d.chord(); check("size: and it opens compact", (d.pixel(3, 443), d.pixel(3, 565) != "3a6ea5"), ("3a6ea5", True)); d.chord()
    open(P("cfg/thumbdeck/config"), "w").write("size = standard\n"); d.proc.send_signal(signal.SIGHUP); time.sleep(.3); d.chord(); d.tap("MENU"); time.sleep(.2); check("size: standard again, also at the top", (d.pixel(3, 355) != "3a6ea5", d.pixel(3, 362)), (True, "3a6ea5"))
    ptr.stdin.close(); ptr.wait(3); d.close()
    d = Desk(pad=1, config="theme_left = abyss\ntheme_right = ember\ntint_left = orange\nstick_rest = 0\n"); d.pad_chord(); d.keys()
    stk = lambda x, y: d.ev((3, 0, int(x * 32767)), (3, 1, int(-y * 32767)))
    stk(-.4, .4); stk(0, 0); d.pad("SOUTH"); d.axis(2, 255); d.pad("SOUTH"); d.axis(2, 0); check("settings: no resting, LT is Shift at once", d.keys()[:6], "+Shift")
    stk(-.4, .4); d.ev((3, 3, 20000), (3, 4, -10000)); d.shot("two-pad"); edge = [d.pixel(x, 800 - 239 + ROW[r] + 18) for r, x in ((0, 570), (0, 600), (1, 625), (1, 655), (2, 565), (2, 595), (3, 625), (3, 655))]; check("two themes: a clear border between the sticks", edge, ["0a1420", "1c1513"] * 4)
    d.close(); env.pop("THUMBDECK_TEST_WINDOW"); os.environ.pop("THUMBDECK_TEST_WINDOW")

def test_window_pad():
    """The window with an ordinary gamepad: every page, and the color editor."""
    d = Desk(config="theme_left = abyss\ntheme_right = abyss\n"); conf = P("cfg/thumbdeck/config"); os.mkfifo(P("wpad")); f = os.open(P("wpad"), os.O_RDWR)
    e = env | dict(WAYLAND_DISPLAY=d.env["WAYLAND_DISPLAY"], THUMBDECK_TEST_WINDOW=P("window"), THUMBDECK_TEST_PAD=P("wpad"), THUMBDECK_TEST_PAD_KIND="1")
    def state(): l = open(P("window")).readline().split(); return int(l[1]), int(l[2])
    def start(*a):
        if os.path.exists(P("window")): os.unlink(P("window"))
        w = subprocess.Popen([BIN, *a], env=e); d.wait(lambda: os.path.exists(P("window")) and len(open(P("window")).read().splitlines()) > 2); time.sleep(.3); return w
    def ev(*x): os.write(f, b"".join(struct.pack("<qqHHi", 0, 0, *i) for i in (*x, (0, 0, 0)))); time.sleep(.07)
    def pad(s, n=1): # l r u d, A, B
        for c in s * n:
            if c in "lrud": a, v = {"l": (16, -1), "r": (16, 1), "u": (17, -1), "d": (17, 1)}[c]; ev((3, a, v)); ev((3, a, 0))
            else: ev((1, PAD["SOUTH" if c == "A" else "EAST"], 1)); ev((1, PAD["SOUTH" if c == "A" else "EAST"], 0))
        return state()
    w = start("window"); check("pad: A first shows the highlight, on Next", pad("A"), (0, 1)); check("pad: A goes on, B back", (pad("A")[0], pad("B")[0]), (1, 0)); pad("B"); check("pad: B closes the introduction", w.wait(3), 0)
    w = start("settings", "now"); check("pad: starts at the themes", state(), (11, 0)); ev((3, 0, 30000)); ev((3, 0, 0)); check("pad: the stick works too, on the theme in use", state(), (11, 53))
    ev((3, 0, 30000)); time.sleep(.9); ev((3, 0, 0)); check("pad: holding it goes on to the end of the row", state(), (11, 54))
    check("pad: to an empty custom theme", pad("u")[1] in (64, 65), True); pad("A"); check("pad: A makes it", state()[0], 12); d.shot("pad-editor")
    for _ in range(12):
        if state()[1] in (88, 89): break
        pad("l")
    pad("l", 3); at = state()[1]; check("pad: to the color square", at, 88)
    before = d.pixel(160 + 24 + 100, 75 + 62 + 250); pad("A"); ev((3, 17, -1)); time.sleep(1.4); ev((3, 17, 0)); d.shot("pad-color"); check("pad: A, then the D-pad changes the color", (state(), d.pixel(160 + 24 + 100, 75 + 62 + 250) != before), ((12, 88), True))
    pad("A"); pad("r"); check("pad: A ends that", state(), (12, 89)); pad("A"); pad("d", 3); pad("B"); check("pad: B too, on the bar", state(), (12, 89)); check("pad: B then goes back to the themes", pad("B")[0], 11)
    check("pad: B does not lose the changes", (pad("B"), pad("B"), "custom" in open(conf).read()), ((11, 5), (11, 5), False)); pad("l"); check("pad: Keep is next to it", state(), (11, 6)); pad("A"); check("pad: and forgets them", (w.wait(3), "custom" in open(conf).read()), (0, False))
    bump = lambda n: (ev((1, PAD[n], 1)), ev((1, PAD[n], 0)), state())[2]
    w = start("settings", "now"); d.shot("pad-tabs"); check("bumpers: RB and LB change the page, without a highlight", (bump("RB"), bump("RB"), bump("LB"), bump("LB")), ((4, 0), (4, 0), (11, 0), (11, 0)))
    pad("r"); check("bumpers: the highlight finds its place", (bump("RB"), bump("LB")), ((4, 180), (11, 53))); pad("B"); w.wait(3)
    os.mkfifo(P("whid")); h = os.open(P("whid"), os.O_RDWR)
    def deck(*b): os.write(h, (bytes([1, 0, 9, 60]) + struct.pack("<IQ", 0, sum(1 << BITS[x] for x in b))).ljust(64, b"\0")); time.sleep(.08); return state()
    pad_path = e.pop("THUMBDECK_TEST_PAD"); e["THUMBDECK_TEST_PAD"] = P("nopad"); e["THUMBDECK_TEST_WINDOW_HID"] = P("whid")
    w = start("settings", "now"); d.shot("deck-tabs"); deck("R1"); check("bumpers: the Deck's, held since before does not count", state()[0], 11); deck(); check("bumpers: the Deck's R1 and L1", (deck("R1")[0], deck()[0], deck("L1")[0]), (4, 4, 11)); deck()
    w.terminate(); w.wait(); os.close(h); e["THUMBDECK_TEST_PAD"] = pad_path; e.pop("THUMBDECK_TEST_WINDOW_HID")
    w = start("window", "manage", "0.17.1"); check("bumpers: nothing on other pages", bump("RB")[0], 6); pad("d"); check("pad: the main page, B from a question", (pad("dr")[1], pad("A")[0], pad("B")[0]), (9, 8, 6)); pad("B"); check("pad: B closes", w.wait(3), 0)
    # not while another window is in front
    w = start("settings", "now"); pad("r"); was = state(); o = subprocess.Popen([BIN, "window"], env=e | dict(THUMBDECK_TEST_WINDOW=P("other"), THUMBDECK_TEST_PAD=P("nopad"))); time.sleep(.8); pad("rr"); check("pad: nothing while another window is in front", state(), was)
    o.terminate(); o.wait(); w.terminate(); w.wait(); os.close(f); check("pad: the keyboard did not notice", (d.keys(), d.visible()), ("", False)); d.close()

def test_themes():
    top = 800 - 239
    import re
    lum = lambda c: sum(k * (v / 12.92 if v <= .03928 else ((v + .055) / 1.055) ** 2.4) for k, v in zip((.2126, .7152, .0722), ((c >> s & 255) / 255 for s in (16, 8, 0))))
    con = lambda a, b: (max(lum(a), lum(b)) + .05) / (min(lum(a), lum(b)) + .05); mix = lambda a, b, t: sum(round((a >> s & 255) * (1 - t) + (b >> s & 255) * t) << s for s in (16, 8, 0))
    T_ = {n: [int(x, 16) for x in c.split(", ")] for n, c in re.findall(r'"(\w+)", "[^"]*", \{(0x.*?)\}\}', open(ROOT + "/src/themes.h").read())}
    check("themes: nine with colors of their own", len(T_), 9)
    check("themes: letters are easy to read", [n for n, c in T_.items() if min(con(c[3], c[1]), con(c[3], c[2])) < 7], []); check("themes: the small hints can be read", [n for n, c in T_.items() if con(mix(c[1], c[3], .8), c[1]) < 4.3], [])
    d = Desk(); d.chord(); d.keys(); hx = lambda c: f"{c:06x}"
    def at(x, y): d.left(*L(x, y)); d.tap("LCLICK"); d.left()
    key = lambda: (d.pixel(3, top + 1), d.pixel(700, top + ROW[4] + 12)) # between the keys, and the space bar
    look = lambda n: (hx(T_[n][0]), hx(T_[n][1]))
    check("themes: Steam's look to begin with", key(), look("steam")); d.close(); d = Desk(config="theme_left = black\ntheme_right = black\n"); d.chord(); check("themes: Black", key(), look("black")); d.shot("theme-black"); d.close()
    d = Desk(config="theme = gruvbox\n"); d.chord(); check("themes: the setting of 0.14 still counts", key(), look("gruvbox")); d.close()
    d = Desk(config="theme_right = ember\n"); d.chord(); at2 = lambda x: d.pixel(x, top + ROW[4] + 12); mid = at2(640); check("two themes: trackpads, they fade into each other", (at2(450), at2(735), mid not in ("0e141b", "1c1513")), ("0e141b", "1c1513", True)); d.close()
    # KDE's colors: a scheme that is only named, then an accent, a light one, and nonsense
    os.makedirs(P(".local/share/color-schemes"), exist_ok=True); g = P("cfg/kdeglobals")
    scheme = lambda n, w, v, t: open(P(f".local/share/color-schemes/{n}.colors"), "w").write(f"[Colors:Window]\nBackgroundNormal={w}\nForegroundNormal={t}\n\n[Colors:Window][Inactive]\nBackgroundNormal=1,2,3\n[Colors:View]\nBackgroundNormal={v}\n[Colors:Selection]\nBackgroundNormal=200,0,0\n")
    scheme("Mine", "40,30,20", "10,5,0", "250,250,250"); scheme("Light", "239,240,241", "255,255,255", "35,38,41")
    d = Desk(config="theme = system\n"); d.chord(); check("system: Breeze Dark when KDE says nothing", key()[1], "202326"); d.chord()
    caps = lambda: (d.tap("L3"), time.sleep(.3), d.pixel(5, top + 2 * 47 + 6), d.tap("L3"))[2]
    open(g, "w").write("[General]\nColorScheme=Mine\n"); d.chord(); check("system: KDE's scheme, at the next opening", (key()[1], caps()), ("281e14", "c80000")); d.chord()
    open(g, "w").write("[General]\nAccentColor=0,120,60\nColorScheme=Mine\n"); d.chord(); check("system: and its accent", caps(), "00783c"); d.chord()
    open(g, "w").write("[General]\nColorScheme=Light\n"); d.chord(); d.left(*L(KX["w"], ROW[1])); d.shot("theme-light"); check("system: a light one, the key pointed at is dark", (key()[1], d.pixel(round(KX["w"]) + 25, top + ROW[1] - 15)), ("eff0f1", "232629")); d.left(); d.chord()
    open(g, "w").write("[General]\nColorScheme=../Mine\n[Colors:Window]\nBackgroundNormal=x\n"); d.chord(); check("system: nonsense is ignored", key()[1], "202326"); d.close(); os.unlink(g)

def test_window():
    """The window of the AppImage. Its work is done by a pretend script."""
    A = dict(NEXT=1, BACK=2, CLOSE=3, INSTALL=4, SAVE=5, KEEP=6, KDE=7, LOOK=8, TO_REMOVE=9, SETTINGS=10, INTRO=11, HOME=12, UPDATE=13, REMOVE=14, T_THEMES=15, T_SETTINGS=16)
    PAGE = ["intro", "ways", "busy", "trouble", "settings", "ready", "manage", "update", "remove", "gone", "fetched", "themes", "editor"]; C = lambda s, n: 100 + s * 16 + n
    d = Desk(); conf = P("cfg/thumbdeck/config"); os.makedirs(P("bin"), exist_ok=True)
    def script(name, text): open(P(name), "w").write("#!/bin/bash\n" + text); os.chmod(P(name), 0o755)
    script("bin/systemsettings", f'echo "$@" >"{P("kdepage")}"\n')
    e = env | dict(WAYLAND_DISPLAY=d.env["WAYLAND_DISPLAY"], THUMBDECK_TEST_WINDOW=P("window"), THUMBDECK_SCRIPT=P("script"), PATH=P("bin") + ":" + os.environ["PATH"])
    ptr = subprocess.Popen([POINTER], env=e, stdin=subprocess.PIPE, text=True)
    def send(*l):
        for x in l: ptr.stdin.write(x + "\n"); ptr.stdin.flush(); time.sleep(.06)
    def page(): return PAGE[int(open(P("window")).readline().split()[1])]
    def click(a): # the window is in the middle of the screen
        at = {int(l.split()[0]): l.split()[1:] for l in open(P("window")).read().splitlines()[1:]}; x, y = at[a if isinstance(a, int) else A[a]]
        send(f"m {int(x) + 160} {int(y) + 75}", "d", "u")
    def go(a, wait=.25):
        click(a); time.sleep(wait); return page()
    def start(*a):
        if os.path.exists(P("window")): os.unlink(P("window"))
        w = subprocess.Popen([BIN, "window", *a], env=e)
        for _ in range(60):
            if os.path.exists(P("window")) and open(P("window")).read().count("\n") > ("now" not in a): break
            time.sleep(.05)
        time.sleep(.2); return w
    install = f'echo "$1" >>"{P("did")}"; sleep .4; cp "{ROOT}/packaging/config.example" "{conf}"\n'; did = lambda: open(P("did")).read().split()
    os.unlink(conf); script("script", install + 'echo "Installed version 1"\necho "PROBLEM: no permission"\necho "  do this"\necho "Last step: pick it"\n')
    w = start(); d.shot("window-intro"); check("window: starts with the introduction", page(), "intro")
    check("window: then the ways to use it", go("NEXT"), "ways"); d.shot("window-ways"); check("window: and back", (go("BACK"), go("NEXT")), ("intro", "ways"))
    check("window: nothing is installed before", os.path.exists(P("did")), False)
    check("window: installs", go("INSTALL", .1), "busy"); time.sleep(.7); d.shot("window-trouble"); check("window: shows what is missing", (page(), did()), ("trouble", ["--install-only"]))
    check("window: then the themes", go("SETTINGS"), "themes"); d.shot("window-themes"); K = lambda n: 50 + n; B, LH, RH = 40, 41, 42; kb = lambda: (d.pixel(455, 375), d.pixel(845, 262)); was = kb(); own = d.pixel(700, 90); go(K(2)); d.shot("window-black"); check("window: a card changes the preview, not the window", (was, kb(), d.pixel(700, 90)), (("0e141b", "0e141b"), ("000000", "000000"), own))
    go(LH); go(K(3)); go(RH); go(K(4)); d.shot("window-two"); check("window: a theme for each hand", kb(), ("0a1420", "1c1513")); check("window: Shift shows the highlight of each", (d.pixel(160 + 24 + 60, 75 + 318 - 62), d.pixel(160 + 936 - 60, 75 + 318 - 62)), ("1fd1c1", "ff8a4c")); go(B); go(K(8)); check("window: both again", kb(), ("282a36", "282a36")); go(RH); go(K(4))
    check("window: the other settings next", go("T_SETTINGS"), "settings"); d.shot("window-settings"); check("window: there and back", (go("T_THEMES"), go("T_SETTINGS")), ("themes", "settings")); orig = open(conf).read(); look = lambda x, y: d.pixel(x, y)
    spot = (160 + 24 + 100, 75 + 62 + 256 - 200); was = look(*spot); go(C(5, 1)); check("window: standard size shows in the preview", look(*spot) != was, True)
    bar = lambda: d.pixel(160 + 24 + 1, 75 + 62 + 40); plain = bar(); go(C(4, 2)); d.shot("window-steam-ours"); pads_ = bar(); go(C(4, 1)); d.shot("window-steam-side"); check("window: says what to expect next to Steam", (pads_, bar(), go(C(4, 0)), bar() == plain, plain != pads_), ("1a9fff", "1a9fff", "settings", True, True))
    go(C(6, 1)); d.shot("window-desktop"); go(C(5, 1)); d.shot("window-standard"); go(C(6, 0))
    go(C(3, 3)); d.shot("window-chosen")
    check("window: nothing is saved yet", open(conf).read(), orig)
    script("script", f'echo "$1" >>"{P("did")}"\n'); check("window: Save", (go("SAVE", .5), did()), ("ready", ["--install-only"])); d.shot("window-ready")
    new = open(conf).read(); check("window: only the choices changed in the file", [l for l in new.splitlines() if l not in orig.splitlines()], ["size = standard", "theme_left = dracula", "theme_right = ember", "haptics = 3"])
    go_end = lambda a: (click(a), w.wait(3))[1]
    check("window: opens KDE's page", (go_end("KDE"), time.sleep(.2), open(P("kdepage")).read().strip()), (0, None, "kcm_virtualkeyboard"))
    w = start("manage", "0.13.0"); d.shot("window-manage"); check("window: when installed", page(), "manage"); check("window: the introduction again", (go("INTRO"), go("NEXT"), go("HOME")), ("intro", "ways", "manage"))
    go("SETTINGS"); go(K(7)); go("T_SETTINGS"); go(C(5, 0)); go(C(3, 1)); check("window: Keep changes nothing", (go("KEEP"), open(conf).read() == new, len(did())), ("manage", True, 1))
    go("SETTINGS"); go("T_SETTINGS"); d.shot("window-kept"); go(C(2, 0)); check("window: saving from there", (go("SAVE", .5), "stick_rest = 0\n" in open(conf).read(), len(did())), ("manage", True, 1))
    # updates: nothing new, no internet, a new one
    script("script", "true\n"); check("window: no update", go("LOOK", .5), "manage"); d.shot("window-newest")
    script("script", "echo no internet; exit 1\n"); check("window: looking fails, and back", (go("LOOK", .5), go("HOME")), ("trouble", "manage"))
    script("script", f'echo "$1" >>"{P("did")}"; [ "$1" != --look ] || echo 99.1.0\n'); check("window: an update is offered", go("LOOK", .5), "update"); d.shot("window-available")
    check("window: Not now", (go("HOME"), did()[-1]), ("manage", "--look")); go("LOOK", .5); click("UPDATE"); check("window: fetched, so the new file takes over", (w.wait(3), did()[-1]), (12, "--fetch"))
    # opened with another version installed
    script("script", f'echo "$1" >>"{P("did")}"; echo "Installed"\n'); w = start("update", "0.12.0"); d.shot("window-update"); check("window: another version is installed", page(), "update")
    check("window: Remove asks first, Cancel goes back", (go("TO_REMOVE"), go("HOME"), did()[-1]), ("remove", "update", "--fetch"))
    check("window: updates, then offers introduction and settings", (go("UPDATE", .5), did()[-1], go("INTRO"), go("NEXT"), go("HOME"), go("SETTINGS"), go("KEEP")), ("manage", "--install-only", "intro", "ways", "manage", "themes", "manage")); d.shot("window-updated"); go_end("CLOSE")
    w = start("update", "0.12.0"); check("window: Not now just closes", go_end("CLOSE"), 0); w = start("update", "99.0.0"); d.shot("window-older"); go_end("CLOSE")
    script("script", f'echo "$1" >>"{P("did")}"; sleep 1; echo "PROBLEM: something"; echo "Last step: pick it"\n'); w = start("now", "0.12.0"); check("window: installs at once after a download", (page(), did()[-1]), ("busy", "--install-only"))
    d.msg('[title="Thumbdeck Keyboard"]', "kill"); time.sleep(1.2); check("window: closing waits for the work", (w.poll(), page()), (None, "trouble")); check("window: says that it is not picked yet", go("HOME"), "manage"); d.shot("window-unpicked")
    check("window: Remove", (go("TO_REMOVE"), go("REMOVE", 1.4), did()[-1]), ("remove", "gone", "--remove")); d.shot("window-gone"); check("window: ends", go_end("CLOSE"), 0)
    script("script", "echo disk full; exit 1\n"); w = start(); go("NEXT"); check("window: failing to install", go("INSTALL", .5), "trouble"); d.shot("window-failed"); check("window: ends there", go_end("CLOSE"), 0)
    w = start(); w.terminate(); w.wait(); check("window: without a desktop it says so", subprocess.run([BIN, "window"], env=e | {"WAYLAND_DISPLAY": "none"}).returncode, 3)
    check("window: the keyboard did not notice", (d.keys(), d.visible()), ("", False)); ptr.stdin.close(); ptr.wait(3); d.close()

def test_packaged():
    """Installed by the system: a settings window that leaves updating and removing to the package manager."""
    d = Desk(); shutil.rmtree(P("cfg/thumbdeck")); conf = P("cfg/thumbdeck/config"); kwinrc = P("cfg/kwinrc")
    e = env | dict(WAYLAND_DISPLAY=d.env["WAYLAND_DISPLAY"], THUMBDECK_TEST_WINDOW=P("window"), XDG_CURRENT_DESKTOP="KDE"); e.pop("THUMBDECK_SCRIPT", None)
    ptr = subprocess.Popen([POINTER], env=e, stdin=subprocess.PIPE, text=True)
    state = lambda: open(P("window")).read().splitlines(); widgets = lambda: {int(l.split()[0]): l.split()[1:] for l in state()[1:]}
    page = lambda: int(state()[0].split()[1])
    def go(a):
        x, y = widgets()[a]
        for l in (f"m {int(x) + 160} {int(y) + 75}", "d", "u"): ptr.stdin.write(l + "\n"); ptr.stdin.flush(); time.sleep(.06)
        time.sleep(.3)
    def start():
        if os.path.exists(P("window")): os.unlink(P("window"))
        w = subprocess.Popen([BIN, "settings"], env=e); d.wait(lambda: os.path.exists(P("window")) and len(state()) > 2); time.sleep(.2); return w
    w = start(); d.shot("packaged-first"); check("packaged: no update or remove, but the way to KDE's page", sorted(widgets()), [3, 7, 10, 11])
    go(11); d.shot("packaged-intro"); check("packaged: the introduction", page(), 0); go(1); go(12); check("packaged: and back", page(), 6)
    d.chord(); check("packaged: the keyboard is open, Steam's look", d.pixel(450, 800 - 239 + ROW[4] + 12), "0e141b"); d.chord(); pid = d.proc.pid
    go(10); go(40); go(53); go(5); check("packaged: saved, in a folder that was not there", (page(), sorted(open(conf).read().split("\n"))[1:]), (6, ["theme_left = abyss", "theme_right = abyss"]))
    time.sleep(.2); d.chord(); check("packaged: the running keyboard has it at once", (d.pixel(450, 800 - 239 + ROW[4] + 12), d.proc.poll(), d.proc.pid), ("0a1420", None, pid))
    d.shot("packaged-saved"); d.chord(); go(3); w.wait(3)
    open(kwinrc, "w").write("[Wayland]\nInputMethod[$e]=/usr/share/applications/thumbdeck-virtual-keyboard.desktop\n"); w = start(); check("packaged: picked in KDE", sorted(widgets()), [3, 10, 11]); d.shot("packaged-picked"); go(3); w.wait(3)
    os.unlink(kwinrc); d.proc.send_signal(signal.SIGTERM); d.proc.wait(3); w = start(); go(10); go(54); go(5); check("packaged: saving without a running keyboard", "theme_left = ember" in open(conf).read(), True); go(3); check("packaged: closes", w.wait(3), 0); d.sway.terminate(); d.sway.wait(5); os.close(d.hid); ptr.stdin.close(); ptr.wait(3)

def test_custom_themes():
    """The editor in the AppImage's window, with a stand-in for KDE's clipboard."""
    import threading
    from jeepney import DBusAddress, MessageType, new_method_call, new_method_return
    from jeepney.io.blocking import open_dbus_connection
    daemon = subprocess.Popen(["dbus-daemon", "--session", "--print-address", "--nofork"], stdout=subprocess.PIPE, text=True); addr = daemon.stdout.readline().strip(); clip = [""]
    bus = open_dbus_connection(addr); bus.send_and_get_reply(new_method_call(DBusAddress("/org/freedesktop/DBus", "org.freedesktop.DBus", "org.freedesktop.DBus"), "RequestName", "su", ("org.kde.klipper", 4)))
    def serve():
        while True:
            try: m = bus.receive()
            except Exception: return
            if m.header.message_type != MessageType.method_call: continue
            if m.body: clip[0] = m.body[0]; bus.send(new_method_return(m))
            else: bus.send(new_method_return(m, "s", (clip[0],)))
    threading.Thread(target=serve, daemon=True).start()
    d = Desk(config="theme_left = abyss\ntheme_right = ember\n"); conf = P("cfg/thumbdeck/config"); open(P("script"), "w").write("#!/bin/bash\ntrue\n"); os.chmod(P("script"), 0o755)
    e = env | dict(WAYLAND_DISPLAY=d.env["WAYLAND_DISPLAY"], THUMBDECK_TEST_WINDOW=P("window"), THUMBDECK_SCRIPT=P("script"), DBUS_SESSION_BUS_ADDRESS=addr)
    ptr = subprocess.Popen([POINTER], env=e, stdin=subprocess.PIPE, text=True)
    def send(*l):
        for x in l: ptr.stdin.write(x + "\n"); ptr.stdin.flush(); time.sleep(.06)
    state = lambda: open(P("window")).read().splitlines()
    page = lambda: {4: "settings", 6: "manage", 11: "themes", 12: "editor"}.get(int(state()[0].split()[1]))
    def at(a): x, y = {int(l.split()[0]): l.split()[1:] for l in state()[1:]}[a]; return int(x) + 160, int(y) + 75
    def go(a, wait=.25): send("m %d %d" % at(a), "d", "u"); time.sleep(wait); return page()
    def start():
        if os.path.exists(P("window")): os.unlink(P("window"))
        w = subprocess.Popen([BIN, "window", "manage", "0.13.0"], env=e); d.wait(lambda: os.path.exists(P("window")) and len(state()) > 3); time.sleep(.2); return w
    LEFT, RIGHT, EDIT, SW = 41, 42, 64, 70; _, ALL, _, ON, UNDO, CC, CT, PASTE, SQ, HUE, _, DONE = range(80, 92)
    def theme(): go(CT, .3); return clip[0].split(",")
    w = start(); go(10); go(LEFT); d.shot("custom-cards"); check("custom: a new one opens the editor", go(EDIT), "editor"); d.shot("custom-new")
    check("custom: it begins with the theme that was there", theme(), "10202e 0a1420 050b13 e6f4f7 1fd1c1 8fb0bd".split())
    go(SQ); t = theme(); x, y = at(SQ); check("custom: the middle of the square", (t[4], [0x3a < max(bytes.fromhex(c)) < 0xa0 for c in (t[1],)]), ("1fd1c1", [True])); check("custom: the other colors follow the keys", len(set(t)), 6)
    send(f"m {x} {y}", "d", f"m {x + 60} {y - 60}", f"m {x + 400} {y - 400}", "u"); t2 = theme(); check("custom: dragging beyond the corner ends there", max(bytes.fromhex(t2[1])), 255)
    go(SW + 4); hx, hy = at(HUE); send(f"m {hx} {hy}", "d", f"m {hx} {hy - 500}", "u"); t = theme(); check("custom: the top of the bar is red", (bytes.fromhex(t[4])[0] > bytes.fromhex(t[4])[1] == bytes.fromhex(t[4])[2], t[1]), (True, t2[1])); go(CC, .3); check("custom: copy one color", clip[0], "#" + t[4])
    clip[0] = " #ff00AA\n"; go(PASTE, .3); check("custom: paste one", theme()[4], "ff00aa"); clip[0] = "hello"; go(PASTE, .3); check("custom: anything else is refused", theme()[4], "ff00aa")
    go(UNDO); check("custom: undo", theme()[0], "10202e"); go(ON); go(ON); check("custom: start from another theme", theme()[1], "202326")
    clip[0] = "custom_2 = 101010,202020,303030,f0f0f0,00ff00,c0c0c0"; go(PASTE, .3); check("custom: paste a whole theme", theme(), "101010 202020 303030 f0f0f0 00ff00 c0c0c0".split())
    go(ALL); go(SW + 3); clip[0] = "282828"; go(PASTE, .3); d.shot("custom-hard"); t = theme(); check("custom: all colors, one at a time", t, "101010 202020 303030 282828 00ff00 c0c0c0".split()); clip[0] = "f0f0f0"; go(PASTE, .3)
    send(f"m {160 + 24 + 30} {75 + 62 + 256 - 51}", "d", "u"); time.sleep(.2); go(CC, .3); check("custom: a click on Shift in the preview chooses the highlight", clip[0], "#00ff00"); d.shot("custom-all")
    check("custom: done", (go(DONE), open(conf).read()), ("themes", "theme_left = abyss\ntheme_right = ember\n")); d.shot("custom-made"); go(RIGHT); go(EDIT + 1); clip[0] = "#402060"; go(PASTE, .3); d.shot("custom-two"); go(DONE)
    check("custom: save both", (go(5, .6), sorted(open(conf).read().splitlines())), ("manage", ["custom_1 = 101010,202020,303030,f0f0f0,00ff00,c0c0c0", next(l for l in open(conf).read().splitlines() if l.startswith("custom_2")), "theme_left = custom_1", "theme_right = custom_2"]))
    new = open(conf).read(); check("custom: from a theme, with its own keys", new.split("custom_2 = ")[1].split(",")[1:5:3], ["402060", "ff8a4c"])
    go(10); go(EDIT); go(ON); go(DONE); check("custom: Keep changes nothing", (go(6), open(conf).read() == new), ("manage", True)); go(10); go(EDIT); check("custom: and it is as before", theme()[1], "202020"); w.terminate(); w.wait(); daemon.kill(); d.close()
    d = Desk(config=new); d.chord(); d.keys(); row = 800 - 239 + ROW[4] + 12; check("custom: on the keyboard", (d.pixel(450, row), d.pixel(735, row)), ("202020", "402060")); d.shot("custom-keyboard"); d.close()
    clip[0] = ""; d = Desk(config="custom_1 = 101010,202020\ntheme_left = custom_1\n"); d.chord(); check("custom: a broken line does no harm", d.pixel(450, row), "0e141b"); d.close(); ptr.stdin.close(); ptr.wait(3)

def test_extra_keys():
    """Keys that only some countries' keyboards have, next to the Shift keys."""
    for layout, x, side, want in (("de", 215, L, "86"), ("fr", 215, L, "86"), ("br", 1060, R, "89"), ("us", 215, L, "z"), ("cz", 215, L, "86")):
        d = Desk(layout); d.chord(); d.shot("extra-" + layout); p = side(x, ROW[3])
        (d.left if side is L else d.right)(*p); d.tap("LCLICK" if side is L else "RCLICK")
        check(f"{layout}: key beside Shift", d.keys(), want); d.close()

def test_real_keyboard():
    """A desktop with a keyboard sends its layout and repeat rate (crashed 0.1.0 on a real Deck)."""
    d = Desk("us")
    kb = subprocess.Popen([os.path.join(ROOT, "build/test-keyboard"), "cz"], env=d.env, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True)
    check("keyboard plugged in", kb.stdout.readline(), "ready\n"); time.sleep(.3)
    check("still running", d.proc.poll(), None)
    if d.proc.poll() is None:
        d.chord(); d.shot("real-keyboard-cz"); check("opens", d.visible(), True)
        d.tap("A", "A"); check("types", d.keys(), "g")
        kb.stdin.close(); kb.wait(3); time.sleep(.2); check("survives unplugging", d.proc.poll(), None)
        check("quits cleanly", d.close(), 0)
    else:
        kb.kill(); d.sway.terminate()

def test_big_monitor():
    d = Desk(size="2560x1440", scale="1.25"); before = d.pixel(100, 1100); d.chord(); d.shot("monitor-1.25x")
    check("sides are transparent", d.pixel(100, 1100), before)
    check("panel is centred", d.pixel(386, 1150), "23262e")
    d.close()

if __name__ == "__main__" and len(sys.argv) < 2:
    # each group has its own desktop, so they can run side by side. "=" is for exactly that group:
    # "trackpads" would start dead_trackpads as well, and two of those at once disturb each other
    jobs = [subprocess.Popen([sys.executable, __file__, "=" + n[5:]], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            for n in list(globals()) if n.startswith("test_")]
    for j in jobs: print(j.communicate()[0], end="")
    bad = [j for j in jobs if j.returncode]
    print("\n=== " + (f"{len(bad)} GROUPS FAILED" if bad else "ALL PASSED"))
    sys.exit(bool(bad))
elif __name__ == "__main__":
    try:
        for name, f in list(globals().items()):
            if name.startswith("test_") and any(a in name or a == "=" + name[5:] for a in sys.argv[1:]):
                print("--", name[5:]); f()
    finally:
        subprocess.run(["pkill", "-P", str(os.getpid())])
        log = open(P("log")).read() if os.path.exists(P("log")) else ""
        log = "\n".join(l for l in log.splitlines() if not l.startswith("["))
        if log: print("log:", log[:1500])
        shutil.rmtree(T, ignore_errors=True)
    print("FAILED:" if fails else "all passed", fails or "")
    sys.exit(bool(fails))
