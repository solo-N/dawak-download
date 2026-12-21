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

    // --- cash paid to a supplier leaves the drawer -------------------------
    // A payment to a supplier is its own row, apart from the purchase orders it
    // settles, and the Finance totals read only purchase orders and expenses.
    // Money handed to a supplier in cash therefore left the till without the
    // day knowing, and the close blamed the cashier for the difference. A card
    // or bank payment is money the shop paid without a note passing over the
    // counter: it must not be taken out of the drawer.
    {
        QJsonObject supplierExtra;
        supplierExtra.insert(QStringLiteral("name"), QStringLiteral("مورد اختبار"));
        const QJsonObject supplier =
            exchange(dataDir, token, QStringLiteral("supplier_save"), supplierExtra, &error);
        const QString supplierId = supplier.value(QStringLiteral("supplier")).toObject()
                                       .value(QStringLiteral("supplier_id"))
                                       .toString();
        check(!supplierId.isEmpty(), "a supplier is written", error);

        QJsonObject orderLine;
        orderLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-1"));
        orderLine.insert(QStringLiteral("quantity"), 10);
        orderLine.insert(QStringLiteral("unit_cost_piasters"), 500); // 10 x 500 = 5000
        QJsonArray orderLines;
        orderLines.append(orderLine);
        QJsonObject orderExtra;
        orderExtra.insert(QStringLiteral("supplier_id"), supplierId);
        orderExtra.insert(QStringLiteral("paid_now"), false);
        orderExtra.insert(QStringLiteral("lines"), orderLines);
        const QJsonObject order =
            exchange(dataDir, token, QStringLiteral("purchase_save"), orderExtra, &error);
        const QString purchaseId = order.value(QStringLiteral("purchase"))
                                       .toObject()
                                       .value(QStringLiteral("purchase_id"))
                                       .toString();
        check(!purchaseId.isEmpty(), "a purchase on account is written", error);

        QJsonObject receiveExtra;
        receiveExtra.insert(QStringLiteral("purchase_id"), purchaseId);
        const QJsonObject received =
            exchange(dataDir, token, QStringLiteral("purchase_receive"), receiveExtra, &error);
        check(received.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the purchase is received, and 5000 piastres are owed for it", error);

        const QJsonObject beforePaid =
            exchange(dataDir, token, QStringLiteral("finance_summary"), summaryExtra, &error);
        const QJsonObject beforeFigures = beforePaid.value(QStringLiteral("summary")).toObject();
        check(beforeFigures.value(QStringLiteral("today_out_piasters")).toInt() == 0,
              "an order on account has moved no money yet",
              QString::number(beforeFigures.value(QStringLiteral("today_out_piasters")).toInt()));

        QJsonObject cashPayment;
        cashPayment.insert(QStringLiteral("supplier_id"), supplierId);
        cashPayment.insert(QStringLiteral("amount_piasters"), 3000);
        cashPayment.insert(QStringLiteral("method"), QStringLiteral("cash"));
        const QJsonObject paidCash = exchange(dataDir, token,
                                              QStringLiteral("supplier_payment_save"),
                                              cashPayment, &error);
        check(paidCash.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "3000 piastres are paid to the supplier in cash", error);

        QJsonObject cardPayment = cashPayment;
        cardPayment.insert(QStringLiteral("amount_piasters"), 1000);
        cardPayment.insert(QStringLiteral("method"), QStringLiteral("card"));
        const QJsonObject paidCard = exchange(dataDir, token,
                                              QStringLiteral("supplier_payment_save"),
                                              cardPayment, &error);
        check(paidCard.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "1000 more is paid to the same supplier by card", error);

        const QJsonObject afterPaid =
            exchange(dataDir, token, QStringLiteral("finance_summary"), summaryExtra, &error);
        const QJsonObject afterFigures = afterPaid.value(QStringLiteral("summary")).toObject();
        // The two figures on the page that both describe the drawer have to
        // agree: what the shop has, and what the close expects to find.
        check(afterFigures.value(QStringLiteral("cash_box_piasters")).toInt()
                  == afterFigures.value(QStringLiteral("today_cash_piasters")).toInt() - 3000,
              "what the shop has counts the cash it paid a supplier",
              QString::number(
                  afterFigures.value(QStringLiteral("cash_box_piasters")).toInt()));
        check(afterFigures.value(QStringLiteral("today_out_piasters")).toInt() == 3000,
              "the day's money out carries the cash payment and not the card one",
              QString::number(afterFigures.value(QStringLiteral("today_out_piasters")).toInt()));

        const QJsonObject afterPreview =
            exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const QJsonObject afterClose = afterPreview.value(QStringLiteral("preview")).toObject();
        // 4500 taken in cash, less 3000 handed to the supplier.
        check(afterClose.value(QStringLiteral("expected_cash_piasters")).toInt() == 1500,
              "the close expects the drawer to be 3000 piastres lighter",
              QString::number(
                  afterClose.value(QStringLiteral("expected_cash_piasters")).toInt()));

        // An order paid at the counter and never delivered is still money that
        // left the till: 4 x 500 = 2000. Before this change it counted on the
        // day the boxes arrived, which was never.
        QJsonObject paidOrderLine;
        paidOrderLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-2"));
        paidOrderLine.insert(QStringLiteral("quantity"), 4);
        paidOrderLine.insert(QStringLiteral("unit_cost_piasters"), 500);
        QJsonArray paidOrderLines;
        paidOrderLines.append(paidOrderLine);
        QJsonObject paidOrderExtra;
        paidOrderExtra.insert(QStringLiteral("supplier_id"), supplierId);
        paidOrderExtra.insert(QStringLiteral("paid_now"), true);
        paidOrderExtra.insert(QStringLiteral("lines"), paidOrderLines);
        const QJsonObject paidOrder =
            exchange(dataDir, token, QStringLiteral("purchase_save"), paidOrderExtra, &error);
        check(paidOrder.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "an order is paid at the counter and not yet delivered", error);

        const QJsonObject afterOrder =
            exchange(dataDir, token, QStringLiteral("finance_summary"), summaryExtra, &error);
        const QJsonObject afterOrderFigures =
            afterOrder.value(QStringLiteral("summary")).toObject();
        check(afterOrderFigures.value(QStringLiteral("today_out_piasters")).toInt() == 5000,
              "money paid for an order that has not arrived is still money out",
              QString::number(
                  afterOrderFigures.value(QStringLiteral("today_out_piasters")).toInt()));

        // --- an order with a line nobody has priced -------------------------
        // A delivery note arrives before the invoice. The boxes are on the
        // shelf, so the stock side takes the order; the total is the sum of
        // the lines somebody has priced, which is not a total, so it cannot be
        // paid at the counter and it must not reduce what the shop owes.
        QJsonObject unpricedLine;
        unpricedLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-2"));
        unpricedLine.insert(QStringLiteral("quantity"), 6);
        QJsonArray unpricedLines;
        unpricedLines.append(unpricedLine);
        QJsonObject unpricedExtra;
        unpricedExtra.insert(QStringLiteral("supplier_id"), supplierId);
        unpricedExtra.insert(QStringLiteral("paid_now"), false);
        unpricedExtra.insert(QStringLiteral("lines"), unpricedLines);
        const QJsonObject unpricedOrder =
            exchange(dataDir, token, QStringLiteral("purchase_save"), unpricedExtra, &error);
        const QString unpricedId = unpricedOrder.value(QStringLiteral("purchase"))
                                       .toObject()
                                       .value(QStringLiteral("purchase_id"))
                                       .toString();
        check(!unpricedId.isEmpty(), "an order with a line nobody has priced is written", error);

        QJsonObject unpricedReceive;
        unpricedReceive.insert(QStringLiteral("purchase_id"), unpricedId);
        const QJsonObject unpricedReceived = exchange(
            dataDir, token, QStringLiteral("purchase_receive"), unpricedReceive, &error);
        check(unpricedReceived.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the boxes enter the stock without a price", error);

        const QJsonObject balances =
            exchange(dataDir, token, QStringLiteral("supplier_balances"), QJsonObject(), &error);
        const QJsonObject owing = balances.value(QStringLiteral("suppliers")).toArray()
                                      .first().toObject();
        check(owing.value(QStringLiteral("owed_piasters")).toInt() == 1000,
              "a provisional order does not reduce what the shop owes",
              QString::number(owing.value(QStringLiteral("owed_piasters")).toInt()));
        check(owing.value(QStringLiteral("provisional_orders")).toInt() == 1,
              "and it is named apart as one order with no price yet",
              QString::number(owing.value(QStringLiteral("provisional_orders")).toInt()));

        // The supplier's own page and the list have to agree about this, or a
        // pharmacist reading one sees a debt the other does not have.
        QJsonObject pageExtra;
        pageExtra.insert(QStringLiteral("supplier_id"), supplierId);
        const QJsonObject pageReply =
            exchange(dataDir, token, QStringLiteral("supplier_get"), pageExtra, &error);
        const QJsonObject pageSupplier = pageReply.value(QStringLiteral("supplier")).toObject();
        check(pageSupplier.value(QStringLiteral("owed_piasters")).toInt() == 1000,
              "the supplier's own page owes the same as the list",
              QString::number(pageSupplier.value(QStringLiteral("owed_piasters")).toInt()));
        check(pageSupplier.value(QStringLiteral("provisional_orders")).toInt() == 1,
              "and it names the unpriced order too, instead of looking square",
              QString::number(pageSupplier.value(QStringLiteral("provisional_orders")).toInt()));

        QJsonObject paidUnpriced = unpricedExtra;
        paidUnpriced.insert(QStringLiteral("paid_now"), true);
        const QJsonObject refused =
            exchange(dataDir, token, QStringLiteral("purchase_save"), paidUnpriced, &error);
        check(refused.value(QStringLiteral("status")).toString() != QLatin1String("ok")
                  && refused.value(QStringLiteral("reason")).toString()
                         == QLatin1String("purchase-price-unknown"),
              "an order whose price is unknown cannot be paid at the counter",
              refused.value(QStringLiteral("reason")).toString());
    }

    // --- a payment written before the upgrade, behind a closed day ----------
    // Migration 30 says a supplier payment written before it was cash, on the
    // grounds that the old screen only took cash. That is a claim about
    // yesterday's data, so it is checked against a database built to look like
    // yesterday: a payment row with no method column, and a day closed on the
    // figures the program computed before the fix. An upgrade may add to that
    // database; it may not move a figure the shop has already signed off.
    {
        QJsonObject legacySupplierExtra;
        legacySupplierExtra.insert(QStringLiteral("name"), QStringLiteral("مورد قديم"));
        legacySupplierExtra.insert(QStringLiteral("opening_balance_piasters"), 5000);
        const QJsonObject legacySupplier =
            exchange(dataDir, token, QStringLiteral("supplier_save"), legacySupplierExtra, &error);
        const QString legacySupplierId = legacySupplier.value(QStringLiteral("supplier"))
                                             .toObject()
                                             .value(QStringLiteral("supplier_id"))
                                             .toString();
        check(!legacySupplierId.isEmpty(), "a supplier with an opening balance is written", error);

        // No method: this is the request the old screen sent.
        QJsonObject legacyPay;
        legacyPay.insert(QStringLiteral("supplier_id"), legacySupplierId);
        legacyPay.insert(QStringLiteral("amount_piasters"), 2000);
        const QJsonObject legacyPaid =
            exchange(dataDir, token, QStringLiteral("supplier_payment_save"), legacyPay, &error);
        check(legacyPaid.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "a payment is written the way the old screen wrote it", error);

        // Three more cash sales, so the drawer is comfortably in credit and the
        // day can be closed on a figure above zero.
        for (int i = 0; i < 3; ++i) {
            const QJsonObject extraSale =
                postSale(dataDir, token, QStringLiteral("cash"), 4500, &error);
            check(extraSale.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
                  "another cash sale posts", error);
        }

        // An open day: the 2000 in cash is money out and the drawer is expected
        // to be 2000 lighter for it.
        const QJsonObject openDay =
            exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const QJsonObject openFigures = openDay.value(QStringLiteral("preview")).toObject();
        const int expectedOpen = openFigures.value(QStringLiteral("expected_cash_piasters")).toInt();
        check(openFigures.value(QStringLiteral("closed")).toObject().isEmpty(),
              "the day is still open");
        check(openFigures.value(QStringLiteral("day_out_piasters")).toInt() == 7000,
              "an open day's money out carries the cash to the supplier",
              QString::number(openFigures.value(QStringLiteral("day_out_piasters")).toInt()));

        QJsonObject closeExtra;
        closeExtra.insert(QStringLiteral("day"), today);
        closeExtra.insert(QStringLiteral("counted_cash_piasters"), expectedOpen);
        const QJsonObject closed =
            exchange(dataDir, token, QStringLiteral("day_close_save"), closeExtra, &error);
        check(closed.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the day is closed on the drawer it expected", error);

        const QJsonObject afterClose =
            exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const QJsonObject closureBefore = afterClose.value(QStringLiteral("closed")).toObject();
        check(closureBefore.value(QStringLiteral("expected_cash_piasters")).toInt() == expectedOpen,
              "the close records the figure it was closed with",
              QString::number(
                  closureBefore.value(QStringLiteral("expected_cash_piasters")).toInt()));

        // Back to yesterday's shape: no method column, no migration row, and a
        // close written the way the program wrote them before this fix - the
        // 2000 paid to the supplier was not in the drawer figure at all.
        service.terminate();
        service.waitForFinished(5000);
        int legacyExpected = 0;
        QString legacyClosedAt;
        {
            QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("legacy-method-raw"));
            raw.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
            const bool opened = raw.open();
            check(opened, "the test can reach the database to take it back a version",
                  opened ? QString() : raw.lastError().text());
            if (opened) {
                QSqlQuery rebuild(raw);
                const bool built = rebuild.exec(QStringLiteral(
                    "CREATE TABLE supplier_payments_old (payment_id TEXT PRIMARY KEY,"
                    " supplier_id TEXT NOT NULL, amount_piasters INTEGER NOT NULL,"
                    " paid_at TEXT NOT NULL, note TEXT NOT NULL DEFAULT '',"
                    " staff_id TEXT NOT NULL DEFAULT '', staff_name TEXT NOT NULL DEFAULT '')"));
                const bool copied = built && rebuild.exec(QStringLiteral(
                    "INSERT INTO supplier_payments_old SELECT payment_id, supplier_id,"
                    " amount_piasters, paid_at, note, staff_id, staff_name"
                    " FROM supplier_payments"));
                const bool dropped = copied && rebuild.exec(
                    QStringLiteral("DROP TABLE supplier_payments"));
                const bool renamed = dropped && rebuild.exec(QStringLiteral(
                    "ALTER TABLE supplier_payments_old RENAME TO supplier_payments"));
                check(renamed, "the payment table loses its method column",
                      rebuild.lastError().text());
                rebuild.exec(QStringLiteral("DELETE FROM schema_migrations WHERE version = 30"));
                // The close as the old program wrote it: the supplier payment
                // was not in the drawer figure.
                legacyExpected = expectedOpen + 2000;
                legacyClosedAt = closureBefore.value(QStringLiteral("closed_at")).toString();
                QSqlQuery moveClose(raw);
                // The shop counted what the drawer really held - the figure
                // the program now computes - and the old close called the
                // difference a shortfall.
                const bool moved = moveClose.exec(
                    QStringLiteral("UPDATE day_closures SET expected_cash_piasters = %1,"
                                   " counted_cash_piasters = %2, difference_piasters = %3"
                                   " WHERE day = '%4'")
                        .arg(legacyExpected)
                        .arg(expectedOpen)
                        .arg(expectedOpen - legacyExpected)
                        .arg(today));
                check(moved, "the close is set to the figure the old program computed",
                      moveClose.lastError().text());
                raw.close();
            }
            QSqlDatabase::removeDatabase(QStringLiteral("legacy-method-raw"));
        }

        check(startService(&service, servicePath, dataDir, QString(), &error),
              "the service starts over the older database and upgrades it", error);
        QString upgradedToken;
        QString upgradedTokenError;
        check(dawak::shared::readToken(dataDir, &upgradedToken, &upgradedTokenError),
              "the token is readable after the upgrade", upgradedTokenError);
        token = upgradedToken;

        {
            QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("legacy-method-read"));
            raw.setDatabaseName(QDir(dataDir).filePath(QStringLiteral("dawak.db")));
            QString method;
            if (raw.open()) {
                QSqlQuery row(raw);
                if (row.exec(QStringLiteral("SELECT method FROM supplier_payments"
                                            " WHERE amount_piasters = 2000"))) {
                    if (row.next())
                        method = row.value(0).toString();
                }
                raw.close();
            }
            QSqlDatabase::removeDatabase(QStringLiteral("legacy-method-read"));
            check(method == QLatin1String("cash"),
                  "a payment written before the upgrade is cash", method);
        }

        const QJsonObject afterUpgrade =
            exchange(dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const QJsonObject closureAfter = afterUpgrade.value(QStringLiteral("closed")).toObject();
        check(closureAfter.value(QStringLiteral("expected_cash_piasters")).toInt() == legacyExpected,
              "the closed day keeps the figure it was closed with",
              QString::number(
                  closureAfter.value(QStringLiteral("expected_cash_piasters")).toInt()));
        check(closureAfter.value(QStringLiteral("counted_cash_piasters")).toInt()
                  == closureBefore.value(QStringLiteral("counted_cash_piasters")).toInt(),
              "and the cash that was counted",
              QString::number(
                  closureAfter.value(QStringLiteral("counted_cash_piasters")).toInt()));
        check(closureAfter.value(QStringLiteral("closed_at")).toString() == legacyClosedAt,
              "and it is still the same close, not a new one",
              closureAfter.value(QStringLiteral("closed_at")).toString());
        // What the day would look like if it were computed again is now the
        // corrected figure, and it differs from the close by the payment the
        // old program did not count. Pinned here because it is what the page
        // has to keep apart: the signed-off close, and the live figure.
        // The payments written under the old schema all come back as cash, so
        // the live figure is the corrected one and it is not the figure the
        // shop signed off. The two are pinned apart here: the page must never
        // show one in place of the other without saying which it is.
        const QJsonObject liveFigures = afterUpgrade.value(QStringLiteral("preview")).toObject();
        const int liveExpected =
            liveFigures.value(QStringLiteral("expected_cash_piasters")).toInt();
        check(liveExpected != legacyExpected,
              "the live figure for that day is recomputed and is not the signed-off close",
              QString::number(liveExpected));
    }

    // --- a supplier who owes the shop ---------------------------------------
    // An order paid in full at the counter, then partly returned: the shop is
    // owed money back. Before this the balance came out negative and the
    // supplier dropped out of the list entirely, so the credit vanished.
    {
        QJsonObject creditSupplierExtra;
        creditSupplierExtra.insert(QStringLiteral("name"),
                                   QStringLiteral("مخازن الدلتا للاختبار"));
        creditSupplierExtra.insert(QStringLiteral("terms"), QStringLiteral("cash"));
        const QJsonObject creditSupplier =
            exchange(dataDir, token, QStringLiteral("supplier_save"), creditSupplierExtra, &error);
        const QString creditSupplierId = creditSupplier.value(QStringLiteral("supplier"))
                                             .toObject()
                                             .value(QStringLiteral("supplier_id"))
                                             .toString();
        check(!creditSupplierId.isEmpty(), "a second supplier is recorded for the credit case",
              error);

        const QJsonObject beforeCredit = exchange(
            dataDir, token, QStringLiteral("supplier_balances"), QJsonObject(), &error);
        const int owedBeforeCredit =
            beforeCredit.value(QStringLiteral("total_piasters")).toInt();

        QJsonObject creditLine;
        creditLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-2"));
        creditLine.insert(QStringLiteral("quantity"), 2);
        creditLine.insert(QStringLiteral("unit_cost_piasters"), 1000);
        creditLine.insert(QStringLiteral("batch"), QStringLiteral("B-CREDIT"));
        creditLine.insert(QStringLiteral("expiry"), QStringLiteral("2028-01-31"));
        QJsonArray creditLines;
        creditLines.append(creditLine);
        QJsonObject creditOrderExtra;
        creditOrderExtra.insert(QStringLiteral("supplier_id"), creditSupplierId);
        creditOrderExtra.insert(QStringLiteral("paid_now"), true);
        creditOrderExtra.insert(QStringLiteral("lines"), creditLines);
        const QJsonObject creditOrder =
            exchange(dataDir, token, QStringLiteral("purchase_save"), creditOrderExtra, &error);
        const QString creditOrderId = creditOrder.value(QStringLiteral("purchase"))
                                          .toObject()
                                          .value(QStringLiteral("purchase_id"))
                                          .toString();
        check(!creditOrderId.isEmpty(), "an order is paid in full at the counter", error);
        QJsonObject creditReceive;
        creditReceive.insert(QStringLiteral("purchase_id"), creditOrderId);
        exchange(dataDir, token, QStringLiteral("purchase_receive"), creditReceive, &error);

        QJsonObject creditReturnLine;
        creditReturnLine.insert(QStringLiteral("medicine_id"), QStringLiteral("MED-2"));
        creditReturnLine.insert(QStringLiteral("quantity"), 1);
        QJsonArray creditReturnLines;
        creditReturnLines.append(creditReturnLine);
        QJsonObject creditReturnExtra;
        creditReturnExtra.insert(QStringLiteral("purchase_id"), creditOrderId);
        creditReturnExtra.insert(QStringLiteral("lines"), creditReturnLines);
        const QJsonObject creditReturn = exchange(
            dataDir, token, QStringLiteral("purchase_return_save"), creditReturnExtra, &error);
        check(creditReturn.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "one of the two units is returned", error);

        const QJsonObject creditBalances = exchange(
            dataDir, token, QStringLiteral("supplier_balances"), QJsonObject(), &error);
        QJsonObject creditRow;
        for (const QJsonValue &value :
             creditBalances.value(QStringLiteral("suppliers")).toArray()) {
            if (value.toObject().value(QStringLiteral("supplier_id")).toString()
                == creditSupplierId)
                creditRow = value.toObject();
        }
        check(!creditRow.isEmpty(), "a supplier in credit stays in the balance list",
              QStringLiteral("suppliers in the list: %1")
                  .arg(creditBalances.value(QStringLiteral("suppliers")).toArray().size()));
        check(creditRow.value(QStringLiteral("owed_piasters")).toInt() == -1000,
              "and its balance is the credit the shop is owed",
              QString::number(creditRow.value(QStringLiteral("owed_piasters")).toInt()));
        check(creditRow.value(QStringLiteral("credit_piasters")).toInt() == 1000,
              "named as a credit rather than a negative debt",
              QString::number(creditRow.value(QStringLiteral("credit_piasters")).toInt()));
        check(creditBalances.value(QStringLiteral("total_credit_piasters")).toInt() == 1000,
              "the credit is counted apart from what the shop owes",
              QString::number(
                  creditBalances.value(QStringLiteral("total_credit_piasters")).toInt()));
        // --- the money coming back ----------------------------------------
        // The last unit goes back and the supplier hands the cash over the
        // counter. The drawer ends the day heavier by it; before this the notes
        // came in and nothing recorded them, so the close read short by exactly
        // the refund with nothing on the page to explain it.
        const QJsonObject beforeRefund = exchange(
            dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const int expectedBeforeRefund =
            beforeRefund.value(QStringLiteral("preview"))
                .toObject()
                .value(QStringLiteral("expected_cash_piasters"))
                .toInt();

        QJsonObject cashReturnExtra = creditReturnExtra;
        cashReturnExtra.insert(QStringLiteral("refund_method"), QStringLiteral("cash"));
        const QJsonObject cashReturn = exchange(
            dataDir, token, QStringLiteral("purchase_return_save"), cashReturnExtra, &error);
        check(cashReturn.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the last unit goes back with the money handed over", error);

        const QJsonObject afterRefund = exchange(
            dataDir, token, QStringLiteral("day_close_preview"), previewExtra, &error);
        const QJsonObject afterRefundPreview =
            afterRefund.value(QStringLiteral("preview")).toObject();
        check(afterRefundPreview.value(QStringLiteral("expected_cash_piasters")).toInt()
                  == expectedBeforeRefund + 1000,
              "cash handed back by a supplier is in the drawer the same day",
              QStringLiteral("before %1, after %2")
                  .arg(expectedBeforeRefund)
                  .arg(afterRefundPreview.value(QStringLiteral("expected_cash_piasters")).toInt()));

        QJsonObject creditPageExtra;
        creditPageExtra.insert(QStringLiteral("supplier_id"), creditSupplierId);
        const QJsonObject afterRefundPage = exchange(
            dataDir, token, QStringLiteral("supplier_get"), creditPageExtra, &error);
        const QJsonObject afterRefundSupplier =
            afterRefundPage.value(QStringLiteral("supplier")).toObject();
        // One return's credit was settled in cash; the other is still owed.
        check(afterRefundSupplier.value(QStringLiteral("owed_piasters")).toInt() == -1000,
              "and the cash settled the credit it was paid against, and no more",
              QString::number(
                  afterRefundSupplier.value(QStringLiteral("owed_piasters")).toInt()));

        check(creditBalances.value(QStringLiteral("total_piasters")).toInt() == owedBeforeCredit,
              "and it does not net itself off another supplier's debt",
              QStringLiteral("before %1, after %2")
                  .arg(owedBeforeCredit)
                  .arg(creditBalances.value(QStringLiteral("total_piasters")).toInt()));
    }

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
