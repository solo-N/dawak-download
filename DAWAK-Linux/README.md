# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.4

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.4-x86_64.deb
- 20605560 bytes
- version 0.1.4, built from source 1b4a692
- sha256 6808fe11965418c8035f9510b85218120983c328e1c3a1d9cf96cdfd47839b85
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.4-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.4-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.4-x86_64.AppImage
- 26819064 bytes
- sha256 be74be922e66f9f4a4f88de1ed3ab259c194d22c83da627bce7a1b612923ce9e
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.4-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.4-x86_64.AppImage

What 0.1.4 is: the program now asks about data it did not create, and says
where the day stands.

- An earlier shop folder. If a `dawak` folder sits beside the program, the
  program asks once, on screen and in both languages, naming the full path,
  whether to open the shop in it. Answering no leaves that folder exactly as it
  was. The question is remembered, and the Help page has a line that brings it
  back, so the answer can be changed later.
- Where the data lives. The AppImage no longer forces a data folder of its own.
  Unless `DAWAK_DATA_DIR` is set, the program keeps the shop in the user's own
  folder (`~/.local/share/DAWAK`), the same place the .deb has always used, so
  the two files open the same shop.
- A closed day says so. Once the day has been closed on the Finance page, the
  money cards carry the day-closed marker beside their figures, so a closed day
  cannot be read as an open one.
- A medicine that was saved says so, in words, before the form closes.
- A shop whose data cannot be opened is told why on a screen, in both languages,
  with the path and the reason, instead of the program stopping with a black
  window.

**Printing needs the Windows build.** A thermal printer in the shop is reached
through Windows: its driver, or the Windows print queue. This Linux file shows
the Print receipt button and the printer settings, and refuses to print, saying
so. That is not a fault in the file; the Windows build is the one that prints,
and nothing on this page has been proved against a real printer.

The program prints its own version and the source it was built from on the Help
and support page, so the file he is running can be told from a later one by the
number on that page and by the name of the file.


## Why the .deb exists at all

The 0.1.2 AppImage would not start on the machine it was sent to, and the .deb
is the answer to that: it needs no FUSE, it installs like any other program, and
it starts from the applications menu.

Install it, then start **DAWAK** from the applications menu, or type `dawak` in
a terminal:

    sudo apt install ./DAWAK-Linux-0.1.4-x86_64.deb

`apt install` rather than `dpkg -i`, so the system libraries it needs are
fetched in the same step. It carries its own Qt, so no Qt has to be installed,
and it needs no FUSE, which is the usual reason an AppImage refuses to start on
Ubuntu 22.04 and later.

The shop's data is kept in the user's own folder (`~/.local/share/DAWAK`), not
in the program's folder, so the program can live wherever the system puts it,
and installing a newer version leaves the shop's data where it is.

## Earlier builds, kept as they were published

- 0.1.3: DAWAK-Linux-0.1.3-x86_64.deb (20598550 bytes, sha256 749604c28afc67a7f9253fb6ce82e27e45bf626661bc3736f784d506890a5f65) and DAWAK-Linux-0.1.3-x86_64.AppImage (26802680 bytes, sha256 d6433db5d5913da96cf19a423ffe1016d2dafb8633d54ea09f1b9304b61cee68), built from d223483
- 0.1.2: DAWAK-Linux-0.1.2-x86_64.deb (20578558 bytes, sha256 ae1619d07b54c6374e485bae64d196691d7db2e51b2c51672bd2ecba93310b64) and DAWAK-Linux-0.1.2-x86_64.AppImage (26769912 bytes, sha256 78baacf815cedf070e79f9b2f33d71396a1e1e4ec85448409eb7159e6d2a1180), built from f2f7985
- 0.1.1: DAWAK-Linux-0.1.1-x86_64.AppImage, 26569208 bytes, built from 460648e
- 0.1.0: DAWAK-Linux-0.1.0-x86_64.AppImage, 26556920 bytes, sha256 1d4d9da49115b383d12d92d6832235d6c081989af2253b023d3a4b9698cf0561

Each build keeps its own file name, so publishing a newer one never overwrites
the file a shop is already running.

## Source

`source/` is the program's source: C++ and Qt 5.15, built with CMake. Its own
README has the build steps. It carries no catalogue, no prices and no shop data:
the program ships empty and each shop imports its own.

Source folder: https://github.com/solo-N/dawak-download/tree/main/DAWAK-Linux/source
