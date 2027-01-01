#!/bin/bash
# What the AppImage does when it is opened: a small window to install, update and remove
# Thumbdeck. The keyboard itself is unpacked into the home folder by setup.sh, because KDE
# starts it from a fixed place. "appimage.sh login" runs at login from that place and follows
# the AppImage: a newer one (from Gear Lever, say) updates the keyboard too.
set -uo pipefail
here=$(cd "$(dirname "$(readlink -f "$0")")" && pwd)
pkg=$here; [ -d "$here/pkg" ] && pkg=$here/pkg # inside the AppImage, else installed
base=$HOME/.local/share/thumbdeck
note=$base/appimage # line 1: where the AppImage is, line 2: what it looked like
auto=${XDG_CONFIG_HOME:-$HOME/.config}/autostart/thumbdeck-appimage.desktop
repo=${THUMBDECK_TEST_REPO:-https://github.com/matyaash/thumbdeck-keyboard}
file=Thumbdeck-Keyboard-x86_64.AppImage

old=$HOME/.local/share/deckboard # its name up to 0.16.1; setup.sh takes that over
installed() { cat "$base/current/VERSION" 2>/dev/null || cat "$old/current/VERSION" 2>/dev/null; }
look() { stat -Lc '%s %Y' -- "$1" 2>/dev/null; }
newer() { [ "$1" != "$2" ] && [ "$(printf '%s\n' "$1" "$2" | sort -V | tail -n 1)" = "$1" ]; }
notice() { kdialog --title "Thumbdeck Keyboard" --passivepopup "$1" 10 2>/dev/null & }

remember() { # so that the login check knows the AppImage
	[ -n "${APPIMAGE:-}" ] && [ -d "$base" ] || return 0
	printf '%s\n%s\n' "$APPIMAGE" "$(look "$APPIMAGE")" >"$note"
	mkdir -p "$(dirname "$auto")"
	cat >"$auto" <<EOF
[Desktop Entry]
Type=Application
Name=Thumbdeck update check
Comment=Keeps the keyboard in step with its AppImage
Exec="$base/current/appimage.sh" login
Icon=input-keyboard-virtual
NoDisplay=true
OnlyShowIn=KDE;
EOF
}
install() { "$pkg/setup.sh" install 2>&1 && remember; }
remove() { if [ -e "$base/current/setup.sh" ]; then "$base/current/setup.sh" uninstall; else "$old/current/setup.sh" uninstall; fi 2>&1; }
# Prints the newest version if it is newer than the one installed.
look_for_update() {
	local tag
	tag=$(curl -fsSLI -m 20 -o /dev/null -w '%{url_effective}' "$repo/releases/latest" 2>/dev/null); tag=${tag##*/v}
	if ! [[ $tag =~ ^[0-9]+(\.[0-9]+)+$ ]]; then echo "Could not look for updates. Is there an internet connection?"; return 1; fi
	! newer "$tag" "$(installed)" || echo "$tag"
}
# Fetches the newest AppImage, checks it and puts it in this one's place.
fetch() {
	local tag dir sum
	tag=$(look_for_update) || { echo "$tag"; return 1; }
	dir=$(dirname "$APPIMAGE")
	[ -w "$dir" ] || { echo "Cannot write to $dir. Move the AppImage to a folder of yours first."; return 1; }
	sum=$(curl -fsSL -m 20 "$repo/releases/download/v$tag/$file.sha256" 2>/dev/null | cut -d ' ' -f 1)
	if curl -fsSL -m 300 -o "$APPIMAGE.new" "$repo/releases/download/v$tag/$file" 2>/dev/null &&
		[ -n "$sum" ] && [ "$(sha256sum <"$APPIMAGE.new" | cut -d ' ' -f 1)" = "$sum" ]; then
		chmod +x "$APPIMAGE.new" && mv -f -- "$APPIMAGE.new" "$APPIMAGE" && return 0
	fi
	rm -f -- "$APPIMAGE.new"
	echo "The download did not work or was damaged. Nothing has changed."
	return 1
}
# The window does the talking and calls this script for the work, see src/window.c.
window() { # how to start it
	local r=0
	THUMBDECK_SCRIPT=$pkg/appimage.sh "$pkg/thumbdeck" window "$1" "$(installed)" 2>/dev/null || r=$?
	[ $r != 12 ] || exec "$APPIMAGE" --install # the newer one
	return $r
}
open_window() {
	local have; have=$(installed)
	if [ -z "$have" ]; then window ""
	elif [ "$have" = "$(cat "$pkg/VERSION")" ]; then remember; window manage
	else window update; fi && return
	local help="The window could not be opened. In Konsole, run this file with --install after its name."
	echo "$help"
	[ -t 1 ] || kdialog --title "Thumbdeck Keyboard" --sorry "$help" 2>/dev/null
	return 1
}
# Is it a Thumbdeck? Looks for the address that it gets updates from, without starting it: another
# program may have such a name, and a Deckboard (up to 0.16.1) would install itself beside us.
ours() { grep -qaF 'gh-releases-zsync|matyaash|thumbdeck-keyboard|' "$1"; }
login() {
	local app was
	{ read -r app; read -r was; } <"$note" 2>/dev/null || return 0
	if [ -f "$app" ]; then
		[ "$(look "$app")" != "$was" ] && [ -x "$app" ] && ours "$app" || return 0
		"$app" --update-quietly
	elif [ -d "$(dirname "$app")" ]; then # the folder is there, so it is not just an SD card that is out
		app=$(find "$HOME/AppImages" "$HOME/Applications" "$HOME/Downloads" "$HOME/Desktop" -maxdepth 2 \( -iname '*thumbdeck*.appimage' -o -iname '*deckboard*.appimage' \) -print 2>/dev/null |
			while IFS= read -r app; do if ours "$app"; then printf '%s' "$app"; break; fi; done)
		if [ -n "$app" ]; then # moved, as Gear Lever does
			APPIMAGE=$app remember
			[ -x "$app" ] && "$app" --update-quietly
			return 0
		fi
		local r=0
		kdialog --title "Thumbdeck Keyboard" --icon "$pkg/thumbdeck.svg" --yesno "The Thumbdeck AppImage is gone. Remove the keyboard and its settings too?" \
			--yes-label "Keep it" --no-label Remove 2>/dev/null || r=$?
		if [ $r = 1 ]; then # not when the question is just closed
			remove >/dev/null
		else
			rm -f -- "$note" "$auto" # do not ask again
		fi
	fi
}
case ${1:-} in
--install) window now || install ;; # without a desktop it just installs
--install-only) install ;; # these are for the window
--look) look_for_update ;;
--fetch) fetch ;;
--remove) remove ;;
--update-quietly) # the AppImage was replaced; never go back to an older version unasked
	mine=$(cat "$pkg/VERSION")
	if newer "$mine" "$(installed)"; then install >/dev/null && notice "Thumbdeck is updated to version $mine."; else remember; fi ;;
login) login ;;
--version) cat "$pkg/VERSION" ;;
--setup) shift; exec "$pkg/setup.sh" "$@" ;; # without a window, for example: --setup check
'') open_window ;;
*) echo "usage: $file [--install|--version|--setup COMMAND]"; exit 2 ;;
esac
