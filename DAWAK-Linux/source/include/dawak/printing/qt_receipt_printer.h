// Printing through the printer's own Windows driver.
//
// The receipt image is drawn by the program, so what reaches the driver is
// already shaped Arabic with its digits where Qt put them: the driver only has
// to put dots on paper. This is the default route because it needs nothing from
// the shop but a printer that Windows already prints to.
#pragma once

#include "dawak/printing/receipt_print_types.h"

#include <QImage>
#include <QString>

namespace dawak::printing {

// The names of the queues Windows offers, for the settings screen. Empty on a
// machine with no printers, which is a fact worth showing rather than an error.
QStringList installedQueueNames();

// Sends one rendered receipt to the configured queue.
//
// The image is printed at the size it was drawn at: it is drawn at the width of
// this printer's head, so nothing is stretched to fit and the text keeps the
// size it has on the paper in the shop. A queue that is not there is a refusal,
// never a quiet substitution of the Windows default printer.
PrintOutcome printReceiptWithDriver(const QImage &receipt, const PrinterProfile &profile,
                                    const QString &documentName);

} // namespace dawak::printing
