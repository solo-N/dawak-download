// Counting the shelf, tested as a stored fact rather than as a screen.
//
//   1. a count of a medicine is compared against what the lots hold at the
//      moment of the save, and the difference is stored with both figures;
//   2. the count moves the shelf: a shortage comes off the nearest-expiry box
//      first, the order the till sells in, and a surplus goes on as a lot with
//      no expiry date rather than an invented one;
//   3. a count that matches the shelf writes a line with no difference and does
//      not touch the lots;
//   4. a take with no line, a count that is not a number, a negative count, an
//      unknown medicine and the same medicine twice in one take are all
//      refused, and nothing is written;
//   5. the takes are listed newest first with their lines, so the page can show
//      what was counted and what it found;
//   6. the preview says what the shelf holds now and what the last count of that
//      medicine found, so a count is never typed against a figure nobody saw.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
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
    service->setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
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
            *error = QStringLiteral("the service stopped: %1").arg(readAll(logPath).right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
}

QString addMedicine(const QString &dataDir, const QString &token, const QString &nameAr,
                    const QString &nameEn, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name_ar"), nameAr);
    fields.insert(QStringLiteral("name_en"), nameEn);
    fields.insert(QStringLiteral("price_piasters"), 4500);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("medicine_save"), fields, error);
    return reply.value(QStringLiteral("medicine_id")).toString();
}

bool receive(const QString &dataDir, const QString &token, const QString &medicineId, int quantity,
             const QString &expiry, const QString &batch, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    extra.insert(QStringLiteral("quantity"), quantity);
    extra.insert(QStringLiteral("expiry_date"), expiry);
    extra.insert(QStringLiteral("batch"), batch);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("receive_stock"), extra, error);
    return reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
}

QJsonObject shelf(const QString &dataDir, const QString &token, const QString &medicineId,
                  QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    const QJsonObject reply = exchange(dataDir, token, QStringLiteral("stock_for"), extra, error);
    return reply.value(QStringLiteral("shelf")).toObject();
}

QJsonObject saveTake(const QString &dataDir, const QString &token, const QJsonArray &lines,
                     const QString &note, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    extra.insert(QStringLiteral("note"), note);
    return exchange(dataDir, token, QStringLiteral("stock_take_save"), extra, error);
}

QJsonObject line(const QString &medicineId, const QJsonValue &counted)
{
    QJsonObject entry;
    entry.insert(QStringLiteral("medicine_id"), medicineId);
    entry.insert(QStringLiteral("counted_quantity"), counted);
    return entry;
}

QJsonObject preview(const QString &dataDir, const QString &token, const QString &medicineId,
                    QString *error)
{
    QJsonObject extra;
    if (!medicineId.isEmpty())
        extra.insert(QStringLiteral("medicine_id"), medicineId);
    return exchange(dataDir, token, QStringLiteral("stock_take_preview"), extra, error);
}

