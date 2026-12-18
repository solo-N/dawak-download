# Linux build

The program is two files that live side by side: `dawak_gui` starts `dawak_data`
from its own folder, so both have to travel together.

Build:

    cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
    cmake --build build-linux -j4

Pack it into one file that runs on another machine without installing anything:

    packaging/linux/make-appimage.sh build-linux DAWAK-x86_64.AppImage

The script copies the two programs, the Qt libraries and the Qt plugins they
load into an AppDir, refuses to build if any Qt library would come from the
machine instead of the bundle, and packs the result with appimagetool.

What the file needs on the machine it runs on: a 64-bit x86 Linux with glibc
2.34 or newer (Ubuntu 22.04 or newer, Debian 12 or newer, Fedora 35 or newer)
and a desktop session. On distributions that no longer ship FUSE 2 (Ubuntu
24.04 and later) the file has to be started as
`./DAWAK-x86_64.AppImage --appimage-extract-and-run`, or FUSE 2 installed.

The shop's data is written to `~/.local/share/dawak` unless `DAWAK_DATA_DIR`
says otherwise.
