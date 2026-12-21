// The file the shop hands its accountant, tested as a file rather than as a
// button.
//
//   1. one row per movement in the period - a sale in, an expense out - and
//      nothing outside the period;
//   2. the money is written as a number Excel can add up: pounds and piasters,
//      never grouped with a comma;
//   3. the Arabic headers arrive as Arabic, which means the file starts with the
//      byte-order mark, and a note holding a comma and a quote cannot move the
//      columns;
//   4. the totals the service answers with are the totals in the file;
//   5. a period with nothing in it is refused and writes no file, and so is a
//      period that runs backwards or a day that is not a date.

#include "dawak/shared/service_protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QDate>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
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

QString today(int offsetDays = 0)
{
    return QDate::currentDate().addDays(offsetDays).toString(Qt::ISODate);
}

bool sellOnce(const QString &dataDir, const QString &token, int price, QString *error)
{
    QJsonObject medicine;
    medicine.insert(QStringLiteral("name_ar"), QStringLiteral("بانادول"));
    medicine.insert(QStringLiteral("name_en"), QStringLiteral("Panadol"));
    medicine.insert(QStringLiteral("price_piasters"), price);
    const QJsonObject saved =
        exchange(dataDir, token, QStringLiteral("medicine_save"), medicine, error);
    const QString id = saved.value(QStringLiteral("medicine_id")).toString();
    if (id.isEmpty())
        return false;
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), id);
    line.insert(QStringLiteral("quantity"), 1);
    QJsonArray lines;
    lines.append(line);
    QJsonObject post;
    post.insert(QStringLiteral("lines"), lines);
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    post.insert(QStringLiteral("payment"), payment);
    return exchange(dataDir, token, QStringLiteral("post_sale"), post, error)
               .value(QStringLiteral("status"))
               .toString()
           == QLatin1String("ok");
}

bool spend(const QString &dataDir, const QString &token, const QString &day, int piasters,
           const QString &note, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("spent_day"), day);
    fields.insert(QStringLiteral("category"), QStringLiteral("electricity"));
    fields.insert(QStringLiteral("amount_piasters"), piasters);
    fields.insert(QStringLiteral("note"), note);
    return exchange(dataDir, token, QStringLiteral("expense_save"), fields, error)
               .value(QStringLiteral("status"))
               .toString()
           == QLatin1String("ok");
}

