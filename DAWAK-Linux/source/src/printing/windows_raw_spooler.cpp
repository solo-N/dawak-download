#include "dawak/printing/windows_raw_spooler.h"

#include "dawak/printing/spool_job.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <winspool.h>
#endif

namespace dawak::printing {

#ifdef Q_OS_WIN

namespace {

// The last thing Windows said about this thread's spooler calls. GetLastError
// is per thread, and the job runs on a worker of its own, so this is read on
// that worker and nowhere else.
QString spoolerLastError()
{
    const DWORD code = GetLastError();
    if (code == 0)
        return QString();
    wchar_t *text = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
            | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<wchar_t *>(&text), 0, nullptr);
    QString message;
    if (length > 0 && text)
        message = QString::fromWCharArray(text, int(length)).trimmed();
    if (text)
        LocalFree(text);
    if (message.isEmpty())
        return QStringLiteral("Windows error %1").arg(code);
    return message;
}

SpoolerApi win32SpoolerApi()
{
    SpoolerApi api;
    api.open = [](const QString &queueName, void **handle) {
        // The queue name is used exactly as Windows holds it: OpenPrinterW is
        // asked about that queue and nothing else, so a raw job cannot land on
        // another printer that happens to be the default.
        HANDLE printer = nullptr;
        const BOOL opened = OpenPrinterW(
            const_cast<wchar_t *>(reinterpret_cast<const wchar_t *>(queueName.utf16())), &printer,
            nullptr);
        if (!opened)
            return false;
        *handle = printer;
        return true;
    };
    api.startDoc = [](void *handle, const QString &documentName) {
        DOC_INFO_1W doc;
        const std::wstring name = documentName.toStdWString();
        doc.pDocName = const_cast<wchar_t *>(name.c_str());
        doc.pOutputFile = nullptr;
        doc.pDatatype = const_cast<wchar_t *>(L"RAW");
        return quint32(StartDocPrinterW(static_cast<HANDLE>(handle), 1,
                                        reinterpret_cast<LPBYTE>(&doc)));
    };
    api.startPage = [](void *handle) {
        return StartPagePrinter(static_cast<HANDLE>(handle)) != FALSE;
    };
    api.write = [](void *handle, const char *data, int length) {
        DWORD written = 0;
        if (!WritePrinter(static_cast<HANDLE>(handle), const_cast<char *>(data), DWORD(length),
                          &written))
            return -1;
        return int(written);
    };
    api.endPage = [](void *handle) {
        return EndPagePrinter(static_cast<HANDLE>(handle)) != FALSE;
    };
    api.endDoc = [](void *handle) { return EndDocPrinter(static_cast<HANDLE>(handle)) != FALSE; };
    api.close = [](void *handle) { ClosePrinter(static_cast<HANDLE>(handle)); };
    api.lastError = []() { return spoolerLastError(); };
    return api;
}

} // namespace

PrintOutcome sendRawToQueue(const QByteArray &bytes, const QString &queueName,
                            const QString &attemptId)
{
    return runSpoolJob(bytes, queueName, attemptId, win32SpoolerApi(), kSpoolTimeoutMs);
}

#else

// Every other platform: the raw route is a Windows spooler route, and saying so
// is better than pretending. The encoder itself is portable and is tested
// everywhere; only the transport is missing.
PrintOutcome sendRawToQueue(const QByteArray &bytes, const QString &queueName,
                            const QString &attemptId)
{
    Q_UNUSED(bytes)
    Q_UNUSED(queueName)
    Q_UNUSED(attemptId)
    PrintOutcome outcome;
    outcome.backend = Backend::EscPosRaw;
    outcome.errorCode = QStringLiteral("raw-spooler-windows-only");
    outcome.errorText =
        QStringLiteral("Raw printing uses the Windows print queue and is not available on this system.");
    return outcome;
}

#endif

} // namespace dawak::printing
