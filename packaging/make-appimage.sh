#!/bin/bash
# Packs build/thumbdeck into one AppImage. Needs zsync, and the internet once for the tools.
set -euo pipefail
cd "$(dirname "$0")/.."
v=$(cat VERSION); out=dist/appimage-$v; file=Thumbdeck-Keyboard-x86_64.AppImage
[ ! -e "$out/$file" ] || { echo "$out/$file exists; raise VERSION instead of replacing it"; exit 1; }
tools=build/appimage-tools; mkdir -p "$tools" "$out"
fetch() { # URL, file, checksum
	[ -e "$tools/$2" ] || curl -fsSL -o "$tools/$2" "$1"
	echo "$3  $tools/$2" | sha256sum -c --quiet
}
fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage appimagetool \
	ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 runtime \
	2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
chmod +x "$tools/appimagetool"
d=build/Thumbdeck.AppDir; rm -rf "$d"; mkdir -p "$d/pkg"
cp build/thumbdeck VERSION DEV_DIARY.txt LICENSE THEME-LICENSES.txt packaging/{setup.sh,appimage.sh,config.example,thumbdeck.svg} "$d/pkg/"; strip "$d/pkg/thumbdeck"
cp packaging/appimage.sh "$d/AppRun"; cp packaging/thumbdeck.svg "$d/"; ln -s thumbdeck.svg "$d/.DirIcon"
cat >"$d/thumbdeck-setup.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Thumbdeck Keyboard Setup
Comment=Install, update or remove the Thumbdeck on-screen keyboard
Exec=AppRun
Icon=thumbdeck
Categories=Utility;
X-AppImage-Version=$v
EOF
root=$PWD; cd "$out"
ARCH=x86_64 "$root/$tools/appimagetool" --appimage-extract-and-run --no-appstream --runtime-file "$root/$tools/runtime" \
	-u "gh-releases-zsync|matyaash|thumbdeck-keyboard|latest|$file.zsync" "$root/$d" "$file" >"$root/build/appimagetool.log" 2>&1 || { cat "$root/build/appimagetool.log"; exit 1; }
[ -e "$file.zsync" ] || zsyncmake -u "$file" "$file"
sha256sum "$file" >"$file.sha256"
ls -l