QString today(int offsetDays = 0)
{
    return QDate::currentDate().addDays(offsetDays).toString(Qt::ISODate);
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
        std::fprintf(stderr, "usage: stock_take_test --service PATH --work DIR\n");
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

    // Two medicines on the shelf. The first has two boxes: 10 that expire next
    // week and 6 that expire next year, so a shortage has an order to take them
    // in. The second has none at all, which is a medicine the shop sells freely
    // and has never counted.
    const QString first = addMedicine(dataDir, token, QStringLiteral("دواء أول"),
                                      QStringLiteral("First medicine"), &error);
    check(!first.isEmpty(), "a medicine is in the catalogue", error);
    const QString second = addMedicine(dataDir, token, QStringLiteral("دواء ثانٍ"),
                                       QStringLiteral("Second medicine"), &error);
    check(!second.isEmpty(), "a second medicine is in the catalogue", error);
    check(receive(dataDir, token, first, 10, today(7), QStringLiteral("B-7"), &error),
          "ten units arrive, expiring next week", error);
    check(receive(dataDir, token, first, 6, today(300), QStringLiteral("B-300"), &error),
          "six more arrive, expiring next year", error);

    const QJsonObject firstShelf = shelf(dataDir, token, first, &error);
    check(firstShelf.value(QStringLiteral("on_hand")).toInt() == 16,
          "the shelf holds sixteen",
          QString::number(firstShelf.value(QStringLiteral("on_hand")).toInt()));

    // --- 6. the preview before anything is typed ---------------------------
    const QJsonObject before = preview(dataDir, token, first, &error);
    const QJsonObject beforeLine = before.value(QStringLiteral("line")).toObject();
    check(beforeLine.value(QStringLiteral("system_quantity")).toInt() == 16,
          "the preview says the shelf holds sixteen",
          QString::number(beforeLine.value(QStringLiteral("system_quantity")).toInt()));
    check(beforeLine.value(QStringLiteral("last_count")).isNull()
              || beforeLine.value(QStringLiteral("last_count")).isUndefined(),
          "a medicine never counted has no last count",
          QString::number(beforeLine.value(QStringLiteral("last_count")).toInt()));
    check(before.value(QStringLiteral("takes")).toInt() == 0, "and no take has been recorded");

    // --- 1 and 2. a shortage ----------------------------------------------
    QJsonArray shortage;
    shortage.append(line(first, 12));
    const QJsonObject shortageReply =
        saveTake(dataDir, token, shortage, QStringLiteral("الرف أقل من المسجل"), &error);
    check(shortageReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a count of twelve against sixteen is recorded",
          shortageReply.value(QStringLiteral("reason")).toString());
    const QJsonObject shortageTake = shortageReply.value(QStringLiteral("take")).toObject();
    const QJsonArray shortageLines = shortageTake.value(QStringLiteral("lines")).toArray();
    check(shortageLines.size() == 1, "the take carries its one line",
          QString::number(shortageLines.size()));
    const QJsonObject shortageLine = shortageLines.at(0).toObject();
    check(shortageLine.value(QStringLiteral("system_quantity")).toInt() == 16,
          "the line stores what the shelf held when it was counted",
          QString::number(shortageLine.value(QStringLiteral("system_quantity")).toInt()));
    check(shortageLine.value(QStringLiteral("counted_quantity")).toInt() == 12,
          "and what was counted");
    check(shortageLine.value(QStringLiteral("difference_units")).toInt() == -4,
          "and the difference, four short",
          QString::number(shortageLine.value(QStringLiteral("difference_units")).toInt()));
    check(shortageTake.value(QStringLiteral("note")).toString()
              == QStringLiteral("الرف أقل من المسجل"),
          "the shop's own words are stored",
          shortageTake.value(QStringLiteral("note")).toString());
    check(shortageTake.value(QStringLiteral("difference_units")).toInt() == -4,
          "the take totals its lines");

    const QJsonObject afterShortage = shelf(dataDir, token, first, &error);
    check(afterShortage.value(QStringLiteral("on_hand")).toInt() == 12,
          "the shelf now holds twelve",
          QString::number(afterShortage.value(QStringLiteral("on_hand")).toInt()));
    const QJsonArray afterLots = afterShortage.value(QStringLiteral("lots")).toArray();
    check(afterLots.size() == 2, "both boxes are still on the shelf",
          QString::number(afterLots.size()));
    check(afterLots.at(0).toObject().value(QStringLiteral("quantity")).toInt() == 6,
          "the box expiring next week went from ten to six",
          QString::number(afterLots.at(0).toObject().value(QStringLiteral("quantity")).toInt()));
    check(afterLots.at(1).toObject().value(QStringLiteral("quantity")).toInt() == 6,
          "and the box expiring next year is untouched",
          QString::number(afterLots.at(1).toObject().value(QStringLiteral("quantity")).toInt()));

    // --- 2. a surplus ------------------------------------------------------
    QJsonArray surplus;
    surplus.append(line(second, 5));
    const QJsonObject surplusReply =
        saveTake(dataDir, token, surplus, QStringLiteral("وُجدت خمسة"), &error);
    check(surplusReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "five units found of a medicine the system had none of",
          surplusReply.value(QStringLiteral("reason")).toString());
    const QJsonObject secondShelf = shelf(dataDir, token, second, &error);
    check(secondShelf.value(QStringLiteral("on_hand")).toInt() == 5,
          "the shelf now holds five",
          QString::number(secondShelf.value(QStringLiteral("on_hand")).toInt()));
    const QJsonArray surplusLots = secondShelf.value(QStringLiteral("lots")).toArray();
    check(surplusLots.size() == 1
              && surplusLots.at(0).toObject().value(QStringLiteral("expiry_date")).toString().isEmpty(),
          "the surplus box carries no expiry date rather than an invented one");

    // --- 3. a count that matches ------------------------------------------
    QJsonArray matching;
    matching.append(line(first, 12));
    const QJsonObject matchReply = saveTake(dataDir, token, matching, QString(), &error);
    check(matchReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a count that matches the shelf is still recorded",
          matchReply.value(QStringLiteral("reason")).toString());
    check(matchReply.value(QStringLiteral("take"))
              .toObject()
              .value(QStringLiteral("difference_units"))
              .toInt()
              == 0,
          "with no difference");
    check(shelf(dataDir, token, first, &error).value(QStringLiteral("on_hand")).toInt() == 12,
          "and the shelf is left where it was");

    // --- 4. what is refused -----------------------------------------------
    const QJsonObject noLines = saveTake(dataDir, token, QJsonArray(), QString(), &error);
    check(noLines.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && noLines.value(QStringLiteral("reason")).toString()
                     == QLatin1String("no-lines"),
          "a take with nothing counted is refused",
          noLines.value(QStringLiteral("reason")).toString());
    QJsonArray notANumber;
    notANumber.append(line(first, QStringLiteral("كثير")));
    const QJsonObject badCount = saveTake(dataDir, token, notANumber, QString(), &error);
    check(badCount.value(QStringLiteral("reason")).toString().startsWith(QLatin1String("bad-counted")),
          "a count that is not a number is refused",
          badCount.value(QStringLiteral("reason")).toString());
    QJsonArray negative;
    negative.append(line(first, -1));
    const QJsonObject negativeReply = saveTake(dataDir, token, negative, QString(), &error);
    check(negativeReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("bad-counted")),
          "a negative count is refused", negativeReply.value(QStringLiteral("reason")).toString());
    QJsonArray unknown;
    unknown.append(line(QStringLiteral("no-such-medicine"), 3));
    const QJsonObject unknownReply = saveTake(dataDir, token, unknown, QString(), &error);
    check(unknownReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("unknown-medicine")),
          "an unknown medicine is refused",
          unknownReply.value(QStringLiteral("reason")).toString());
    QJsonArray twice;
    twice.append(line(first, 5));
    twice.append(line(first, 7));
    const QJsonObject twiceReply = saveTake(dataDir, token, twice, QString(), &error);
    check(twiceReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("duplicate-medicine")),
          "the same medicine twice in one take is refused",
          twiceReply.value(QStringLiteral("reason")).toString());
    check(shelf(dataDir, token, first, &error).value(QStringLiteral("on_hand")).toInt() == 12,
          "and every refusal left the shelf exactly where it was");

    // --- 5 and 6. what is listed and previewed -----------------------------
    QJsonObject listExtra;
    listExtra.insert(QStringLiteral("limit"), 10);
    const QJsonObject listReply =
        exchange(dataDir, token, QStringLiteral("stock_take_list"), listExtra, &error);
    const QJsonArray takes = listReply.value(QStringLiteral("takes")).toArray();
    check(takes.size() == 3, "three takes are listed, newest first",
          QString::number(takes.size()));
    check(takes.at(0).toObject().value(QStringLiteral("take_id")).toString()
              == matchReply.value(QStringLiteral("take"))
                     .toObject()
                     .value(QStringLiteral("take_id"))
                     .toString(),
          "the newest is the one just recorded");
    check(takes.at(2).toObject().value(QStringLiteral("note")).toString()
              == QStringLiteral("الرف أقل من المسجل"),
          "the oldest still carries the words typed into it");

    const QJsonObject counted = preview(dataDir, token, first, &error);
    const QJsonObject lastCount =
        counted.value(QStringLiteral("line")).toObject().value(QStringLiteral("last_count")).toObject();
    check(lastCount.value(QStringLiteral("counted_quantity")).toInt() == 12,
          "the preview of that medicine shows its last count",
          QString::number(lastCount.value(QStringLiteral("counted_quantity")).toInt()));
    check(counted.value(QStringLiteral("last_take")).toObject().value(QStringLiteral("lines")).toArray().size()
              == 1,
          "and the newest take with its line",
          QString::number(counted.value(QStringLiteral("last_take"))
                              .toObject()
                              .value(QStringLiteral("lines"))
                              .toArray()
                              .size()));

    service.terminate();
    service.waitForFinished(5000);

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
