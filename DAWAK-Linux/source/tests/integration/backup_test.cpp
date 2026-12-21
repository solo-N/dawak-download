// The backup and the way back from it, tested as a copy of the books rather
// than as a button.
//
//   1. a backup is a real database file the shop can carry off the machine, with
//      no journal beside it, and it holds the sales that were posted before it;
//   2. work done after the backup is not in it, so it is a moment and not a
//      mirror;
//   3. restoring puts the books back to that moment: the later sale is gone, the
//      medicine added after it is gone, and the shop's own name is back;
//   4. what was on the machine before the restore was kept, and restoring from
//      that copy returns the later work, so a restore the shop did not mean can
//      be undone;
//   5. a file that is not a DAWAK database is refused and nothing is touched;
//   6. a backup the shop does not give a folder for lands inside its own data
//      folder, where the program can find it again.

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
            *error = QStringLiteral("the service stopped: %1")
                         .arg(readAll(logPath).right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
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

// One sale of a known quantity, so a backup either holds it or does not.
bool sellOne(const QString &dataDir, const QString &token, const QString &medicineId,
             QString *error)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), 2);
    QJsonArray lines;
    lines.append(line);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    extra.insert(QStringLiteral("payment"), payment);
    const QJsonObject posted = exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
    return posted.value(QStringLiteral("status")).toString() == QLatin1String("ok");
}

int saleCount(const QString &dataDir, const QString &token, QString *error)
{
    const QJsonObject summary =
        exchange(dataDir, token, QStringLiteral("sale_summary"), QJsonObject(), error);
    return summary.value(QStringLiteral("sale_count")).toInt(-1);
}

QString shopName(const QString &dataDir, const QString &token, QString *error)
{
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("settings_get"), QJsonObject(), error);
    return reply.value(QStringLiteral("settings")).toObject()
        .value(QStringLiteral("shop_name")).toString();
}

