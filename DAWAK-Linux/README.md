# DAWAK Linux

The pharmacy program for a Linux desktop. One file: download it, make it runnable, start it.

## Latest: 0.1.5

Install the .deb. It is the one that works on a machine where the AppImage will
not start, and it carries its own Qt so nothing else has to be installed.

- DAWAK-Linux-0.1.5-x86_64.deb
- 20618986 bytes
- version 0.1.5, built from source c44910b
- sha256 db2e99b1b6b8f5e82fc24ea7087a6a7ec756e9470581831e0daf82e357aa6a00
- needs a 64-bit x86 Linux with glibc 2.34 or newer (Ubuntu 22.04 or newer,
  Debian 12 or newer, Fedora 35 or newer) and a desktop session

    sudo apt install ./DAWAK-Linux-0.1.5-x86_64.deb

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.5-x86_64.deb

The AppImage is the same program in one file:

- DAWAK-Linux-0.1.5-x86_64.AppImage
- 26835448 bytes
- sha256 d505aa45995805899646260d3b89da6491769f00e554f49a7606d8c936d90b02
- on Ubuntu 24.04 and later, start it as ./DAWAK-Linux-0.1.5-x86_64.AppImage --appimage-extract-and-run

Direct link: https://raw.githubusercontent.com/solo-N/dawak-download/main/DAWAK-Linux/DAWAK-Linux-0.1.5-x86_64.AppImage

What 0.1.5 is: the money and the stock stop telling a shop something that is
not true.

**Money out of the drawer.** Cash paid to a supplier now reaches the day's
money out and the expected drawer; a card, wallet or bank payment to a supplier
does not, because it never touched the till. A purchase counts as money out on
the day it was paid, not the day the boxes arrived, and an order paid at the
counter and never delivered still counts.

**An order with a line nobody has priced.** Its total is not a total, so it
saves as provisional: the boxes enter the stock with their quantity, batch and
expiry and no cost, "paid now" is refused while any line is unpriced, the
supplier's balance names those orders apart instead of netting them, and the
day's money out never includes them. The purchase list says "not priced" where
it used to print 0.00, and the order's page says the total is not known.

**A supplier who owes the shop.** Returning goods against an order that was
paid in full leaves a credit. It used to make the balance negative and drop the
supplier off the balance page entirely. It now shows as a credit, in minus and
in words, and the credit is totalled apart from what the shop owes so it cannot
net itself off another supplier's debt.

**Money a supplier hands back.** A return now says how it was settled: on the
account, or cash, bank or wallet back. Cash back is counted into the drawer, in
the day's figures, the cash box and the close's expected figure, so the close
reconciles instead of coming up short by the refund with nothing to explain it.

**Stock that arrived already expired.** A supplier does deliver short-dated
stock, so the batch is taken in and the program says plainly that it is on the
shelf and cannot be sold: the expiry is red on the line, the order's page says
it in a sentence, and the new-order form warns as soon as a past date is typed.

**Stock with no expiry at all.** An empty date was stored as an empty text,
which sorted before every real date: those units were counted as expired and
left out of the stock at the same time. A batch with no date is a batch with no
date now, and an existing shop's figures correct themselves the first time the
program starts.

**The medicine list.** A line repeating a medicine from an earlier line, or a
barcode another medicine already has, is refused and counted apart instead of
being written. A duplicated line used to replace a medicine's name while
keeping someone else's price, and a shared barcode is a scan at the till that
can sell the wrong box.

**A closed day.** The three money cards and the close row no longer show two
different expected figures without saying which is which: the close keeps its
own signed-off expected and counted figures with its date, the live figure is
marked as recomputed now, and where they differ a sentence says the difference
is a change in how the program counts, not money that moved.

**The reports page** says when its figures were last read, and keeps saying it
while it is showing figures it could not refresh.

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
