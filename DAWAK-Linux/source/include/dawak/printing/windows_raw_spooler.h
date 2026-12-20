// Raw bytes into a Windows print queue.
//
// The second route: the receipt is a bitmap, the bitmap is ESC/POS bytes, and
// the spooler carries them to the printer untouched. Nothing here knows what
// the bytes mean - the encoder decides that, and its output is tested without a
// printer - so this file only has to be careful with handles and honest about
// what a successful write proves.
#pragma once

#include "dawak/printing/receipt_print_types.h"

#include <QByteArray>
#include <QString>

namespace dawak::printing {

// Hands the bytes to the named queue as a RAW document.
//
// A true "submitted" means the spooler took the bytes, closed the page and
// closed the document - every one of those answers is checked. It does not mean
// the printer understood them and it certainly does not mean paper came out.
//
// The attempt id names the document in the queue, so a retry of the same
// attempt after a timeout is the same document rather than a second receipt.
PrintOutcome sendRawToQueue(const QByteArray &bytes, const QString &queueName,
                            const QString &attemptId);

} // namespace dawak::printing
