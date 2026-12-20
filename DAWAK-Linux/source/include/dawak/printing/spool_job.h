// The sequence of a raw print job, apart from Windows.
//
// Handing bytes to a print queue is five calls that each answer a question, and
// the answers matter: a spooler that takes the bytes and then refuses the page
// or the document has not printed anything, and a cashier told "sent to the
// printer" will hand a customer an empty hand. The Windows calls are behind
// this interface so the sequence - and every way it can go wrong - can be
// tested on a machine with no Windows and no printer.
//
// A wedged driver is the other half. StartDoc and WritePrinter block with no
// timeout of their own, and a till that blocks on a dead printer is a till with
// a queue at it. The job runs on a worker and the caller waits a bounded time:
// when the time is up the caller is told the spooler did not answer, which is
// the truth, and the receipt may still be on its way to the paper, which is why
// a print attempt carries an identity a second attempt can be recognised by.
#pragma once

#include "dawak/printing/receipt_print_types.h"

#include <QByteArray>
#include <QString>

#include <functional>

namespace dawak::printing {

// How long a spooler gets to answer. A thermal receipt is a few hundred
// kilobytes to a local queue; a spooler that has not answered in twenty seconds
// is not going to.
constexpr int kSpoolTimeoutMs = 20000;

// The five calls, as functions a test can replace.
struct SpoolerApi
{
    // Opens the named queue. Returns false when the queue is not there.
    std::function<bool(const QString &queueName, void **handle)> open;
    std::function<bool(void *handle)> startPage;
    // Returns the job id, or 0 when the spooler refused the document.
    std::function<quint32(void *handle, const QString &documentName)> startDoc;
    // Writes what it can. Returns the number of bytes taken, or -1 on failure.
    std::function<int(void *handle, const char *data, int length)> write;
    std::function<bool(void *handle)> endPage;
    std::function<bool(void *handle)> endDoc;
    std::function<void(void *handle)> close;
    // What the spooler said, for the log and for the sentence the cashier reads.
    std::function<QString()> lastError;
};

// Hands the bytes to the queue through the api. Never blocks longer than
// timeoutMs. The document name carries the attempt id, so the same attempt
// retried is the same document in the queue rather than a second one.
PrintOutcome runSpoolJob(const QByteArray &bytes, const QString &queueName,
                         const QString &attemptId, const SpoolerApi &api,
                         int timeoutMs = kSpoolTimeoutMs);

// The document name a raw job goes in under. One place, so a retry of the same
// attempt is recognisable in the queue and in the spooler's own log.
QString rawDocumentName(const QString &attemptId);

} // namespace dawak::printing
