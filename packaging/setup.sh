#!/bin/bash
# Installs Deckboard into your home folder. No root, no changes to SteamOS itself.
# Nothing is ever deleted or overwritten: each version gets its own folder and
# replaced files are kept with a date in their name.
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
base=$HOME/.local/share/deckboard
# Versions before 0.4.1 also started at login, whatever keyboard was picked.
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard.desktop
menu=$HOME/.local/share/applications/deckboard.desktop
# This one lists Deckboard under System Settings > Keyboard > Virtual Keyboard.
listing=$HOME/.local/share/applications/deckboard-virtual-keyboard.desktop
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
vk() { busctl --user "$1" org.kde.KWin /VirtualKeyboard org.kde.kwin.VirtualKeyboard enabled "${@:2}" 2>/dev/null; }
selected() { # is Deckboard the virtual keyboard picked in System Settings?
	local rc=${XDG_CONFIG_HOME:-$HOME/.config}/kwinrc
	[ -f "$listing" ] && sed -n '/^\[Wayland\]/,/^\[/p' "$rc" 2>/dev/null | grep -q '^InputMethod.*/deckboard-virtual-keyboard.desktop$'
}
on_kde() { case ${XDG_CURRENT_DESKTOP:-} in *KDE*) ;; *) return 1 ;; esac; }
start() {
	if selected && [ "$(vk get-property)" = "b true" ]; then
		vk set-property b false; vk set-property b true # KDE runs it, so KDE restarts it
	elif [ -n "${WAYLAND_DISPLAY:-}" ] && ! on_kde; then
		setsid -f "$base/current/deckboard" daemon </dev/null >>"$base/log" 2>&1
	fi
}
list_in_settings() {
	write "$listing" <<EOF
[Desktop Entry]
Type=Application
Name=Deckboard
Comment=Steam Deck keyboard with trackpad controls
Exec="$base/current/deckboard" daemon
Icon=input-keyboard-virtual
NoDisplay=true
X-KDE-Wayland-VirtualKeyboard=true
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
	if [ ! -w /dev/uinput ]; then
		ok=0
		echo "PROBLEM: no permission to type (/dev/uinput). SteamOS allows this, other systems may not."
		echo "  To allow it for whoever sits at this computer, run these two lines, then restart:"
		echo "    echo 'KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"' | sudo tee /etc/udev/rules.d/60-deckboard.rules"
		echo "    echo uinput | sudo tee /etc/modules-load.d/deckboard.conf"
	fi
	local pad=0 h
	grep -qsE 'Jupiter|Galileo' /sys/class/dmi/id/product_name || pad=1 # not a Steam Deck
	for h in /sys/class/hidraw/*; do
		grep -qs '000028DE:00001205' "$h/device/uevent" && [ -w "/dev/$(basename "$h")" ] && pad=1
	done
	[ $pad = 1 ] || { echo "PROBLEM: cannot access the Deck's controls"; ok=0; }
	[ "${XDG_SESSION_TYPE:-}" = wayland ] || { echo "PROBLEM: this is not a Wayland session (you have '${XDG_SESSION_TYPE:-none}'); SteamOS 3.8 or newer uses it by default, elsewhere pick \"Plasma (Wayland)\" when logging in"; ok=0; }
	if [ -n "${WAYLAND_DISPLAY:-}" ] && { ! on_kde || { selected && [ "$(vk get-property)" = "b true" ]; }; }; then
		sleep 1
		pgrep -r D,R,S -u "$(id -u)" -x deckboard >/dev/null || { echo "PROBLEM: Deckboard is not running. Last messages:"; tail -n 5 "$base/log" 2>/dev/null || true; ok=0; }
	fi
	if selected; then echo "Deckboard is the virtual keyboard selected in System Settings."; fi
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
	rm -f -- "$auto"
	list_in_settings
	use "$v"
	check
	if on_kde && ! selected; then
		echo "Last step: pick Deckboard in System Settings > Keyboard > Virtual Keyboard. It stays off while another keyboard or None is picked."
	fi
	echo "Then close Steam and press STEAM + X. On an ordinary gamepad: Xbox, PS or Home button + X (square on PlayStation)."
	;;
list) list ;;
use) use "${2:?which version? see: setup.sh list}" ;;
check) check ;;
disable) stop; rm -f -- "$auto"; keep "$listing"; echo "Deckboard is off and will not start by itself. All files are kept. Turn on again: setup.sh enable" ;;
enable) list_in_settings; start; if ! on_kde || selected; then echo "Deckboard is on."; else echo "Deckboard is on the list again: System Settings > Keyboard > Virtual Keyboard."; fi ;;
*) echo "usage: setup.sh [install|list|use VERSION|check|disable|enable]"; exit 2 ;;
esac
