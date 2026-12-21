# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.8

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.8-x86_64.deb
- 20626554 bytes
- version 0.1.8, built from source 80be083
- sha256 620d1fe5890cf49aba8d38939cc77d668e15c098ae3419e6c1370c162663ab89
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.8-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.8-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.8-x86_64.AppImage
- 26835448 bytes
- sha256 1f759d952883bbcbf6010f9231a412d3c9a5ce70316c00fd69c7837ef7d358fb
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.8-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.8-x86_64.AppImage

What 0.1.8 is: the customers page, gone over the same way. Three faults, and
the third one cost a figure.

**A heading that pointed at nothing.** The name column's heading was centred
over a column more than four hundred pixels wide while the names sit on the
reading edge, so in English the word "Name" sat 167 pixels away from the names
it named, and 165 in Arabic. The three figure columns are centred, heading and
cells alike, and they stay that way; the name heading now sits over its names.

**The same sentence twice.** A customer who has bought nothing was told
"لا مشتريات بعد" under the panel's title and again under the "Recent purchases"
heading, 45 pixels apart. It is said once now, where the purchases would be.

**A money box that dropped the money.** On a customer who had not been saved
yet, the amount box and the two buttons beside it - put the amount on the
account, or record it as a payment - stood open but dead: the buttons do
nothing until there is a record to put the money against. An amount typed there
was thrown away by Save without a word, and the clerk was left believing the
customer's account had been opened with it. The row now appears once the
customer is saved, and Save is the last thing in the form.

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
