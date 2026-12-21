// The close of a working day, tested as a stored fact rather than as a screen.
//
//   1. the first close of a shop's life starts from the cash it said was in the
//      drawer before the program and adds what the days moved: the figure it
//      works out is the one the Finance page already shows;
//   2. a close stores what was expected, what was counted and the difference,
//      and the shop's own words about it;
//   3. the next day starts from what was counted at the close before it, not
//      from the figure in Settings - the drawer carries forward;
//   4. a day is closed once: a second close of the same day is refused and the
//      stored one is left exactly as it was;
//   5. a count that is negative, a day that is not a date and a day that has not
//      happened yet are all refused, and nothing is written;
//   6. the closes are listed newest first, so the page can show the last ones.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QDate>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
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

QString readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

QJsonObject exchange(const QString &dataDir, const QString &token, const QString &command,
                     const QJsonObject &extra, QString *error)
{
    QLocalSocket socket;
    socket.connectToServer(dawak::shared::socketNameFor(dataDir));
    if (!socket.waitForConnected(3000)) {
        *error = QStringLiteral("connect failed: %1").arg(socket.errorString());
        return {};
    }
    socket.write(dawak::shared::makeRequest(token, command, extra));
    socket.flush();
    if (!socket.waitForReadyRead(5000)) {
        *error = QStringLiteral("no answer: %1").arg(socket.errorString());
        return {};
    }
    QJsonObject reply;
    if (!dawak::shared::parseReply(socket.readAll(), &reply, error))
        return {};
    socket.disconnectFromServer();
    return reply;
}

bool startService(QProcess *service, const QString &servicePath, const QString &dataDir,
                  QString *error)
{
    QFile::remove(QDir(dataDir).filePath(QStringLiteral("dawak_data.log")));
    service->setProcessChannelMode(QProcess::MergedChannels);
    service->setProgram(servicePath);
    service->setArguments(
        {QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
    service->start();
    if (!service->waitForStarted(10000)) {
        *error = QStringLiteral("the service did not start: %1").arg(service->errorString());
        return false;
    }
    const QString logPath = QDir(dataDir).filePath(QStringLiteral("dawak_data.log"));
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 15000) {
        if (readAll(logPath).contains(QStringLiteral("listening on local socket")))
            return true;
        if (service->state() != QProcess::Running) {
            *error = QStringLiteral("the service stopped: %1")
                         .arg(readAll(logPath).right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
}

QString today(int offsetDays = 0)
{
    return QDate::currentDate().addDays(offsetDays).toString(Qt::ISODate);
}

bool saveOpeningCash(const QString &dataDir, const QString &token, int piasters, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("opening_cash_piasters"), QString::number(piasters));
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("settings_save"), fields, error);
    return reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
}

QString addMedicine(const QString &dataDir, const QString &token, int price, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name_ar"), QStringLiteral("بانادول"));
    fields.insert(QStringLiteral("name_en"), QStringLiteral("Panadol"));
    fields.insert(QStringLiteral("price_piasters"), price);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("medicine_save"), fields, error);
    return reply.value(QStringLiteral("medicine_id")).toString();
}

QString sell(const QString &dataDir, const QString &token, const QString &medicineId, int quantity,
          int unitPrice, QString *error)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    QJsonArray lines;
    lines.append(line);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    // Paid in full in cash, so the drawer holds exactly what the day took.
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("amount_piasters"), unitPrice * quantity);
    payment.insert(QStringLiteral("tendered_piasters"), unitPrice * quantity);
    QJsonArray payments;
    payments.append(payment);
    extra.insert(QStringLiteral("payments"), payments);
    const QJsonObject posted =
        exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
    return posted.value(QStringLiteral("sale")).toObject().value(QStringLiteral("sale_id")).toString();
}

bool spend(const QString &dataDir, const QString &token, const QString &day, int piasters,
           QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("spent_day"), day);
    fields.insert(QStringLiteral("category"), QStringLiteral("electricity"));
    fields.insert(QStringLiteral("amount_piasters"), piasters);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("expense_save"), fields, error);
    return reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
}

QJsonObject preview(const QString &dataDir, const QString &token, const QString &day,
                    QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("day"), day);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("day_close_preview"), extra, error);
    return reply.value(QStringLiteral("preview")).toObject();
}

