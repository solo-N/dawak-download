// What the money did, tested as a stored record rather than as a screen.
//
// A sale carries a list of payments, because a customer can hand over part of
// the total in cash and put the rest on a card. This test checks that:
//
//   1. a sale paid entirely by card stores one card payment and no change;
//   2. a mixed sale stores two payments that come to the total exactly, and the
//      change belongs to the cash part alone - a card never gives change;
//   3. a sale with no payment named is still the exact-cash sale it always was;
//   4. every wrong payment is refused and writes nothing: a card that does not
//      match its own amount, parts that do not come to the total, an unknown
//      method, the same method twice, and a card above the total;
//   5. a database written before payments were a list still reads back with the
//      same numbers after the migration, and gains the one cash payment it
//      always had. That last one is the reason this file exists: the sales
//      recorded before the change are the evidence that the till works, and a
//      migration that rewrote them would destroy it.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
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

// The same three-medicine catalogue the sale test uses, so the arithmetic in
// the checks is arithmetic a reader can do in their head: 4500, 8750, 12000.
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

QJsonObject payment(const QString &method, int amount, int tendered)
{
    QJsonObject object;
    object.insert(QStringLiteral("method"), method);
    object.insert(QStringLiteral("amount_piasters"), amount);
    object.insert(QStringLiteral("tendered_piasters"), tendered);
    return object;
}

// The database as it was before payments were a list: one cash payment, stored
// in the three columns on the sale. Written by hand, because the point is to
// migrate a shape this build can no longer produce.
bool writeLegacyDatabase(const QString &dataDir, QString *error)
{
    QDir().mkpath(dataDir);
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                QStringLiteral("legacy-fixture"));
    db.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
    if (!db.open()) {
        *error = QStringLiteral("cannot create the old database: %1").arg(db.lastError().text());
        return false;
    }
    const QStringList statements = {
        QStringLiteral("CREATE TABLE schema_migrations (version INTEGER PRIMARY KEY,"
                       " applied_at TEXT NOT NULL)"),
        QStringLiteral("INSERT INTO schema_migrations VALUES (1, '2026-12-17T00:10:00')"),
        QStringLiteral("INSERT INTO schema_migrations VALUES (2, '2026-12-17T00:10:00')"),
        QStringLiteral("INSERT INTO schema_migrations VALUES (3, '2026-12-17T00:10:00')"),
        QStringLiteral("INSERT INTO schema_migrations VALUES (4, '2026-12-17T00:10:00')"),
        QStringLiteral("INSERT INTO schema_migrations VALUES (5, '2026-12-17T00:10:00')"),
        QStringLiteral("CREATE TABLE sales (sale_id TEXT PRIMARY KEY, branch TEXT NOT NULL,"
                       " number INTEGER NOT NULL, posted_at TEXT NOT NULL,"
                       " posted_day TEXT NOT NULL, line_count INTEGER NOT NULL,"
                       " unit_count INTEGER NOT NULL, total_piasters INTEGER NOT NULL,"
                       " currency TEXT NOT NULL, payment_method TEXT NOT NULL DEFAULT 'cash',"
                       " amount_received_piasters INTEGER NOT NULL DEFAULT 0,"
                       " change_piasters INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral("CREATE TABLE sale_lines (sale_id TEXT NOT NULL, position INTEGER NOT NULL,"
                       " medicine_id TEXT NOT NULL, name_ar TEXT NOT NULL, unit_ar TEXT,"
                       " unit_price_piasters INTEGER NOT NULL, quantity INTEGER NOT NULL,"
                       " line_total_piasters INTEGER NOT NULL, PRIMARY KEY (sale_id, position))"),
        // A sale from the night before the change: 162.00 in two lines, a 500.00
        // note handed over, 338.00 change.
        QStringLiteral("INSERT INTO sales VALUES ('sale-main-000001','main',1,"
                       "'2026-12-17T00:30:00','2026-12-17',2,3,16200,'EGP','cash',50000,33800)"),
        QStringLiteral("INSERT INTO sale_lines VALUES ('sale-main-000001',0,'MED-1',"
                       "'بانادول 500 مجم','قرص',4500,2,9000)"),
        QStringLiteral("INSERT INTO sale_lines VALUES ('sale-main-000001',1,'MED-9',"
                       "'فيتامين د','كبسولة',7200,1,7200)"),
    };
    for (const QString &sql : statements) {
        QSqlQuery query(db);
        if (!query.exec(sql)) {
            *error = QStringLiteral("cannot build the old database: %1 (%2)")
                         .arg(query.lastError().text(), sql.left(60));
            db.close();
            return false;
        }
    }
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(QStringLiteral("legacy-fixture"));
    return true;
}

