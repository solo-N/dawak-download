// The shop's own details, tested as stored data rather than as a screen.
//
//   1. a shop that has never filled anything in answers with every field
//      present and empty, because the receipt decides what to print from this
//      answer: an absent field would make it print a label with nothing after
//      it;
//   2. the details are saved and read back exactly as typed, Arabic included;
//   3. a save that names one field does not blank the six it does not name;
//   4. a field cleared to empty is cleared for good, and the others stay;
//   5. a field longer than a receipt line can hold is refused, and the refusal
//      writes nothing;
//   6. the details are in the database, not in the window: a service restarted
//      over the same directory still answers with them.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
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

QString field(const QJsonObject &settings, const char *key)
{
    const QJsonValue value = settings.value(QLatin1String(key));
    // A missing key and an empty value are different answers, and only the
    // second one is allowed here: the receipt reads the presence of the key.
    if (value.isUndefined())
        return QStringLiteral("<missing>");
    return value.toString();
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
        std::fprintf(stderr, "usage: settings_test --service PATH --work DIR\n");
        return 2;
    }

    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    QDir(dataDir).removeRecursively();
    QDir().mkpath(dataDir);

    QProcess service;
    QString error;
    check(startService(&service, servicePath, dataDir, &error),
          "the service starts on an empty directory", error);
    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "the token is readable, so the client can talk to the service", tokenError);

    // --- 1. a shop that filled nothing in -----------------------------------
    const QJsonObject fresh = exchange(dataDir, token, QStringLiteral("settings_get"),
                                       QJsonObject(), &error);
    const QJsonObject freshSettings = fresh.value(QStringLiteral("settings")).toObject();
    const char *const fields[] = {"shop_name",          "address",     "phone",
                                  "licence_number",     "tax_number",  "pharmacist_name",
                                  "pharmacist_syndicate", "delivery_posts_sale",
                                  "support_contact"};
    bool allPresent = true;
    bool allEmpty = true;
    QStringList seen;
    for (const char *key : fields) {
        const QString value = field(freshSettings, key);
        if (value == QStringLiteral("<missing>"))
            allPresent = false;
        else if (!value.isEmpty())
            allEmpty = false;
        seen << QStringLiteral("%1=%2").arg(QLatin1String(key), value);
    }
    check(fresh.value(QStringLiteral("status")).toString() == QLatin1String("ok")
              && freshSettings.size() == 13,
          "a fresh shop answers with all thirteen fields", seen.join(QStringLiteral(", ")));
    check(allPresent, "not one of them is missing from the answer");
    check(allEmpty, "and every one of them is empty, so the receipt prints no line for any");

    // --- 2. the details are saved and read back ------------------------------
    QJsonObject typed;
    typed.insert(QStringLiteral("shop_name"), QStringLiteral("صيدلية النور"));
    typed.insert(QStringLiteral("address"), QStringLiteral("شارع البحر، طنطا"));
    typed.insert(QStringLiteral("phone"), QStringLiteral("0403331234"));
    typed.insert(QStringLiteral("licence_number"), QStringLiteral("1234/2019"));
    const QJsonObject saved = exchange(dataDir, token, QStringLiteral("settings_save"), typed,
                                       &error);
    const QJsonObject savedSettings = saved.value(QStringLiteral("settings")).toObject();
    check(saved.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the shop's details are saved", saved.value(QStringLiteral("reason")).toString());
    check(field(savedSettings, "shop_name") == QStringLiteral("صيدلية النور")
              && field(savedSettings, "address") == QStringLiteral("شارع البحر، طنطا")
              && field(savedSettings, "phone") == QStringLiteral("0403331234")
              && field(savedSettings, "licence_number") == QStringLiteral("1234/2019"),
          "they read back exactly as typed, Arabic and Latin",
          field(savedSettings, "shop_name"));
    check(field(savedSettings, "tax_number").isEmpty()
              && field(savedSettings, "pharmacist_name").isEmpty(),
          "the fields that were not named are still empty, not invented");
    const QJsonObject reread = exchange(dataDir, token, QStringLiteral("settings_get"),
                                        QJsonObject(), &error)
                                   .value(QStringLiteral("settings"))
                                   .toObject();
    check(field(reread, "shop_name") == QStringLiteral("صيدلية النور"),
          "reading them again gives the same answer", field(reread, "shop_name"));

    // --- 3. a save that names one field keeps the others ---------------------
    QJsonObject justTax;
    justTax.insert(QStringLiteral("tax_number"), QStringLiteral("700-123-456"));
    exchange(dataDir, token, QStringLiteral("settings_save"), justTax, &error);
    const QJsonObject afterTax = exchange(dataDir, token, QStringLiteral("settings_get"),
                                          QJsonObject(), &error)
                                     .value(QStringLiteral("settings"))
                                     .toObject();
    check(field(afterTax, "tax_number") == QStringLiteral("700-123-456")
              && field(afterTax, "shop_name") == QStringLiteral("صيدلية النور")
              && field(afterTax, "phone") == QStringLiteral("0403331234"),
          "saving one field leaves the others as they were",
          field(afterTax, "shop_name"));

    // --- 4. a cleared field is cleared --------------------------------------
    QJsonObject cleared;
    cleared.insert(QStringLiteral("phone"), QStringLiteral("   "));
    exchange(dataDir, token, QStringLiteral("settings_save"), cleared, &error);
    const QJsonObject afterClear = exchange(dataDir, token, QStringLiteral("settings_get"),
                                            QJsonObject(), &error)
                                       .value(QStringLiteral("settings"))
                                       .toObject();
    check(field(afterClear, "phone").isEmpty(),
          "a phone number cleared to empty is empty again, so the slip has no phone line",
          field(afterClear, "phone"));
    check(field(afterClear, "shop_name") == QStringLiteral("صيدلية النور")
              && field(afterClear, "tax_number") == QStringLiteral("700-123-456"),
          "and clearing it did not clear the shop name or the tax number");

    // --- 5. a field too long for a receipt line ------------------------------
    QJsonObject tooLong;
    tooLong.insert(QStringLiteral("shop_name"), QString(300, QChar(0x0645)));
    const QJsonObject refused = exchange(dataDir, token, QStringLiteral("settings_save"), tooLong,
                                         &error);
    const QJsonObject afterRefusal = exchange(dataDir, token, QStringLiteral("settings_get"),
                                              QJsonObject(), &error)
                                         .value(QStringLiteral("settings"))
                                         .toObject();
    check(refused.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && refused.value(QStringLiteral("reason")).toString()
                     .startsWith(QStringLiteral("settings-field-too-long")),
          "a field too long for the slip is refused and the refusal says which field",
          refused.value(QStringLiteral("reason")).toString());
    check(field(afterRefusal, "shop_name") == QStringLiteral("صيدلية النور"),
          "and a refused save writes nothing at all", field(afterRefusal, "shop_name"));

    // --- 6. the details are in the database ---------------------------------
    service.terminate();
    service.waitForFinished(5000);
    check(startService(&service, servicePath, dataDir, &error),
          "the service starts again over the same directory", error);
    const QJsonObject afterRestart = exchange(dataDir, token, QStringLiteral("settings_get"),
                                              QJsonObject(), &error)
                                         .value(QStringLiteral("settings"))
                                         .toObject();
    check(field(afterRestart, "shop_name") == QStringLiteral("صيدلية النور")
              && field(afterRestart, "tax_number") == QStringLiteral("700-123-456"),
          "the shop's details are still there after a restart, because they are in the "
          "database and not in the window",
          field(afterRestart, "shop_name"));
    const QJsonObject ping = exchange(dataDir, token, QStringLiteral("ping"), QJsonObject(),
                                      &error);
    check(ping.value(QStringLiteral("schema_version")).toInt() == 21,
          "the schema is at version 21",
          QString::number(ping.value(QStringLiteral("schema_version")).toInt()));

    service.terminate();
    service.waitForFinished(5000);

    if (g_failures == 0)
        std::printf("all settings checks passed\n");
    else
        std::printf("%d settings check(s) failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
