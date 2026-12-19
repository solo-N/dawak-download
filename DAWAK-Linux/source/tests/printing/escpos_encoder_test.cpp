// The ESC/POS bytes, against known-good output, without a printer in the room.
//
// Every byte a thermal printer receives is compared here with the bytes the
// command reference says: the raster header's length fields, the column packing
// of the 24-dot command, the feed and the cut. A wrong length field prints a
// blank receipt or a torn one, and it is the kind of fault that only shows up
// at the counter - so it is checked here instead.
#include "dawak/printing/escpos_encoder.h"
#include "dawak/printing/receipt_bitmap.h"

#include <QCoreApplication>

#include <cstdio>

using namespace dawak::printing;

namespace {

QByteArray bytesOf(const QByteArray &in)
{
    return in;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    auto check = [&failures](bool ok, const char *what) {
        if (!ok) {
            std::printf("FAIL %s\n", what);
            ++failures;
        }
    };

    // --- the header, byte for byte -----------------------------------------
    // 576 dots wide is 72 bytes: 0x48, so xL=0x48, xH=0x00. Eight rows.
    const QByteArray header = gsV0Header(576, 8);
    const QByteArray expectedHeader = QByteArray::fromHex("1D763000" "4800" "0800");
    check(header == expectedHeader, "GS v 0 header carries the right length fields");

    // A head whose width is not a whole number of bytes rounds up in the field,
    // exactly as the packed rows are rounded up.
    const QByteArray oddHeader = gsV0Header(13, 1);
    check(oddHeader == QByteArray::fromHex("1D763000" "0200" "0100"),
          "an odd width rounds up to whole bytes in the header too");

    // --- the 24-dot column command ----------------------------------------
    check(escStarColumnCommand(576) == QByteArray::fromHex("1B2A21" "4002"),
          "ESC * 24-dot double density names 576 columns");

    // --- feed and cut ------------------------------------------------------
    check(feedCommand(3) == QByteArray::fromHex("1B6403"), "feed three lines");
    check(feedCommand(0).isEmpty(), "no feed asked for, no bytes sent");
    check(cutCommand(CutMode::Full) == QByteArray::fromHex("1D5600"), "full cut");
    check(cutCommand(CutMode::Partial) == QByteArray::fromHex("1D5601"), "partial cut");
    check(cutCommand(CutMode::None).isEmpty(), "no cut asked for, no bytes sent");

    // --- a whole receipt ---------------------------------------------------
    MonoBitmap bitmap;
    bitmap.widthDots = 16;
    bitmap.heightDots = 2;
    // Row 0: dots at x=0 and x=15. Row 1: nothing.
    bitmap.packed = QByteArray::fromHex("8001" "0000");

    PrinterProfile profile;
    profile.backend = Backend::EscPosRaw;
    profile.paper = PaperWidth::Mm58;
    profile.printableDots = 384;
    profile.raster = RasterCommand::GsV0;
    profile.feedLines = 2;
    profile.cut = CutMode::Full;

    QString error;
    const QByteArray receipt = encodeRasterReceipt(bitmap, profile, &error);
    check(error.isEmpty(), "a receipt that fits is encoded without complaint");
    const QByteArray expected = QByteArray::fromHex("1D763000" "0200" "0200" "8001" "0000")
                                + QByteArray::fromHex("1B6402") + QByteArray::fromHex("1D5600");
    check(receipt == expected, "the whole receipt is the header, the dots, the feed and the cut");

    // --- the refusals ------------------------------------------------------
    // Wider than the head: refused by name, not printed with its price column
    // cut off.
    QString tooWide;
    const QByteArray refused = encodeRasterReceipt(bitmap, [&] {
        PrinterProfile p = profile;
        p.printableDots = 8;
        return p;
    }(), &tooWide);
    check(refused.isEmpty(), "a receipt wider than the head is not encoded");
    check(tooWide == QStringLiteral("receipt-wider-than-printer"), "and the reason is named");

    // A printer whose width nobody measured: refused rather than guessed. A
    // guessed width is a receipt that fits this printer and not the next one.
    QString noWidth;
    const QByteArray unmeasured = encodeRasterReceipt(bitmap, [&] {
        PrinterProfile p = profile;
        p.printableDots = 0;
        return p;
    }(), &noWidth);
    check(unmeasured.isEmpty(), "an unmeasured printer prints nothing");
    check(noWidth == QStringLiteral("printer-width-unknown"), "and says the width is unknown");

    // Nothing to print.
    QString emptyReason;
    const QByteArray nothing = encodeRasterReceipt(MonoBitmap(), profile, &emptyReason);
    check(nothing.isEmpty(), "an empty receipt is not sent");
    check(emptyReason == QStringLiteral("receipt-empty"), "and says it is empty");

    // --- the 24-dot route packs the same drawing ---------------------------
    PrinterProfile star = profile;
    star.raster = RasterCommand::EscStar;
    star.cut = CutMode::None;
    star.feedLines = 0;
    QString starError;
    const QByteArray starBytes = encodeRasterReceipt(bitmap, star, &starError);
    check(starError.isEmpty(), "the column route encodes the same bitmap");
    // ESC * 33, 16 columns, then 16 columns of 3 bytes each: row 0's two dots
    // are the top bit of column 0 and of column 15. Then one line of feed per
    // pass, as the profile asks for none at the end.
    const QByteArray expectedStar = QByteArray::fromHex("1B2A21" "1000")
                                    + QByteArray::fromHex("800000")
                                    + QByteArray(14 * 3, '\0')
                                    + QByteArray::fromHex("800000")
                                    + QByteArray::fromHex("1B6403");
    check(starBytes == expectedStar, "24-dot columns carry the top row's dots in the top bits");

    if (failures == 0)
        std::printf("escpos encoder: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
