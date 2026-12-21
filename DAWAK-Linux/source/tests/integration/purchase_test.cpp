// Purchasing, tested as records rather than as a screen.
//
// A purchase order is the only way stock enters the shop and the only way cost
// enters the program, so the test walks the whole document:
//
//   1. a draft is saved with its lines, its total and its own id, and it moves
//      nothing: no batch on the shelf, nothing added to what the supplier is
//      owed;
//   2. a draft is editable - the same order keeps its id and takes the new
//      lines;
//   3. receiving writes one batch per line at that line's price, with its batch
//      number and expiry, and adds the order's total to the supplier's debt;
//   4. a line with no price is stored with no price, so a report can say "cost
//      not recorded" rather than a zero nobody entered;
//   5. a received order refuses edits: its lines are what the supplier is owed;
//   6. the list finds the order by the supplier's name and says it is received;
//   7. an order with no lines, a quantity of zero, an expiry that is not a date,
//      and a medicine that is not in the catalogue are all refused, and none of
//      them writes anything.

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
            *error = QStringLiteral("the service stopped: %1").arg(readAll(logPath).right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
}


QJsonObject line(const QString &medicineId, int quantity, int costPiasters, const QString &batch,
                 const QString &expiry)
{
    QJsonObject entry;
    entry.insert(QStringLiteral("medicine_id"), medicineId);
    entry.insert(QStringLiteral("quantity"), quantity);
    if (costPiasters >= 0)
        entry.insert(QStringLiteral("unit_cost_piasters"), costPiasters);
    entry.insert(QStringLiteral("batch"), batch);
    entry.insert(QStringLiteral("expiry"), expiry);
    return entry;
}

QJsonObject order(const QString &supplierId, const QJsonArray &lines)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("supplier_id"), supplierId);
    fields.insert(QStringLiteral("lines"), lines);
    return fields;
}

QJsonObject purchaseReply(const QString &dataDir, const QString &token, const QString &command,
                          const QJsonObject &extra, QString *error)
{
    return exchange(dataDir, token, command, extra, error).value(QStringLiteral("purchase")).toObject();
}

int owedPiasters(const QString &dataDir, const QString &token, const QString &supplierId,
                 QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("supplier_id"), supplierId);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("supplier_get"), extra, error);
    return reply.value(QStringLiteral("supplier"))
        .toObject()
        .value(QStringLiteral("owed_piasters"))
        .toInt();
}

