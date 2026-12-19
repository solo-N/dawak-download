// The receipt as dots: the packing a thermal head needs, and the refusals.
//
// What can be checked without a printer is checked here: that a black pixel
// becomes the bit the command means, that the leftmost dot is the high bit and
// the last column is not lost to padding, that 58 mm and 80 mm widths produce
// the byte counts their heads need, and that the same drawing always produces
// the same bytes.
#include "dawak/printing/receipt_bitmap.h"

#include <QCoreApplication>
#include <QImage>

#include <cstdio>

using namespace dawak::printing;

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

    // A 10 x 2 image: white, with the first and last pixel of the first row
    // black. Ten dots is two bytes a row, and the two black dots are the high
    // bit of the first byte and the second bit of the second byte.
    QImage image(10, 2, QImage::Format_RGB32);
    image.fill(Qt::white);
    image.setPixel(0, 0, qRgb(0, 0, 0));
    image.setPixel(9, 0, qRgb(0, 0, 0));
    const MonoBitmap small = toMonoBitmap(image, 160);
    check(small.widthDots == 10 && small.heightDots == 2, "size follows the image");
    check(small.bytesPerRow() == 2, "ten dots are two bytes a row");
    check(small.packed.size() == 4, "two rows of two bytes");
    check(small.dotAt(0, 0), "the leftmost dot is set");
    check(small.dotAt(9, 0), "the last column survives the padding");
    check(!small.dotAt(1, 0), "a white pixel stays white");
    check(static_cast<unsigned char>(small.packed.at(0)) == 0x80, "leftmost dot is the high bit");
    check(static_cast<unsigned char>(small.packed.at(1)) == 0x40, "tenth dot is the second bit");
    check(static_cast<unsigned char>(small.packed.at(2)) == 0x00, "the second row is empty");

    // The same drawing twice gives the same bytes: a receipt that changed shape
    // between two presses would be a receipt that cannot be checked.
    const MonoBitmap again = toMonoBitmap(image, 160);
    check(again.packed == small.packed, "the conversion is deterministic");

    // The threshold decides what the printer burns. A grey the eye reads as ink
    // becomes a dot at a high threshold and stays paper at a low one.
    QImage grey(4, 1, QImage::Format_RGB32);
    grey.fill(QColor(120, 120, 120));
    const MonoBitmap dark = toMonoBitmap(grey, 160);
    const MonoBitmap light = toMonoBitmap(grey, 100);
    check(dark.dotAt(0, 0), "grey 120 is a dot at threshold 160");
    check(!light.dotAt(0, 0), "grey 120 is paper at threshold 100");

    // Both roll widths, at the dot counts their heads are documented with. The
    // number comes from the profile, not from the roll: these two are the
    // common heads, and the program must handle either.
    for (const int dots : {384, 576}) {
        QImage wide(dots, 3, QImage::Format_RGB32);
        wide.fill(Qt::white);
        const MonoBitmap bmp = toMonoBitmap(wide, 160);
        check(bmp.widthDots == dots, "the width is the head's, dot for dot");
        check(bmp.bytesPerRow() == dots / 8, "a whole-byte head needs exactly width/8 bytes");
        check(bmp.packed.size() == (dots / 8) * 3, "three rows of that width");
    }

    // An image that is not a whole number of bytes wide keeps every column and
    // pads only the right.
    QImage odd(13, 1, QImage::Format_RGB32);
    odd.fill(Qt::white);
    odd.setPixel(12, 0, qRgb(0, 0, 0));
    const MonoBitmap oddBits = toMonoBitmap(odd, 160);
    check(oddBits.bytesPerRow() == 2, "thirteen dots are two bytes");
    check(oddBits.dotAt(12, 0), "the thirteenth dot is kept");

    // Nothing in, nothing out - and no crash.
    const MonoBitmap empty = toMonoBitmap(QImage(), 160);
    check(empty.isNull(), "an empty image makes an empty bitmap");
    check(!empty.dotAt(0, 0), "asking an empty bitmap for a dot is safe");

    if (failures == 0)
        std::printf("receipt bitmap: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
