# Printing on the shop's thermal printer

This is the part of DAWAK that a machine here cannot finish. Everything that can
be checked without a printer is checked by `ctest` (see "What is proved" below).
Whether paper comes out, and whether Arabic reads correctly on it, can only be
answered by standing in front of the printer with the receipt in your hand.

Nothing in this program reports a receipt as printed. It reports a job as
**submitted** to the spooler. The paper is the proof.

## What the program does

The receipt is drawn once, by the same function that writes the PDF and fills
the designer's preview, and that one drawing is what goes to the printer. Qt
shapes and joins the Arabic, orders the line right to left and places the Latin
digits; the printer only burns dots. No Arabic code page is used or assumed.

Two routes, chosen in Settings, and neither is a fallback for the other:

| Route | What it uses | When to use it |
| --- | --- | --- |
| Windows printer (default) | `QPrinter` and the printer's own Windows 7 driver | First. It needs nothing but a driver that already prints a test page from Windows. |
| Raw ESC/POS | A raster image encoded as printer commands, written straight into the print queue | Only after the printer's manual has given its command set and its head width, and a test sheet has come out right. |

A failed print is reported as a failure. The program never retries on the other
route by itself: the spooler may already hold the job, and a second receipt at a
counter looks like a second sale.

## Settings

Settings → the printer card. Every field is typed in by whoever installs the
printer; nothing is presented as detected:

- **Route** — Windows printer, or Raw ESC/POS.
- **Printer in Windows** — the queue name exactly as Windows lists it. A queue
  that is not there is a refusal, never a substitution of the Windows default
  printer.
- **Roll width** — 58 mm or 80 mm.
- **Head width (dots)** — the printable width of the print head, from the
  printer's manual. Not the roll width: an 80 mm roll usually prints on about
  72 mm. The program refuses to print while this is "not known".
- **Resolution** — the head's dots per inch (203 is common; the manual says).
- **Image command** — `GS v 0` or `ESC *`, only for the raw route, and only the
  one the manual documents.
- **Cut** — none, full, or partial.
- **Black threshold** — grey below this becomes a dot. Anti-aliased Arabic at
  receipt size sits near the middle of the grey range; if small letters come out
  broken, raise it; if they fill in, lower it.

These live in the program's own settings file on that computer
(`%APPDATA%\DAWAK\printer.ini` on Windows), never in the shop's records, so a
backup carried to another machine does not bring a printer with it.

## What is proved here, by `ctest`

- `printing.bitmap` — the receipt becomes dots with the leftmost dot in the high
  bit, the last column kept, 384- and 576-dot heads, an odd width padded only on
  the right, the threshold deciding what burns, and the same drawing producing
  the same bytes twice.
- `printing.escpos` — exact bytes: the `GS v 0` header and its length fields,
  the 24-dot `ESC *` column command, feed and cut, a whole receipt assembled
  from them, and the refusals: a receipt wider than the head, a printer whose
  width is unknown, and an empty receipt.

Not proved anywhere yet: that a printer prints it.

## Acceptance checklist, on the shop's Windows 7 PC and the shop's printer

Do these in order and write down what came out. A screenshot, a PDF or a
"submitted" line in the program is not an answer to any of them.

1. **Driver route, 80 mm.** Install the printer in Windows and print its own
   test page. Then in DAWAK: Settings → printer card → Route "Windows printer",
   the queue name, Roll width 80 mm, Head width from the manual, Resolution from
   the manual. Save. Press **Print a test sheet**.
   - Did paper come out? Is the shop name readable Arabic?
   - Are the digits `9.00` on the correct side of the Arabic words?
   - Is anything cut off at the left or right edge?
2. **Driver route, 58 mm.** Repeat with the 58 mm roll and the 58 mm head width.
3. **A real receipt.** Sell one dummy item and press **Print receipt**.
   - Total, date, item name, and the shop header all present and readable.
   - A long medicine name wraps instead of running off the paper.
4. **Raw route, if the manual documents it.** Set Route "Raw ESC/POS", the image
   command the manual names, head width and resolution from the manual, cut as
   the printer supports. Save, then **Print a test sheet**.
   - Same questions as step 1. If it prints blank, or prints garbage, the
     command is wrong for this model: write down the model and stop using the
     raw route until it is settled.
5. **Failure cases.** With the printer switched off: press Print receipt. The
   program must say the printer is not available (or that the job failed) and
   the sale must remain exactly as it was. Switch the printer back on and print
   again: the second print is named as a reprint.
6. **Out of paper.** Print with the roll empty. What does the program say, and
   does the printer keep the job in its queue?
7. **Both builds.** x86 on the 32-bit machine and x64 on the 64-bit machine, if
   both are used in the shop.
8. **Evidence.** Photograph each receipt. A photo of the paper is the only
   acceptable proof, and it goes with the machine's model, driver version and
   the settings written above.

## If something is wrong

- **Blank paper, no error.** The raw route is almost certainly using a command
  the printer does not implement. Try the driver route; write down the model.
- **Arabic broken or reversed.** That is not this program: it sends an image.
  Broken Arabic on the driver route means the driver is rendering text itself,
  which only happens if the image route was bypassed. Report it.
- **Right edge missing.** The head width in Settings is larger than the real
  one, or the driver's printable area is smaller than the paper. Lower the head
  width to the manual's figure.
- **Every receipt half printed and the rest on the next one.** The page length
  the driver accepted is shorter than the drawing; note the driver version and
  the roll, and report it.
