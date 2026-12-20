// One attempt, counted once.
//
// A request can reach the service twice without anyone meaning it: the window
// gives up on an answer that was on its way, the cashier presses the button
// again, the connection drops after the write landed. A sale counted twice is
// a medicine sold twice, a receipt number used twice and a drawer that does not
// match the money in it.
//
// The window sends a key with every attempt it makes at a money action, and
// the service answers the second arrival of a key with the first answer instead
// of doing the work again. This test drives the real service with the same key
// twice and counts what the database holds.
//
// The hard case is the attempt that died in the middle: the key is claimed and
// there is no answer. That must come back as unfinished, never as a repeat of
// the work, because repeating it is the double sale this exists to prevent.
#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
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
        QStringLiteral("MED-2,أموكسيسيلين 250 مجم,Amoxicillin 250mg,Amoxicillin,EIPICO,"
                       "antibiotic,oral,,8750,label,2026-12-01,1,كبسولة,capsule,1,,,"),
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
    service->setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir,
                           QStringLiteral("--import-catalogue"), importPath});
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
            && log.contains(QStringLiteral("catalogue import:")))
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

QJsonObject line(const QString &medicineId, int quantity)
{
    QJsonObject object;
    object.insert(QStringLiteral("medicine_id"), medicineId);
    object.insert(QStringLiteral("quantity"), quantity);
    return object;
}

QJsonObject saleRequest(const QString &requestKey, const QJsonArray &lines)
{
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("amount_piasters"), 4500);
    payment.insert(QStringLiteral("tendered_piasters"), 4500);
    QJsonArray payments;
    payments.append(payment);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    extra.insert(QStringLiteral("branch"), QStringLiteral("main"));
    extra.insert(QStringLiteral("payments"), payments);
    if (!requestKey.isEmpty())
        extra.insert(QStringLiteral("request_key"), requestKey);
    return extra;
}

qint64 countRows(const QString &dataDir, const QString &table)
{
    qint64 count = -1;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("idempotency-count"));
        db.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
        if (db.open()) {
            QSqlQuery query(db);
            if (query.exec(QStringLiteral("SELECT COUNT(*) FROM %1").arg(table)) && query.next())
                count = query.value(0).toLongLong();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(QStringLiteral("idempotency-count"));
    return count;
}

