// Goods going back to the supplier, tested as a stored fact rather than a screen.
//
//   1. a return is written against the purchase the goods came in on, and takes
//      the units out of the boxes that purchase brought in, nearest expiry
//      first, with a stock movement that says why;
//   2. its value is the cost the boxes arrived at, and a line whose cost nobody
//      recorded leaves the value unrecorded rather than zero;
//   3. a shop cannot send back more than it received: the second return of the
//      same medicine is measured against what is left, and going past it is
//      refused;
//   4. a draft purchase, an unknown purchase, a medicine that was not on the
//      purchase, a quantity of zero and the same medicine twice in one return
//      are all refused, and nothing is written;
//   5. the returns are listed newest first, by purchase when one is named.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDate>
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

QJsonObject purchaseReply(const QString &dataDir, const QString &token, const QString &command,
                          const QJsonObject &extra, QString *error)
{
    return exchange(dataDir, token, command, extra, error)
        .value(QStringLiteral("purchase"))
        .toObject();
}

QJsonObject returnReply(const QString &dataDir, const QString &token, const QJsonObject &extra,
                        QString *error)
{
    return exchange(dataDir, token, QStringLiteral("purchase_return_save"), extra, error);
}

QJsonObject shelfOf(const QString &dataDir, const QString &token, const QString &medicineId,
                    QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    const QJsonObject reply = exchange(dataDir, token, QStringLiteral("stock_for"), extra, error);
    return reply.value(QStringLiteral("shelf")).toObject();
}

QJsonObject line(const QString &medicineId, int quantity, const QJsonValue &cost,
                 const QString &batch, const QString &expiry)
{
    QJsonObject entry;
    entry.insert(QStringLiteral("medicine_id"), medicineId);
    entry.insert(QStringLiteral("quantity"), quantity);
    if (!cost.isNull())
        entry.insert(QStringLiteral("unit_cost_piasters"), cost);
    entry.insert(QStringLiteral("batch"), batch);
    entry.insert(QStringLiteral("expiry"), expiry);
    return entry;
}

