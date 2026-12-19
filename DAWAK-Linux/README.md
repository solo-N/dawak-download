# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.2

- DAWAK-Linux-0.1.2-x86_64.AppImage
- 26769912 bytes
- version 0.1.2, built from source f2f7985
- sha256 78baacf815cedf070e79f9b2f33d71396a1e1e4ec85448409eb7159e6d2a1180
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer, Debian 12 or newer, Fedora 35 or newer) and a desktop session
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.2-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.2-x86_64.AppImage

What this build carries: the receipt designer that is dragged rather than
ticked, the save box that asks where a receipt PDF goes, the program's own data
folder instead of the folder it was started from, and the printing work.

**Printing needs the Windows build.** A thermal printer in the shop is reached
through Windows: its driver, or the Windows print queue. This Linux file shows
the Print receipt button and the printer settings, and refuses to print, saying
so. That is not a fault in the file; the Windows build is the one that prints.

The program prints its own version and the source it was built from on the Help
and support page, so the file he is running can be told from a later one by the
number on that page and by the name of the file.

## Earlier builds, kept as they were published

- 0.1.1: DAWAK-Linux-0.1.1-x86_64.AppImage, 26569208 bytes, built from 460648e
- 0.1.0: DAWAK-Linux-0.1.0-x86_64.AppImage, 26556920 bytes, sha256 1d4d9da49115b383d12d92d6832235d6c081989af2253b023d3a4b9698cf0561

Each build keeps its own file name, so publishing a newer one never overwrites
the file a shop is already running.

## Source

`source/` is the program's source: C++ and Qt 5.15, built with CMake. Its own
README has the build steps. It carries no catalogue, no prices and no shop data:
the program ships empty and each shop imports its own.

Source folder: https://github.com/solo-N/dawak-download/tree/main/DAWAK-Linux/source
