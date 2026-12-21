## Latest: 0.1.10

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.10-x86_64.deb
- 20628586 bytes
- version 0.1.10, built from source 17c6c50
- sha256 82673a8f601a2251fd1f6470252b64765b0782b2b8648ba925f8505a5b93f403
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.10-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.10-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.10-x86_64.AppImage
- 26839544 bytes
- sha256 7a68103c66db0d1a5a6850fe5ddfd8e1a59c381e697fa44e0386296dd68efc15
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.10-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.10-x86_64.AppImage

What 0.1.10 is: one fault, on the screen that reads a supplier's price file.

**A price difference the pharmacist could not act on.** The preview counted the
rows whose price in the file is not the price in the catalogue and said only
"their price in the file differs from yours: 1". It knew which medicine, and it
did not say. Each line now carries the medicine's name, and under it the two
prices, yours and the file's, so the pharmacist can see which medicine is about
to keep an old price. A medicine with no price recorded says "not recorded" on
the side that has none. The name sits on its own line and the two figures on the
next, because one line holding an Arabic name and an English sentence puts the
colon and the numbers on the wrong sides of each other.

## Why the .deb exists at all

The 0.1.2 AppImage would not start on the machine it was sent to, and the .deb
is the answer to that: it needs no FUSE, it installs like any other program, and
it starts from the applications menu.

Install it, then start **DAWAK** from the applications menu, or type `dawak` in
a terminal:

    sudo apt install ./DAWAK-Linux-0.1.10-x86_64.deb

`apt install` rather than `dpkg -i`, so the system libraries it needs are
fetched in the same step. It carries its own Qt, so no Qt has to be installed,
and it needs no FUSE, which is the usual reason an AppImage refuses to start on
Ubuntu 22.04 and later.

The shop's data is kept in the user's own folder (`~/.local/share/DAWAK`), not
in the program's folder, so the program can live wherever the system puts it,
and installing a newer version leaves the shop's data where it is.

## Earlier builds, kept as they were published

- 0.1.9: DAWAK-Linux-0.1.9-x86_64.deb (20626372 bytes, sha256 6c605a8009baf88fa1a59343ef3295c4a886ca714f8cf55eb298b47d0c090e3b) and DAWAK-Linux-0.1.9-x86_64.AppImage (26835448 bytes, sha256 643d6ba661aa4f7c7b410d7062a20f02d94b1a4540ff3c6ecb991c96f681da2a), built from 374acbe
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
