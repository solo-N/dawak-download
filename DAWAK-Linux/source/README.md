# DAWAK desktop, source

The pharmacy program for a desktop machine: C++ with Qt 5.15. Two programs and
one shared library.

- `dawak_data` - the data process. It owns the SQLite database, migrates the
  schema when it starts, and answers commands on a socket.
- `dawak_gui` - the shop screen. It starts the data process from its own folder
  and talks to it; nothing writes to the database from the window.

## Build

Needs Qt 5.15 (Core, Gui, Widgets, Sql, Network, PrintSupport, Svg), CMake 3.16
or newer, and a C++17 compiler.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/5.15.2/gcc_64
    cmake --build build -j4

That gives `build-linux/dawak_gui` and `build-linux/dawak_data` (or `build/`,
whichever directory you named). The two must stay in the same folder: the window
starts the data process from beside itself.

## Test

    cd build && ctest

## Run

    ./dawak_gui --data-dir /path/to/a/folder

The data folder is created if it does not exist. The window starts the data
process itself.

## Packing it into one file (Linux)

    packaging/linux/make-appimage.sh build-linux DAWAK-x86_64.AppImage

See `packaging/linux/README.md` for what that needs.

## What is not here

- No medicine catalogue, no prices, no shop data. The program ships empty and
  the shop's catalogue is imported into its own database on the machine.
- No credentials of any kind.
- No build output.
