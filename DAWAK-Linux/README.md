# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.9

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.9-x86_64.deb
- 20626372 bytes
- version 0.1.9, built from source 374acbe
- sha256 6c605a8009baf88fa1a59343ef3295c4a886ca714f8cf55eb298b47d0c090e3b
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.9-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.9-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.9-x86_64.AppImage
- 26835448 bytes
- sha256 643d6ba661aa4f7c7b410d7062a20f02d94b1a4540ff3c6ecb991c96f681da2a
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.9-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.9-x86_64.AppImage

What 0.1.9 is: the products list, the stock list, the purchase orders and the
supplier book, gone over the same way. Five faults, and the first one counted
boxes that were not boxes.

**The stock list counted packs where the panel counted pieces.** A medicine
whose pack size nobody has recorded showed "Pack 17, Piece 0" in the list, while
the panel under the same list said "on the shelf: 17 pieces" and the stock take
said "the program holds 17 pieces". One screen, two units, the same number: read
from the list, seventeen boxes; on the shelf, seventeen strips. A pharmacist
orders on that. A medicine with no pack factor now counts in pieces, the unit
the panel and the stock take already use, and a medicine that does have a pack
size still splits into whole packs and the loose pieces left over. The rule
lives in one place, read by both the products list and the stock list, and a
test reads it at every size from nothing to a thousand units.

**Headings that pointed at the middle of a column.** The supplier heading in the
purchase orders sat 102 pixels from the suppliers it named in English and 100 in
Arabic; the supplier book, 142 and 140; the medicine list, 133 and 138. The
figure columns are centred, heading and cells alike, and they stay that way. The
name headings now sit over their names, on all four lists, measured at 0 to 3
pixels in both languages.

**A blank where the program says a dash.** A supplier with no phone number left
an empty cell, which reads as something that failed to draw. It shows the same
dash the program uses for every other value nobody has recorded.

**Money without saying which money.** The purchase total and the supplier's owed
column printed "400.00". They say "Total (EGP)" and "Owed (EGP)" in the heading,
the way the rest of the program already labels its money.

**A field named only in a placeholder.** The price-label count on the stock page
showed a bare "12" beside the print button, because the field's name disappeared
the moment a figure was typed into it. The name is on screen now.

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

- 0.1.8: DAWAK-Linux-0.1.8-x86_64.deb (20626554 bytes, sha256 620d1fe5890cf49aba8d38939cc77d668e15c098ae3419e6c1370c162663ab89) and DAWAK-Linux-0.1.8-x86_64.AppImage (26835448 bytes, sha256 1f759d952883bbcbf6010f9231a412d3c9a5ce70316c00fd69c7837ef7d358fb), built from 80be083
- 0.1.7: DAWAK-Linux-0.1.7-x86_64.deb (20626140 bytes, sha256 5f352718badfbb247fe4beadc115bb37aff375f06f3f5d73e6ffc45548984852) and DAWAK-Linux-0.1.7-x86_64.AppImage (26835448 bytes, sha256 1fdf5cfcb6438d6dfb703adbeeaa750a1813178f5840ca4d26b578e6b093676e), built from a564bd1
- 0.1.6: DAWAK-Linux-0.1.6-x86_64.deb (20622512 bytes, sha256 c55c796167c454fd64ee06c0943924f430d38f16d78d25e41f68e5569d8056ee) and DAWAK-Linux-0.1.6-x86_64.AppImage (26835448 bytes, sha256 a0c5e6ef11a3d831a4798075336c6fb59dc3ffb0822743e24acc3df559b1a392), built from fa6ed86
- 0.1.5: DAWAK-Linux-0.1.5-x86_64.deb (20618986 bytes, sha256 db2e99b1b6b8f5e82fc24ea7087a6a7ec756e9470581831e0daf82e357aa6a00) and DAWAK-Linux-0.1.5-x86_64.AppImage (26835448 bytes, sha256 d505aa45995805899646260d3b89da6491769f00e554f49a7606d8c936d90b02), built from c44910b
- 0.1.4: DAWAK-Linux-0.1.4-x86_64.deb (20605560 bytes, sha256 6808fe11965418c8035f9510b85218120983c328e1c3a1d9cf96cdfd47839b85) and DAWAK-Linux-0.1.4-x86_64.AppImage (26819064 bytes, sha256 be74be922e66f9f4a4f88de1ed3ab259c194d22c83da627bce7a1b612923ce9e), built from 1b4a692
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
