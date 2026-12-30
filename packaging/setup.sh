#!/bin/bash
# Installs Deckboard into your home folder. No root, no changes to SteamOS itself.
# Nothing is ever deleted or overwritten: each version gets its own folder and
# replaced files are kept with a date in their name.
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
base=$HOME/.local/share/deckboard
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard.desktop
menu=$HOME/.local/share/applications/deckboard.desktop
stamp=$(date +%Y%m%d-%H%M%S)

keep() { # move an existing file or folder aside instead of replacing it
	if [ -e "$1" ] || [ -L "$1" ]; then
		mkdir -p "$base/kept"
		mv -n -- "$1" "$base/kept/$(basename "$1").$stamp"
	fi
}
write() { # write stdin to $1, keeping a different older file
	local new; new=$(cat)
	[ -f "$1" ] && [ "$(cat "$1")" = "$new" ] && return
	keep "$1"; mkdir -p "$(dirname "$1")"; printf '%s\n' "$new" >"$1"
}
stop() { [ -x "$base/current/deckboard" ] && "$base/current/deckboard" quit 2>/dev/null || true; sleep .3; }
start() {
	if [ -n "${WAYLAND_DISPLAY:-}" ]; then
		setsid -f "$base/current/deckboard" daemon </dev/null >>"$base/log" 2>&1
	fi
}
autostart() {
	write "$auto" <<EOF
[Desktop Entry]
Type=Application
Name=Deckboard
Comment=On-screen keyboard for when Steam is closed (STEAM + X)
Exec="$base/current/deckboard" daemon
Icon=input-keyboard-virtual
OnlyShowIn=KDE;
EOF
}
use() {
	[ -x "$base/versions/$1/deckboard" ] || { echo "No such version: $1"; list; exit 1; }
	stop
	ln -sfn "versions/$1" "$base/current" # only the pointer changes
	start
	echo "Now using version $1"
}
list() {
	echo "Installed versions:"
	local cur; cur=$(readlink "$base/current" 2>/dev/null || true)
	for v in "$base"/versions/*/; do
		v=$(basename "$v"); [ "versions/$v" = "$cur" ] && echo "  $v  (in use)" || echo "  $v"
	done
}
check() {
	local ok=1
	if ldd "$base/current/deckboard" | grep "not found"; then echo "PROBLEM: libraries above are missing"; ok=0; fi
	[ -w /dev/uinput ] || { echo "PROBLEM: no permission to type (/dev/uinput)"; ok=0; }
	local pad=0 h
	for h in /sys/class/hidraw/*; do
		grep -qs '000028DE:00001205' "$h/device/uevent" && [ -w "/dev/$(basename "$h")" ] && pad=1
	done
	[ $pad = 1 ] || { echo "PROBLEM: cannot access the Deck's controls"; ok=0; }
	[ "${XDG_SESSION_TYPE:-}" = wayland ] || { echo "PROBLEM: this is not a Wayland session (you have '${XDG_SESSION_TYPE:-none}'); SteamOS 3.8 or newer uses it by default"; ok=0; }
	if [ -n "${WAYLAND_DISPLAY:-}" ]; then
		sleep 1
		pgrep -r D,R,S -u "$(id -u)" -x deckboard >/dev/null || { echo "PROBLEM: Deckboard is not running. Last messages:"; tail -n 5 "$base/log" 2>/dev/null || true; ok=0; }
	fi
	pgrep -x steam >/dev/null && echo "Note: Steam is running, so Deckboard stays out of the way until you exit it."
	[ $ok = 1 ] && echo "All checks passed."
	return 0
}

case ${1:-install} in
install)
	v=$(cat "$here/VERSION")
	dst=$base/versions/$v
	if [ -d "$dst" ] && ! cmp -s "$here/deckboard" "$dst/deckboard"; then
		mv -n -- "$dst" "$dst-until-$stamp" # same number, different build: keep both
	fi
	if [ ! -d "$dst" ]; then
		mkdir -p "$base/versions"
		cp -r "$here" "$dst"
	fi
	cfg=${XDG_CONFIG_HOME:-$HOME/.config}/deckboard/config
	[ -e "$cfg" ] || { mkdir -p "$(dirname "$cfg")"; cp "$here/config.example" "$cfg"; }
	write "$menu" <<EOF
[Desktop Entry]
Type=Application
Name=Deckboard
GenericName=On-screen keyboard
Comment=Show or hide the on-screen keyboard
Exec="$base/current/deckboard" toggle
Icon=input-keyboard-virtual
Categories=Utility;Accessibility;
EOF
	autostart
	use "$v"
	check
	echo "Close Steam, then press STEAM + X."
	;;
list) list ;;
use) use "${2:?which version? see: setup.sh list}" ;;
check) check ;;
disable) stop; keep "$auto"; echo "Deckboard is off and will not start by itself. All files are kept. Turn on again: setup.sh enable" ;;
enable) autostart; start; echo "Deckboard is on." ;;
*) echo "usage: setup.sh [install|list|use VERSION|check|disable|enable]"; exit 2 ;;
esac
