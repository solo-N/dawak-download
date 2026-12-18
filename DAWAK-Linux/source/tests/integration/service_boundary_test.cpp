// The service boundary, tested as a boundary rather than as a happy path.
//
// It starts the real dawak_data, then checks six things that must all hold:
//
//   1. the service creates its token file and nothing else can read it;
//   2. a client that presents no token is refused, and the refusal is logged;
//   3. a client that presents the wrong token is refused, and logged;
//   4. a client that presents the right token is answered, with the schema
//      version the service actually applied;
//   5. the database file exists and the window process cannot reach the SQL
//      module at all - the check is on the built binary, not on a comment;
//   6. dawak_gui's own handshake, run as a real process, reports ok against a
//      running service.
//
// What this does not prove: on Linux the socket is a Unix domain socket, so the
// Windows named-pipe user-access restriction is not exercised here. The token is
// what both platforms share.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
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

// Send one request and return whatever the service answers, or an empty object
// plus an error string when it says nothing.
QJsonObject exchange(const QString &dataDir, const QString &token, const QString &command,
                     QString *error)
{
    QLocalSocket socket;
    socket.connectToServer(dawak::shared::socketNameFor(dataDir));
    if (!socket.waitForConnected(3000)) {
        *error = QStringLiteral("connect failed: %1").arg(socket.errorString());
        return {};
    }
    socket.write(dawak::shared::makeRequest(token, command));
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

// Qt string literals are stored as UTF-16, so a plain byte search for "QSQLITE"
// misses them. Check both encodings before saying a binary cannot do something.
bool binaryMentions(const QString &path, const QByteArray &needle)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = file.readAll();
    if (bytes.contains(needle))
        return true;
    QByteArray wide;
    wide.reserve(needle.size() * 2);
    for (const char c : needle) {
        wide.append(c);
        wide.append('\0');
    }
    return bytes.contains(wide);
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    QString servicePath;
    QString guiPath;
    QString workDir;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--service") && i + 1 < argc)
            servicePath = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QStringLiteral("--gui") && i + 1 < argc)
            guiPath = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QStringLiteral("--work") && i + 1 < argc)
            workDir = QString::fromLocal8Bit(argv[++i]);
    }
    if (servicePath.isEmpty() || guiPath.isEmpty() || workDir.isEmpty()) {
        std::fprintf(stderr, "usage: service_boundary_test --service PATH --gui PATH --work DIR\n");
        return 2;
    }

    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    // Start from nothing: a log left by an earlier run would make the readiness
    // check pass before this run's service is listening.
    QDir(dataDir).removeRecursively();
    QDir().mkpath(dataDir);
    const QString logPath = QDir(dataDir).filePath(QStringLiteral("dawak_data.log"));

    // --- the service, as a real process -------------------------------------
    QProcess service;
    service.setProcessChannelMode(QProcess::MergedChannels);
    service.setProgram(servicePath);
    service.setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
    service.start();
    if (!service.waitForStarted(10000)) {
        std::fprintf(stderr, "FAIL the service did not start: %s\n",
                     qPrintable(service.errorString()));
        return 1;
    }

    QElapsedTimer timer;
    timer.start();
    bool listening = false;
    while (timer.elapsed() < 15000) {
        if (readAll(logPath).contains(QStringLiteral("listening on local socket"))) {
            listening = true;
            break;
        }
        if (service.state() != QProcess::Running)
            break;
        QThread::msleep(100);
    }
    check(listening, "the service started and is listening",
          QStringLiteral("log: %1").arg(readAll(logPath).left(400)));

    const QString tokenPath = dawak::shared::tokenPathFor(dataDir);
    check(QFileInfo::exists(tokenPath), "the service created its token file", tokenPath);

#ifndef Q_OS_WIN
    const QFileDevice::Permissions permissions = QFile::permissions(tokenPath);
    const bool ownerOnly = (permissions & (QFileDevice::ReadGroup | QFileDevice::WriteGroup
                                           | QFileDevice::ReadOther | QFileDevice::WriteOther
                                           | QFileDevice::ExeOwner | QFileDevice::ExeGroup
                                           | QFileDevice::ExeOther))
                           == 0;
    check(ownerOnly, "the token file is readable by its owner only",
          QStringLiteral("mode 0%1").arg(static_cast<int>(permissions), 0, 8));
