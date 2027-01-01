"""Tests packaging/appimage.sh in a pretend home folder, with a pretend window (kdialog) and GitHub.
An AppImage given as an argument is tried too."""
import hashlib, http.server, os, shutil, subprocess, sys, tempfile, threading, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = tempfile.mkdtemp(prefix="deckboard-appimage-"); H = T + "/my home"; B = H + "/.local/share/deckboard"; fails = 0
for d in (H + "/Downloads", T + "/bin", T + "/web"): os.makedirs(d)
NOTE, AUTO = B + "/appimage", H + "/.config/autostart/deckboard-appimage.desktop"
def script(path, text): open(path, "w").write("#!/bin/bash\n" + text); os.chmod(path, 0o755)
# Notes what was asked, and answers with the next line of "answers" (0 = first button, 1 = second, 2 = third)
script(T + "/bin/kdialog", f'''printf '%s\\n' "${{@:5}}" '--' >>"{T}/asked"; a=$(head -n 1 "{T}/answers"); sed -i 1d "{T}/answers"; exit "${{a:-9}}"\n''')
script(T + "/bin/systemsettings", f'echo "$@" >"{T}/settings"\n')
class Web(http.server.SimpleHTTPRequestHandler):
    latest = "0.13.0"
    def __init__(s, *a): super().__init__(*a, directory=T + "/web")
    def log_message(s, *a): pass
    def do_HEAD(s):
        if s.path.endswith("/releases/latest"): s.send_response(302); s.send_header("Location", "/r/releases/tag/v" + Web.latest); s.end_headers()
        else: s.send_response(200); s.end_headers()
web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Web); threading.Thread(target=web.serve_forever, daemon=True).start()
env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "XDG_CONFIG_HOME", "APPIMAGE")} | dict(HOME=H, XDG_CURRENT_DESKTOP="KDE",
      PATH=T + "/bin:" + os.environ["PATH"], DECKBOARD_TEST_REPO=f"http://127.0.0.1:{web.server_port}/r", no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
def check(name, got, want=True):
    global fails
    ok = got == want; fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f"\n     got  {got}\n     want {want}"), flush=True)
def appimage(v, path):
    """Like a real one: a single file that says where it is and runs what is inside."""
    d = f"{T}/in-{v}"
    if not os.path.exists(d):
        os.makedirs(d + "/pkg")
        for f in ("setup.sh", "appimage.sh", "config.example", "deckboard.svg"): shutil.copy(f"{ROOT}/packaging/{f}", d + "/pkg")
        shutil.copy(f"{ROOT}/packaging/appimage.sh", d + "/AppRun"); open(d + "/pkg/VERSION", "w").write(v + "\n"); script(d + "/pkg/deckboard", f'[ "$1" = window ] || exit 0; echo "$DECKBOARD_SCRIPT $2" >"{T}/window"; exit "$(cat "{T}/end" 2>/dev/null || echo 3)"\n')
    script(path, f'export APPIMAGE=$(readlink -f "$0"); exec "{d}/AppRun" "$@"\n# {v}\n'); return path
def run(path, *args, answers=()):
    open(T + "/asked", "w").close(); open(T + "/answers", "w").write("".join(f"{a}\n" for a in answers))
    r = subprocess.run([path, *args], env=env, capture_output=True, text=True); time.sleep(.2)
    return open(T + "/asked").read() + r.stderr
