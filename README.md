# Deckboard

An on-screen keyboard for the Steam Deck's Desktop Mode that works **while Steam is closed**.
It has the layout, colours and controls of Steam's own keyboard. While Steam is running it steps
aside completely, so STEAM + X always gives you a keyboard: Steam's or this one.

It is a small native program written from scratch. It contains no Valve code or artwork. If Steam is
installed, its font is loaded from your own Steam folder.

## Install

Needs SteamOS 3.8 or newer (Wayland desktop). No root and no changes to the system partition.

    ./setup.sh

Close Steam, press **STEAM + X**. You can also start "Deckboard" from the app menu or pin it to the taskbar.

## Controls

| Control | Does |
|---|---|
| STEAM + X | open / close |
| trackpads | one cursor each; click the pad, or pull L2 / R2, to press the key |
| L2 (left pad not touched) | Shift while held |
| R2 (right pad not touched) | Enter |
| X / Y | Backspace (hold to repeat) / Space |
| L3 | Caps Lock |
| D-pad or left stick, A | move the highlight, press the key |
| Menu button | move between bottom and top |
| B | close |
| hold a key | Shift and AltGr characters of that key |
| Shift key once / twice | next letter only / locked |
| touchscreen, mouse | work too |
| **extra:** hold L4 / R4 / L5, press R5 | Ctrl / Alt / Meta, Esc |

The extras use buttons Steam's keyboard leaves alone. Turn them off with `grips = 0`.

Keys show and type whatever layout is set in System Settings > Keyboard; the globe key switches layouts.

## Going back to an older version

Nothing is deleted. Every version stays in `~/.local/share/deckboard/versions/`.

    ~/.local/share/deckboard/current/setup.sh list
    ~/.local/share/deckboard/current/setup.sh use 0.1.0
    ~/.local/share/deckboard/current/setup.sh disable
    ~/.local/share/deckboard/current/setup.sh check

Settings: `~/.config/deckboard/config` (never overwritten by updates).

## Differences from Steam's keyboard

- The emoji key opens KDE's emoji picker; there are no Steam stickers.
- Holding a key offers what your layout can type, not Steam's fixed list of accents.
- No Chinese/Japanese/Korean word suggestions, no colour themes yet.
- While Deckboard waits in the background it holds the controller, so games started without Steam do
  not see the Deck's gamepad. Set `steam_x = 0` (and open it from the menu) or use `setup.sh disable`.

## Dev diary

[DEV_DIARY.txt](DEV_DIARY.txt) records the key decisions and discoveries, and why. It also ships with the program.

## Build

    make && make test && make dist

Needs wayland, cairo, pango, fontconfig, xkbcommon development files; tests need sway and grim.
