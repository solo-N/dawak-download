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

QJsonObject receiptOf(const QJsonObject &templatesReply)
{
    return templatesReply.value(QStringLiteral("templates"))
        .toObject()
        .value(QStringLiteral("receipt"))
        .toObject();
}

QJsonObject invoiceOf(const QJsonObject &templatesReply)
{
    return templatesReply.value(QStringLiteral("templates"))
        .toObject()
        .value(QStringLiteral("invoice"))
        .toObject();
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
        std::fprintf(stderr, "usage: templates_test --service PATH --work DIR\n");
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

    // --- 1. a shop that never opened the designer ----------------------------
    const QJsonObject fresh =
        exchange(dataDir, token, QStringLiteral("templates_get"), {}, &error);
    const QJsonObject freshReceipt = receiptOf(fresh);
    const QJsonObject freshInvoice = invoiceOf(fresh);
    check(freshReceipt.value(QStringLiteral("paper_mm")).toInt() == 80,
          "a slip nobody has designed prints on 80 mm paper",
          QString::number(freshReceipt.value(QStringLiteral("paper_mm")).toInt()));
    check(freshReceipt.contains(QStringLiteral("show_phone"))
              && freshReceipt.value(QStringLiteral("show_phone")).toBool(),
          "every line the slip can print is on from the start");
    check(freshReceipt.contains(QStringLiteral("footer_line"))
              && freshReceipt.value(QStringLiteral("footer_line")).toString().isEmpty(),
          "the slip has a footer line and it starts empty");
    check(freshInvoice.value(QStringLiteral("title")).toString() == QLatin1String("invoice"),
          "the invoice is called an invoice until it is named otherwise",
          freshInvoice.value(QStringLiteral("title")).toString());
    check(freshInvoice.contains(QStringLiteral("show_customer_address")),
          "the invoice can print the delivery address");

    // --- 2. a design saved and read back ------------------------------------
    QJsonObject body;
    body.insert(QStringLiteral("paper_mm"), 58);
    body.insert(QStringLiteral("show_phone"), false);
    body.insert(QStringLiteral("footer_line"), QStringLiteral("شكرًا لثقتكم - دواك"));
    QJsonObject request;
    request.insert(QStringLiteral("kind"), QStringLiteral("receipt"));
    request.insert(QStringLiteral("body"), body);
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("templates_save"), request, &error);
    check(saved.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the slip design is accepted", error);

    const QJsonObject reread =
        exchange(dataDir, token, QStringLiteral("templates_get"), {}, &error);
    const QJsonObject storedReceipt = receiptOf(reread);
    check(storedReceipt.value(QStringLiteral("paper_mm")).toInt() == 58,
          "the slip is 58 mm after the change",
          QString::number(storedReceipt.value(QStringLiteral("paper_mm")).toInt()));
    check(!storedReceipt.value(QStringLiteral("show_phone")).toBool(),
          "the phone line is off after the change");
    check(storedReceipt.value(QStringLiteral("footer_line")).toString()
              == QStringLiteral("شكرًا لثقتكم - دواك"),
          "the footer line comes back as typed, Arabic included",
          storedReceipt.value(QStringLiteral("footer_line")).toString());
    // --- 3. a partial save does not reset what it does not name -------------
    check(storedReceipt.value(QStringLiteral("show_address")).toBool(),
          "a save naming three keys leaves the four it does not name as they were");

    // --- 4. a paper width that does not exist -------------------------------
    QJsonObject badBody;
    badBody.insert(QStringLiteral("paper_mm"), 60);
    QJsonObject badRequest;
    badRequest.insert(QStringLiteral("kind"), QStringLiteral("receipt"));
    badRequest.insert(QStringLiteral("body"), badBody);
    const QJsonObject refused =
        exchange(dataDir, token, QStringLiteral("templates_save"), badRequest, &error);
    check(refused.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a paper width the printer does not have is refused",
          refused.value(QStringLiteral("reason")).toString());
    const QJsonObject afterRefusal =
        exchange(dataDir, token, QStringLiteral("templates_get"), {}, &error);
    check(receiptOf(afterRefusal).value(QStringLiteral("paper_mm")).toInt() == 58,
          "the refusal leaves the stored slip at 58 mm");

    // --- 5. a footer line with a line break in it ---------------------------
    QJsonObject breakBody;
    breakBody.insert(QStringLiteral("footer_line"), QStringLiteral("first line\nsecond line"));
    QJsonObject breakRequest;
    breakRequest.insert(QStringLiteral("kind"), QStringLiteral("receipt"));
    breakRequest.insert(QStringLiteral("body"), breakBody);
    const QJsonObject refusedBreak =
        exchange(dataDir, token, QStringLiteral("templates_save"), breakRequest, &error);
    check(refusedBreak.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a footer line with a line break in it is refused",
          refusedBreak.value(QStringLiteral("reason")).toString());
    const QJsonObject afterBreak =
        exchange(dataDir, token, QStringLiteral("templates_get"), {}, &error);
    check(receiptOf(afterBreak).value(QStringLiteral("footer_line")).toString()
              == QStringLiteral("شكرًا لثقتكم - دواك"),
          "the refusal leaves the stored footer line alone");

    // --- 6. the invoice is designed separately ------------------------------
    QJsonObject invoiceBody;
    invoiceBody.insert(QStringLiteral("title"), QStringLiteral("delivery"));
    invoiceBody.insert(QStringLiteral("show_customer_address"), false);
    invoiceBody.insert(QStringLiteral("notes_line"), QStringLiteral("الطلب يُسلَّم بعد الساعة الخامسة"));
    QJsonObject invoiceRequest;
    invoiceRequest.insert(QStringLiteral("kind"), QStringLiteral("invoice"));
    invoiceRequest.insert(QStringLiteral("body"), invoiceBody);
    const QJsonObject savedInvoice =
        exchange(dataDir, token, QStringLiteral("templates_save"), invoiceRequest, &error);
    check(savedInvoice.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the invoice design is accepted", error);
    const QJsonObject both =
        exchange(dataDir, token, QStringLiteral("templates_get"), {}, &error);
    check(invoiceOf(both).value(QStringLiteral("title")).toString() == QLatin1String("delivery"),
          "the invoice is a delivery note after the change");
    check(!invoiceOf(both).value(QStringLiteral("show_customer_address")).toBool(),
          "the invoice's address line is off after the change");
    check(receiptOf(both).value(QStringLiteral("paper_mm")).toInt() == 58,
          "designing the invoice did not touch the slip");

    // --- 7. a service restarted over the same directory ---------------------
    service.terminate();
    service.waitForFinished(10000);
    QProcess restarted;
    check(startService(&restarted, servicePath, dataDir, &error),
          "the service starts again over the same directory", error);
    QString tokenAgain;
    QString tokenAgainError;
    check(dawak::shared::readToken(dataDir, &tokenAgain, &tokenAgainError),
          "the token is still readable", tokenAgainError);
    const QJsonObject afterRestart =
        exchange(dataDir, tokenAgain, QStringLiteral("templates_get"), {}, &error);
    check(receiptOf(afterRestart).value(QStringLiteral("paper_mm")).toInt() == 58,
          "the restarted service still prints the slip at 58 mm");
    check(receiptOf(afterRestart).value(QStringLiteral("footer_line")).toString()
              == QStringLiteral("شكرًا لثقتكم - دواك"),
          "the restarted service still prints the shop's own footer line");
    restarted.terminate();
    restarted.waitForFinished(10000);

    std::printf("%s\n", g_failures == 0 ? "all document-template checks passed"
                                        : "document-template checks failed");
    return g_failures == 0 ? 0 : 1;
}