login = lambda answers=(): run(B + "/current/appimage.sh", "login", answers=answers)
have = lambda: os.listdir(B + "/versions") if os.path.exists(B) else []
where = lambda: open(NOTE).read().split("\n")[0]
try:
    app = appimage("0.12.0", H + "/Downloads/Deckboard-x86_64.AppImage")
    run(app, answers=[1]); check("Cancel installs nothing", (have(), os.path.exists(AUTO)), ([], False))
    asked = run(app, answers=[0, 1, 0]); check("installs", (have(), where(), os.path.exists(AUTO)), (["0.12.0"], app, True))
    check("and offers to open the settings", ("Last step" in asked, os.path.exists(T + "/settings")), (True, True))
    check("login: nothing to do, nothing asked", login(), "")
    asked = run(app, answers=[2]); check("opened again: asks what to do", ("is installed" in asked, "Check for updates" in asked, have()), (True, True, ["0.12.0"]))
    # Gear Lever replaces the file
    time.sleep(1.1); appimage("0.12.1", app); login(); check("a replaced AppImage updates the keyboard at login", have(), ["0.12.1"])
    check("only once", login(), "")
    time.sleep(1.1); appimage("0.12.0", app); login(); check("but never goes back by itself", have(), ["0.12.1"])
    asked = run(app, answers=[0, 1, 0]); check("only when asked to", ("Go back to 0.12.0" in asked, have()), (True, ["0.12.0"]))
    # our own update button
    Web.latest = "0.12.0"; asked = run(app, answers=[0, 0]); check("no update", ("is the newest version" in asked, have()), (True, ["0.12.0"]))
    Web.latest = "0.13.0"; d = T + "/web/r/releases/download/v0.13.0"; os.makedirs(d); new = appimage("0.13.0", d + "/Deckboard-x86_64.AppImage")
    def checksum(): open(new + ".sha256", "w").write(hashlib.sha256(open(new, "rb").read()).hexdigest() + "  Deckboard-x86_64.AppImage\n")
    old = open(app).read(); asked = run(app, answers=[0, 0, 0]); check("no checksum: nothing changes", ("Nothing has changed" in asked, have(), open(app).read() == old), (True, ["0.12.0"], True))
    checksum(); open(new, "a").write("damaged"); asked = run(app, answers=[0, 0, 0])
    check("damaged download: nothing changes", ("Nothing has changed" in asked, have(), open(app).read() == old, os.listdir(H + "/Downloads")), (True, ["0.12.0"], True, [os.path.basename(app)]))
    checksum(); run(app, answers=[0, 1]); check("Not now", have(), ["0.12.0"])
    run(app, answers=[0, 0, 1, 0]); check("update replaces the AppImage and the keyboard", (have(), open(app).read() != old, login()), (["0.13.0"], True, ""))
    web.shutdown(); web.server_close(); asked = run(app, answers=[0, 0]); check("no internet", "Could not look" in asked)
    # moved, out of reach, deleted
    os.makedirs(H + "/AppImages"); moved = H + "/AppImages/gearlever_deckboard_ab12.appimage"; os.rename(app, moved)
    check("moved by Gear Lever: found again, nothing asked", (login(), where(), have()), ("", moved, ["0.13.0"]))
    away = H + "/card"; os.makedirs(away); os.rename(moved, away + "/Deckboard.AppImage"); run(away + "/Deckboard.AppImage", answers=[2]); os.rename(away, T + "/card")
    check("on an SD card that is out: nothing asked", (login(), have()), ("", ["0.13.0"])); os.rename(T + "/card", away)
    os.rename(away + "/Deckboard.AppImage", T + "/gone"); asked = login([0]); check("deleted: asks, Keep it keeps it", ("AppImage is gone" in asked, have(), os.path.exists(AUTO)), (True, ["0.13.0"], False))
    os.rename(T + "/gone", app); run(app, answers=[2]); os.remove(app); login([9]); check("closing the question keeps it too", have(), ["0.13.0"])
    app = appimage("0.13.0", app); run(app, answers=[2]); os.remove(app); login([1]); check("Remove removes everything", (have(), os.path.exists(B), os.path.exists(AUTO)), ([], False, False))
    appimage("0.13.0", app); run(app, answers=[0, 1, 0]); run(app, answers=[1, 1]); check("Remove, then Cancel", have(), ["0.13.0"])
    run(app, answers=[1, 0, 0]); rest = [os.path.relpath(os.path.join(d, f), H) for d, _, fs in os.walk(H) for f in fs if f != "kwinrc"]
    check("Remove leaves only the AppImage", rest, ["Downloads/Deckboard-x86_64.AppImage"])
    # our own window; until here it "could not be shown", and plain questions were asked instead
    def ends(code, *answers): open(T + "/end", "w").write(str(code)); return run(app, answers=answers)
    check("the window for a first install asks nothing else", (ends(0), open(T + "/window").read().split()[1:], have()), ("", [], []))
    subprocess.run([open(T + "/window").read().strip(), "--install-only"], env=env | {"APPIMAGE": app}, capture_output=True); check("it installs through the script", (have(), where()), (["0.13.0"], app))
    check("the window when installed", (ends(0), open(T + "/window").read().split()[-1]), ("", "manage")); check("its update button", "Could not look" in ends(10, 0))
    ends(11, 1); check("Remove, then Cancel", have(), ["0.13.0"]); ends(11, 0, 0); check("its Remove button", have(), [])
    for real in sys.argv[1:]:
        shutil.copy(real, app); os.chmod(app, 0o755); env["APPIMAGE_EXTRACT_AND_RUN"] = "1"; v = open(ROOT + "/VERSION").read().strip()
        run(app, answers=[0, 1, 0]); check("the real AppImage installs", (have(), where(), subprocess.run([B + "/current/deckboard", "--version"], capture_output=True, text=True).stdout.split()[-1:]), ([v], app, [v]))
        asked = run(app, answers=[2]); check("and knows that it is installed", "Check for updates" in asked); run(app, answers=[1, 0, 0]); check("and removes it", have(), [])
finally: shutil.rmtree(T)
print("ALL PASSED" if not fails else f"{fails} FAILED"); sys.exit(bool(fails))
