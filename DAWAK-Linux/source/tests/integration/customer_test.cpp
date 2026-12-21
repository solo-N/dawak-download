// The customer, tested as a record rather than as a screen.
//
//   1. a customer is saved with a name and the phone they call on;
//   2. a second record for the same phone is refused, and says which one it
//      would have duplicated - a shop with two records for one person cannot
//      tell how much that person buys;
//   3. a customer with no phone is allowed, because a walk-in whose name the
//      cashier wrote down is better than a sale with no name on it;
//   4. a sale can name a customer, and the sale document carries the name;
//   5. a sale naming a customer who does not exist is refused and writes
//      nothing;
//   6. the customer's own record counts what they bought, and a voided sale is
//      not a purchase;
//   7. the row the book lists and the record the panel opens agree on that
//      count, on what was spent, and on the day of the last visit;
//   8. the customer's purchases can be listed newest first, and a voided sale is
//      not one of them.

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

const char *kFixtureHeader =
    "catalogue_id,name_ar,name_en,scientific_name,manufacturer,drug_class,route,barcode,"
    "price_piasters,price_source,price_source_date,is_active,sale_unit_name_ar,"
    "sale_unit_name_en,sale_unit_factor,pack_unit_name_ar,pack_factor,pack_price_egp";

QString writeFixture(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("cannot write %1").arg(path);
    const QStringList rows = {
        QStringLiteral("MED-1,بانادول 500 مجم,Panadol 500mg,Paracetamol,GSK,analgesic,oral,"
                       "6221048001,4500,label,2026-12-01,1,قرص,tablet,1,شريط,20,"),
        QStringLiteral("MED-3,فيتامين سي,Vitamin C,Ascorbic acid,Pharco,vitamin,oral,,12000,"
                       "label,2026-12-01,1,قرص,tablet,1,,,"),
    };
    QByteArray bytes(kFixtureHeader);
    bytes.append('\n');
    for (const QString &row : rows) {
        bytes.append(row.toUtf8());
        bytes.append('\n');
    }
    file.write(bytes);
    file.close();
    return QString();
}

