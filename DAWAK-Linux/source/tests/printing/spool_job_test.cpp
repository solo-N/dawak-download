// The print job, and the things that can go wrong between the till and the paper.
//
// Every case here is a cashier being told something untrue:
//
//   Windows took every byte and then refused the page. The program said
//   "submitted" because the write had succeeded, the cashier told the customer
//   the receipt was coming, and no paper came.
//
//   The driver wedged, StartDoc never returned, and the till sat there with a
//   queue at it and no way out.
//
//   The slip was blank - an empty sale, a drawing that never happened - and the
//   printer fed and cut a metre of nothing.
//
//   The packed rows were the wrong size for the picture, and the encoder read
//   past the end of the buffer.
//
// The spooler is a stand-in here: a real Windows spooler cannot be asked to fail
// on demand, and this test is about what the program does when it does.
#include "dawak/printing/escpos_encoder.h"
#include "dawak/printing/receipt_bitmap.h"
#include "dawak/printing/spool_job.h"

#include <QElapsedTimer>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QThread>

#include <cstdio>

namespace {

int g_failures = 0;

void check(bool condition, const QString &what, const QString &detail = QString())
{
    if (condition) {
        std::printf("ok   %s\n", qPrintable(what));
    } else {
        std::printf("FAIL %s%s%s\n", qPrintable(what), detail.isEmpty() ? "" : " - ",
                    qPrintable(detail));
        ++g_failures;
    }
}

// A stand-in spooler: it answers what it is told to answer, and remembers what
// it was asked to print.
struct FakeSpooler
{
    bool openOk = true;
    bool startPageOk = true;
    bool endPageOk = true;
    bool endDocOk = true;
    int writeLimit = -1;      // -1: take everything; otherwise take this much then stop
    int blockMs = 0;          // how long a write blocks, for the wedged-driver case
    QString lastError = QStringLiteral("the spooler said so");
    QStringList documents;
    QString received;
    int written = 0;

    dawak::printing::SpoolerApi api()
    {
        dawak::printing::SpoolerApi api;
        api.open = [this](const QString &, void **handle) {
            if (!openOk)
                return false;
            *handle = this;
            return true;
        };
        api.startDoc = [this](void *, const QString &documentName) {
            documents << documentName;
            return 1u;
        };
        api.startPage = [this](void *) { return startPageOk; };
        api.write = [this](void *, const char *data, int length) {
            if (blockMs > 0) {
                QElapsedTimer timer;
                timer.start();
                while (timer.elapsed() < blockMs)
                    QThread::msleep(10);
                blockMs = 0;
            }
            int take = length;
            if (writeLimit >= 0)
                take = qMin(length, writeLimit);
            if (take <= 0)
                return -1;
            if (writeLimit >= 0)
                writeLimit = 0; // the next write fails
            received += QString::fromLatin1(data, take);
            written += take;
            return take;
        };
        api.endPage = [this](void *) { return endPageOk; };
        api.endDoc = [this](void *) { return endDocOk; };
        api.close = [](void *) {};
        api.lastError = [this]() { return lastError; };
        return api;
    }
};

QByteArray payload()
{
    return QByteArray(4096, 'x');
}

} // namespace

