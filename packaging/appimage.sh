#!/bin/bash
# What the AppImage does when it is opened: a small window to install, update and remove
# Deckboard. The keyboard itself is unpacked into the home folder by setup.sh, because KDE
# starts it from a fixed place. "appimage.sh login" runs at login from that place and follows
# the AppImage: a newer one (from Gear Lever, say) updates the keyboard too.
set -uo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
pkg=$here; [ -d "$here/pkg" ] && pkg=$here/pkg # inside the AppImage, else installed
base=$HOME/.local/share/deckboard
note=$base/appimage # line 1: where the AppImage is, line 2: what it looked like
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/deckboard-appimage.desktop
repo=${DECKBOARD_TEST_REPO:-https://github.com/matyaash/deckboard}
file=Deckboard-x86_64.AppImage

installed() { cat "$base/current/VERSION" 2>/dev/null; }
look() { stat -Lc '%s %Y' -- "$1" 2>/dev/null; }
newer() { [ "$1" != "$2" ] && [ "$(printf '%s\n' "$1" "$2" | sort -V | tail -n 1)" = "$1" ]; }
ask() { # text, then up to three buttons; prints the number of the one chosen, 0 for none
	local r=0
	case $# in
	2) kdialog --title Deckboard --icon "$pkg/deckboard.svg" --msgbox "$1" --ok-label "$2" ;;
	3) kdialog --title Deckboard --icon "$pkg/deckboard.svg" --yesno "$1" --yes-label "$2" --no-label "$3" ;;
	4) kdialog --title Deckboard --icon "$pkg/deckboard.svg" --yesnocancel "$1" --yes-label "$2" --no-label "$3" --cancel-label "$4" ;;
	esac 2>/dev/null || r=$?
	case $r in 0) echo 1 ;; 1) echo 2 ;; 2) echo $(($# == 4 ? 3 : 0)) ;; *) echo 0 ;; esac
}
say() { ask "$1" OK >/dev/null; }
notice() { kdialog --title Deckboard --passivepopup "$1" 10 2>/dev/null & }

remember() { # so that the login check knows the AppImage
	[ -n "${APPIMAGE:-}" ] && [ -d "$base" ] || return 0
	printf '%s\n%s\n' "$APPIMAGE" "$(look "$APPIMAGE")" >"$note"
	mkdir -p "$(dirname "$auto")"
	cat >"$auto" <<EOF
[Desktop Entry]
Type=Application
Name=Deckboard update check
Comment=Keeps the keyboard in step with its AppImage
Exec="$base/current/appimage.sh" login
Icon=input-keyboard-virtual
NoDisplay=true
OnlyShowIn=KDE;
EOF
}
install() { "$pkg/setup.sh" install 2>&1 && remember; }
install_window() {
	local out problems
	if ! out=$(install); then say "Installing did not work:"$'\n\n'"$out"; return 1; fi
	problems=$(printf '%s\n' "$out" | sed -n '/^PROBLEM/,$p' | grep -v '^Last step\|^Then close\|^Deckboard is the' || true)
	[ -z "$problems" ] || say "Deckboard is installed, but something is missing:"$'\n\n'"$problems"
	if printf '%s\n' "$out" | grep -q '^Last step'; then
		[ "$(ask "Deckboard $(installed) is installed."$'\n\n'"Last step: pick Deckboard as your virtual keyboard and click Apply. Then close Steam and press STEAM + X." "Open settings" Later)" != 1 ] ||
			(env -u LD_LIBRARY_PATH setsid -f systemsettings kcm_virtualkeyboard >/dev/null 2>&1)
	elif [ -z "$problems" ]; then
		say "Deckboard $(installed) is installed and ready."
	fi
}
remove_window() {
	[ "$(ask "Remove Deckboard and its settings?" Remove Cancel)" = 1 ] || return 0
	"$base/current/setup.sh" uninstall >/dev/null 2>&1
	say "Deckboard is removed. You can delete the AppImage too."
}
# Fetch the newest AppImage, check it, put it in this one's place and let it install itself.
update_window() {
	local tag dir sum
	tag=$(curl -fsSLI -m 20 -o /dev/null -w '%{url_effective}' "$repo/releases/latest" 2>/dev/null); tag=${tag##*/v}
	if ! [[ $tag =~ ^[0-9]+(\.[0-9]+)+$ ]]; then say "Could not look for updates. Is there an internet connection?"; return; fi
	if ! newer "$tag" "$(installed)"; then say "Deckboard $(installed) is the newest version."; return; fi
	[ "$(ask "Deckboard $tag is available. You have $(installed)." Update "Not now")" = 1 ] || return 0
	dir=$(dirname "$APPIMAGE")
	[ -w "$dir" ] || { say "Cannot write to $dir. Move the AppImage to a folder of yours first."; return; }
	sum=$(curl -fsSL -m 20 "$repo/releases/download/v$tag/$file.sha256" 2>/dev/null | cut -d ' ' -f 1)
	if curl -fsSL -m 300 -o "$APPIMAGE.new" "$repo/releases/download/v$tag/$file" 2>/dev/null &&
		[ -n "$sum" ] && [ "$(sha256sum <"$APPIMAGE.new" | cut -d ' ' -f 1)" = "$sum" ]; then
		chmod +x "$APPIMAGE.new" && mv -f -- "$APPIMAGE.new" "$APPIMAGE" && exec "$APPIMAGE" --install
	fi
	rm -f -- "$APPIMAGE.new"
	say "The download did not work or was damaged. Nothing has changed."
}
window() {
	local have mine how="" r=3; have=$(installed); mine=$(cat "$pkg/VERSION")
	if [ -z "$have" ] || [ "$have" = "$mine" ]; then # our own window, with a preview
		[ -n "$have" ] && { how=manage; remember; }
		DECKBOARD_SCRIPT=$pkg/appimage.sh "$pkg/deckboard" window $how 2>/dev/null; r=$?
		case $r in 10) update_window ;; 11) remove_window ;; esac
	fi
	case $r in 0 | 10 | 11) return 0 ;; esac
	# An update, or the window could not be shown: plain questions.
	if [ -z "$have" ]; then
		[ "$(ask "Deckboard $mine is an on-screen keyboard for the Steam Deck that works without Steam."$'\n\n'"Install it into your home folder?" Install Cancel)" = 1 ] && install_window
	elif [ "$have" = "$mine" ]; then
		case $(ask "Deckboard $have is installed." "Check for updates" Remove Close) in 1) update_window ;; 2) remove_window ;; esac
	else
		local verb="Update to $mine"; newer "$have" "$mine" && verb="Go back to $mine"
		case $(ask "Deckboard $have is installed. This file is version $mine." "$verb" Remove Cancel) in 1) install_window ;; 2) remove_window ;; esac
	fi
	return 0
}
login() {
	local app was
	{ read -r app; read -r was; } <"$note" 2>/dev/null || return 0
	if [ -f "$app" ]; then
		[ "$(look "$app")" != "$was" ] && [ -x "$app" ] || return 0
		"$app" --update-quietly
	elif [ -d "$(dirname "$app")" ]; then # the folder is there, so it is not just an SD card that is out
		app=$(find "$HOME/AppImages" "$HOME/Applications" "$HOME/Downloads" "$HOME/Desktop" -maxdepth 2 -iname '*deckboard*.appimage' -print -quit 2>/dev/null)
		if [ -n "$app" ]; then # moved, as Gear Lever does
			APPIMAGE=$app remember
			[ -x "$app" ] && "$app" --update-quietly
			return 0
		fi
		if [ "$(ask "The Deckboard AppImage is gone. Remove the keyboard and its settings too?" "Keep it" Remove)" = 2 ]; then
			"$base/current/setup.sh" uninstall >/dev/null 2>&1
		else
			rm -f -- "$note" "$auto" # do not ask again
		fi
	fi
}
case ${1:-} in
--install) install_window ;;
--install-only) install ;; # these two are for our window
--restart) "$base/current/setup.sh" restart ;;
--update-quietly) # the AppImage was replaced; never go back to an older version unasked
	mine=$(cat "$pkg/VERSION")
	if newer "$mine" "$(installed)"; then install >/dev/null && notice "Deckboard is updated to version $mine."; else remember; fi ;;
login) login ;;
--version) cat "$pkg/VERSION" ;;
--setup) shift; exec "$pkg/setup.sh" "$@" ;; # without a window, for example: --setup check
'')
	if command -v kdialog >/dev/null; then window
	elif [ -t 1 ]; then install
	else exit 1; fi ;;
*) echo "usage: $file [--install|--version|--setup COMMAND]"; exit 2 ;;
esac
