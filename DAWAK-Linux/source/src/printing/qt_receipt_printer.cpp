#include "dawak/printing/qt_receipt_printer.h"

#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPrinter>
#include <QPrinterInfo>
#include <QSizeF>

namespace dawak::printing {

QStringList installedQueueNames()
{
    QStringList names;
    const auto printers = QPrinterInfo::availablePrinters();
    for (const QPrinterInfo &info : printers)
        names << info.printerName();
    names.sort(Qt::CaseInsensitive);
    return names;
}

PrintOutcome printReceiptWithDriver(const QImage &receipt, const PrinterProfile &profile,
                                    const QString &documentName)
{
    PrintOutcome outcome;
    outcome.backend = Backend::WindowsDriver;

    if (receipt.isNull()) {
        outcome.errorCode = QStringLiteral("receipt-empty");
        outcome.errorText = QStringLiteral("The receipt was not drawn, so nothing was sent to the printer.");
        return outcome;
    }

    // The queue he chose, by the name Windows gave it. If it is not there - the
    // printer was uninstalled, renamed, or is on another machine - that is the
    // answer. Falling back to the Windows default printer would put a customer's
    // receipt on whatever printer happens to be first.
    const QPrinterInfo info = QPrinterInfo::printerInfo(profile.queueName);
    if (profile.queueName.trimmed().isEmpty() || info.isNull()) {
        outcome.errorCode = QStringLiteral("printer-not-found");
        outcome.errorText =
            QStringLiteral("The printer named in Settings is not installed on this computer.");
        return outcome;
    }

    QPrinter printer(info, QPrinter::HighResolution);
    if (!printer.isValid()) {
        outcome.errorCode = QStringLiteral("printer-invalid");
        outcome.errorText = QStringLiteral("Windows will not report this printer as usable.");
        return outcome;
    }

    // The receipt's own length, at the roll's width: the page is as long as the
    // drawing, so the driver is not left to guess a length or to cut the bottom
    // off a long receipt.
    const double widthMm = profile.nominalWidthMm();
    const double heightMm = widthMm * double(receipt.height()) / double(receipt.width());
    const QPageSize page(QSizeF(widthMm, heightMm), QPageSize::Millimeter,
                         QStringLiteral("DAWAK receipt"), QPageSize::ExactMatch);
    // The bitmap is a picture of dots at the print head's resolution, and the
    // page is measured in millimetres. Nothing tied the two together: a driver
    // at 300 dpi drew a 203-dot-per-inch drawing one pixel to one device pixel,
    // and a receipt that should be 72 mm wide came out at 48. The driver is
    // asked for the head's own resolution, and a driver that will not give it
    // is a receipt of the wrong physical size, which is refused rather than
    // printed at the wrong size.
    printer.setResolution(profile.resolutionDpi);
    if (printer.resolution() != profile.resolutionDpi) {
        outcome.errorCode = QStringLiteral("printer-resolution-mismatch");
        outcome.errorText = QStringLiteral(
            "This printer's driver will not print at %1 dpi, so the receipt would come out at the "
            "wrong size. Nothing was sent.")
                                .arg(profile.resolutionDpi);
        return outcome;
    }
    printer.setPageSize(page);
    printer.setPageMargins(QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    printer.setFullPage(true);
    printer.setDocName(documentName);

    QPainter painter;
    if (!painter.begin(&printer)) {
        outcome.errorCode = QStringLiteral("printer-start-failed");
        outcome.errorText =
            QStringLiteral("The printer did not accept the job. Check that it is switched on and has paper.");
        return outcome;
    }

    // The width the driver will actually print on, not the width of the roll:
    // an 80 mm roll usually prints on about 72 mm, and drawing to the roll's
    // width would put the price column off the paper.
    const QRect device = printer.pageRect(QPrinter::DevicePixel).toRect();
    if (device.width() > 0 && receipt.width() > device.width() + 2) {
        painter.end();
        outcome.errorCode = QStringLiteral("receipt-wider-than-printer");
        outcome.errorText = QStringLiteral(
            "The receipt is drawn wider than this printer can print. Nothing was sent.");
        return outcome;
    }

    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QPoint(0, 0), receipt);
    const bool ended = painter.end();

    const QPrinter::PrinterState state = printer.printerState();
    if (!ended || state == QPrinter::Error || state == QPrinter::Aborted) {
        outcome.errorCode = QStringLiteral("printer-job-failed");
        outcome.errorText =
            QStringLiteral("The printer reported a problem with the job. The receipt may not be on the paper.");
        return outcome;
    }

    // Accepted by the spooler. That is all this program can know: whether paper
    // came out is something only a person standing at the printer can see.
    outcome.ok = true;
    outcome.submitted = true;
    return outcome;
}

} // namespace dawak::printing
