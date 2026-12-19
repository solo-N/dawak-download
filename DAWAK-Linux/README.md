# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.1

- DAWAK-Linux-0.1.1-x86_64.AppImage
- 26569208 bytes
- version 0.1.1, built from source 460648e
- sha256 d7322115fec5a47e21bf4806a11d37a67ff1ced4d8fa9f4fe9927084f31077f1
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer, Debian 12 or newer, Fedora 35 or newer) and a desktop session
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.1-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.1-x86_64.AppImage

The program prints its own version and the source it was built from on the Help
and support page, so the file he is running can be told from a later one by the
number on that page and by the name of the file.

## Earlier builds, kept as they were published

- 0.1.0: DAWAK-Linux-0.1.0-x86_64.AppImage, 26556920 bytes, sha256 1d4d9da49115b383d12d92d6832235d6c081989af2253b023d3a4b9698cf0561

Each build keeps its own file name, so publishing a newer one never overwrites
the file a shop is already running.

## Source

`source/` is the program's source: C++ and Qt 5.15, built with CMake. Its own
README has the build steps. It carries no catalogue, no prices and no shop data:
the program ships empty and each shop imports its own.

Source folder: https://github.com/solo-N/dawak-download/tree/main/DAWAK-Linux/source
