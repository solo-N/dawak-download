// The drawer, and the difference between "nothing" and "I could not read it".
//
// Two faults this test exists for, both of which cost a shopkeeper real money
// or real trust:
//
//   A card sale is money the shop received but not money in the drawer. A day
//   whose expected cash includes the card total reads, at the close, as a
//   shortfall - and a shortfall looks like the cashier took it.
//
//   A query that fails and returns zero is a number the shop will believe. A
//   close built on a failed read must refuse to be printed, not print a
//   plausible smaller figure.
//
// The first half of this test fails on the program as it was; the second half
// fails on any version that treats an unreadable figure as a zero.
#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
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

const char *kFixtureHeader =
    "catalogue_id,name_ar,name_en,scientific_name,manufacturer,drug_class,route,barcode,"
    "price_piasters,price_source,price_source_date,is_active,sale_unit_name_ar,"
    "sale_unit_name_en,sale_unit_factor,pack_unit_name_ar,pack_factor,pack_price_egp";

QString writeFixture(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("cannot write %1").arg(path);
    const QStringList rows = {
        QStringLiteral("MED-1,بانادول 500 مجم,Panadol 500mg,Paracetamol,GSK,analgesic,oral,"
                       "6221048001,4500,label,2026-12-01,1,قرص,tablet,1,شريط,20,"),
        QStringLiteral("MED-2,أموكسيسيلين 250 مجم,Amoxicillin 250mg,Amoxicillin,EIPICO,"
                       "antibiotic,oral,,8750,label,2026-12-01,1,كبسولة,capsule,1,,,"),
    };
    QByteArray bytes(kFixtureHeader);
    bytes.append('\n');
    for (const QString &row : rows) {
        bytes.append(row.toUtf8());
        bytes.append('\n');
    }
    file.write(bytes);
    file.close();
    return QString();
}

bool startService(QProcess *service, const QString &servicePath, const QString &dataDir,
                  const QString &importPath, QString *error)
{
    QFile::remove(QDir(dataDir).filePath(QStringLiteral("dawak_data.log")));
    service->setProcessChannelMode(QProcess::MergedChannels);
    QStringList args{QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir};
    if (!importPath.isEmpty()) {
        args << QStringLiteral("--import-catalogue") << importPath;
    }
    service->start(servicePath, args);
    if (!service->waitForStarted(5000)) {
        *error = QStringLiteral("the service did not start: %1").arg(service->errorString());
        return false;
    }
    const QString logPath = QDir(dataDir).filePath(QStringLiteral("dawak_data.log"));
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 20000) {
        if (readAll(logPath).contains(QStringLiteral("listening")))
            return true;
        if (service->state() == QProcess::NotRunning) {
            *error = QStringLiteral("the service stopped: %1").arg(readAll(logPath).right(400));
            return false;
        }
        QThread::msleep(100);
    }
    *error = QStringLiteral("the service never reported listening: %1")
                 .arg(readAll(logPath).right(400));
    return false;
}

QJsonObject saleLine(const QString &medicineId, int quantity)
{
    QJsonObject object;
    object.insert(QStringLiteral("medicine_id"), medicineId);
    object.insert(QStringLiteral("quantity"), quantity);
    return object;
}

