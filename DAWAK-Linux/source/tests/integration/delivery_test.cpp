// Delivery, tested as records rather than as a screen.
//
// The order is a promise made on the telephone, so the test walks it:
//
//   1. an empty day has no orders and nothing to collect;
//   2. an order is saved with a name, a phone, an address, an area, its lines
//      and its fee, and its total is the catalogue's prices times the quantities;
//   3. it is listed for the day it was taken, and found by the phone that rings;
//   4. it moves through its five states, each stamping its own time, and the
//      driver's name is kept with the state that needed him;
//   5. the day's summary counts it once, in the state it ended in;
//   6. an order with no name and no phone, no lines, an unknown medicine, a
//      negative fee and a state that is not one of the five are each refused,
//      and none of them writes anything;
//   7. whether being delivered also posts a sale is one stored answer: with it
//      unwritten nothing is posted, and with it written the order posts a sale
//      through the till's own posting path and the day's takings count it.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDate>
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
    service->setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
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

QString addMedicine(const QString &dataDir, const QString &token, const QString &nameAr,
                    int price, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name_ar"), nameAr);
    fields.insert(QStringLiteral("price_piasters"), price);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("medicine_save"), fields, error);
    return reply.value(QStringLiteral("medicine_id")).toString();
}

QJsonObject orderFields(const QString &name, const QString &phone, const QString &address,
                        const QString &area, int fee, const QJsonArray &lines)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("customer_name"), name);
    fields.insert(QStringLiteral("phone"), phone);
    fields.insert(QStringLiteral("address"), address);
    fields.insert(QStringLiteral("area"), area);
    fields.insert(QStringLiteral("fee_piasters"), fee);
    fields.insert(QStringLiteral("lines"), lines);
    return fields;
}

QJsonObject orderLine(const QString &medicineId, int quantity)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    return line;
}