void execSql(const QString &dataDir, const QString &sql, QString *error)
{
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("idempotency-write"));
        db.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
        if (db.open()) {
            QSqlQuery query(db);
            if (!query.exec(sql))
                *error = query.lastError().text();
            db.close();
        } else {
            *error = db.lastError().text();
        }
    }
    QSqlDatabase::removeDatabase(QStringLiteral("idempotency-write"));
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
        std::fprintf(stderr, "usage: idempotency_test --service PATH --work DIR\n");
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

    QJsonArray oneLine;
    oneLine.append(line(QStringLiteral("MED-1"), 1));

    // --- the same attempt, twice -------------------------------------------
    const QJsonObject first =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-1"), oneLine), &error);
    const QString firstId = first.value(QStringLiteral("sale")).toObject()
                                .value(QStringLiteral("sale_id")).toString();
    check(first.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && !firstId.isEmpty(),
          "a sale with a key posts", error);

    const QJsonObject second =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-1"), oneLine), &error);
    const QString secondId = second.value(QStringLiteral("sale")).toObject()
                                 .value(QStringLiteral("sale_id")).toString();
    check(second.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the same attempt arriving again is answered, not refused", error);
    check(secondId == firstId, "and it is the same sale, not a second one",
          QStringLiteral("%1 then %2").arg(firstId, secondId));
    check(second.value(QStringLiteral("replayed")).toBool(),
          "the answer says it came from the first attempt");
    check(countRows(dataDir, QStringLiteral("sales")) == 1,
          "the database holds one sale, not two",
          QString::number(countRows(dataDir, QStringLiteral("sales"))));

    // --- a different attempt is a different sale ---------------------------
    const QJsonObject third =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-2"), oneLine), &error);
    const QString thirdId = third.value(QStringLiteral("sale")).toObject()
                                .value(QStringLiteral("sale_id")).toString();
    check(thirdId != firstId && !thirdId.isEmpty(),
          "a new attempt with its own key is a new sale", thirdId);
    check(countRows(dataDir, QStringLiteral("sales")) == 2, "and the shop has two sales");

    // --- a refusal gives the key back --------------------------------------
    // Nothing was written, so the attempt may be made again with the same key.
    // Without this a cashier whose sale was refused could never retry it.
    QJsonArray impossible;
    impossible.append(line(QStringLiteral("MED-NOT-IN-THE-CATALOGUE"), 1));
    const QJsonObject refused =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-3"), impossible), &error);
    check(refused.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "a sale of something not in the catalogue is refused",
          refused.value(QStringLiteral("status")).toString());
    const QJsonObject retried =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-3"), oneLine), &error);
    check(retried.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the same key may be used again once the refusal wrote nothing", error);
    check(!retried.value(QStringLiteral("replayed")).toBool(),
          "and the retry is the sale itself, not the refusal repeated");
    check(countRows(dataDir, QStringLiteral("sales")) == 3, "the shop has three sales");

    // --- the attempt that died in the middle -------------------------------
    // A claim with no answer is what a service killed mid-write leaves behind.
    // It must be answered as unfinished: doing the work again is the double
    // sale, and asking a person to look is the cheap way out.
    QString claimError;
    execSql(dataDir,
            QStringLiteral("INSERT INTO request_keys(request_key, command, claimed_at)"
                           " VALUES('attempt-4', 'post_sale', '2026-12-20T12:00:00')"),
            &claimError);
    check(claimError.isEmpty(), "an unfinished attempt is put in the record", claimError);
    const QJsonObject unfinished =
        exchange(dataDir, token, QStringLiteral("post_sale"),
                 saleRequest(QStringLiteral("attempt-4"), oneLine), &error);
    check(unfinished.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "an attempt that never finished is not done again",
          unfinished.value(QStringLiteral("status")).toString());
    check(unfinished.value(QStringLiteral("reason")).toString()
              == QLatin1String("unfinished-attempt"),
          "and it says why", unfinished.value(QStringLiteral("reason")).toString());
    check(countRows(dataDir, QStringLiteral("sales")) == 3,
          "no fourth sale was written behind it",
          QString::number(countRows(dataDir, QStringLiteral("sales"))));

    // --- a return is counted once too --------------------------------------
    QJsonArray returnLines;
    QJsonObject returnLine;
    returnLine.insert(QStringLiteral("position"), 0);
    returnLine.insert(QStringLiteral("quantity"), 1);
    returnLines.append(returnLine);
    QJsonObject returnRequest;
    returnRequest.insert(QStringLiteral("sale_id"), firstId);
    returnRequest.insert(QStringLiteral("lines"), returnLines);
    returnRequest.insert(QStringLiteral("reason_code"), QStringLiteral("wrong-item"));
    returnRequest.insert(QStringLiteral("reason"), QString());
    returnRequest.insert(QStringLiteral("request_key"), QStringLiteral("return-1"));
    const QJsonObject returned =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnRequest, &error);
    check(returned.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a return posts", error);
    const QJsonObject returnedAgain =
        exchange(dataDir, token, QStringLiteral("return_sale"), returnRequest, &error);
    check(returnedAgain.value(QStringLiteral("replayed")).toBool(),
          "the same return arriving twice is answered from the first");
    check(countRows(dataDir, QStringLiteral("sale_returns")) == 1,
          "and the shop has one return, not two",
          QString::number(countRows(dataDir, QStringLiteral("sale_returns"))));

    service.kill();
    service.waitForFinished(5000);

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
