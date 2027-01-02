# Thumbdeck Keyboard: the manual

Everything it can do. For a first look and the download see the [front page](../README.md).

- [Install, update](#install-update)
- [Use it as KDE's virtual keyboard](#use-it-as-kdes-virtual-keyboard)
- [Controls](#controls): [Steam Deck](#steam-deck), [Ctrl, Alt, Super, Esc and F keys](#ctrl-alt-super-esc-and-f-keys), [Xbox, PlayStation and other gamepads](#xbox-playstation-and-other-gamepads)
- [Settings](#settings), [Themes](#themes), [Languages](#languages)
- [Going back, turning it off, removing it](#going-back-turning-it-off-removing-it)
- [Together with Steam (experimental)](#together-with-steam-experimental)
- [Differences from Steam's keyboard](#differences-from-steams-keyboard)
- [Build](#build)

## Install, update

Download the AppImage from the [front page](../README.md#install) and open it.

Keep the AppImage. When it is replaced by a newer one, by its own "Check for updates" or by
[Gear Lever](https://github.com/mijorus/gearlever), the keyboard follows at the next login or when you open it. If
you delete it, you are asked at the next login whether the keyboard should go too.

Or without AppImage: unpack `thumbdeck-VERSION.tar.gz` from the
[releases](https://github.com/matyaash/thumbdeck-keyboard/releases) and run

    ./setup.sh

Pick Thumbdeck Keyboard under **System Settings > Keyboard > Virtual Keyboard**, close Steam and press **STEAM + X**. You can also start "Thumbdeck Keyboard" from the app menu or pin it to the taskbar.

### As a package on Arch and CachyOS

It will be in the AUR as `thumbdeck-keyboard` once the AUR accepts new accounts again. Until then build the same package
yourself:

    sudo pacman -S --needed base-devel git
    git clone https://github.com/matyaash/thumbdeck-keyboard
    cd thumbdeck-keyboard/packaging/aur
    makepkg -si

The package already brings the permission to type. Themes, settings and the introduction are in the app menu under
"Thumbdeck Keyboard Settings". To update, run `git pull` and `makepkg -si` again; to remove it, `sudo pacman -Rns
thumbdeck-keyboard` (your settings in `~/.config/thumbdeck` stay).

Use either the AppImage or the package: with both, the copy in your home folder is the one that runs. Changing over,
choose Remove in the AppImage's window first. That deletes your settings too, so copy `~/.config/thumbdeck/config`
if you want to keep them. The `setup.sh` commands below are not for the package.

## Use it as KDE's virtual keyboard

It is listed as "Thumbdeck Keyboard" under **System Settings > Keyboard > Virtual Keyboard**. Pick it there and:

- tapping a text field with a finger opens it, leaving the field closes it; a mouse click does not open it;
- windows make room, so the keyboard does not cover what you type;
- STEAM + X still opens it anywhere, also without a text field. Only on the lock screen, tap the password field instead.

![Thumbdeck in KDE's list of virtual keyboards](images/kde-list.png)

If you pick another keyboard or "None", Thumbdeck is off, STEAM + X included. Only starting it from the
app menu still shows it, until you close it.

While Steam runs, Thumbdeck steps aside and STEAM + X gives you Steam's keyboard. Within about two
seconds of Steam closing, Thumbdeck is back. See also [Together with Steam](#together-with-steam-experimental).

A keyboard opened by a text field stays in that mode when you move it: at the top it lies over the
window, and back at the bottom windows make room again. One opened with STEAM + X is always an overlay.

## Controls

### Steam Deck

![One cursor for each thumb](images/trackpads.png)

| Control | Does |
|---|---|
| STEAM + X | open / close |
| trackpads | one cursor each; click the pad, or pull L2 / R2, to press the key |
| L2 (left pad not touched) | Shift while held |
| R2 (right pad not touched) | Enter |
| X / Y | Backspace (hold to repeat) / Space |
| L3 | Caps Lock |
| D-pad or left stick, A | show the highlight, then move it and press its key |
| Menu button | move between bottom and top |
| B | close |
| hold a key | its Shift and AltGr characters, accents and related signs |
| Shift key once / twice | next letter only / locked |
| touchscreen, mouse | work too |
| **extra:** hold L4 / R4 / L5, press R5 | Ctrl / Alt / Super, Esc |

The back buttons are ones Steam's keyboard leaves alone. Turn them and their hints off with `grips = 0`.

### Ctrl, Alt, Super, Esc and F keys

Steam's keyboard has none of these. They are second meanings of its keys, for every way of typing:

| Hold | Is |
|---|---|
| smiley / globe / Paste | Ctrl / Alt / Super |
| Tab | Esc |

Ctrl, Alt and Super work like the Shift key: on for the next key, pressed again they lock (really held
down, for Alt+Tab or Ctrl+click), once more they are off. They add up. Or hold one and press another key. A key pressed with a modifier that
is on for one key does not repeat when held; with the modifier locked or held it does.

### The desktop row

With **Bottom row: Desktop** in the settings, the bottom row has real **Ctrl**, **Super** and **Alt** keys in place
of the smiley and the long presses. They work as described above, and count for as long as you hold them, too.

- **Globe:** tap it for the next language. Hold it, and let go for emoji, or slide right to the cogwheel for the settings.
- **Fn** opens the Fn layer with a plain press, and **Shift + Fn** pastes: the other way round than in Steam's row.

![The desktop row](images/desktop-row.png)

### The Fn layer

**Shift + Paste** opens the Fn layer: Esc and F1 to F12 in the number row, Print Screen, Insert, Delete, Home,
End, Page Up, Page Down and the four arrows on the letters, and Ctrl, Alt, Super and Menu in the bottom row
with a normal press (the desktop row has the first three anyway). It stays until you press Fn again.

![The Fn layer](images/fn-layer.png)

### Xbox, PlayStation and other gamepads

The two sticks stand in for the Deck's trackpads, on a docked Deck or on a PC with KDE (Wayland).
Several can be connected at once. The keys show the names of the gamepad used last.

![With an Xbox controller](images/xbox.png)

| Xbox | PlayStation | Does |
|---|---|---|
| Xbox button + X | PS button + square | open / close |
| sticks | sticks | one cursor each: it is where the stick points |
| LT / RT with that stick in use | L2 / R2 | press the key under its cursor |
| LT / RT otherwise | L2 / R2 | Shift while held / Enter |
| D-pad, A | D-pad, cross | show the highlight, then move it and press its key |
| X / Y | square / triangle | Backspace / Space |
| press left stick | L3 | Caps Lock |
| Menu | Options | move between bottom and top |
| B | circle | close |

The highlight stays until you type in another way.

Each key belongs to one stick, so there is less to aim at; both reach the space bar. The keys at the
ends of a row take only the last bit of a stick's way, which leaves more room for the others.

Let a stick go and it rests on the key in the middle, like a finger on the home row, for two seconds
(or less, see [Settings](#settings)). Only
the triggers type there. Any other button ends the resting and does its usual job; the D-pad and A go on from
the key used last. With the left stick, A presses the key it points at too. `sticks = 0` brings back the
single highlight, moved by the left stick as by the D-pad.

While the keyboard is open only Thumbdeck gets the gamepad; the rest of the time games and KDE have it.
From Plasma 6.6 KDE can move the mouse with a gamepad (off by default: System Settings >
Game Controller > Allow using as pointer and keyboard). Thumbdeck leaves that working while it is closed.

On a PC, Thumbdeck needs permission to type (`/dev/uinput`). `setup.sh` tells you how if it is missing.

## Settings

**Shift + globe** closes the keyboard and opens the window for themes and settings, the same one as in the AppImage.
Nothing counts until you press Save. With touch or a mouse, just tap. With a gamepad or the Deck's buttons:

| Button | In the window |
|---|---|
| D-pad, left stick | the first press shows the highlight, then it moves |
| A | choose |
| L1 / R1 (LB / RB) | between Theme and Settings |
| B | back. If you changed something, it goes to Save first, so nothing is lost |

On a keyboard these are the arrow keys, Enter and Esc.

![The settings in the window](images/installer-settings.png)

| Setting | Choices |
|---|---|
| Theme for both hands, left hand, right hand | see [Themes](#themes) |
| Stick cursor stays for | gamepads: for this long after you let go of a stick, its cursor stays on the middle key and its trigger still types. Then the trigger is Shift or Enter again. Off, 0.5, 1 or 2 seconds |
| Size | compact, or standard: as large as Steam's keyboard |
| Vibration | of the trackpads: off, light, normal, strong |
| Bottom row | like Steam's, or [the desktop row](#the-desktop-row) with real Ctrl, Super and Alt keys |
| Use with Steam | see [Together with Steam](#together-with-steam-experimental) |

The standard size:

![Thumbdeck as large as Steam's keyboard](images/standard-size.png)

These and a few more are in `~/.config/thumbdeck/config`. After changing that file by hand, run
`~/.local/share/thumbdeck/current/setup.sh restart`.

## Themes

Steam's look is the default. Nine more are in the window (Shift + globe). They are in an
order in which neighbors go well together:

![All ten themes](images/themes.png)

Each hand can have its own theme, which shows what it reaches. With gamepad sticks the border is clear, as
each key belongs to one stick. With trackpads, which overlap, the themes fade into each other:

![A theme for each hand](images/colors.png)

Two more you make yourself, in the same window: pick a color for the keys and one for the highlight, and
the rest is made to fit, or choose all six. They can start from any other theme, and be copied and pasted.

![The editor for a custom theme](images/installer-custom.png)

- **System** follows KDE's color scheme and accent, light or dark. A change there counts when the keyboard opens next.
- **Black** keeps most of the keyboard's pixels switched off on an OLED screen.

## Languages

Thumbdeck has no language list of its own. It uses what you set in **System Settings > Keyboard > Layouts**:

- key labels, extra keys and characters come from the active layout, for any language that types letter by letter;
- the globe key switches to the next layout; with more than one, the space bar shows which is active.
  Switching elsewhere in KDE, or adding a layout, shows up at once. KDE uses at most four layouts;
- hold a key for accents and related characters. They come from KDE's own keyboard if it is installed,
  otherwise from the system's compose table. In a text field that KDE knows about (with Thumbdeck picked
  as virtual keyboard) all of them are offered, elsewhere only those the layout can type.

![The Czech layout](images/czech.png)

Chinese, Japanese and Korean word input needs a separate program such as Fcitx.

## Going back, turning it off, removing it

Only one version is installed: installing removes the one before, your settings stay. To go back, open the
AppImage of an older [release](https://github.com/matyaash/thumbdeck-keyboard/releases), or run `setup.sh` of an older download.

    ~/.local/share/thumbdeck/current/setup.sh disable
    ~/.local/share/thumbdeck/current/setup.sh check
    ~/.local/share/thumbdeck/current/setup.sh uninstall

`uninstall` removes the program, the menu entries and the settings.

## Together with Steam (experimental)

Thumbdeck works the same with and without Steam, with all its controls. This [setting](#settings) says which keyboard
opens while Steam runs:

| While Steam runs | X, STEAM + X | tap on a text field | app menu |
|---|---|---|---|
| **Steam only** (default) | Steam's keyboard | nothing | the settings, which say why |
| **Side by side** | Steam's keyboard | Thumbdeck | Thumbdeck |
| **Thumbdeck only** | Thumbdeck | Thumbdeck | Thumbdeck |
| any, in a game started by Steam | as the game has it; STEAM + X is Steam's keyboard | nothing | the settings, which say why |

- While Thumbdeck is open, X is Backspace, and B or STEAM + X closes it.
- While it is open, Steam is told to use the button layout of its own interface, which does nothing on the desktop.
  Closing Thumbdeck gives Steam its desktop layout back. It is experimental because Steam does not promise that this
  command stays as it is.
- **Games not started by Steam** are still the desktop to Steam, so X opens a keyboard there too. Add such a game to
  Steam, or take "Show Keyboard" off X in Steam's desktop layout.
- **Gamepads** type too once the keyboard is open, but Xbox button + X does not open it next to Steam, and the right
  stick may move the mouse as well. Not tried with a real one yet.
- Steam makes the trackpads click only when pressed harder. Thumbdeck remembers how hard you click
  without Steam, so type a few letters by clicking the pads with Steam closed first.

If the controls ever act oddly afterwards, restart Steam or run:

    steam steam://forceinputappid/413080; sleep 1; steam steam://forceinputappid/0

## Differences from Steam's keyboard

- The emoji key opens KDE's emoji picker; there are no Steam stickers.
- It is smaller unless you pick the standard size.
- The small Ctrl, Alt, Super and Esc labels, the back button hints, and the Fn layer are additions.
- The smiley, globe, Paste and Tab act when you let go, as holding them means something else.
- Holding a key offers accents from the system's lists, not Steam's own.
- No Chinese/Japanese/Korean word input.
- While Thumbdeck waits in the background it holds the controller, so games started without Steam do
  not see the Deck's gamepad. Set `steam_x = 0` (and open it from the menu) or use `setup.sh disable`.
- System Settings switches the trackpads off for 5 to 10 seconds at a time while it is open (it looks
  for game controllers). While Thumbdeck waits it notices that and switches them on again. Otherwise it only listens while hidden.

## Dev diary

[DEV_DIARY.txt](../DEV_DIARY.txt) tells how it works and why, and what was tried and given up. It also ships with the program.
The full history up to 0.20.0 is in [DEV_DIARY_V1.txt](DEV_DIARY_V1.txt).

## Build

    make && make test && make dist
    make build/test-fakeinput && dbus-run-session -- python3 tests/kde.py dist/thumbdeck-VERSION
    tests/pad_kernel.sh VMLINUZ JOYDEV_KO

Needs wayland, cairo, pango, fontconfig, xkbcommon and systemd (D-Bus) development files; tests need sway and grim. The
second line tests it as a virtual keyboard and needs Plasma 6. The last one tests gamepads on a real kernel in a small
virtual machine (qemu).

`packaging/make-appimage.sh` packs the AppImage. Pushing a new `VERSION` to `main` makes GitHub build and publish both.