QJsonObject returned(const QString &medicineId, const QJsonValue &quantity)
{
    QJsonObject entry;
    entry.insert(QStringLiteral("medicine_id"), medicineId);
    entry.insert(QStringLiteral("quantity"), quantity);
    return entry;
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
        std::fprintf(stderr, "usage: purchase_return_test --service PATH --work DIR\n");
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

    QJsonObject supplierFields;
    supplierFields.insert(QStringLiteral("name"), QStringLiteral("شركة النيل للأدوية"));
    supplierFields.insert(QStringLiteral("phone"), QStringLiteral("0403334455"));
    supplierFields.insert(QStringLiteral("terms"), QStringLiteral("credit"));
    supplierFields.insert(QStringLiteral("credit_days"), 30);
    const QJsonObject supplierReply =
        exchange(dataDir, token, QStringLiteral("supplier_save"), supplierFields, &error);
    const QString supplierId = supplierReply.value(QStringLiteral("supplier"))
                                   .toObject()
                                   .value(QStringLiteral("supplier_id"))
                                   .toString();
    check(!supplierId.isEmpty(), "a supplier is saved to buy from", error);

    auto addMedicine = [&dataDir, &token](const QString &nameAr, const QString &nameEn) {
        QJsonObject fields;
        fields.insert(QStringLiteral("name_ar"), nameAr);
        fields.insert(QStringLiteral("name_en"), nameEn);
        fields.insert(QStringLiteral("price_piasters"), 4500);
        QString failure;
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("medicine_save"), fields, &failure);
        return reply.value(QStringLiteral("medicine_id")).toString();
    };
    const QString first = addMedicine(QStringLiteral("بانادول"), QStringLiteral("PANADOL"));
    const QString second = addMedicine(QStringLiteral("إيباموكس"), QStringLiteral("IBIAMOX"));
    check(!first.isEmpty() && !second.isEmpty(), "two medicines are in the catalogue");

    // One received order: ten of the first medicine at 30.00 in two boxes, five
    // of the second at 55.00 in one.
    QJsonArray lines;
    lines.append(line(first, 6, 3000, QStringLiteral("PN-1"), today(20)));
    lines.append(line(first, 4, 3000, QStringLiteral("PN-2"), today(300)));
    lines.append(line(second, 5, 5500, QStringLiteral("AM-1"), today(200)));
    QJsonObject fields;
    fields.insert(QStringLiteral("supplier_id"), supplierId);
    fields.insert(QStringLiteral("lines"), lines);
    const QJsonObject draft =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"), fields, &error);
    const QString purchaseId = draft.value(QStringLiteral("purchase_id")).toString();
    check(!purchaseId.isEmpty(), "a purchase order is saved", error);

    // --- 4. nothing goes back on a draft -----------------------------------
    QJsonArray draftReturn;
    draftReturn.append(returned(first, 1));
    QJsonObject onDraft;
    onDraft.insert(QStringLiteral("purchase_id"), purchaseId);
    onDraft.insert(QStringLiteral("lines"), draftReturn);
    const QJsonObject draftReply = returnReply(dataDir, token, onDraft, &error);
    check(draftReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("purchase-not-received")),
          "a draft purchase has nothing to return",
          draftReply.value(QStringLiteral("reason")).toString());

    QJsonObject receiveExtra;
    receiveExtra.insert(QStringLiteral("purchase_id"), purchaseId);
    purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), receiveExtra, &error);
    check(shelfOf(dataDir, token, first, &error).value(QStringLiteral("on_hand")).toInt() == 10,
          "ten units of the first medicine are on the shelf");

    // --- 1 and 2. a return --------------------------------------------------
    QJsonArray firstReturn;
    firstReturn.append(returned(first, 7));
    QJsonObject firstRequest;
    firstRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    firstRequest.insert(QStringLiteral("lines"), firstReturn);
    firstRequest.insert(QStringLiteral("note"), QStringLiteral("بضاعة تالفة من المورد"));
    const QJsonObject firstReply = returnReply(dataDir, token, firstRequest, &error);
    check(firstReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "seven units go back to the supplier",
          firstReply.value(QStringLiteral("reason")).toString());
    const QJsonObject firstDoc = firstReply.value(QStringLiteral("purchase_return")).toObject();
    check(firstDoc.value(QStringLiteral("supplier_id")).toString() == supplierId,
          "the return names the supplier the order came from");
    check(firstDoc.value(QStringLiteral("total_piasters")).toInt() == 7 * 3000,
          "and is worth what the boxes cost",
          QString::number(firstDoc.value(QStringLiteral("total_piasters")).toInt()));
    check(firstDoc.value(QStringLiteral("cost_recorded")).toBool(),
          "with the cost recorded, not guessed");
    check(firstDoc.value(QStringLiteral("note")).toString() == QStringLiteral("بضاعة تالفة من المورد"),
          "and the shop's own words about it");
    const QJsonArray firstLines = firstDoc.value(QStringLiteral("lines")).toArray();
    check(firstLines.size() == 2, "seven units out of two boxes are two lines",
          QString::number(firstLines.size()));

    const QJsonObject afterFirst = shelfOf(dataDir, token, first, &error);
    check(afterFirst.value(QStringLiteral("on_hand")).toInt() == 3,
          "three units are left on the shelf",
          QString::number(afterFirst.value(QStringLiteral("on_hand")).toInt()));
    const QJsonArray lots = afterFirst.value(QStringLiteral("lots")).toArray();
    check(lots.size() == 2, "both boxes are still on the shelf",
          QString::number(lots.size()));
    // Nearest expiry first: the box that goes off in twenty days empties before
    // the one that goes off next year is touched.
    check(lots.at(0).toObject().value(QStringLiteral("quantity")).toInt() == 0,
          "the box expiring soonest is the one that emptied",
          QString::number(lots.at(0).toObject().value(QStringLiteral("quantity")).toInt()));
    check(lots.at(1).toObject().value(QStringLiteral("quantity")).toInt() == 3,
          "and the later box gave up one",
          QString::number(lots.at(1).toObject().value(QStringLiteral("quantity")).toInt()));

    // --- 3. what cannot go back --------------------------------------------
    QJsonArray tooMany;
    tooMany.append(returned(first, 4));
    QJsonObject tooManyRequest;
    tooManyRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    tooManyRequest.insert(QStringLiteral("lines"), tooMany);
    const QJsonObject tooManyReply = returnReply(dataDir, token, tooManyRequest, &error);
    check(tooManyReply.value(QStringLiteral("reason")).toString()
              == QStringLiteral("return-too-many:%1:3").arg(first),
          "four more of the ten cannot go back when three are left",
          tooManyReply.value(QStringLiteral("reason")).toString());

    QJsonArray soldOff;
    soldOff.append(returned(second, 5));
    QJsonObject soldRequest;
    soldRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    soldRequest.insert(QStringLiteral("lines"), soldOff);
    const QJsonObject soldReply = returnReply(dataDir, token, soldRequest, &error);
    check(soldReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "five units of the second medicine can go back while they are there",
          soldReply.value(QStringLiteral("reason")).toString());

    QJsonArray zero;
    zero.append(returned(second, 0));
    QJsonObject zeroRequest;
    zeroRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    zeroRequest.insert(QStringLiteral("lines"), zero);
    const QJsonObject zeroReply = returnReply(dataDir, token, zeroRequest, &error);
    check(zeroReply.value(QStringLiteral("reason")).toString()
              .startsWith(QLatin1String("return-quantity-bad")),
          "a return of nothing is refused", zeroReply.value(QStringLiteral("reason")).toString());

    QJsonArray twice;
    twice.append(returned(first, 1));
    twice.append(returned(first, 1));
    QJsonObject twiceRequest;
    twiceRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    twiceRequest.insert(QStringLiteral("lines"), twice);
    const QJsonObject twiceReply = returnReply(dataDir, token, twiceRequest, &error);
    check(twiceReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("return-duplicate")),
          "the same medicine twice in one return is refused",
          twiceReply.value(QStringLiteral("reason")).toString());

    QJsonArray notOnOrder;
    notOnOrder.append(returned(QStringLiteral("no-such-medicine"), 1));
    QJsonObject notOnOrderRequest;
    notOnOrderRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    notOnOrderRequest.insert(QStringLiteral("lines"), notOnOrder);
    const QJsonObject notOnOrderReply = returnReply(dataDir, token, notOnOrderRequest, &error);
    check(notOnOrderReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("return-not-on-purchase")),
          "a medicine that was not on the purchase is refused",
          notOnOrderReply.value(QStringLiteral("reason")).toString());

    QJsonArray unknownPurchaseLines;
    unknownPurchaseLines.append(returned(first, 1));
    QJsonObject unknownRequest;
    unknownRequest.insert(QStringLiteral("purchase_id"), QStringLiteral("no-such-purchase"));
    unknownRequest.insert(QStringLiteral("lines"), unknownPurchaseLines);
    const QJsonObject unknownReply = returnReply(dataDir, token, unknownRequest, &error);
    check(unknownReply.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("unknown-purchase")),
          "a return against no purchase is refused",
          unknownReply.value(QStringLiteral("reason")).toString());
    check(shelfOf(dataDir, token, first, &error).value(QStringLiteral("on_hand")).toInt() == 3,
          "and every refusal left the shelf exactly where it was");

    // --- 5. what is listed --------------------------------------------------
    QJsonObject listExtra;
    listExtra.insert(QStringLiteral("purchase_id"), purchaseId);
    const QJsonObject listReply =
        exchange(dataDir, token, QStringLiteral("purchase_return_list"), listExtra, &error);
    const QJsonArray returns = listReply.value(QStringLiteral("returns")).toArray();
    check(returns.size() == 2, "two returns are listed for the purchase",
          QString::number(returns.size()));
    check(returns.at(1).toObject().value(QStringLiteral("return_id")).toString()
              == firstDoc.value(QStringLiteral("return_id")).toString(),
          "newest first, so the oldest is last");

    // An unpriced order: the return is worth nothing on paper, and says so
    // rather than showing a zero the shop would read as free.
    QJsonArray unpriced;
    unpriced.append(line(second, 2, QJsonValue(), QStringLiteral("AM-2"), today(150)));
    QJsonObject unpricedOrder;
    unpricedOrder.insert(QStringLiteral("supplier_id"), supplierId);
    unpricedOrder.insert(QStringLiteral("lines"), unpriced);
    const QJsonObject unpricedDraft =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"), unpricedOrder, &error);
    const QString unpricedId = unpricedDraft.value(QStringLiteral("purchase_id")).toString();
    QJsonObject unpricedReceive;
    unpricedReceive.insert(QStringLiteral("purchase_id"), unpricedId);
    purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), unpricedReceive, &error);
    QJsonArray unpricedReturn;
    unpricedReturn.append(returned(second, 2));
    QJsonObject unpricedRequest;
    unpricedRequest.insert(QStringLiteral("purchase_id"), unpricedId);
    unpricedRequest.insert(QStringLiteral("lines"), unpricedReturn);
    const QJsonObject unpricedReply = returnReply(dataDir, token, unpricedRequest, &error);
    const QJsonObject unpricedDoc = unpricedReply.value(QStringLiteral("purchase_return")).toObject();
    check(unpricedReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "an unpriced order can still be returned",
          unpricedReply.value(QStringLiteral("reason")).toString());
    check(!unpricedDoc.value(QStringLiteral("cost_recorded")).toBool(),
          "and the return's value is recorded as unknown, not as zero");
    check(unpricedDoc.value(QStringLiteral("total_piasters")).isNull(),
          "the value is empty rather than a number",
          QString::number(unpricedDoc.value(QStringLiteral("total_piasters")).toInt()));

    service.terminate();
    service.waitForFinished(5000);

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
