// The window's conversation with the data service, on a bad day.
//
// Every one of these cases is a shop losing money or trust, and every one of
// them was live in the program before this test existed:
//
//   A reply in two pieces was read once, called unreadable, and the sale the
//   shop had just posted was reported as not posted. The cashier pressed the
//   button again.
//
//   A refusal came back as a success, because the caller was the one who had
//   to notice the status, and three of the callers did not.
//
//   A service that did not answer held the window for five seconds, then said
//   nothing useful; a service that closed the connection mid-reply held it for
//   the whole five seconds for an answer that could never come.
//
// The test runs the client against a stand-in service that answers in each of
// those ways, because the real one only ever answers well.
#include "dawak/shared/service_client.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
#include <QProcess>
#include <QString>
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

// A data folder the client can read a token from, with the token in it. The
// socket name follows the folder, so each case gets its own.
QString makeDataDir(const QString &work, const QString &name)
{
    const QString path = QDir(work).filePath(name);
    QDir().mkpath(path);
    QFile token(dawak::shared::tokenPathFor(path));
    if (token.open(QIODevice::WriteOnly))
        token.write("test-token\n");
    return path;
}

struct Fake
{
    QProcess process;
    bool ready = false;
};

// Starts the stand-in service and waits until it is listening.
bool startFake(Fake *fake, const QString &fakePath, const QString &dataDir, const QString &mode)
{
    fake->process.setProgram(fakePath);
    fake->process.setArguments(
        {QStringLiteral("--data"), dataDir, QStringLiteral("--mode"), mode});
    fake->process.start();
    if (!fake->process.waitForStarted(5000))
        return false;
    if (!fake->process.waitForReadyRead(5000))
        return false;
    const QByteArray said = fake->process.readAllStandardOutput();
    fake->ready = said.contains("ready");
    return fake->ready;
}

struct Result
{
    bool ok = false;
    QJsonObject reply;
    QString error;
    qint64 elapsedMs = 0;
};

