#!/bin/bash
# Installs Deckboard into your home folder. No root, no changes to SteamOS itself.
# Only this version stays installed. "setup.sh uninstall" removes everything.
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
base=$HOME/.local/share/deckboard
menu=$HOME/.local/share/applications/deckboard.desktop
# This one lists Deckboard under System Settings > Keyboard > Virtual Keyboard.
listing=$HOME/.local/share/applications/deckboard-virtual-keyboard.desktop
conf=${XDG_CONFIG_HOME:-$HOME/.config}/deckboard/config

# Write stdin to $1, as a new file: KDE does not notice when an existing menu entry is changed.
write() { mkdir -p "$(dirname "$1")"; cat >"$1.new"; mv -f -- "$1.new" "$1"; }
refresh() { ! command -v kbuildsycoca6 >/dev/null || kbuildsycoca6 >/dev/null 2>&1 || true; } # KDE's list of apps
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
		# KDE runs it, so KDE restarts it: when it is picked again.
		pick ""
		for _ in {1..30}; do [ "$(vk available)" = "b false" ] && break; sleep .1; done
		pick "$listing"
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
Icon=$base/current/deckboard.svg
NoDisplay=true
X-KDE-Wayland-VirtualKeyboard=true
EOF
}
# Remove the versions that are not in use. Going back: run setup.sh of an older download.
cleanup() {
	local d gone=""
	for d in "$base"/versions/*/; do
		d=${d%/}
		if [ "$(basename "$d")" = "$1" ] || [ ! -f "$d/setup.sh" ] || [ ! -e "$d/deckboard" ]; then continue; fi
		rm -rf -- "$d"; gone="$gone $(basename "$d")"
	done
	rm -rf -- "$base/kept" # menu entries that versions before 0.4.2 had put aside
	if [ -n "$gone" ]; then echo "Removed older versions:$gone"; fi
}
uninstall() {
	if selected; then # or KDE would go on looking for it
		pick "" ||
			echo "Please pick another virtual keyboard or None in System Settings yourself."
	fi
	stop
	rm -f -- "$menu" "$listing" "$conf"
	rm -f -- "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard-appimage.desktop" # see appimage.sh
	rmdir -- "$(dirname "$conf")" 2>/dev/null || true
	rm -rf -- "$base"
	refresh
	echo "Deckboard, its settings are removed."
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
	pgrep -x steam >/dev/null && echo "Note: Steam is running, so STEAM + X opens Steam's keyboard. Deckboard is for when Steam is closed."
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
	if [ ! -d "$dst" ] || [ -n "${replace:-}" ]; then
		mkdir -p "$base/versions"
		rm -rf -- "$dst.new"
		cp -r "$here" "$dst.new" # complete before the old one goes
		rm -rf -- "$dst"
		mv -- "$dst.new" "$dst"
	fi
	[ -e "$conf" ] || { mkdir -p "$(dirname "$conf")"; cp "$here/config.example" "$conf"; }
	# 0.6.0 to 0.8.1 wrote "with_steam = 1" here by themselves. Once only: the comment changes too.
	sed -i '/^# .*0 = step aside completely/{N;s/^.*\nwith_steam = 1$/# 2 = only touch or mouse, 0 = off, the default since 0.9.0\nwith_steam = 0/}' "$conf"
	write "$menu" <<EOF
[Desktop Entry]
Type=Application
Name=Deckboard
GenericName=On-screen keyboard
Comment=Show or hide the on-screen keyboard
Exec="$base/current/deckboard" toggle
Icon=$base/current/deckboard.svg
Categories=Utility;Accessibility;
EOF
	list_in_settings
	refresh
	stop
	ln -sfn "versions/$v" "$base/current"
	start
	echo "Installed version $v"
	cleanup "$v"
	check
	if on_kde && ! selected; then
		echo "Last step: pick Deckboard in System Settings > Keyboard > Virtual Keyboard. It stays off while another keyboard or None is picked."
	fi
	echo "Then close Steam and press STEAM + X. On an ordinary gamepad: Xbox, PS or Home button + X (square on PlayStation)."
	;;
restart) stop; start ;; # after changing the settings file by hand
check) check ;;
disable) stop; rm -f -- "$listing"; refresh; echo "Deckboard is off and will not start by itself. It is still installed. Turn on again: setup.sh enable" ;;
enable) list_in_settings; refresh; start; if ! on_kde || selected; then echo "Deckboard is on."; else echo "Deckboard is on the list again: System Settings > Keyboard > Virtual Keyboard."; fi ;;
uninstall) uninstall ;;
*) echo "usage: setup.sh [install|restart|check|disable|enable|uninstall]"; exit 2 ;;
esac
