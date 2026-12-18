// What a customer owes, tested as a stored fact rather than a screen.
//
//   1. a charge puts an amount on the customer's account and a payment takes it
//      off, and the balance is the charges less the payments;
//   2. the balance is worked out from the entries, so the entries are returned
//      with it and the shop can see what makes the number;
//   3. a payment larger than what is owed is refused, because paying more than
//      is owed is not a balance this program can mean;
//   4. a kind that is neither a charge nor a payment, an amount of zero, and an
//      unknown customer are all refused and nothing is written;
//   5. the customers who owe are listed biggest first with a total, which is the
//      figure the dashboard could not state before.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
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

QJsonObject entry(const QString &dataDir, const QString &token, const QString &customerId,
                  const QString &kind, const QJsonValue &amount, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("customer_id"), customerId);
    extra.insert(QStringLiteral("kind"), kind);
    extra.insert(QStringLiteral("amount_piasters"), amount);
    return exchange(dataDir, token, QStringLiteral("customer_entry_save"), extra, error);
}

QJsonObject customerOf(const QString &dataDir, const QString &token, const QString &customerId,
                       QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("customer_id"), customerId);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("customer_get"), extra, error);
    return reply.value(QStringLiteral("customer")).toObject();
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
        std::fprintf(stderr, "usage: customer_credit_test --service PATH --work DIR\n");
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

    QJsonObject fields;
    fields.insert(QStringLiteral("name"), QStringLiteral("أم محمد"));
    fields.insert(QStringLiteral("phone"), QStringLiteral("01000000001"));
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("customer_save"), fields, &error);
    const QString customerId =
        saved.value(QStringLiteral("customer")).toObject().value(QStringLiteral("customer_id")).toString();
    check(!customerId.isEmpty(), "a customer is saved", error);
    check(customerOf(dataDir, token, customerId, &error)
              .value(QStringLiteral("owed_piasters"))
              .toInt()
              == 0,
          "a new customer owes nothing");

    // --- 1. a charge and a payment -----------------------------------------
    const QJsonObject charge = entry(dataDir, token, customerId, QStringLiteral("charge"), 5000,
                                     &error);
    check(charge.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "50.00 goes on the account", charge.value(QStringLiteral("reason")).toString());
    check(charge.value(QStringLiteral("entry"))
              .toObject()
              .value(QStringLiteral("owed_piasters"))
              .toInt()
              == 5000,
          "and the balance is 50.00");
    entry(dataDir, token, customerId, QStringLiteral("charge"), 2500, &error);
    check(customerOf(dataDir, token, customerId, &error)
              .value(QStringLiteral("owed_piasters"))
              .toInt()
              == 7500,
          "a second charge of 25.00 makes it 75.00");
    const QJsonObject payment = entry(dataDir, token, customerId, QStringLiteral("payment"), 3000,
                                      &error);
    check(payment.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "30.00 paid off the account", payment.value(QStringLiteral("reason")).toString());
    check(customerOf(dataDir, token, customerId, &error)
              .value(QStringLiteral("owed_piasters"))
              .toInt()
              == 4500,
          "leaves 45.00 owed");

    // --- 2. the entries behind the balance ----------------------------------
    const QJsonObject customer = customerOf(dataDir, token, customerId, &error);
    const QJsonArray ledger = customer.value(QStringLiteral("ledger")).toArray();
    check(ledger.size() == 3, "three entries are returned with the balance",
          QString::number(ledger.size()));
    check(ledger.at(0).toObject().value(QStringLiteral("kind")).toString()
              == QLatin1String("payment"),
          "newest first, so the payment is at the top",
          ledger.at(0).toObject().value(QStringLiteral("kind")).toString());

    // --- 3. paying more than is owed ---------------------------------------
    const QJsonObject tooMuch = entry(dataDir, token, customerId, QStringLiteral("payment"), 5000,
                                      &error);
    check(tooMuch.value(QStringLiteral("reason")).toString()
              == QStringLiteral("ledger-payment-too-much:5000:4500"),
          "paying 50.00 when 45.00 is owed is refused",
          tooMuch.value(QStringLiteral("reason")).toString());

    // --- 4. what is refused ------------------------------------------------
    const QJsonObject badKind = entry(dataDir, token, customerId, QStringLiteral("gift"), 1000,
                                      &error);
    check(badKind.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("ledger-kind-bad")),
          "an entry that is neither a charge nor a payment is refused",
          badKind.value(QStringLiteral("reason")).toString());
    const QJsonObject zero = entry(dataDir, token, customerId, QStringLiteral("charge"), 0, &error);
    check(zero.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("ledger-amount-bad")),
          "a charge of nothing is refused", zero.value(QStringLiteral("reason")).toString());
    const QJsonObject notANumber = entry(dataDir, token, customerId, QStringLiteral("charge"),
                                         QStringLiteral("كثير"), &error);
    check(notANumber.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("ledger-amount-bad")),
          "an amount that is not a number is refused",
          notANumber.value(QStringLiteral("reason")).toString());
    const QJsonObject unknown = entry(dataDir, token, QStringLiteral("no-such-customer"),
                                      QStringLiteral("charge"), 1000, &error);
    check(unknown.value(QStringLiteral("reason")).toString().startsWith(
              QLatin1String("unknown-customer")),
          "a charge to no customer is refused", unknown.value(QStringLiteral("reason")).toString());
    check(customerOf(dataDir, token, customerId, &error)
              .value(QStringLiteral("owed_piasters"))
              .toInt()
              == 4500,
          "and every refusal left the balance where it was");

    // --- 5. who owes ------------------------------------------------------
    QJsonObject otherFields;
    otherFields.insert(QStringLiteral("name"), QStringLiteral("أبو يوسف"));
    otherFields.insert(QStringLiteral("phone"), QStringLiteral("01000000002"));
    const QString otherId = exchange(dataDir, token, QStringLiteral("customer_save"), otherFields,
                                     &error)
                                .value(QStringLiteral("customer"))
                                .toObject()
                                .value(QStringLiteral("customer_id"))
                                .toString();
    entry(dataDir, token, otherId, QStringLiteral("charge"), 9000, &error);
    const QJsonObject list =
        exchange(dataDir, token, QStringLiteral("customer_credit_list"), QJsonObject(), &error);
    const QJsonArray owing = list.value(QStringLiteral("customers")).toArray();
    check(owing.size() == 2, "two customers owe the shop",
          QString::number(owing.size()));
    check(owing.at(0).toObject().value(QStringLiteral("customer_id")).toString() == otherId,
          "biggest debt first");
    check(list.value(QStringLiteral("total_piasters")).toInt() == 13500,
          "the total owed is 135.00",
          QString::number(list.value(QStringLiteral("total_piasters")).toInt()));

    service.terminate();
    service.waitForFinished(5000);

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