Result call(const QString &dataDir, const QString &command, int readMs)
{
    Result result;
    dawak::shared::Deadlines deadlines;
    deadlines.connectMs = 1000;
    deadlines.readMs = readMs;
    QElapsedTimer clock;
    clock.start();
    result.ok = dawak::shared::callService(dataDir, command, QJsonObject(), &result.reply,
                                           &result.error, deadlines);
    result.elapsedMs = clock.elapsed();
    return result;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString fakePath;
    QString work;
    const QStringList args = app.arguments();
    for (int index = 1; index < args.size(); ++index) {
        if (args.at(index) == QLatin1String("--fake") && index + 1 < args.size())
            fakePath = args.at(++index);
        else if (args.at(index) == QLatin1String("--work") && index + 1 < args.size())
            work = args.at(++index);
    }
    if (fakePath.isEmpty() || work.isEmpty()) {
        std::printf("usage: service_client_test --fake <fake_service> --work <dir>\n");
        return 2;
    }
    QDir().mkpath(work);

    // 1. A reply that arrives in two pieces is a reply, not a broken line.
    {
        const QString dir = makeDataDir(work, QStringLiteral("split"));
        Fake fake;
        if (!startFake(&fake, fakePath, dir, QStringLiteral("split"))) {
            std::printf("FAIL could not start the stand-in service\n");
            return 1;
        }
        const Result result = call(dir, QStringLiteral("ping"), 5000);
        check(result.ok, QStringLiteral("a reply split across two reads is read whole"),
              result.error);
        check(result.reply.value(QStringLiteral("sale"))
                      .toObject()
                      .value(QStringLiteral("sale_id"))
                      .toString()
                  == QLatin1String("S-1"),
              QStringLiteral("the split reply carries the sale it was about"),
              result.error);
        fake.process.kill();
        fake.process.waitForFinished(3000);
    }

    // 2. A reply that comes late is still a reply, while it is inside the
    // deadline. A shop machine under load is not a broken service.
    {
        const QString dir = makeDataDir(work, QStringLiteral("slow"));
        Fake fake;
        if (startFake(&fake, fakePath, dir, QStringLiteral("slow"))) {
            const Result result = call(dir, QStringLiteral("ping"), 5000);
            check(result.ok, QStringLiteral("a reply inside the deadline is waited for"),
                  result.error);
            check(result.elapsedMs >= 1000,
                  QStringLiteral("the late reply really was late"),
                  QStringLiteral("%1 ms").arg(result.elapsedMs));
        } else {
            check(false, QStringLiteral("could not start the stand-in service"));
        }
        fake.process.kill();
        fake.process.waitForFinished(3000);
    }

    // 3. A refusal is not a success.
    {
        const QString dir = makeDataDir(work, QStringLiteral("refused"));
        Fake fake;
        if (startFake(&fake, fakePath, dir, QStringLiteral("refused"))) {
            const Result result = call(dir, QStringLiteral("post_sale"), 5000);
            check(!result.ok, QStringLiteral("a refused reply is not reported as success"));
            check(result.error.contains(QStringLiteral("out-of-stock")),
                  QStringLiteral("the refusal carries its reason to the caller"), result.error);
            check(result.reply.value(QStringLiteral("status")).toString()
                      == QLatin1String("refused"),
                  QStringLiteral("the caller still gets the reply object"),
                  result.reply.value(QStringLiteral("status")).toString());
        } else {
            check(false, QStringLiteral("could not start the stand-in service"));
        }
        fake.process.kill();
        fake.process.waitForFinished(3000);
    }

    // 4. A service that never answers is given its deadline and no more.
    {
        const QString dir = makeDataDir(work, QStringLiteral("silent"));
        Fake fake;
        if (startFake(&fake, fakePath, dir, QStringLiteral("silent"))) {
            const Result result = call(dir, QStringLiteral("ping"), 600);
            check(!result.ok, QStringLiteral("a service that says nothing is a failure"));
            check(result.elapsedMs < 2000,
                  QStringLiteral("the wait ends at the deadline, not later"),
                  QStringLiteral("%1 ms").arg(result.elapsedMs));
            check(result.error.startsWith(QStringLiteral("no-answer")),
                  QStringLiteral("and says that nothing came back"), result.error);
        } else {
            check(false, QStringLiteral("could not start the stand-in service"));
        }
        fake.process.kill();
        fake.process.waitForFinished(3000);
    }

    // 5. A connection closed halfway through the reply fails at once, rather
    // than waiting out a deadline for an answer that can no longer arrive.
    {
        const QString dir = makeDataDir(work, QStringLiteral("halfclose"));
        Fake fake;
        if (startFake(&fake, fakePath, dir, QStringLiteral("halfclose"))) {
            const Result result = call(dir, QStringLiteral("ping"), 5000);
            check(!result.ok, QStringLiteral("a reply cut off is not a success"));
            check(result.elapsedMs < 2500,
                  QStringLiteral("and it fails when the connection closes, not at the deadline"),
                  QStringLiteral("%1 ms").arg(result.elapsedMs));
        } else {
            check(false, QStringLiteral("could not start the stand-in service"));
        }
        fake.process.kill();
        fake.process.waitForFinished(3000);
    }

    // 6. No service at all is said plainly, and at once.
    {
        const QString dir = makeDataDir(work, QStringLiteral("nothing"));
        const Result result = call(dir, QStringLiteral("ping"), 5000);
        check(!result.ok, QStringLiteral("no service is a failure"));
        check(result.elapsedMs < 3000, QStringLiteral("and it does not wait to find out"),
              QStringLiteral("%1 ms").arg(result.elapsedMs));
        check(result.error.startsWith(QStringLiteral("no-service")),
              QStringLiteral("and says the service is not there"), result.error);
    }

    // 7. What the cashier is told when the service says no: a sentence in his
    // language, never the code the log keeps.
    {
        const QStringList codes{
            QStringLiteral("out-of-stock:12:3"),
            QStringLiteral("read-failed: no such table: sale_payments"),
            QStringLiteral("kaboom-42"),
            QStringLiteral("unknown-medicine:MED-9"),
            QStringLiteral("timeout"),
            QStringLiteral("staff-access-denied"),
            QStringLiteral("no-service: Connection refused"),
        };
        bool everyOneSaid = true;
        bool noneLeaked = true;
        bool arabicIsArabic = true;
        for (const QString &code : codes) {
            const QString ar = dawak::shared::failureTextFor(code, true);
            const QString en = dawak::shared::failureTextFor(code, false);
            if (ar.isEmpty() || en.isEmpty())
                everyOneSaid = false;
            const QString head = code.split(QLatin1Char(':')).value(0);
            if (ar.contains(head) || en.contains(head))
                noneLeaked = false;
            if (!ar.contains(QChar(0x0621)) && !ar.contains(QChar(0x0645)))
                arabicIsArabic = false;
        }
        check(everyOneSaid, QStringLiteral("every refusal has something to say"));
        check(noneLeaked, QStringLiteral("no refusal puts its code in front of the cashier"));
        check(arabicIsArabic, QStringLiteral("and the Arabic one is in Arabic"));
        check(dawak::shared::failureTextFor(QStringLiteral("staff-access-denied"), false)
                  != dawak::shared::failureTextFor(QStringLiteral("kaboom-42"), false),
              QStringLiteral("a reason the cashier can act on keeps its own sentence"));
    }

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
