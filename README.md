# <img src="packaging/thumbdeck.svg" width="40" alt=""> Thumbdeck Keyboard

An on-screen keyboard for the Steam Deck's Desktop Mode that works **without Steam**.
It has the layout, colours and controls of Steam's own keyboard. STEAM + X always gives you a
keyboard: Steam's while Steam is running, otherwise this one.

![Thumbdeck with one cursor for each thumb](docs/images/trackpads.png)

It is a small native program written from scratch. It contains no Valve code or artwork. If Steam is
installed, its font is loaded from your own Steam folder.

**Made with AI:** the ideas, the design decisions and the testing on real devices are by matyaash; the code was written
by Claude, an AI assistant. The [dev diary](DEV_DIARY.txt) tells what was decided and why.

Up to version 0.16.1 it was called Deckboard. Updating keeps your settings, themes and everything else.

## Install

Needs SteamOS 3.8 or newer, or another recent Linux with KDE Plasma 6 on Wayland. No root and no changes to the system partition.

Download **[Thumbdeck-Keyboard-x86_64.AppImage](https://github.com/matyaash/thumbdeck-keyboard/releases/latest/download/Thumbdeck-Keyboard-x86_64.AppImage)**
and open it. If KDE does not want to run it: right click > Properties > Permissions > allow executing. It unpacks the
keyboard into your home folder; open it again to update or remove it.

It starts with a short introduction, installs the keyboard, and then lets you choose a theme, size,
vibration and the rest with a live preview. Or keep the defaults. Open it again to change them.

![Choosing a theme with a live preview](docs/images/installer-themes.png)

Keep the AppImage. When it is replaced by a newer one, by its own "Check for updates" or by
[Gear Lever](https://github.com/mijorus/gearlever), the keyboard follows at the next login or when you open it. If
you delete it, you are asked at the next login whether the keyboard should go too.

Or without AppImage: unpack `thumbdeck-VERSION.tar.gz` from the
[releases](https://github.com/matyaash/thumbdeck-keyboard/releases) and run

    ./setup.sh

Pick Thumbdeck Keyboard under **System Settings > Keyboard > Virtual Keyboard**, close Steam and press **STEAM + X**. You can also start "Thumbdeck Keyboard" from the app menu or pin it to the taskbar.

## Use it as KDE's virtual keyboard

It is listed as "Thumbdeck Keyboard" under **System Settings > Keyboard > Virtual Keyboard**. Pick it there and:

- tapping a text field with a finger opens it, leaving the field closes it; a mouse click does not open it;
- windows make room, so the keyboard does not cover what you type;
- STEAM + X still opens it anywhere, also without a text field.

![Thumbdeck in KDE's list of virtual keyboards](docs/images/kde-list.png)

If you pick another keyboard or "None", Thumbdeck is off, STEAM + X included. Only starting it from the
app menu still shows it, until you close it.

While Steam runs, Thumbdeck steps aside and STEAM + X gives you Steam's keyboard. Within about two
seconds of Steam closing, Thumbdeck is back. See also [Together with Steam](#together-with-steam-experimental).

A keyboard opened by a text field stays in that mode when you move it: at the top it lies over the
window, and back at the bottom windows make room again. One opened with STEAM + X is always an overlay.

## Controls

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
down, for Alt+Tab or Ctrl+click), once more they are off. They add up. Or hold one and press another key.

**Shift + Paste** opens the Fn layer: Esc and F1 to F12 in the number row, Print Screen, Insert, Delete, Home,
End, Page Up, Page Down and the four arrows on the letters, and Ctrl, Alt, Super and Menu in the bottom row
with a normal press. It stays until you press Fn again.

![The Fn layer](docs/images/fn-layer.png)

### Xbox, PlayStation and other gamepads

The two sticks stand in for the Deck's trackpads, on a docked Deck or on a PC with KDE (Wayland).
Several can be connected at once. The keys show the names of the gamepad used last.

![With an Xbox controller](docs/images/xbox.png)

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

**Shift + globe** opens the settings page. Every way of typing works there; B or "Done" goes back. A change
counts at once and is saved.

![The settings page](docs/images/settings.png)

| Setting | Choices |
|---|---|
| Theme for both hands, left hand, right hand | see [Themes](#themes) |
| Sticks rest in the middle | how long after letting go a trigger still types there, instead of Shift or Enter: off, 0.5, 1 or 2 seconds |
| Size | compact, or standard: as large as Steam's keyboard |
| Vibration | of the trackpads: off, light, normal, strong |
| Use with Steam | see [Together with Steam](#together-with-steam-experimental) |

The standard size:

![Thumbdeck as large as Steam's keyboard](docs/images/standard-size.png)

The same settings in the window of the AppImage:

![The settings in the AppImage's window](docs/images/installer-settings.png)

These and a few more are in `~/.config/thumbdeck/config`. After changing that file by hand, run
`~/.local/share/thumbdeck/current/setup.sh restart`.

## Themes

Steam's look is the default. Nine more are in the window of the AppImage, and on the settings page. They are in an
order in which neighbors go well together:

![All ten themes](docs/images/themes.png)

Each hand can have its own theme, which shows what it reaches. With gamepad sticks the border is clear, as
each key belongs to one stick. With trackpads, which overlap, the themes fade into each other:

![A theme for each hand](docs/images/colors.png)

Two more you make yourself, in the window of the AppImage: pick a color for the keys and one for the highlight, and
the rest is made to fit, or choose all six. They can start from any other theme, and be copied and pasted.

![The editor for a custom theme](docs/images/installer-custom.png)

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

![The Czech layout](docs/images/czech.png)

Chinese, Japanese and Korean word input needs a separate program such as Fcitx.

## Going back, turning it off, removing it

Only one version is installed: installing removes the one before, your settings stay. To go back, open the
AppImage of an older [release](https://github.com/matyaash/thumbdeck-keyboard/releases), or run `setup.sh` of an older download.

    ~/.local/share/thumbdeck/current/setup.sh disable
    ~/.local/share/thumbdeck/current/setup.sh check
    ~/.local/share/thumbdeck/current/setup.sh uninstall

`uninstall` removes the program, the menu entries and the settings.

## Together with Steam (experimental)

Off by default, because Steam keeps control of the buttons and the mouse. To try it, pick "Trackpads too"
on the [settings page](#settings).

- A tap on a text field then opens Thumbdeck while Steam runs. STEAM + X opens Steam's keyboard, and
  Thumbdeck stays away as long as that is on screen.
- Both trackpads type, clicked or with L2 / R2. The other buttons do what Steam's desktop layout says:
  by default A is Enter, B Escape, Y Space, L1 Ctrl, R1 Alt, D-pad and left stick are arrow keys and
  the right stick moves the mouse.
- Steam makes the trackpads click only when pressed harder. Thumbdeck remembers how hard you click
  without Steam, so type a few letters by clicking the pads with Steam closed first.
- For Ctrl, Alt, Super and Esc on the back buttons, switch off "Enable Back Grip Buttons" in Steam's
  desktop layout and set `steam_grips = 1`.
- "Touch, mouse" leaves the trackpads to Steam.

## Differences from Steam's keyboard

- The emoji key opens KDE's emoji picker; there are no Steam stickers.
- It is smaller unless you pick the standard size.
- The small Ctrl, Alt, Super and Esc labels, the back button hints, the Fn layer and the settings page are additions.
- The smiley, globe, Paste and Tab act when you let go, as holding them means something else.
- Holding a key offers accents from the system's lists, not Steam's own.
- No Chinese/Japanese/Korean word input.
- While Thumbdeck waits in the background it holds the controller, so games started without Steam do
  not see the Deck's gamepad. Set `steam_x = 0` (and open it from the menu) or use `setup.sh disable`.
- System Settings switches the trackpads off for 5 to 10 seconds at a time while it is open (it looks
  for game controllers). While Thumbdeck waits it notices that and switches them on again. Otherwise it only listens while hidden.

## Dev diary

[DEV_DIARY.txt](DEV_DIARY.txt) records the key decisions and discoveries, and why. It also ships with the program.

## Build

    make && make test && make dist
    make build/test-fakeinput && dbus-run-session -- python3 tests/kde.py dist/thumbdeck-VERSION

    tests/pad_kernel.sh VMLINUZ JOYDEV_KO

`packaging/make-appimage.sh` packs the AppImage. Pushing a new `VERSION` to `main` makes GitHub build and publish both.

The last line tests gamepads on a real kernel in a small virtual machine (qemu).

Needs wayland, cairo, pango, fontconfig, xkbcommon and systemd (D-Bus) development files; tests need sway and grim. The
second line tests it as a virtual keyboard and needs Plasma 6.

## License

[BSD 2-Clause](LICENSE). Some themes use the colors of well-known palettes, see [THEME-LICENSES.txt](THEME-LICENSES.txt). The Wayland protocol files (`proto/*.xml` and `tests/*.xml`) come from other projects and
keep their own, similarly open licenses, which are written in each file.
