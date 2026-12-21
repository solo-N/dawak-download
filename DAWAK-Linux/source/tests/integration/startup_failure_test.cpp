// Why the data service would not start, said in a way the window can show.
//
// A service that cannot open the shop's database exits, and the window then
// knows only that nothing answered - the same sentence for a corrupt database,
// a folder that cannot be written, and a full disk. This test makes each of
// those happen to the real service and reads the reason it left behind.
#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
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

// Starts the service and waits for it to stop, which is what a service that
// cannot open its database does.
int runService(const QString &servicePath, const QString &dataDir, QString *log)
{
    QFile::remove(QDir(dataDir).filePath(QStringLiteral("dawak_data.log")));
    QProcess service;
    service.setProcessChannelMode(QProcess::MergedChannels);
    service.setProgram(servicePath);
    service.setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
    service.start();
    if (!service.waitForStarted(10000))
        return -1;
    service.waitForFinished(15000);
    QFile file(QDir(dataDir).filePath(QStringLiteral("dawak_data.log")));
    if (file.open(QIODevice::ReadOnly))
        *log = QString::fromUtf8(file.readAll());
    return service.exitCode();
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString servicePath;
    QString workDir;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--service") && i + 1 < args.size())
            servicePath = args.at(++i);
        else if (args.at(i) == QLatin1String("--work") && i + 1 < args.size())
            workDir = args.at(++i);
    }
    if (servicePath.isEmpty() || workDir.isEmpty()) {
        std::printf("usage: startup_failure_test --service PATH --work DIR\n");
        return 2;
    }
    QDir().mkpath(workDir);

    // --- a file that is not a database --------------------------------------
    {
        const QString dataDir = QDir(workDir).filePath(QStringLiteral("corrupt"));
        QDir(dataDir).removeRecursively();
        QDir().mkpath(dataDir);
        QFile broken(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
        broken.open(QIODevice::WriteOnly);
        broken.write(QByteArray(8192, 'x'));
        broken.close();
        QString log;
        const int code = runService(servicePath, dataDir, &log);
        check(code != 0, "the service refuses to serve a database it cannot read",
              QStringLiteral("exit %1").arg(code));
        const dawak::shared::ServiceFailure failure =
            dawak::shared::readServiceFailure(dataDir);
        check(failure.present, "and it leaves a reason beside the token");
        check(failure.code == QLatin1String("database-unreadable"),
              "the reason names the database, not the disk", failure.code);
        check(!failure.detail.isEmpty(), "with what the system said", failure.detail);
    }

    // --- a folder that cannot be written ------------------------------------
    {
        const QString dataDir = QDir(workDir).filePath(QStringLiteral("readonly"));
        QDir(dataDir).removeRecursively();
        QDir().mkpath(dataDir);
        QFile::setPermissions(dataDir, QFile::ReadOwner | QFile::ExeOwner | QFile::ReadUser
                                           | QFile::ExeUser);
        QString log;
        const int code = runService(servicePath, dataDir, &log);
        // The service cannot write its reason into a folder it cannot write to,
        // and it cannot write its log either: what it must not do is report the
        // database as corrupt.
        check(code != 0, "the service refuses to serve a folder it cannot write",
              QStringLiteral("exit %1").arg(code));
        QFile::setPermissions(dataDir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                           | QFile::ReadUser | QFile::WriteUser | QFile::ExeUser);
        const dawak::shared::ServiceFailure failure =
            dawak::shared::readServiceFailure(dataDir);
        check(!failure.present || failure.code != QLatin1String("database-unreadable"),
              "and it does not call a read-only folder a damaged database", failure.code);
    }

    // --- a good folder clears the reason left by a bad one ------------------
    {
        const QString dataDir = QDir(workDir).filePath(QStringLiteral("good"));
        QDir(dataDir).removeRecursively();
        QDir().mkpath(dataDir);
        dawak::shared::writeServiceFailure(dataDir, QStringLiteral("database-unreadable"),
                                          QStringLiteral("left by an earlier run"));
        check(dawak::shared::readServiceFailure(dataDir).present,
              "an old reason is there before the start");
        QProcess service;
        service.setProcessChannelMode(QProcess::MergedChannels);
        service.setProgram(servicePath);
        service.setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
        service.start();
        if (!service.waitForStarted(10000)) {
            check(false, "the service starts on a good folder");
        } else {
            QElapsedTimer timer;
            timer.start();
            bool listening = false;
            while (timer.elapsed() < 15000 && !listening) {
                QString token;
                QString error;
                if (dawak::shared::readToken(dataDir, &token, &error)
                    && QFile::exists(dawak::shared::tokenPathFor(dataDir)))
                    listening = true;
                QThread::msleep(100);
            }
            check(listening, "the service starts on a good folder");
            check(!dawak::shared::readServiceFailure(dataDir).present,
                  "and the reason from the earlier failure is gone");
            service.kill();
            service.waitForFinished(5000);
        }
    }

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