QJsonObject exportPeriod(const QString &dataDir, const QString &token, const QString &from,
                         const QString &to, const QString &path, const QString &lang,
                         QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("from"), from);
    extra.insert(QStringLiteral("to"), to);
    extra.insert(QStringLiteral("path"), path);
    extra.insert(QStringLiteral("lang"), lang);
    return exchange(dataDir, token, QStringLiteral("accountant_export"), extra, error);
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
        std::fprintf(stderr, "usage: export_test --service PATH --work DIR\n");
        return 2;
    }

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

    // A day of trading: one sale of 1,234.50 and one electricity bill of 200.00
    // whose note holds the two characters that break a spreadsheet, a comma and
    // a quote.
    check(sellOnce(dataDir, token, 123450, &error), "a sale of 1,234.50 is posted", error);
    const QString awkward = QStringLiteral("كهرباء, \"شهر\" 12");
    check(spend(dataDir, token, today(), 20000, awkward, &error), "a bill of 200.00 is paid",
          error);

    // --- 1, 2 and 3. the file ----------------------------------------------
    const QString path = QDir(workDir).filePath(QStringLiteral("ledger-ar.csv"));
    const QJsonObject exported = exportPeriod(dataDir, token, today(-1), today(), path,
                                              QStringLiteral("ar"), &error);
    check(exported.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the period is exported", exported.value(QStringLiteral("reason")).toString() + error);
    check(exported.value(QStringLiteral("rows")).toInt() == 2, "two movements are in it",
          QString::number(exported.value(QStringLiteral("rows")).toInt()));
    check(QFileInfo(path).size() > 0, "the file is on the disk", path);

    QFile file(path);
    check(file.open(QIODevice::ReadOnly), "the file opens", path);
    const QByteArray bytes = file.readAll();
    file.close();
    check(bytes.startsWith("\xEF\xBB\xBF"),
          "it starts with the mark that makes Excel read the Arabic headers as Arabic");
    const QString content = QString::fromUtf8(bytes.mid(3));
    const QStringList rows = content.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    check(rows.size() == 3, "a header row and two movements",
          QString::number(rows.size()));
    check(rows.first().contains(QStringLiteral("\"التاريخ\""))
              && rows.first().contains(QStringLiteral("\"داخل\""))
              && rows.first().contains(QStringLiteral("\"خارج\"")),
          "the headers are the Arabic ones", rows.first());
    const QString saleRow = rows.at(1);
    check(saleRow.contains(QStringLiteral("\"1234.50\"")),
          "the sale's money is a plain number, not grouped with a comma", saleRow);
    check(saleRow.contains(QStringLiteral("\"بيع\"")), "and it is a sale", saleRow);
    const QString billRow = rows.at(2);
    check(billRow.contains(QStringLiteral("\"200.00\"")), "the bill is money out", billRow);
    // The note holds a comma and a quote. If the writer did not quote the field,
    // the row would have extra columns and the note would be cut in two.
    check(billRow.contains(QStringLiteral("\"كهرباء, \"\"شهر\"\" 12\"")),
          "a note with a comma and a quote stays one field", billRow);
    check(billRow.count(QStringLiteral("\",")) == 7,
          "and the row still has eight fields",
          QString::number(billRow.count(QStringLiteral("\",")) + 1));

    // --- 4. the totals are the file's totals -------------------------------
    check(exported.value(QStringLiteral("in_piasters")).toInt() == 123450,
          "the money in is the sale's",
          QString::number(exported.value(QStringLiteral("in_piasters")).toInt()));
    check(exported.value(QStringLiteral("out_piasters")).toInt() == 20000,
          "the money out is the bill's",
          QString::number(exported.value(QStringLiteral("out_piasters")).toInt()));

    // English headers, for an accountant who does not read Arabic.
    const QString englishPath = QDir(workDir).filePath(QStringLiteral("ledger-en.csv"));
    const QJsonObject english = exportPeriod(dataDir, token, today(), today(), englishPath,
                                             QStringLiteral("en"), &error);
    check(english.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the same period exports with English headers", error);
    QFile englishFile(englishPath);
    englishFile.open(QIODevice::ReadOnly);
    const QString englishText = QString::fromUtf8(englishFile.readAll().mid(3));
    englishFile.close();
    check(englishText.startsWith(QStringLiteral("\"Date\",\"Kind\"")),
          "which begin with Date and Kind", englishText.left(40));
    check(englishText.contains(QStringLiteral("\"sale\""))
              && englishText.contains(QStringLiteral("\"expense\"")),
          "and name the movements in English");

    // --- 5. what is refused ------------------------------------------------
    const QString emptyPath = QDir(workDir).filePath(QStringLiteral("empty.csv"));
    const QJsonObject empty =
        exportPeriod(dataDir, token, today(-30), today(-20), emptyPath, QStringLiteral("ar"),
                     &error);
    check(empty.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a period with nothing in it is refused",
          empty.value(QStringLiteral("reason")).toString());
    check(!QFile::exists(emptyPath), "and no empty file is left behind", emptyPath);
    const QJsonObject backwards =
        exportPeriod(dataDir, token, today(), today(-3), emptyPath, QStringLiteral("ar"), &error);
    check(backwards.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a period that runs backwards is refused",
          backwards.value(QStringLiteral("reason")).toString());
    const QJsonObject nonsense =
        exportPeriod(dataDir, token, QStringLiteral("18-12-2026"), today(), emptyPath,
                     QStringLiteral("ar"), &error);
    check(nonsense.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a day that is not a date is refused",
          nonsense.value(QStringLiteral("reason")).toString());

        // --- the medicine list --------------------------------------------------
    // A duplicated line in the file and a barcode the shop already has are
    // faults in the export, not rows to retype. Before this the later duplicate
    // silently renamed the medicine and kept the first one's price, and a
    // second medicine could take a barcode the shop already had, so a scan at
    // the till could sell the wrong box.
    {
        QJsonObject seeded;
        seeded.insert(QStringLiteral("name_ar"), QStringLiteral("باراسيتامول 500"));
        seeded.insert(QStringLiteral("name_en"), QStringLiteral("Paracetamol 500"));
        seeded.insert(QStringLiteral("price_piasters"), 4500);
        seeded.insert(QStringLiteral("barcode"), QStringLiteral("6221000000011"));
        const QJsonObject written =
            exchange(dataDir, token, QStringLiteral("medicine_save"), seeded, &error);
        check(written.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
              "a medicine with a barcode is in the catalogue", error);

        const QString listPath = QDir(workDir).filePath(QStringLiteral("medicines.csv"));
        QFile list(listPath);
        check(list.open(QIODevice::WriteOnly | QIODevice::Text), "the list is written", listPath);
        QTextStream out(&list);
        out.setCodec("UTF-8");
        out << "catalogue_id,name_ar,name_en,price_piasters,barcode,is_active\n";
        out << "NEW-1,أموكسيسيلين 250,Amoxicillin 250,6000,6221000000028,1\n";
        out << "NEW-1,مكرر,Dup,500,,1\n";
        out << "NEW-2,باراسيتامول 500,Paracetamol 500,9900,6221000000011,1\n";
        out << "NEW-3,دواء ثالث,Third,1200,,1\n";
        // The medicine saved a moment ago, in the file at a different price:
        // the row the preview has to name, because the shop keeps its own.
        out << written.value(QStringLiteral("medicine_id")).toString()
            << ",باراسيتامول 500,Paracetamol 500,9900,6221000000011,1\n";
        list.close();

        QJsonObject listExtra;
        listExtra.insert(QStringLiteral("path"), listPath);
        const QJsonObject previewed =
            exchange(dataDir, token, QStringLiteral("catalogue_preview"), listExtra, &error);
        check(previewed.value(QStringLiteral("duplicate_ids")).toInt() == 1,
              "a line repeating a medicine is counted apart",
              QString::number(previewed.value(QStringLiteral("duplicate_ids")).toInt()));
        check(previewed.value(QStringLiteral("barcode_taken")).toInt() == 1,
              "so is a barcode another medicine already has",
              QString::number(previewed.value(QStringLiteral("barcode_taken")).toInt()));
        // The count of price differences is not enough to act on: the preview
        // names the medicine and both prices, or the pharmacist has to hunt
        // through the file for the row it means.
        const QJsonArray priceRows =
            previewed.value(QStringLiteral("price_change_rows")).toArray();
        check(priceRows.size() == previewed.value(QStringLiteral("price_changes")).toInt(),
              "the named price differences are as many as the count says",
              QStringLiteral("%1 rows, count %2")
                  .arg(priceRows.size())
                  .arg(previewed.value(QStringLiteral("price_changes")).toInt()));
        const QJsonObject firstPrice = priceRows.isEmpty() ? QJsonObject() : priceRows.at(0).toObject();
        // The name is the file's own, in whichever script it carries; what the
        // test holds is that the row is named at all and named with the
        // medicine's number, not the encoding of the CSV the test just wrote.
        const QString named = firstPrice.value(QStringLiteral("name")).toString();
        check(!named.isEmpty() && named.endsWith(QStringLiteral("500")),
              "the row names the medicine the file disagrees about", named);
        check(firstPrice.value(QStringLiteral("yours")).toInt() == 4500
                  && firstPrice.value(QStringLiteral("file")).toInt() == 9900,
              "and carries both prices: his 45.00 and the file's 99.00",
              QStringLiteral("yours %1, file %2")
                  .arg(firstPrice.value(QStringLiteral("yours")).toInt())
                  .arg(firstPrice.value(QStringLiteral("file")).toInt()));

        const QJsonObject imported =
            exchange(dataDir, token, QStringLiteral("catalogue_import"), listExtra, &error);
        check(imported.value(QStringLiteral("imported")).toInt() == 3,
              "two new rows and the correction land, and the two faults are left out",
              QString::number(imported.value(QStringLiteral("imported")).toInt()));
        check(imported.value(QStringLiteral("new")).toInt()
                  == previewed.value(QStringLiteral("new")).toInt(),
              "and the preview promised exactly what the import did",
              QStringLiteral("preview %1, import %2")
                  .arg(previewed.value(QStringLiteral("new")).toInt())
                  .arg(imported.value(QStringLiteral("new")).toInt()));
    }

service.terminate();
    service.waitForFinished(5000);

    if (g_failures == 0)
        std::printf("\nall checks passed\n");
    else
        std::printf("\n%d check(s) failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
