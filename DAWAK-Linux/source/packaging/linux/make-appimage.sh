#!/bin/bash
# Packs the two programs and the Qt they need into one file that runs on another
# Linux machine without installing anything.
#
#   packaging/linux/make-appimage.sh [BUILD_DIR] [OUT_FILE]
#
# Qt comes from the folder the build used, so the same Qt the program was
# tested against is the one inside the file. Nothing is installed and nothing
# is downloaded except appimagetool, which is only needed at packing time.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${1:-$REPO/build-linux}"
OUT="${2:-$REPO/DAWAK-x86_64.AppImage}"
QT="${QT_DIR:-/home/sandbox/Qt/5.15.2/gcc_64}"
WORK="${WORK_DIR:-/tmp/dawak-appimage}"
APPDIR="$WORK/DAWAK.AppDir"

for f in "$BUILD/dawak_gui" "$BUILD/dawak_data"; do
  [ -x "$f" ] || { echo "missing $f - build first" >&2; exit 1; }
done
[ -d "$QT/plugins/platforms" ] || { echo "no Qt at $QT (set QT_DIR)" >&2; exit 1; }

rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/plugins" \
         "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp "$BUILD/dawak_gui" "$BUILD/dawak_data" "$APPDIR/usr/bin/"
chmod +x "$APPDIR/usr/bin/"*

# Only the plugins the program loads: the window system, the SQLite driver, the
# image formats and the input methods. Copying all of Qt's plugins would drag in
# the multimedia, web and 3D stacks the program never touches.
for d in platforms sqldrivers imageformats iconengines xcbglintegrations platforminputcontexts; do
  [ -d "$QT/plugins/$d" ] || continue
  mkdir -p "$APPDIR/usr/plugins/$d"
  cp "$QT/plugins/$d"/*.so "$APPDIR/usr/plugins/$d/" 2>/dev/null || true
done

# The library closure, to a fixed point. The question is asked of the original
# files, not the copies: once a plugin sits inside the bundle its own search path
# points at the bundle, and a library the bundle is still missing would be
# answered by the machine's Qt instead of being noticed.
SOURCES=("$BUILD/dawak_gui" "$BUILD/dawak_data")
for d in platforms sqldrivers imageformats iconengines xcbglintegrations platforminputcontexts; do
  for f in "$QT/plugins/$d"/*.so; do [ -e "$f" ] && SOURCES+=("$f"); done
done

round=0
while [ "$round" -lt 6 ]; do
  round=$((round + 1))
  before=$(ls "$APPDIR/usr/lib" | wc -l)
  {
    printf '%s\n' "${SOURCES[@]}"
    find "$APPDIR/usr/lib" -name '*.so*'
  } | while IFS= read -r f; do
        LD_LIBRARY_PATH="$APPDIR/usr/lib:$QT/lib" ldd "$f" 2>/dev/null | awk '{print $3}'
      done | grep '^/' | sort -u | while IFS= read -r lib; do
        real=$(realpath -m "$lib")
        case "$real" in
          "$APPDIR"/*) continue ;;   # already inside the bundle
          "$QT"/*|*/libxcb*|*/libxkbcommon*|*/libX11-xcb*) ;;
          *) continue ;;
        esac
        # The name to copy it under is the one the program asks for, not the
        # file's full version: a program asks for libicuuc.so.56, not .56.1.
        cp -n "$real" "$APPDIR/usr/lib/$(basename "$lib")" 2>/dev/null || true
      done
  after=$(ls "$APPDIR/usr/lib" | wc -l)
  if [ "$before" = "$after" ]; then
    break
  fi
done

# Every Qt library a bundled program or plugin asks for must now come from the
# bundle, asked the way the program will ask for it at run time. One that does
# not would be loaded from the machine's own Qt, and two Qt versions in one
# process refuse to run at all.
stray=$(find "$APPDIR/usr/bin" "$APPDIR/usr/plugins" \( -name '*.so*' -o -type f -path '*/bin/*' \) \
        | while IFS= read -r f; do
            LD_LIBRARY_PATH="$APPDIR/usr/lib" ldd "$f" 2>/dev/null | awk '{print $3}'
          done | grep '^/' | grep -E '/libQt5|/libicu' \
        | while IFS= read -r lib; do
            real=$(realpath -m "$lib")
            case "$real" in
              "$APPDIR"/usr/lib/*) ;;
              *) echo "$real" ;;
            esac
          done | sort -u || true)
if [ -n "$stray" ]; then
  echo "these libraries would come from the machine instead of the bundle:" >&2
  echo "$stray" >&2
  exit 1
fi

printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$APPDIR/usr/bin/qt.conf"

cat > "$APPDIR/AppRun" <<'APPRUN'
#!/bin/sh
# The window starts the data process from its own folder, so both programs sit
# in usr/bin with the libraries and Qt plugins beside them inside this file.
HERE="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$HERE/usr/plugins/platforms"
# The shop's data lives in the user's own folder: the file the program runs from
# is read-only and is mounted afresh every time it starts. The folder is not
# named here any more. It used to be, in lower case, while the installed program
# names it DAWAK - so the two copies of the same program kept two different
# shops and an AppImage user who installed the .deb opened an empty one. The
# program chooses the folder now, both copies choose the same one, and an older
# folder that still holds a shop is offered on screen rather than guessed at.
# DAWAK_DATA_DIR still overrides it for anyone who wants the file to sit
# somewhere of their own choosing.
if [ -n "${DAWAK_DATA_DIR:-}" ]; then
  mkdir -p "$DAWAK_DATA_DIR" 2>/dev/null || true
  exec "$HERE/usr/bin/dawak_gui" --data-dir "$DAWAK_DATA_DIR" "$@"
fi
exec "$HERE/usr/bin/dawak_gui" "$@"
APPRUN
chmod +x "$APPDIR/AppRun"

cat > "$APPDIR/dawak.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=DAWAK
Name[ar]=دواك
Comment=Pharmacy program
Exec=dawak_gui
Icon=dawak
Categories=Office;MedicalSoftware;
Terminal=false
DESKTOP

cp "$REPO/packaging/linux/dawak.png" "$APPDIR/dawak.png"
cp "$REPO/packaging/linux/dawak.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/dawak.png"

TOOL="$WORK/appimagetool"
if [ ! -x "$TOOL" ]; then
  echo "downloading appimagetool (packing time only)" >&2
  curl -sSL -o "$TOOL" \
    https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
  chmod +x "$TOOL"
fi

ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$TOOL" --no-appstream "$APPDIR" "$OUT" >/dev/null
ls -l "$OUT"
