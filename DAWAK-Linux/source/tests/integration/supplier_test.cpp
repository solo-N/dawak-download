// The supplier book, tested as records rather than as a screen.
//
//   1. a supplier is saved with a name, a phone, how they sell and what the
//      pharmacy already owed them;
//   2. a supplier with no name is refused - the name is what the shop looks for;
//   3. a supplier on account with no days is refused, and a cash supplier's
//      days are zero whatever was typed;
//   4. the list finds them by name and by phone;
//   5. what is owed is the opening balance plus nothing, because nothing has
//      been received from them yet - the balance is read, not typed;
//   6. editing a supplier keeps the same record;
//   7. a negative opening balance is refused.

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

QJsonObject supplierFields(const QString &name, const QString &phone, const QString &terms,
                           int creditDays, int openingPiasters)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name"), name);
    fields.insert(QStringLiteral("phone"), phone);
    fields.insert(QStringLiteral("address"), QStringLiteral("شارع الجيش، طنطا"));
    fields.insert(QStringLiteral("terms"), terms);
    fields.insert(QStringLiteral("credit_days"), creditDays);
    fields.insert(QStringLiteral("opening_balance_piasters"), openingPiasters);
    fields.insert(QStringLiteral("notes"), QStringLiteral("تسليم كل يوم ثلاثاء"));
    return fields;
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
        std::fprintf(stderr, "usage: supplier_test --service PATH --work DIR\n");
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

    // --- 1. a supplier is saved ---------------------------------------------
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("supplier_save"),
                 supplierFields(QStringLiteral("شركة النيل للأدوية"), QStringLiteral("0403334455"),
                                QStringLiteral("credit"), 30, 125000),
                 &error);
    const QJsonObject supplier = saved.value(QStringLiteral("supplier")).toObject();
    const QString supplierId = supplier.value(QStringLiteral("supplier_id")).toString();
    check(saved.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && !supplierId.isEmpty(),
          "a supplier is saved with a name, a phone, terms and an opening balance", error);
    check(supplier.value(QStringLiteral("terms")).toString() == QStringLiteral("credit")
              && supplier.value(QStringLiteral("credit_days")).toInt() == 30
              && supplier.value(QStringLiteral("opening_balance_piasters")).toInt() == 125000,
          "it reads back with what was typed",
          supplier.value(QStringLiteral("terms")).toString());

    // --- 2. a name is required ----------------------------------------------
    const QJsonObject nameless =
        exchange(dataDir, token, QStringLiteral("supplier_save"),
                 supplierFields(QString(), QStringLiteral("0403334455"), QStringLiteral("cash"), 0, 0),
                 &error);
    check(nameless.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && nameless.value(QStringLiteral("reason")).toString()
                     == QStringLiteral("supplier-name-required"),
          "a supplier with no name is refused",
          nameless.value(QStringLiteral("reason")).toString());

    // --- 3. terms that do not hold together ---------------------------------
    const QJsonObject noDays =
        exchange(dataDir, token, QStringLiteral("supplier_save"),
                 supplierFields(QStringLiteral("مورد آجل"), QString(), QStringLiteral("credit"), 0, 0),
                 &error);
    check(noDays.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && noDays.value(QStringLiteral("reason")).toString()
                     == QStringLiteral("supplier-credit-days-required"),
          "a supplier on account with no days is refused",
          noDays.value(QStringLiteral("reason")).toString());
    const QJsonObject cashWithDays =
        exchange(dataDir, token, QStringLiteral("supplier_save"),
                 supplierFields(QStringLiteral("مورد نقدي"), QStringLiteral("01000000000"),
                                QStringLiteral("cash"), 45, 0),
                 &error);
    check(cashWithDays.value(QStringLiteral("supplier")).toObject()
                  .value(QStringLiteral("credit_days")).toInt() == 0,
          "a cash supplier keeps no credit days whatever was sent",
          cashWithDays.value(QStringLiteral("supplier")).toObject()
              .value(QStringLiteral("credit_days")).toString());

    // --- 4. the list finds by name and by phone ------------------------------
    QJsonObject byName;
    byName.insert(QStringLiteral("query"), QStringLiteral("النيل"));
    const QJsonArray named = exchange(dataDir, token, QStringLiteral("supplier_list"), byName, &error)
                                 .value(QStringLiteral("suppliers"))
                                 .toArray();
    check(named.size() == 1
              && named.at(0).toObject().value(QStringLiteral("supplier_id")).toString()
                     == supplierId,
          "the list finds a supplier by name", QString::number(named.size()));
    QJsonObject byPhone;
    byPhone.insert(QStringLiteral("query"), QStringLiteral("0403334455"));
    const QJsonArray phoned =
        exchange(dataDir, token, QStringLiteral("supplier_list"), byPhone, &error)
            .value(QStringLiteral("suppliers"))
            .toArray();
    check(phoned.size() == 1, "the list finds a supplier by phone", QString::number(phoned.size()));
    const QJsonArray all = exchange(dataDir, token, QStringLiteral("supplier_list"),
                                    QJsonObject(), &error)
                               .value(QStringLiteral("suppliers"))
                               .toArray();
    // Two records made it in: the one on account, and the cash one whose days
    // were dropped. The refusals above wrote nothing.
    check(all.size() == 2, "an empty search lists every supplier", QString::number(all.size()));

    // --- 5. what is owed is read, not typed ---------------------------------
    QJsonObject getExtra;
    getExtra.insert(QStringLiteral("supplier_id"), supplierId);
    const QJsonObject fetched =
        exchange(dataDir, token, QStringLiteral("supplier_get"), getExtra, &error)
            .value(QStringLiteral("supplier"))
            .toObject();
    check(fetched.value(QStringLiteral("owed_piasters")).toInt() == 125000
              && fetched.value(QStringLiteral("purchase_count")).toInt() == 0,
          "with nothing received, what is owed is the opening balance and no purchases",
          QString::number(fetched.value(QStringLiteral("owed_piasters")).toInt()));

    // --- 6. editing keeps the same record -----------------------------------
    QJsonObject edit = supplierFields(QStringLiteral("شركة النيل للأدوية"), QStringLiteral("0403334455"),
                                      QStringLiteral("credit"), 45, 100000);
    edit.insert(QStringLiteral("supplier_id"), supplierId);
    const QJsonObject edited = exchange(dataDir, token, QStringLiteral("supplier_save"), edit, &error);
    const QJsonArray afterEdit = exchange(dataDir, token, QStringLiteral("supplier_list"),
                                          QJsonObject(), &error)
                                     .value(QStringLiteral("suppliers"))
                                     .toArray();
    check(edited.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && edited.value(QStringLiteral("supplier"))
                         .toObject()
                         .value(QStringLiteral("supplier_id"))
                         .toString()
                     == supplierId
              && edited.value(QStringLiteral("supplier"))
                         .toObject()
                         .value(QStringLiteral("credit_days"))
                         .toInt()
                     == 45
              && afterEdit.size() == 2,
          "editing a supplier changes the same record and makes no new one",
          QString::number(afterEdit.size()));

    // --- 7. a negative opening balance is refused ---------------------------
    const QJsonObject negative =
        exchange(dataDir, token, QStringLiteral("supplier_save"),
                 supplierFields(QStringLiteral("مورد سالب"), QString(), QStringLiteral("cash"), 0,
                                -500),
                 &error);
    check(negative.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && negative.value(QStringLiteral("reason")).toString()
                     == QStringLiteral("supplier-opening-negative"),
          "a negative opening balance is refused",
          negative.value(QStringLiteral("reason")).toString());

    service.terminate();
    service.waitForFinished(5000);
    if (g_failures == 0)
        std::printf("\nall supplier checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
