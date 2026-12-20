#!/bin/bash
#
#  This file is part of nzbget. See <https://nzbget.com>.
#
#  This program is free software; you can redistribute it and/or modify
#  it under the terms of the GNU General Public License as published by
#  the Free Software Foundation; either version 2 of the License, or
#  (at your option) any later version.
#
#  This program is distributed in the hope that it will be useful,
#  but WITHOUT ANY WARRANTY; without even the implied warranty of
#  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#  GNU General Public License for more details.
#
#  You should have received a copy of the GNU General Public License
#  along with this program.  If not, see <https://www.gnu.org/licenses/>.
#

set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
NZBGET_ROOT=$(cd "$SCRIPT_DIR/../../.." && pwd)
ARCHIVE=${1:?Usage: build-appimage.sh <binary-archive> <architecture> <output-directory>}
ARCH=${2:?Usage: build-appimage.sh <binary-archive> <architecture> <output-directory>}
OUTPUT_DIR=${3:?Usage: build-appimage.sh <binary-archive> <architecture> <output-directory>}
SHARUN_VERSION=v0.8.1
APPIMAGETOOL_URL=https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage

case "$ARCH" in
	x86_64|aarch64) ;;
	*)
		echo "ERROR: unsupported AppImage architecture: $ARCH"
		exit 1
		;;
esac

VERSION=$(grep -m1 'set(VERSION ' "$NZBGET_ROOT/CMakeLists.txt" | cut -d '"' -f 2)
VERSION_SUFFIX=""
if [ "${BUILD_TESTING:-}" = "testing" ]; then
	VERSION_SUFFIX="-testing-${BUILD_DATE:?BUILD_DATE is required for testing builds}"
fi

WORK_DIR=$(mktemp -d)
trap 'rm -rf "$WORK_DIR"' EXIT

APPDIR="$WORK_DIR/nzbget.AppDir"
mkdir -p "$APPDIR/bin" "$APPDIR/shared/bin" "$OUTPUT_DIR"
tar -xzf "$ARCHIVE" -C "$WORK_DIR"
if [ ! -d "$WORK_DIR/nzbget" ]; then
	echo "ERROR: binary archive does not contain the expected nzbget directory"
	exit 1
fi
mv "$WORK_DIR/nzbget/"* "$APPDIR/shared/bin/"

SHARUN_URL="https://github.com/VHSgunzo/sharun/releases/download/${SHARUN_VERSION}/sharun-${ARCH}"
curl -fsSL --retry 3 "$SHARUN_URL" -o "$APPDIR/sharun"
chmod +x "$APPDIR/sharun"

cp "$SCRIPT_DIR/nzbget-launcher" "$APPDIR/shared/bin/nzbget-launcher"
chmod +x "$APPDIR/shared/bin/nzbget-launcher"
ln -s ../shared/bin/nzbget-launcher "$APPDIR/bin/nzbget-launcher"
ln "$APPDIR/sharun" "$APPDIR/AppRun"
cp "$SCRIPT_DIR/nzbget.desktop" "$APPDIR/nzbget.desktop"
cp "$NZBGET_ROOT/webui/img/favicon-256x256.png" "$APPDIR/nzbget.png"
ln -s nzbget.png "$APPDIR/.DirIcon"
printf 'nzbget-launcher\n' > "$APPDIR/.app"
mkdir -p "$APPDIR/shared/licenses"
curl -fsSL --retry 3 "https://raw.githubusercontent.com/VHSgunzo/sharun/${SHARUN_VERSION}/LICENSE" \
	-o "$APPDIR/shared/licenses/sharun.LICENSE"

# Keep mutable downloads and scripts outside the read-only AppImage mount.
sed -i \
	-e 's|^MainDir=.*|MainDir=~/downloads|' \
	-e 's|^ScriptDir=.*|ScriptDir=${MainDir}/scripts|' \
	-e 's|^ControlIP=.*|ControlIP=127.0.0.1|' \
	"$APPDIR/shared/bin/webui/nzbget.conf.template"

APPIMAGETOOL="$WORK_DIR/appimagetool-x86_64.AppImage"
curl -fsSL --retry 3 "$APPIMAGETOOL_URL" -o "$APPIMAGETOOL"
chmod +x "$APPIMAGETOOL"
(cd "$WORK_DIR" && "$APPIMAGETOOL" --appimage-extract >/dev/null)
APPIMAGETOOL_EXTRACTED="$WORK_DIR/squashfs-root/AppRun"
if [ ! -x "$APPIMAGETOOL_EXTRACTED" ]; then
	echo "ERROR: failed to extract appimagetool"
	exit 1
fi

OUTPUT="$OUTPUT_DIR/nzbget-${VERSION}${VERSION_SUFFIX}-${ARCH}.AppImage"
RUNTIME="$WORK_DIR/runtime-$ARCH"
curl -fsSL --retry 3 \
	"https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-$ARCH" \
	-o "$RUNTIME"
ARCH="$ARCH" "$APPIMAGETOOL_EXTRACTED" --runtime-file "$RUNTIME" --no-appstream "$APPDIR" "$OUTPUT"
chmod +x "$OUTPUT"
echo "Created AppImage: $OUTPUT"
