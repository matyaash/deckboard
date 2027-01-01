# <img src="packaging/thumbdeck.svg" width="40" alt=""> Thumbdeck Keyboard

**An on-screen keyboard you type on with both thumbs: on the trackpads of a Steam Deck, or with the two sticks of an
Xbox or PlayStation controller. For KDE Plasma, and it works without Steam.**

![Typing with the two sticks of a gamepad: each has its own cursor, its trigger presses the key](docs/images/demo.gif)

**[Download](#install)** · [Manual](docs/manual.md) · [Report a problem](https://github.com/matyaash/thumbdeck-keyboard/issues)

## What it is for

**Steam Deck, Desktop Mode.** STEAM + X opens a keyboard only while Steam is running. With Steam closed, this one takes
over: the same layout, look and controls, and your memory and processor stay free for other things.

**Home theater PC, or any PC with a gamepad.** Search, log in and type an address from the couch. Each stick has its own
cursor on its half of the keyboard, and its trigger presses the key. Steam does not even need to be installed.

## What you get

- **Two cursors.** Both thumbs type, instead of one highlight that walks from key to key.
- **A real part of KDE.** Pick it as the virtual keyboard: it opens when you tap a text field, and windows make room for it.
- **Every key.** Ctrl, Alt, Super, Esc, F1 to F12, arrows, Home, End, Delete and Print Screen.
- **Your languages.** It uses the keyboard layouts you set in KDE. Hold a key for accents.
- **Touch and mouse** work too.
- **Small and quiet.** One program of about 200 KB, without a toolkit. While hidden it only waits for its buttons.
- **Ten themes**, one for each hand if you like, and two you make yourself.

![The ten themes](docs/images/themes.png)

## Install

You need **KDE Plasma 6 on Wayland**, up to date: SteamOS 3.8 or newer, CachyOS, or another recent Linux. It is tested on
Plasma 6.7, a Steam Deck, and CachyOS with an Xbox controller. It goes into your home folder only.

1. Download **[Thumbdeck-Keyboard-x86_64.AppImage](https://github.com/matyaash/thumbdeck-keyboard/releases/latest/download/Thumbdeck-Keyboard-x86_64.AppImage)** (about 1 MB).
2. Open it. If KDE does not want to run it: right click > Properties > Permissions > allow executing.
3. It shows you around, installs the keyboard, and lets you choose theme, size and vibration with a live preview.
4. Pick **Thumbdeck Keyboard** under **System Settings > Keyboard > Virtual Keyboard**. The last page has a button that
   opens it.

On a PC it may also need permission to type. The installer then shows the two commands for that. They need your password;
nothing else does. Restart the PC afterwards.

Keep the file: open it again to update, change the settings or remove everything.

On **CachyOS and Arch** you can [build a package](docs/manual.md#as-a-package-on-arch-and-cachyos) instead.

![Choosing a theme with a live preview](docs/images/installer-themes.png)

## First steps

| | Steam Deck | Xbox | PlayStation |
|---|---|---|---|
| open / close | STEAM + X | Xbox button + X | PS button + square |
| move the two cursors | trackpads | sticks | sticks |
| press the key under a cursor | click the pad, or L2 / R2 | LT / RT | L2 / R2 |
| Shift / Enter, with that thumb away | L2 / R2 | LT / RT | L2 / R2 |
| Backspace / Space | X / Y | X / Y | square / triangle |
| one key at a time | D-pad, A | D-pad, A | D-pad, cross |
| close | B | B | circle |

**Shift + globe** opens the settings, **Shift + Paste** the F keys and arrows. For Ctrl, Alt, Super and Esc hold the
smiley, globe, Paste and Tab. The [manual](docs/manual.md) has the rest.

## Good to know

- **KDE Plasma only.** Other desktops are not tested. There is no X11 version.
- **While Steam runs, it steps aside** and STEAM + X opens Steam's own keyboard. To use Thumbdeck there too, pick
  "All controls" under ["Use with Steam"](docs/manual.md#together-with-steam-experimental) in the settings (experimental).
- **Steam Deck games without Steam:** while it waits in the background, games started without Steam do not see the Deck's
  own controls. [How to change that](docs/manual.md#differences-from-steams-keyboard). Other gamepads are not affected.
- **Chinese, Japanese and Korean** need a separate program such as Fcitx.

## Made with AI

The ideas, the design decisions and the testing on real devices are by matyaash; the code was written by Claude, an AI
assistant. The [dev diary](DEV_DIARY.txt) tells what was decided and why, mistakes included.

It contains no Valve code or artwork and is not connected to Valve. If Steam is installed, its font is loaded from your
own Steam folder.

Up to version 0.16.1 it was called Deckboard. Updating keeps your settings and themes.

## License

[BSD 2-Clause](LICENSE). Some themes use the colors of well-known palettes, see [THEME-LICENSES.txt](THEME-LICENSES.txt). The Wayland protocol files (`proto/*.xml` and `tests/*.xml`) come from other projects and
keep their own, similarly open licenses, which are written in each file.