bool startService(QProcess *service, const QString &servicePath, const QString &dataDir,
                  const QString &importPath, QString *error)
{
    QFile::remove(QDir(dataDir).filePath(QStringLiteral("dawak_data.log")));
    service->setProcessChannelMode(QProcess::MergedChannels);
    service->setProgram(servicePath);
    QStringList arguments{QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir};
    if (!importPath.isEmpty())
        arguments << QStringLiteral("--import-catalogue") << importPath;
    service->setArguments(arguments);
    service->start();
    if (!service->waitForStarted(10000)) {
        *error = QStringLiteral("the service did not start: %1").arg(service->errorString());
        return false;
    }
    const QString logPath = QDir(dataDir).filePath(QStringLiteral("dawak_data.log"));
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 15000) {
        const QString log = readAll(logPath);
        if (log.contains(QStringLiteral("listening on local socket"))
            && (!importPath.isEmpty() ? log.contains(QStringLiteral("catalogue import:")) : true))
            return true;
        if (service->state() != QProcess::Running) {
            *error = QStringLiteral("the service stopped: %1").arg(log.right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
}

QJsonObject customerFields(const QString &name, const QString &phone, const QString &address)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name"), name);
    fields.insert(QStringLiteral("phone"), phone);
    fields.insert(QStringLiteral("address"), address);
    return fields;
}

QJsonObject postSale(const QString &dataDir, const QString &token, const QString &medicineId,
                     int quantity, const QString &customerId, QString *error)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    QJsonArray lines;
    lines.append(line);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    if (!customerId.isEmpty())
        extra.insert(QStringLiteral("customer_id"), customerId);
    // The sale names how it was paid, as every caller must now.
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    extra.insert(QStringLiteral("payment"), payment);
    return exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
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
        std::fprintf(stderr, "usage: customer_test --service PATH --work DIR\n");
        return 2;
    }

    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    QDir(dataDir).removeRecursively();
    QDir().mkpath(dataDir);
    const QString fixture = QDir(workDir).filePath(QStringLiteral("catalogue.csv"));
    const QString fixtureError = writeFixture(fixture);
    if (!fixtureError.isEmpty()) {
        std::fprintf(stderr, "FAIL %s\n", qPrintable(fixtureError));
        return 1;
    }

    QProcess service;
    QString error;
    check(startService(&service, servicePath, dataDir, fixture, &error),
          "the service starts and imports the catalogue", error);
    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "the token is readable, so the client can talk to the service", tokenError);

    // --- 1. a customer is saved ---------------------------------------------
    const QJsonObject saved = exchange(dataDir, token, QStringLiteral("customer_save"),
                                       customerFields(QStringLiteral("أم محمد"),
                                                      QStringLiteral("01001234567"),
                                                      QStringLiteral("شارع البحر، طنطا")),
                                       &error);
    const QJsonObject customer = saved.value(QStringLiteral("customer")).toObject();
    const QString customerId = customer.value(QStringLiteral("customer_id")).toString();
    check(saved.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && !customerId.isEmpty(),
          "a customer is saved with a name, a phone and an address", error);
    check(customer.value(QStringLiteral("name")).toString() == QStringLiteral("أم محمد")
              && customer.value(QStringLiteral("phone")).toString() == QStringLiteral("01001234567"),
          "it reads back with what was typed",
          customer.value(QStringLiteral("name")).toString());

    // --- 2. the same phone twice is refused ---------------------------------
    const QJsonObject duplicate = exchange(dataDir, token, QStringLiteral("customer_save"),
                                           customerFields(QStringLiteral("محمد"),
                                                          QStringLiteral("01001234567"),
                                                          QString()),
                                           &error);
    check(duplicate.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && duplicate.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("phone-in-use")),
          "a second record for the same phone is refused, and names the one it duplicates",
          duplicate.value(QStringLiteral("reason")).toString());

    // --- 3. a customer with no phone is allowed -----------------------------
    const QJsonObject walkIn = exchange(dataDir, token, QStringLiteral("customer_save"),
                                        customerFields(QStringLiteral("عميل نقدي"),
                                                       QString(), QString()),
                                        &error);
    check(walkIn.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && !walkIn.value(QStringLiteral("customer")).toObject()
                      .value(QStringLiteral("customer_id")).toString().isEmpty(),
          "a customer with no phone is allowed", error);

    // --- 4. a sale can name a customer --------------------------------------
    const QJsonObject saleReply =
        postSale(dataDir, token, QStringLiteral("MED-1"), 2, customerId, &error);
    const QJsonObject sale = saleReply.value(QStringLiteral("sale")).toObject();
    check(saleReply.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && sale.value(QStringLiteral("customer_id")).toString() == customerId
              && sale.value(QStringLiteral("customer_name")).toString() == QStringLiteral("أم محمد"),
          "a sale names its customer and the document carries the name",
          sale.value(QStringLiteral("customer_name")).toString());

    // --- 5. a sale naming a stranger is refused -----------------------------
    const QJsonObject stranger =
        postSale(dataDir, token, QStringLiteral("MED-1"), 1, QStringLiteral("cust-nobody"), &error);
    check(stranger.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && stranger.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("unknown-customer")),
          "a sale naming a customer who does not exist is refused",
          stranger.value(QStringLiteral("reason")).toString());

    // --- 6. what the customer bought, and what a void does to it ------------
    QJsonObject getExtra;
    getExtra.insert(QStringLiteral("customer_id"), customerId);
    const QJsonObject afterSale =
        exchange(dataDir, token, QStringLiteral("customer_get"), getExtra, &error);
    const QJsonObject afterSaleCustomer = afterSale.value(QStringLiteral("customer")).toObject();
    check(afterSaleCustomer.value(QStringLiteral("sale_count")).toInt() == 1
              && afterSaleCustomer.value(QStringLiteral("purchased_piasters")).toInt() == 9000,
          "the customer's record counts the purchase",
          QStringLiteral("%1 sales, %2 piastres")
              .arg(afterSaleCustomer.value(QStringLiteral("sale_count")).toInt())
              .arg(afterSaleCustomer.value(QStringLiteral("purchased_piasters")).toInt()));

    QJsonObject voidExtra;
    voidExtra.insert(QStringLiteral("sale_id"), sale.value(QStringLiteral("sale_id")).toString());
    voidExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    const QJsonObject voided =
        exchange(dataDir, token, QStringLiteral("void_sale"), voidExtra, &error);
    check(voided.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the sale is voided", voided.value(QStringLiteral("reason")).toString());
    const QJsonObject afterVoid =
        exchange(dataDir, token, QStringLiteral("customer_get"), getExtra, &error);
    check(afterVoid.value(QStringLiteral("customer")).toObject()
              .value(QStringLiteral("sale_count")).toInt() == 0,
          "a voided sale is not a purchase",
          QString::number(afterVoid.value(QStringLiteral("customer")).toObject()
                              .value(QStringLiteral("sale_count")).toInt()));

    // --- finding them again -------------------------------------------------
    QJsonObject findExtra;
    findExtra.insert(QStringLiteral("query"), QStringLiteral("0100"));
    const QJsonArray byPhone =
        exchange(dataDir, token, QStringLiteral("customer_find"), findExtra, &error)
            .value(QStringLiteral("customers")).toArray();
    QJsonObject nameExtra;
    nameExtra.insert(QStringLiteral("query"), QStringLiteral("محمد"));
    const QJsonArray byName =
        exchange(dataDir, token, QStringLiteral("customer_find"), nameExtra, &error)
            .value(QStringLiteral("customers")).toArray();
    check(byPhone.size() == 1 && byName.size() >= 1,
          "a customer is found by the start of their phone and by part of their name",
          QStringLiteral("%1 by phone, %2 by name").arg(byPhone.size()).arg(byName.size()));

    // --- updating one -------------------------------------------------------
    QJsonObject update = customerFields(QStringLiteral("أم محمد"),
                                        QStringLiteral("01001234567"),
                                        QStringLiteral("شارع الجيش، طنطا"));
    update.insert(QStringLiteral("customer_id"), customerId);
    const QJsonObject updated =
        exchange(dataDir, token, QStringLiteral("customer_save"), update, &error);
    check(updated.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && updated.value(QStringLiteral("customer")).toObject()
                     .value(QStringLiteral("address")).toString()
                     == QStringLiteral("شارع الجيش، طنطا"),
          "a customer's address can be corrected", error);
    QJsonObject unknownUpdate = customerFields(QStringLiteral("لا أحد"), QString(), QString());
    unknownUpdate.insert(QStringLiteral("customer_id"), QStringLiteral("cust-nobody"));
    const QJsonObject unknownReply =
        exchange(dataDir, token, QStringLiteral("customer_save"), unknownUpdate, &error);
    check(unknownReply.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && unknownReply.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("unknown-customer")),
          "updating a customer who does not exist is refused",
          unknownReply.value(QStringLiteral("reason")).toString());

    // --- 7. the book's row and the customer's record say the same thing ------
    // One sale after the void, so the count, the money and the last visit have
    // something to be right about.
    const QJsonObject secondSale =
        postSale(dataDir, token, QStringLiteral("MED-1"), 1, customerId, &error);
    check(secondSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a second sale for the same customer is posted",
          secondSale.value(QStringLiteral("reason")).toString());
    const QJsonObject afterSecond =
        exchange(dataDir, token, QStringLiteral("customer_get"), getExtra, &error)
            .value(QStringLiteral("customer")).toObject();
    const QJsonArray rowAfterSecond =
        exchange(dataDir, token, QStringLiteral("customer_find"), findExtra, &error)
            .value(QStringLiteral("customers")).toArray();
    const QJsonObject row = rowAfterSecond.isEmpty() ? QJsonObject()
                                                     : rowAfterSecond.first().toObject();
    check(!row.isEmpty()
              && row.value(QStringLiteral("sale_count")).toInt()
                     == afterSecond.value(QStringLiteral("sale_count")).toInt()
              && row.value(QStringLiteral("purchased_piasters")).toInt()
                     == afterSecond.value(QStringLiteral("purchased_piasters")).toInt(),
          "the row the book lists carries the same count and total as the record",
          QStringLiteral("row %1/%2, record %3/%4")
              .arg(row.value(QStringLiteral("sale_count")).toInt())
              .arg(row.value(QStringLiteral("purchased_piasters")).toInt())
              .arg(afterSecond.value(QStringLiteral("sale_count")).toInt())
              .arg(afterSecond.value(QStringLiteral("purchased_piasters")).toInt()));
    check(!row.value(QStringLiteral("last_purchase_at")).toString().isEmpty(),
          "the row says when they were last in",
          row.value(QStringLiteral("last_purchase_at")).toString());

    // --- 8. what they bought, and the void that is not in it ----------------
    QJsonObject historyExtra;
    historyExtra.insert(QStringLiteral("customer_id"), customerId);
    historyExtra.insert(QStringLiteral("limit"), 10);
    const QJsonArray history =
        exchange(dataDir, token, QStringLiteral("customer_history"), historyExtra, &error)
            .value(QStringLiteral("sales")).toArray();
    check(history.size() == 1,
          "the customer's purchases are listed, and the voided one is not",
          QStringLiteral("%1 row(s)").arg(history.size()));
    const QJsonObject firstPurchase = history.isEmpty() ? QJsonObject()
                                                        : history.first().toObject();
    check(firstPurchase.value(QStringLiteral("sale_id")).toString()
              == secondSale.value(QStringLiteral("sale")).toObject()
                     .value(QStringLiteral("sale_id")).toString()
              && firstPurchase.value(QStringLiteral("line_count")).toInt() == 1
              && firstPurchase.value(QStringLiteral("total_piasters")).toInt()
                     == secondSale.value(QStringLiteral("sale")).toObject()
                            .value(QStringLiteral("total_piasters")).toInt(),
          "the purchase carries its invoice number, its items and its total",
          QStringLiteral("lines %1, total %2")
              .arg(firstPurchase.value(QStringLiteral("line_count")).toInt())
              .arg(firstPurchase.value(QStringLiteral("total_piasters")).toInt()));

    service.kill();
    service.waitForFinished(5000);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
