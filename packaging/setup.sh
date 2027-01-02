#!/bin/bash
# Installs Thumbdeck Keyboard into your home folder. No root, no changes to SteamOS itself.
# Only this version stays installed. "setup.sh uninstall" removes everything.
set -euo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
base=$HOME/.local/share/thumbdeck
menu=$HOME/.local/share/applications/thumbdeck.desktop
# This one lists Thumbdeck under System Settings > Keyboard > Virtual Keyboard.
listing=$HOME/.local/share/applications/thumbdeck-virtual-keyboard.desktop
conf=${XDG_CONFIG_HOME:-$HOME/.config}/thumbdeck/config
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/thumbdeck-appimage.desktop # see appimage.sh
# Up to 0.16.1 this was called Deckboard.
old_base=$HOME/.local/share/deckboard
old_conf=${XDG_CONFIG_HOME:-$HOME/.config}/deckboard/config
old_menu=$HOME/.local/share/applications/deckboard.desktop
old_listing=$HOME/.local/share/applications/deckboard-virtual-keyboard.desktop
old_auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard-appimage.desktop

# Write stdin to $1, as a new file: KDE does not notice when an existing menu entry is changed.
write() { mkdir -p "$(dirname "$1")"; cat >"$1.new"; mv -f -- "$1.new" "$1"; }
refresh() { ! command -v kbuildsycoca6 >/dev/null || kbuildsycoca6 >/dev/null 2>&1 || true; } # KDE's list of apps
stop() { [ -x "$base/current/thumbdeck" ] && "$base/current/thumbdeck" quit 2>/dev/null || true; sleep .3; }
vk() { busctl --user get-property org.kde.KWin /VirtualKeyboard org.kde.kwin.VirtualKeyboard "$1" 2>/dev/null; }
pick() {
	kwriteconfig6 --notify --file kwinrc --group Wayland --key InputMethod "$1" || return
	# About once in 100 times it saves the choice but does not tell KDE. Telling it twice is harmless.
	busctl --user emit /kwinrc org.kde.kconfig.notify ConfigChanged 'a{saay}' 1 Wayland 1 \
		11 73 110 112 117 116 77 101 116 104 111 100 2>/dev/null || true # "InputMethod"
}
selected() { # is Thumbdeck (or the entry given) the virtual keyboard picked in System Settings?
	local entry=${1:-$listing}
	local rc=${XDG_CONFIG_HOME:-$HOME/.config}/kwinrc
	[ -f "$entry" ] && sed -n '/^\[Wayland\]/,/^\[/p' "$rc" 2>/dev/null | grep -q "^InputMethod.*/$(basename "$entry")$"
}
unpick() { pick "" && for _ in {1..30}; do [ "$(vk available)" = "b true" ] || break; sleep .1; done; }
on_kde() { case ${XDG_CURRENT_DESKTOP:-} in *KDE*) ;; *) return 1 ;; esac; }
start() {
	if selected && [ -n "$(vk available)" ]; then
		# KDE runs it, so KDE restarts it: when it is picked again.
		unpick
		pick "$listing"
	elif [ -n "${WAYLAND_DISPLAY:-}" ] && ! on_kde; then
		setsid -f "$base/current/thumbdeck" daemon </dev/null >>"$base/log" 2>&1
	fi
}
list_in_settings() {
	write "$listing" <<EOF
[Desktop Entry]
Type=Application
Name=Thumbdeck Keyboard
Comment=Steam Deck keyboard with trackpad controls
Exec="$base/current/thumbdeck" daemon
Icon=$base/current/thumbdeck.svg
NoDisplay=true
X-KDE-Wayland-VirtualKeyboard=true
EOF
}
# Remove the versions that are not in use. Going back: run setup.sh of an older download.
cleanup() {
	local d gone=""
	for d in "$base"/versions/*/; do
		d=${d%/}
		if [ "$(basename "$d")" = "$1" ] || [ ! -f "$d/setup.sh" ] || [ ! -e "$d/thumbdeck" ]; then continue; fi
		rm -rf -- "$d"; gone="$gone $(basename "$d")"
	done
	rm -rf -- "$base/kept" # menu entries that versions before 0.4.2 had put aside
	if [ -n "$gone" ]; then echo "Removed older versions:$gone"; fi
}
# Deckboard's settings, before anything else is written.
take_over() {
	if [ -f "$old_conf" ] && [ ! -e "$conf" ]; then
		mkdir -p "$(dirname "$conf")"
		sed '/^#/{s/Deckboard/Thumbdeck/g;s/deckboard/thumbdeck/g}' "$old_conf" >"$conf"
	fi
	mkdir -p "$base"
	local f
	for f in appimage click-force; do
		if [ -f "$old_base/$f" ] && [ ! -e "$base/$f" ]; then cp -p "$old_base/$f" "$base/$f"; fi
	done
	if [ -f "$old_auto" ] && [ ! -e "$auto" ]; then
		sed 's#share/deckboard/#share/thumbdeck/#;s/^Name=Deckboard/Name=Thumbdeck/' "$old_auto" >"$auto"
	fi
}
# Once Thumbdeck is in place: pick it where Deckboard was picked, and remove Deckboard.
replace_old() {
	[ -e "$old_base/current/deckboard" ] || [ -e "$old_listing" ] || [ -e "$old_conf" ] || return 0
	if selected "$old_listing"; then picked=1; unpick || true; fi
	"$old_base/current/deckboard" quit 2>/dev/null || true
	if [ -n "$picked" ]; then pick "$listing" || true; fi
	rm -f -- "$old_menu" "$old_listing" "$old_auto" "$old_conf"
	rmdir -- "$(dirname "$old_conf")" 2>/dev/null || true
	rm -rf -- "$old_base"
	refresh
	echo "Deckboard is now called Thumbdeck Keyboard. Your settings have moved along."
}
uninstall() {
	if selected; then # or KDE would go on looking for it
		pick "" ||
			echo "Please pick another virtual keyboard or None in System Settings yourself."
	fi
	stop
	rm -f -- "$menu" "$listing" "$conf"
	rm -f -- "$auto"
	rmdir -- "$(dirname "$conf")" 2>/dev/null || true
	rm -rf -- "$base"
	refresh
	echo "Thumbdeck, its settings are removed."
	local given=() f
	for f in /etc/udev/rules.d/60-{thumbdeck,deckboard}.rules /etc/modules-load.d/{thumbdeck,deckboard}.conf; do [ ! -e "$f" ] || given+=("$f"); done
	if [ ${#given[@]} -gt 0 ]; then
		echo "The permission you gave it is still there. To take it back:"
		echo "    sudo rm -f ${given[*]}"
	fi
}
check() {
	local ok=1
	if ldd "$base/current/thumbdeck" | grep "not found"; then echo "PROBLEM: libraries above are missing"; ok=0; fi
	if [ ! -w /dev/uinput ]; then
		ok=0
		echo "PROBLEM: no permission to type (/dev/uinput). SteamOS allows this, other systems may not."
		echo "  To allow it for whoever sits at this computer, run these two lines, then restart:"
		echo "    echo 'KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"' | sudo tee /etc/udev/rules.d/60-thumbdeck.rules"
		echo "    echo uinput | sudo tee /etc/modules-load.d/thumbdeck.conf"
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
		pgrep -r D,R,S -u "$(id -u)" -x thumbdeck >/dev/null || { echo "PROBLEM: Thumbdeck is not running. Last messages:"; tail -n 5 "$base/log" 2>/dev/null || true; ok=0; }
	fi
	if selected; then echo "Thumbdeck is the virtual keyboard selected in System Settings."; fi
	pgrep -x steam >/dev/null && echo "Note: Steam is running. Thumbdeck stays closed then, unless you choose otherwise in its settings (Use with Steam)."
	[ $ok = 1 ] && echo "All checks passed."
	return 0
}

case ${1:-install} in
install)
	v=$(cat "$here/VERSION")
	dst=$base/versions/$v
	if [ -d "$dst" ] && ! cmp -s "$here/thumbdeck" "$dst/thumbdeck"; then
		replace=1 # same number, different build
	fi
	if [ ! -d "$dst" ] || [ -n "${replace:-}" ]; then
		mkdir -p "$base/versions"
		rm -rf -- "$dst.new"
		cp -r "$here" "$dst.new" # complete before the old one goes
		rm -rf -- "$dst"
		mv -- "$dst.new" "$dst"
	fi
	take_over
	[ -e "$conf" ] || { mkdir -p "$(dirname "$conf")"; cp "$here/config.example" "$conf"; }
	# 0.6.0 to 0.8.1 wrote "with_steam = 1" here by themselves. Once only: the comment changes too.
	sed -i '/^# .*0 = step aside completely/{N;s/^.*\nwith_steam = 1$/# 0 = Steam only, the default since 0.9.0\nwith_steam = 0/}' "$conf"
	# Since 0.20.0 with_steam means something else. The comments of an older file would mislead.
	sed -i -e "s/^# Experimental: use Thumbdeck while Steam runs\..*/# Experimental: which keyboard while Steam runs? In games started by Steam it is always Steam's./" \
		-e "s/^# 1 = type with both trackpads (Steam.*/# 0 = Steam only; 1 = side by side: X and STEAM + X open Steam's, a text field opens Thumbdeck;/" \
		-e 's/^# 2 = only touch or mouse$/# 3 = Thumbdeck only/;s/^with_steam = 2$/with_steam = 1/' \
		-e '/^# 3 = all controls: while Thumbdeck is open/d;/^#     desktop, and gets its own back/d' \
		-e '/^# With with_steam = 1: 1 = the back buttons/d;/^# Buttons" in Steam (Settings/d;/^steam_grips *=/d' "$conf"
	write "$menu" <<EOF
[Desktop Entry]
Type=Application
Name=Thumbdeck Keyboard
GenericName=On-screen keyboard
Comment=Show or hide the on-screen keyboard
Exec="$base/current/thumbdeck" toggle
Icon=$base/current/thumbdeck.svg
Categories=Utility;Accessibility;
EOF
	list_in_settings
	refresh
	stop
	ln -sfn "versions/$v" "$base/current"
	picked=""
	replace_old
	[ -n "$picked" ] || start # else KDE has just started it
	echo "Installed version $v"
	cleanup "$v"
	check
	if on_kde && ! selected; then
		echo "Last step: pick Thumbdeck Keyboard in System Settings > Keyboard > Virtual Keyboard. It stays off while another keyboard or None is picked."
	fi
	echo "Then close Steam and press STEAM + X. On an ordinary gamepad: Xbox, PS or Home button + X (square on PlayStation)."
	;;
restart) stop; start ;; # after changing the settings file by hand
check) check ;;
disable) stop; rm -f -- "$listing"; refresh; echo "Thumbdeck is off and will not start by itself. It is still installed. Turn on again: setup.sh enable" ;;
enable) list_in_settings; refresh; start; if ! on_kde || selected; then echo "Thumbdeck is on."; else echo "Thumbdeck is on the list again: System Settings > Keyboard > Virtual Keyboard."; fi ;;
uninstall) uninstall ;;
*) echo "usage: setup.sh [install|restart|check|disable|enable|uninstall]"; exit 2 ;;
esac
