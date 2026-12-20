// The rest of the hostile review's list, as facts about the database.
//
//   A medicine whose price nobody wrote down must not be sold at nothing, and a
//   total too large for the program to hold must be refused rather than wrapped.
//
//   A stock count applied twice must move the shelf once. A count that cannot
//   be written must not be reported as written.
//
//   A backup that was written is not a backup that is complete: the copy is
//   counted against the database before it is offered as one.
//
//   The schema and the row that says which schema it is land together, and
//   every migration has its row - a database that says version 28 while missing
//   a table from version 9 is a database nothing can repair.
//
//   A receipt printed is printed: the fact lives in the sale, so a restart
//   between the paper jam and the reprint does not make the second slip look
//   like the first.
#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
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
        // No price at all: the shop has not written one down yet.
        QStringLiteral("MED-NOPRICE,دواء بلا سعر,Unpriced medicine,,Pharco,other,oral,,"
                       ",,2026-12-01,1,قرص,tablet,1,,,"),
        // A price large enough that a thousand of them do not fit in an int.
        QStringLiteral("MED-BIG,دواء غالي,Expensive medicine,,Pharco,other,oral,,"
                       "1500000000,label,2026-12-01,1,قرص,tablet,1,,,"),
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
    *error = QStringLiteral("the service never reported listening");
    return false;
}

QJsonObject saleRequest(const QJsonArray &lines, int priceForPayment)
{
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("amount_piasters"), priceForPayment);
    payment.insert(QStringLiteral("tendered_piasters"), priceForPayment);
    QJsonArray payments;
    payments.append(payment);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    extra.insert(QStringLiteral("branch"), QStringLiteral("main"));
    extra.insert(QStringLiteral("payments"), payments);
    return extra;
}

QJsonObject saleRequest(const QString &medicineId, int quantity, int priceForPayment)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    QJsonArray lines;
    lines.append(line);
    return saleRequest(lines, priceForPayment);
}

