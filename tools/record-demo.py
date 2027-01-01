#!/usr/bin/env python3
"""Records docs/images/demo.gif: the real keyboard, typed on with a simulated gamepad.
The line above it shows what the keyboard really typed. Needs the same as the tests, and Pillow."""
import os, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, ROOT + "/tests"); sys.argv = sys.argv[:1]
import run
from io import BytesIO
from PIL import Image, ImageDraw, ImageFont
TEXT = "typing with two thumbs"
ROWS = (["` 1 2 3 4 5 6", "Tab q w e r t y", "Caps a s d f g", "Shift z x c v b"], ["7 8 9 0 - = Bksp", "u i o p [ ] \\", "h j k l ; ' Enter", "n m , . / Shift"])
def place(c): # which stick, and where it points; as in test_sticks
    for i, rows in enumerate(ROWS):
        for row, keys in enumerate(rows):
            keys = keys.split()
            if c not in keys: continue
            n = keys.index(c); last = len(keys) - 1; out, inn = (0, last) if i == 0 else (last, 0)
            ways = [.1 if k == out else .25 if k == inn else 1.65 / (last - 1) for k in range(last + 1)]
            x = -1 + sum(ways[:n]) + ways[n] * .5; y = 1 - 2 * run.ROW[row] / 239; d = (x * x + y * y) ** .5; r = max(abs(x), abs(y)) / max(1e-9, d)
            if r * d / 1.04 <= .1: r = 1.04
            return i, (x * r / 1.04, y * r / 1.04)
font = ImageFont.truetype(subprocess.check_output(["fc-match", "-f", "%{file}", "sans"], text=True), 30)
d = run.Desk(pad=1, config="theme_left = abyss\ntheme_right = ember\n"); d.pad_chord(); d.keys(); frames, times, typed = [], [], ""
def frame(ms):
    png = subprocess.run(["grim", "-g", "0,561 1280x239", "-"], env=d.env, capture_output=True, check=True).stdout
    im = Image.new("RGB", (1280, 311), (35, 38, 46)); im.paste(Image.open(BytesIO(png)).convert("RGB"), (0, 72)); g = ImageDraw.Draw(im)
    g.rounded_rectangle((8, 8, 1272, 62), 6, (250, 250, 250)); g.text((26, 16), typed, font=font, fill=(25, 25, 30)); x = 28 + g.textlength(typed, font=font); g.line((x, 18, x, 52), fill=(30, 130, 230), width=3)
    frames.append(im.resize((960, 233), Image.LANCZOS)); times.append(ms)
at = [(0, 0), (0, 0)]
def sticks():
    v = lambda a: int(max(-1, min(1, a)) * 32767)
    d.ev(*((3, 3 * i + k, v(p if k == 0 else -p)) for i in (0, 1) for k, p in enumerate(at[i])), settle=.04)
for i in (0, 1): at[i] = next(p for h, p in map(place, TEXT.replace(" ", "")) if h == i)
sticks(); frame(900)
for n, c in enumerate(TEXT):
    if c == " ": d.pad("WEST")
    else:
        hand, _ = place(c); start = list(at); goal = list(at)
        for i in (0, 1): goal[i] = next((p for h, p in map(place, TEXT[n:].replace(" ", "")) if h == i), at[i]) # both thumbs are on their way
        if goal != start:
            for t in (.3, .7, 1):
                for i in (0, 1): at[i] = tuple(a + (b - a) * (t if i == hand or n == 0 else t * .6) for a, b in zip(start[i], goal[i]))
                sticks(); frame(50)
        d.axis(5 if hand else 2, 255); d.axis(5 if hand else 2, 0)
    typed += {"Space": " "}.get(k := d.keys(), k); frame(110)
frame(2200); d.close()
assert typed == TEXT, typed
pal = Image.new("RGB", (960, 233 * 3)); [pal.paste(frames[i], (0, 233 * k)) for k, i in enumerate((0, len(frames) // 2, -1))]
for k, i in enumerate(range(0, 48, 6)): pal.paste(frames[i].resize((240, 30)), (240 * (k % 4), 30 * (k // 4)))
for k, c in enumerate(((31, 209, 193), (255, 138, 76), (128, 200, 195), (250, 190, 160))): pal.paste(c, (200 * k, 60, 200 * k + 200, 100)) # the cursors are small: make sure their colors stay
pal = pal.quantize(200, method=Image.Quantize.MEDIANCUT)
q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]; out = ROOT + "/docs/images/demo.gif"
q[0].save(out, save_all=True, append_images=q[1:], duration=times, loop=0, optimize=False); print(out, len(q), "frames", os.path.getsize(out) // 1024, "KB", sum(times) / 1000, "s")