#endif

    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "a client can read the token the service published", tokenError);

    // --- 2. no token --------------------------------------------------------
    QString error;
    const QJsonObject anonymous = exchange(dataDir, QString(), QStringLiteral("ping"), &error);
    check(anonymous.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a client with no token is refused",
          error.isEmpty() ? anonymous.value(QStringLiteral("reason")).toString() : error);

    // --- 3. wrong token -----------------------------------------------------
    const QJsonObject forged =
        exchange(dataDir, QStringLiteral("00000000000000000000000000000000"),
                 QStringLiteral("ping"), &error);
    check(forged.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a client with a wrong token is refused",
          error.isEmpty() ? forged.value(QStringLiteral("reason")).toString() : error);

    const QString logAfterRefusals = readAll(logPath);
    check(logAfterRefusals.contains(QStringLiteral("bad or missing token")),
          "both refusals are written to the service log");

    // --- 4. the real client -------------------------------------------------
    const QJsonObject accepted = exchange(dataDir, token, QStringLiteral("ping"), &error);
    check(accepted.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a client with the right token is answered", error);
    // The schema the service applied, not a number the test invented: it moves
    // with the newest migration, and version 9 is the shop's own details.
    check(accepted.value(QStringLiteral("schema_version")).toInt() == 21,
          "the answer carries the schema version the service applied",
          QString::number(accepted.value(QStringLiteral("schema_version")).toInt()));

    // --- 5. the database, and who can reach it ------------------------------
    const QString database = QDir(dataDir).filePath(QStringLiteral("dawak.db"));
    check(QFileInfo(database).size() > 0, "the service created the database",
          QStringLiteral("%1 bytes").arg(QFileInfo(database).size()));

    check(binaryMentions(servicePath, "QSQLITE"),
          "the service binary carries the SQL driver");
    check(!binaryMentions(guiPath, "Qt5Sql") && !binaryMentions(guiPath, "QSQLITE"),
          "the window binary cannot reach SQL at all");

    // --- 6. the window's own handshake, run as a real process ---------------
    QProcess gui;
    gui.setProcessChannelMode(QProcess::MergedChannels);
    gui.setProgram(guiPath);
    gui.setArguments({QStringLiteral("--data-dir"), dataDir, QStringLiteral("--screenshot"),
                      QDir(workDir).filePath(QStringLiteral("connected.png"))});
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    gui.setProcessEnvironment(env);
    gui.setWorkingDirectory(workDir);
    gui.start();
    gui.waitForFinished(30000);
    // The window writes its log beside the data service's own, in the data
    // folder, so one folder holds everything the shop would send.
    const QString guiLog = readAll(QDir(dataDir).filePath(QStringLiteral("dawak_gui.log")));
    check(guiLog.contains(QStringLiteral("service handshake: ok")),
          "the window process handshakes with the running service",
          guiLog.right(300));

    service.kill();
    service.waitForFinished(5000);

    // With the service gone, the same window brings it back: a shop opens one
    // icon, so the window starts the data process when it is not answering.
    QFile::remove(QDir(dataDir).filePath(QStringLiteral("dawak_gui.log")));
    QProcess guiOffline;
    guiOffline.setProcessChannelMode(QProcess::MergedChannels);
    guiOffline.setProgram(guiPath);
    guiOffline.setArguments({QStringLiteral("--data-dir"), dataDir, QStringLiteral("--screenshot"),
                             QDir(workDir).filePath(QStringLiteral("offline.png"))});
    guiOffline.setProcessEnvironment(env);
    guiOffline.setWorkingDirectory(workDir);
    guiOffline.start();
    guiOffline.waitForFinished(30000);
    const QString offlineLog = readAll(QDir(dataDir).filePath(QStringLiteral("dawak_gui.log")));
    check(offlineLog.contains(QStringLiteral("the window started the data service"))
              && offlineLog.contains(QStringLiteral("service handshake: ok")),
          "with the service stopped the window starts it again and talks to it",
          offlineLog.right(300));

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