qint64 scalar(const QString &dataDir, const QString &sql)
{
    qint64 value = -1;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("integrity-read"));
        db.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
        if (db.open()) {
            QSqlQuery query(db);
            if (query.exec(sql) && query.next())
                value = query.value(0).toLongLong();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(QStringLiteral("integrity-read"));
    return value;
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
        std::fprintf(stderr, "usage: integrity_test --service PATH --work DIR\n");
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
    check(startService(&service, servicePath, dataDir, fixture, &error), "the service starts", error);
    QString token;
    check(dawak::shared::readToken(dataDir, &token, &error), "the token is readable", error);

    // --- the schema and its record -----------------------------------------
    const qint64 versions = scalar(dataDir, QStringLiteral("SELECT COUNT(*) FROM schema_migrations"));
    const qint64 newest = scalar(dataDir, QStringLiteral("SELECT MAX(version) FROM schema_migrations"));
    check(newest == 29, "the newest migration is recorded", QString::number(newest));
    check(versions == 29, "every migration from 1 to 29 has its row",
          QStringLiteral("%1 rows").arg(versions));
    const qint64 gaps = scalar(
        dataDir,
        QStringLiteral("WITH RECURSIVE n(v) AS (SELECT 1 UNION ALL SELECT v+1 FROM n WHERE v < 29)"
                       " SELECT COUNT(*) FROM n WHERE v NOT IN (SELECT version FROM schema_migrations)"));
    check(gaps == 0, "and none of them is missing", QStringLiteral("%1 missing").arg(gaps));
    check(scalar(dataDir, QStringLiteral("SELECT COUNT(*) FROM pragma_table_info('sales')"
                                         " WHERE name = 'receipt_printed_at'")) == 1,
          "a sale can carry the time its receipt was printed");

    // --- a price nobody wrote down is not a price of nothing ---------------
    // Sold beside a priced medicine, so the sale has a total and the old
    // service posted it: the priced box paid for the unpriced one, which went
    // out of the shop for nothing.
    QJsonArray mixed;
    QJsonObject priced;
    priced.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-1"));
    priced.insert(QStringLiteral("quantity"), 1);
    QJsonObject unpriced;
    unpriced.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-NOPRICE"));
    unpriced.insert(QStringLiteral("quantity"), 1);
    mixed.append(priced);
    mixed.append(unpriced);
    const QJsonObject freeSale =
        exchange(dataDir, token, QStringLiteral("post_sale"), saleRequest(mixed, 4500), &error);
    check(freeSale.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "a medicine with no price is not sold at nothing",
          freeSale.value(QStringLiteral("status")).toString());
    check(freeSale.value(QStringLiteral("reason")).toString()
              == QLatin1String("price-unknown:MED-NOPRICE"),
          "and the refusal names the medicine", freeSale.value(QStringLiteral("reason")).toString());
    check(scalar(dataDir, QStringLiteral("SELECT COUNT(*) FROM sales")) == 0,
          "nothing was written for it");

    // --- a total the program cannot hold is refused -------------------------
    const QJsonObject bigSale =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("MED-BIG"), 4, 0), &error);
    check(bigSale.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "a total too large to hold is refused, not wrapped",
          bigSale.value(QStringLiteral("status")).toString());
    check(bigSale.value(QStringLiteral("reason")).toString().startsWith(
              QStringLiteral("sale-total-too-large")),
          "and it says so", bigSale.value(QStringLiteral("reason")).toString());
    check(scalar(dataDir, QStringLiteral("SELECT COUNT(*) FROM sales")) == 0,
          "and no sale was written at a wrapped price");

    // --- one real sale, to have something to count --------------------------
    const QJsonObject goodSale =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("MED-1"), 2, 9000), &error);
    check(goodSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "an ordinary sale still posts", error);
    const QString saleId = goodSale.value(QStringLiteral("sale")).toObject()
                               .value(QStringLiteral("sale_id")).toString();

    // --- a stock count applied twice moves the shelf once -------------------
    QJsonObject countLine;
    countLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-1"));
    countLine.insert(QStringLiteral("counted_quantity"), 10);
    QJsonArray countLines;
    countLines.append(countLine);
    QJsonObject countRequest;
    countRequest.insert(QStringLiteral("lines"), countLines);
    countRequest.insert(QStringLiteral("note"), QStringLiteral("test count"));
    const QJsonObject firstCount =
        exchange(dataDir, token, QStringLiteral("stock_take_save"), countRequest, &error);
    check(firstCount.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a count is saved", error);
    const qint64 shelfAfterFirst =
        scalar(dataDir, QStringLiteral("SELECT COALESCE(SUM(quantity),0) FROM stock_lots"
                                       " WHERE medicine_id = 'MED-1'"));
    check(shelfAfterFirst == 10, "the shelf holds what was counted",
          QString::number(shelfAfterFirst));
    const QJsonObject secondCount =
        exchange(dataDir, token, QStringLiteral("stock_take_save"), countRequest, &error);
    const qint64 shelfAfterSecond =
        scalar(dataDir, QStringLiteral("SELECT COALESCE(SUM(quantity),0) FROM stock_lots"
                                       " WHERE medicine_id = 'MED-1'"));
    const qint64 secondDifference =
        secondCount.value(QStringLiteral("take"))
            .toObject()
            .value(QStringLiteral("difference_units"))
            .toInt(-999);
    check(shelfAfterSecond == 10, "counting the same shelf again does not move it",
          QString::number(shelfAfterSecond));
    check(secondDifference == 0, "and the second count is recorded as a difference of nothing",
          QString::number(secondDifference));

    // --- a backup is counted against the database it came from -------------
    const QJsonObject backup =
        exchange(dataDir, token, QStringLiteral("backup_create"), QJsonObject(), &error);
    const QString backupPath = backup.value(QStringLiteral("path")).toString();
    check(backup.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a backup is made", error);
    check(backup.value(QStringLiteral("verified")).toBool(),
          "and it says it was counted, not only written");
    check(QFileInfo::exists(backupPath), "the file is there", backupPath);
    const QJsonObject counts = backup.value(QStringLiteral("counts")).toObject();
    const qint64 liveSales = scalar(dataDir, QStringLiteral("SELECT COUNT(*) FROM sales"));
    check(counts.value(QStringLiteral("sales")).toInt(-1) == int(liveSales),
          "the copy holds as many sales as the database",
          QStringLiteral("%1 in the copy, %2 live")
              .arg(counts.value(QStringLiteral("sales")).toInt(-1))
              .arg(liveSales));
    check(counts.value(QStringLiteral("medicines")).toInt(-1) == 3,
          "and every medicine",
          QString::number(counts.value(QStringLiteral("medicines")).toInt(-1)));

    // --- a printed receipt is a fact about the sale ------------------------
    QJsonObject printRequest;
    printRequest.insert(QStringLiteral("sale_id"), saleId);
    const QJsonObject printed =
        exchange(dataDir, token, QStringLiteral("receipt_mark_printed"), printRequest, &error);
    check(printed.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "printing is recorded on the sale", error);
    check(!printed.value(QStringLiteral("already_printed")).toBool(),
          "the first print is not a reprint");
    const QJsonObject printedAgain =
        exchange(dataDir, token, QStringLiteral("receipt_mark_printed"), printRequest, &error);
    check(printedAgain.value(QStringLiteral("already_printed")).toBool(),
          "the second print is a reprint");

    service.terminate();
    service.waitForFinished(5000);

    // --- and the fact outlives the program --------------------------------
    QProcess restarted;
    check(startService(&restarted, servicePath, dataDir, QString(), &error),
          "the service starts again over the same folder", error);
    QString newToken;
    check(dawak::shared::readToken(dataDir, &newToken, &error), "the token is readable again",
          error);
    const QJsonObject afterRestart =
        exchange(dataDir, newToken, QStringLiteral("receipt_mark_printed"), printRequest, &error);
    check(afterRestart.value(QStringLiteral("already_printed")).toBool(),
          "and a restart does not make the first receipt printed again",
          afterRestart.value(QStringLiteral("already_printed")).toString());
    restarted.kill();
    restarted.waitForFinished(5000);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
