#!/bin/bash
# Builds the .deb a shop can install on a Linux desktop.
#
#   packaging/linux/make-deb.sh [BUILD_DIR] [OUT_FILE]
#
# It carries its own Qt, because the Qt this program is built and tested against
# is the one it must run with: a machine with a different Qt, or none at all,
# still gets the same program. What it does NOT carry is the base system, so the
# Depends line is computed from what the binaries and the bundled libraries
# actually load, package by package, instead of being guessed.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${1:-$REPO/build-linux}"
VERSION="${VERSION:-$(sed -n 's/^project(dawak VERSION \([0-9.]*\).*/\1/p' "$REPO/CMakeLists.txt")}"
QT="${QT_DIR:-/home/sandbox/Qt/5.15.2/gcc_64}"
WORK="${WORK_DIR:-/tmp/dawak-deb}"
PKG="dawak_${VERSION}_amd64"
STAGE="$WORK/$PKG"
OUT="${2:-$REPO/DAWAK-${VERSION}-x86_64.deb}"
PREFIX=/opt/dawak

for f in "$BUILD/dawak_gui" "$BUILD/dawak_data"; do
  [ -x "$f" ] || { echo "missing $f - build first" >&2; exit 1; }
done
[ -d "$QT/plugins/platforms" ] || { echo "no Qt at $QT (set QT_DIR)" >&2; exit 1; }

rm -rf "$STAGE"
mkdir -p "$STAGE$PREFIX/bin" "$STAGE$PREFIX/lib" "$STAGE$PREFIX/plugins" \
         "$STAGE/usr/bin" "$STAGE/usr/share/applications" \
         "$STAGE/usr/share/icons/hicolor/256x256/apps" \
         "$STAGE/usr/share/doc/dawak" "$STAGE/DEBIAN"

install -m 755 "$BUILD/dawak_gui" "$BUILD/dawak_data" "$STAGE$PREFIX/bin/"

# The program looks for its fonts and its chevron beside itself, so the assets go
# where bin/../assets finds them.
cp -r "$REPO/assets" "$STAGE$PREFIX/assets"

# Only the plugins this program loads, by name. Copying the whole sqldrivers
# folder drags in the Postgres and ODBC drivers, and with them a client library
# and an SSL stack the shop will never use - which then have to be declared as
# dependencies of a pharmacy till.
copyPlugin() {
  local dir="$1" name="$2"
  [ -e "$QT/plugins/$dir/$name" ] || return 0
  mkdir -p "$STAGE$PREFIX/plugins/$dir"
  cp "$QT/plugins/$dir/$name" "$STAGE$PREFIX/plugins/$dir/"
}
copyPlugin platforms libqxcb.so
copyPlugin platforms libqoffscreen.so
copyPlugin sqldrivers libqsqlite.so
copyPlugin imageformats libqpng.so
copyPlugin imageformats libqjpeg.so
copyPlugin imageformats libqgif.so
copyPlugin imageformats libqico.so
copyPlugin imageformats libqsvg.so
copyPlugin iconengines libqsvgicon.so
for f in "$QT/plugins/platforminputcontexts"/*.so; do
  [ -e "$f" ] || continue
  mkdir -p "$STAGE$PREFIX/plugins/platforminputcontexts"
  cp "$f" "$STAGE$PREFIX/plugins/platforminputcontexts/"
done

# The Qt libraries and the few others that live beside Qt rather than on the
# system (its own ICU, the xcb helpers), copied to a fixed point: a library the
# bundle is still missing would otherwise be answered by the machine's Qt, and
# two Qt versions in one process refuse to run at all.
SOURCES=("$BUILD/dawak_gui" "$BUILD/dawak_data")
while IFS= read -r f; do SOURCES+=("$f"); done < <(find "$STAGE$PREFIX/plugins" -name '*.so')

round=0
while [ "$round" -lt 6 ]; do
  round=$((round + 1))
  before=$(ls "$STAGE$PREFIX/lib" | wc -l)
  {
    printf '%s\n' "${SOURCES[@]}"
    find "$STAGE$PREFIX/lib" -name '*.so*'
  } | while IFS= read -r f; do
        LD_LIBRARY_PATH="$STAGE$PREFIX/lib:$QT/lib" ldd "$f" 2>/dev/null | awk '{print $3}'
      done | grep '^/' | sort -u | while IFS= read -r lib; do
        real=$(realpath -m "$lib")
        case "$real" in
          "$STAGE"/*) continue ;;
          "$QT"/*|*/libxcb*|*/libxkbcommon*|*/libX11-xcb*|*/libicu*) ;;
          *) continue ;;
        esac
        cp -n "$real" "$STAGE$PREFIX/lib/$(basename "$lib")" 2>/dev/null || true
      done
  after=$(ls "$STAGE$PREFIX/lib" | wc -l)
  [ "$before" = "$after" ] && break
