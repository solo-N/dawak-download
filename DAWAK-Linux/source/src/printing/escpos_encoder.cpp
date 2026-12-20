#include "dawak/printing/escpos_encoder.h"

namespace dawak::printing {
namespace {

void appendByte(QByteArray &out, int value)
{
    out.append(static_cast<char>(value & 0xFF));
}

} // namespace

QByteArray gsV0Header(int widthDots, int bandHeightDots)
{
    const int widthBytes = (widthDots + 7) / 8;
    QByteArray header;
    appendByte(header, 0x1D); // GS
    appendByte(header, 0x76); // v
    appendByte(header, 0x30); // 0
    appendByte(header, 0x00); // m: normal, not doubled
    appendByte(header, widthBytes & 0xFF);
    appendByte(header, (widthBytes >> 8) & 0xFF);
    appendByte(header, bandHeightDots & 0xFF);
    appendByte(header, (bandHeightDots >> 8) & 0xFF);
    return header;
}

QByteArray escStarColumnCommand(int widthDots)
{
    QByteArray header;
    appendByte(header, 0x1B); // ESC
    appendByte(header, 0x2A); // *
    appendByte(header, 33);   // m = 33: 24 dots, double density
    appendByte(header, widthDots & 0xFF);
    appendByte(header, (widthDots >> 8) & 0xFF);
    return header;
}

QByteArray feedCommand(int lines)
{
    QByteArray out;
    if (lines <= 0)
        return out;
    appendByte(out, 0x1B); // ESC
    appendByte(out, 0x64); // d
    appendByte(out, lines > 255 ? 255 : lines);
    return out;
}

QByteArray cutCommand(CutMode mode)
{
    QByteArray out;
    switch (mode) {
    case CutMode::Full:
        appendByte(out, 0x1D);
        appendByte(out, 0x56);
        appendByte(out, 0x00);
        break;
    case CutMode::Partial:
        appendByte(out, 0x1D);
        appendByte(out, 0x56);
        appendByte(out, 0x01);
        break;
    case CutMode::None:
        break;
    }
    return out;
}

QByteArray encodeRasterReceipt(const MonoBitmap &bitmap, const PrinterProfile &profile,
                               QString *errorCode)
{
    auto fail = [errorCode](const char *code) {
        if (errorCode)
            *errorCode = QString::fromLatin1(code);
        return QByteArray();
    };

    if (profile.printableDots <= 0)
        return fail("printer-width-unknown");
    if (bitmap.isNull())
        return fail("receipt-empty");
    // The packed rows are read straight through below, so they are checked
    // first: a row that is short is a read past the end of the buffer, and
    // padding that carries dots is a stripe of noise down the paper.
    if (!bitmap.isValid())
        return fail("receipt-bitmap-invalid");
    // A slip with no dots on it is a metre of blank paper and a cut. Something
    // went wrong upstream - an empty sale, a drawing that never happened - and
    // printing nothing is the honest answer.
    if (bitmap.inkDots() == 0)
        return fail("receipt-blank");
    // A receipt wider than the head is a receipt with its right edge cut off,
    // and on this paper the right edge is where the price sits.
    if (bitmap.widthDots > profile.printableDots)
        return fail("receipt-wider-than-printer");

    QByteArray out;
    const int rowBytes = bitmap.bytesPerRow();

    if (profile.raster == RasterCommand::GsV0) {
        // Bands of at most 255 rows: the command's height field is a word, but
        // a band that fits one byte is what the cheap controllers accept, and
        // a smaller band costs nothing.
        const int bandRows = 255;
        for (int top = 0; top < bitmap.heightDots; top += bandRows) {
            const int rows = qMin(bandRows, bitmap.heightDots - top);
            out += gsV0Header(bitmap.widthDots, rows);
            out.append(bitmap.packed.constData() + top * rowBytes, rows * rowBytes);
        }
    } else {
        // ESC *: 24 rows per pass, one three-byte column per dot column.
        const int bandRows = 24;
        for (int top = 0; top < bitmap.heightDots; top += bandRows) {
            out += escStarColumnCommand(bitmap.widthDots);
            for (int x = 0; x < bitmap.widthDots; ++x) {
                int b0 = 0;
                int b1 = 0;
                int b2 = 0;
                for (int bit = 0; bit < 8; ++bit) {
                    if (bitmap.dotAt(x, top + bit))
                        b0 |= 0x80 >> bit;
                    if (bitmap.dotAt(x, top + 8 + bit))
                        b1 |= 0x80 >> bit;
                    if (bitmap.dotAt(x, top + 16 + bit))
                        b2 |= 0x80 >> bit;
                }
                appendByte(out, b0);
                appendByte(out, b1);
                appendByte(out, b2);
            }
            out += feedCommand(3); // one line of the paper per pass
        }
    }

    out += feedCommand(profile.feedLines);
    out += cutCommand(profile.cut);
    return out;
}

} // namespace dawak::printing
