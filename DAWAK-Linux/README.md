# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.6

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.6-x86_64.deb
- 20622506 bytes
- version 0.1.6, built from source fa6ed86
- sha256 2d4b2dbe4612dbff58573e79f9aac5258d917cb0539b7fcc7af7fdf17ffc335f
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.6-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.6-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.6-x86_64.AppImage
- 26835448 bytes
- sha256 365369b39c4beef9ea2e7cd469f5fec8336dfe2dac2fd026f34aaf16d1bb5845
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.6-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.6-x86_64.AppImage

What 0.1.6 is: the screens that take money, count it, and close the day were
gone over looking for the faults that cost a shop money or stock, and the ones
found are fixed here.

**A sale that names no payment.** The till used to record cash for a sale that
arrived with no payment written on it. That is the drawer being asked to hold
money nobody handed over: the day closes short and nothing explains the
shortfall. A sale now has to say how it was paid, cash, card, wallet or split;
one that says nothing is refused, with its own reason, and nothing is posted.
Cash, card and split are each proved end to end on a scratch database.

**The figure you type replaces the one that was there.** In the cash box and the
other money fields, clicking in the field did not select the old figure, so
typing added to it: 45.1 came out as 45.1000 and 0.10 as 0.100.10. A click now
selects the amount, so what the cashier types is what is recorded.

**A delivered order, once its sale is posted.** Editing the order afterwards
changed what the sale said after the money had been counted. The order is now
held to the sale it posted: the lines that were sold cannot be rewritten under
it, and a correction goes through a return, where it is visible.

**An empty drawer count.** A count left blank was read as a figure, so the
close compared the till against a count nobody had entered. It now says the
count has not been entered and asks for it, instead of printing a difference.

**Voiding a sale a closed day counted.** A closed day is signed off with its
figures; voiding one of its sales afterwards left the closed day saying one
thing and the till another. The void is refused with a sentence saying the day
is closed.

**The close and the Finance page.** Someone who cannot see the shop's money
could still run the close. The close now needs the same permission as Finance,
so the two cannot disagree about who may count the day.

**A closed day whose figures differ.** When the signed-off expected figure and
the live recomputed one differ, the sentence on the screen used to blame only a
change in how the program counts. It now names both causes it could be: a
change in how the program counts, or money that moved after the close.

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
