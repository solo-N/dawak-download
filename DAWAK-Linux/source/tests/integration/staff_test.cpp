// The people who work the till, tested as records rather than as a screen.
//
// A pharmacy is not one person, so the test walks the account:
//
//   1. a new shop has no staff and nobody signed in, but it does have the three
//      roles and the pages each of them may open;
//   2. an account is saved with a name, a phone, a role and a PIN, and the PIN
//      is never handed back - only whether one exists;
//   3. a wrong PIN is refused and leaves nobody signed in, a right one signs the
//      account in, and the sale posted afterwards carries that account's name;
//   4. a second account signs in, posts its own sale, and the two sales say
//      different names - the sale follows the person, not the shop;
//   5. a PIN that is too short, not digits, a duplicate name, an unknown role,
//      a new account with no PIN and removing the last owner are each refused,
//      and none of them writes anything;
//   6. the pages a role may open are the shop's to change, and the owner keeps
//      every page even when the request leaves them out.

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

QJsonObject staffFields(const QString &staffId, const QString &name, const QString &phone,
                        const QString &role, const QString &pin)
{
    QJsonObject fields;
    if (!staffId.isEmpty())
        fields.insert(QStringLiteral("staff_id"), staffId);
    fields.insert(QStringLiteral("name"), name);
    fields.insert(QStringLiteral("phone"), phone);
    fields.insert(QStringLiteral("role"), role);
    if (!pin.isNull())
        fields.insert(QStringLiteral("pin"), pin);
    return fields;
}

QJsonObject saveStaff(const QString &dataDir, const QString &token, const QJsonObject &fields,
                      QString *error)
{
    return exchange(dataDir, token, QStringLiteral("staff_save"), fields, error);
}

QJsonObject signIn(const QString &dataDir, const QString &token, const QString &staffId,
                   const QString &pin, QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("staff_id"), staffId);
    fields.insert(QStringLiteral("pin"), pin);
    return exchange(dataDir, token, QStringLiteral("staff_sign_in"), fields, error);
}

QString addMedicine(const QString &dataDir, const QString &token, const QString &nameAr, int price,
                    QString *error)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("name_ar"), nameAr);
    // The Latin name is what a receipt reprinted later says was sold; the sale
    // line refuses to be written without it.
    fields.insert(QStringLiteral("name_en"), QStringLiteral("Panadol"));
    fields.insert(QStringLiteral("price_piasters"), price);
    const QJsonObject reply =
        exchange(dataDir, token, QStringLiteral("medicine_save"), fields, error);
    return reply.value(QStringLiteral("medicine_id")).toString();
}

QJsonObject postSale(const QString &dataDir, const QString &token, const QString &medicineId,
                     int quantity, QString *error)
{
    QJsonObject line;
    line.insert(QStringLiteral("medicine_id"), medicineId);
    line.insert(QStringLiteral("quantity"), quantity);
    QJsonArray lines;
    lines.append(line);
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), lines);
    // The sale names how it was paid, as every caller must now.
    QJsonObject payment;
    payment.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payment.insert(QStringLiteral("received_piasters"), 1000000);
    extra.insert(QStringLiteral("payment"), payment);
    return exchange(dataDir, token, QStringLiteral("post_sale"), extra, error);
}

QJsonArray rolePages(const QJsonObject &document, const QString &role)
{
    return document.value(QStringLiteral("roles")).toObject().value(role).toArray();
}

