#include "dawak/printing/spool_job.h"

#include <QStringList>

#include <chrono>
#include <future>
#include <memory>
#include <thread>

namespace dawak::printing {
namespace {

// What the worker fills in, read by the caller only when the worker finished.
struct JobResult
{
    PrintOutcome outcome;
    bool done = false;
};

PrintOutcome refused(const char *code, const QString &text)
{
    PrintOutcome outcome;
    outcome.backend = Backend::EscPosRaw;
    outcome.errorCode = QString::fromLatin1(code);
    outcome.errorText = text;
    return outcome;
}

// The five calls in order, with every answer looked at. This runs on the worker;
// it touches nothing the caller reads until it has finished.
void runTheJob(const QByteArray &bytes, const QString &queueName, const QString &attemptId,
               const SpoolerApi &api, JobResult *result)
{
    auto &outcome = result->outcome;
    outcome.backend = Backend::EscPosRaw;

    void *handle = nullptr;
    if (!api.open || !api.open(queueName, &handle) || !handle) {
        outcome = refused("printer-not-found",
                          QStringLiteral("The printer named in Settings is not installed on this "
                                         "computer."));
        return;
    }
    auto closeHandle = [&api, &handle]() {
        if (handle && api.close)
            api.close(handle);
        handle = nullptr;
    };

    const QString documentName = rawDocumentName(attemptId);
    const quint32 jobId = api.startDoc ? api.startDoc(handle, documentName) : 0;
    if (jobId == 0) {
        closeHandle();
        outcome = refused("spooler-start-doc-failed",
                          QStringLiteral("Windows refused to start the print job: %1")
                              .arg(api.lastError ? api.lastError() : QString()));
        return;
    }
    if (!api.startPage || !api.startPage(handle)) {
        if (api.endDoc)
            api.endDoc(handle);
        closeHandle();
        outcome = refused("spooler-start-page-failed",
                          QStringLiteral("Windows refused to start a page on this printer: %1")
                              .arg(api.lastError ? api.lastError() : QString()));
        return;
    }

    // WritePrinter may take fewer bytes than it was given, so the loop counts
    // what was taken rather than assuming the whole buffer went.
    int offset = 0;
    bool writeFailed = false;
    while (offset < bytes.size()) {
        const int chunk = api.write ? api.write(handle, bytes.constData() + offset,
                                                bytes.size() - offset)
                                    : -1;
        if (chunk <= 0) {
            writeFailed = true;
            break;
        }
        offset += chunk;
    }

    // The two calls whose answers were thrown away. A spooler that takes every
    // byte and then refuses the page has printed nothing, and "submitted" was
    // reported anyway because the write had succeeded.
    const bool pageEnded = api.endPage ? api.endPage(handle) : false;
    const bool documentEnded = api.endDoc ? api.endDoc(handle) : false;
    const QString spoolerSaid = api.lastError ? api.lastError() : QString();
    closeHandle();

    if (writeFailed) {
        outcome = refused("spooler-write-failed",
                          QStringLiteral("Windows took part of the receipt and then stopped: %1. "
                                         "The paper may hold a partial receipt.")
                              .arg(spoolerSaid));
        return;
    }
    if (!pageEnded) {
        outcome = refused("spooler-end-page-failed",
                          QStringLiteral("Windows would not close the page of the receipt: %1. "
                                         "Nothing was confirmed as printed.")
                              .arg(spoolerSaid));
        return;
    }
    if (!documentEnded) {
        outcome = refused("spooler-end-doc-failed",
                          QStringLiteral("Windows would not close the print job: %1. Nothing was "
                                         "confirmed as printed.")
                              .arg(spoolerSaid));
        return;
    }

    outcome.ok = true;
    outcome.submitted = true;
    result->done = true;
}

} // namespace

QString rawDocumentName(const QString &attemptId)
{
    const QString trimmed = attemptId.trimmed();
    if (trimmed.isEmpty())
        return QStringLiteral("DAWAK receipt");
    // The attempt id is the sale's id, so two receipts for two sales are two
    // documents, and a retry of one attempt is the same document again.
    return QStringLiteral("DAWAK receipt %1").arg(trimmed);
}

PrintOutcome runSpoolJob(const QByteArray &bytes, const QString &queueName,
                         const QString &attemptId, const SpoolerApi &api, int timeoutMs)
{
    if (bytes.isEmpty())
        return refused("nothing-to-send",
                       QStringLiteral("There were no bytes to send to the printer."));
    if (queueName.trimmed().isEmpty())
        return refused("printer-not-found", QStringLiteral("No printer is named in Settings."));

    auto result = std::make_shared<JobResult>();
    std::thread worker([bytes, queueName, attemptId, api, result]() {
        runTheJob(bytes, queueName, attemptId, api, result.get());
        result->done = true;
    });

    // A wedged driver blocks inside its own call and cannot be interrupted, so
    // the worker is left to it and the till is not. The thread ends when the
    // driver finally answers; until then the process keeps a thread it is not
    // waiting on.
    const auto deadline = std::chrono::steady_clock::now()
                          + std::chrono::milliseconds(qMax(1000, timeoutMs));
    while (std::chrono::steady_clock::now() < deadline) {
        if (result->done)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    if (!result->done) {
        worker.detach();
        return refused("spooler-timeout",
                       QStringLiteral("The printer did not answer within %1 seconds. The receipt "
                                      "may still be printing: look at the paper before printing "
                                      "it again.")
                           .arg(qMax(1, timeoutMs / 1000)));
    }
    worker.join();
    return result->outcome;
}

} // namespace dawak::printing
