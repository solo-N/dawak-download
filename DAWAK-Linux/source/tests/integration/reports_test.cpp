// The reports, tested as records rather than as a screen.
//
// Every figure a report prints is a sum over rows the database already holds,
// so the test walks the records that make the figures:
//
//   1. an empty shop reports nothing, and says the shelf is empty rather than
//      printing a value of zero for stock it does not have;
//   2. a received purchase puts a priced batch and an unpriced batch on the
//      shelf, and stock value at cost counts only the one with a price while
//      naming the units it could not price;
//   3. a sale today is in the day's row, its medicine is the best seller by
//      quantity and by value, and the customer it was sold to carries the money;
//   4. a medicine with stock that never sold is on the ninety-day list;
//   5. the purchase is under its supplier, with the supplier's own total;
//   6. a batch that expires in twenty days is inside the thirty-day window and
//      one that expires next year is not;
//   7. a voided sale is out of the money and out of the units.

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

QJsonObject reports(const QString &dataDir, const QString &token, QString *error)
{
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("reports_bundle"), QJsonObject(), error);
    return reply.value(QStringLiteral("reports")).toObject();
}

QJsonObject firstRow(const QJsonObject &bundle, const QString &section)
{
    const QJsonArray rows = bundle.value(section).toObject().value(QStringLiteral("rows")).toArray();
    return rows.isEmpty() ? QJsonObject() : rows.first().toObject();
}

int rowCount(const QJsonObject &bundle, const QString &section)
{
    return bundle.value(section).toObject().value(QStringLiteral("rows")).toArray().size();
}

QString addMedicine(const QString &dataDir, const QString &token, const QString &nameAr,
                    const QString &nameEn, int price, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name_ar"), nameAr);
    fields.insert(QStringLiteral("name_en"), nameEn);
    fields.insert(QStringLiteral("price_piasters"), price);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("medicine_save"), fields, error);
    return reply.value(QStringLiteral("medicine_id")).toString();
}

