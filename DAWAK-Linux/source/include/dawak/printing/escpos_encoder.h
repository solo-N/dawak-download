// The bytes of an ESC/POS raster receipt.
//
// Kept apart from Windows on purpose: this file takes a monochrome bitmap and a
// printer profile and returns the bytes, so its output can be compared against
// known-good output on a machine that has no printer and no Windows - which is
// the only way any of it can be checked before the shop's paper is used.
#pragma once

#include "dawak/printing/receipt_bitmap.h"
#include "dawak/printing/receipt_print_types.h"

#include <QByteArray>
#include <QString>

namespace dawak::printing {

// The raster image, then the feed and cut the profile asks for. Refuses, with a
// named reason, an image wider than the printer's head: a clipped right edge on
// a receipt is a price column missing, and it is better to print nothing than
// half a receipt.
QByteArray encodeRasterReceipt(const MonoBitmap &bitmap, const PrinterProfile &profile,
                               QString *errorCode);

// The command sequences, each in one place so a test can compare exact bytes.
QByteArray gsV0Header(int widthDots, int bandHeightDots);
QByteArray escStarColumnCommand(int widthDots);
QByteArray feedCommand(int lines);
QByteArray cutCommand(CutMode mode);

} // namespace dawak::printing
