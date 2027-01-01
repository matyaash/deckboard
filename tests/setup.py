"""Tests what packaging/setup.sh leaves on and removes from a (pretend) home folder."""
import os, shutil, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="deckboard-setup-"); H = os.path.join(T, "my home"); os.makedirs(H)
B = H + "/.local/share/deckboard"; fails = 0
env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "XDG_CONFIG_HOME")} | dict(HOME=H, XDG_CURRENT_DESKTOP="KDE")
def check(name, got, want):
    global fails
    ok = got == want; fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"\n     got  {got}\n     want {want}"))
def package(v, build=""):
    d = f"{T}/down/{v}{build}"; os.makedirs(d)
    for f in ("setup.sh", "config.example", "deckboard.svg"): shutil.copy(f"{ROOT}/packaging/{f}", d)
    open(d + "/VERSION", "w").write(v + "\n")
    shutil.copy("/bin/true", d + "/deckboard"); open(d + "/deckboard", "ab").write(build.encode())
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
    icon = [l[5:].strip() for f in ("deckboard", "deckboard-virtual-keyboard") for l in open(f"{H}/.local/share/applications/{f}.desktop") if l.startswith("Icon=")]
    check("both menu entries show our icon", (len(icon), all(map(os.path.isfile, icon))), (2, True))
    for v in ("0.2.0", "0.9.0"): shutil.copytree(f"{B}/versions/0.1.0", f"{B}/versions/{v}") # as left by older installers
    os.makedirs(B + "/kept"); open(B + "/kept/deckboard.desktop.2026", "w"); os.makedirs(B + "/versions/notes"); open(B + "/versions/notes/a", "w")
    open(H + "/.config/deckboard/config", "a").write("# my change\n")
    out = sh(package("0.10.0")); check("installing keeps only the new one, and what is not ours", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    check("and says so", "Removed older versions: 0.1.0 0.2.0 0.9.0" in out, True)
    check("entries put aside earlier are gone", os.path.exists(B + "/kept"), False)
    sh(B + "/current"); check("installing again changes nothing", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    sh(package("0.10.0", "b")); check("another build of the same version replaces it", (have(), open(B + "/current/deckboard", "rb").read()[-1:]), (["0.10.0", "notes"], b"b"))
    sh(package("0.11.0")); sh(T + "/down/0.10.0"); check("an older download steps back", (have(), now()), (["0.10.0", "notes"], "versions/0.10.0"))
    check("settings are kept", open(H + "/.config/deckboard/config").read().endswith("# my change\n"), True)
    conf = H + "/.config/deckboard/config"
    for v in ("0.6.0", "0.7.0", "0.8.1"):
        sample = f"{ROOT}/dist/deckboard-{v}/config.example"
        if not os.path.exists(sample): continue
        shutil.copy(sample, conf); open(conf, "a").write("haptics = 3\n"); sh(B + "/current"); s = open(conf).read()
        check(f"with_steam = 1 from the sample of {v} is switched off", ("\nwith_steam = 0\n" in s, "with_steam = 1\n" in s, s.endswith("haptics = 3\n")), (True, False, True))
        open(conf, "w").write(s.replace("with_steam = 0\n", "with_steam = 1\n")); sh(B + "/current")
        check("but stays on for who switches it on", "\nwith_steam = 1\n" in open(conf).read(), True)
    open(conf, "w").write("with_steam = 1\n"); sh(B + "/current"); check("own lines are never touched", open(conf).read(), "with_steam = 1\n")
    sh(B + "/current", "uninstall"); check("uninstall leaves only what is not ours", files(), mine)
    check("no empty settings folder either", os.path.exists(H + "/.config/deckboard"), False)
finally: shutil.rmtree(T)
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
