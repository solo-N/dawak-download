// Finance, tested as records rather than as a screen.
//
// The cash figure is the one a shopkeeper trusts or does not, so the test walks
// what makes it:
//
//   1. an empty shop has no money in, no money out, and no cash;
//   2. an expense is saved with its day, its kind, its amount and its note, and
//      appears in the list;
//   3. the drawer figure drops by exactly the expense;
//   4. the opening cash typed in Settings is where the running figure starts,
//      and with none typed the summary says so rather than inventing a zero;
//   5. editing an expense moves the figures to the new amount, not the old one;
//   6. deleting it puts the money back;
//   7. a day that is not a date, a kind that is not one of the four, an amount
//      of zero and a negative amount are each refused, and none of them changes
//      the drawer.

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



QJsonObject expenseFields(const QString &day, const QString &category, int amountPiasters,
                          const QString &note)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("spent_day"), day);
    fields.insert(QStringLiteral("category"), category);
    fields.insert(QStringLiteral("amount_piasters"), amountPiasters);
    fields.insert(QStringLiteral("note"), note);
    return fields;
}

QJsonObject summaryOf(const QString &dataDir, const QString &token, QString *error)
{
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("finance_summary"), QJsonObject(), error);
    return reply.value(QStringLiteral("summary")).toObject();
}

int cashBox(const QString &dataDir, const QString &token, QString *error)
{
    return summaryOf(dataDir, token, error).value(QStringLiteral("cash_box_piasters")).toInt();
}

int expensesOut(const QString &dataDir, const QString &token, QString *error)
{
    return summaryOf(dataDir, token, error).value(QStringLiteral("today_out_piasters")).toInt();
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
        std::fprintf(stderr, "usage: finance_test --service PATH --work DIR\n");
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

    const QString today = QDate::currentDate().toString(Qt::ISODate);

    // --- 1. an empty shop ----------------------------------------------------
    const QJsonObject empty = summaryOf(dataDir, token, &error);
    check(empty.value(QStringLiteral("today_in_piasters")).toInt() == 0
              && empty.value(QStringLiteral("today_out_piasters")).toInt() == 0
              && empty.value(QStringLiteral("cash_box_piasters")).toInt() == 0,
          "an empty shop has no money in, no money out and no cash", error);
    check(!empty.value(QStringLiteral("has_opening_cash")).toBool(),
          "and it says there is no opening cash rather than claiming a zero was recorded");

    // --- 2. an expense -------------------------------------------------------
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("expense_save"),
                 expenseFields(today, QStringLiteral("rent"), 300000,
                               QStringLiteral("إيجار ديسمبر")),
                 &error);
    const QJsonObject expense = saved.value(QStringLiteral("expense")).toObject();
    const QString expenseId = expense.value(QStringLiteral("expense_id")).toString();
    check(!expenseId.isEmpty(), "an expense is saved", error);
    check(expense.value(QStringLiteral("category")).toString() == QLatin1String("rent"),
          "with its kind", expense.value(QStringLiteral("category")).toString());
    check(expense.value(QStringLiteral("amount_piasters")).toInt() == 300000,
          "and its amount", QString::number(expense.value(QStringLiteral("amount_piasters")).toInt()));
    const QJsonObject listed =
        exchange(dataDir, token, QStringLiteral("expense_list"), QJsonObject(), &error);
    check(listed.value(QStringLiteral("expenses")).toArray().size() == 1,
          "and the list holds it",
          QString::number(listed.value(QStringLiteral("expenses")).toArray().size()));

    // --- 3. the drawer drops by it ------------------------------------------
    check(expensesOut(dataDir, token, &error) == 300000,
          "the day's money out is the expense",
          QString::number(expensesOut(dataDir, token, &error)));
    check(cashBox(dataDir, token, &error) == -300000,
          "and the drawer is short by exactly that",
          QString::number(cashBox(dataDir, token, &error)));

    // --- 4. the opening cash ------------------------------------------------
    QJsonObject settings;
    settings.insert(QStringLiteral("opening_cash_piasters"), QStringLiteral("500000"));
    const QJsonObject settingsReply =
        exchange(dataDir, token, QStringLiteral("settings_save"), settings, &error);
    check(settingsReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the opening cash is saved in Settings", error);
    const QJsonObject withOpening = summaryOf(dataDir, token, &error);
    check(withOpening.value(QStringLiteral("opening_cash_piasters")).toInt() == 500000,
          "the summary carries the opening cash",
          QString::number(withOpening.value(QStringLiteral("opening_cash_piasters")).toInt()));
    check(withOpening.value(QStringLiteral("cash_box_piasters")).toInt() == 200000,
          "and the drawer is the opening cash less the expense",
          QString::number(withOpening.value(QStringLiteral("cash_box_piasters")).toInt()));
    check(withOpening.value(QStringLiteral("has_opening_cash")).toBool(),
          "and it no longer claims there was none");

    // --- 5. editing ----------------------------------------------------------
    QJsonObject edit = expenseFields(today, QStringLiteral("wages"), 450000,
                                     QStringLiteral("أجور الأسبوع"));
    edit.insert(QStringLiteral("expense_id"), expenseId);
    const QJsonObject edited = exchange(dataDir, token, QStringLiteral("expense_save"), edit, &error);
    check(edited.value(QStringLiteral("expense")).toObject()
                  .value(QStringLiteral("amount_piasters"))
                  .toInt()
              == 450000,
          "editing an expense takes the new amount", error);
    check(cashBox(dataDir, token, &error) == 50000,
          "and the drawer moves to the new figure, not the old one",
          QString::number(cashBox(dataDir, token, &error)));

    // --- 6. deleting ---------------------------------------------------------
    QJsonObject remove;
    remove.insert(QStringLiteral("expense_id"), expenseId);
    const QJsonObject removed =
        exchange(dataDir, token, QStringLiteral("expense_delete"), remove, &error);
    check(removed.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "an expense can be deleted", error);
    check(cashBox(dataDir, token, &error) == 500000,
          "and the money is back in the drawer",
          QString::number(cashBox(dataDir, token, &error)));
    const QJsonObject removedAgain =
        exchange(dataDir, token, QStringLiteral("expense_delete"), remove, &error);
    check(removedAgain.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "deleting it twice is refused",
          removedAgain.value(QStringLiteral("reason")).toString());

    // --- 7. refusals ---------------------------------------------------------
    const int cashBefore = cashBox(dataDir, token, &error);
    struct Case
    {
        QJsonObject fields;
        const char *what;
    };
    const QVector<Case> cases = {
        {expenseFields(QStringLiteral("17/12/2026"), QStringLiteral("rent"), 1000,
                       QStringLiteral("تاريخ خطأ")),
         "a day that is not a date is refused"},
        {expenseFields(today, QStringLiteral("medicine"), 1000, QStringLiteral("نوع خطأ")),
         "a kind that is not one of the four is refused"},
        {expenseFields(today, QStringLiteral("rent"), 0, QStringLiteral("صفر")),
         "an amount of zero is refused"},
        {expenseFields(today, QStringLiteral("rent"), -500, QStringLiteral("سالب")),
         "a negative amount is refused"},
    };
    for (const Case &one : cases) {
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("expense_save"), one.fields, &error);
        check(reply.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
              QString::fromLatin1(one.what), reply.value(QStringLiteral("reason")).toString());
    }
    check(cashBox(dataDir, token, &error) == cashBefore,
          "and none of the refusals changed the drawer",
          QString::number(cashBox(dataDir, token, &error)));

    service.terminate();
    service.waitForFinished(5000);
    std::printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