int main(int argc, char **argv)
{
    Q_UNUSED(argc)
    Q_UNUSED(argv)
    using namespace dawak::printing;

    // --- the happy path, so the rest of the test means something -------------
    {
        FakeSpooler fake;
        const PrintOutcome outcome =
            runSpoolJob(payload(), QStringLiteral("POS-80"), QStringLiteral("S-12"), fake.api());
        check(outcome.ok && outcome.submitted, "a spooler that accepts everything is submitted");
        check(fake.written == 4096, "and every byte was handed over",
              QString::number(fake.written));
        check(fake.documents.value(0) == QLatin1String("DAWAK receipt S-12"),
              "the document carries the attempt, so a retry is the same document",
              fake.documents.value(0));
    }

    // --- Windows takes every byte and then refuses the page ------------------
    {
        FakeSpooler fake;
        fake.endPageOk = false;
        const PrintOutcome outcome =
            runSpoolJob(payload(), QStringLiteral("POS-80"), QStringLiteral("S-12"), fake.api());
        check(!outcome.submitted && !outcome.ok,
              "a page the spooler refused is not a submitted receipt");
        check(outcome.errorCode == QLatin1String("spooler-end-page-failed"),
              "and it is named as the page", outcome.errorCode);
        check(outcome.errorText.contains(QStringLiteral("the spooler said so")),
              "and it carries what the spooler actually said", outcome.errorText);
    }

    // --- and then refuses the document ---------------------------------------
    {
        FakeSpooler fake;
        fake.endDocOk = false;
        const PrintOutcome outcome =
            runSpoolJob(payload(), QStringLiteral("POS-80"), QStringLiteral("S-12"), fake.api());
        check(outcome.errorCode == QLatin1String("spooler-end-doc-failed"),
              "a document the spooler would not close is not a submitted receipt",
              outcome.errorCode);
        check(!outcome.submitted, "and it is not reported as submitted");
    }

    // --- the write stops half way --------------------------------------------
    {
        FakeSpooler fake;
        fake.writeLimit = 1000;
        const PrintOutcome outcome =
            runSpoolJob(payload(), QStringLiteral("POS-80"), QStringLiteral("S-12"), fake.api());
        check(outcome.errorCode == QLatin1String("spooler-write-failed"),
              "a write that stops half way is a failure", outcome.errorCode);
        check(outcome.errorText.contains(QStringLiteral("partial")),
              "and says the paper may hold a partial receipt", outcome.errorText);
    }

    // --- a wedged driver does not hold the till ------------------------------
    {
        FakeSpooler fake;
        fake.blockMs = 4000;
        QElapsedTimer clock;
        clock.start();
        const PrintOutcome outcome = runSpoolJob(payload(), QStringLiteral("POS-80"),
                                                 QStringLiteral("S-12"), fake.api(), 800);
        const qint64 elapsed = clock.elapsed();
        check(outcome.errorCode == QLatin1String("spooler-timeout"),
              "a driver that never answers is a timeout", outcome.errorCode);
        check(elapsed < 2500, "and the till is not held for the whole block",
              QStringLiteral("%1 ms").arg(elapsed));
        check(outcome.errorText.contains(QStringLiteral("may still be printing")),
              "and the cashier is told to look at the paper before printing again",
              outcome.errorText);
        check(!outcome.submitted, "and it is not reported as submitted");
        // The worker is still inside the fake; let it finish before it is
        // destroyed under it.
        QThread::msleep(3500);
    }

    // --- the queue is not there ----------------------------------------------
    {
        FakeSpooler fake;
        fake.openOk = false;
        const PrintOutcome outcome =
            runSpoolJob(payload(), QStringLiteral("POS-80"), QStringLiteral("S-12"), fake.api());
        check(outcome.errorCode == QLatin1String("printer-not-found"),
              "a printer that is not installed is said plainly", outcome.errorCode);
    }

    // --- a blank slip is not a receipt ---------------------------------------
    {
        QImage white(384, 600, QImage::Format_RGB32);
        white.fill(Qt::white);
        const MonoBitmap blank = toMonoBitmap(white, 160);
        check(blank.isValid(), "a blank drawing still makes a well-formed bitmap");
        check(blank.inkDots() == 0, "with no ink on it", QString::number(blank.inkDots()));
        PrinterProfile profile;
        profile.printableDots = 384;
        QString errorCode;
        const QByteArray bytes = encodeRasterReceipt(blank, profile, &errorCode);
        check(bytes.isEmpty() && errorCode == QLatin1String("receipt-blank"),
              "and the encoder refuses to print a metre of nothing", errorCode);
    }

    // --- a bitmap whose rows do not match its size ---------------------------
    {
        MonoBitmap broken;
        broken.widthDots = 384;
        broken.heightDots = 10;
        broken.packed = QByteArray(48 * 9, '\0'); // one row short
        check(!broken.isValid(), "a bitmap one row short is not valid");
        PrinterProfile profile;
        profile.printableDots = 384;
        QString errorCode;
        const QByteArray bytes = encodeRasterReceipt(broken, profile, &errorCode);
        check(bytes.isEmpty() && errorCode == QLatin1String("receipt-bitmap-invalid"),
              "and it is refused before a single row is read", errorCode);
    }

    // --- padding that carries dots -------------------------------------------
    {
        MonoBitmap padded;
        padded.widthDots = 380; // four spare bits in the last byte of every row
        padded.heightDots = 2;
        padded.packed = QByteArray(48 * 2, '\0');
        padded.packed[47] = char(0x0F); // set in the padding, not on a dot column
        check(!padded.isValid(), "dots in the padding past the last column are not valid");
    }

    // --- a receipt with ink on it still prints ------------------------------
    {
        QImage ink(384, 200, QImage::Format_RGB32);
        ink.fill(Qt::white);
        for (int y = 10; y < 40; ++y)
            for (int x = 10; x < 200; ++x)
                ink.setPixel(x, y, qRgb(0, 0, 0));
        const MonoBitmap drawn = toMonoBitmap(ink, 160);
        check(drawn.isValid() && drawn.inkDots() > 0, "a drawn receipt has ink",
              QString::number(drawn.inkDots()));
        PrinterProfile profile;
        profile.printableDots = 384;
        QString errorCode;
        const QByteArray bytes = encodeRasterReceipt(drawn, profile, &errorCode);
        check(!bytes.isEmpty() && errorCode.isEmpty(), "and it encodes", errorCode);
    }

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