QJsonObject purchaseLine(const QString &medicineId, int quantity, int cost, const QString &batch,
                         const QString &expiry)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    if (cost >= 0)
        line.insert(QStringLiteral("unit_cost_piasters"), cost);
    line.insert(QStringLiteral("batch"), batch);
    line.insert(QStringLiteral("expiry"), expiry);
    return line;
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
        std::fprintf(stderr, "usage: reports_test --service PATH --work DIR\n");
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

    const QDate today = QDate::currentDate();
    const QString todayText = today.toString(Qt::ISODate);

    // --- 1. an empty shop ----------------------------------------------------
    QJsonObject empty = reports(dataDir, token, &error);
    check(!empty.isEmpty(), "an empty shop still answers the reports", error);
    check(rowCount(empty, QStringLiteral("sales_by_day")) == 0,
          "and lists no day of sales");
    const QJsonObject emptyStock = empty.value(QStringLiteral("stock_value")).toObject();
    check(emptyStock.value(QStringLiteral("units")).toInt() == 0
              && emptyStock.value(QStringLiteral("unpriced_units")).toInt() == 0,
          "and holds no stock to value",
          QString::number(emptyStock.value(QStringLiteral("units")).toInt()));
    check(empty.value(QStringLiteral("purchases_by_supplier"))
              .toObject()
              .value(QStringLiteral("rows"))
              .toArray()
              .isEmpty(),
          "and names no supplier it bought from");

    // --- 2. stock that arrived with a price and stock that did not -----------
    const QString panadol = addMedicine(dataDir, token, QStringLiteral("بانادول"),
                                        QStringLiteral("PANADOL"), 4500, &error);
    const QString amox = addMedicine(dataDir, token, QStringLiteral("إيباموكس"),
                                     QStringLiteral("IBIAMOX"), 8000, &error);
    check(!panadol.isEmpty() && !amox.isEmpty(), "two medicines are in the catalogue", error);

    QJsonObject supplierFields;
    supplierFields.insert(QStringLiteral("name"), QStringLiteral("شركة النيل للأدوية"));
    supplierFields.insert(QStringLiteral("terms"), QStringLiteral("credit"));
    supplierFields.insert(QStringLiteral("credit_days"), 30);
    const QJsonObject supplierReply =
        exchange(dataDir, token, QStringLiteral("supplier_save"), supplierFields, &error);
    const QString supplierId = supplierReply.value(QStringLiteral("supplier"))
                                   .toObject()
                                   .value(QStringLiteral("supplier_id"))
                                   .toString();
    check(!supplierId.isEmpty(), "a supplier to buy from", error);

    QJsonArray lines;
    lines.append(purchaseLine(panadol, 10, 3000, QStringLiteral("PN-2291"),
                              today.addDays(20).toString(Qt::ISODate)));
    lines.append(purchaseLine(amox, 5, -1, QStringLiteral("AM-1180"),
                              today.addDays(400).toString(Qt::ISODate)));
    QJsonObject order;
    order.insert(QStringLiteral("supplier_id"), supplierId);
    order.insert(QStringLiteral("lines"), lines);
    const QJsonObject savedOrder =
        exchange(dataDir, token, QStringLiteral("purchase_save"), order, &error);
    const QString purchaseId = savedOrder.value(QStringLiteral("purchase")).toObject()
                                   .value(QStringLiteral("purchase_id"))
                                   .toString();
    QJsonObject receive;
    receive.insert(QStringLiteral("purchase_id"), purchaseId);
    const QJsonObject received =
        exchange(dataDir, token, QStringLiteral("purchase_receive"), receive, &error);
    check(received.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the order is received, so the batches are on the shelf", error);

    QJsonObject afterPurchase = reports(dataDir, token, &error);
    const QJsonObject priced = afterPurchase.value(QStringLiteral("stock_value")).toObject();
    check(priced.value(QStringLiteral("units")).toInt() == 15,
          "the shelf holds both batches", QString::number(priced.value(QStringLiteral("units")).toInt()));
    check(priced.value(QStringLiteral("at_cost_piasters")).toInt() == 10 * 3000,
          "and the value at cost is the priced batch only, 300.00",
          QString::number(priced.value(QStringLiteral("at_cost_piasters")).toInt()));
    check(priced.value(QStringLiteral("unpriced_units")).toInt() == 5,
          "with the five units that arrived without a price counted apart",
          QString::number(priced.value(QStringLiteral("unpriced_units")).toInt()));

    // --- 3. a sale, to a customer -------------------------------------------
    QJsonObject customerFields;
    customerFields.insert(QStringLiteral("name"), QStringLiteral("منى عبد الله"));
    customerFields.insert(QStringLiteral("phone"), QStringLiteral("01001234567"));
    const QJsonObject customerReply =
        exchange(dataDir, token, QStringLiteral("customer_save"), customerFields, &error);
    const QString customerId = customerReply.value(QStringLiteral("customer"))
                                   .toObject()
                                   .value(QStringLiteral("customer_id"))
                                   .toString();
    check(!customerId.isEmpty(), "a customer to sell to", error);

    QJsonArray saleLines;
    QJsonObject saleLine;
    saleLine.insert(QStringLiteral("medicine_id"), panadol);
    saleLine.insert(QStringLiteral("quantity"), 3);
    saleLines.append(saleLine);
    QJsonObject sale;
    sale.insert(QStringLiteral("lines"), saleLines);
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    sale.insert(QStringLiteral("payment"), payment);
    sale.insert(QStringLiteral("customer_id"), customerId);
    const QJsonObject posted =
        exchange(dataDir, token, QStringLiteral("post_sale"), sale, &error);
    check(posted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a sale posts", error);

    QJsonObject afterSale = reports(dataDir, token, &error);
    const QJsonObject dayRow = firstRow(afterSale, QStringLiteral("sales_by_day"));
    check(dayRow.value(QStringLiteral("label")).toString() == todayText,
          "the day list leads with today", dayRow.value(QStringLiteral("label")).toString());
    check(dayRow.value(QStringLiteral("sales_piasters")).toInt() == 3 * 4500,
          "and carries the sale, 135.00",
          QString::number(dayRow.value(QStringLiteral("sales_piasters")).toInt()));
    check(dayRow.value(QStringLiteral("net_piasters")).toInt() == 3 * 4500,
          "with nothing voided and nothing returned",
          QString::number(dayRow.value(QStringLiteral("net_piasters")).toInt()));

    // The weekly rows are keyed by the Monday of their week, so the window has
    // to start on a Monday too: a window that starts on any other day prints
    // the first week short while calling it a week, and the date above the
    // table does not match the first row's date.
    {
        const QJsonObject weekSection = afterSale.value(QStringLiteral("sales_by_week")).toObject();
        const QString weekFrom = weekSection.value(QStringLiteral("from")).toString();
        const QDate fromDate = QDate::fromString(weekFrom, Qt::ISODate);
        const QDate today = QDate::currentDate();
        const QDate mondayTwelveWeeksBack =
            today.addDays(-(today.dayOfWeek() - 1)).addDays(-77);
        check(fromDate == mondayTwelveWeeksBack,
              "the weekly window starts on the Monday twelve weeks back, so its first row is a "
              "whole week",
              weekFrom);
        const QJsonArray weekRows = weekSection.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : weekRows) {
            const QString label = value.toObject().value(QStringLiteral("label")).toString();
            const QDate labelDate = QDate::fromString(label, Qt::ISODate);
            check(labelDate.isValid() && labelDate.dayOfWeek() == 1 && labelDate >= fromDate,
                  "and every weekly row is dated a Monday inside the window", label);
        }
    }

    const QJsonObject bestUnits = firstRow(afterSale, QStringLiteral("top_by_quantity"));
    check(bestUnits.value(QStringLiteral("name_ar")).toString() == QStringLiteral("بانادول"),
          "the best seller by units is the medicine that was sold",
          bestUnits.value(QStringLiteral("name_ar")).toString());
    check(bestUnits.value(QStringLiteral("quantity")).toInt() == 3,
          "three of them", QString::number(bestUnits.value(QStringLiteral("quantity")).toInt()));
    const QJsonObject bestValue = firstRow(afterSale, QStringLiteral("top_by_value"));
    check(bestValue.value(QStringLiteral("value_piasters")).toInt() == 3 * 4500,
          "and by value it is 135.00",
          QString::number(bestValue.value(QStringLiteral("value_piasters")).toInt()));

    const QJsonObject customerRow = firstRow(afterSale, QStringLiteral("sales_by_customer"));
    check(customerRow.value(QStringLiteral("customer_id")).toString() == customerId,
          "the customer carries the money", customerRow.value(QStringLiteral("name")).toString());
    check(customerRow.value(QStringLiteral("total_piasters")).toInt() == 3 * 4500,
          "at the sale's total", QString::number(customerRow.value(QStringLiteral("total_piasters")).toInt()));

    // --- 3b. the two orders are not the same order --------------------------
    // Two more of the second medicine: fewer units than the first sale, more
    // money. A list sorted by the wrong column - by position rather than by the
    // figure, which a mirrored layout can do - would put the same medicine at
    // the top of both.
    QJsonArray secondLines;
    QJsonObject secondLine;
    secondLine.insert(QStringLiteral("medicine_id"), amox);
    secondLine.insert(QStringLiteral("quantity"), 2);
    secondLines.append(secondLine);
    QJsonObject secondSale;
    secondSale.insert(QStringLiteral("lines"), secondLines);
    QJsonObject payment2;
    payment2.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment2.insert(QStringLiteral("received_piasters"), 1000000);
    secondSale.insert(QStringLiteral("payment"), payment2);
    const QJsonObject secondPosted =
        exchange(dataDir, token, QStringLiteral("post_sale"), secondSale, &error);
    check(secondPosted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a second sale posts", error);
    QJsonObject both = reports(dataDir, token, &error);
    const QJsonObject mostUnits = firstRow(both, QStringLiteral("top_by_quantity"));
    const QJsonObject mostMoney = firstRow(both, QStringLiteral("top_by_value"));
    check(mostUnits.value(QStringLiteral("name_ar")).toString() == QStringLiteral("بانادول")
              && mostUnits.value(QStringLiteral("quantity")).toInt() == 3,
          "by units the first medicine still leads, three against two",
          mostUnits.value(QStringLiteral("name_ar")).toString());
    check(mostMoney.value(QStringLiteral("name_ar")).toString() == QStringLiteral("إيباموكس")
              && mostMoney.value(QStringLiteral("value_piasters")).toInt() == 2 * 8000,
          "by value the second leads, 160.00 against 135.00, so the two lists are not the "
          "same list",
          mostMoney.value(QStringLiteral("name_ar")).toString());

    // --- 4. what has not moved ----------------------------------------------
    const QJsonObject idle = afterSale.value(QStringLiteral("no_sale_90")).toObject();
    check(idle.value(QStringLiteral("count")).toInt() >= 1,
          "a medicine with stock that never sold is on the ninety-day list",
          QString::number(idle.value(QStringLiteral("count")).toInt()));
    bool foundAmox = false;
    for (const QJsonValue &value : idle.value(QStringLiteral("rows")).toArray()) {
        if (value.toObject().value(QStringLiteral("name_ar")).toString()
            == QStringLiteral("إيباموكس"))
            foundAmox = true;
    }
    check(foundAmox, "and it is the one that never sold");
    bool foundPanadol = false;
    for (const QJsonValue &value : idle.value(QStringLiteral("rows")).toArray()) {
        if (value.toObject().value(QStringLiteral("name_ar")).toString()
            == QStringLiteral("بانادول"))
            foundPanadol = true;
    }
    check(!foundPanadol, "while the one sold today is not on it");

    // --- 5. the purchase, under its supplier --------------------------------
    const QJsonObject bought = firstRow(afterSale, QStringLiteral("purchases_by_supplier"));
    check(bought.value(QStringLiteral("name")).toString() == QStringLiteral("شركة النيل للأدوية"),
          "the purchase is listed under its supplier",
          bought.value(QStringLiteral("name")).toString());
    check(bought.value(QStringLiteral("total_piasters")).toInt() == 10 * 3000,
          "at the order's own total, 300.00, because the unpriced line adds nothing",
          QString::number(bought.value(QStringLiteral("total_piasters")).toInt()));

    // --- 6. what expires next -----------------------------------------------
    const QJsonObject expiry = afterSale.value(QStringLiteral("expiry")).toObject();
    const QJsonArray buckets = expiry.value(QStringLiteral("buckets")).toArray();
    check(buckets.size() == 3, "the expiry report has its three windows",
          QString::number(buckets.size()));
    if (buckets.size() == 3) {
        check(buckets.at(0).toObject().value(QStringLiteral("lots")).toInt() == 1,
              "the batch expiring in twenty days is inside the thirty-day window",
              QString::number(buckets.at(0).toObject().value(QStringLiteral("lots")).toInt()));
        check(buckets.at(2).toObject().value(QStringLiteral("lots")).toInt() == 1,
              "and the one expiring next year is in none of them",
              QString::number(buckets.at(2).toObject().value(QStringLiteral("lots")).toInt()));
    }
    check(expiry.value(QStringLiteral("expired")).toObject()
                  .value(QStringLiteral("units"))
                  .toInt()
              == 0,
          "nothing on the shelf has expired");

    // --- 7. a void is out of the money and out of the units -----------------
    const QString saleId = posted.value(QStringLiteral("sale"))
                               .toObject()
                               .value(QStringLiteral("sale_id"))
                               .toString();
    QJsonObject voidRequest;
    voidRequest.insert(QStringLiteral("sale_id"), saleId);
    voidRequest.insert(QStringLiteral("reason_code"), QStringLiteral("mistake"));
    const QJsonObject voided =
        exchange(dataDir, token, QStringLiteral("void_sale"), voidRequest, &error);
    check(voided.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the sale is voided", error);
    QJsonObject afterVoid = reports(dataDir, token, &error);
    const QJsonObject voidedDay = firstRow(afterVoid, QStringLiteral("sales_by_day"));
    check(voidedDay.value(QStringLiteral("net_piasters")).toInt() == 2 * 8000,
          "and the day nets to the sale that still stands, 160.00",
          QString::number(voidedDay.value(QStringLiteral("net_piasters")).toInt()));
    check(rowCount(afterVoid, QStringLiteral("top_by_quantity")) == 1,
          "with one best seller left to name",
          QString::number(rowCount(afterVoid, QStringLiteral("top_by_quantity"))));
    check(afterVoid.value(QStringLiteral("sales_by_customer"))
              .toObject()
              .value(QStringLiteral("rows"))
              .toArray()
              .isEmpty(),
          "and the customer carries nothing");

    service.terminate();
    service.waitForFinished(5000);
    std::printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
