#!/bin/sh
# Packs an installed package folder into one AppImage.
#   make_appimage.sh <unpacked package folder> <output file> <appimagetool> <runtime file>
# appimagetool and the runtime come from github.com/AppImage (appimagetool, type2-runtime).
set -eu
package="$1"; output="$2"; tool="$3"; runtime="$4"
files="$(dirname "$(readlink -f "$0")")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cp -r "$package" "$work/AppDir"
cp "$files/openrayman.desktop" "$files/openrayman.svg" "$work/AppDir/"
ln -s openrayman.svg "$work/AppDir/.DirIcon"
install -m 755 "$files/AppRun" "$work/AppDir/AppRun"
# --appimage-extract-and-run: the tool is an AppImage itself, and build machines often lack FUSE.
ARCH="$(uname -m)" "$tool" --appimage-extract-and-run --no-appstream --runtime-file "$runtime" "$work/AppDir" "$output"
chmod +x "$output"
