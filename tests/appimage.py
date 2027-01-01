"""Tests packaging/appimage.sh in a pretend home folder, with a pretend window and GitHub.
An AppImage given as an argument is tried too."""
import hashlib, http.server, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="thumbdeck-appimage-"); H = T + "/my home"; B = H + "/.local/share/thumbdeck"; fails = 0
for d in (H + "/Downloads", T + "/bin", T + "/web"): os.makedirs(d)
NOTE, AUTO = B + "/appimage", H + "/.config/autostart/thumbdeck-appimage.desktop"
def script(path, text): open(path, "w").write("#!/bin/bash\n" + text); os.chmod(path, 0o755)
# Plain questions of KDE: notes what was asked, and answers with the next line of "answers" (0 = first button, 1 = second)
script(T + "/bin/kdialog", f'''printf '%s\\n' "$@" '--' >>"{T}/asked"; a=$(head -n 1 "{T}/answers"); sed -i 1d "{T}/answers"; exit "${{a:-9}}"\n''')
# Our window: notes how it was started, has the script do what is in "do", and ends as it did
WINDOW = f'''[ "$1" = window ] || exit 0
echo "$2/$3" >>"{T}/windows"; [ ! -e "{T}/nowindow" ] || exit 3
for a in $(cat "{T}/do"); do echo -n >"{T}/do"; "$THUMBDECK_SCRIPT" "$a" >>"{T}/said" 2>&1 || exit 0; [ "$a" != --fetch ] || exit 12; done; exit 0\n'''
class Web(http.server.SimpleHTTPRequestHandler):
    latest = "0.13.0"
    def __init__(s, *a): super().__init__(*a, directory=T + "/web")
    def log_message(s, *a): pass
    def do_HEAD(s):
        if s.path.endswith("/releases/latest"): s.send_response(302); s.send_header("Location", "/r/releases/tag/v" + Web.latest); s.end_headers()
        else: s.send_response(200); s.end_headers()
web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Web); threading.Thread(target=web.serve_forever, daemon=True).start()
env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "XDG_CONFIG_HOME", "APPIMAGE")} | dict(HOME=H, XDG_CURRENT_DESKTOP="KDE",
      PATH=T + "/bin:" + os.environ["PATH"], THUMBDECK_TEST_REPO=f"http://127.0.0.1:{web.server_port}/r", no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
def check(name, got, want=True):
    global fails
    ok = got == want; fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"\n     got  {got}\n     want {want}"), flush=True)
def appimage(v, path):
    """Like a real one: a single file that says where it is and runs what is inside."""
    d = f"{T}/in-{v}"
    if not os.path.exists(d):
        os.makedirs(d + "/pkg")
        for f in ("setup.sh", "appimage.sh", "config.example", "thumbdeck.svg"): shutil.copy(f"{ROOT}/packaging/{f}", d + "/pkg")
        shutil.copy(f"{ROOT}/packaging/appimage.sh", d + "/AppRun"); open(d + "/pkg/VERSION", "w").write(v + "\n"); script(d + "/pkg/thumbdeck", WINDOW)
    script(path, f'export APPIMAGE=$(readlink -f "$0"); exec "{d}/AppRun" "$@"\n# {v} gh-releases-zsync|matyaash|thumbdeck-keyboard|latest|x\n'); return path
def run(path, *args, do="", answers=()):
    for f in ("asked", "windows", "said"): open(f"{T}/{f}", "w").close()
    open(T + "/answers", "w").write("".join(f"{a}\n" for a in answers)); open(T + "/do", "w").write(do)
    r = subprocess.run([path, *args], env=env, capture_output=True, text=True); time.sleep(.2)
    return open(T + "/asked").read() + r.stderr