bool saveShopName(const QString &dataDir, const QString &token, const QString &name,
                  QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("shop_name"), name);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("settings_save"), fields, error);
    return reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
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
        std::fprintf(stderr, "usage: backup_test --service PATH --work DIR\n");
        return 2;
    }

    // The whole work folder is cleared, not just the data folder: the copies
    // this test writes outside the data folder would otherwise be found by the
    // next run and counted as if the shop had made them.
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

    // --- the books before the backup ---------------------------------------
    check(saveShopName(dataDir, token, QStringLiteral("صيدلية النور"), &error),
          "the shop is named before anything is backed up", error);
    const QString first = addMedicine(dataDir, token, QStringLiteral("بانادول"),
                                      QStringLiteral("Panadol"), 4500, &error);
    check(!first.isEmpty(), "a medicine is in the catalogue", error);
    check(sellOne(dataDir, token, first, &error), "one sale is posted", error);

    // --- 1. the backup ------------------------------------------------------
    const QString folder = QDir(workDir).filePath(QStringLiteral("carried-off"));
    QJsonObject ask;
    ask.insert(QStringLiteral("folder"), folder);
    const QJsonObject made =
        exchange(dataDir, token, QStringLiteral("backup_create"), ask, &error);
    const QString backupPath = made.value(QStringLiteral("path")).toString();
    check(made.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && QFileInfo(backupPath).isFile(),
          "a backup is written as one file the shop can carry away", error);
    check(backupPath.startsWith(folder), "it lands in the folder the shop named", backupPath);
    check(!QFile::exists(backupPath + QStringLiteral("-wal")),
          "no write-ahead log sits beside it, so the one file is the whole database");
    const QJsonObject countsAtBackup = made.value(QStringLiteral("counts")).toObject();
    check(countsAtBackup.value(QStringLiteral("sales")).toInt() == 1,
          "the backup says it holds the one sale",
          QString::number(countsAtBackup.value(QStringLiteral("sales")).toInt()));
    check(countsAtBackup.value(QStringLiteral("medicines")).toInt() == 1,
          "and the one medicine",
          QString::number(countsAtBackup.value(QStringLiteral("medicines")).toInt()));

    // --- 2. work done after the backup is not in it -------------------------
    check(saveShopName(dataDir, token, QStringLiteral("صيدلية تانية"), &error),
          "the shop is renamed after the backup", error);
    const QString second = addMedicine(dataDir, token, QStringLiteral("أسبرين"),
                                       QStringLiteral("Aspirin"), 3000, &error);
    check(sellOne(dataDir, token, second, &error), "a second sale is posted", error);
    const QJsonObject listed =
        exchange(dataDir, token, QStringLiteral("backup_list"), ask, &error);
    const QJsonArray backups = listed.value(QStringLiteral("backups")).toArray();
    check(backups.size() == 1, "the folder lists the one backup",
          QString::number(backups.size()));
    check(backups.first().toObject().value(QStringLiteral("bytes")).toDouble()
              == double(QFileInfo(backupPath).size()),
          "and gives its size, so the shop can see it is not an empty file");
    check(saleCount(dataDir, token, &error) == 2, "the live books hold both sales");

    // --- 3. the way back ----------------------------------------------------
    QJsonObject restore;
    restore.insert(QStringLiteral("path"), backupPath);
    const QJsonObject back =
        exchange(dataDir, token, QStringLiteral("backup_restore"), restore, &error);
    check(back.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the backup is restored", back.value(QStringLiteral("reason")).toString() + error);
    check(saleCount(dataDir, token, &error) == 1,
          "the sale posted after the backup is gone, because it was not in the copy",
          QString::number(saleCount(dataDir, token, &error)));
    check(shopName(dataDir, token, &error) == QStringLiteral("صيدلية النور"),
          "the shop's name is the one the backup was made under",
          shopName(dataDir, token, &error));
    QJsonObject searchExtra;
    searchExtra.insert(QStringLiteral("query"), QStringLiteral("أسبرين"));
    searchExtra.insert(QStringLiteral("limit"), 5);
    const QJsonObject afterSearch =
        exchange(dataDir, token, QStringLiteral("search"), searchExtra, &error);
    check(afterSearch.value(QStringLiteral("rows")).toArray().isEmpty(),
          "the medicine added after the backup is gone with it");

    // --- 4. the restore itself can be undone --------------------------------
    const QString kept = back.value(QStringLiteral("kept")).toString();
    check(!kept.isEmpty() && QFileInfo(kept).isFile(),
          "what was on the machine before the restore was kept", kept);
    QJsonObject undo;
    undo.insert(QStringLiteral("path"), kept);
    const QJsonObject undone =
        exchange(dataDir, token, QStringLiteral("backup_restore"), undo, &error);
    check(undone.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "restoring that copy puts the later work back", error);
    check(saleCount(dataDir, token, &error) == 2, "both sales are back",
          QString::number(saleCount(dataDir, token, &error)));
    check(shopName(dataDir, token, &error) == QStringLiteral("صيدلية تانية"),
          "and the name the shop had just before the restore",
          shopName(dataDir, token, &error));
    exchange(dataDir, token, QStringLiteral("backup_restore"), restore, &error);

    // --- 5. a file that is not a database is refused ------------------------
    const QString junk = QDir(workDir).filePath(QStringLiteral("notes.txt"));
    {
        QFile file(junk);
        file.open(QIODevice::WriteOnly);
        file.write("this is not the shop's books\n");
    }
    QJsonObject wrong;
    wrong.insert(QStringLiteral("path"), junk);
    const QJsonObject refused =
        exchange(dataDir, token, QStringLiteral("backup_restore"), wrong, &error);
    check(refused.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a file that is not a DAWAK database is refused",
          refused.value(QStringLiteral("reason")).toString());
    check(saleCount(dataDir, token, &error) == 1,
          "and the books are exactly as the restore before it left them",
          QString::number(saleCount(dataDir, token, &error)));
    QJsonObject missing;
    missing.insert(QStringLiteral("path"), QDir(workDir).filePath(QStringLiteral("nope.db")));
    check(exchange(dataDir, token, QStringLiteral("backup_restore"), missing, &error)
                  .value(QStringLiteral("status"))
                  .toString()
              == QLatin1String("refused"),
          "a backup that is not there is refused too");

    // --- 6. a backup with no folder named ----------------------------------
    const QJsonObject defaulted =
        exchange(dataDir, token, QStringLiteral("backup_create"), QJsonObject(), &error);
    const QString defaultPath = defaulted.value(QStringLiteral("path")).toString();
    check(defaulted.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && defaultPath.startsWith(QDir(dataDir).filePath(QStringLiteral("backups"))),
          "a backup with no folder named lands inside the shop's own data folder",
          defaultPath);

    service.terminate();
    service.waitForFinished(5000);

    if (g_failures == 0)
        std::printf("\nall checks passed\n");
    else
        std::printf("\n%d check(s) failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
