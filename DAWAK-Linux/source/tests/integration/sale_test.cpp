// The sale, tested as a stored document rather than as a screen.
//
// It starts the real dawak_data with a three-medicine catalogue, then checks
// what a shop depends on:
//
//   1. a sale posts over the socket and comes back with the numbers the
//      catalogue prices imply, computed by the service, not by the caller;
//   2. the document reads back from the database unchanged, lines and all;
//   3. the day's summary counts it, and the stock movements exist for it;
//   4. it survives the service being stopped and started again - a sale that
//      lives only in a process is not a sale;
//   5. an empty sale, an unknown medicine and a bad quantity are all refused,
//      and a refusal writes nothing: the summary is unchanged afterwards.
//
// The prices come from the catalogue at posting time, so the test never sends a
// price. A caller that could name its own price could discount a sale to zero.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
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

// The three-medicine catalogue the test sells from. Written here rather than
// taken from the real export so the arithmetic in the checks is arithmetic a
// reader can do in their head.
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
        QStringLiteral("MED-2,أموكسيسيلين 250 مجم,Amoxicillin 250mg,Amoxicillin,EIPICO,"
                       "antibiotic,oral,,8750,label,2026-12-01,1,كبسولة,capsule,1,,,"),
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
    // The service appends to its log, so a log left by the previous run would
    // let the readiness check pass before this run's service is listening. That
    // is exactly what a restart looks like, so the log goes first.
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
    *error = QStringLiteral("the service never reported listening: %1").arg(readAll(logPath).right(400));
    return false;
}