done

# Qt finds its plugins through this, relative to the program's own folder.
printf '[Paths]\nPrefix = ..\nPlugins = plugins\n' > "$STAGE$PREFIX/bin/qt.conf"

# The launcher: the libraries and plugins it needs, then the program. Nothing is
# written into the system's Qt, and the program is found on PATH by name.
cat > "$STAGE/usr/bin/dawak" <<'WRAPPER'
#!/bin/sh
# DAWAK starts here. The libraries it was built against travel with it, so a
# machine with another Qt, or with none, runs the same program.
PREFIX=/opt/dawak
export LD_LIBRARY_PATH="$PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$PREFIX/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$PREFIX/plugins/platforms"
exec "$PREFIX/bin/dawak_gui" "$@"
WRAPPER
chmod 755 "$STAGE/usr/bin/dawak"

cat > "$STAGE/usr/share/applications/dawak.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=DAWAK
Name[ar]=دواك
Comment=Pharmacy program
Comment[ar]=برنامج الصيدلية
Exec=dawak
Icon=dawak
Categories=Office;MedicalSoftware;
Terminal=false
StartupNotify=true
DESKTOP
chmod 644 "$STAGE/usr/share/applications/dawak.desktop"

cp "$REPO/packaging/linux/dawak.png" "$STAGE/usr/share/icons/hicolor/256x256/apps/dawak.png"

cp "$REPO/README.md" "$STAGE/usr/share/doc/dawak/README.md"
mkdir -p "$STAGE/usr/share/doc/dawak/printing"
cp "$REPO/docs/printing/README.md" "$STAGE/usr/share/doc/dawak/printing/README.md"

# What it needs from the system, asked of the files themselves: every library
# that is loaded from outside this package, named by the Debian package that
# owns it on this machine. Nothing is copied from a guess.
DEPS=$(
  {
    printf '%s\n' "$STAGE$PREFIX/bin/dawak_gui" "$STAGE$PREFIX/bin/dawak_data"
    find "$STAGE$PREFIX/lib" "$STAGE$PREFIX/plugins" -name '*.so*'
  } | while IFS= read -r f; do
        LD_LIBRARY_PATH="$STAGE$PREFIX/lib" ldd "$f" 2>/dev/null | awk '{print $3}'
      done | grep '^/' | while IFS= read -r lib; do
        real=$(realpath -m "$lib")
        case "$real" in "$STAGE"/*) continue ;; esac
        dpkg -S "$real" 2>/dev/null | head -1 | cut -d: -f1
      done | sort -u | tr '\n' ','
)
DEPS="${DEPS%,}"

# The oldest glibc this build can run on, read from its own symbols.
GLIBC=$(objdump -T "$STAGE$PREFIX/bin/dawak_gui" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' \
        | sort -u -V | tail -1)

SIZE_KB=$(du -sk --exclude=DEBIAN "$STAGE" | cut -f1)

cat > "$STAGE/DEBIAN/control" <<CONTROL
Package: dawak
Version: $VERSION
Section: misc
Priority: optional
Architecture: amd64
Depends: libc6 (>= $GLIBC), $DEPS
Installed-Size: $SIZE_KB
Maintainer: DAWAK build <dawak-build@users.noreply.github.com>
Description: Pharmacy point-of-sale program (DAWAK)
 A pharmacy till: medicines, stock, customers, credit, suppliers, delivery
 orders, day closure and printing, in Arabic and English, with the shop's data
 kept in the user's own folder.
 .
 The Qt libraries it was built against travel inside this package, so it runs
 without installing Qt.
CONTROL

dpkg-deb --root-owner-group --build "$STAGE" "$OUT" >/dev/null
ls -l "$OUT"
echo "depends: libc6 (>= $GLIBC), $DEPS"
