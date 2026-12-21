// The shelf, tested as a record rather than as a screen.
//
// A medicine with no lot at all has never been counted and sells freely - the
// shop works on the first morning, before anybody has counted 25,069 items.
// Once a lot exists the count is the truth: a sale cannot take more than the
// shelf holds, a box whose date has passed is never sold, the box that expires
// first leaves first, and a return or a void puts the units back into the box
// they came out of.
//
//   1. an uncounted medicine sells, and the summary says it is uncounted;
//   2. receiving stock is what makes it counted;
//   3. a counted medicine sells down, and the sale says what is left;
//   4. a counted medicine that cannot cover the line is refused, and nothing is
//      written by the refusal;
//   5. a medicine whose only stock has expired is refused, and says so;
//   6. the box that expires first leaves first;
//   7. a return gives the units back to the box they came from, not to the
//      newest one;
//   8. a void leaves the shelf exactly as it found it;
//   9. the summary counts what is counted, what has expired, and what is out.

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

QJsonObject line(const QString &medicineId, int quantity)
{
    QJsonObject object;
    object.insert(QStringLiteral("medicine_id"), medicineId);
    object.insert(QStringLiteral("quantity"), quantity);
    return object;
}

QJsonObject postSale(const QString &dataDir, const QString &token, const QJsonArray &lines,
                     QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    // The sale names how it was paid, as every caller must now.
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    extra.insert(QStringLiteral("payment"), payment);
    return exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
}

QJsonObject receive(const QString &dataDir, const QString &token, const QString &medicineId,
                    int quantity, const QString &expiry, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    extra.insert(QStringLiteral("quantity"), quantity);
    extra.insert(QStringLiteral("expiry_date"), expiry);
    extra.insert(QStringLiteral("batch"), QStringLiteral("B-1"));
    return exchange(dataDir, token, QStringLiteral("receive_stock"), extra, error);
}

// The shelf of one medicine: the lots in the order the service keeps them.
QJsonObject shelf(const QString &dataDir, const QString &token, const QString &medicineId,
                  QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    const QJsonObject reply = exchange(dataDir, token, QStringLiteral("stock_for"), extra, error);
    return reply.value(QStringLiteral("shelf")).toObject();
}

QJsonObject summary(const QString &dataDir, const QString &token, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("expiry_days"), 90);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("stock_summary"), extra, error);
    return reply.value(QStringLiteral("summary")).toObject();
}

QVector<int> lotQuantities(const QJsonObject &shelfObject)
{
    QVector<int> quantities;
    for (const QJsonValue &value : shelfObject.value(QStringLiteral("lots")).toArray())
        quantities.append(value.toObject().value(QStringLiteral("quantity")).toInt());
    return quantities;
}

