// What the shop owes each supplier, tested as a stored fact rather than a screen.
//
//   1. a supplier's balance is the opening balance plus every received order that
//      was left on account;
//   2. goods sent back reduce it by the value of the return, because the shop
//      never owed for what went back;
//   3. a payment reduces it, and paying more than is owed is refused;
//   4. the balances are listed biggest first with a total, and a supplier owed
//      nothing is not in the list;
//   5. a payment of nothing, an amount that is not a number and an unknown
//      supplier are refused and nothing is written.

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

int owedOf(const QString &dataDir, const QString &token, const QString &supplierId, QString *error)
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

QJsonObject pay(const QString &dataDir, const QString &token, const QString &supplierId,
                const QJsonValue &amount, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("supplier_id"), supplierId);
    extra.insert(QStringLiteral("amount_piasters"), amount);
    return exchange(dataDir, token, QStringLiteral("supplier_payment_save"), extra, error);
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
        std::fprintf(stderr, "usage: supplier_balance_test --service PATH --work DIR\n");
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

    auto addSupplier = [&dataDir, &token](const QString &name, int opening) {
        QJsonObject fields;
        fields.insert(QStringLiteral("name"), name);
        fields.insert(QStringLiteral("phone"), QStringLiteral("0403334455"));
        fields.insert(QStringLiteral("terms"), QStringLiteral("credit"));
        fields.insert(QStringLiteral("credit_days"), 30);
        fields.insert(QStringLiteral("opening_balance_piasters"), opening);
        QString failure;
        return exchange(dataDir, token, QStringLiteral("supplier_save"), fields, &failure)
            .value(QStringLiteral("supplier"))
            .toObject()
            .value(QStringLiteral("supplier_id"))
            .toString();
    };
    const QString nile = addSupplier(QStringLiteral("شركة النيل للأدوية"), 100000);
    const QString delta = addSupplier(QStringLiteral("شركة الدلتا"), 0);
    check(!nile.isEmpty() && !delta.isEmpty(), "two suppliers are saved");

    QJsonObject medicineFields;
    medicineFields.insert(QStringLiteral("name_ar"), QStringLiteral("بانادول"));
    medicineFields.insert(QStringLiteral("name_en"), QStringLiteral("PANADOL"));
    medicineFields.insert(QStringLiteral("price_piasters"), 4500);
    const QString medicine = exchange(dataDir, token, QStringLiteral("medicine_save"),
                                      medicineFields, &error)
                                 .value(QStringLiteral("medicine_id"))
                                 .toString();
    check(!medicine.isEmpty(), "a medicine is in the catalogue");

    // --- 1. an order on account --------------------------------------------
    QJsonArray lines;
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicine);
    line.insert(QStringLiteral("quantity"), 10);
    line.insert(QStringLiteral("unit_cost_piasters"), 3000);
    line.insert(QStringLiteral("batch"), QStringLiteral("PN-1"));
    line.insert(QStringLiteral("expiry"), QDate::currentDate().addDays(200).toString(Qt::ISODate));
    lines.append(line);
    QJsonObject order;
    order.insert(QStringLiteral("supplier_id"), nile);
    order.insert(QStringLiteral("lines"), lines);
    const QString purchaseId =
        exchange(dataDir, token, QStringLiteral("purchase_save"), order, &error)
            .value(QStringLiteral("purchase"))
            .toObject()
            .value(QStringLiteral("purchase_id"))
            .toString();
    QJsonObject receive;
    receive.insert(QStringLiteral("purchase_id"), purchaseId);
    exchange(dataDir, token, QStringLiteral("purchase_receive"), receive, &error);
    check(owedOf(dataDir, token, nile, &error) == 100000 + 30000,
          "the opening balance plus the order on account is 1,300.00",
          QString::number(owedOf(dataDir, token, nile, &error)));

    // --- 2. a return reduces it --------------------------------------------
    QJsonArray back;
    QJsonObject backLine;
    backLine.insert(QStringLiteral("medicine_id"), medicine);
    backLine.insert(QStringLiteral("quantity"), 4);
    back.append(backLine);
    QJsonObject returnRequest;
    returnRequest.insert(QStringLiteral("purchase_id"), purchaseId);
    returnRequest.insert(QStringLiteral("lines"), back);
    const QJsonObject returnReply =
        exchange(dataDir, token, QStringLiteral("purchase_return_save"), returnRequest, &error);
    check(returnReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "four units go back", returnReply.value(QStringLiteral("reason")).toString());
    check(owedOf(dataDir, token, nile, &error) == 100000 + 30000 - 4 * 3000,
          "the debt drops by what the return was worth, to 1,180.00",
          QString::number(owedOf(dataDir, token, nile, &error)));

    // --- 3. a payment reduces it -------------------------------------------
    const QJsonObject payment = pay(dataDir, token, nile, 80000, &error);
    check(payment.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "800.00 is paid to the supplier", payment.value(QStringLiteral("reason")).toString());
    check(owedOf(dataDir, token, nile, &error) == 118000 - 80000,
          "leaving 380.00 owed", QString::number(owedOf(dataDir, token, nile, &error)));
    const QJsonObject tooMuch = pay(dataDir, token, nile, 40000, &error);
    check(tooMuch.value(QStringLiteral("reason")).toString()
              == QStringLiteral("supplier-payment-too-much:40000:38000"),
          "paying 400.00 when 380.00 is owed is refused",
          tooMuch.value(QStringLiteral("reason")).toString());

    // --- 5. what is refused ------------------------------------------------
    const QJsonObject zero = pay(dataDir, token, nile, 0, &error);
    check(zero.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("supplier-payment-bad")),
          "a payment of nothing is refused", zero.value(QStringLiteral("reason")).toString());
    const QJsonObject notANumber = pay(dataDir, token, nile, QStringLiteral("كثير"), &error);
    check(notANumber.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("supplier-payment-bad")),
          "an amount that is not a number is refused",
          notANumber.value(QStringLiteral("reason")).toString());
    const QJsonObject unknown = pay(dataDir, token, QStringLiteral("no-such-supplier"), 100, &error);
    check(unknown.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("unknown-supplier")),
          "a payment to no supplier is refused", unknown.value(QStringLiteral("reason")).toString());
    check(owedOf(dataDir, token, nile, &error) == 38000,
          "and every refusal left the balance where it was");

    // --- 4. who is owed ----------------------------------------------------
    const QJsonObject balances =
        exchange(dataDir, token, QStringLiteral("supplier_balances"), QJsonObject(), &error);
    const QJsonArray owing = balances.value(QStringLiteral("suppliers")).toArray();
    check(owing.size() == 1, "only the supplier who is owed is listed",
          QString::number(owing.size()));
    check(balances.value(QStringLiteral("total_piasters")).toInt() == 38000,
          "the total owed to suppliers is 380.00",
          QString::number(balances.value(QStringLiteral("total_piasters")).toInt()));
    check(owing.at(0).toObject().value(QStringLiteral("returned_piasters")).toInt() == 12000,
          "the list says what was returned against the debt",
          QString::number(owing.at(0).toObject().value(QStringLiteral("returned_piasters")).toInt()));
    check(owing.at(0).toObject().value(QStringLiteral("paid_since_piasters")).toInt() == 80000,
          "and what has been paid since",
          QString::number(owing.at(0).toObject().value(QStringLiteral("paid_since_piasters")).toInt()));

    service.terminate();
    service.waitForFinished(5000);

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