// One sale, paid the way the caller says. The amount is the catalogue's, so the
// figures in the checks are arithmetic a reader can do in their head.
QJsonObject postSale(const QString &dataDir, const QString &token, const QString &method,
                     int received, QString *error)
{
    QJsonArray lines;
    lines.append(saleLine(QStringLiteral("MED-1"), 1)); // 1 x 4500 = 4500
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), method);
    payment.insert(QStringLiteral("received_piasters"), received);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    extra.insert(QStringLiteral("payment"), payment);
    return exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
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
        std::fprintf(stderr, "usage: finance_money_test --service PATH --work DIR\n");
        return 2;
    }

    QDir().mkpath(workDir);
    const QString dataDir = QDir(workDir).filePath(QStringLiteral("data"));
    QDir(dataDir).removeRecursively();
    QDir().mkpath(dataDir);
    const QString fixture = QDir(workDir).filePath(QStringLiteral("catalogue.csv"));
    const QString fixtureError = writeFixture(fixture);
    if (!fixtureError.isEmpty()) {
        std::fprintf(stderr, "FAIL %s\n", qPrintable(fixtureError));
        return 1;
    }

    QProcess service;
    QString error;
    check(startService(&service, servicePath, dataDir, fixture, &error),
          "the service starts with a two-medicine catalogue", error);

    QString token;
    QString tokenError;
    check(dawak::shared::readToken(dataDir, &token, &tokenError),
          "the token is readable", tokenError);

    // --- one sale in cash, one on a card ------------------------------------
    const QJsonObject cashSale = postSale(dataDir, token, QStringLiteral("cash"), 4500, &error);
    check(cashSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a cash sale posts", error);
    const QJsonObject cardSale = postSale(dataDir, token, QStringLiteral("card"), 4500, &error);
    check(cardSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "a card sale posts", error);

    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QJsonObject summaryExtra;
    summaryExtra.insert(QStringLiteral("day"), today);
    const QJsonObject summary =
        exchange(dataDir, token, QStringLiteral("finance_summary"), summaryExtra, &error);
    check(summary.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the day's figures are read", error);
    const QJsonObject figures = summary.value(QStringLiteral("summary")).toObject();

    // 4500 cash + 4500 card taken today.
    check(figures.value(QStringLiteral("today_sales_piasters")).toInt() == 9000,
          "the day took 9000 piastres in total",
          QString::number(figures.value(QStringLiteral("today_sales_piasters")).toInt()));

    // The split is the whole point: the drawer holds the cash half only.
    check(figures.value(QStringLiteral("today_cash_piasters")).toInt() == 4500,
          "4500 of it was cash",
          QString::number(figures.value(QStringLiteral("today_cash_piasters")).toInt()));
    check(figures.value(QStringLiteral("today_card_piasters")).toInt() == 4500,
          "4500 of it was card",
          QString::number(figures.value(QStringLiteral("today_card_piasters")).toInt()));

    // Before the fix this reads 9000: the card sale counted as notes in the
    // drawer, and the close would show the shop 45.00 short every single day.
    check(figures.value(QStringLiteral("cash_box_piasters")).toInt() == 4500,
          "the cash box holds the cash sale and not the card sale",
          QString::number(figures.value(QStringLiteral("cash_box_piasters")).toInt()));

    // The day's close is built on the same figure, so it must agree.
    QJsonObject previewExtra;
    previewExtra.insert(QStringLiteral("day"), today);
    const QJsonObject preview =
        exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
    const QJsonObject closeFigures = preview.value(QStringLiteral("preview")).toObject();
    check(closeFigures.value(QStringLiteral("expected_cash_piasters")).toInt() == 4500,
          "the close expects the cash the drawer actually holds",
          QString::number(closeFigures.value(QStringLiteral("expected_cash_piasters")).toInt()));

    // --- a figure that cannot be read is not a zero -------------------------
    // The payments table is taken away behind the service's back. Every sum
    // over it now fails. A close built on that must refuse, because the only
    // other thing it can do is print a smaller number and call it the truth.
    {
        const QString dbPath = QDir(dataDir).filePath(QStringLiteral("dawak.db"));
        QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("finance-money-raw"));
        raw.setDatabaseName(dbPath);
        const bool opened = raw.open();
        check(opened, "the test can reach the database to break it",
              opened ? QString() : raw.lastError().text());
        if (opened) {
            QSqlQuery drop(raw);
            const bool dropped = drop.exec(QStringLiteral("DROP TABLE sale_payments"));
            check(dropped, "the payments table is gone", drop.lastError().text());
            raw.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("finance-money-raw"));
    }

    const QJsonObject broken =
        exchange(dataDir, token, QStringLiteral("finance_summary"), summaryExtra, &error);
    check(broken.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "figures that could not be read are not reported as a day with no money",
          broken.value(QStringLiteral("status")).toString());

    const QJsonObject brokenPreview =
        exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
    check(brokenPreview.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
          "and the close refuses rather than printing a figure it could not compute",
          brokenPreview.value(QStringLiteral("status")).toString());

    service.terminate();
    service.waitForFinished(5000);

    if (g_failures == 0)
        std::printf("finance money: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
