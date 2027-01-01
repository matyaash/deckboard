#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
v=$(cat VERSION); d=dist/deckboard-$v
[ ! -e "$d.tar.gz" ] || { echo "$d.tar.gz exists; raise VERSION instead of replacing it"; exit 1; }
mkdir -p "$d/source"
cp build/deckboard VERSION README.md DEV_DIARY.txt LICENSE THEME-LICENSES.txt "$d/"; strip "$d/deckboard"
cp packaging/setup.sh packaging/config.example packaging/deckboard.svg "$d/"
git archive HEAD | tar -x -C "$d/source"
ln -s source/docs source/packaging "$d/" # the pictures in README.md
tar -C dist -czf "$d.tar.gz" "deckboard-$v"
echo "$d.tar.gz"