QJsonObject shelfOf(const QString &dataDir, const QString &token, const QString &medicineId,
                    QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    const QJsonObject reply = exchange(dataDir, token, QStringLiteral("stock_for"), extra, error);
    return reply.value(QStringLiteral("shelf")).toObject();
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
        std::fprintf(stderr, "usage: purchase_test --service PATH --work DIR\n");
        return 2;
    }

    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    QDir(dataDir).removeRecursively();
    QDir().mkpath(dataDir);

    QProcess service;
    QString error;
    check(startService(&service, servicePath, dataDir, &error),
          "the service starts on an empty data directory", error);
    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "the token is readable, so the client can talk to the service", tokenError);

    // A supplier on account, and two medicines to buy from them.
    QJsonObject supplierFields;
    supplierFields.insert(QStringLiteral("name"), QStringLiteral("شركة النيل للأدوية"));
    supplierFields.insert(QStringLiteral("phone"), QStringLiteral("0403334455"));
    supplierFields.insert(QStringLiteral("terms"), QStringLiteral("credit"));
    supplierFields.insert(QStringLiteral("credit_days"), 30);
    supplierFields.insert(QStringLiteral("opening_balance_piasters"), 100000);
    const QJsonObject supplierReply =
        exchange(dataDir, token, QStringLiteral("supplier_save"), supplierFields, &error);
    const QString supplierId = supplierReply.value(QStringLiteral("supplier"))
                                   .toObject()
                                   .value(QStringLiteral("supplier_id"))
                                   .toString();
    check(!supplierId.isEmpty(), "a supplier is saved to buy from", error);

    auto addMedicine = [&dataDir, &token](const QString &nameAr, const QString &nameEn,
                                          int pricePiasters) {
        QJsonObject fields;
        fields.insert(QStringLiteral("name_ar"), nameAr);
        fields.insert(QStringLiteral("name_en"), nameEn);
        fields.insert(QStringLiteral("price_piasters"), pricePiasters);
        QString failure;
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("medicine_save"), fields, &failure);
        return reply.value(QStringLiteral("medicine_id")).toString();
    };
    const QString panadol = addMedicine(QStringLiteral("بانادول"), QStringLiteral("PANADOL"), 4500);
    const QString amox = addMedicine(QStringLiteral("إيباموكس"), QStringLiteral("IBIAMOX"), 8000);
    check(!panadol.isEmpty() && !amox.isEmpty(), "two medicines are in the catalogue");

    // --- 1. a draft moves nothing -------------------------------------------
    QJsonArray lines;
    lines.append(line(panadol, 10, 3000, QStringLiteral("PN-2291"), QStringLiteral("2027-04-30")));
    lines.append(line(amox, 5, 5500, QStringLiteral("AM-1180"), QStringLiteral("2028-01-31")));
    QJsonObject draft =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"), order(supplierId, lines),
                      &error);
    const QString purchaseId = draft.value(QStringLiteral("purchase_id")).toString();
    check(!purchaseId.isEmpty(), "a purchase order is saved", error);
    check(draft.value(QStringLiteral("status")).toString() == QLatin1String("draft"),
          "and it is a draft", draft.value(QStringLiteral("status")).toString());
    check(draft.value(QStringLiteral("total_piasters")).toInt() == 10 * 3000 + 5 * 5500,
          "its total is what its lines add up to",
          QString::number(draft.value(QStringLiteral("total_piasters")).toInt()));
    check(shelfOf(dataDir, token, panadol, &error)
              .value(QStringLiteral("lots"))
              .toArray()
              .isEmpty(),
          "a draft puts no batch on the shelf");
    check(owedPiasters(dataDir, token, supplierId, &error) == 100000,
          "and adds nothing to what the supplier is owed",
          QString::number(owedPiasters(dataDir, token, supplierId, &error)));

    // --- 2. a draft is editable ---------------------------------------------
    QJsonArray changed;
    changed.append(line(panadol, 12, 3000, QStringLiteral("PN-2291"), QStringLiteral("2027-04-30")));
    QJsonObject edit = order(supplierId, changed);
    edit.insert(QStringLiteral("purchase_id"), purchaseId);
    const QJsonObject edited =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"), edit, &error);
    check(edited.value(QStringLiteral("purchase_id")).toString() == purchaseId,
          "editing a draft keeps its number");
    check(edited.value(QStringLiteral("total_piasters")).toInt() == 12 * 3000,
          "and takes the new lines",
          QString::number(edited.value(QStringLiteral("total_piasters")).toInt()));

    // Put the second line back so the received order carries both.
    QJsonObject again = order(supplierId, lines);
    again.insert(QStringLiteral("purchase_id"), purchaseId);
    purchaseReply(dataDir, token, QStringLiteral("purchase_save"), again, &error);

    // --- 3. receiving is what moves the stock and the debt -------------------
    QJsonObject receiveExtra;
    receiveExtra.insert(QStringLiteral("purchase_id"), purchaseId);
    const QJsonObject received =
        purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), receiveExtra, &error);
    check(received.value(QStringLiteral("status")).toString() == QLatin1String("received"),
          "receiving marks the order received",
          received.value(QStringLiteral("status")).toString());
    const QJsonObject shelf = shelfOf(dataDir, token, panadol, &error);
    const QJsonArray lots = shelf.value(QStringLiteral("lots")).toArray();
    check(lots.size() == 1, "one line writes one batch",
          QStringLiteral("lots=%1").arg(lots.size()));
    if (lots.size() == 1) {
        const QJsonObject lot = lots.at(0).toObject();
        check(lot.value(QStringLiteral("quantity")).toInt() == 10,
              "with the quantity that was ordered",
              QString::number(lot.value(QStringLiteral("quantity")).toInt()));
        check(lot.value(QStringLiteral("batch")).toString() == QLatin1String("PN-2291"),
              "its batch number", lot.value(QStringLiteral("batch")).toString());
        check(lot.value(QStringLiteral("expiry_date")).toString() == QLatin1String("2027-04-30"),
              "and its expiry", lot.value(QStringLiteral("expiry_date")).toString());
        check(lot.value(QStringLiteral("unit_cost_piasters")).toInt() == 3000,
              "and the price the order paid for it",
              QString::number(lot.value(QStringLiteral("unit_cost_piasters")).toInt()));
    }
    check(owedPiasters(dataDir, token, supplierId, &error) == 100000 + 10 * 3000 + 5 * 5500,
          "and the order's total is added to what the supplier is owed",
          QString::number(owedPiasters(dataDir, token, supplierId, &error)));

    // --- 4. a line with no price keeps having no price -----------------------
    QJsonArray unpriced;
    unpriced.append(line(amox, 3, -1, QStringLiteral("AM-2200"), QStringLiteral("2028-06-30")));
    const QJsonObject noCost =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"),
                      order(supplierId, unpriced), &error);
    const QString noCostId = noCost.value(QStringLiteral("purchase_id")).toString();
    check(noCost.value(QStringLiteral("total_piasters")).toInt() == 0,
          "an order with no prices totals nothing",
          QString::number(noCost.value(QStringLiteral("total_piasters")).toInt()));
    QJsonObject receiveNoCost;
    receiveNoCost.insert(QStringLiteral("purchase_id"), noCostId);
    purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), receiveNoCost, &error);
    const QJsonObject readBack =
        purchaseReply(dataDir, token, QStringLiteral("purchase_get"),
                      receiveNoCost, &error);
    const QJsonArray readLines = readBack.value(QStringLiteral("lines")).toArray();
    check(readLines.size() == 1 && readLines.at(0).toObject()
                                           .value(QStringLiteral("unit_cost_piasters"))
                                           .isNull(),
          "a line nobody priced is stored with no cost, not a zero",
          readLines.isEmpty() ? QStringLiteral("no lines")
                              : QString::number(readLines.at(0)
                                                    .toObject()
                                                    .value(QStringLiteral("unit_cost_piasters"))
                                                    .toInt()));

    // --- 5. a received order refuses edits ----------------------------------
    QJsonObject lateEdit = order(supplierId, lines);
    lateEdit.insert(QStringLiteral("purchase_id"), purchaseId);
    const QJsonObject refusedEdit =
        exchange(dataDir, token, QStringLiteral("purchase_save"), lateEdit, &error);
    check(refusedEdit.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a received order refuses an edit",
          refusedEdit.value(QStringLiteral("reason")).toString());

    // --- 6. the list finds it ------------------------------------------------
    QJsonObject listExtra;
    listExtra.insert(QStringLiteral("query"), QStringLiteral("النيل"));
    const QJsonObject listed = exchange(dataDir, token, QStringLiteral("purchase_list"),
                                        listExtra, &error);
    const QJsonArray purchases = listed.value(QStringLiteral("purchases")).toArray();
    check(purchases.size() == 2, "the list finds both orders by the supplier's name",
          QStringLiteral("rows=%1").arg(purchases.size()));
    bool sawReceived = false;
    for (const QJsonValue &value : purchases) {
        const QJsonObject row = value.toObject();
        if (row.value(QStringLiteral("purchase_id")).toString() != purchaseId)
            continue;
        sawReceived = row.value(QStringLiteral("status")).toString() == QLatin1String("received")
                      && row.value(QStringLiteral("line_count")).toInt() == 2
                      && row.value(QStringLiteral("total_piasters")).toInt() == 10 * 3000 + 5 * 5500;
    }
    check(sawReceived, "and the order it lists is the received one, with its two lines and total");
    QJsonObject noFilter;
    check(exchange(dataDir, token, QStringLiteral("purchase_list"), noFilter, &error)
                  .value(QStringLiteral("purchases"))
                  .toArray()
                  .size()
              == 2,
          "an unfiltered list is not empty: an empty filter is not a filter");

    // --- 7. refusals write nothing ------------------------------------------
    const int owedBefore = owedPiasters(dataDir, token, supplierId, &error);
    const QJsonObject emptyOrder =
        exchange(dataDir, token, QStringLiteral("purchase_save"),
                 order(supplierId, QJsonArray()), &error);
    check(emptyOrder.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "an order with no lines is refused", emptyOrder.value(QStringLiteral("reason")).toString());

    QJsonArray zeroQuantity;
    zeroQuantity.append(line(panadol, 0, 3000, QStringLiteral("PN-1"), QStringLiteral("2027-04-30")));
    const QJsonObject zero =
        exchange(dataDir, token, QStringLiteral("purchase_save"), order(supplierId, zeroQuantity),
                 &error);
    check(zero.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a quantity of zero is refused", zero.value(QStringLiteral("reason")).toString());

    QJsonArray badExpiry;
    badExpiry.append(line(panadol, 1, 3000, QStringLiteral("PN-1"), QStringLiteral("30/04/2027")));
    const QJsonObject badDate =
        exchange(dataDir, token, QStringLiteral("purchase_save"), order(supplierId, badExpiry),
                 &error);
    check(badDate.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "an expiry that is not a date is refused",
          badDate.value(QStringLiteral("reason")).toString());

    QJsonArray unknownMedicine;
    unknownMedicine.append(
        line(QStringLiteral("med-nope"), 1, 3000, QStringLiteral("PN-1"), QStringLiteral("2027-04-30")));
    const QJsonObject unknown =
        exchange(dataDir, token, QStringLiteral("purchase_save"),
                 order(supplierId, unknownMedicine), &error);
    check(unknown.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a medicine that is not in the catalogue is refused",
          unknown.value(QStringLiteral("reason")).toString());

    check(owedPiasters(dataDir, token, supplierId, &error) == owedBefore,
          "and none of the refusals changed what the supplier is owed",
          QString::number(owedPiasters(dataDir, token, supplierId, &error)));

    // --- 3b. an order paid at the counter is not a debt ----------------------
    // The same order, marked paid when it was written: the stock arrives and
    // the supplier is owed nothing more for it. What the shop paid is on the
    // order, so the debt and the cash box are read from one column.
    QJsonArray paidLines;
    paidLines.append(line(panadol, 4, 2000, QStringLiteral("PN-4410"),
                          QStringLiteral("2027-09-30")));
    QJsonObject paidOrder = order(supplierId, paidLines);
    paidOrder.insert(QStringLiteral("paid_now"), true);
    const QJsonObject paidSaved =
        purchaseReply(dataDir, token, QStringLiteral("purchase_save"), paidOrder, &error);
    check(paidSaved.value(QStringLiteral("paid_piasters")).toInt() == 4 * 2000,
          "an order paid at the counter records what was paid",
          QString::number(paidSaved.value(QStringLiteral("paid_piasters")).toInt()));
    const int owedBeforePaid = owedPiasters(dataDir, token, supplierId, &error);
    QJsonObject paidReceive;
    paidReceive.insert(QStringLiteral("purchase_id"),
                       paidSaved.value(QStringLiteral("purchase_id")).toString());
    purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), paidReceive, &error);
    check(owedPiasters(dataDir, token, supplierId, &error) == owedBeforePaid,
          "and adds nothing to what the supplier is owed",
          QString::number(owedPiasters(dataDir, token, supplierId, &error)));
    check(shelfOf(dataDir, token, panadol, &error).value(QStringLiteral("lots")).toArray().size()
              == 2,
          "while its batch still goes on the shelf",
          QStringLiteral("lots=%1")
              .arg(shelfOf(dataDir, token, panadol, &error).value(QStringLiteral("lots"))
                       .toArray()
                       .size()));


    // --- a batch with no date on the box ------------------------------------
    // An empty date is not a date. Stored as an empty string it sorted before
    // every real one, so the batch counted as expired and failed the "still
    // good" test that decides what is on hand: the same units were reported as
    // gone off and as not in stock.
    {
        QJsonObject beforeSummaryExtra;
        beforeSummaryExtra.insert(QStringLiteral("expiry_days"), 90);
        const QJsonObject beforeReply =
            exchange(dataDir, token, QStringLiteral("stock_summary"), beforeSummaryExtra, &error);
        const QJsonObject beforeSummary = beforeReply.value(QStringLiteral("summary")).toObject();

        QJsonArray undated;
        undated.append(line(panadol, 4, 2500, QStringLiteral("PN-UNDATED"), QString()));
        QJsonObject undatedOrder = order(supplierId, undated);
        const QJsonObject written =
            purchaseReply(dataDir, token, QStringLiteral("purchase_save"), undatedOrder, &error);
        QJsonObject undatedReceive;
        undatedReceive.insert(QStringLiteral("purchase_id"),
                              written.value(QStringLiteral("purchase_id")).toString());
        purchaseReply(dataDir, token, QStringLiteral("purchase_receive"), undatedReceive, &error);

        const QJsonObject afterReply =
            exchange(dataDir, token, QStringLiteral("stock_summary"), beforeSummaryExtra, &error);
        const QJsonObject afterSummary = afterReply.value(QStringLiteral("summary")).toObject();
        check(afterSummary.value(QStringLiteral("units_on_hand")).toInt()
                  == beforeSummary.value(QStringLiteral("units_on_hand")).toInt() + 4,
              "a batch with no expiry written on it is still on hand",
              QStringLiteral("before %1, after %2")
                  .arg(beforeSummary.value(QStringLiteral("units_on_hand")).toInt())
                  .arg(afterSummary.value(QStringLiteral("units_on_hand")).toInt()));
        check(afterSummary.value(QStringLiteral("expired_units")).toInt()
                  == beforeSummary.value(QStringLiteral("expired_units")).toInt(),
              "and it is not called expired for having no date",
              QStringLiteral("before %1, after %2")
                  .arg(beforeSummary.value(QStringLiteral("expired_units")).toInt())
                  .arg(afterSummary.value(QStringLiteral("expired_units")).toInt()));
    }
    service.terminate();
    service.waitForFinished(5000);
    std::printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
