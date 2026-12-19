#include "dawak/printing/windows_raw_spooler.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <winspool.h>
#endif

namespace dawak::printing {

#ifdef Q_OS_WIN

PrintOutcome sendRawToQueue(const QByteArray &bytes, const QString &queueName)
{
    PrintOutcome outcome;
    outcome.backend = Backend::EscPosRaw;

    if (bytes.isEmpty()) {
        outcome.errorCode = QStringLiteral("nothing-to-send");
        outcome.errorText = QStringLiteral("There were no bytes to send to the printer.");
        return outcome;
    }
    if (queueName.trimmed().isEmpty()) {
        outcome.errorCode = QStringLiteral("printer-not-found");
        outcome.errorText = QStringLiteral("No printer is named in Settings.");
        return outcome;
    }

    // The queue name is used exactly as Windows holds it: OpenPrinterW is asked
    // about that queue and nothing else, so a raw job cannot land on another
    // printer that happens to be the default.
    HANDLE printer = nullptr;
    if (!OpenPrinterW(const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(queueName.utf16())),
                      &printer, nullptr)) {
        outcome.errorCode = QStringLiteral("printer-not-found");
        outcome.errorText =
            QStringLiteral("The printer named in Settings is not installed on this computer.");
        return outcome;
    }

    auto closeWith = [&outcome, &printer](const char *code, const QString &text) {
        if (printer)
            ClosePrinter(printer);
        printer = nullptr;
        outcome.errorCode = QString::fromLatin1(code);
        outcome.errorText = text;
        return outcome;
    };

    DOC_INFO_1W doc;
    doc.pDocName = const_cast<wchar_t *>(L"DAWAK receipt");
    doc.pOutputFile = nullptr;
    doc.pDatatype = const_cast<wchar_t *>(L"RAW");

    const DWORD jobId = StartDocPrinterW(printer, 1, reinterpret_cast<LPBYTE>(&doc));
    if (jobId == 0) {
        return closeWith("spooler-start-doc-failed",
                         QStringLiteral("Windows refused to start the print job. Check the printer's queue."));
    }
    if (!StartPagePrinter(printer)) {
        EndDocPrinter(printer);
        return closeWith("spooler-start-page-failed",
                         QStringLiteral("Windows refused to start a page on this printer."));
    }

    // WritePrinter may take fewer bytes than it was given, so the loop counts
    // what was taken rather than assuming the whole buffer went.
    DWORD written = 0;
    DWORD offset = 0;
    const DWORD total = static_cast<DWORD>(bytes.size());
    bool writeFailed = false;
    while (offset < total) {
        DWORD chunk = 0;
        const BOOL ok = WritePrinter(printer, const_cast<char *>(bytes.constData()) + offset,
                                     total - offset, &chunk);
        if (!ok || chunk == 0) {
            writeFailed = true;
            break;
        }
        offset += chunk;
        written += chunk;
    }

    EndPagePrinter(printer);
    EndDocPrinter(printer);

    if (writeFailed) {
        return closeWith("spooler-write-failed",
                         QStringLiteral("Windows took part of the receipt and then stopped. "
                                        "The paper may hold a partial receipt."));
    }

    ClosePrinter(printer);
    printer = nullptr;
    outcome.ok = true;
    outcome.submitted = true;
    return outcome;
}

#else

// Every other platform: the raw route is a Windows spooler route, and saying so
// is better than pretending. The encoder itself is portable and is tested
// everywhere; only the transport is missing.
PrintOutcome sendRawToQueue(const QByteArray &bytes, const QString &queueName)
{
    Q_UNUSED(bytes)
    Q_UNUSED(queueName)
    PrintOutcome outcome;
    outcome.backend = Backend::EscPosRaw;
    outcome.errorCode = QStringLiteral("raw-spooler-windows-only");
    outcome.errorText =
        QStringLiteral("Raw printing uses the Windows print queue and is not available on this system.");
    return outcome;
}

#endif

} // namespace dawak::printing