QJsonObject closeDay(const QString &dataDir, const QString &token, const QString &day, int counted,
                     const QString &note, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("day"), day);
    extra.insert(QStringLiteral("counted_cash_piasters"), QString::number(counted));
    extra.insert(QStringLiteral("note"), note);
    return exchange(dataDir, token, QStringLiteral("day_close_save"), extra, error);
}


} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    QString servicePath;
    QString workDir;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--service") && i + 1 < argc)
            servicePath = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QStringLiteral("--work") && i + 1 < argc)
            workDir = QString::fromLocal8Bit(argv[++i]);
    }
    if (servicePath.isEmpty() || workDir.isEmpty()) {
        std::fprintf(stderr, "usage: dayclose_test --service PATH --work DIR\n");
        return 2;
    }

    QDir(workDir).removeRecursively();
    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    QDir().mkpath(dataDir);

    QProcess service;
    QString error;
    check(startService(&service, servicePath, dataDir, &error), "the service starts", error);
    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError), "the token is readable",
          tokenError);

    // The shop's own starting figure, and a day's trading: 100.00 in the drawer
    // before the program, one sale of two at 45.00, one electricity bill of
    // 20.00.
    check(saveOpeningCash(dataDir, token, 10000, &error), "the shop sets its starting cash", error);
    const QString medicine = addMedicine(dataDir, token, 4500, &error);
    check(!medicine.isEmpty(), "a medicine is in the catalogue", error);
    const QString soldSale = sell(dataDir, token, medicine, 2, 4500, &error);
    check(!soldSale.isEmpty(), "two units are sold for 90.00", error);
    check(spend(dataDir, token, today(), 2000, &error), "a 20.00 bill is paid from the drawer",
          error);

    // --- 1 and 2. the first close ------------------------------------------
    const QJsonObject firstPreview = preview(dataDir, token, today(), &error);
    check(firstPreview.value(QStringLiteral("starts_from")).toString()
              == QLatin1String("opening-cash"),
          "the first close starts from the cash the shop said was there",
          firstPreview.value(QStringLiteral("starts_from")).toString());
    check(firstPreview.value(QStringLiteral("day_in_piasters")).toInt() == 9000,
          "the day took 90.00",
          QString::number(firstPreview.value(QStringLiteral("day_in_piasters")).toInt()));
    check(firstPreview.value(QStringLiteral("day_out_piasters")).toInt() == 2000,
          "and paid out 20.00",
          QString::number(firstPreview.value(QStringLiteral("day_out_piasters")).toInt()));
    check(firstPreview.value(QStringLiteral("expected_cash_piasters")).toInt() == 17000,
          "so 170.00 is expected in the drawer",
          QString::number(firstPreview.value(QStringLiteral("expected_cash_piasters")).toInt()));

    // A close of the day before, so the drawer has a figure of the shop's own
    // counting to carry forward.
    const QJsonObject yesterday =
        closeDay(dataDir, token, today(-1), 9500, QStringLiteral("نهاية يوم هادئ"), &error);
    check(yesterday.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the day before is closed at 95.00 counted", yesterday.value(QStringLiteral("reason")).toString());
    check(yesterday.value(QStringLiteral("closure")).toObject()
                  .value(QStringLiteral("difference_piasters"))
                  .toInt()
              == -500,
          "and it was 5.00 short of the 100.00 it started from",
          QString::number(yesterday.value(QStringLiteral("closure")).toObject()
                              .value(QStringLiteral("difference_piasters"))
                              .toInt()));

    // --- 3. the next day carries the drawer forward -------------------------
    const QJsonObject carried = preview(dataDir, token, today(), &error);
    check(carried.value(QStringLiteral("starts_from")).toString()
              == QLatin1String("previous-close"),
          "the next day starts from what was counted at the close before it",
          carried.value(QStringLiteral("starts_from")).toString());
    check(carried.value(QStringLiteral("start_cash_piasters")).toInt() == 9500,
          "which was 95.00",
          QString::number(carried.value(QStringLiteral("start_cash_piasters")).toInt()));
    check(carried.value(QStringLiteral("expected_cash_piasters")).toInt() == 16500,
          "so 165.00 is expected in the drawer tonight",
          QString::number(carried.value(QStringLiteral("expected_cash_piasters")).toInt()));

    const QJsonObject closed =
        closeDay(dataDir, token, today(), 16500, QStringLiteral(""), &error);
    const QJsonObject stored = closed.value(QStringLiteral("closure")).toObject();
    check(closed.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the day closes", closed.value(QStringLiteral("reason")).toString());
    check(stored.value(QStringLiteral("expected_cash_piasters")).toInt() == 16500,
          "with the figure the program worked out",
          QString::number(stored.value(QStringLiteral("expected_cash_piasters")).toInt()));
    check(stored.value(QStringLiteral("counted_cash_piasters")).toInt() == 16500,
          "the figure the shop counted");
    check(stored.value(QStringLiteral("difference_piasters")).toInt() == 0,
          "and no difference between them");

    // --- 4. a day is closed once -------------------------------------------
    const QJsonObject again = closeDay(dataDir, token, today(), 100, QStringLiteral(""), &error);
    check(again.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "closing the same day again is refused", again.value(QStringLiteral("reason")).toString());
    const QJsonObject after = preview(dataDir, token, today(), &error);
    check(after.value(QStringLiteral("expected_cash_piasters")).toInt() == 16500,
          "and the close stored earlier is left exactly as it was");

    // --- 4b. a closed day's sale cannot be voided under it -----------------
    QJsonObject voidExtra;
    voidExtra.insert(QStringLiteral("sale_id"), soldSale);
    voidExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    voidExtra.insert(QStringLiteral("reason"), QStringLiteral("probe"));
    const QJsonObject voided =
        exchange(dataDir, token, QStringLiteral("void_sale"), voidExtra, &error);
    check(voided.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && voided.value(QStringLiteral("reason")).toString()
                     .startsWith(QLatin1String("day-closed")),
          "a sale the closed day counted cannot be voided under it",
          voided.value(QStringLiteral("reason")).toString());
    const QJsonObject stillClosed = preview(dataDir, token, today(), &error);
    check(stillClosed.value(QStringLiteral("expected_cash_piasters")).toInt() == 16500,
          "and the closed day still expects what it counted",
          QString::number(stillClosed.value(QStringLiteral("expected_cash_piasters")).toInt()));

    // --- 5. what is refused ------------------------------------------------
    QJsonObject negative;
    negative.insert(QStringLiteral("day"), today(-2));
    negative.insert(QStringLiteral("counted_cash_piasters"), QStringLiteral("-100"));
    check(exchange(dataDir, token, QStringLiteral("day_close_save"), negative, &error)
                  .value(QStringLiteral("status"))
                  .toString()
              == QLatin1String("refused"),
          "a count below zero is refused");
    QJsonObject notADay;
    notADay.insert(QStringLiteral("day"), QStringLiteral("18-12-2026"));
    notADay.insert(QStringLiteral("counted_cash_piasters"), QStringLiteral("1000"));
    check(exchange(dataDir, token, QStringLiteral("day_close_save"), notADay, &error)
                  .value(QStringLiteral("status"))
                  .toString()
              == QLatin1String("refused"),
          "a day that is not a date is refused");
    const QJsonObject future = closeDay(dataDir, token, today(1), 1000, QStringLiteral(""), &error);
    check(future.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a day that has not happened yet is refused",
          future.value(QStringLiteral("reason")).toString());

    // --- 6. the list -------------------------------------------------------
    const QJsonObject listed =
        exchange(dataDir, token, QStringLiteral("day_close_list"), QJsonObject(), &error);
    const QJsonArray closures = listed.value(QStringLiteral("closures")).toArray();
    check(closures.size() == 2, "two closes are listed", QString::number(closures.size()));
    check(closures.first().toObject().value(QStringLiteral("day")).toString() == today(),
          "the newest first",
          closures.first().toObject().value(QStringLiteral("day")).toString());
    check(closures.last().toObject().value(QStringLiteral("note")).toString()
              == QStringLiteral("نهاية يوم هادئ"),
          "and the shop's own words are kept with the close",
          closures.last().toObject().value(QStringLiteral("note")).toString());

    service.terminate();
    service.waitForFinished(5000);

    if (g_failures == 0)
        std::printf("\nall checks passed\n");
    else
        std::printf("\n%d check(s) failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