said = lambda: open(T + "/said").read()
windows = lambda: open(T + "/windows").read().split()
login = lambda answers=(): run(B + "/current/appimage.sh", "login", answers=answers)
have = lambda: os.listdir(B + "/versions") if os.path.exists(B) else []
where = lambda: open(NOTE).read().split("\n")[0]
I = "--install-only"
try:
    app = appimage("0.12.0", H + "/Downloads/Thumbdeck-Keyboard-x86_64.AppImage")
    check("opened: our window, and nothing else", (run(app), windows(), have(), os.path.exists(AUTO)), ("", ["/"], [], False))
    run(app, do=I); check("installs", (have(), where(), os.path.exists(AUTO), "Last step" in said()), (["0.12.0"], app, True, True))
    check("login: nothing to do, nothing asked", login(), "")
    check("opened again", (run(app), windows(), have()), ("", ["manage/0.12.0"], ["0.12.0"]))
    # Gear Lever replaces the file
    time.sleep(1.1); appimage("0.12.1", app); login(); check("a replaced AppImage updates the keyboard at login", have(), ["0.12.1"])
    check("only once", login(), "")
    time.sleep(1.1); appimage("0.12.0", app); login(); check("but never goes back by itself", have(), ["0.12.1"])
    check("another version is installed: our window too", (run(app), windows(), have()), ("", ["update/0.12.1"], ["0.12.1"])); run(app, do=I); check("and it changes the version", have(), ["0.12.0"])
    # our own update button
    Web.latest = "0.12.0"; run(app, do="--look"); check("no update", (said(), have()), ("", ["0.12.0"]))
    Web.latest = "0.13.0"; d = T + "/web/r/releases/download/v0.13.0"; os.makedirs(d); new = appimage("0.13.0", d + "/Thumbdeck-Keyboard-x86_64.AppImage"); run(app, do="--look"); check("an update", said(), "0.13.0\n")
    def checksum(): open(new + ".sha256", "w").write(hashlib.sha256(open(new, "rb").read()).hexdigest() + "  Thumbdeck-Keyboard-x86_64.AppImage\n")
    old = open(app).read(); run(app, do="--fetch"); check("no checksum: nothing changes", ("Nothing has changed" in said(), have(), open(app).read() == old), (True, ["0.12.0"], True))
    checksum(); open(new, "a").write("damaged"); run(app, do="--fetch")
    check("damaged download: nothing changes", ("Nothing has changed" in said(), have(), open(app).read() == old, os.listdir(H + "/Downloads")), (True, ["0.12.0"], True, [os.path.basename(app)]))
    checksum(); asked = run(app, do="--fetch"); check("update replaces the AppImage, and the new one opens its window", (asked, windows(), open(app).read() != old), ("", ["manage/0.12.0", "now/0.12.0"], True))
    run(app, "--install", do=I); check("which installs it", (have(), windows(), login()), (["0.13.0"], ["now/0.12.0"], ""))
    web.shutdown(); web.server_close(); run(app, do="--look"); check("no internet", "Could not look" in said())
    # moved, out of reach, deleted
    os.makedirs(H + "/AppImages"); moved = H + "/AppImages/gearlever_thumbdeck_ab12.appimage"; os.rename(app, moved)
    check("moved by Gear Lever: found again, nothing asked", (login(), where(), have()), ("", moved, ["0.13.0"]))
    away = H + "/card"; os.makedirs(away); os.rename(moved, away + "/Thumbdeck.AppImage"); run(away + "/Thumbdeck.AppImage"); os.rename(away, T + "/card")
    check("on an SD card that is out: nothing asked", (login(), have()), ("", ["0.13.0"])); os.rename(T + "/card", away)
    other = H + "/Downloads/Deckboard-3.1.5.AppImage"; script(other, f'echo ran >>"{T}/ran"\n') # another program, or ours before 0.17
    os.rename(away + "/Thumbdeck.AppImage", T + "/gone"); asked = login([0]); check("deleted: asks, Keep it keeps it", ("AppImage is gone" in asked, have(), os.path.exists(AUTO)), (True, ["0.13.0"], False))
    check("something else with such a name is not started", os.path.exists(T + "/ran"), False); os.remove(other)
    os.rename(T + "/gone", app); run(app); os.remove(app); login([9]); check("closing the question keeps it too", have(), ["0.13.0"])
    app = appimage("0.13.0", app); run(app); os.remove(app); login([1]); check("Remove removes everything", (have(), os.path.exists(B), os.path.exists(AUTO)), ([], False, False))
    appimage("0.13.0", app); run(app, do=I); run(app, do="--remove"); rest = [os.path.relpath(os.path.join(d, f), H) for d, _, fs in os.walk(H) for f in fs if f != "kwinrc"]
    check("Remove in the window leaves only the AppImage", (have(), rest), ([], ["Downloads/Thumbdeck-Keyboard-x86_64.AppImage"]))
    # no window possible
    open(T + "/nowindow", "w").close(); check("no window: says what to do, installs nothing", ("--install after its name" in run(app), have()), (True, []))
    run(app, "--install"); check("--install works without one", have(), ["0.13.0"]); run(B + "/current/appimage.sh", "--remove")
    for real in sys.argv[1:]:
        shutil.copy(real, app); os.chmod(app, 0o755); env["APPIMAGE_EXTRACT_AND_RUN"] = "1"; v = open(ROOT + "/VERSION").read().strip()
        run(app, "--install"); check("the real AppImage installs", (have(), where(), subprocess.run([B + "/current/thumbdeck", "--version"], capture_output=True, text=True).stdout.split()[-1:]), ([v], app, [v]))
        run(app, "--remove"); check("and removes it", have(), [])
        # a real Deckboard finds it with its own update button, and at login when the file was replaced
        before = ROOT + "/dist/release-0.16.1/Deckboard-x86_64.AppImage"
        if not os.path.exists(before): continue
        web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Web); threading.Thread(target=web.serve_forever, daemon=True).start(); env["DECKBOARD_TEST_REPO"] = f"http://127.0.0.1:{web.server_port}/r"
        Web.latest = v; d = f"{T}/web/r/releases/download/v{v}"; os.makedirs(d, exist_ok=True); shutil.copy(real, d + "/Deckboard-x86_64.AppImage"); open(d + "/Deckboard-x86_64.AppImage.sha256", "w").write(hashlib.sha256(open(real, "rb").read()).hexdigest() + "  x\n")
        app = H + "/Downloads/Deckboard-x86_64.AppImage"; D = H + "/.local/share/deckboard"; gone = lambda: [f for _, a, b in os.walk(H) for f in a + b if "deckboard" in f.lower() and not f.endswith("AppImage")]
        shutil.copy(before, app); os.chmod(app, 0o755); run(app, "--install"); shutil.copy(real, app); run(app, "--remove"); check("the new one can remove a Deckboard too", (os.path.exists(D), gone()), (False, []))
        for how in ("its update button", "at login"):
            shutil.copy(before, app); os.chmod(app, 0o755); run(app, "--install"); ok = os.path.exists(D + "/current/deckboard"); open(H + "/.config/deckboard/config", "a").write("theme_left = ember\n")
            if how == "at login": time.sleep(1.1); shutil.copy(real, app); run(D + "/current/appimage.sh", "login")
            else: run(app, "--fetch"); run(app, "--install")
            check("from Deckboard 0.16.1, " + how, (ok, have(), where(), os.path.exists(AUTO), open(H + "/.config/thumbdeck/config").read().endswith("theme_left = ember\n"), gone()), (True, [v], app, True, True, []))
            check("and the next login is quiet", login(), ""); run(app, "--remove"); check("and it can be removed", (have(), os.path.exists(AUTO)), ([], False))
finally: shutil.rmtree(T)
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
