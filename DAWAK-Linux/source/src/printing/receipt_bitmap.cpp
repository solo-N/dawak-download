#include "dawak/printing/receipt_bitmap.h"

namespace dawak::printing {

bool MonoBitmap::dotAt(int x, int y) const
{
    if (x < 0 || y < 0 || x >= widthDots || y >= heightDots)
        return false;
    const int index = y * bytesPerRow() + x / 8;
    if (index < 0 || index >= packed.size())
        return false;
    const int bit = 7 - (x % 8);
    return (static_cast<unsigned char>(packed.at(index)) >> bit) & 0x01;
}

MonoBitmap toMonoBitmap(const QImage &image, int threshold)
{
    MonoBitmap bitmap;
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return bitmap;

    // One grey value per pixel, whatever the image was: a colour receipt is
    // black on white, and asking Qt for luminance here keeps the decision to
    // burn a dot in one place.
    const QImage grey = image.convertToFormat(QImage::Format_Grayscale8);
    if (grey.isNull())
        return bitmap;

    const int clamped = threshold < 1 ? 1 : (threshold > 254 ? 254 : threshold);
    bitmap.widthDots = grey.width();
    bitmap.heightDots = grey.height();
    const int rowBytes = bitmap.bytesPerRow();
    bitmap.packed = QByteArray(rowBytes * bitmap.heightDots, '\0');

    for (int y = 0; y < grey.height(); ++y) {
        const uchar *line = grey.constScanLine(y);
        char *out = bitmap.packed.data() + y * rowBytes;
        for (int x = 0; x < grey.width(); ++x) {
            if (line[x] >= clamped)
                continue;
            out[x / 8] = static_cast<char>(static_cast<unsigned char>(out[x / 8]) | (0x80 >> (x % 8)));
        }
    }
    return bitmap;
}

} // namespace dawak::printing