QJsonObject line(const QString &medicineId, int quantity)
{
    QJsonObject object;
    object.insert(QStringLiteral("medicine_id"), medicineId);
    object.insert(QStringLiteral("quantity"), quantity);
    return object;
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
        std::fprintf(stderr, "usage: sale_test --service PATH --work DIR\n");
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
          "the service starts and imports the three-medicine catalogue", error);

    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "the token is readable, so the client can talk to the service", tokenError);

    // --- the catalogue the sale will be priced from -------------------------
    QJsonObject searchExtra;
    searchExtra.insert(QStringLiteral("query"), QStringLiteral("بانادول"));
    searchExtra.insert(QStringLiteral("limit"), 5);
    const QJsonObject search =
        exchange(dataDir, token, QStringLiteral("search"), searchExtra, &error);
    const QJsonArray found = search.value(QStringLiteral("rows")).toArray();
    check(search.value(QStringLiteral("status")).toString() == QLatin1String("ok") && !found.isEmpty(),
          "the catalogue answers a search for بانادول", error);
    const int panadolPrice = found.isEmpty() ? 0 : found.first().toObject()
                                                        .value(QStringLiteral("price_piasters"))
                                                        .toInt();
    check(panadolPrice == 4500, "the price comes from the catalogue",
          QString::number(panadolPrice));

    // --- 1. post a sale -----------------------------------------------------
    QJsonArray lines;
    lines.append(line(QStringLiteral("MED-1"), 3)); // 3 x 4500 = 13500
    lines.append(line(QStringLiteral("MED-2"), 2)); // 2 x 8750 = 17500
    // Every sale names how the money arrived: the till always sends this, and a
    // sale that names nothing is refused rather than filled in as cash.
    QJsonObject paidRow;
    paidRow.insert(QStringLiteral("method"), QStringLiteral("cash"));
    paidRow.insert(QStringLiteral("amount_piasters"), 31000);
    paidRow.insert(QStringLiteral("tendered_piasters"), 31000);
    QJsonArray paidRows;
    paidRows.append(paidRow);
    QJsonObject postExtra;
    postExtra.insert(QStringLiteral("lines"), lines);
    postExtra.insert(QStringLiteral("payments"), paidRows);
    const QJsonObject posted =
        exchange(dataDir, token, QStringLiteral("post_sale"), postExtra, &error);
    const QJsonObject sale = posted.value(QStringLiteral("sale")).toObject();
    check(posted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a sale posts", error.isEmpty() ? posted.value(QStringLiteral("reason")).toString() : error);
    check(sale.value(QStringLiteral("number")).toInt() == 1, "it is sale number 1 of the branch");
    check(sale.value(QStringLiteral("line_count")).toInt() == 2, "it has two lines");
    check(sale.value(QStringLiteral("unit_count")).toInt() == 5, "it sold five units");
    check(sale.value(QStringLiteral("total_piasters")).toInt() == 31000,
          "the total is the catalogue's arithmetic: 31000 piastres",
          QString::number(sale.value(QStringLiteral("total_piasters")).toInt()));
    const QString saleId = sale.value(QStringLiteral("sale_id")).toString();
    const QJsonArray saleLines = sale.value(QStringLiteral("lines")).toArray();
    check(saleLines.size() == 2
              && saleLines.at(0).toObject().value(QStringLiteral("line_total_piasters")).toInt() == 13500
              && saleLines.at(1).toObject().value(QStringLiteral("line_total_piasters")).toInt() == 17500,
          "each line total is price times quantity");
    check(saleLines.size() == 2
              && saleLines.at(0).toObject().value(QStringLiteral("name")).toString()
                     == QStringLiteral("بانادول 500 مجم"),
          "the line keeps the name it was sold under");

    // --- 2. the document reads back -----------------------------------------
    QJsonObject getExtra;
    getExtra.insert(QStringLiteral("sale_id"), saleId);
    const QJsonObject reread = exchange(dataDir, token, QStringLiteral("get_sale"), getExtra, &error);
    const QJsonObject rereadSale = reread.value(QStringLiteral("sale")).toObject();
    check(reread.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && rereadSale.value(QStringLiteral("total_piasters")).toInt() == 31000
              && rereadSale.value(QStringLiteral("lines")).toArray().size() == 2,
          "the posted document reads back from the database, not from memory", error);

    // --- 3. the day's summary and the stock movements -----------------------
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QJsonObject summaryExtra;
    summaryExtra.insert(QStringLiteral("day"), today);
    const QJsonObject summary =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(summary.value(QStringLiteral("sale_count")).toInt() == 1,
          "today's summary counts the sale",
          QString::number(summary.value(QStringLiteral("sale_count")).toInt()));
    check(summary.value(QStringLiteral("total_piasters")).toInt() == 31000,
          "today's summary totals it");
    check(summary.value(QStringLiteral("unit_count")).toInt() == 5, "today's summary counts five units");
    check(summary.value(QStringLiteral("stock_movement_count")).toInt() == 2,
          "a stock movement was recorded for each line",
          QString::number(summary.value(QStringLiteral("stock_movement_count")).toInt()));
    check(summary.value(QStringLiteral("recent")).toArray().size() == 1
              && summary.value(QStringLiteral("recent")).toArray().at(0).toObject()
                     .value(QStringLiteral("number")).toInt() == 1,
          "the recent list shows the sale");

    // --- 4. cash: what was handed over, and the change ----------------------
    QJsonObject cashGetExtra;
    cashGetExtra.insert(QStringLiteral("sale_id"), saleId);
    const QJsonObject withCash =
        exchange(dataDir, token, QStringLiteral("get_sale"), cashGetExtra, &error);
    const QJsonObject cashSale = withCash.value(QStringLiteral("sale")).toObject();
    check(cashSale.value(QStringLiteral("payment_method")).toString() == QLatin1String("cash")
              && cashSale.value(QStringLiteral("amount_received_piasters")).toInt() == 31000
              && cashSale.value(QStringLiteral("change_piasters")).toInt() == 0,
          "the sale records cash, the amount received and the change",
          QStringLiteral("received %1, change %2")
              .arg(cashSale.value(QStringLiteral("amount_received_piasters")).toInt())
              .arg(cashSale.value(QStringLiteral("change_piasters")).toInt()));

    QJsonArray cashLines;
    cashLines.append(line(QStringLiteral("MED-3"), 1)); // 12000
    QJsonObject cashPayment;
    cashPayment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    cashPayment.insert(QStringLiteral("received_piasters"), 20000);
    QJsonObject cashExtra;
    cashExtra.insert(QStringLiteral("lines"), cashLines);
    cashExtra.insert(QStringLiteral("payment"), cashPayment);
    const QJsonObject paidSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), cashExtra, &error);
    const QJsonObject paid = paidSale.value(QStringLiteral("sale")).toObject();
    check(paid.value(QStringLiteral("total_piasters")).toInt() == 12000
              && paid.value(QStringLiteral("amount_received_piasters")).toInt() == 20000
              && paid.value(QStringLiteral("change_piasters")).toInt() == 8000,
          "a 200.00 note for a 120.00 sale stores 80.00 change",
          QStringLiteral("change %1").arg(paid.value(QStringLiteral("change_piasters")).toInt()));
    const QString paidSaleId = paid.value(QStringLiteral("sale_id")).toString();

    // --- 5. refusals, and that they write nothing ---------------------------
    QJsonObject emptyExtra;
    emptyExtra.insert(QStringLiteral("lines"), QJsonArray());
    const QJsonObject emptySale =
        exchange(dataDir, token, QStringLiteral("post_sale"), emptyExtra, &error);
    check(emptySale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && emptySale.value(QStringLiteral("reason")).toString() == QLatin1String("empty-sale"),
          "an empty sale is refused", emptySale.value(QStringLiteral("reason")).toString());

    // A sale that says nothing about how it was paid used to be written as a
    // full cash payment, so the day's takings held money nobody handed over.
    QJsonArray noPaymentLines;
    noPaymentLines.append(line(QStringLiteral("MED-1"), 1));
    QJsonObject noPaymentExtra;
    noPaymentExtra.insert(QStringLiteral("lines"), noPaymentLines);
    const QJsonObject noPaymentSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), noPaymentExtra, &error);
    check(noPaymentSale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && noPaymentSale.value(QStringLiteral("reason")).toString()
                     == QLatin1String("empty-payment"),
          "a sale that names no payment is refused, not written as cash",
          noPaymentSale.value(QStringLiteral("reason")).toString());

    QJsonArray unknownLines;
    unknownLines.append(line(QStringLiteral("NO-SUCH-MEDICINE"), 1));
    QJsonObject unknownExtra;
    unknownExtra.insert(QStringLiteral("lines"), unknownLines);
    const QJsonObject unknownSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), unknownExtra, &error);
    check(unknownSale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && unknownSale.value(QStringLiteral("reason")).toString()
                     .startsWith(QLatin1String("unknown-medicine")),
          "a sale of a medicine that is not in the catalogue is refused",
          unknownSale.value(QStringLiteral("reason")).toString());

    QJsonArray badQuantityLines;
    badQuantityLines.append(line(QStringLiteral("MED-1"), 0));
    QJsonObject badQuantityExtra;
    badQuantityExtra.insert(QStringLiteral("lines"), badQuantityLines);
    const QJsonObject badQuantitySale =
        exchange(dataDir, token, QStringLiteral("post_sale"), badQuantityExtra, &error);
    check(badQuantitySale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && badQuantitySale.value(QStringLiteral("reason")).toString() == QLatin1String("bad-line"),
          "a line with a quantity of zero is refused",
          badQuantitySale.value(QStringLiteral("reason")).toString());

    QJsonObject shortPayment;
    shortPayment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    shortPayment.insert(QStringLiteral("received_piasters"), 100);
    QJsonObject shortExtra;
    shortExtra.insert(QStringLiteral("lines"), cashLines);
    shortExtra.insert(QStringLiteral("payment"), shortPayment);
    const QJsonObject shortSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), shortExtra, &error);
    check(shortSale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && shortSale.value(QStringLiteral("reason")).toString()
                     .startsWith(QLatin1String("payment-short")),
          "a sale paid with less than its total is refused",
          shortSale.value(QStringLiteral("reason")).toString());

    const QJsonObject afterRefusals =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(afterRefusals.value(QStringLiteral("sale_count")).toInt() == 2
              && afterRefusals.value(QStringLiteral("total_piasters")).toInt() == 43000,
          "the refusals wrote nothing: the day still has two sales and one total",
          QStringLiteral("%1 sales, %2 piastres")
              .arg(afterRefusals.value(QStringLiteral("sale_count")).toInt())
              .arg(afterRefusals.value(QStringLiteral("total_piasters")).toInt()));

    // --- 6. the void is a document, not a deletion --------------------------
    QJsonObject voidExtra;
    voidExtra.insert(QStringLiteral("sale_id"), saleId);
    voidExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    voidExtra.insert(QStringLiteral("reason"), QStringLiteral("customer pointed at the wrong box"));
    const QJsonObject voided = exchange(dataDir, token, QStringLiteral("void_sale"), voidExtra, &error);
    const QJsonObject voidDocument = voided.value(QStringLiteral("void")).toObject();
    const QJsonObject voidedSale = voided.value(QStringLiteral("sale")).toObject();
    check(voided.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && voidDocument.value(QStringLiteral("amount_piasters")).toInt() == 31000,
          "a sale voids, and the void carries the amount it reverses",
          voided.value(QStringLiteral("reason")).toString());
    check(voidedSale.value(QStringLiteral("voided")).toBool(),
          "the sale now reports itself as voided");
    check(voidedSale.value(QStringLiteral("total_piasters")).toInt() == 31000
              && voidedSale.value(QStringLiteral("lines")).toArray().size() == 2,
          "the voided sale keeps its total and its lines: nothing was deleted");
    check(voidedSale.value(QStringLiteral("void_reason_code")).toString()
                  == QLatin1String("wrong-item")
              && voidedSale.value(QStringLiteral("void_reason")).toString().contains(
                     QStringLiteral("wrong box")),
          "the reason is stored with the void, code and text both",
          voidedSale.value(QStringLiteral("void_reason_code")).toString());

    const QJsonObject afterVoid =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(afterVoid.value(QStringLiteral("sale_count")).toInt() == 2
              && afterVoid.value(QStringLiteral("void_count")).toInt() == 1
              && afterVoid.value(QStringLiteral("void_piasters")).toInt() == 31000
              && afterVoid.value(QStringLiteral("total_piasters")).toInt() == 12000,
          "the day keeps the sale and subtracts the void: 43000 taken, 31000 given back, 12000 net",
          QStringLiteral("%1 taken, %2 voided, %3 net")
              .arg(afterVoid.value(QStringLiteral("gross_piasters")).toInt())
              .arg(afterVoid.value(QStringLiteral("void_piasters")).toInt())
              .arg(afterVoid.value(QStringLiteral("total_piasters")).toInt()));
    check(afterVoid.value(QStringLiteral("stock_movement_count")).toInt() == 5,
          "the void wrote a reversing stock movement for each line (2 sales + 3 lines + 2 reversals)",
          QString::number(afterVoid.value(QStringLiteral("stock_movement_count")).toInt()));

    const QJsonObject again = exchange(dataDir, token, QStringLiteral("void_sale"), voidExtra, &error);
    check(again.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && again.value(QStringLiteral("reason")).toString() == QLatin1String("already-voided"),
          "the same sale cannot be voided twice",
          again.value(QStringLiteral("reason")).toString());

    QJsonObject voidUnknown;
    voidUnknown.insert(QStringLiteral("sale_id"), QStringLiteral("sale-main-999999"));
    const QJsonObject unknownVoid =
        exchange(dataDir, token, QStringLiteral("void_sale"), voidUnknown, &error);
    check(unknownVoid.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && unknownVoid.value(QStringLiteral("reason")).toString() == QLatin1String("unknown-sale"),
          "voiding a sale that does not exist is refused",
          unknownVoid.value(QStringLiteral("reason")).toString());

    // --- 7. a return brings part of a sale back, and the rest stands --------
    QJsonArray voidedReturnLines;
    QJsonObject voidedReturnLine;
    voidedReturnLine.insert(QStringLiteral("position"), 0);
    voidedReturnLine.insert(QStringLiteral("quantity"), 1);
    voidedReturnLines.append(voidedReturnLine);
    QJsonObject voidedReturnExtra;
    voidedReturnExtra.insert(QStringLiteral("sale_id"), saleId);
    voidedReturnExtra.insert(QStringLiteral("lines"), voidedReturnLines);
    const QJsonObject voidedReturn =
        exchange(dataDir, token, QStringLiteral("return_sale"), voidedReturnExtra, &error);
    check(voidedReturn.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && voidedReturn.value(QStringLiteral("reason")).toString() == QLatin1String("sale-voided"),
          "part of a voided sale cannot be returned: it was already reversed in full",
          voidedReturn.value(QStringLiteral("reason")).toString());

    QJsonArray returnLines;
    QJsonObject returnLine;
    returnLine.insert(QStringLiteral("position"), 0);
    returnLine.insert(QStringLiteral("quantity"), 1);
    returnLines.append(returnLine);
    QJsonObject returnExtra;
    returnExtra.insert(QStringLiteral("sale_id"), paidSaleId);
    returnExtra.insert(QStringLiteral("lines"), returnLines);
    returnExtra.insert(QStringLiteral("reason_code"), QStringLiteral("damaged"));
    const QJsonObject returned =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnExtra, &error);
    const QJsonObject returnDocument = returned.value(QStringLiteral("return")).toObject();
    const QJsonObject saleAfterReturn = returned.value(QStringLiteral("sale")).toObject();
    check(returned.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && returnDocument.value(QStringLiteral("amount_piasters")).toInt() == 12000
              && returnDocument.value(QStringLiteral("unit_count")).toInt() == 1,
          "one unit of a 120.00 sale returns for 120.00",
          returned.value(QStringLiteral("reason")).toString());
    check(saleAfterReturn.value(QStringLiteral("returned_piasters")).toInt() == 12000
              && saleAfterReturn.value(QStringLiteral("total_piasters")).toInt() == 12000,
          "the sale keeps its own total and reports what came back");
    check(saleAfterReturn.value(QStringLiteral("lines")).toArray().at(0).toObject()
                  .value(QStringLiteral("returnable_quantity")).toInt() == 0,
          "the line has nothing left to return");
    check(saleAfterReturn.value(QStringLiteral("returns")).toArray().size() == 1
              && saleAfterReturn.value(QStringLiteral("returns")).toArray().at(0).toObject()
                     .value(QStringLiteral("reason_code")).toString() == QLatin1String("damaged"),
          "the return is a document of its own, with its reason");

    const QJsonObject overReturn =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnExtra, &error);
    check(overReturn.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && overReturn.value(QStringLiteral("reason")).toString()
                     .startsWith(QLatin1String("over-return")),
          "returning the same unit twice is refused",
          overReturn.value(QStringLiteral("reason")).toString());

    // A sale that has given something back cannot be voided: a void reverses
    // every line, so the unit that came back would be reversed a second time
    // and the day would count both. The refusal is the service's, not the
    // window's.
    QJsonObject voidReturnedExtra;
    voidReturnedExtra.insert(QStringLiteral("sale_id"), paidSaleId);
    voidReturnedExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    voidReturnedExtra.insert(QStringLiteral("reason"), QStringLiteral("customer changed their mind"));
    const QJsonObject voidAfterReturn =
        exchange(dataDir, token, QStringLiteral("void_sale"), voidReturnedExtra, &error);
    check(voidAfterReturn.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && voidAfterReturn.value(QStringLiteral("reason")).toString()
                     == QLatin1String("sale-returned"),
          "a sale with a return on it cannot be voided",
          voidAfterReturn.value(QStringLiteral("reason")).toString());
    QJsonObject getReturnedExtra;
    getReturnedExtra.insert(QStringLiteral("sale_id"), paidSaleId);
    const QJsonObject afterRefusedVoid =
        exchange(dataDir, token, QStringLiteral("get_sale"), getReturnedExtra, &error);
    check(!afterRefusedVoid.value(QStringLiteral("sale")).toObject()
               .value(QStringLiteral("voided")).toBool(),
          "the refused void left the sale standing");

    QJsonObject emptyReturnExtra;
    emptyReturnExtra.insert(QStringLiteral("sale_id"), paidSaleId);
    emptyReturnExtra.insert(QStringLiteral("lines"), QJsonArray());
    const QJsonObject emptyReturn =
        exchange(dataDir, token, QStringLiteral("return_sale"), emptyReturnExtra, &error);
    check(emptyReturn.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && emptyReturn.value(QStringLiteral("reason")).toString()
                     == QLatin1String("empty-return"),
          "an empty return is refused", emptyReturn.value(QStringLiteral("reason")).toString());

    const QJsonObject afterReturns =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(afterReturns.value(QStringLiteral("return_count")).toInt() == 1
              && afterReturns.value(QStringLiteral("return_piasters")).toInt() == 12000
              && afterReturns.value(QStringLiteral("total_piasters")).toInt() == 0,
          "the day nets the void and the return out: 43000 taken, 31000 voided, 12000 returned, 0 net",
          QStringLiteral("%1 net").arg(afterReturns.value(QStringLiteral("total_piasters")).toInt()));

    // --- 8. it all survives the service being restarted ---------------------
    service.kill();
    service.waitForFinished(5000);
    check(startService(&service, servicePath, dataDir, QString(), &error),
          "the service starts again on the same data directory", error);
    const QJsonObject afterRestart =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(afterRestart.value(QStringLiteral("sale_count")).toInt() == 2
              && afterRestart.value(QStringLiteral("void_count")).toInt() == 1
              && afterRestart.value(QStringLiteral("return_count")).toInt() == 1
              && afterRestart.value(QStringLiteral("total_piasters")).toInt() == 0,
          "the sales, the void, the return and the net are all still there after a restart",
          error);
    const QJsonObject rereadVoided =
        exchange(dataDir, token, QStringLiteral("get_sale"), getExtra, &error);
    check(rereadVoided.value(QStringLiteral("sale")).toObject()
              .value(QStringLiteral("voided")).toBool(),
          "the voided sale is still marked voided after the restart");

    // A second sale takes the next number, so the numbering is a sequence and
    // not a timestamp that can collide.
    QJsonArray secondLines;
    secondLines.append(line(QStringLiteral("MED-3"), 1));
    QJsonObject secondExtra;
    secondExtra.insert(QStringLiteral("lines"), secondLines);
    QJsonObject secondPaid;
    secondPaid.insert(QStringLiteral("method"), QStringLiteral("cash"));
    secondPaid.insert(QStringLiteral("amount_piasters"), 12000);
    secondPaid.insert(QStringLiteral("tendered_piasters"), 12000);
    QJsonArray secondPaidRows;
    secondPaidRows.append(secondPaid);
    secondExtra.insert(QStringLiteral("payments"), secondPaidRows);
    const QJsonObject secondSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), secondExtra, &error);
    check(secondSale.value(QStringLiteral("sale")).toObject().value(QStringLiteral("number")).toInt() == 3,
          "the next sale takes the next number",
          QString::number(secondSale.value(QStringLiteral("sale")).toObject()
                              .value(QStringLiteral("number")).toInt()));
    const QJsonObject finalSummary =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(finalSummary.value(QStringLiteral("sale_count")).toInt() == 3
              && finalSummary.value(QStringLiteral("gross_piasters")).toInt() == 55000
              && finalSummary.value(QStringLiteral("total_piasters")).toInt() == 12000,
          "the day's net is three sales minus the void and the return: 12000",
          QString::number(finalSummary.value(QStringLiteral("total_piasters")).toInt()));
    check(finalSummary.value(QStringLiteral("recent")).toArray().size() == 5,
          "the recent list carries the sales, the void and the return as separate entries",
          QString::number(finalSummary.value(QStringLiteral("recent")).toArray().size()));

    service.kill();
    service.waitForFinished(5000);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