QJsonObject orders(const QString &dataDir, const QString &token, const QString &status,
                   QString *error)
{
    QJsonObject extra;
    if (!status.isEmpty())
        extra.insert(QStringLiteral("status"), status);
    return exchange(dataDir, token, QStringLiteral("delivery_list"), extra, error);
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
        std::fprintf(stderr, "usage: delivery_test --service PATH --work DIR\n");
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

    // --- 1. an empty day -----------------------------------------------------
    const QJsonObject empty = orders(dataDir, token, QString(), &error);
    check(empty.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "an empty day still answers the delivery list", error);
    check(empty.value(QStringLiteral("orders")).toArray().isEmpty(),
          "and lists no order");
    check(empty.value(QStringLiteral("summary")).toObject().value(QStringLiteral("orders")).toInt()
              == 0,
          "with nothing to collect");

    // --- 2. an order ---------------------------------------------------------
    const QString panadol = addMedicine(dataDir, token, QStringLiteral("بانادول"), 4500, &error);
    const QString amox = addMedicine(dataDir, token, QStringLiteral("إيباموكس"), 8000, &error);
    check(!panadol.isEmpty() && !amox.isEmpty(), "two medicines to order", error);

    QJsonArray lines;
    lines.append(orderLine(panadol, 2));
    lines.append(orderLine(amox, 1));
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("delivery_save"),
                 orderFields(QStringLiteral("منى عبد الله"), QStringLiteral("01001234567"),
                             QStringLiteral("شارع البحر، الدور الثالث"),
                             QStringLiteral("أول المدينة"), 1000, lines),
                 &error);
    const QJsonObject order = saved.value(QStringLiteral("order")).toObject();
    const QString orderId = order.value(QStringLiteral("order_id")).toString();
    check(!orderId.isEmpty(), "an order is saved", error);
    check(order.value(QStringLiteral("status")).toString() == QLatin1String("new"),
          "and it starts new", order.value(QStringLiteral("status")).toString());
    check(order.value(QStringLiteral("number")).toInt() == 1,
          "with the day's first number", QString::number(order.value(QStringLiteral("number")).toInt()));
    check(order.value(QStringLiteral("total_piasters")).toInt() == 2 * 4500 + 8000,
          "its total is the catalogue's prices times the quantities, 170.00",
          QString::number(order.value(QStringLiteral("total_piasters")).toInt()));
    check(order.value(QStringLiteral("fee_piasters")).toInt() == 1000,
          "and the fee is the one agreed, 10.00",
          QString::number(order.value(QStringLiteral("fee_piasters")).toInt()));
    check(order.value(QStringLiteral("lines")).toArray().size() == 2,
          "with its two lines", QString::number(order.value(QStringLiteral("lines")).toArray().size()));
    check(order.value(QStringLiteral("area")).toString() == QStringLiteral("أول المدينة"),
          "and the area the driver needs", order.value(QStringLiteral("area")).toString());

    // --- 3. the day's list, and the phone that rings ------------------------
    const QJsonObject dayList = orders(dataDir, token, QString(), &error);
    check(dayList.value(QStringLiteral("orders")).toArray().size() == 1,
          "the order is on the day it was taken",
          QString::number(dayList.value(QStringLiteral("orders")).toArray().size()));
    QJsonObject byPhone;
    byPhone.insert(QStringLiteral("query"), QStringLiteral("01001234567"));
    const QJsonObject found =
        exchange(dataDir, token, QStringLiteral("delivery_list"), byPhone, &error);
    check(found.value(QStringLiteral("orders")).toArray().size() == 1,
          "and it is found by the phone that rings",
          QString::number(found.value(QStringLiteral("orders")).toArray().size()));
    check(dayList.value(QStringLiteral("summary"))
                  .toObject()
                  .value(QStringLiteral("value_piasters"))
                  .toInt()
              == 2 * 4500 + 8000,
          "the day's summary carries its value",
          QString::number(dayList.value(QStringLiteral("summary"))
                              .toObject()
                              .value(QStringLiteral("value_piasters"))
                              .toInt()));

    // --- 4. the five states --------------------------------------------------
    struct Move
    {
        const char *status;
        const char *stamp;
        const char *what;
    };
    const QVector<Move> moves = {{"preparing", "preparing_at", "the order starts being prepared"},
                                 {"out", "out_at", "it leaves with the driver"},
                                 {"delivered", "delivered_at", "and it is delivered"}};
    for (const Move &move : moves) {
        QJsonObject request;
        request.insert(QStringLiteral("order_id"), orderId);
        request.insert(QStringLiteral("status"), QString::fromLatin1(move.status));
        if (QLatin1String(move.status) == QLatin1String("out"))
            request.insert(QStringLiteral("driver"), QStringLiteral("محمود"));
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("delivery_status"), request, &error);
        const QJsonObject moved = reply.value(QStringLiteral("order")).toObject();
        check(moved.value(QStringLiteral("status")).toString() == QString::fromLatin1(move.status),
              QString::fromLatin1(move.what), reply.value(QStringLiteral("reason")).toString());
        check(!moved.value(QString::fromLatin1(move.stamp)).toString().isEmpty(),
              QStringLiteral("with the time it happened"));
    }
    const QJsonObject delivered =
        exchange(dataDir, token, QStringLiteral("delivery_get"),
                 QJsonObject{{QStringLiteral("order_id"), orderId}}, &error)
            .value(QStringLiteral("order"))
            .toObject();
    check(delivered.value(QStringLiteral("driver")).toString() == QStringLiteral("محمود"),
          "the driver's name stays with the order",
          delivered.value(QStringLiteral("driver")).toString());

    // --- 5. the summary counts it in the state it ended in ------------------
    const QJsonObject afterMove = orders(dataDir, token, QString(), &error);
    const QJsonObject byStatus = afterMove.value(QStringLiteral("summary"))
                                     .toObject()
                                     .value(QStringLiteral("by_status"))
                                     .toObject();
    check(byStatus.value(QStringLiteral("delivered")).toObject().value(QStringLiteral("orders")).toInt()
              == 1,
          "the day counts it as delivered");
    check(byStatus.value(QStringLiteral("new")).toObject().value(QStringLiteral("orders")).toInt()
              == 0,
          "and not as new");

    // --- 6. what is refused --------------------------------------------------
    struct Case
    {
        QJsonObject fields;
        const char *what;
    };
    const QVector<Case> cases = {
        {orderFields(QString(), QString(), QStringLiteral("شارع"), QStringLiteral("أول المدينة"),
                     0, lines),
         "an order with no name and no phone is refused"},
        {orderFields(QStringLiteral("منى"), QStringLiteral("01001234567"), QString(), QString(),
                     0, QJsonArray()),
         "an order with no lines is refused"},
        {orderFields(QStringLiteral("منى"), QStringLiteral("01001234567"), QString(), QString(),
                     -500, lines),
         "a negative fee is refused"},
        {orderFields(QStringLiteral("منى"), QStringLiteral("01001234567"), QString(), QString(), 0,
                     QJsonArray{orderLine(QStringLiteral("no-such-medicine"), 1)}),
         "an unknown medicine is refused"},
    };
    for (const Case &one : cases) {
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("delivery_save"), one.fields, &error);
        check(reply.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
              QString::fromLatin1(one.what), reply.value(QStringLiteral("reason")).toString());
    }
    QJsonObject badStatus;
    badStatus.insert(QStringLiteral("order_id"), orderId);
    badStatus.insert(QStringLiteral("status"), QStringLiteral("lost"));
    const QJsonObject statusReply =
        exchange(dataDir, token, QStringLiteral("delivery_status"), badStatus, &error);
    check(statusReply.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a state that is not one of the five is refused",
          statusReply.value(QStringLiteral("reason")).toString());
    const QJsonObject afterRefusals = orders(dataDir, token, QString(), &error);
    check(afterRefusals.value(QStringLiteral("orders")).toArray().size() == 1,
          "and none of the refusals wrote an order",
          QString::number(afterRefusals.value(QStringLiteral("orders")).toArray().size()));

    // --- 7. a delivered order posts its sale, and the shop can stop it -----
    // The order above was delivered with nobody having answered anything, and
    // it posted its sale: the customer paid the driver at the door, so the
    // money is the shop's and the takings would be short without it. That is
    // the default, and it is checked here so a later change cannot quietly
    // leave a delivery out of the day.
    check(!delivered.value(QStringLiteral("sale_id")).toString().isEmpty(),
          "a delivered order posts its sale with no answer given",
          delivered.value(QStringLiteral("sale_id")).toString());
    QJsonObject summaryExtra;
    summaryExtra.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
    const QJsonObject firstDay =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(firstDay.value(QStringLiteral("sale_count")).toInt() == 1,
          "and the day counts it as one sale",
          QString::number(firstDay.value(QStringLiteral("sale_count")).toInt()));
    check(firstDay.value(QStringLiteral("total_piasters")).toInt() == 18000,
          "at the order's total plus the fare the customer handed over",
          QString::number(firstDay.value(QStringLiteral("total_piasters")).toInt()));

    // The order that posted its sale cannot be rewritten under it. The driver
    // is sent for a total the till never took if it can, and the shelf has
    // already given up the units the sale counted.
    QJsonArray changedLines;
    changedLines.append(orderLine(panadol, 5));
    QJsonObject rewrite = orderFields(QStringLiteral("منى عبد الله"),
                                      QStringLiteral("01001234567"),
                                      QStringLiteral("شارع البحر، الدور الثالث"),
                                      QStringLiteral("أول المدينة"), 3000, changedLines);
    rewrite.insert(QStringLiteral("order_id"), orderId);
    const QJsonObject rewritten =
        exchange(dataDir, token, QStringLiteral("delivery_save"), rewrite, &error);
    check(rewritten.value(QStringLiteral("status")).toString() == QLatin1String("refused")
              && rewritten.value(QStringLiteral("reason")).toString()
                     .startsWith(QLatin1String("delivery-sale-posted")),
          "a delivered order's lines and fare cannot be changed under its sale",
          rewritten.value(QStringLiteral("reason")).toString());
    const QJsonObject stillTheSame =
        exchange(dataDir, token, QStringLiteral("delivery_get"),
                 QJsonObject{{QStringLiteral("order_id"), orderId}}, &error)
            .value(QStringLiteral("order"))
            .toObject();
    check(stillTheSame.value(QStringLiteral("total_piasters")).toInt() == 2 * 4500 + 8000
              && stillTheSame.value(QStringLiteral("fee_piasters")).toInt() == 1000,
          "and the order still says what the sale counted",
          QString::number(stillTheSame.value(QStringLiteral("total_piasters")).toInt()));

    // The fare is a line of the sale, not a footnote: the slip prints it under
    // the medicines and the takings above count it. It is not a medicine, so it
    // carries no stock and no units, and it cannot be given back.
    const QJsonArray firstLines =
        exchange(dataDir, token, QStringLiteral("get_sale"),
                 QJsonObject{{QStringLiteral("sale_id"),
                              delivered.value(QStringLiteral("sale_id")).toString()}},
                 &error)
            .value(QStringLiteral("sale"))
            .toObject()
            .value(QStringLiteral("lines"))
            .toArray();
    check(firstLines.size() == 3, "the sale carries its two medicines and the fare",
          QString::number(firstLines.size()));
    const QJsonObject fareLine =
        firstLines.isEmpty() ? QJsonObject() : firstLines.last().toObject();
    check(fareLine.value(QStringLiteral("kind")).toString() == QLatin1String("charge"),
          "and the last line is a charge, not a medicine",
          fareLine.value(QStringLiteral("kind")).toString());
    check(fareLine.value(QStringLiteral("line_total_piasters")).toInt() == 1000,
          "for the fare the order carries",
          QString::number(fareLine.value(QStringLiteral("line_total_piasters")).toInt()));
    check(fareLine.value(QStringLiteral("returnable_quantity")).toInt() == 0,
          "and nothing on it can be given back",
          QString::number(fareLine.value(QStringLiteral("returnable_quantity")).toInt()));

    // Turned off, a delivered order stays out of the takings and the fare stays
    // on the order alone. The switch is the shop's, so this is the state a shop
    // that wants the delivery off its takings gets.
    QJsonObject answer;
    answer.insert(QStringLiteral("delivery_posts_sale"), QStringLiteral("0"));
    const QJsonObject savedAnswer =
        exchange(dataDir, token, QStringLiteral("settings_save"), answer, &error);
    check(savedAnswer.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the shop's answer is stored", savedAnswer.value(QStringLiteral("reason")).toString());
    const QJsonObject secondOrder =
        exchange(dataDir, token, QStringLiteral("delivery_save"),
                 orderFields(QStringLiteral("منى"), QStringLiteral("01001234567"),
                             QStringLiteral("شارع"), QStringLiteral("أول المدينة"), 1500, lines),
                 &error)
            .value(QStringLiteral("order"))
            .toObject();
    QJsonObject toDelivered;
    toDelivered.insert(QStringLiteral("order_id"),
                       secondOrder.value(QStringLiteral("order_id")).toString());
    toDelivered.insert(QStringLiteral("status"), QStringLiteral("delivered"));
    const QJsonObject notPosted = exchange(dataDir, token, QStringLiteral("delivery_status"),
                                           toDelivered, &error)
                                      .value(QStringLiteral("order"))
                                      .toObject();
    check(notPosted.value(QStringLiteral("sale_id")).toString().isEmpty(),
          "with the switch off, a delivered order posts no sale",
          notPosted.value(QStringLiteral("sale_id")).toString());
    check(notPosted.value(QStringLiteral("fee_piasters")).toInt() == 1500,
          "and the fare stays on the order",
          QString::number(notPosted.value(QStringLiteral("fee_piasters")).toInt()));
    const QJsonObject secondDay =
        exchange(dataDir, token, QStringLiteral("sale_summary"), summaryExtra, &error);
    check(secondDay.value(QStringLiteral("sale_count")).toInt() == 1,
          "the day's takings still count only the first delivery",
          QString::number(secondDay.value(QStringLiteral("sale_count")).toInt()));
    check(secondDay.value(QStringLiteral("total_piasters")).toInt() == 18000,
          "at the figure it had before the second delivery",
          QString::number(secondDay.value(QStringLiteral("total_piasters")).toInt()));

    // --- 8. one delivery, one sale -----------------------------------------
    // The gate this section guards: a delivery that is marked delivered twice,
    // or delivered again after a restart, or retried after a write that failed,
    // must still leave one sale, one fare line and one set of stock movements,
    // and a delivery that is undone must take its sale with it.
    QJsonObject switchedOn;
    switchedOn.insert(QStringLiteral("delivery_posts_sale"), QStringLiteral("1"));
    exchange(dataDir, token, QStringLiteral("settings_save"), switchedOn, &error);

    auto dayFigures = [&dataDir, &token, &error](int *count, int *total) {
        QJsonObject extra;
        extra.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
        const QJsonObject reply =
            exchange(dataDir, token, QStringLiteral("sale_summary"), extra, &error);
        *count = reply.value(QStringLiteral("sale_count")).toInt();
        *total = reply.value(QStringLiteral("total_piasters")).toInt();
    };
    auto moveOrder = [&dataDir, &token, &error](const QString &orderId, const QString &state) {
        QJsonObject extra;
        extra.insert(QStringLiteral("order_id"), orderId);
        extra.insert(QStringLiteral("status"), state);
        return exchange(dataDir, token, QStringLiteral("delivery_status"), extra, &error)
            .value(QStringLiteral("order"))
            .toObject();
    };
    auto saleLines = [&dataDir, &token, &error](const QString &saleId) {
        QJsonObject extra;
        extra.insert(QStringLiteral("sale_id"), saleId);
        return exchange(dataDir, token, QStringLiteral("get_sale"), extra, &error)
            .value(QStringLiteral("sale"))
            .toObject()
            .value(QStringLiteral("lines"))
            .toArray();
    };
    auto chargeLines = [](const QJsonArray &rows) {
        int count = 0;
        for (const QJsonValue &row : rows)
            if (row.toObject().value(QStringLiteral("kind")).toString() == QLatin1String("charge"))
                ++count;
        return count;
    };
    auto shelfUnits = [&dataDir, &token, &error](const QString &medicineId) {
        QJsonObject extra;
        extra.insert(QStringLiteral("medicine_id"), medicineId);
        const QJsonObject shelf =
            exchange(dataDir, token, QStringLiteral("stock_for"), extra, &error)
                .value(QStringLiteral("shelf"))
                .toObject();
        int units = 0;
        for (const QJsonValue &lot : shelf.value(QStringLiteral("lots")).toArray())
            units += lot.toObject().value(QStringLiteral("quantity")).toInt();
        return units;
    };

    int dayCount = 0;
    int dayTotal = 0;
    dayFigures(&dayCount, &dayTotal);
    const QString firstOrder = delivered.value(QStringLiteral("order_id")).toString();
    const QString firstSale = delivered.value(QStringLiteral("sale_id")).toString();
    check(dayCount == 1 && dayTotal == 18000, "the day starts this section at one sale of 18,000",
          QStringLiteral("%1 / %2").arg(dayCount).arg(dayTotal));

    // The same order marked delivered a second time: the order already carries
    // its sale, so nothing is posted again.
    const QJsonObject twice = moveOrder(firstOrder, QStringLiteral("delivered"));
    check(twice.value(QStringLiteral("sale_id")).toString() == firstSale,
          "delivered twice is still the same one sale",
          twice.value(QStringLiteral("sale_id")).toString());
    int twiceCount = 0;
    int twiceTotal = 0;
    dayFigures(&twiceCount, &twiceTotal);
    check(twiceCount == 1 && twiceTotal == 18000, "and the day's takings do not move",
          QStringLiteral("%1 / %2").arg(twiceCount).arg(twiceTotal));
    check(chargeLines(saleLines(firstSale)) == 1, "the sale carries one fare line, not two",
          QString::number(chargeLines(saleLines(firstSale))));

    // The same again with the program restarted in between: the guard is the
    // sale id written with the sale, not anything the window remembers.
    service.terminate();
    service.waitForFinished(5000);
    const bool restarted = startService(&service, servicePath, dataDir, &error);
    check(restarted, "the program restarts on the same data", error);
    const QJsonObject afterRestart = moveOrder(firstOrder, QStringLiteral("delivered"));
    check(afterRestart.value(QStringLiteral("sale_id")).toString() == firstSale,
          "a restart between two deliveries still leaves one sale",
          afterRestart.value(QStringLiteral("sale_id")).toString());
    int restartCount = 0;
    int restartTotal = 0;
    dayFigures(&restartCount, &restartTotal);
    check(restartCount == 1 && restartTotal == 18000, "and the day still reads one sale of 18,000",
          QStringLiteral("%1 / %2").arg(restartCount).arg(restartTotal));

    // A post that fails and is retried. A medicine counted on the shelf with one
    // unit, an order for two: the delivery stands - the driver did come back -
    // but no sale is posted, nothing is half written, and the retry after the
    // stock arrives posts exactly one sale.
    const QString scarce = addMedicine(dataDir, token, QStringLiteral("دواء ناقص"), 500, &error);
    QJsonObject firstLot;
    firstLot.insert(QStringLiteral("medicine_id"), scarce);
    firstLot.insert(QStringLiteral("quantity"), 1);
    firstLot.insert(QStringLiteral("expiry_date"), QDate::currentDate().addYears(2).toString(Qt::ISODate));
    firstLot.insert(QStringLiteral("batch"), QStringLiteral("B-9"));
    exchange(dataDir, token, QStringLiteral("receive_stock"), firstLot, &error);
    QJsonArray scarceLines;
    scarceLines.append(orderLine(scarce, 2));
    const QJsonObject scarceOrder =
        exchange(dataDir, token, QStringLiteral("delivery_save"),
                 orderFields(QStringLiteral("سلمى"), QStringLiteral("01112223334"),
                             QStringLiteral("شارع"), QStringLiteral("أول المدينة"), 700, scarceLines),
                 &error)
            .value(QStringLiteral("order"))
            .toObject();
    const QString scarceId = scarceOrder.value(QStringLiteral("order_id")).toString();
    const QJsonObject failedPost = moveOrder(scarceId, QStringLiteral("delivered"));
    check(failedPost.value(QStringLiteral("sale_id")).toString().isEmpty(),
          "a delivery the shelf cannot cover posts no sale",
          failedPost.value(QStringLiteral("sale_error")).toString());
    check(!failedPost.value(QStringLiteral("sale_error")).toString().isEmpty(),
          "and says why on the order", failedPost.value(QStringLiteral("sale_error")).toString());
    int failedCount = 0;
    int failedTotal = 0;
    dayFigures(&failedCount, &failedTotal);
    check(failedCount == 1 && failedTotal == 18000, "with the takings untouched",
          QStringLiteral("%1 / %2").arg(failedCount).arg(failedTotal));
    check(shelfUnits(scarce) == 1, "and the shelf still holds its one unit",
          QString::number(shelfUnits(scarce)));

    QJsonObject moreStock;
    moreStock.insert(QStringLiteral("medicine_id"), scarce);
    moreStock.insert(QStringLiteral("quantity"), 5);
    moreStock.insert(QStringLiteral("expiry_date"), QDate::currentDate().addYears(2).toString(Qt::ISODate));
    moreStock.insert(QStringLiteral("batch"), QStringLiteral("B-10"));
    exchange(dataDir, token, QStringLiteral("receive_stock"), moreStock, &error);
    const QJsonObject retried = moveOrder(scarceId, QStringLiteral("delivered"));
    const QString scarceSale = retried.value(QStringLiteral("sale_id")).toString();
    check(!scarceSale.isEmpty(), "the retry posts the sale it could not post before", scarceSale);
    int retryCount = 0;
    int retryTotal = 0;
    dayFigures(&retryCount, &retryTotal);
    check(retryCount == 2 && retryTotal == 19700,
          "the day counts it once: 18,000 plus 1,700 with the fare",
          QStringLiteral("%1 / %2").arg(retryCount).arg(retryTotal));
    check(saleLines(scarceSale).size() == 2 && chargeLines(saleLines(scarceSale)) == 1,
          "with one medicine line and one fare line",
          QString::number(saleLines(scarceSale).size()));
    check(shelfUnits(scarce) == 4, "and the shelf went down by the two it sold",
          QString::number(shelfUnits(scarce)));
    const QJsonObject retriedAgain = moveOrder(scarceId, QStringLiteral("delivered"));
    check(retriedAgain.value(QStringLiteral("sale_id")).toString() == scarceSale,
          "delivering it once more posts nothing", retriedAgain.value(QStringLiteral("sale_id")).toString());
    check(shelfUnits(scarce) == 4, "and takes nothing more off the shelf",
          QString::number(shelfUnits(scarce)));

    // Undoing the delivery: the sale goes with it, the medicines come back once
    // and the day's takings drop by exactly that sale.
    const QJsonObject undone = moveOrder(scarceId, QStringLiteral("out"));
    check(undone.value(QStringLiteral("sale_id")).toString().isEmpty(),
          "an undone delivery no longer points at a sale",
          undone.value(QStringLiteral("sale_id")).toString());
    int undoneCount = 0;
    int undoneTotal = 0;
    dayFigures(&undoneCount, &undoneTotal);
    // The sale is still on the day's record, and the void is the document that
    // took its money back out: two sales posted, one voided, 18,000 taken.
    check(undoneCount == 2 && undoneTotal == 18000,
          "and the takings drop by exactly that sale, back to 18,000",
          QStringLiteral("%1 / %2").arg(undoneCount).arg(undoneTotal));
    QJsonObject undoneDayExtra;
    undoneDayExtra.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
    const QJsonObject undoneDay =
        exchange(dataDir, token, QStringLiteral("sale_summary"), undoneDayExtra, &error);
    check(undoneDay.value(QStringLiteral("void_count")).toInt() == 1,
          "with one void on the day, naming the sale it reversed",
          QString::number(undoneDay.value(QStringLiteral("void_count")).toInt()));
    check(shelfUnits(scarce) == 6, "with the two units back on the shelf once",
          QString::number(shelfUnits(scarce)));

    // An order whose fare was never collected carries none: the sale it posts is
    // its medicines alone, and no fare line appears on it.
    QJsonArray freeLines;
    freeLines.append(orderLine(panadol, 1));
    const QJsonObject freeOrder =
        exchange(dataDir, token, QStringLiteral("delivery_save"),
                 orderFields(QStringLiteral("هدى"), QStringLiteral("01099887766"),
                             QStringLiteral("شارع"), QStringLiteral("أول المدينة"), 0, freeLines),
                 &error)
            .value(QStringLiteral("order"))
            .toObject();
    const QJsonObject freeDelivered =
        moveOrder(freeOrder.value(QStringLiteral("order_id")).toString(),
                  QStringLiteral("delivered"));
    const QString freeSale = freeDelivered.value(QStringLiteral("sale_id")).toString();
    check(!freeSale.isEmpty(), "an order with no fare still posts its sale", freeSale);
    check(chargeLines(saleLines(freeSale)) == 0, "and carries no fare line at all",
          QString::number(chargeLines(saleLines(freeSale))));
    int freeCount = 0;
    int freeTotal = 0;
    dayFigures(&freeCount, &freeTotal);
    check(freeCount == 3 && freeTotal == 18000 + 4500,
          "the day takes in the medicines and no fare",
          QStringLiteral("%1 / %2").arg(freeCount).arg(freeTotal));

    // --- a move from a screen that has gone stale ---------------------------
    // Two people looking at the same order: the second one to press is told the
    // order moved, instead of undoing the first one's work with a state it read
    // minutes ago.
    {
        QJsonArray staleLines;
        staleLines.append(orderLine(panadol, 1));
        const QJsonObject staleOrder =
            exchange(dataDir, token, QStringLiteral("delivery_save"),
                     orderFields(QStringLiteral("سامي"), QStringLiteral("01011223344"),
                                 QStringLiteral("شارع"), QStringLiteral("أول المدينة"), 0,
                                 staleLines),
                     &error)
                .value(QStringLiteral("order"))
                .toObject();
        const QString staleId = staleOrder.value(QStringLiteral("order_id")).toString();
        moveOrder(staleId, QStringLiteral("out"));
        QJsonObject staleRequest;
        staleRequest.insert(QStringLiteral("order_id"), staleId);
        staleRequest.insert(QStringLiteral("status"), QStringLiteral("preparing"));
        staleRequest.insert(QStringLiteral("expected_status"), QStringLiteral("new"));
        const QJsonObject staleReply =
            exchange(dataDir, token, QStringLiteral("delivery_status"), staleRequest, &error);
        check(staleReply.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
              "a move from a stale screen is refused",
              staleReply.value(QStringLiteral("status")).toString());
        check(staleReply.value(QStringLiteral("reason")).toString().startsWith(
                  QStringLiteral("delivery-changed")),
              "and it says the order changed",
              staleReply.value(QStringLiteral("reason")).toString());
    }

    // --- a closed day cannot be rewritten by dragging a status back ---------
    // The day is signed off at the close. Undoing a sale it counted would make
    // the closed figures and the sales behind them disagree, and the difference
    // would look like a cashier who took it.
    {
        QJsonObject closeRequest;
        closeRequest.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
        closeRequest.insert(QStringLiteral("counted_cash_piasters"), 0);
        const QJsonObject closed =
            exchange(dataDir, token, QStringLiteral("day_close_save"), closeRequest, &error);
        check(closed.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the day is closed", error);
        QJsonObject rewriteRequest;
        rewriteRequest.insert(QStringLiteral("order_id"),
                              freeOrder.value(QStringLiteral("order_id")).toString());
        rewriteRequest.insert(QStringLiteral("status"), QStringLiteral("returned"));
        const QJsonObject rewriteReply =
            exchange(dataDir, token, QStringLiteral("delivery_status"), rewriteRequest, &error);
        check(rewriteReply.value(QStringLiteral("status")).toString() != QLatin1String("ok"),
              "a delivered order cannot be dragged back over a closed day",
              rewriteReply.value(QStringLiteral("status")).toString());
        check(rewriteReply.value(QStringLiteral("reason")).toString().startsWith(
                  QStringLiteral("day-closed")),
              "and the refusal names the closed day",
              rewriteReply.value(QStringLiteral("reason")).toString());
    }

    // --- the day's deliveries name the ones that posted no sale -------------
    // The money the shop took and the till did not see has to be countable, or
    // the day reads short with nothing to explain it.
    {
        // An order asking for more of a counted medicine than the shelf holds:
        // the delivery stands - the driver did come back - and the sale cannot
        // post, which is the case the count exists for.
        QJsonArray lateLines;
        lateLines.append(orderLine(scarce, 500));
        const QJsonObject lateOrder =
            exchange(dataDir, token, QStringLiteral("delivery_save"),
                     orderFields(QStringLiteral("نادية"), QStringLiteral("01055667788"),
                                 QStringLiteral("شارع"), QStringLiteral("أول المدينة"), 0,
                                 lateLines),
                     &error)
                .value(QStringLiteral("order"))
                .toObject();
        const QJsonObject lateDelivered =
            moveOrder(lateOrder.value(QStringLiteral("order_id")).toString(),
                      QStringLiteral("delivered"));
        check(lateDelivered.value(QStringLiteral("sale_id")).toString().isEmpty(),
              "an order the shelf cannot cover posts no sale",
              lateDelivered.value(QStringLiteral("sale_id")).toString());
        check(!lateDelivered.value(QStringLiteral("sale_error")).toString().isEmpty(),
              "and says so on the order itself",
              lateDelivered.value(QStringLiteral("sale_error")).toString());
    }
    {
        QJsonObject summaryRequest;
        summaryRequest.insert(QStringLiteral("day"), QDate::currentDate().toString(Qt::ISODate));
        // The day's deliveries come back with their summary on the list, which
        // is where a screen reads it.
        const QJsonObject list = exchange(dataDir, token, QStringLiteral("delivery_list"),
                                          summaryRequest, &error);
        const QJsonObject summary = list.value(QStringLiteral("summary")).toObject();
        check(list.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "the day's deliveries are counted", error);
        check(summary.contains(QStringLiteral("unposted_orders")),
              "and the count of deliveries that posted no sale is part of it");
        check(summary.value(QStringLiteral("unposted_orders")).toInt() >= 1,
              "with the order that could not post named in it",
              QString::number(summary.value(QStringLiteral("unposted_orders")).toInt()));
    }

    service.terminate();
    service.waitForFinished(5000);
    std::printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