bool hasPage(const QJsonArray &pages, const QString &page)
{
    for (const QJsonValue &value : pages)
        if (value.toString() == page)
            return true;
    return false;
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
        std::fprintf(stderr, "usage: staff_test --service PATH --work DIR\n");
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

    // 1. A new shop: no accounts, nobody signed in, three roles with their pages.
    QJsonObject list = exchange(dataDir, token, QStringLiteral("staff_list"), {}, &error);
    check(list.value(QStringLiteral("staff")).toArray().isEmpty(),
          "a new shop has no staff accounts");
    check(list.value(QStringLiteral("current")).toObject().isEmpty(),
          "and nobody is signed in");
    const QJsonObject seeded = list.value(QStringLiteral("permissions")).toObject();
    check(seeded.value(QStringLiteral("pages")).toArray().size() == 13,
          "the permission table names every page",
          QString::number(seeded.value(QStringLiteral("pages")).toArray().size()));
    check(hasPage(rolePages(seeded, QStringLiteral("owner")), QStringLiteral("employees"))
              && hasPage(rolePages(seeded, QStringLiteral("owner")), QStringLiteral("settings")),
          "the owner may open every page, the staff list and the settings included");
    check(!hasPage(rolePages(seeded, QStringLiteral("pharmacist")), QStringLiteral("employees")),
          "a pharmacist may not open the staff list");
    check(hasPage(rolePages(seeded, QStringLiteral("assistant")), QStringLiteral("selling"))
              && !hasPage(rolePages(seeded, QStringLiteral("assistant")), QStringLiteral("finance")),
          "an assistant sells and does not open the money");

    // 2. An account is saved, and its PIN never comes back.
    const QJsonObject ownerReply =
        saveStaff(dataDir, token,
                  staffFields(QString(), QStringLiteral("Owner Test"), QStringLiteral("01000000001"),
                              QStringLiteral("owner"), QStringLiteral("1234")),
                  &error);
    const QJsonObject owner = ownerReply.value(QStringLiteral("staff")).toObject();
    const QString ownerId = owner.value(QStringLiteral("staff_id")).toString();
    check(ownerReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "an owner account is saved", error);
    check(!ownerId.isEmpty(), "and it carries an id of its own");
    check(owner.value(QStringLiteral("has_pin")).toBool(), "the record says it has a PIN");
    check(!owner.contains(QStringLiteral("pin")) && !owner.contains(QStringLiteral("pin_hash")),
          "and the PIN itself is never handed back");
    check(owner.value(QStringLiteral("role")).toString() == QLatin1String("owner"),
          "the role is kept");

    // 3. Wrong PIN, right PIN, and the sale that follows.
    const QJsonObject wrong = signIn(dataDir, token, ownerId, QStringLiteral("9999"), &error);
    check(wrong.value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a wrong PIN is refused");
    QJsonObject current = exchange(dataDir, token, QStringLiteral("staff_current"), {}, &error);
    check(current.value(QStringLiteral("current")).toObject().isEmpty(),
          "and a wrong PIN leaves nobody signed in");

    const QJsonObject right = signIn(dataDir, token, ownerId, QStringLiteral("1234"), &error);
    check(right.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the right PIN signs the account in", error);
    check(right.value(QStringLiteral("staff")).toObject().value(QStringLiteral("staff_id")).toString()
              == ownerId,
          "and the reply says who is at the till");

    const QString medicineId = addMedicine(dataDir, token, QStringLiteral("بانادول"), 4600, &error);
    check(!medicineId.isEmpty(), "a medicine to sell", error);
    QJsonObject saleReply = postSale(dataDir, token, medicineId, 1, &error);
    QJsonObject sale = saleReply.value(QStringLiteral("sale")).toObject();
    check(sale.value(QStringLiteral("staff_id")).toString() == ownerId,
          "the sale records the account that posted it",
          sale.value(QStringLiteral("staff_id")).toString());
    check(sale.value(QStringLiteral("staff_name")).toString() == QStringLiteral("Owner Test"),
          "and the name it belongs to",
          sale.value(QStringLiteral("staff_name")).toString());

    // 4. A second account, its own sale, its own name.
    const QJsonObject pharmacistReply =
        saveStaff(dataDir, token,
                  staffFields(QString(), QStringLiteral("Mona"), QStringLiteral("01000000002"),
                              QStringLiteral("pharmacist"), QStringLiteral("5678")),
                  &error);
    const QString pharmacistId =
        pharmacistReply.value(QStringLiteral("staff")).toObject().value(QStringLiteral("staff_id")).toString();
    check(!pharmacistId.isEmpty(), "a pharmacist account is saved", error);
    QJsonObject assistantReply = saveStaff(dataDir, token,
        staffFields({}, QStringLiteral("Assistant Test"), QStringLiteral("01000000003"),
                    QStringLiteral("assistant"), QStringLiteral("0415")), &error);
    const QString assistantId = assistantReply.value(QStringLiteral("staff")).toObject()
                                               .value(QStringLiteral("staff_id")).toString();
    check(!assistantId.isEmpty(), "an assistant account is saved", error);
    check(signIn(dataDir, token, pharmacistId, QStringLiteral("5678"), &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the pharmacist signs in");
    sale = postSale(dataDir, token, medicineId, 2, &error).value(QStringLiteral("sale")).toObject();
    check(sale.value(QStringLiteral("staff_id")).toString() == pharmacistId,
          "the next sale belongs to the pharmacist",
          sale.value(QStringLiteral("staff_name")).toString());

    auto reason = [](const QJsonObject &reply) { return reply.value(QStringLiteral("reason")).toString(); };
    auto ok = [](const QJsonObject &reply) { return reply.value(QStringLiteral("status")).toString() == QLatin1String("ok"); };
    check(reason(exchange(dataDir, token, QStringLiteral("staff_list"), {}, &error))
              == QLatin1String("staff-access-denied"), "a pharmacist cannot read staff records directly");
    check(ok(signIn(dataDir, token, assistantId, QStringLiteral("0415"), &error)), "the assistant signs in");
    check(reason(exchange(dataDir, token, QStringLiteral("finance_summary"), {}, &error))
              == QLatin1String("staff-access-denied"), "the assistant cannot read Finance by default");
    check(reason(exchange(dataDir, token, QStringLiteral("settings_save"),
                {{QStringLiteral("staff_sign_in_required"), QStringLiteral("0")}}, &error))
              == QLatin1String("staff-access-denied"), "the assistant cannot disable required sign-in");
    check(ok(signIn(dataDir, token, ownerId, QStringLiteral("1234"), &error)), "the owner signs back in");

    // 5. Refusals, and none of them writes anything.
    check(saveStaff(dataDir, token,
                    staffFields(QString(), QStringLiteral("Short"), QString(),
                                QStringLiteral("assistant"), QStringLiteral("123")),
                    &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a three-digit PIN is refused");
    check(saveStaff(dataDir, token,
                    staffFields(QString(), QStringLiteral("Letters"), QString(),
                                QStringLiteral("assistant"), QStringLiteral("12ab")),
                    &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a PIN with letters in it is refused");
    check(saveStaff(dataDir, token,
                    staffFields(QString(), QStringLiteral("Mona"), QString(),
                                QStringLiteral("assistant"), QStringLiteral("4321")),
                    &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a second account with a name already taken is refused");
    check(saveStaff(dataDir, token,
                    staffFields(QString(), QStringLiteral("Chemist"), QString(),
                                QStringLiteral("chemist"), QStringLiteral("4321")),
                    &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a role that is not one of the three is refused");
    check(saveStaff(dataDir, token,
                    staffFields(QString(), QStringLiteral("NoPin"), QString(),
                                QStringLiteral("assistant"), QString()),
                    &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "a new account with no PIN is refused");
    QJsonObject removeFields;
    removeFields.insert(QStringLiteral("staff_id"), ownerId);
    check(exchange(dataDir, token, QStringLiteral("staff_remove"), removeFields, &error)
                  .value(QStringLiteral("status")).toString() == QLatin1String("refused"),
          "the last owner cannot be removed");
    list = exchange(dataDir, token, QStringLiteral("staff_list"), {}, &error);
    check(list.value(QStringLiteral("staff")).toArray().size() == 3,
          "the refusals left all three accounts alone",
          QString::number(list.value(QStringLiteral("staff")).toArray().size()));

    // 6. The pages a role may open are the shop's to change.
    QJsonObject roles;
    QJsonArray assistant;
    assistant.append(QStringLiteral("selling"));
    assistant.append(QStringLiteral("finance"));
    roles.insert(QStringLiteral("assistant"), assistant);
    QJsonObject permissionFields;
    permissionFields.insert(QStringLiteral("roles"), roles);
    const QJsonObject permissionReply = exchange(dataDir, token,
                                                 QStringLiteral("staff_permissions_save"),
                                                 permissionFields, &error);
    check(permissionReply.value(QStringLiteral("status")).toString() == QLatin1String("ok"),
          "the role's pages are saved", error);
    const QJsonObject saved = permissionReply.value(QStringLiteral("permissions")).toObject();
    check(hasPage(rolePages(saved, QStringLiteral("assistant")), QStringLiteral("finance")),
          "the assistant now opens the money because the shop said so");
    check(!hasPage(rolePages(saved, QStringLiteral("assistant")), QStringLiteral("stock")),
          "and no longer opens the stock, which the shop left out");
    check(hasPage(rolePages(saved, QStringLiteral("owner")), QStringLiteral("employees")),
          "the owner keeps every page even though the request did not mention them");

    check(ok(signIn(dataDir, token, assistantId, QStringLiteral("0415"), &error)), "the assistant signs in again");
    check(ok(exchange(dataDir, token, QStringLiteral("finance_summary"), {}, &error)),
          "the service enforces the assistant's new Finance permission");
    check(reason(exchange(dataDir, token, QStringLiteral("stock_summary"), {}, &error))
              == QLatin1String("staff-access-denied"), "the service enforces the removed Stock permission");
    // The close is part of the money: a shop that gave the assistant the Finance
    // page expected the drawer count to come with it, and it did not.
    check(ok(exchange(dataDir, token, QStringLiteral("day_close_preview"), {}, &error)),
          "the close comes with the Finance page");

    // By default, signing out blocks selling once the owner has set up accounts.
    exchange(dataDir, token, QStringLiteral("staff_sign_out"), {}, &error);
    current = exchange(dataDir, token, QStringLiteral("staff_current"), {}, &error);
    check(current.value(QStringLiteral("current")).toObject().isEmpty(),
          "signing out leaves nobody at the till");
    check(reason(postSale(dataDir, token, medicineId, 1, &error)) == QLatin1String("staff-access-denied"),
          "the till requires a signed-in account by default after staff setup");
    check(ok(signIn(dataDir, token, ownerId, QStringLiteral("1234"), &error)), "the owner signs in to change Settings");
    check(ok(exchange(dataDir, token, QStringLiteral("settings_save"),
               {{QStringLiteral("staff_sign_in_required"), QStringLiteral("0")}}, &error)),
          "the owner can make sign-in optional before selling");
    exchange(dataDir, token, QStringLiteral("staff_sign_out"), {}, &error);
    saleReply = postSale(dataDir, token, medicineId, 1, &error);
    sale = saleReply.value(QStringLiteral("sale")).toObject();
    check(ok(saleReply) && !sale.isEmpty() && sale.value(QStringLiteral("staff_id")).toString().isEmpty(),
          "an allowed unsigned sale keeps its account unrecorded, never invented");
    check(reason(exchange(dataDir, token, QStringLiteral("staff_list"), {}, &error))
              == QLatin1String("staff-access-denied"), "anonymous selling does not unlock staff records");
    check(ok(signIn(dataDir, token, ownerId, QStringLiteral("1234"), &error)), "the owner signs in to restore the default");
    check(ok(exchange(dataDir, token, QStringLiteral("settings_save"),
               {{QStringLiteral("staff_sign_in_required"), QStringLiteral("1")}}, &error)),
          "the owner can require sign-in again");
    exchange(dataDir, token, QStringLiteral("staff_sign_out"), {}, &error);
    check(reason(postSale(dataDir, token, medicineId, 1, &error)) == QLatin1String("staff-access-denied"),
          "unsigned sales are blocked again without restarting the service");

    service.terminate();
    service.waitForFinished(5000);

    std::printf("\n%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
