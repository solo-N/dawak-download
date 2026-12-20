// The receipt as dots, for a thermal head.
//
// A thermal printer can only burn dots. The receipt is drawn by Qt - Arabic
// shaped, joined, laid out right to left, Latin digits placed by Qt - and this
// turns that drawing into the one-bit rows the printer understands. Nothing
// here knows Arabic: it sees grey pixels and decides black or white, which is
// the point. The printer's firmware never gets to shape the text its own way.
#pragma once

#include <QByteArray>
#include <QImage>

namespace dawak::printing {

struct MonoBitmap {
    int widthDots = 0;
    int heightDots = 0;
    // One row per line, ceil(widthDots / 8) bytes per row, and inside a byte
    // the leftmost dot is the high bit - the order every ESC/POS raster command
    // uses. A row is padded on the right, so the last printed column is never
    // lost and never shifted.
    QByteArray packed;

    bool isNull() const { return widthDots <= 0 || heightDots <= 0 || packed.isEmpty(); }
    int bytesPerRow() const { return (widthDots + 7) / 8; }
    bool dotAt(int x, int y) const;
    // Whether the packed rows are the size the width and height claim, and
    // whether the padding bits past the last dot column are zero. A row that is
    // short, or padding that carries dots, is a picture read past its end and a
    // strip of noise down the paper.
    bool isValid() const;
    // How many dots are burnt. A receipt with none of them is a blank slip:
    // the printer would happily feed and cut a metre of nothing.
    int inkDots() const;
};

// Grey below the threshold is a dot. The threshold is a setting, not a
// constant: anti-aliased Arabic at this size sits close to the middle of the
// grey range, and where it lands decides whether the strokes survive the
// printer. Proved on paper, not on screen.
MonoBitmap toMonoBitmap(const QImage &image, int threshold);

} // namespace dawak::printing
