"""Tests what packaging/setup.sh leaves on and removes from a (pretend) home folder."""
import os, shutil, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="thumbdeck-setup-"); H = os.path.join(T, "my home"); os.makedirs(H)
B = H + "/.local/share/thumbdeck"; fails = 0
env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "XDG_CONFIG_HOME")} | dict(HOME=H, XDG_CURRENT_DESKTOP="KDE")
def check(name, got, want):
    global fails
    ok = got == want; fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"\n     got  {got}\n     want {want}"))
def package(v, build=""):
    d = f"{T}/down/{v}{build}"; os.makedirs(d)
    for f in ("setup.sh", "config.example", "thumbdeck.svg"): shutil.copy(f"{ROOT}/packaging/{f}", d)
    open(d + "/VERSION", "w").write(v + "\n")
    shutil.copy("/bin/true", d + "/thumbdeck"); open(d + "/thumbdeck", "ab").write(build.encode())
    return d
def sh(path, *a):
    r = subprocess.run([path + "/setup.sh", *a], env=env, capture_output=True, text=True)
    if r.returncode: print("exit", r.returncode, r.stdout, r.stderr)
    return r.stdout
have = lambda: sorted(os.listdir(B + "/versions"))
now = lambda: os.readlink(B + "/current")
files = lambda: sorted(os.path.relpath(os.path.join(d, f), H) for d, _, fs in os.walk(H) for f in fs)
try:
    for f in ("Documents/mine.txt", ".local/share/applications/other.desktop", ".config/kwinrc"):
        os.makedirs(os.path.dirname(f"{H}/{f}"), exist_ok=True); open(f"{H}/{f}", "w").write("mine\n")
    mine = files()
    sh(package("0.1.0")); check("first install", (have(), now()), (["0.1.0"], "versions/0.1.0"))
    icon = [l[5:].strip() for f in ("thumbdeck", "thumbdeck-virtual-keyboard") for l in open(f"{H}/.local/share/applications/{f}.desktop") if l.startswith("Icon=")]
    check("both menu entries show our icon", (len(icon), all(map(os.path.isfile, icon))), (2, True))
    for v in ("0.2.0", "0.9.0"): shutil.copytree(f"{B}/versions/0.1.0", f"{B}/versions/{v}") # as left by older installers
    os.makedirs(B + "/kept"); open(B + "/kept/thumbdeck.desktop.2026", "w"); os.makedirs(B + "/versions/notes"); open(B + "/versions/notes/a", "w")
    open(H + "/.config/thumbdeck/config", "a").write("# my change\n")
    out = sh(package("0.10.0")); check("installing keeps only the new one, and what is not ours", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    check("and says so", "Removed older versions: 0.1.0 0.2.0 0.9.0" in out, True)
    check("entries put aside earlier are gone", os.path.exists(B + "/kept"), False)
    sh(B + "/current"); check("installing again changes nothing", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    sh(package("0.10.0", "b")); check("another build of the same version replaces it", (have(), open(B + "/current/thumbdeck", "rb").read()[-1:]), (["0.10.0", "notes"], b"b"))
    sh(package("0.11.0")); sh(T + "/down/0.10.0"); check("an older download steps back", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    check("settings are kept", open(H + "/.config/thumbdeck/config").read().endswith("# my change\n"), True)
    conf = H + "/.config/thumbdeck/config"
    for v in ("0.6.0", "0.7.0", "0.8.1"):
        sample = f"{ROOT}/dist/deckboard-{v}/config.example"
        if not os.path.exists(sample): continue
        shutil.copy(sample, conf); open(conf, "a").write("haptics = 3\n"); sh(B + "/current"); s = open(conf).read()
        check(f"with_steam = 1 from the sample of {v} is switched off", ("\nwith_steam = 0\n" in s, "with_steam = 1\n" in s, s.endswith("haptics = 3\n")), (True, False, True))
        open(conf, "w").write(s.replace("with_steam = 0\n", "with_steam = 1\n")); sh(B + "/current")
        check("but stays on for who switches it on", "\nwith_steam = 1\n" in open(conf).read(), True)
    old = """# Experimental: use Thumbdeck while Steam runs. 0 = off, use Steam's own keyboard (STEAM + X)
# 1 = type with both trackpads (Steam keeps the buttons), touch or mouse
# 2 = only touch or mouse
# 3 = all controls: while Thumbdeck is open, Steam is told to use a layout that does nothing on the
#     desktop, and gets its own back afterwards. X or STEAM + X opens Thumbdeck. Not while a Steam game runs
with_steam = 3
# With with_steam = 1: 1 = the back buttons work too. First switch off "Enable Back Grip
# Buttons" in Steam (Settings > Controller > Desktop Layout), or they do both.
steam_grips = 1
# 1 = cover the taskbar, 0 = sit above it
cover_panel = 1
"""
    open(conf, "w").write(old); sh(B + "/current"); s = open(conf).read(); sh(B + "/current")
    check("the settings of 0.19.0 get the new comments", (s.splitlines()[3:], "which keyboard" in s, "side by side" in s, "only touch" in s, open(conf).read() == s), (["with_steam = 3", "# 1 = cover the taskbar, 0 = sit above it", "cover_panel = 1"], True, True, False, True))
    open(conf, "w").write("with_steam = 1\n"); sh(B + "/current"); check("own lines are never touched", open(conf).read(), "with_steam = 1\n")
    sh(B + "/current", "uninstall"); check("uninstall leaves only what is not ours", files(), mine)
    check("no empty settings folder either", os.path.exists(H + "/.config/thumbdeck"), False)
    old = ROOT + "/dist/deckboard-0.16.1"
    if os.path.exists(old):
        D = H + "/.local/share/deckboard"; sh(old); open(H + "/.config/deckboard/config", "a").write("theme_left = abyss\ncustom_1 = 101010,202020,303030,f0f0f0,00ff00,c0c0c0\n")
        open(D + "/click-force", "w").write("7\n"); open(H + "/.config/kwinrc", "a").write(f"[Wayland]\nInputMethod={H}/.local/share/applications/deckboard-virtual-keyboard.desktop\n")
        out = sh(package("0.17.0")); left = [f for f in files() if "deckboard" in f.lower()]; s = open(conf).read()
        check("Deckboard becomes Thumbdeck: nothing of it is left", (left, have(), "now called Thumbdeck Keyboard" in out), ([], ["0.17.0"], True))
        check("its settings move along", (s.endswith("theme_left = abyss\ncustom_1 = 101010,202020,303030,f0f0f0,00ff00,c0c0c0\n"), "eckboard" in s, open(B + "/click-force").read()), (True, False, "7\n"))
        open(conf, "a").write("size = 1\n"); sh(old); sh(B + "/current"); check("once more: the newer settings win", (open(conf).read().endswith("size = 1\n"), [f for f in files() if "deckboard" in f.lower()]), (True, []))
        sh(old); os.remove(f"{H}/.local/share/applications/deckboard-virtual-keyboard.desktop"); sh(B + "/current"); check("one that was switched off goes too", [f for f in files() if "deckboard" in f.lower()], [])
        sh(B + "/current", "uninstall"); check("and uninstall is as clean as before", files(), mine)
finally: shutil.rmtree(T)
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
