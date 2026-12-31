#!/bin/bash
# Installs Deckboard into your home folder. No root, no changes to SteamOS itself.
# Each version gets its own folder. The one used before stays, to step back to;
# older ones are removed. "setup.sh uninstall" removes everything.
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
base=$HOME/.local/share/deckboard
# Versions before 0.4.1 also started at login, whatever keyboard was picked.
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard.desktop
menu=$HOME/.local/share/applications/deckboard.desktop
# This one lists Deckboard under System Settings > Keyboard > Virtual Keyboard.
listing=$HOME/.local/share/applications/deckboard-virtual-keyboard.desktop
conf=${XDG_CONFIG_HOME:-$HOME/.config}/deckboard/config

write() { mkdir -p "$(dirname "$1")"; cat >"$1"; } # write stdin to $1
stop() { [ -x "$base/current/deckboard" ] && "$base/current/deckboard" quit 2>/dev/null || true; sleep .3; }
vk() { busctl --user get-property org.kde.KWin /VirtualKeyboard org.kde.kwin.VirtualKeyboard "$1" 2>/dev/null; }
pick() {
	kwriteconfig6 --notify --file kwinrc --group Wayland --key InputMethod "$1" || return
	# About once in 100 times it saves the choice but does not tell KDE. Telling it twice is harmless.
	busctl --user emit /kwinrc org.kde.kconfig.notify ConfigChanged 'a{saay}' 1 Wayland 1 \
		11 73 110 112 117 116 77 101 116 104 111 100 2>/dev/null || true # "InputMethod"
}
selected() { # is Deckboard the virtual keyboard picked in System Settings?
	local rc=${XDG_CONFIG_HOME:-$HOME/.config}/kwinrc
	[ -f "$listing" ] && sed -n '/^\[Wayland\]/,/^\[/p' "$rc" 2>/dev/null | grep -q '^InputMethod.*/deckboard-virtual-keyboard.desktop$'
}
on_kde() { case ${XDG_CURRENT_DESKTOP:-} in *KDE*) ;; *) return 1 ;; esac; }
start() {
	if selected && [ -n "$(vk available)" ]; then
		# KDE runs it, so KDE restarts it: when it is picked again. Plasma up to 6.6 can
		# also switch keyboards off ("enabled"), then there is nothing to restart.
		if [ "$(vk enabled)" != "b false" ]; then
			pick ""
			for _ in {1..30}; do [ "$(vk available)" = "b false" ] && break; sleep .1; done
			pick "$listing"
		fi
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
versions() { # all installed ones, oldest first
	local d
	for d in "$base"/versions/*/; do
		if [ -f "$d/setup.sh" ] && [ -x "$d/deckboard" ]; then basename "$d"; fi
	done | sort -V
}
list() {
	echo "Installed versions:"
	local cur; cur=$(readlink "$base/current" 2>/dev/null || true)
	versions | while read -r v; do
		[ "versions/$v" = "$cur" ] && echo "  $v  (in use)" || echo "  $v"
	done
}
# Remove all versions but $1 and the one used before it ($2, else the newest other one).
cleanup() {
	local v prev=${2:-} gone=""
	if [ -z "$prev" ] || [ "$prev" = "$1" ] || [ ! -x "$base/versions/$prev/deckboard" ]; then
		prev=$(versions | grep -vxF -e "$1" | tail -n 1 || true)
	fi
	while read -r v; do
		if [ "$v" = "$1" ] || [ "$v" = "$prev" ]; then continue; fi
		rm -rf -- "$base/versions/$v"; gone="$gone $v"
	done < <(versions)
	rm -rf -- "$base/kept" # menu entries that versions before 0.4.2 had put aside
	if [ -n "$gone" ]; then echo "Removed older versions:$gone"; fi
	if [ -n "$prev" ]; then echo "Kept to step back to: $prev"; fi
}
uninstall() {
	if selected; then # or KDE would go on looking for it
		pick "" ||
			echo "Please pick another virtual keyboard or None in System Settings yourself."
	fi
	stop
	rm -f -- "$auto" "$menu" "$listing" "$conf"
	rmdir -- "$(dirname "$conf")" 2>/dev/null || true
	rm -rf -- "$base"
	echo "Deckboard, its settings and all its versions are removed."
	if [ -e /etc/udev/rules.d/60-deckboard.rules ] || [ -e /etc/modules-load.d/deckboard.conf ]; then
		echo "The permission you gave it is still there. To take it back:"
		echo "    sudo rm -f /etc/udev/rules.d/60-deckboard.rules /etc/modules-load.d/deckboard.conf"
	fi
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
	pgrep -x steam >/dev/null && echo "Note: Steam is running, so STEAM + X opens Steam's keyboard. Deckboard opens when you tap a text field."
	[ $ok = 1 ] && echo "All checks passed."
	return 0
}

case ${1:-install} in
install)
	v=$(cat "$here/VERSION")
	dst=$base/versions/$v
	if [ -d "$dst" ] && ! cmp -s "$here/deckboard" "$dst/deckboard"; then
		replace=1 # same number, different build
	fi
	before=$(readlink "$base/current" 2>/dev/null || true); before=${before#versions/}
	if [ ! -d "$dst" ] || [ -n "${replace:-}" ]; then
		mkdir -p "$base/versions"
		rm -rf -- "$dst.new"
		cp -r "$here" "$dst.new" # complete before the old one goes
		rm -rf -- "$dst"
		mv -- "$dst.new" "$dst"
	fi
	[ -e "$conf" ] || { mkdir -p "$(dirname "$conf")"; cp "$here/config.example" "$conf"; }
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
	cleanup "$v" "$before"
	check
	if on_kde && ! selected; then
		echo "Last step: pick Deckboard in System Settings > Keyboard > Virtual Keyboard. It stays off while another keyboard or None is picked."
	fi
	echo "Then close Steam and press STEAM + X. On an ordinary gamepad: Xbox, PS or Home button + X (square on PlayStation)."
	;;
list) list ;;
use) use "${2:?which version? see: setup.sh list}" ;;
check) check ;;
disable) stop; rm -f -- "$auto"; rm -f -- "$listing"; echo "Deckboard is off and will not start by itself. It is still installed. Turn on again: setup.sh enable" ;;
enable) list_in_settings; start; if ! on_kde || selected; then echo "Deckboard is on."; else echo "Deckboard is on the list again: System Settings > Keyboard > Virtual Keyboard."; fi ;;
uninstall) uninstall ;;
*) echo "usage: setup.sh [install|list|use VERSION|check|disable|enable|uninstall]"; exit 2 ;;
esac
