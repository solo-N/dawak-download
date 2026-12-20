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

bool MonoBitmap::isValid() const
{
    if (isNull())
        return false;
    if (packed.size() != bytesPerRow() * heightDots)
        return false;
    const int usedBits = widthDots % 8;
    if (usedBits != 0) {
        // The unused bits at the end of every row must be clear.
        const unsigned char spare = static_cast<unsigned char>(0xFF >> usedBits);
        for (int y = 0; y < heightDots; ++y) {
            const unsigned char last =
                static_cast<unsigned char>(packed.at(y * bytesPerRow() + bytesPerRow() - 1));
            if ((last & spare) != 0)
                return false;
        }
    }
    return true;
}

int MonoBitmap::inkDots() const
{
    if (!isValid())
        return 0;
    int count = 0;
    for (int y = 0; y < heightDots; ++y) {
        const char *row = packed.constData() + y * bytesPerRow();
        for (int index = 0; index < bytesPerRow(); ++index)
            count += __builtin_popcount(static_cast<unsigned char>(row[index]));
    }
    return count;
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
