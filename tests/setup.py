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
    for f in ("setup.sh", "config.example"): shutil.copy(f"{ROOT}/packaging/{f}", d)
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
    for v in ("0.2.0", "0.9.0"): shutil.copytree(f"{B}/versions/0.1.0", f"{B}/versions/{v}") # as left by older installers
    os.makedirs(B + "/kept"); open(B + "/kept/deckboard.desktop.2026", "w"); os.makedirs(B + "/versions/notes"); open(B + "/versions/notes/a", "w")
    open(H + "/.config/deckboard/config", "a").write("# my change\n")
    sh(B + "/current", "use", "0.2.0"); out = sh(package("0.10.0"))
    check("installing keeps the one used before, not simply the newest", have(), ["0.10.0", "0.2.0", "notes"])
    check("and says so", ("Removed older versions: 0.1.0 0.9.0" in out, "step back to: 0.2.0" in out), (True, True))
    check("entries put aside earlier are gone", os.path.exists(B + "/kept"), False)
    sh(B + "/current"); check("installing again changes nothing", (have(), now()), (["0.10.0", "0.2.0", "notes"], "versions/0.10.0"))
    sh(package("0.10.0", "b")); check("another build of the same version replaces it", (have(), open(B + "/current/deckboard", "rb").read()[-1:]), (["0.10.0", "0.2.0", "notes"], b"b"))
    sh(B + "/current", "use", "0.2.0"); check("stepping back works", now(), "versions/0.2.0")
    sh(package("0.11.0")); check("next install after stepping back", have(), ["0.11.0", "0.2.0", "notes"])
    check("settings are kept", open(H + "/.config/deckboard/config").read().endswith("# my change\n"), True)
    sh(B + "/current", "uninstall"); check("uninstall leaves only what is not ours", files(), mine)
    check("no empty settings folder either", os.path.exists(H + "/.config/deckboard"), False)
finally: shutil.rmtree(T)
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