int saleCount(const QString &dataDir, const QString &token)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
    QString error;
    const QJsonObject summary =
        exchange(dataDir, token, QStringLiteral("sale_summary"), extra, &error);
    return summary.value(QStringLiteral("sale_count")).toInt();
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
        std::fprintf(stderr, "usage: payment_test --service PATH --work DIR\n");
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

    // --- 1. card: the whole sale on one card, and no change -----------------
    QJsonArray cardLines;
    cardLines.append(line(QStringLiteral("MED-1"), 3)); // 13500
    cardLines.append(line(QStringLiteral("MED-2"), 2)); // 17500
    QJsonArray cardPayments;
    cardPayments.append(payment(QStringLiteral("card"), 31000, 31000));
    QJsonObject cardExtra;
    cardExtra.insert(QStringLiteral("lines"), cardLines);
    cardExtra.insert(QStringLiteral("payments"), cardPayments);
    const QJsonObject cardPosted =
        exchange(dataDir, token, QStringLiteral("post_sale"), cardExtra, &error);
    const QJsonObject cardSale = cardPosted.value(QStringLiteral("sale")).toObject();
    check(cardPosted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a sale paid by card posts", error);
    check(cardSale.value(QStringLiteral("payment_method")).toString() == QLatin1String("card")
              && cardSale.value(QStringLiteral("change_piasters")).toInt() == 0,
          "the sale records one card payment and no change",
          cardSale.value(QStringLiteral("payment_method")).toString());
    const QJsonArray cardRows = cardSale.value(QStringLiteral("payments")).toArray();
    check(cardRows.size() == 1
              && cardRows.at(0).toObject().value(QStringLiteral("method")).toString()
                     == QLatin1String("card")
              && cardRows.at(0).toObject().value(QStringLiteral("amount_piasters")).toInt() == 31000,
          "the payment row says what the card was charged",
          QString::number(cardRows.size()));

    // --- 2. mixed: part card, part cash, change from the cash only ----------
    QJsonArray mixedLines;
    mixedLines.append(line(QStringLiteral("MED-3"), 1)); // 12000
    QJsonArray mixedPayments;
    mixedPayments.append(payment(QStringLiteral("card"), 5000, 5000));
    mixedPayments.append(payment(QStringLiteral("cash"), 7000, 10000));
    QJsonObject mixedExtra;
    mixedExtra.insert(QStringLiteral("lines"), mixedLines);
    mixedExtra.insert(QStringLiteral("payments"), mixedPayments);
    const QJsonObject mixedPosted =
        exchange(dataDir, token, QStringLiteral("post_sale"), mixedExtra, &error);
    const QJsonObject mixedSale = mixedPosted.value(QStringLiteral("sale")).toObject();
    check(mixedPosted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a sale paid part on a card and part in cash posts", error);
    check(mixedSale.value(QStringLiteral("payment_method")).toString() == QLatin1String("mixed")
              && mixedSale.value(QStringLiteral("total_piasters")).toInt() == 12000
              && mixedSale.value(QStringLiteral("amount_received_piasters")).toInt() == 10000
              && mixedSale.value(QStringLiteral("change_piasters")).toInt() == 3000,
          "the change is the cash part's: 100.00 handed over against 70.00 in cash",
          QStringLiteral("received %1, change %2")
              .arg(mixedSale.value(QStringLiteral("amount_received_piasters")).toInt())
              .arg(mixedSale.value(QStringLiteral("change_piasters")).toInt()));
    const QJsonArray mixedRows = mixedSale.value(QStringLiteral("payments")).toArray();
    check(mixedRows.size() == 2
              && mixedRows.at(0).toObject().value(QStringLiteral("method")).toString()
                     == QLatin1String("card")
              && mixedRows.at(0).toObject().value(QStringLiteral("amount_piasters")).toInt() == 5000
              && mixedRows.at(1).toObject().value(QStringLiteral("method")).toString()
                     == QLatin1String("cash")
              && mixedRows.at(1).toObject().value(QStringLiteral("amount_piasters")).toInt() == 7000,
          "the two payments come to the total, and each says its own part",
          QString::number(mixedRows.size()));

    // The document reads back with the same two rows, because it is read from
    // the database and not from what the caller sent.
    QJsonObject getExtra;
    getExtra.insert(QStringLiteral("sale_id"),
                    mixedSale.value(QStringLiteral("sale_id")).toString());
    const QJsonObject reread =
        exchange(dataDir, token, QStringLiteral("get_sale"), getExtra, &error);
    check(reread.value(QStringLiteral("sale")).toObject()
              .value(QStringLiteral("payments")).toArray().size() == 2,
          "the payments read back from the database, not from the reply", error);

    // --- 3. no payment named is refused, not filled in as cash --------------
    // This used to write the sale as an exact-cash sale. That put money in the
    // day's takings that nobody handed over, so the sale is refused instead.
    QJsonArray plainLines;
    plainLines.append(line(QStringLiteral("MED-3"), 1));
    QJsonObject plainExtra;
    plainExtra.insert(QStringLiteral("lines"), plainLines);
    const QJsonObject plainPosted =
        exchange(dataDir, token, QStringLiteral("post_sale"), plainExtra, &error);
    check(plainPosted.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && plainPosted.value(QStringLiteral("reason")).toString()
                     == QLatin1String("empty-payment"),
          "a sale that names no payment is refused", plainPosted.value(QStringLiteral("reason")).toString());
    check(saleCount(dataDir, token) == 2, "and it wrote no sale",
          QString::number(saleCount(dataDir, token)));

    // --- 4. the refusals, and nothing written by any of them ---------------
    const int before = saleCount(dataDir, token);
    auto refused = [&](const QJsonArray &payments, const QString &reason, const QString &what) {
        QJsonArray refusedLines;
        refusedLines.append(line(QStringLiteral("MED-3"), 1));
        QJsonObject extra;
        extra.insert(QStringLiteral("lines"), refusedLines);
        extra.insert(QStringLiteral("payments"), payments);
        QString failure;
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("post_sale"), extra, &failure);
        const QString said = reply.value(QStringLiteral("reason")).toString();
        check(reply.value(QStringLiteral("status")).toString() == QLatin1String("refused")
                  && said.startsWith(reason),
              what, said);
    };

    QJsonArray cardOverTendered;
    cardOverTendered.append(payment(QStringLiteral("card"), 12000, 15000));
    refused(cardOverTendered, QStringLiteral("card-not-exact"),
            "a card handed more than it is charged is refused, because a card gives no change");

    QJsonArray shortSum;
    shortSum.append(payment(QStringLiteral("card"), 5000, 5000));
    shortSum.append(payment(QStringLiteral("cash"), 5000, 5000));
    refused(shortSum, QStringLiteral("payment-sum"),
            "payments that do not come to the total are refused");

    QJsonArray unknownMethod;
    unknownMethod.append(payment(QStringLiteral("voucher"), 12000, 12000));
    refused(unknownMethod, QStringLiteral("unsupported-payment"),
            "a payment method the till does not know is refused");

    QJsonArray twice;
    twice.append(payment(QStringLiteral("cash"), 6000, 6000));
    twice.append(payment(QStringLiteral("cash"), 6000, 6000));
    refused(twice, QStringLiteral("duplicate-payment"),
            "the same method twice is refused: one drawer is one cash payment");

    QJsonArray cardAboveTotal;
    cardAboveTotal.append(payment(QStringLiteral("card"), 13000, 13000));
    refused(cardAboveTotal, QStringLiteral("payment-over"),
            "a card for more than the sale is refused");

    QJsonArray cashShort;
    cashShort.append(payment(QStringLiteral("cash"), 12000, 11000));
    refused(cashShort, QStringLiteral("payment-short"),
            "cash below the part it is paying is refused");

    check(saleCount(dataDir, token) == before,
          "not one of the refusals wrote a sale",
          QStringLiteral("count went from %1 to %2").arg(before).arg(saleCount(dataDir, token)));

    service.kill();
    service.waitForFinished(5000);

    // --- 5. the sales from before the change still read the same ------------
    const QString legacyDir = QDir(workDir).filePath(QStringLiteral("legacy-data"));
    QDir(legacyDir).removeRecursively();
    QString legacyError;
    check(writeLegacyDatabase(legacyDir, &legacyError),
          "a database in the shape of the night before the change is written", legacyError);
    check(startService(&service, servicePath, legacyDir, QString(), &error),
          "the service opens that database and migrates it", error);
    QString legacyToken;
    QString legacyTokenError;
    check(dawak::shared::readToken(legacyDir, &legacyToken, &legacyTokenError),
          "the migrated database has a token like any other", legacyTokenError);
    QJsonObject legacyGet;
    legacyGet.insert(QStringLiteral("sale_id"), QStringLiteral("sale-main-000001"));
    const QJsonObject legacyReply =
        exchange(legacyDir, legacyToken, QStringLiteral("get_sale"), legacyGet, &error);
    const QJsonObject legacySale = legacyReply.value(QStringLiteral("sale")).toObject();
    check(legacyReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the old sale is still there after the migration", error);
    check(legacySale.value(QStringLiteral("total_piasters")).toInt() == 16200
              && legacySale.value(QStringLiteral("payment_method")).toString()
                     == QLatin1String("cash")
              && legacySale.value(QStringLiteral("amount_received_piasters")).toInt() == 50000
              && legacySale.value(QStringLiteral("change_piasters")).toInt() == 33800,
          "it reads back with every figure it had: 162.00 total, 500.00 received, 338.00 change",
          QStringLiteral("total %1, received %2, change %3")
              .arg(legacySale.value(QStringLiteral("total_piasters")).toInt())
              .arg(legacySale.value(QStringLiteral("amount_received_piasters")).toInt())
              .arg(legacySale.value(QStringLiteral("change_piasters")).toInt()));
    const QJsonArray legacyLines = legacySale.value(QStringLiteral("lines")).toArray();
    check(legacyLines.size() == 2
              && legacyLines.at(0).toObject().value(QStringLiteral("line_total_piasters")).toInt()
                     == 9000
              && legacyLines.at(1).toObject().value(QStringLiteral("line_total_piasters")).toInt()
                     == 7200,
          "its lines are untouched", QString::number(legacyLines.size()));
    const QJsonArray legacyPayments = legacySale.value(QStringLiteral("payments")).toArray();
    check(legacyPayments.size() == 1
              && legacyPayments.at(0).toObject().value(QStringLiteral("method")).toString()
                     == QLatin1String("cash")
              && legacyPayments.at(0).toObject().value(QStringLiteral("amount_piasters")).toInt()
                     == 16200
              && legacyPayments.at(0).toObject().value(QStringLiteral("tendered_piasters")).toInt()
                     == 50000
              && legacyPayments.at(0).toObject().value(QStringLiteral("change_piasters")).toInt()
                     == 33800,
          "and it gained the one cash payment it was always paid with",
          QString::number(legacyPayments.size()));

    // A second start must not double the backfilled row: the migration is a
    // thing that can run again without changing the record.
    service.kill();
    service.waitForFinished(5000);
    check(startService(&service, servicePath, legacyDir, QString(), &error),
          "the service opens the migrated database a second time", error);
    const QJsonObject twiceReply =
        exchange(legacyDir, legacyToken, QStringLiteral("get_sale"), legacyGet, &error);
    check(twiceReply.value(QStringLiteral("sale")).toObject()
              .value(QStringLiteral("payments")).toArray().size() == 1,
          "the backfilled payment is not written twice",
          QString::number(twiceReply.value(QStringLiteral("sale")).toObject()
                              .value(QStringLiteral("payments")).toArray().size()));
    service.kill();
    service.waitForFinished(5000);

    // --- The refund goes back the way the money came ----------------------
    // The legacy block above shut the service down; these checks need it up.
    check(startService(&service, servicePath, dataDir, QString(), &error),
          "the service is running again for the refund checks", error);
    // The shop takes cards, so a return on a card sale is refunded over the
    // terminal, and a return on a cash sale out of the drawer. On a mixed sale
    // the card is refunded first, up to what it was charged, because a card
    // cannot give back more than it took.
    QJsonArray refundLines;
    refundLines.append(line(QStringLiteral("MED-1"), 2)); // 9000
    QJsonArray refundPayments;
    refundPayments.append(payment(QStringLiteral("card"), 9000, 9000));
    QJsonObject refundExtra;
    refundExtra.insert(QStringLiteral("lines"), refundLines);
    refundExtra.insert(QStringLiteral("payments"), refundPayments);
    const QJsonObject refundPosted =
        exchange(dataDir, token, QStringLiteral("post_sale"), refundExtra, &error);
    const QJsonObject refundSale = refundPosted.value(QStringLiteral("sale")).toObject();
    check(refundPosted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a sale paid by card posts", error);

    QJsonArray returnLines;
    QJsonObject returnLine;
    returnLine.insert(QStringLiteral("position"), 0);
    returnLine.insert(QStringLiteral("quantity"), 1);
    returnLines.append(returnLine);
    QJsonObject returnExtra;
    returnExtra.insert(QStringLiteral("sale_id"),
                       refundSale.value(QStringLiteral("sale_id")).toString());
    returnExtra.insert(QStringLiteral("lines"), returnLines);
    returnExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    const QJsonObject returned =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnExtra, &error);
    check(returned.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "one line of the card sale comes back", error);
    const QJsonObject returnDocument = returned.value(QStringLiteral("return")).toObject();
    check(returnDocument.value(QStringLiteral("refund_card_piasters")).toInt() == 4500
              && returnDocument.value(QStringLiteral("refund_cash_piasters")).toInt() == 0,
          "a return on a card sale is refunded on the card, not out of the drawer",
          QStringLiteral("card %1, cash %2")
              .arg(returnDocument.value(QStringLiteral("refund_card_piasters")).toInt())
              .arg(returnDocument.value(QStringLiteral("refund_cash_piasters")).toInt()));
    check(returned.value(QStringLiteral("sale")).toObject()
                  .value(QStringLiteral("returned_on_card_piasters"))
                  .toInt()
              == 4500,
          "the sale now says how much of it has gone back on the card",
          QString::number(returned.value(QStringLiteral("sale")).toObject()
                              .value(QStringLiteral("returned_on_card_piasters"))
                              .toInt()));

    // A cash sale refunds in cash: the rule follows the money, not the shop.
    QJsonArray cashRefundLines;
    cashRefundLines.append(line(QStringLiteral("MED-1"), 1));
    QJsonArray cashRefundPayments;
    cashRefundPayments.append(payment(QStringLiteral("cash"), 4500, 5000));
    QJsonObject cashRefundExtra;
    cashRefundExtra.insert(QStringLiteral("lines"), cashRefundLines);
    cashRefundExtra.insert(QStringLiteral("payments"), cashRefundPayments);
    const QJsonObject cashSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), cashRefundExtra, &error)
            .value(QStringLiteral("sale"))
            .toObject();
    QJsonObject cashReturnExtra;
    cashReturnExtra.insert(QStringLiteral("sale_id"),
                           cashSale.value(QStringLiteral("sale_id")).toString());
    cashReturnExtra.insert(QStringLiteral("lines"), returnLines);
    cashReturnExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    const QJsonObject cashReturned =
        exchange(dataDir, token, QStringLiteral("return_sale"), cashReturnExtra, &error);
    const QJsonObject cashReturn = cashReturned.value(QStringLiteral("return")).toObject();
    check(cashReturned.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && cashReturn.value(QStringLiteral("refund_card_piasters")).toInt() == 0
              && cashReturn.value(QStringLiteral("refund_cash_piasters")).toInt() == 4500,
          "a return on a cash sale is refunded in cash",
          QStringLiteral("card %1, cash %2")
              .arg(cashReturn.value(QStringLiteral("refund_card_piasters")).toInt())
              .arg(cashReturn.value(QStringLiteral("refund_cash_piasters")).toInt()));

    // A mixed sale: the card part goes back on the card first, the rest in cash.
    QJsonArray mixedRefundLines;
    mixedRefundLines.append(line(QStringLiteral("MED-3"), 1)); // 12000
    QJsonArray mixedRefundPayments;
    mixedRefundPayments.append(payment(QStringLiteral("card"), 5000, 5000));
    mixedRefundPayments.append(payment(QStringLiteral("cash"), 7000, 7000));
    QJsonObject mixedRefundExtra;
    mixedRefundExtra.insert(QStringLiteral("lines"), mixedRefundLines);
    mixedRefundExtra.insert(QStringLiteral("payments"), mixedRefundPayments);
    const QJsonObject mixedRefundSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), mixedRefundExtra, &error)
            .value(QStringLiteral("sale"))
            .toObject();
    QJsonObject mixedReturnExtra;
    mixedReturnExtra.insert(QStringLiteral("sale_id"),
                            mixedRefundSale.value(QStringLiteral("sale_id")).toString());
    mixedReturnExtra.insert(QStringLiteral("lines"), returnLines);
    mixedReturnExtra.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    const QJsonObject mixedReturned =
        exchange(dataDir, token, QStringLiteral("return_sale"), mixedReturnExtra, &error);
    const QJsonObject mixedReturn = mixedReturned.value(QStringLiteral("return")).toObject();
    check(mixedReturned.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && mixedReturn.value(QStringLiteral("refund_card_piasters")).toInt() == 5000
              && mixedReturn.value(QStringLiteral("refund_cash_piasters")).toInt() == 7000,
          "a return on a mixed sale puts the card's part back on the card",
          QStringLiteral("card %1, cash %2")
              .arg(mixedReturn.value(QStringLiteral("refund_card_piasters")).toInt())
              .arg(mixedReturn.value(QStringLiteral("refund_cash_piasters")).toInt()));

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