int saleCount(const QString &dataDir, const QString &token)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
    QString error;
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("sale_summary"), extra, &error);
    return reply.value(QStringLiteral("sale_count")).toInt();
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
        std::fprintf(stderr, "usage: stock_test --service PATH --work DIR\n");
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

    // --- 1. an uncounted medicine sells -------------------------------------
    QJsonArray first;
    first.append(line(QStringLiteral("MED-1"), 1));
    const QJsonObject uncounted = postSale(dataDir, token, first, &error);
    check(uncounted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a medicine nobody has counted sells, as it does today", error);
    const QJsonObject beforeCounting = summary(dataDir, token, &error);
    check(beforeCounting.value(QStringLiteral("catalogue_size")).toInt() == 3
              && beforeCounting.value(QStringLiteral("tracked_medicines")).toInt() == 0
              && beforeCounting.value(QStringLiteral("untracked_medicines")).toInt() == 3,
          "the summary says nothing is counted yet",
          QStringLiteral("%1 tracked of %2")
              .arg(beforeCounting.value(QStringLiteral("tracked_medicines")).toInt())
              .arg(beforeCounting.value(QStringLiteral("catalogue_size")).toInt()));

    // --- 2. receiving stock is what counts it -------------------------------
    const QJsonObject received = receive(dataDir, token, QStringLiteral("MED-1"), 5,
                                         QStringLiteral("2027-01-31"), &error);
    check(received.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && received.value(QStringLiteral("lot")).toObject()
                     .value(QStringLiteral("quantity")).toInt() == 5,
          "five units of MED-1 are received with a date", error);
    const QJsonObject afterCounting = summary(dataDir, token, &error);
    check(afterCounting.value(QStringLiteral("tracked_medicines")).toInt() == 1
              && afterCounting.value(QStringLiteral("untracked_medicines")).toInt() == 2,
          "the summary now counts one medicine as tracked",
          QString::number(afterCounting.value(QStringLiteral("tracked_medicines")).toInt()));
    // One lot is inside the ninety-day window, and this is the only place the
    // number comes from: the dashboard's two panels read it from this one
    // reply, because they once answered differently on the same screen.
    check(afterCounting.value(QStringLiteral("expiring_lots")).toInt() == 1,
          "one lot inside the warning window is counted once",
          QString::number(afterCounting.value(QStringLiteral("expiring_lots")).toInt()));

    // The search says which medicines are counted, so the inventory list can
    // show it on the row instead of leaving a counted and an uncounted item
    // looking the same.
    QJsonObject trackedSearch;
    trackedSearch.insert(QStringLiteral("query"), QStringLiteral("بانادول"));
    const QJsonArray trackedRows = exchange(dataDir, token, QStringLiteral("search"), trackedSearch,
                                            &error).value(QStringLiteral("rows")).toArray();
    QJsonObject untrackedSearch;
    untrackedSearch.insert(QStringLiteral("query"), QStringLiteral("أموكسيسيلين"));
    const QJsonArray untrackedRows = exchange(dataDir, token, QStringLiteral("search"),
                                              untrackedSearch, &error)
                                         .value(QStringLiteral("rows")).toArray();
    check(!trackedRows.isEmpty()
              && trackedRows.at(0).toObject().value(QStringLiteral("tracked")).toBool()
              && !untrackedRows.isEmpty()
              && !untrackedRows.at(0).toObject().value(QStringLiteral("tracked")).toBool(),
          "the search marks the counted medicine and not the uncounted one");

    // --- 3. a counted medicine sells down -----------------------------------
    QJsonArray two;
    two.append(line(QStringLiteral("MED-1"), 2));
    const QJsonObject sold = postSale(dataDir, token, two, &error);
    const QJsonObject soldLine = sold.value(QStringLiteral("sale")).toObject()
                                     .value(QStringLiteral("lines")).toArray().at(0).toObject();
    check(sold.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && soldLine.value(QStringLiteral("tracked")).toBool()
              && soldLine.value(QStringLiteral("stock_remaining")).toInt() == 3,
          "the sale takes two off the shelf and says three are left",
          QStringLiteral("remaining %1")
              .arg(soldLine.value(QStringLiteral("stock_remaining")).toInt()));

    // --- 4. a counted medicine that cannot cover the line is refused --------
    const int beforeRefusal = saleCount(dataDir, token);
    QJsonArray four;
    four.append(line(QStringLiteral("MED-1"), 4));
    const QJsonObject shortSale = postSale(dataDir, token, four, &error);
    check(shortSale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && shortSale.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("out-of-stock")),
          "a sale for more than the shelf holds is refused",
          shortSale.value(QStringLiteral("reason")).toString());
    check(saleCount(dataDir, token) == beforeRefusal,
          "the refusal wrote no sale",
          QStringLiteral("count went from %1 to %2")
              .arg(beforeRefusal)
              .arg(saleCount(dataDir, token)));

    // --- 5. a passed date is never sold -------------------------------------
    receive(dataDir, token, QStringLiteral("MED-2"), 5, QStringLiteral("2026-12-01"), &error);
    QJsonArray expiredOne;
    expiredOne.append(line(QStringLiteral("MED-2"), 1));
    const QJsonObject expiredSale = postSale(dataDir, token, expiredOne, &error);
    check(expiredSale.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && expiredSale.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("stock-expired")),
          "a medicine whose only stock has expired is refused before the customer is charged",
          expiredSale.value(QStringLiteral("reason")).toString());

    // --- 6. the box that expires first leaves first -------------------------
    const QJsonObject lotA = receive(dataDir, token, QStringLiteral("MED-3"), 2,
                                     QStringLiteral("2027-06-30"), &error);
    const QJsonObject lotB = receive(dataDir, token, QStringLiteral("MED-3"), 2,
                                     QStringLiteral("2027-01-31"), &error);
    std::printf("     receive A: %s %s\n", qPrintable(lotA.value(QStringLiteral("status")).toString()),
                qPrintable(lotA.value(QStringLiteral("reason")).toString()));
    std::printf("     receive B: %s %s\n", qPrintable(lotB.value(QStringLiteral("status")).toString()),
                qPrintable(lotB.value(QStringLiteral("reason")).toString()));
    QJsonArray three;
    three.append(line(QStringLiteral("MED-3"), 3));
    const QJsonObject fefoSale = postSale(dataDir, token, three, &error);
    check(fefoSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "three units of a medicine with two dates sell",
          fefoSale.value(QStringLiteral("reason")).toString() + QStringLiteral(" / ") + error);
    const QVector<int> afterSale = lotQuantities(shelf(dataDir, token, QStringLiteral("MED-3"),
                                                       &error));
    // The shelf is ordered nearest expiry first, so the first lot is the box
    // that goes off soonest: it is emptied before the later one is touched.
    check(afterSale.size() == 2 && afterSale.at(0) == 0 && afterSale.at(1) == 1,
          "the box expiring first is the one that left: emptied, with 1 left of the later date",
          QStringLiteral("%1, %2")
              .arg(afterSale.value(0))
              .arg(afterSale.value(1)));

    // --- 7. a return goes back to the box it came from ----------------------
    const QString fefoSaleId = fefoSale.value(QStringLiteral("sale")).toObject()
                                   .value(QStringLiteral("sale_id")).toString();
    QJsonArray returnLines;
    QJsonObject returnLine;
    returnLine.insert(QStringLiteral("position"), 0);
    returnLine.insert(QStringLiteral("quantity"), 2);
    returnLines.append(returnLine);
    QJsonObject returnExtra;
    returnExtra.insert(QStringLiteral("sale_id"), fefoSaleId);
    returnExtra.insert(QStringLiteral("lines"), returnLines);
    returnExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    const QJsonObject returned =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnExtra, &error);
    check(returned.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "two units come back",
          returned.value(QStringLiteral("reason")).toString() + QStringLiteral(" / ") + error);
    const QVector<int> afterReturn = lotQuantities(shelf(dataDir, token,
                                                         QStringLiteral("MED-3"), &error));
    check(afterReturn.size() == 2 && afterReturn.at(0) == 2 && afterReturn.at(1) == 1,
          "they went back into the box they came out of, not the later one",
          QStringLiteral("%1, %2")
              .arg(afterReturn.value(0))
              .arg(afterReturn.value(1)));

    // --- 8. a void leaves the shelf as it found it --------------------------
    const int shelfBefore = shelf(dataDir, token, QStringLiteral("MED-1"), &error)
                                .value(QStringLiteral("on_hand")).toInt();
    QJsonArray oneMore;
    oneMore.append(line(QStringLiteral("MED-1"), 1));
    const QJsonObject toVoid = postSale(dataDir, token, oneMore, &error);
    const QString toVoidId = toVoid.value(QStringLiteral("sale")).toObject()
                                 .value(QStringLiteral("sale_id")).toString();
    const int shelfAfterSale = shelf(dataDir, token, QStringLiteral("MED-1"), &error)
                                   .value(QStringLiteral("on_hand")).toInt();
    QJsonObject voidExtra;
    voidExtra.insert(QStringLiteral("sale_id"), toVoidId);
    voidExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    exchange(dataDir, token, QStringLiteral("void_sale"), voidExtra, &error);
    const int shelfAfterVoid = shelf(dataDir, token, QStringLiteral("MED-1"), &error)
                                   .value(QStringLiteral("on_hand")).toInt();
    check(shelfAfterSale == shelfBefore - 1 && shelfAfterVoid == shelfBefore,
          "a void puts the unit back where it was",
          QStringLiteral("%1, %2, %3").arg(shelfBefore).arg(shelfAfterSale).arg(shelfAfterVoid));

    // --- 9. the summary tells the truth about the gap -----------------------
    const QJsonObject finalSummary = summary(dataDir, token, &error);
    check(finalSummary.value(QStringLiteral("catalogue_size")).toInt() == 3
              && finalSummary.value(QStringLiteral("tracked_medicines")).toInt() == 3
              && finalSummary.value(QStringLiteral("untracked_medicines")).toInt() == 0,
          "every medicine is counted now, and the summary says so",
          QStringLiteral("%1 tracked, %2 untracked")
              .arg(finalSummary.value(QStringLiteral("tracked_medicines")).toInt())
              .arg(finalSummary.value(QStringLiteral("untracked_medicines")).toInt()));
    check(finalSummary.value(QStringLiteral("expired_units")).toInt() == 5,
          "the five expired units are counted as expired, not as stock",
          QString::number(finalSummary.value(QStringLiteral("expired_units")).toInt()));
    check(finalSummary.value(QStringLiteral("out_of_stock")).toInt() == 1,
          "one counted medicine has nothing sellable left",
          QString::number(finalSummary.value(QStringLiteral("out_of_stock")).toInt()));
    check(finalSummary.value(QStringLiteral("expiring_lots")).toInt() == 2,
          "two lots fall inside the ninety-day warning window",
          QString::number(finalSummary.value(QStringLiteral("expiring_lots")).toInt()));

    service.kill();
    service.waitForFinished(5000);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
