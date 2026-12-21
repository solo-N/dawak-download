// dawak_data - the data service.
//
// It is the only process that opens the database for writing. dawak_gui holds
// no database handle and does not link Qt's SQL module at all; it asks this
// process over a local socket, and this process answers only after the client
// has proved it can read the token file in the data directory.
//
//   dawak_data                          self-check: open the database, log, exit 0
//   dawak_data --serve                  run the service until it is stopped
//   dawak_data --serve --run-for-ms N   run for N milliseconds, then exit
//   dawak_data --data-dir PATH          where the database, token and log live
//
// What this does not do yet: no pharmacy logic, no document tables, no
// per-user authorisation beyond the token, no service account, no restart on
// crash. The migration it applies is the smallest one that proves the path.

#include "dawak/data_location.h"
#include "dawak/domain/version_info.h"
#include "dawak/shared/service_protocol.h"

#include "catalogue_import.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QSqlDatabase>
#include <QSqlError>
#include <QVariant>
#include <QSqlQuery>
#include <QDate>
#include <QMap>
#include <QPasswordDigestor>
#include <QSet>
#include <QPair>
#include <QUuid>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QtGlobal>

#include "dawak/shared/cards.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace {

constexpr int kSchemaVersion = 29;
QString g_signedInStaff;
constexpr int kTokenTimeoutMs = 5000;

QString g_dataDir;
QString g_logPath;

void logLine(const QString &message)
{
    const QString line =
        QDateTime::currentDateTime().toString(Qt::ISODate) + QStringLiteral(" ") + message;
    std::printf("%s\n", qPrintable(line));
    std::fflush(stdout);
    QFile log(g_logPath);
    if (log.open(QIODevice::WriteOnly | QIODevice::Append)) {
        QTextStream out(&log);
        out << line << "\n";
        out.flush();
    }
}

// The token is created once, readable by the owner only. On Linux that is mode
// 0600; on Windows Qt maps owner read/write to an ACL for the current user. The
// client proves it is the same account by being able to read this file.
QString ensureToken()
{
    const QString path = dawak::shared::tokenPathFor(g_dataDir);
    QFile file(path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            logLine(QStringLiteral("FATAL cannot read the existing token: %1").arg(file.errorString()));
            return QString();
        }
        const QString existing = QString::fromUtf8(file.readAll()).trimmed();
        file.close();
        if (!existing.isEmpty())
            return existing;
    }

    QByteArray bytes(32, '\0');
    for (int i = 0; i < bytes.size(); i += 4) {
        const quint32 value = QRandomGenerator::system()->generate();
        for (int j = 0; j < 4; ++j)
            bytes[i + j] = static_cast<char>((value >> (8 * j)) & 0xFF);
    }
    const QString token = QString::fromLatin1(bytes.toHex());

    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        logLine(QStringLiteral("FATAL cannot create the token: %1").arg(file.errorString()));
        return QString();
    }
    file.write(token.toUtf8());
    file.write("\n");
    file.close();
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    logLine(QStringLiteral("token created at %1, owner read/write only").arg(path));
    return token;
}

// The writable connection lives here and nowhere else.
// What a database file holds, counted on its own read-only connection. A backup
// is only worth carrying off the machine if the shop's books are inside it, and
// a restore is only safe if the file it came from can be read at all.
// The tables a backup has to hold the same number of rows of. These are the
// ones a shop would notice: what it sells, what it sold, what it was paid, what
// it owes, what is on the shelf. A copy that is missing rows of any of them is
// not a backup, and finding that out on the day it is needed is too late.
const char *const kCountedTables[] = {"medicines", "sales",         "sale_lines",
                                      "sale_payments", "sale_returns", "stock_lots",
                                      "stock_movements", "customers",  "suppliers",
                                      "purchase_orders", "day_closures", "expenses",
                                      "stock_takes"};

QJsonObject databaseCounts(const QString &path)
{
    QJsonObject counts;
    const QString name = QStringLiteral("dawak-counts");
    {
        QSqlDatabase probe = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        probe.setDatabaseName(path);
        probe.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!probe.open()) {
            return counts;
        }
        {
            QSqlQuery q(probe);
            for (const char *table : kCountedTables) {
                if (q.exec(QStringLiteral("SELECT count(*) FROM %1").arg(QLatin1String(table)))
                    && q.next()) {
                    counts.insert(QLatin1String(table), q.value(0).toInt());
                }
            }
        }
        probe.close();
    }
    QSqlDatabase::removeDatabase(name);
    return counts;
}

// The same counts, read from the database this process has open, so a backup
// can be compared with the thing it is a copy of.
QJsonObject liveTableCounts(QSqlDatabase &db)
{
    QJsonObject counts;
    for (const char *table : kCountedTables) {
        QSqlQuery q(db);
        if (q.exec(QStringLiteral("SELECT count(*) FROM %1").arg(QLatin1String(table))) && q.next())
            counts.insert(QLatin1String(table), q.value(0).toInt());
    }
    return counts;
}

// The folder backups go to when the shop does not name one: inside its own data
// folder, so a backup travels with the machine's data and never lands somewhere
// the program cannot find again.
QString backupFolder(const QJsonObject &request)
{
    const QString asked = request.value(QStringLiteral("folder")).toString().trimmed();
    if (!asked.isEmpty()) {
        return asked;
    }
    return QDir(g_dataDir).filePath(QStringLiteral("backups"));
}

bool openDatabase()
{
    const QString path = QDir(g_dataDir).filePath(QStringLiteral("dawak.db"));
    // A folder that cannot be written is the first thing to say, and it is not
    // the same fault as a database that cannot be read: one is about the
    // machine, the other about the file. Each leaves its own reason for the
    // window to show, because a shop told the wrong one chases the wrong thing.
    if (!QDir().mkpath(g_dataDir)) {
        const QString detail = QStringLiteral("cannot make %1").arg(g_dataDir);
        logLine(QStringLiteral("FATAL %1").arg(detail));
        dawak::shared::writeServiceFailure(g_dataDir, QStringLiteral("folder-unwritable"), detail);
        return false;
    }
    {
        QFile probe(QDir(g_dataDir).filePath(QStringLiteral("write.probe")));
        const bool writable = probe.open(QIODevice::WriteOnly | QIODevice::Truncate);
        if (writable) {
            probe.close();
            probe.remove();
        }
        if (!writable) {
            const QString detail =
                QStringLiteral("cannot write in %1: %2").arg(g_dataDir, probe.errorString());
            logLine(QStringLiteral("FATAL %1").arg(detail));
            dawak::shared::writeServiceFailure(g_dataDir, QStringLiteral("folder-unwritable"),
                                              detail);
            return false;
        }
    }
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("dawak-writable"));
    db.setDatabaseName(path);
    if (!db.open()) {
        const QString detail = db.lastError().text();
        logLine(QStringLiteral("FATAL cannot open the database: %1").arg(detail));
        dawak::shared::writeServiceFailure(g_dataDir, QStringLiteral("database-unreadable"), detail);
        return false;
    }
    // Migration 15: a purchase line is allowed to carry no price.
    //
    // The line's price was written NOT NULL DEFAULT 0, so a line the pharmacist
    // received without a price had to be stored as a zero - a claim that the
    // supplier gave the stock away, and a cost of goods that nobody entered.
    // The column is rebuilt without that constraint, which SQLite only allows
    // by making the table again. It runs here, before this connection has asked
    // the database anything: SQLite refuses to change a table's shape while any
    // statement on the connection is still open, and every later query would be
    // one. A fresh database has no purchase_lines yet and gets the new shape
    // from the table's own definition instead.
    {
        bool tableThere = false;
        bool priceIsNullable = false;
        {
            QSqlQuery look(db);
            if (look.exec(QStringLiteral("SELECT name FROM sqlite_master WHERE type='table'"
                                         " AND name='purchase_lines'")))
                tableThere = look.next();
            look.finish();
        }
        if (tableThere) {
            QSqlQuery info(db);
            if (info.exec(QStringLiteral("PRAGMA table_info(purchase_lines)"))) {
                while (info.next()) {
                    if (info.value(1).toString() == QLatin1String("unit_cost_piasters"))
                        priceIsNullable = info.value(3).toInt() == 0;
                }
            }
            info.finish();
        }
        if (tableThere && !priceIsNullable) {
            QSqlQuery rebuild(db);
            // A rebuild that stopped half way leaves its own table behind, and
            // the next start has to be able to finish it.
            rebuild.exec(QStringLiteral("DROP TABLE IF EXISTS purchase_lines_priced"));
            if (!rebuild.exec(QStringLiteral("CREATE TABLE purchase_lines_priced ("
                                             " purchase_id TEXT NOT NULL,"
                                             " line_no INTEGER NOT NULL,"
                                             " medicine_id TEXT NOT NULL,"
                                             " quantity INTEGER NOT NULL,"
                                             " unit_cost_piasters INTEGER,"
                                             " batch TEXT NOT NULL DEFAULT '',"
                                             " expiry TEXT NOT NULL DEFAULT '',"
                                             " PRIMARY KEY (purchase_id, line_no))"))) {
                logLine(QStringLiteral("FATAL purchase_lines rebuild: %1")
                            .arg(rebuild.lastError().text()));
                return false;
            }
            if (!rebuild.exec(QStringLiteral("INSERT INTO purchase_lines_priced"
                                             " (purchase_id, line_no, medicine_id, quantity,"
                                             " unit_cost_piasters, batch, expiry)"
                                             " SELECT purchase_id, line_no, medicine_id, quantity,"
                                             " unit_cost_piasters, batch, expiry FROM purchase_lines"))) {
                logLine(QStringLiteral("FATAL purchase_lines copy: %1")
                            .arg(rebuild.lastError().text()));
                return false;
            }
            if (!rebuild.exec(QStringLiteral("DROP TABLE purchase_lines"))
                || !rebuild.exec(QStringLiteral("ALTER TABLE purchase_lines_priced"
                                                " RENAME TO purchase_lines"))) {
                logLine(QStringLiteral("FATAL purchase_lines swap: %1")
                            .arg(rebuild.lastError().text()));
                return false;
            }
        }
    }

    // The journal mode is the difference between a database that survives the
    // power going off and one that does not, and it was set with a warning that
    // nobody reads. A shop whose data folder cannot take WAL is a shop about to
    // lose a day's sales, and it is better told at the start than at the close.
    {
        QSqlQuery pragma(db);
        QString mode;
        if (pragma.exec(QStringLiteral("PRAGMA journal_mode=WAL")) && pragma.next())
            mode = pragma.value(0).toString();
        if (mode.compare(QStringLiteral("wal"), Qt::CaseInsensitive) != 0) {
            const QString detail = mode.isEmpty() ? pragma.lastError().text() : mode;
            logLine(QStringLiteral("FATAL the database would not take the write-ahead log (%1); "
                                   "refusing to open a database that cannot survive a power cut")
                        .arg(detail));
            // A file that is not a database at all fails here first, and saying
            // "the database is unreadable" is the truth about it: the shop's
            // file is damaged, not its disk.
            const bool notADatabase = detail.contains(QStringLiteral("not a database"));
            dawak::shared::writeServiceFailure(
                g_dataDir,
                notADatabase ? QStringLiteral("database-unreadable") : QStringLiteral("wal-refused"),
                detail);
            return false;
        }
    }

    // Everything the migrations do lands together or not at all: the tables and
    // the row that says which schema this is. A migration that half applied and
    // recorded itself as done is a database that will never be repaired.
    if (!db.transaction()) {
        logLine(QStringLiteral("FATAL cannot start the migration transaction: %1")
                    .arg(db.lastError().text()));
        return false;
    }

    QSqlQuery create(db);
    if (!create.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS schema_migrations ("
                                    "version INTEGER PRIMARY KEY, applied_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL migration table: %1").arg(create.lastError().text()));
        return false;
    }
    // Migration 1 is the record itself: the table that says what has been
    // applied. It had no row of its own, so the record began at version 2 and a
    // reader could not tell a database migrated from nothing from one that had
    // lost its first line.
    QSqlQuery versionOne(db);
    versionOne.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                   "VALUES(1, '%1')")
                        .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery applied(db);
    if (!applied.exec(QStringLiteral("SELECT version FROM schema_migrations WHERE version=%1")
                          .arg(kSchemaVersion))) {
        logLine(QStringLiteral("FATAL migration lookup: %1").arg(applied.lastError().text()));
        return false;
    }
    if (!applied.next()) {
        QSqlQuery insert(db);
        if (!insert.exec(QStringLiteral("INSERT INTO schema_migrations(version, applied_at) "
                                        "VALUES(%1, '%2')")
                             .arg(kSchemaVersion)
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)))) {
            logLine(QStringLiteral("FATAL applying migration %1: %2")
                        .arg(kSchemaVersion)
                        .arg(insert.lastError().text()));
            return false;
        }
        logLine(QStringLiteral("migration %1 applied").arg(kSchemaVersion));
    }
    // Migration 2: the medicine catalogue. One price per medicine in piastres,
    // because the export has exactly one price and money in floating point
    // drifts. Pack columns are carried so a pack price can be added later
    // without rewriting the schema, but nothing computes one today.
    QSqlQuery catalogue(db);
    if (!catalogue.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS medicines ("
            " catalogue_id TEXT PRIMARY KEY,"
            " name_ar TEXT NOT NULL,"
            " name_en TEXT,"
            " scientific_name TEXT,"
            " manufacturer TEXT,"
            " drug_class TEXT,"
            " route TEXT,"
            " barcode TEXT,"
            " price_piasters INTEGER NOT NULL,"
            " price_source TEXT,"
            " price_source_date TEXT,"
            " is_active INTEGER NOT NULL DEFAULT 1,"
            " sale_unit_name_ar TEXT,"
            " sale_unit_name_en TEXT,"
            " sale_unit_factor INTEGER,"
            " pack_unit_name_ar TEXT,"
            " pack_factor INTEGER,"
            " pack_price_egp TEXT,"
            " search_name TEXT NOT NULL,"
            " imported_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL catalogue table: %1").arg(catalogue.lastError().text()));
        return false;
    }
    // The search index is the whole reason a keystroke is fast: a B-tree over the
    // folded name turns "first fifty names starting with these letters" into a
    // range scan. The barcode index is not unique on purpose: the export has 261
    // barcodes that appear on more than one record.
    catalogue.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_medicines_search ON medicines(search_name)"));
    catalogue.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_medicines_barcode ON medicines(barcode)"));
    QSqlQuery versionTwo(db);
    versionTwo.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                   "VALUES(2, '%1')")
                        .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 3: the sale, as a document rather than as screen state.
    //
    // A posted sale is a row in `sales` with its lines copied into `sale_lines`:
    // the name and the price the customer was charged are stored with the line,
    // so re-importing the catalogue at new prices cannot rewrite an invoice that
    // has already been handed over. Money is in piastres, as integers, because
    // floating point money drifts.
    //
    // `stock_movements` records what each sale took off the shelf. There is no
    // stock balance table and none is implied: the catalogue has no quantities,
    // so a balance would be an invention. The movement is the fact; the balance
    // waits for a stock count.
    QSqlQuery sales(db);
    if (!sales.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sales ("
            " sale_id TEXT PRIMARY KEY,"
            " branch TEXT NOT NULL,"
            " number INTEGER NOT NULL,"
            " posted_at TEXT NOT NULL,"
            " posted_day TEXT NOT NULL,"
            " line_count INTEGER NOT NULL,"
            " unit_count INTEGER NOT NULL,"
            " total_piasters INTEGER NOT NULL,"
            " currency TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL sales table: %1").arg(sales.lastError().text()));
        return false;
    }
    sales.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS idx_sales_number ON sales(branch, number)"));
    sales.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_sales_day ON sales(posted_day)"));
    QSqlQuery saleLines(db);
    if (!saleLines.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sale_lines ("
            " sale_id TEXT NOT NULL,"
            " position INTEGER NOT NULL,"
            " medicine_id TEXT NOT NULL,"
            " name_ar TEXT NOT NULL,"
            " unit_ar TEXT,"
            " unit_price_piasters INTEGER NOT NULL,"
            " quantity INTEGER NOT NULL,"
            " line_total_piasters INTEGER NOT NULL,"
            " PRIMARY KEY (sale_id, position))"))) {
        logLine(QStringLiteral("FATAL sale_lines table: %1").arg(saleLines.lastError().text()));
        return false;
    }
    QSqlQuery movements(db);
    if (!movements.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS stock_movements ("
            " movement_id TEXT PRIMARY KEY,"
            " medicine_id TEXT NOT NULL,"
            " sale_id TEXT,"
            " quantity_delta INTEGER NOT NULL,"
            " reason TEXT NOT NULL,"
            " posted_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL stock_movements table: %1").arg(movements.lastError().text()));
        return false;
    }
    movements.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_movements_medicine "
                                  "ON stock_movements(medicine_id)"));
    // Migration 4: cash payment on the sale, and the void as its own document.
    //
    // A void never deletes anything. It writes a reversing document in
    // `sale_voids` that points at the sale, and it writes the opposite stock
    // movement for every line, so the shelf movement is cancelled in the record
    // rather than removed from it. The sale keeps its number, its lines and its
    // total; the day's takings are the sales minus the voids, and both are
    // visible.
    auto columnExists = [&db](const QString &table, const QString &column) {
        QSqlQuery info(db);
        if (!info.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table)))
            return false;
        while (info.next()) {
            if (info.value(1).toString() == column)
                return true;
        }
        return false;
    };
    if (!columnExists(QStringLiteral("sales"), QStringLiteral("payment_method"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN payment_method TEXT "
                                       "NOT NULL DEFAULT 'cash'"))) {
            logLine(QStringLiteral("FATAL sales.payment_method: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    if (!columnExists(QStringLiteral("sales"), QStringLiteral("amount_received_piasters"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN amount_received_piasters "
                                       "INTEGER NOT NULL DEFAULT 0"))) {
            logLine(QStringLiteral("FATAL sales.amount_received: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    if (!columnExists(QStringLiteral("sales"), QStringLiteral("change_piasters"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN change_piasters INTEGER "
                                       "NOT NULL DEFAULT 0"))) {
            logLine(QStringLiteral("FATAL sales.change: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    QSqlQuery voids(db);
    if (!voids.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sale_voids ("
            " void_id TEXT PRIMARY KEY,"
            " sale_id TEXT NOT NULL UNIQUE,"
            " posted_at TEXT NOT NULL,"
            " posted_day TEXT NOT NULL,"
            " reason TEXT,"
            " amount_piasters INTEGER NOT NULL,"
            " stock_movement_count INTEGER NOT NULL)"))) {
        logLine(QStringLiteral("FATAL sale_voids table: %1").arg(voids.lastError().text()));
        return false;
    }
    voids.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_voids_day ON sale_voids(posted_day)"));
    // Migration 5: why a sale was voided, and returns as their own document.
    //
    // A return is not a void. A void cancels the whole sale; a return brings
    // part of it back and leaves the rest standing. So a return has its own
    // table, its own lines with the quantity that came back, and its own stock
    // movement - positive, for the quantity returned and no more. What a line
    // has already had returned is derived from those rows, never stored twice.
    if (!columnExists(QStringLiteral("sale_voids"), QStringLiteral("reason_code"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sale_voids ADD COLUMN reason_code TEXT"))) {
            logLine(QStringLiteral("FATAL sale_voids.reason_code: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    QSqlQuery returns(db);
    if (!returns.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sale_returns ("
            " return_id TEXT PRIMARY KEY,"
            " sale_id TEXT NOT NULL,"
            " posted_at TEXT NOT NULL,"
            " posted_day TEXT NOT NULL,"
            " reason_code TEXT,"
            " reason TEXT,"
            " amount_piasters INTEGER NOT NULL,"
            " unit_count INTEGER NOT NULL)"))) {
        logLine(QStringLiteral("FATAL sale_returns table: %1").arg(returns.lastError().text()));
        return false;
    }
    returns.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_returns_day ON sale_returns(posted_day)"));
    returns.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_returns_sale ON sale_returns(sale_id)"));
    QSqlQuery returnLines(db);
    if (!returnLines.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sale_return_lines ("
            " return_id TEXT NOT NULL,"
            " position INTEGER NOT NULL,"
            " sale_position INTEGER NOT NULL,"
            " medicine_id TEXT NOT NULL,"
            " quantity INTEGER NOT NULL,"
            " unit_price_piasters INTEGER NOT NULL,"
            " line_total_piasters INTEGER NOT NULL,"
            " PRIMARY KEY (return_id, position))"))) {
        logLine(QStringLiteral("FATAL sale_return_lines table: %1").arg(returnLines.lastError().text()));
        return false;
    }
    // Migration 6: a sale can be paid more than one way.
    //
    // A customer hands over part of the money in cash and puts the rest on a
    // card, so the payment is a list of rows and not a column. Each row is one
    // payment: the part of the total it covers, what the customer actually
    // handed over, and the change that came back. The change belongs to the
    // cash row, because a card cannot give change - a card row is always for
    // exactly its own amount.
    //
    // The three columns on `sales` stay and are still written: they are the
    // summary of the list (cash, card or mixed; the tender; the change), so a
    // receipt, a report or a reader from before this migration sees the same
    // keys it always did. Every sale recorded before this migration was one
    // cash payment, and its columns are the truth about it, so the backfill
    // below writes that as one row. A sale that already has rows is left alone,
    // which makes running this again harmless.
    QSqlQuery payments(db);
    if (!payments.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS sale_payments ("
            " sale_id TEXT NOT NULL,"
            " position INTEGER NOT NULL,"
            " method TEXT NOT NULL,"
            " amount_piasters INTEGER NOT NULL,"
            " tendered_piasters INTEGER NOT NULL,"
            " change_piasters INTEGER NOT NULL,"
            " PRIMARY KEY (sale_id, position))"))) {
        logLine(QStringLiteral("FATAL sale_payments table: %1").arg(payments.lastError().text()));
        return false;
    }
    payments.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_payments_sale "
                                 "ON sale_payments(sale_id)"));
    // Which card paid, when one did. Empty is the answer for every sale already
    // in the database and for a sale whose card was not named, and both print
    // exactly what they printed before this column existed.
    if (!columnExists(QStringLiteral("sale_payments"), QStringLiteral("card_type"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sale_payments ADD COLUMN card_type TEXT "
                                       "NOT NULL DEFAULT ''"))) {
            logLine(QStringLiteral("FATAL sale_payments.card_type: %1")
                        .arg(alter.lastError().text()));
            return false;
        }
    }
    QSqlQuery backfillPayments(db);
    if (!backfillPayments.exec(QStringLiteral(
            "INSERT OR IGNORE INTO sale_payments"
            " (sale_id, position, method, amount_piasters, tendered_piasters, change_piasters)"
            " SELECT s.sale_id, 0,"
            " CASE WHEN s.payment_method = '' THEN 'cash' ELSE s.payment_method END,"
            " s.total_piasters, s.amount_received_piasters, s.change_piasters"
            " FROM sales s"
            " WHERE NOT EXISTS (SELECT 1 FROM sale_payments p WHERE p.sale_id = s.sale_id)"))) {
        logLine(QStringLiteral("FATAL backfill sale_payments: %1")
                    .arg(backfillPayments.lastError().text()));
        return false;
    }
    // Migration 7: the shelf.
    //
    // A medicine's quantity and its expiry belong to a lot, not to the medicine:
    // two boxes of the same medicine can expire months apart, and a pharmacy
    // sells the box that expires first. A lot is what arrived, how much of it,
    // and when it goes off.
    //
    // A medicine with no lot at all has never been counted, and it sells freely
    // - a program that refuses to sell a medicine because nobody has counted it
    // yet is a program the shop turns off on the first morning. Once a lot
    // exists for a medicine, the count is the truth: a sale that would take
    // more than the shelf holds, or would take a box whose date has passed, is
    // refused before the customer is charged. `stock_movements` gains the lot it
    // moved, so a return can give the units back to the box they came from
    // instead of inventing a date for them.
    QSqlQuery lots(db);
    if (!lots.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS stock_lots ("
            " lot_id TEXT PRIMARY KEY,"
            " medicine_id TEXT NOT NULL,"
            " batch TEXT,"
            " quantity INTEGER NOT NULL,"
            " expiry_date TEXT,"
            " received_at TEXT NOT NULL,"
            " note TEXT)"))) {
        logLine(QStringLiteral("FATAL stock_lots table: %1").arg(lots.lastError().text()));
        return false;
    }
    lots.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_lots_medicine "
                             "ON stock_lots(medicine_id)"));
    lots.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_lots_expiry "
                             "ON stock_lots(expiry_date)"));
    // Migration: why a line did not take the nearest expiry.
    //
    // The shelf takes the box that expires first, and a cashier sometimes takes
    // another one: the customer asked for a longer date, the nearer box is held
    // for somebody, the box is damaged. The choice is his, but the record has to
    // say why the older box stayed, or the shop has stock nobody can explain.
    // Migration 21: a price the export does not carry. A pharmacy holds medicines
    // whose price it has not been told yet, and a zero on the screen would be
    // read as "free" or sold at nothing. price_known says whether price_piasters
    // means anything at all. The column itself cannot become nullable without
    // rebuilding the table, and a default of "recorded" leaves every price
    // already in the database meaning exactly what it meant before.
    if (!columnExists(QStringLiteral("medicines"), QStringLiteral("price_known"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral(
                "ALTER TABLE medicines ADD COLUMN price_known INTEGER NOT NULL DEFAULT 1"))) {
            logLine(QStringLiteral("FATAL medicines.price_known: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    if (!columnExists(QStringLiteral("sale_lines"), QStringLiteral("override_reason"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sale_lines ADD COLUMN override_reason TEXT"))) {
            logLine(QStringLiteral("FATAL sale_lines.override_reason: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    if (!columnExists(QStringLiteral("stock_movements"), QStringLiteral("lot_id"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE stock_movements ADD COLUMN lot_id TEXT"))) {
            logLine(QStringLiteral("FATAL stock_movements.lot_id: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    // Migration 8: the customer.
    //
    // A shop knows its regulars by name and by the phone number they call on,
    // and a delivery needs an address. The phone is the natural key in an
    // Egyptian pharmacy: two people rarely share one, and the same person does
    // not get two records because they typed their name differently. So a phone
    // that is present must be unique, and a customer with no phone at all is
    // still allowed - a walk-in whose name the cashier wrote down is better
    // than a sale with no name on it.
    //
    // A sale may name a customer or not. Most sales are walk-ins, and a till
    // that insists on a customer before it will take money is a till that gets
    // a fake customer entered on every sale.
    QSqlQuery customers(db);
    if (!customers.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS customers ("
            " customer_id TEXT PRIMARY KEY,"
            " name TEXT NOT NULL,"
            " phone TEXT NOT NULL DEFAULT '',"
            " address TEXT NOT NULL DEFAULT '',"
            " note TEXT NOT NULL DEFAULT '',"
            " created_at TEXT NOT NULL,"
            " updated_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL customers table: %1").arg(customers.lastError().text()));
        return false;
    }
    customers.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS idx_customers_phone "
                                  "ON customers(phone) WHERE phone <> ''"));
    customers.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_customers_name "
                                  "ON customers(name)"));
    if (!columnExists(QStringLiteral("sales"), QStringLiteral("customer_id"))) {
        QSqlQuery alter(db);
        if (!alter.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN customer_id TEXT"))) {
            logLine(QStringLiteral("FATAL sales.customer_id: %1").arg(alter.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionEight(db);
    versionEight.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                     "VALUES(8, '%1')")
                          .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 9: the shop's own details - its name, its address, its phone,
    // its licence and tax numbers, and who dispenses.
    //
    // These are the shop's, not the program's, so they are data the pharmacist
    // types into Settings, never constants in the code and never anything the
    // program assumes. One row per field and no row for a field that was never
    // filled: the receipt prints nothing at all for an empty field, which is
    // why absence has to be representable rather than a row holding "".
    QSqlQuery shopSettings(db);
    if (!shopSettings.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS shop_settings ("
                                          " field TEXT PRIMARY KEY,"
                                          " value TEXT NOT NULL,"
                                          " updated_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL shop_settings table: %1")
                    .arg(shopSettings.lastError().text()));
        return false;
    }
    QSqlQuery versionNine(db);
    versionNine.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                    "VALUES(9, '%1')")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 10: the Latin name of what was sold, stored on the sale line at
    // the moment of the sale. The Arabic name alone is not enough to dispense
    // from - the imported catalogue truncates it - and a receipt reprinted in
    // three months has to say what was sold that day, not what the catalogue
    // says by then.
    if (!columnExists(QStringLiteral("sale_lines"), QStringLiteral("name_en"))) {
        QSqlQuery alterNameEn(db);
        if (!alterNameEn.exec(QStringLiteral("ALTER TABLE sale_lines ADD COLUMN name_en TEXT NOT NULL"
                                             " DEFAULT ''"))) {
            logLine(QStringLiteral("FATAL sale_lines.name_en: %1")
                        .arg(alterNameEn.lastError().text()));
            return false;
        }
    }
    // Migration 11: where a refund went.
    //
    // The shop takes cards, so a return on a card sale goes back on the card and
    // not out of the drawer. A reversal carries the split it paid out: how much
    // went back over the terminal and how much was handed over in cash. On a
    // mixed sale the card is refunded first, up to what was actually charged on
    // it, because a card cannot give back more than it took; the rest is cash.
    // The columns are on both reversals, the return and the void, because both
    // give money back.
    for (const char *table : {"sale_returns", "sale_voids"}) {
        for (const char *column : {"refund_card_piasters", "refund_cash_piasters"}) {
            if (!columnExists(QString::fromLatin1(table), QString::fromLatin1(column))) {
                QSqlQuery alterRefund(db);
                if (!alterRefund.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 INTEGER NOT NULL"
                                                    " DEFAULT 0")
                                          .arg(QString::fromLatin1(table),
                                               QString::fromLatin1(column)))) {
                    logLine(QStringLiteral("FATAL %1.%2: %3")
                                .arg(QString::fromLatin1(table), QString::fromLatin1(column),
                                     alterRefund.lastError().text()));
                    return false;
                }
            }
        }
    }
    QSqlQuery versionEleven(db);
    versionEleven.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                      "VALUES(11, '%1')")
                           .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 12: the two documents the shop prints - the slip that follows a
    // sale, and the invoice that goes with a delivery order. What the pharmacist
    // designs lives here, one JSON body per document, so a document's layout is
    // data he can change and not something fixed in the code. A shop that never
    // opens the designer has no row, and the defaults in defaultTemplate() are
    // exactly the slip this program printed before the designer existed.
    QSqlQuery documentTemplateTable(db);
    if (!documentTemplateTable.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS document_templates ("
                                                   " kind TEXT PRIMARY KEY,"
                                                   " body TEXT NOT NULL,"
                                                   " updated_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL document_templates table: %1")
                    .arg(documentTemplateTable.lastError().text()));
        return false;
    }
    QSqlQuery versionTwelve(db);
    versionTwelve.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                      "VALUES(12, '%1')")
                           .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTen(db);
    versionTen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                   "VALUES(10, '%1')")
                        .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionSeven(db);
    versionSeven.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                     "VALUES(7, '%1')")
                          .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionSix(db);
    versionSix.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                   "VALUES(6, '%1')")
                        .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionFive(db);
    versionFive.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                    "VALUES(5, '%1')")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionFour(db);
    versionFour.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                    "VALUES(4, '%1')")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionThree(db);
    versionThree.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                     "VALUES(3, '%1')")
                          .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 13: the supplier book and the purchase orders that come off it.
    //
    // A supplier is a shop the pharmacy buys stock from: who they are, how to
    // reach them, how they sell (cash at the door, or on account for a number
    // of days), and what the pharmacy already owed them on the day this program
    // started keeping the book. That opening balance is the only balance a
    // person types; everything after it is the purchases that were actually
    // received, so a balance cannot drift away from the documents behind it.
    //
    // A purchase order is written as a draft and becomes stock only when it is
    // received: receiving is what creates the batches, and the only route by
    // which stock and cost enter the program.
    QSqlQuery suppliers(db);
    if (!suppliers.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS suppliers ("
                                       " supplier_id TEXT PRIMARY KEY,"
                                       " name TEXT NOT NULL,"
                                       " phone TEXT NOT NULL DEFAULT '',"
                                       " address TEXT NOT NULL DEFAULT '',"
                                       " terms TEXT NOT NULL DEFAULT 'cash',"
                                       " credit_days INTEGER NOT NULL DEFAULT 0,"
                                       " opening_balance_piasters INTEGER NOT NULL DEFAULT 0,"
                                       " notes TEXT NOT NULL DEFAULT '',"
                                       " created_at TEXT NOT NULL,"
                                       " updated_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL suppliers table: %1").arg(suppliers.lastError().text()));
        return false;
    }
    suppliers.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_suppliers_name "
                                  "ON suppliers(name)"));
    QSqlQuery purchases(db);
    if (!purchases.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS purchase_orders ("
                                       " purchase_id TEXT PRIMARY KEY,"
                                       " supplier_id TEXT NOT NULL,"
                                       " status TEXT NOT NULL DEFAULT 'draft',"
                                       " created_at TEXT NOT NULL,"
                                       " received_at TEXT NOT NULL DEFAULT '',"
                                       " total_piasters INTEGER NOT NULL DEFAULT 0,"
                                       " note TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL purchase_orders table: %1").arg(purchases.lastError().text()));
        return false;
    }
    purchases.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_purchases_supplier "
                                  "ON purchase_orders(supplier_id)"));
    purchases.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_purchases_status "
                                  "ON purchase_orders(status)"));
    QSqlQuery purchaseLines(db);
    if (!purchaseLines.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS purchase_lines ("
                                           " purchase_id TEXT NOT NULL,"
                                           " line_no INTEGER NOT NULL,"
                                           " medicine_id TEXT NOT NULL,"
                                           " quantity INTEGER NOT NULL,"
                                           " unit_cost_piasters INTEGER,"
                                           " batch TEXT NOT NULL DEFAULT '',"
                                           " expiry TEXT NOT NULL DEFAULT '',"
                                           " PRIMARY KEY (purchase_id, line_no))"))) {
        logLine(QStringLiteral("FATAL purchase_lines table: %1")
                    .arg(purchaseLines.lastError().text()));
        return false;
    }
    QSqlQuery versionThirteen(db);
    versionThirteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                        "VALUES(13, '%1')")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 14: what a batch cost, and the purchase it came in on.
    //
    // Until now a batch knew how many units were in it and when they expire,
    // and nothing about money: cost of goods sold could not be worked out at
    // all. The cost is stored on the batch, in piastres, and it is allowed to
    // be NULL - a batch that arrived before this column existed, or one the
    // pharmacist received without a price, has no cost, and a report says "cost
    // not recorded" for it rather than showing a zero that reads as free stock.
    if (!columnExists(QStringLiteral("stock_lots"), QStringLiteral("unit_cost_piasters"))) {
        QSqlQuery alterCost(db);
        if (!alterCost.exec(QStringLiteral("ALTER TABLE stock_lots ADD COLUMN"
                                           " unit_cost_piasters INTEGER"))) {
            logLine(QStringLiteral("FATAL stock_lots.unit_cost_piasters: %1")
                        .arg(alterCost.lastError().text()));
            return false;
        }
    }
    if (!columnExists(QStringLiteral("stock_lots"), QStringLiteral("purchase_id"))) {
        QSqlQuery alterPurchase(db);
        if (!alterPurchase.exec(QStringLiteral("ALTER TABLE stock_lots ADD COLUMN purchase_id TEXT"))) {
            logLine(QStringLiteral("FATAL stock_lots.purchase_id: %1")
                        .arg(alterPurchase.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionFourteen(db);
    versionFourteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                        "VALUES(14, '%1')")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 16: the expenses that no purchase order covers.
    //
    // Rent, wages, the electricity bill and anything else the shop pays out are
    // money out of the same box as the purchases, and the cash figure is a lie
    // without them. Each one carries the day it was paid, a category so the
    // month can be read by kind, and a note so an old figure still says what it
    // was for.
    QSqlQuery expenses(db);
    if (!expenses.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS expenses ("
                                      " expense_id TEXT PRIMARY KEY,"
                                      " spent_day TEXT NOT NULL,"
                                      " category TEXT NOT NULL,"
                                      " amount_piasters INTEGER NOT NULL,"
                                      " note TEXT NOT NULL DEFAULT '',"
                                      " created_at TEXT NOT NULL)"))) {
        logLine(QStringLiteral("FATAL expenses table: %1").arg(expenses.lastError().text()));
        return false;
    }
    QSqlQuery expenseDay(db);
    expenseDay.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_expenses_day"
                                   " ON expenses(spent_day)"));
    QSqlQuery versionSixteen(db);
    versionSixteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                       "VALUES(16, '%1')")
                            .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 17: the delivery order.
    //
    // An order taken on the telephone is a promise: a name, a phone that rings,
    // an address and an area, the medicines the customer asked for, the fee
    // agreed, who is carrying it and when it left the shop. It is a document of
    // its own and not a sale, because the money arrives at the door - the sale
    // is posted when the driver comes back, and until then the order says where
    // it is.
    QSqlQuery deliveries(db);
    if (!deliveries.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS delivery_orders ("
            " order_id TEXT PRIMARY KEY,"
            " branch TEXT NOT NULL DEFAULT 'main',"
            " number INTEGER NOT NULL,"
            " created_at TEXT NOT NULL,"
            " created_day TEXT NOT NULL,"
            " customer_name TEXT NOT NULL DEFAULT '',"
            " phone TEXT NOT NULL DEFAULT '',"
            " address TEXT NOT NULL DEFAULT '',"
            " area TEXT NOT NULL DEFAULT '',"
            " fee_piasters INTEGER NOT NULL DEFAULT 0,"
            " status TEXT NOT NULL DEFAULT 'new',"
            " driver TEXT NOT NULL DEFAULT '',"
            " note TEXT NOT NULL DEFAULT '',"
            " preparing_at TEXT NOT NULL DEFAULT '',"
            " out_at TEXT NOT NULL DEFAULT '',"
            " delivered_at TEXT NOT NULL DEFAULT '',"
            " returned_at TEXT NOT NULL DEFAULT '',"
            " total_piasters INTEGER NOT NULL DEFAULT 0,"
            " sale_id TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL delivery_orders table: %1").arg(deliveries.lastError().text()));
        return false;
    }
    deliveries.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS idx_delivery_number "
                                   "ON delivery_orders(branch, number)"));
    deliveries.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_delivery_day "
                                   "ON delivery_orders(created_day)"));
    deliveries.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_delivery_status "
                                   "ON delivery_orders(status)"));
    QSqlQuery deliveryLines(db);
    if (!deliveryLines.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS delivery_lines ("
            " order_id TEXT NOT NULL,"
            " position INTEGER NOT NULL,"
            " medicine_id TEXT NOT NULL,"
            " name_ar TEXT NOT NULL,"
            " unit_price_piasters INTEGER NOT NULL,"
            " quantity INTEGER NOT NULL,"
            " line_total_piasters INTEGER NOT NULL,"
            " PRIMARY KEY (order_id, position))"))) {
        logLine(QStringLiteral("FATAL delivery_lines table: %1")
                    .arg(deliveryLines.lastError().text()));
        return false;
    }
    QSqlQuery versionSeventeen(db);
    versionSeventeen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                         "VALUES(17, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 18: the people who work the till.
    //
    // A pharmacy is not one person. The owner opens, a pharmacist covers the
    // evening, an assistant carries the deliveries. Each of them has an account
    // here, and every sale says which account posted it. The PIN is kept as a
    // salted hash: the program can check one and can never read one back.
    QSqlQuery staff(db);
    if (!staff.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS staff ("
                                   " staff_id TEXT PRIMARY KEY,"
                                   " name TEXT NOT NULL,"
                                   " phone TEXT NOT NULL DEFAULT '',"
                                   " role TEXT NOT NULL DEFAULT 'assistant',"
                                   " pin_hash TEXT NOT NULL DEFAULT '',"
                                   " pin_salt TEXT NOT NULL DEFAULT '',"
                                   " active INTEGER NOT NULL DEFAULT 1,"
                                   " created_at TEXT NOT NULL,"
                                   " last_seen_at TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL staff table: %1").arg(staff.lastError().text()));
        return false;
    }
    staff.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS idx_staff_name ON staff(name)"));
    // What each role may open. The rows are seeded below and are the shop's to
    // change on the Employees page; the program reads them, it does not decide.
    QSqlQuery rolePages(db);
    if (!rolePages.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS role_pages ("
                                       " role TEXT NOT NULL,"
                                       " page TEXT NOT NULL,"
                                       " allowed INTEGER NOT NULL DEFAULT 0,"
                                       " PRIMARY KEY (role, page))"))) {
        logLine(QStringLiteral("FATAL role_pages table: %1").arg(rolePages.lastError().text()));
        return false;
    }
    // A sale already posted before this version has no account against it, and
    // that is the truth about it: an empty staff_id says so rather than
    // borrowing the first name in the list.
    {
        bool haveStaffColumn = false;
        QSqlQuery columns(db);
        if (columns.exec(QStringLiteral("PRAGMA table_info(sales)"))) {
            while (columns.next())
                if (columns.value(1).toString() == QLatin1String("staff_id"))
                    haveStaffColumn = true;
        }
        if (!haveStaffColumn) {
            QSqlQuery alter(db);
            if (!alter.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN staff_id TEXT NOT NULL"
                                           " DEFAULT ''")))
            {
                logLine(QStringLiteral("staff_id on sales not added: %1")
                            .arg(alter.lastError().text()));
                return false;
            }
        }
    }
    {
        struct Seed
        {
            const char *role;
            const char *pages;
        };
        // The defaults: the owner opens everything; a pharmacist has the whole
        // shop except the staff list and the shop's own settings, which are the
        // owner's; an assistant sells, checks stock, and takes deliveries.
        const Seed seeds[] = {
            {"owner",
             "overview selling products stock customers finance reports purchasing suppliers"
             " delivery employees printing settings"},
            {"pharmacist",
             "overview selling products stock customers finance reports purchasing suppliers"
             " delivery printing"},
            {"assistant", "selling products stock customers delivery"},
        };
        const char *const allPages[] = {"overview", "selling", "products", "stock", "customers",
                                        "finance", "reports", "purchasing", "suppliers",
                                        "delivery", "employees", "printing", "settings"};
        for (const Seed &seed : seeds) {
            const QStringList allowed =
                QString::fromLatin1(seed.pages).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            for (const char *page : allPages) {
                QSqlQuery insert(db);
                insert.prepare(QStringLiteral("INSERT OR IGNORE INTO role_pages(role, page, allowed)"
                                              " VALUES (?,?,?)"));
                insert.addBindValue(QString::fromLatin1(seed.role));
                insert.addBindValue(QString::fromLatin1(page));
                insert.addBindValue(allowed.contains(QString::fromLatin1(page)) ? 1 : 0);
                insert.exec();
            }
        }
    }
    QSqlQuery versionEighteen(db);
    versionEighteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                        "VALUES(18, '%1')")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 19: what a purchase was paid for when it was written.
    //
    // Until now every purchase counted as money out of the box and as a debt to
    // the supplier at the same time, and both cannot be true of one invoice.
    // Each order now records what was actually paid against it: paid at the
    // counter means the total left the till, on account means nothing did and
    // the supplier is owed it. Orders written before this column existed are
    // marked paid, which keeps the cash figures they already fed exactly as
    // they were and claims no debt the program never recorded.
    if (!columnExists(QStringLiteral("purchase_orders"), QStringLiteral("paid_piasters"))) {
        QSqlQuery alterPaid(db);
        if (!alterPaid.exec(QStringLiteral("ALTER TABLE purchase_orders ADD COLUMN"
                                           " paid_piasters INTEGER NOT NULL DEFAULT 0"))) {
            logLine(QStringLiteral("FATAL purchase_orders.paid_piasters: %1")
                        .arg(alterPaid.lastError().text()));
            return false;
        }
        QSqlQuery markPaid(db);
        markPaid.exec(QStringLiteral("UPDATE purchase_orders SET paid_piasters = total_piasters"));
    }
    QSqlQuery versionNineteen(db);
    versionNineteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                        "VALUES(19, '%1')")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 20: a sale line that is not a medicine.
    //
    // A delivered order can post its sale with the delivery charge on it, and
    // the fare is not a medicine: it moves no stock, sits in no lot and is no
    // unit sold. It is still a line of the sale, printed last under the
    // medicines, so the slip adds up to what the customer handed over and the
    // day's takings include the fare. Every line written before this column
    // existed is a medicine, which is exactly what the default says.
    if (!columnExists(QStringLiteral("sale_lines"), QStringLiteral("kind"))) {
        QSqlQuery alterKind(db);
        if (!alterKind.exec(QStringLiteral("ALTER TABLE sale_lines ADD COLUMN"
                                           " kind TEXT NOT NULL DEFAULT 'medicine'"))) {
            logLine(QStringLiteral("FATAL sale_lines.kind: %1").arg(alterKind.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionTwenty(db);
    versionTwenty.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                      "VALUES(20, '%1')")
                           .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 21: the end of a working day.
    //
    // A close is a fact about a day that does not change afterwards: what the
    // program worked out should be in the drawer, what the shop counted, and the
    // difference between them. The expected figure is stored rather than
    // recomputed, because a sale voided the next morning must not rewrite what
    // the shop signed off the night before. One row per day, and a second close
    // of the same day is refused.
    QSqlQuery dayClosures(db);
    if (!dayClosures.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS day_closures ("
            " day TEXT PRIMARY KEY,"
            " expected_cash_piasters INTEGER NOT NULL,"
            " counted_cash_piasters INTEGER NOT NULL,"
            " difference_piasters INTEGER NOT NULL,"
            " note TEXT NOT NULL DEFAULT '',"
            " closed_at TEXT NOT NULL,"
            " staff_id TEXT NOT NULL DEFAULT '',"
            " staff_name TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL day_closures table: %1").arg(dayClosures.lastError().text()));
        return false;
    }
    // A stock take: what the program had, what the shop counted, and the
    // difference between them.
    //
    // The shelf is the lots, and a count is the only way to find out whether the
    // lots match the shelf. Each line stores the system quantity as it stood at
    // the moment of the count, so a take read back months later still says what
    // it was compared against. A take with no counted line is refused: a record
    // of having counted nothing is not a count.
    QSqlQuery stockTakes(db);
    if (!stockTakes.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS stock_takes ("
            " take_id TEXT PRIMARY KEY,"
            " taken_at TEXT NOT NULL,"
            " note TEXT NOT NULL DEFAULT '',"
            " staff_id TEXT NOT NULL DEFAULT '',"
            " staff_name TEXT NOT NULL DEFAULT '',"
            " line_count INTEGER NOT NULL,"
            " difference_units INTEGER NOT NULL)"))) {
        logLine(QStringLiteral("FATAL stock_takes table: %1").arg(stockTakes.lastError().text()));
        return false;
    }
    QSqlQuery stockTakeLines(db);
    if (!stockTakeLines.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS stock_take_lines ("
            " take_id TEXT NOT NULL,"
            " medicine_id TEXT NOT NULL,"
            " system_quantity INTEGER NOT NULL,"
            " counted_quantity INTEGER NOT NULL,"
            " difference_units INTEGER NOT NULL,"
            " note TEXT NOT NULL DEFAULT '',"
            " PRIMARY KEY (take_id, medicine_id))"))) {
        logLine(QStringLiteral("FATAL stock_take_lines table: %1")
                    .arg(stockTakeLines.lastError().text()));
        return false;
    }
    // Returning goods to a supplier: the other way stock leaves the shop.
    //
    // A return is written against the purchase the goods came in on, because
    // that is what says which boxes to take them out of and what they cost. It
    // carries its own value, taken from the cost the boxes arrived at, and a
    // line whose cost nobody recorded leaves the return's value unrecorded
    // rather than turning it into a zero the shop would read as free.
    QSqlQuery purchaseReturns(db);
    if (!purchaseReturns.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS purchase_returns ("
            " return_id TEXT PRIMARY KEY,"
            " purchase_id TEXT NOT NULL,"
            " supplier_id TEXT NOT NULL,"
            " created_at TEXT NOT NULL,"
            " total_piasters INTEGER,"
            " note TEXT NOT NULL DEFAULT '',"
            " staff_id TEXT NOT NULL DEFAULT '',"
            " staff_name TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL purchase_returns table: %1")
                    .arg(purchaseReturns.lastError().text()));
        return false;
    }
    purchaseReturns.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_returns_purchase "
                                        "ON purchase_returns(purchase_id)"));
    QSqlQuery purchaseReturnLines(db);
    if (!purchaseReturnLines.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS purchase_return_lines ("
            " return_id TEXT NOT NULL,"
            " line_no INTEGER NOT NULL,"
            " medicine_id TEXT NOT NULL,"
            " lot_id TEXT NOT NULL DEFAULT '',"
            " quantity INTEGER NOT NULL,"
            " unit_cost_piasters INTEGER,"
            " PRIMARY KEY (return_id, line_no))"))) {
        logLine(QStringLiteral("FATAL purchase_return_lines table: %1")
                    .arg(purchaseReturnLines.lastError().text()));
        return false;
    }
    // What a customer owes the shop, and what they have paid off it.
    //
    // A regular takes medicine now and pays at the end of the month. That is a
    // charge on their account; when they pay, that is a payment against it. Both
    // are rows here, in the order they happened, because a balance alone cannot
    // answer "why is it this number" - and the shop will ask.
    QSqlQuery customerLedger(db);
    if (!customerLedger.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS customer_ledger ("
            " entry_id TEXT PRIMARY KEY,"
            " customer_id TEXT NOT NULL,"
            " kind TEXT NOT NULL,"
            " amount_piasters INTEGER NOT NULL,"
            " at TEXT NOT NULL,"
            " note TEXT NOT NULL DEFAULT '',"
            " staff_id TEXT NOT NULL DEFAULT '',"
            " staff_name TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL customer_ledger table: %1")
                    .arg(customerLedger.lastError().text()));
        return false;
    }
    customerLedger.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_ledger_customer "
                                       "ON customer_ledger(customer_id)"));
    // Money paid to a supplier after the goods arrived.
    //
    // A purchase received on account is a debt, and paying it weeks later is
    // the ordinary way a pharmacy settles up. The payment is its own row so the
    // balance can be read as purchases less returns less what was paid, rather
    // than one figure nobody can take apart.
    QSqlQuery supplierPayments(db);
    if (!supplierPayments.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS supplier_payments ("
            " payment_id TEXT PRIMARY KEY,"
            " supplier_id TEXT NOT NULL,"
            " amount_piasters INTEGER NOT NULL,"
            " paid_at TEXT NOT NULL,"
            " method TEXT NOT NULL DEFAULT 'cash',"
            " note TEXT NOT NULL DEFAULT '',"
            " staff_id TEXT NOT NULL DEFAULT '',"
            " staff_name TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL supplier_payments table: %1")
                    .arg(supplierPayments.lastError().text()));
        return false;
    }
    supplierPayments.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_supplier_payments "
                                         "ON supplier_payments(supplier_id)"));
    // Migration 29: the delivery whose sale did not post.
    //
    // The refusal was put into the reply and written to the log, so the shop saw
    // it once, on the screen of the person who moved the order, and never
    // again. The order said "delivered" and the day's takings did not have the
    // money. The reason now lives on the order, where the delivery list can
    // count it and the shop can find it.
    if (!columnExists(QStringLiteral("delivery_orders"), QStringLiteral("sale_error"))) {
        QSqlQuery alterDeliveryError(db);
        if (!alterDeliveryError.exec(QStringLiteral("ALTER TABLE delivery_orders ADD COLUMN"
                                                    " sale_error TEXT NOT NULL DEFAULT ''"))) {
            logLine(QStringLiteral("FATAL delivery_orders.sale_error: %1")
                        .arg(alterDeliveryError.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionTwentyNine(db);
    versionTwentyNine.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                          "applied_at) VALUES(29, '%1')")
                               .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 30: how the shop paid the supplier.
    //
    // A payment to a supplier was one row with an amount, and the Finance totals
    // read only purchase orders and expenses, so a payment was money that left
    // the till without the day ever knowing: the drawer read short at closing by
    // exactly what had been paid, which looks like a cashier with a hand in it.
    // A payment now says how it was made, because cash leaves the drawer and a
    // card or a bank transfer does not. Payments written before this column
    // existed are cash: the screen only ever paid in cash, so that is what they
    // were.
    if (!columnExists(QStringLiteral("supplier_payments"), QStringLiteral("method"))) {
        QSqlQuery alterMethod(db);
        if (!alterMethod.exec(QStringLiteral("ALTER TABLE supplier_payments ADD COLUMN"
                                             " method TEXT NOT NULL DEFAULT 'cash'"))) {
            logLine(QStringLiteral("FATAL supplier_payments.method: %1")
                        .arg(alterMethod.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionThirty(db);
    versionThirty.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                      "applied_at) VALUES(30, '%1')")
                           .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 31: the day the money left for a purchase.
    //
    // The cash a shop paid for a purchase was counted against the day the order
    // was received, so an order paid at the counter on Monday and delivered on
    // Wednesday took the money out of Wednesday: Monday read long, Wednesday
    // read short, and an order paid for and never delivered counted nowhere at
    // all. The day the money left is now recorded on the order.
    //
    // Orders written before this column existed keep the day their money was
    // already counted on - the day they were received, or the day they were
    // written if they never were - so no figure the shop has already seen moves.
    if (!columnExists(QStringLiteral("purchase_orders"), QStringLiteral("paid_at"))) {
        QSqlQuery alterPaidAt(db);
        if (!alterPaidAt.exec(QStringLiteral("ALTER TABLE purchase_orders ADD COLUMN"
                                             " paid_at TEXT NOT NULL DEFAULT ''"))) {
            logLine(QStringLiteral("FATAL purchase_orders.paid_at: %1")
                        .arg(alterPaidAt.lastError().text()));
            return false;
        }
        QSqlQuery backfillPaidAt(db);
        if (!backfillPaidAt.exec(QStringLiteral(
                "UPDATE purchase_orders SET paid_at = CASE WHEN received_at <> ''"
                " THEN received_at ELSE created_at END"
                " WHERE paid_piasters > 0 AND paid_at = ''"))) {
            logLine(QStringLiteral("FATAL purchase_orders.paid_at backfill: %1")
                        .arg(backfillPaidAt.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionThirtyOne(db);
    versionThirtyOne.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                         "applied_at) VALUES(31, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 32: the money a supplier hands back.
    //
    // Returning goods against an order that was paid in full leaves the shop
    // owed money. Until now there was nowhere to say the money came back: the
    // return lowered the debt and the drawer never saw the notes, so the close
    // read short by exactly that amount with nothing to explain it.
    {
        QSqlQuery createRefunds(db);
        if (!createRefunds.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS supplier_refunds ("
                " refund_id TEXT PRIMARY KEY, return_id TEXT NOT NULL DEFAULT '',"
                " supplier_id TEXT NOT NULL, amount_piasters INTEGER NOT NULL,"
                " method TEXT NOT NULL DEFAULT 'cash', refunded_day TEXT NOT NULL,"
                " created_at TEXT NOT NULL, staff_id TEXT NOT NULL DEFAULT '',"
                " staff_name TEXT NOT NULL DEFAULT '')"))) {
            logLine(QStringLiteral("FATAL supplier_refunds table: %1")
                        .arg(createRefunds.lastError().text()));
            return false;
        }
        QSqlQuery refundIndex(db);
        refundIndex.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_refunds_supplier"
                                        " ON supplier_refunds(supplier_id)"));
        QSqlQuery refundDayIndex(db);
        refundDayIndex.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_refunds_day"
                                           " ON supplier_refunds(refunded_day)"));
    }
    QSqlQuery versionThirtyTwo(db);
    versionThirtyTwo.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                         "applied_at) VALUES(32, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 33: a batch with no expiry is a batch with no expiry.
    //
    // Lots written before this stored an empty string where no date was given.
    // An empty string sorts before every date, so those batches counted as
    // expired in the alerts and failed the "is it still good" test that decides
    // what is on hand: the same units were reported as expired and as not in
    // stock. The empty strings become NULL, which is what every reader already
    // understands.
    {
        QSqlQuery clearExpiry(db);
        if (!clearExpiry.exec(QStringLiteral("UPDATE stock_lots SET expiry_date = NULL"
                                             " WHERE expiry_date = ''"))) {
            logLine(QStringLiteral("FATAL stock_lots expiry clear: %1")
                        .arg(clearExpiry.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionThirtyThree(db);
    versionThirtyThree.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                           "applied_at) VALUES(33, '%1')")
                                .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 28: a receipt that has been printed, in the database.
    //
    // "Already printed" lived in the window's memory, so it was forgotten the
    // moment the program restarted - and a restart is exactly what happens
    // between a paper jam and the reprint. A sale now carries the time its
    // receipt went to the printer, which is what lets the till say "sent again"
    // instead of "sent" the morning after.
    if (!columnExists(QStringLiteral("sales"), QStringLiteral("receipt_printed_at"))) {
        QSqlQuery alterPrinted(db);
        if (!alterPrinted.exec(QStringLiteral("ALTER TABLE sales ADD COLUMN"
                                              " receipt_printed_at TEXT NOT NULL DEFAULT ''"))) {
            logLine(QStringLiteral("FATAL sales.receipt_printed_at: %1")
                        .arg(alterPrinted.lastError().text()));
            return false;
        }
    }
    QSqlQuery versionTwentyEight(db);
    versionTwentyEight.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                           "applied_at) VALUES(28, '%1')")
                                .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 27: one attempt at a money action, counted once.
    //
    // A socket can deliver a request twice - the window gave up on an answer
    // that was coming, the cashier pressed the button again, the connection
    // dropped after the write landed - and a sale that arrives twice is a
    // medicine sold twice and a receipt number used twice. The window sends a
    // key with each attempt; the first arrival claims the key, and a second
    // arrival of the same key is answered with the first answer instead of
    // being done again.
    //
    // A claim with no answer is the one case that cannot be resolved here: the
    // service died between claiming and finishing. That is answered as
    // unfinished rather than repeated, because repeating it is how the shop
    // sells the same box twice, and not repeating it only costs a person a look
    // at the sale list.
    QSqlQuery requestKeys(db);
    if (!requestKeys.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS request_keys ("
            " request_key TEXT PRIMARY KEY,"
            " command TEXT NOT NULL,"
            " claimed_at TEXT NOT NULL,"
            " reply_json TEXT NOT NULL DEFAULT '')"))) {
        logLine(QStringLiteral("FATAL request_keys table: %1").arg(requestKeys.lastError().text()));
        return false;
    }
    requestKeys.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_request_keys_claimed "
                                    "ON request_keys(claimed_at)"));
    // A month of attempts is far more than any shop needs to be protected
    // against a repeat, and the table is a record of attempts, not of sales.
    QSqlQuery pruneKeys(db);
    pruneKeys.exec(QStringLiteral("DELETE FROM request_keys WHERE claimed_at < '%1'")
                       .arg(QDateTime::currentDateTime().addDays(-30).toString(Qt::ISODate)));
    QSqlQuery versionTwentySeven(db);
    versionTwentySeven.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                           "applied_at) VALUES(27, '%1')")
                                .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    // Migration 26 had no row of its own either: the version number moved and
    // the record did not, so this database said 26 to the window while its own
    // table still ended at 25.
    QSqlQuery versionTwentySix(db);
    versionTwentySix.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, "
                                         "applied_at) VALUES(26, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTwentyFive(db);
    versionTwentyFive.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                          "VALUES(25, '%1')")
                               .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTwentyFour(db);
    versionTwentyFour.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                          "VALUES(24, '%1')")
                               .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTwentyThree(db);
    versionTwentyThree.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                           "VALUES(23, '%1')")
                                .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTwentyTwo(db);
    versionTwentyTwo.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                         "VALUES(22, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    QSqlQuery versionTwentyOne(db);
    versionTwentyOne.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                         "VALUES(21, '%1')")
                              .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));



    QSqlQuery versionFifteen(db);
    versionFifteen.exec(QStringLiteral("INSERT OR IGNORE INTO schema_migrations(version, applied_at) "
                                       "VALUES(15, '%1')")
                            .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));

    if (!db.commit()) {
        logLine(QStringLiteral("FATAL the migrations did not commit: %1").arg(db.lastError().text()));
        db.rollback();
        return false;
    }
    // This start worked, so the reason the last one failed is no longer true.
    dawak::shared::clearServiceFailure(g_dataDir);
    logLine(QStringLiteral("database open for writing at %1, schema version %2, this process is "
                           "the only writer")
                .arg(QFileInfo(path).absoluteFilePath())
                .arg(kSchemaVersion));
    return true;
}

bool tokensMatch(const QString &presented, const QString &expected)
{
    // Length-independent comparison over the bytes, so a wrong token cannot be
    // found one character at a time by timing the answer.
    const QByteArray a = presented.toUtf8();
    const QByteArray b = expected.toUtf8();
    unsigned char diff = static_cast<unsigned char>(a.size() == b.size() ? 0 : 1);
    const int n = qMax(a.size(), b.size());
    for (int i = 0; i < n; ++i) {
        const char ca = i < a.size() ? a.at(i) : '\0';
        const char cb = i < b.size() ? b.at(i) : '\0';
        diff = static_cast<unsigned char>(diff | static_cast<unsigned char>(ca ^ cb));
    }
    return diff == 0;
}

// A posted sale, read back from the database. This is the same document the till
// prints after posting, and it is read from the tables rather than kept in the
// window, so what is shown is what was stored.
QJsonObject saleDocument(QSqlDatabase &db, const QString &saleId)
{
    QSqlQuery sale(db);
    sale.prepare(QStringLiteral(
        "SELECT s.sale_id, s.branch, s.number, s.posted_at, s.posted_day, s.line_count,"
        " s.unit_count, s.total_piasters, s.currency, s.payment_method,"
        " s.amount_received_piasters, s.change_piasters, v.posted_at, v.reason, v.reason_code,"
        " (SELECT COALESCE(SUM(r.amount_piasters), 0) FROM sale_returns r"
        "  WHERE r.sale_id = s.sale_id),"
        " (SELECT COUNT(*) FROM sale_returns r WHERE r.sale_id = s.sale_id),"
        " (SELECT COALESCE(SUM(r.refund_card_piasters), 0) FROM sale_returns r"
        "  WHERE r.sale_id = s.sale_id),"
        " s.customer_id, c.name, v.refund_card_piasters, v.refund_cash_piasters,"
        " s.staff_id, (SELECT name FROM staff WHERE staff_id = s.staff_id)"
        " FROM sales s LEFT JOIN sale_voids v ON v.sale_id = s.sale_id"
        " LEFT JOIN customers c ON c.customer_id = s.customer_id"
        " WHERE s.sale_id = ?"));
    sale.addBindValue(saleId);
    if (!sale.exec() || !sale.next())
        return {};
    QJsonObject document;
    document.insert(QStringLiteral("sale_id"), sale.value(0).toString());
    document.insert(QStringLiteral("branch"), sale.value(1).toString());
    document.insert(QStringLiteral("number"), sale.value(2).toInt());
    document.insert(QStringLiteral("posted_at"), sale.value(3).toString());
    document.insert(QStringLiteral("posted_day"), sale.value(4).toString());
    document.insert(QStringLiteral("line_count"), sale.value(5).toInt());
    document.insert(QStringLiteral("unit_count"), sale.value(6).toInt());
    document.insert(QStringLiteral("total_piasters"), sale.value(7).toInt());
    document.insert(QStringLiteral("currency"), sale.value(8).toString());
    document.insert(QStringLiteral("payment_method"), sale.value(9).toString());
    document.insert(QStringLiteral("amount_received_piasters"), sale.value(10).toInt());
    document.insert(QStringLiteral("change_piasters"), sale.value(11).toInt());
    // A void is a document of its own; a sale that has one is marked, never
    // deleted and never rewritten.
    document.insert(QStringLiteral("voided"), !sale.value(12).toString().isEmpty());
    document.insert(QStringLiteral("voided_at"), sale.value(12).toString());
    document.insert(QStringLiteral("void_reason"), sale.value(13).toString());
    document.insert(QStringLiteral("void_reason_code"), sale.value(14).toString());
    document.insert(QStringLiteral("returned_piasters"), sale.value(15).toInt());
    document.insert(QStringLiteral("return_count"), sale.value(16).toInt());
    document.insert(QStringLiteral("returned_on_card_piasters"), sale.value(17).toInt());
    document.insert(QStringLiteral("customer_id"), sale.value(18).toString());
    document.insert(QStringLiteral("customer_name"), sale.value(19).toString());
    // How a void's money went back: over the terminal and out of the drawer.
    document.insert(QStringLiteral("void_refund_card_piasters"), sale.value(20).toInt());
    document.insert(QStringLiteral("void_refund_cash_piasters"), sale.value(21).toInt());
    // Which account posted it. A sale from before staff accounts existed, or
    // one posted with nobody signed in, carries an empty id and an empty name:
    // the record says it does not know rather than naming someone who was not
    // there.
    document.insert(QStringLiteral("staff_id"), sale.value(22).toString());
    document.insert(QStringLiteral("staff_name"), sale.value(23).toString());

    // How the money arrived, row by row, next to the summary the sale carries.
    QSqlQuery payments(db);
    payments.prepare(QStringLiteral(
        "SELECT method, amount_piasters, tendered_piasters, change_piasters, card_type"
        " FROM sale_payments WHERE sale_id = ? ORDER BY position"));
    payments.addBindValue(saleId);
    QJsonArray paymentArray;
    if (payments.exec()) {
        while (payments.next()) {
            QJsonObject payment;
            payment.insert(QStringLiteral("method"), payments.value(0).toString());
            payment.insert(QStringLiteral("amount_piasters"), payments.value(1).toInt());
            payment.insert(QStringLiteral("tendered_piasters"), payments.value(2).toInt());
            payment.insert(QStringLiteral("change_piasters"), payments.value(3).toInt());
            payment.insert(QStringLiteral("card_type"), payments.value(4).toString());
            paymentArray.append(payment);
        }
    }
    document.insert(QStringLiteral("payments"), paymentArray);

    QSqlQuery lines(db);
    lines.prepare(QStringLiteral(
        "SELECT sl.medicine_id, sl.name_ar, sl.unit_ar, sl.unit_price_piasters, sl.quantity,"
        " sl.line_total_piasters, sl.position,"
        " (SELECT COALESCE(SUM(rl.quantity), 0) FROM sale_return_lines rl"
        "  JOIN sale_returns r ON r.return_id = rl.return_id"
        "  WHERE r.sale_id = sl.sale_id AND rl.sale_position = sl.position),"
        " (SELECT COUNT(*) FROM stock_lots l WHERE l.medicine_id = sl.medicine_id),"
        " (SELECT COALESCE(SUM(l.quantity), 0) FROM stock_lots l"
        "  WHERE l.medicine_id = sl.medicine_id),"
        " sl.name_en,"
        // The same test the catalogue list makes: if another medicine carries
        // this Arabic name, the line must lead with the Latin name or two lines
        // on one invoice read alike.
        " (SELECT COUNT(*) FROM medicines m WHERE m.name_ar = sl.name_ar) > 1,"
        " sl.override_reason, sl.kind"
        " FROM sale_lines sl WHERE sl.sale_id = ? ORDER BY sl.position"));
    lines.addBindValue(saleId);
    QJsonArray lineArray;
    if (lines.exec()) {
        while (lines.next()) {
            QJsonObject line;
            line.insert(QStringLiteral("medicine_id"), lines.value(0).toString());
            line.insert(QStringLiteral("name"), lines.value(1).toString());
            line.insert(QStringLiteral("unit"), lines.value(2).toString());
            line.insert(QStringLiteral("unit_price_piasters"), lines.value(3).toInt());
            line.insert(QStringLiteral("quantity"), lines.value(4).toInt());
            line.insert(QStringLiteral("line_total_piasters"), lines.value(5).toInt());
            line.insert(QStringLiteral("position"), lines.value(6).toInt());
            const int returned = lines.value(7).toInt();
            line.insert(QStringLiteral("returned_quantity"), returned);
            line.insert(QStringLiteral("returnable_quantity"),
                        lines.value(4).toInt() - returned);
            // Whether this medicine is counted at all, and what is left on the
            // shelf after the sale. The till says "last unit" quietly when a
            // tracked medicine runs out, so the shop reorders before a customer
            // asks for it and it is gone.
            line.insert(QStringLiteral("tracked"), lines.value(8).toInt() > 0);
            line.insert(QStringLiteral("stock_remaining"), lines.value(9).toInt());
            // The Latin name as it was written on the line at the time of the
            // sale, not as the catalogue spells it now.
            line.insert(QStringLiteral("name_en"), lines.value(10).toString());
            line.insert(QStringLiteral("name_ar_shared"), lines.value(11).toInt() > 0);
            // Why this line did not take the nearest expiry, when it did not.
            line.insert(QStringLiteral("override_reason"), lines.value(12).toString());
            // A line is a medicine unless it says otherwise. A charge - the
            // delivery fare - has no units to give back and no stock behind it.
            const QString kind = lines.value(13).toString();
            line.insert(QStringLiteral("kind"),
                        kind.isEmpty() ? QStringLiteral("medicine") : kind);
            if (kind == QLatin1String("charge"))
                line.insert(QStringLiteral("returnable_quantity"), 0);
            lineArray.append(line);
        }
    }
    document.insert(QStringLiteral("lines"), lineArray);

    QSqlQuery returns(db);
    // The card a return went back on is the card the sale came on, and it
    // travels with the return so the slip can name it: the slip draws the
    // returns a sale carries, not a document of their own.
    returns.prepare(QStringLiteral(
        "SELECT return_id, posted_at, amount_piasters, unit_count,"
        " reason, reason_code, refund_card_piasters, refund_cash_piasters,"
        " (SELECT sp.card_type FROM sale_payments sp WHERE sp.sale_id = r.sale_id"
        "  AND sp.method = 'card' LIMIT 1)"
        " FROM sale_returns r WHERE sale_id = ? ORDER BY posted_at"));
    returns.addBindValue(saleId);
    QJsonArray returnArray;
    if (returns.exec()) {
        while (returns.next()) {
            QJsonObject item;
            item.insert(QStringLiteral("return_id"), returns.value(0).toString());
            item.insert(QStringLiteral("posted_at"), returns.value(1).toString());
            item.insert(QStringLiteral("amount_piasters"), returns.value(2).toInt());
            item.insert(QStringLiteral("unit_count"), returns.value(3).toInt());
            item.insert(QStringLiteral("reason"), returns.value(4).toString());
            item.insert(QStringLiteral("reason_code"), returns.value(5).toString());
            item.insert(QStringLiteral("refund_card_piasters"), returns.value(6).toInt());
            item.insert(QStringLiteral("refund_cash_piasters"), returns.value(7).toInt());
            item.insert(QStringLiteral("card_type"), returns.value(8).toString());
            // What actually came back, line by line: a slip that says only
            // "50.00 returned" does not tell the customer or an inspector
            // which medicine went back into the shop.
            QSqlQuery returnLineRows(db);
            returnLineRows.prepare(QStringLiteral(
                "SELECT rl.sale_position, rl.quantity, rl.unit_price_piasters,"
                " rl.line_total_piasters, sl.name_ar, sl.name_en,"
                " (SELECT COUNT(*) FROM medicines m WHERE m.name_ar = sl.name_ar) > 1"
                " FROM sale_return_lines rl"
                " LEFT JOIN sale_lines sl ON sl.sale_id = ? AND sl.position = rl.sale_position"
                " WHERE rl.return_id = ? ORDER BY rl.position"));
            returnLineRows.addBindValue(saleId);
            returnLineRows.addBindValue(returns.value(0).toString());
            QJsonArray returnLineArray;
            if (returnLineRows.exec()) {
                while (returnLineRows.next()) {
                    QJsonObject line;
                    line.insert(QStringLiteral("sale_position"), returnLineRows.value(0).toInt());
                    line.insert(QStringLiteral("quantity"), returnLineRows.value(1).toInt());
                    line.insert(QStringLiteral("unit_price_piasters"), returnLineRows.value(2).toInt());
                    line.insert(QStringLiteral("line_total_piasters"), returnLineRows.value(3).toInt());
                    line.insert(QStringLiteral("name"), returnLineRows.value(4).toString());
                    line.insert(QStringLiteral("name_en"), returnLineRows.value(5).toString());
                    line.insert(QStringLiteral("name_ar_shared"),
                                returnLineRows.value(6).toInt() > 0);
                    returnLineArray.append(line);
                }
            }
            item.insert(QStringLiteral("lines"), returnLineArray);
            returnArray.append(item);
        }
    }
    document.insert(QStringLiteral("returns"), returnArray);
    return document;
}

// A return brings part of a sale back and leaves the rest standing. The
// quantity that comes back is checked against what is left of that line after
// every earlier return, so a line cannot be returned twice over, and the stock
// movement is written for the quantity that actually came back.
// The shelf, declared here because a return needs it before it is defined
// below: the units that come back go to the lots they went out from.
bool allocateFromLots(QSqlDatabase &db, const QString &medicineId, int quantity,
                      QVector<QPair<QString, int>> *taken, bool *tracked, QString *error);
bool restoreToLots(QSqlDatabase &db, const QString &saleId, int salePosition, int quantity,
                   QVector<QPair<QString, int>> *restored, QString *error);

// What a sale was actually charged on a card. A refund cannot go back over the
// terminal for more than the card took, so this is the ceiling on the card part
// of any reversal of this sale.
// One number, read once, and whether it could be read at all.
//
// Every figure below used to be read as "if the query worked, take the value;
// otherwise leave zero". A query that fails therefore became a number the shop
// believes: a day with no takings, a supplier who is owed nothing, a card
// refund paid out of the drawer. A failure has to be a failure.
bool readAggregate(QSqlDatabase &db, const QString &sql, const QVariantList &binds, qint64 *value,
                   QString *error, const char *code)
{
    QSqlQuery query(db);
    if (!query.prepare(sql)) {
        if (error)
            *error = QString::fromLatin1(code) + QLatin1Char(':') + query.lastError().text();
        return false;
    }
    for (const QVariant &bind : binds)
        query.addBindValue(bind);
    if (!query.exec() || !query.next()) {
        if (error)
            *error = QString::fromLatin1(code) + QLatin1Char(':') + query.lastError().text();
        return false;
    }
    if (value)
        *value = query.value(0).toLongLong();
    return true;
}

int cardChargedOnSale(QSqlDatabase &db, const QString &saleId, QString *error)
{
    qint64 charged = 0;
    // A card refund that cannot read what the card took goes out as cash, and
    // the drawer is short by it. So the failure travels.
    if (!readAggregate(db,
                       QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0) FROM sale_payments"
                                      " WHERE sale_id = ? AND method = 'card'"),
                       {saleId}, &charged, error, "card-read-failed"))
        return 0;
    return int(charged);
}

QJsonObject returnSale(QSqlDatabase &db, const QString &saleId, const QJsonArray &linesIn,
                       const QString &reasonCode, const QString &reason, QString *error)
{
    if (linesIn.isEmpty()) {
        *error = QStringLiteral("empty-return");
        return {};
    }
    QSqlQuery sale(db);
    sale.prepare(QStringLiteral("SELECT total_piasters FROM sales WHERE sale_id = ?"));
    sale.addBindValue(saleId);
    if (!sale.exec() || !sale.next()) {
        *error = QStringLiteral("unknown-sale");
        return {};
    }
    QSqlQuery voidCheck(db);
    voidCheck.prepare(QStringLiteral("SELECT void_id FROM sale_voids WHERE sale_id = ?"));
    voidCheck.addBindValue(saleId);
    if (voidCheck.exec() && voidCheck.next()) {
        // A voided sale has already been reversed in full; returning part of it
        // would reverse the same stock twice.
        *error = QStringLiteral("sale-voided");
        return {};
    }

    struct ReturnLine
    {
        int salePosition = 0;
        QString medicineId;
        int quantity = 0;
        int unitPiasters = 0;
    };
    QVector<ReturnLine> lines;
    int amount = 0;
    int unitCount = 0;
    for (const QJsonValue &value : linesIn) {
        const QJsonObject item = value.toObject();
        const int position = item.value(QStringLiteral("position")).toInt();
        const int quantity = item.value(QStringLiteral("quantity")).toInt();
        if (quantity < 1) {
            *error = QStringLiteral("bad-line");
            return {};
        }
        QSqlQuery sold(db);
        sold.prepare(QStringLiteral(
            "SELECT sl.medicine_id, sl.unit_price_piasters, sl.quantity,"
            " (SELECT COALESCE(SUM(rl.quantity), 0) FROM sale_return_lines rl"
            "  JOIN sale_returns r ON r.return_id = rl.return_id"
            "  WHERE r.sale_id = sl.sale_id AND rl.sale_position = sl.position)"
            " FROM sale_lines sl WHERE sl.sale_id = ? AND sl.position = ?"));
        sold.addBindValue(saleId);
        sold.addBindValue(position);
        if (!sold.exec() || !sold.next()) {
            *error = QStringLiteral("unknown-line:%1").arg(position);
            return {};
        }
        const int soldQuantity = sold.value(2).toInt();
        const int alreadyReturned = sold.value(3).toInt();
        const int remaining = soldQuantity - alreadyReturned;
        if (quantity > remaining) {
            *error = QStringLiteral("over-return:%1:%2:%3")
                         .arg(position)
                         .arg(quantity)
                         .arg(remaining);
            return {};
        }
        ReturnLine line;
        line.salePosition = position;
        line.medicineId = sold.value(0).toString();
        line.unitPiasters = sold.value(1).toInt();
        line.quantity = quantity;
        lines.append(line);
        amount += line.unitPiasters * quantity;
        unitCount += quantity;
    }

    const QDateTime now = QDateTime::currentDateTime();
    const QString postedAt = now.toString(Qt::ISODate);
    const QString postedDay = now.date().toString(Qt::ISODate);
    QSqlQuery countReturns(db);
    countReturns.prepare(QStringLiteral("SELECT COUNT(*) FROM sale_returns WHERE sale_id = ?"));
    countReturns.addBindValue(saleId);
    int sequence = 1;
    if (countReturns.exec() && countReturns.next())
        sequence = countReturns.value(0).toInt() + 1;
    const QString returnId = QStringLiteral("return-%1-%2").arg(saleId).arg(sequence);

    // Where this refund goes. The card is refunded first, up to what it was
    // charged and less whatever an earlier return already put back on it; the
    // rest of the amount is handed over in cash. A sale paid wholly in cash
    // refunds wholly in cash, and a sale paid wholly on a card refunds wholly
    // on the card.
    QSqlQuery refundedAlready(db);
    refundedAlready.prepare(QStringLiteral("SELECT COALESCE(SUM(refund_card_piasters), 0)"
                                           " FROM sale_returns WHERE sale_id = ?"));
    refundedAlready.addBindValue(saleId);
    int alreadyOnCard = 0;
    if (refundedAlready.exec() && refundedAlready.next())
        alreadyOnCard = refundedAlready.value(0).toInt();
    QString cardError;
    const int cardRoom = qMax(0, cardChargedOnSale(db, saleId, &cardError) - alreadyOnCard);
    if (!cardError.isEmpty()) {
        *error = cardError;
        return {};
    }
    const int refundCard = qMin(amount, cardRoom);
    const int refundCash = amount - refundCard;

    if (!db.transaction()) {
        *error = QStringLiteral("cannot-start-transaction");
        return {};
    }
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO sale_returns (return_id, sale_id, posted_at,"
                                  " posted_day, reason_code, reason, amount_piasters, unit_count,"
                                  " refund_card_piasters, refund_cash_piasters)"
                                  " VALUES (?,?,?,?,?,?,?,?,?,?)"));
    insert.addBindValue(returnId);
    insert.addBindValue(saleId);
    insert.addBindValue(postedAt);
    insert.addBindValue(postedDay);
    insert.addBindValue(reasonCode);
    insert.addBindValue(reason);
    insert.addBindValue(amount);
    insert.addBindValue(unitCount);
    insert.addBindValue(refundCard);
    insert.addBindValue(refundCash);
    if (!insert.exec()) {
        *error = QStringLiteral("insert-return:%1").arg(insert.lastError().text());
        db.rollback();
        return {};
    }
    for (int index = 0; index < lines.size(); ++index) {
        const ReturnLine &line = lines.at(index);
        QSqlQuery lineInsert(db);
        lineInsert.prepare(QStringLiteral("INSERT INTO sale_return_lines (return_id, position,"
                                          " sale_position, medicine_id, quantity,"
                                          " unit_price_piasters, line_total_piasters)"
                                          " VALUES (?,?,?,?,?,?,?)"));
        lineInsert.addBindValue(returnId);
        lineInsert.addBindValue(index);
        lineInsert.addBindValue(line.salePosition);
        lineInsert.addBindValue(line.medicineId);
        lineInsert.addBindValue(line.quantity);
        lineInsert.addBindValue(line.unitPiasters);
        lineInsert.addBindValue(line.unitPiasters * line.quantity);
        if (!lineInsert.exec()) {
            *error = QStringLiteral("insert-return-line:%1").arg(lineInsert.lastError().text());
            db.rollback();
            return {};
        }
        QVector<QPair<QString, int>> restored;
        if (!restoreToLots(db, saleId, line.salePosition, line.quantity, &restored, error)) {
            db.rollback();
            return {};
        }
        if (restored.isEmpty()) {
            QSqlQuery movement(db);
            movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id, medicine_id,"
                                            " sale_id, quantity_delta, reason, posted_at)"
                                            " VALUES (?,?,?,?,?,?)"));
            movement.addBindValue(returnId + QStringLiteral("-") + QString::number(index));
            movement.addBindValue(line.medicineId);
            movement.addBindValue(saleId);
            movement.addBindValue(line.quantity);
            movement.addBindValue(QStringLiteral("return"));
            movement.addBindValue(postedAt);
            if (!movement.exec()) {
                *error = QStringLiteral("insert-return-movement:%1")
                             .arg(movement.lastError().text());
                db.rollback();
                return {};
            }
        } else {
            for (int back = 0; back < restored.size(); ++back) {
                QSqlQuery movement(db);
                movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id,"
                                                " medicine_id, sale_id, quantity_delta, reason,"
                                                " posted_at, lot_id) VALUES (?,?,?,?,?,?,?)"));
                movement.addBindValue(returnId + QStringLiteral("-") + QString::number(index)
                                      + QStringLiteral("-") + QString::number(back));
                movement.addBindValue(line.medicineId);
                movement.addBindValue(saleId);
                movement.addBindValue(restored.at(back).second);
                movement.addBindValue(QStringLiteral("return"));
                movement.addBindValue(postedAt);
                movement.addBindValue(restored.at(back).first);
                if (!movement.exec()) {
                    *error = QStringLiteral("insert-return-movement:%1")
                                 .arg(movement.lastError().text());
                    db.rollback();
                    return {};
                }
            }
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("commit:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }

    QJsonObject document;
    document.insert(QStringLiteral("return_id"), returnId);
    document.insert(QStringLiteral("sale_id"), saleId);
    document.insert(QStringLiteral("posted_at"), postedAt);
    document.insert(QStringLiteral("posted_day"), postedDay);
    document.insert(QStringLiteral("reason_code"), reasonCode);
    document.insert(QStringLiteral("reason"), reason);
    document.insert(QStringLiteral("amount_piasters"), amount);
    document.insert(QStringLiteral("unit_count"), unitCount);
    // Where the money went back: over the terminal, out of the drawer, or both.
    document.insert(QStringLiteral("refund_card_piasters"), refundCard);
    document.insert(QStringLiteral("refund_cash_piasters"), refundCash);
    // Which card it goes back on: the one it came on. The service allows one
    // card payment per sale, so there is nothing to choose between here.
    QString refundCardType;
    QSqlQuery cardQuery(db);
    cardQuery.prepare(QStringLiteral("SELECT card_type FROM sale_payments"
                                     " WHERE sale_id = ? AND method = 'card' LIMIT 1"));
    cardQuery.addBindValue(saleId);
    if (cardQuery.exec() && cardQuery.next())
        refundCardType = cardQuery.value(0).toString();
    document.insert(QStringLiteral("card_type"), refundCardType);
    return document;
}

// One customer, as the shop sees them: the name they gave, the phone they call
// on, where a delivery goes, and what they have bought so far. The totals leave
// out voided sales, because a voided sale is not a purchase.
// --- The customer's account ------------------------------------------------
//
// A charge is goods taken on account; a payment is money handed over against
// them. The balance is the charges less the payments, and it is worked out from
// the rows every time rather than kept as a running total, so a balance can
// always be explained by the entries that make it.

int customerBalance(QSqlDatabase &db, const QString &customerId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT COALESCE(SUM(CASE WHEN kind = 'charge' THEN amount_piasters"
        " ELSE -amount_piasters END), 0) FROM customer_ledger WHERE customer_id = ?"));
    query.addBindValue(customerId);
    if (query.exec() && query.next())
        return query.value(0).toInt();
    return 0;
}

QJsonArray customerLedgerEntries(QSqlDatabase &db, const QString &customerId, int limit)
{
    QJsonArray entries;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT entry_id, kind, amount_piasters, at, note, staff_name FROM customer_ledger"
        " WHERE customer_id = ? ORDER BY at DESC, rowid DESC LIMIT ?"));
    rows.addBindValue(customerId);
    rows.addBindValue(limit);
    if (rows.exec()) {
        while (rows.next()) {
            QJsonObject entry;
            entry.insert(QStringLiteral("entry_id"), rows.value(0).toString());
            entry.insert(QStringLiteral("kind"), rows.value(1).toString());
            entry.insert(QStringLiteral("amount_piasters"), rows.value(2).toInt());
            entry.insert(QStringLiteral("at"), rows.value(3).toString());
            entry.insert(QStringLiteral("note"), rows.value(4).toString());
            entry.insert(QStringLiteral("staff_name"), rows.value(5).toString());
            entries.append(entry);
        }
    }
    return entries;
}

QJsonObject saveCustomerEntry(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString customerId = in.value(QStringLiteral("customer_id")).toString().trimmed();
    QSqlQuery customer(db);
    customer.prepare(QStringLiteral("SELECT name FROM customers WHERE customer_id = ?"));
    customer.addBindValue(customerId);
    if (customerId.isEmpty() || !customer.exec() || !customer.next()) {
        *error = QStringLiteral("unknown-customer:%1").arg(customerId);
        return {};
    }
    const QString kind = in.value(QStringLiteral("kind")).toString().trimmed();
    if (kind != QLatin1String("charge") && kind != QLatin1String("payment")) {
        *error = QStringLiteral("ledger-kind-bad:%1").arg(kind);
        return {};
    }
    const QJsonValue amountValue = in.value(QStringLiteral("amount_piasters"));
    bool amountOk = false;
    const int amount = amountValue.isDouble() ? amountValue.toInt()
                                              : amountValue.toString().trimmed().toInt(&amountOk);
    if (!amountValue.isDouble() && !amountOk) {
        *error = QStringLiteral("ledger-amount-bad");
        return {};
    }
    if (amount < 1 || amount > 100000000) {
        *error = QStringLiteral("ledger-amount-bad:%1").arg(amount);
        return {};
    }
    // Paying more than is owed would leave the shop holding the customer's
    // money as a negative debt, which is not a thing this page can mean.
    if (kind == QLatin1String("payment")) {
        const int owed = customerBalance(db, customerId);
        if (amount > owed) {
            *error = QStringLiteral("ledger-payment-too-much:%1:%2").arg(amount).arg(owed);
            return {};
        }
    }
    QString note = in.value(QStringLiteral("note")).toString().trimmed();
    if (note.isNull())
        note = QStringLiteral("");
    QString staffId = in.value(QStringLiteral("staff_id")).toString();
    QString staffName = in.value(QStringLiteral("staff_name")).toString().trimmed();
    if (staffId.isNull())
        staffId = QStringLiteral("");
    if (staffName.isNull())
        staffName = QStringLiteral("");
    if (staffName.isEmpty() && !staffId.isEmpty()) {
        QSqlQuery person(db);
        person.prepare(QStringLiteral("SELECT name FROM staff WHERE staff_id = ?"));
        person.addBindValue(staffId);
        if (person.exec() && person.next())
            staffName = person.value(0).toString();
    }
    const QString entryId = QStringLiteral("led-%1")
                                .arg(QUuid::createUuid().toString(QUuid::Id128).left(16));
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO customer_ledger (entry_id, customer_id, kind, amount_piasters, at, note,"
        " staff_id, staff_name) VALUES (?,?,?,?,?,?,?,?)"));
    insert.addBindValue(entryId);
    insert.addBindValue(customerId);
    insert.addBindValue(kind);
    insert.addBindValue(amount);
    insert.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    insert.addBindValue(note);
    insert.addBindValue(staffId);
    insert.addBindValue(staffName);
    if (!insert.exec()) {
        *error = QStringLiteral("ledger-failed:%1").arg(insert.lastError().text());
        return {};
    }
    QJsonObject written;
    written.insert(QStringLiteral("entry_id"), entryId);
    written.insert(QStringLiteral("customer_id"), customerId);
    written.insert(QStringLiteral("customer_name"), customer.value(0).toString());
    written.insert(QStringLiteral("kind"), kind);
    written.insert(QStringLiteral("amount_piasters"), amount);
    written.insert(QStringLiteral("owed_piasters"), customerBalance(db, customerId));
    logLine(QStringLiteral("customer account %1 %2 piastres, balance now %3")
                .arg(kind)
                .arg(amount)
                .arg(written.value(QStringLiteral("owed_piasters")).toInt()));
    return written;
}

// --- What the shop owes a supplier ---------------------------------------
//
// The debt is the opening balance the supplier came with, plus every received
// order that was not paid for at the door, less what was returned against those
// orders, less what has been paid since. Each part is a separate figure so the
// balance can be explained, and a return whose value nobody recorded reduces
// nothing: an unpriced return is not a discount.

struct SupplierAccount
{
    int opening = 0;
    int purchased = 0;
    int unpaid = 0;
    int returned = 0;
    int paid = 0;
    // Orders received with a line that carries no price. Their total is not a
    // total, so they are left out of what the shop owes and named apart: a
    // debt that quietly leaves them out understates what the supplier is due.
    int provisional = 0;
    // Money a supplier handed back in cash for returned goods. It settles the
    // credit the return created, so it is added back here; without it the shop
    // looks owed money it has already taken back.
    int refunded = 0;
    // One arithmetic, so the list, the supplier's page, the balance and the
    // close cannot each work the debt out a different way.
    int balance() const { return opening + unpaid - returned - paid + refunded; }
    // False when any part of it could not be read. The figures beside it are
    // then not a balance, and nothing may print them as one.
    bool ok = true;
};

SupplierAccount supplierAccount(QSqlDatabase &db, const QString &supplierId, QString *error)
{
    SupplierAccount account;
    QSqlQuery supplier(db);
    supplier.prepare(QStringLiteral("SELECT opening_balance_piasters FROM suppliers"
                                    " WHERE supplier_id = ?"));
    supplier.addBindValue(supplierId);
    if (!supplier.exec() || !supplier.next()) {
        // A supplier that is not there is not a supplier who is owed nothing.
        account.ok = false;
        if (error)
            *error = QStringLiteral("supplier-read-failed:") + supplier.lastError().text();
        return account;
    }
    account.opening = supplier.value(0).toInt();

    qint64 purchased = 0;
    qint64 unpaid = 0;
    qint64 returned = 0;
    qint64 paid = 0;
    qint64 provisional = 0;
    qint64 refunded = 0;
    account.ok =
        readAggregate(db,
                      QStringLiteral("SELECT COALESCE(SUM(total_piasters), 0)"
                                     " FROM purchase_orders WHERE supplier_id = ?"
                                     " AND status = 'received'"),
                      {supplierId}, &purchased, error, "supplier-purchases-failed")
        && readAggregate(db,
                         QStringLiteral("SELECT COALESCE(SUM(total_piasters - paid_piasters), 0)"
                                        " FROM purchase_orders p WHERE p.supplier_id = ?"
                                        " AND p.status = 'received'"
                                        " AND NOT EXISTS (SELECT 1 FROM purchase_lines l"
                                        "  WHERE l.purchase_id = p.purchase_id"
                                        "  AND l.unit_cost_piasters IS NULL)"),
                         {supplierId}, &unpaid, error, "supplier-unpaid-failed")
        && readAggregate(db,
                         QStringLiteral("SELECT COUNT(*) FROM purchase_orders p"
                                        " WHERE p.supplier_id = ? AND p.status = 'received'"
                                        " AND EXISTS (SELECT 1 FROM purchase_lines l"
                                        "  WHERE l.purchase_id = p.purchase_id"
                                        "  AND l.unit_cost_piasters IS NULL)"),
                         {supplierId}, &provisional, error, "supplier-provisional-failed")
        && readAggregate(db,
                         QStringLiteral("SELECT COALESCE(SUM(total_piasters), 0)"
                                        " FROM purchase_returns WHERE supplier_id = ?"
                                        " AND total_piasters IS NOT NULL"),
                         {supplierId}, &returned, error, "supplier-returns-failed")
        && readAggregate(db,
                         QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0)"
                                        " FROM supplier_payments WHERE supplier_id = ?"),
                         {supplierId}, &paid, error, "supplier-payments-failed")
        && readAggregate(db,
                         QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0)"
                                        " FROM supplier_refunds WHERE supplier_id = ?"),
                         {supplierId}, &refunded, error, "supplier-refunds-failed");
    if (!account.ok)
        return account;
    account.purchased = int(purchased);
    account.unpaid = int(unpaid);
    account.returned = int(returned);
    account.paid = int(paid);
    account.provisional = int(provisional);
    account.refunded = int(refunded);
    return account;
}

int supplierOwed(QSqlDatabase &db, const QString &supplierId, QString *error)
{
    const SupplierAccount account = supplierAccount(db, supplierId, error);
    if (!account.ok) {
        if (error && error->isEmpty())
            *error = QStringLiteral("supplier-read-failed");
        return 0;
    }
    return account.balance();
}

QJsonObject saveSupplierPayment(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString supplierId = in.value(QStringLiteral("supplier_id")).toString().trimmed();
    QSqlQuery supplier(db);
    supplier.prepare(QStringLiteral("SELECT name FROM suppliers WHERE supplier_id = ?"));
    supplier.addBindValue(supplierId);
    if (supplierId.isEmpty() || !supplier.exec() || !supplier.next()) {
        *error = QStringLiteral("unknown-supplier:%1").arg(supplierId);
        return {};
    }
    const QJsonValue amountValue = in.value(QStringLiteral("amount_piasters"));
    bool amountOk = false;
    const int amount = amountValue.isDouble() ? amountValue.toInt()
                                              : amountValue.toString().trimmed().toInt(&amountOk);
    if (!amountValue.isDouble() && !amountOk) {
        *error = QStringLiteral("supplier-payment-bad");
        return {};
    }
    if (amount < 1 || amount > 100000000) {
        *error = QStringLiteral("supplier-payment-bad:%1").arg(amount);
        return {};
    }
    QString owedError;
    const int owed = supplierOwed(db, supplierId, &owedError);
    if (!owedError.isEmpty()) {
        // Paying against a balance nobody could read is how a shop pays a
        // supplier twice, or pays one it does not owe.
        *error = QStringLiteral("supplier-balance-unreadable:") + owedError;
        return {};
    }
    if (amount > owed) {
        *error = QStringLiteral("supplier-payment-too-much:%1:%2").arg(amount).arg(owed);
        return {};
    }
    // How the money left. Cash comes out of the drawer and the day has to know
    // it; a card, a wallet or a bank transfer is money the shop paid without a
    // note passing over the counter, and counting that in the drawer figure
    // would make the close read long by exactly that much. A caller that does
    // not say is paying cash, which is the only way the screen paid before it
    // asked.
    QString method = in.value(QStringLiteral("method")).toString().trimmed().toLower();
    if (method.isEmpty())
        method = QStringLiteral("cash");
    if (method != QStringLiteral("cash") && method != QStringLiteral("card")
        && method != QStringLiteral("bank") && method != QStringLiteral("wallet")) {
        *error = QStringLiteral("supplier-payment-bad-method:%1").arg(method);
        return {};
    }
    QString note = in.value(QStringLiteral("note")).toString().trimmed();
    if (note.isNull())
        note = QStringLiteral("");
    QString staffId = in.value(QStringLiteral("staff_id")).toString();
    QString staffName = in.value(QStringLiteral("staff_name")).toString().trimmed();
    if (staffId.isNull())
        staffId = QStringLiteral("");
    if (staffName.isNull())
        staffName = QStringLiteral("");
    if (staffName.isEmpty() && !staffId.isEmpty()) {
        QSqlQuery person(db);
        person.prepare(QStringLiteral("SELECT name FROM staff WHERE staff_id = ?"));
        person.addBindValue(staffId);
        if (person.exec() && person.next())
            staffName = person.value(0).toString();
    }
    const QString paymentId = QStringLiteral("supay-%1")
                                  .arg(QUuid::createUuid().toString(QUuid::Id128).left(16));
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO supplier_payments (payment_id, supplier_id, amount_piasters, paid_at, note,"
        " staff_id, staff_name, method) VALUES (?,?,?,?,?,?,?,?)"));
    insert.addBindValue(paymentId);
    insert.addBindValue(supplierId);
    insert.addBindValue(amount);
    insert.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    insert.addBindValue(note);
    insert.addBindValue(staffId);
    insert.addBindValue(staffName);
    insert.addBindValue(method);
    if (!insert.exec()) {
        *error = QStringLiteral("supplier-payment-failed:%1").arg(insert.lastError().text());
        return {};
    }
    QJsonObject written;
    written.insert(QStringLiteral("payment_id"), paymentId);
    written.insert(QStringLiteral("supplier_id"), supplierId);
    written.insert(QStringLiteral("supplier_name"), supplier.value(0).toString());
    written.insert(QStringLiteral("amount_piasters"), amount);
    {
        QString afterError;
        const int after = supplierOwed(db, supplierId, &afterError);
        if (afterError.isEmpty())
            written.insert(QStringLiteral("owed_piasters"), after);
        else
            written.insert(QStringLiteral("owed_error"), afterError);
    }
    logLine(QStringLiteral("supplier payment %1 piasters to %2, balance now %3")
                .arg(amount)
                .arg(supplierId)
                .arg(written.value(QStringLiteral("owed_piasters")).toInt()));
    return written;
}

QJsonObject customerDocument(QSqlDatabase &db, const QString &customerId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT customer_id, name, phone, address, note, created_at,"
                                 " updated_at FROM customers WHERE customer_id = ?"));
    query.addBindValue(customerId);
    if (!query.exec() || !query.next())
        return {};
    QJsonObject customer;
    customer.insert(QStringLiteral("customer_id"), query.value(0).toString());
    customer.insert(QStringLiteral("name"), query.value(1).toString());
    customer.insert(QStringLiteral("phone"), query.value(2).toString());
    customer.insert(QStringLiteral("address"), query.value(3).toString());
    customer.insert(QStringLiteral("note"), query.value(4).toString());
    customer.insert(QStringLiteral("created_at"), query.value(5).toString());
    customer.insert(QStringLiteral("updated_at"), query.value(6).toString());
    QSqlQuery totals(db);
    totals.prepare(QStringLiteral(
        "SELECT COUNT(*), COALESCE(SUM(total_piasters), 0) FROM sales"
        " WHERE customer_id = ? AND sale_id NOT IN (SELECT sale_id FROM sale_voids)"));
    totals.addBindValue(customerId);
    if (totals.exec() && totals.next()) {
        customer.insert(QStringLiteral("sale_count"), totals.value(0).toInt());
        customer.insert(QStringLiteral("purchased_piasters"), totals.value(1).toInt());
    }
    // What is on the account, and the entries that make it: a balance with no
    // history is a number the shop cannot argue with or explain.
    customer.insert(QStringLiteral("owed_piasters"), customerBalance(db, customerId));
    customer.insert(QStringLiteral("ledger"), customerLedgerEntries(db, customerId, 50));
    return customer;
}

// Saving a customer creates one or updates one. The phone is what identifies a
// person here, so a second record for a phone that is already taken is refused
// and the refusal names the record it would have duplicated: the cashier can
// then open that one instead of making the duplicate.
QJsonObject saveCustomer(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString customerId = in.value(QStringLiteral("customer_id")).toString();
    // A field the cashier left empty is an empty string, not a missing value:
    // these columns are NOT NULL, and a null QString binds as SQL NULL.
    auto text = [&in](const char *key) {
        const QString value = in.value(QLatin1String(key)).toString().trimmed();
        return value.isNull() ? QString(QLatin1String("")) : value;
    };
    const QString name = text("name");
    const QString phone = text("phone");
    const QString address = text("address");
    const QString note = text("note");
    if (name.isEmpty()) {
        *error = QStringLiteral("customer-name-required");
        return {};
    }
    if (name.size() > 120 || phone.size() > 40 || address.size() > 400 || note.size() > 400) {
        *error = QStringLiteral("customer-field-too-long");
        return {};
    }
    if (!phone.isEmpty()) {
        QSqlQuery clash(db);
        clash.prepare(QStringLiteral("SELECT customer_id, name FROM customers"
                                     " WHERE phone = ? AND customer_id <> ?"));
        clash.addBindValue(phone);
        // A null QString binds as SQL NULL, and "customer_id <> NULL" is never
        // true, so an empty id has to be bound as the empty string.
        clash.addBindValue(customerId.isNull() ? QString(QLatin1String("")) : customerId);
        if (clash.exec() && clash.next()) {
            *error = QStringLiteral("phone-in-use:%1:%2")
                         .arg(clash.value(0).toString(), clash.value(1).toString());
            return {};
        }
    }
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QString savedId = customerId;
    if (customerId.isEmpty()) {
        savedId = QStringLiteral("cust-%1")
                      .arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO customers (customer_id, name, phone, address,"
                                      " note, created_at, updated_at) VALUES (?,?,?,?,?,?,?)"));
        insert.addBindValue(savedId);
        insert.addBindValue(name);
        insert.addBindValue(phone);
        insert.addBindValue(address);
        insert.addBindValue(note);
        insert.addBindValue(now);
        insert.addBindValue(now);
        if (!insert.exec()) {
            *error = QStringLiteral("insert-customer:%1").arg(insert.lastError().text());
            return {};
        }
    } else {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE customers SET name = ?, phone = ?, address = ?,"
                                      " note = ?, updated_at = ? WHERE customer_id = ?"));
        update.addBindValue(name);
        update.addBindValue(phone);
        update.addBindValue(address);
        update.addBindValue(note);
        update.addBindValue(now);
        update.addBindValue(savedId);
        if (!update.exec()) {
            *error = QStringLiteral("update-customer:%1").arg(update.lastError().text());
            return {};
        }
        if (update.numRowsAffected() == 0) {
            *error = QStringLiteral("unknown-customer:%1").arg(savedId);
            return {};
        }
    }
    return customerDocument(db, savedId);
}

// --- purchase orders ------------------------------------------------------
//
// A purchase order is a plan until it is received, and receiving it is the only
// way stock enters the program and the only way a cost enters it. That is why
// the two are separate commands: a draft can be edited or thrown away and
// changes nothing; receiving writes a batch for every line, at the price on the
// line, and from that moment the supplier is owed for it and a sale can know
// what its goods cost.

QJsonObject purchaseDocument(QSqlDatabase &db, const QString &purchaseId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT p.purchase_id, p.supplier_id, p.status, p.created_at, p.received_at,"
        " p.total_piasters, p.note, s.name, p.paid_piasters"
        " FROM purchase_orders p LEFT JOIN suppliers s ON s.supplier_id = p.supplier_id"
        " WHERE p.purchase_id = ?"));
    query.addBindValue(purchaseId);
    if (!query.exec() || !query.next())
        return {};
    QJsonObject purchase;
    purchase.insert(QStringLiteral("purchase_id"), query.value(0).toString());
    purchase.insert(QStringLiteral("supplier_id"), query.value(1).toString());
    purchase.insert(QStringLiteral("status"), query.value(2).toString());
    purchase.insert(QStringLiteral("created_at"), query.value(3).toString());
    purchase.insert(QStringLiteral("received_at"), query.value(4).toString());
    purchase.insert(QStringLiteral("total_piasters"), query.value(5).toInt());
    purchase.insert(QStringLiteral("note"), query.value(6).toString());
    purchase.insert(QStringLiteral("supplier_name"), query.value(7).toString());
    purchase.insert(QStringLiteral("paid_piasters"), query.value(8).toInt());
    purchase.insert(QStringLiteral("paid_now"), query.value(5).toInt() > 0
                                                    && query.value(8).toInt()
                                                           >= query.value(5).toInt());
    // The day the boxes were in the shop. A batch whose expiry had already gone
    // by on that day arrived dead: it is on the shelf, it cannot be sold, and
    // the order has to say so rather than looking like stock.
    const QString arrivedDay = query.value(4).toString().isEmpty()
                                   ? QDate::currentDate().toString(Qt::ISODate)
                                   : query.value(4).toString().left(10);
    QSqlQuery lines(db);
    lines.prepare(QStringLiteral(
        "SELECT l.line_no, l.medicine_id, l.quantity, l.unit_cost_piasters, l.batch, l.expiry,"
        " m.name_ar, m.name_en"
        " FROM purchase_lines l LEFT JOIN medicines m ON m.catalogue_id = l.medicine_id"
        " WHERE l.purchase_id = ? ORDER BY l.line_no"));
    lines.addBindValue(purchaseId);
    QJsonArray lineArray;
    int units = 0;
    int expiredLines = 0;
    if (lines.exec()) {
        while (lines.next()) {
            QJsonObject line;
            line.insert(QStringLiteral("line_no"), lines.value(0).toInt());
            line.insert(QStringLiteral("medicine_id"), lines.value(1).toString());
            line.insert(QStringLiteral("quantity"), lines.value(2).toInt());
            // No price on the line is a fact, not a zero: the column is
            // nullable and a null comes back as a null, so the page can say
            // "cost not recorded" instead of claiming the supplier gave it away.
            line.insert(QStringLiteral("unit_cost_piasters"),
                        lines.isNull(3) ? QJsonValue() : QJsonValue(lines.value(3).toInt()));
            line.insert(QStringLiteral("line_total_piasters"),
                        lines.value(2).toInt() * lines.value(3).toInt());
            line.insert(QStringLiteral("batch"), lines.value(4).toString());
            const QString expiry = lines.value(5).toString();
            line.insert(QStringLiteral("expiry"), expiry);
            const bool expiredOnArrival = !expiry.isEmpty() && expiry < arrivedDay;
            line.insert(QStringLiteral("expired_on_arrival"), expiredOnArrival);
            if (expiredOnArrival)
                ++expiredLines;
            line.insert(QStringLiteral("name_ar"), lines.value(6).toString());
            line.insert(QStringLiteral("name_en"), lines.value(7).toString());
            units += lines.value(2).toInt();
            lineArray.append(line);
        }
    }
    purchase.insert(QStringLiteral("lines"), lineArray);
    purchase.insert(QStringLiteral("line_count"), lineArray.size());
    purchase.insert(QStringLiteral("unit_count"), units);
    purchase.insert(QStringLiteral("expired_lines"), expiredLines);
    return purchase;
}

// The lines as they come off the wire, checked once, so the save and the
// receive cannot disagree about what a valid line is.
bool readPurchaseLines(QSqlDatabase &db, const QJsonArray &in, QJsonArray *out, int *total,
                       QString *error)
{
    if (in.isEmpty()) {
        *error = QStringLiteral("purchase-no-lines");
        return false;
    }
    if (in.size() > 200) {
        *error = QStringLiteral("purchase-too-many-lines:%1").arg(in.size());
        return false;
    }
    int sum = 0;
    QJsonArray lines;
    int position = 0;
    for (const QJsonValue &value : in) {
        const QJsonObject line = value.toObject();
        const QString medicineId = line.value(QStringLiteral("medicine_id")).toString().trimmed();
        const int quantity = line.value(QStringLiteral("quantity")).toInt();
        // A line may arrive with no price at all. That is not a price of zero:
        // the batch will carry no cost and the reports will say so.
        const bool hasCost = line.contains(QStringLiteral("unit_cost_piasters"))
                             && !line.value(QStringLiteral("unit_cost_piasters")).isNull();
        const int cost = line.value(QStringLiteral("unit_cost_piasters")).toInt();
        const QString batch = line.value(QStringLiteral("batch")).toString().trimmed();
        QString expiry = line.value(QStringLiteral("expiry")).toString().trimmed();
        if (medicineId.isEmpty()) {
            *error = QStringLiteral("purchase-line-unknown-medicine:%1").arg(position + 1);
            return false;
        }
        QSqlQuery medicine(db);
        medicine.prepare(QStringLiteral("SELECT name_ar FROM medicines WHERE catalogue_id = ?"
                                        " AND is_active = 1"));
        medicine.addBindValue(medicineId);
        if (!medicine.exec() || !medicine.next()) {
            *error = QStringLiteral("purchase-line-unknown-medicine:%1").arg(medicineId);
            return false;
        }
        if (quantity < 1 || quantity > 100000) {
            *error = QStringLiteral("purchase-line-bad-quantity:%1:%2")
                         .arg(position + 1)
                         .arg(quantity);
            return false;
        }
        if (hasCost && (cost < 0 || cost > 100000000)) {
            *error = QStringLiteral("purchase-line-bad-cost:%1:%2").arg(position + 1).arg(cost);
            return false;
        }
        if (!expiry.isEmpty()) {
            const QDate date = QDate::fromString(expiry, Qt::ISODate);
            if (!date.isValid()) {
                *error = QStringLiteral("purchase-line-bad-expiry:%1:%2").arg(position + 1).arg(expiry);
                return false;
            }
            expiry = date.toString(Qt::ISODate);
        }
        if (batch.size() > 60) {
            *error = QStringLiteral("purchase-line-batch-too-long:%1").arg(position + 1);
            return false;
        }
        QJsonObject stored;
        stored.insert(QStringLiteral("line_no"), ++position);
        stored.insert(QStringLiteral("medicine_id"), medicineId);
        stored.insert(QStringLiteral("quantity"), quantity);
        stored.insert(QStringLiteral("unit_cost_piasters"),
                      hasCost ? QJsonValue(cost) : QJsonValue());
        stored.insert(QStringLiteral("batch"), batch);
        stored.insert(QStringLiteral("expiry"), expiry);
        lines.append(stored);
        sum += quantity * cost;
    }
    *out = lines;
    *total = sum;
    return true;
}

QJsonObject savePurchase(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString purchaseId = in.value(QStringLiteral("purchase_id")).toString();
    const QString supplierId = in.value(QStringLiteral("supplier_id")).toString().trimmed();
    if (supplierId.isEmpty()) {
        *error = QStringLiteral("purchase-supplier-required");
        return {};
    }
    QSqlQuery supplier(db);
    supplier.prepare(QStringLiteral("SELECT name FROM suppliers WHERE supplier_id = ?"));
    supplier.addBindValue(supplierId);
    if (!supplier.exec() || !supplier.next()) {
        *error = QStringLiteral("purchase-unknown-supplier:%1").arg(supplierId);
        return {};
    }
    QJsonArray lines;
    int total = 0;
    if (!readPurchaseLines(db, in.value(QStringLiteral("lines")).toArray(), &lines, &total, error))
        return {};
    // An order with nothing written on it still has a note column that refuses
    // a null: an empty note is the note, and a null is what a QString() binds.
    QString note = in.value(QStringLiteral("note")).toString().trimmed();
    if (note.isNull())
        note = QStringLiteral("");
    if (note.size() > 400) {
        *error = QStringLiteral("purchase-note-too-long");
        return {};
    }
    // Whether the money left the till when the order was written. Paid now is
    // the whole total paid at the counter; on account is nothing paid and the
    // supplier owed it.
    // A line with no price makes the order's total not a total: it is the sum
    // of the lines somebody has priced. The order is still worth saving - a
    // delivery note arrives before the invoice, and the boxes are on the shelf
    // either way - but nobody can pay a figure that leaves a line out, so it
    // cannot be paid at the counter until every line has a price. The stock
    // side carries it meanwhile; the debt side names it apart.
    bool anyUnpriced = false;
    for (const QJsonValue &value : lines) {
        if (value.toObject().value(QStringLiteral("unit_cost_piasters")).isNull()) {
            anyUnpriced = true;
            break;
        }
    }
    const bool paidNow = in.value(QStringLiteral("paid_now")).toBool();
    if (paidNow && anyUnpriced) {
        *error = QStringLiteral("purchase-price-unknown");
        return {};
    }
    const int paid = paidNow ? total : 0;
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QString savedId = purchaseId;
    // A transaction that did not start is a write that is not atomic, and the
    // result of starting it was thrown away here: the order was saved in pieces
    // and a failure halfway left half of it behind.
    if (!db.transaction()) {
        *error = QStringLiteral("transaction-failed:%1").arg(db.lastError().text());
        return {};
    }
    if (purchaseId.isEmpty()) {
        savedId = QStringLiteral("po-%1")
                      .arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO purchase_orders (purchase_id, supplier_id,"
                                      " status, created_at, received_at, total_piasters, note,"
                                      " paid_piasters, paid_at)"
                                      " VALUES (?,?,'draft',?,'',?,?,?,?)"));
        insert.addBindValue(savedId);
        insert.addBindValue(supplierId);
        insert.addBindValue(now);
        insert.addBindValue(total);
        insert.addBindValue(note);
        insert.addBindValue(paid);
        insert.addBindValue(paid > 0 ? now : QStringLiteral(""));
        if (!insert.exec()) {
            *error = QStringLiteral("insert-purchase:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
    } else {
        QSqlQuery status(db);
        status.prepare(QStringLiteral("SELECT status FROM purchase_orders WHERE purchase_id = ?"));
        status.addBindValue(purchaseId);
        if (!status.exec() || !status.next()) {
            *error = QStringLiteral("unknown-purchase:%1").arg(purchaseId);
            db.rollback();
            return {};
        }
        // A received order is a document: its lines are what was received and
        // what the supplier is owed. Editing it after that would change a debt
        // that has already been booked.
        if (status.value(0).toString() != QLatin1String("draft")) {
            *error = QStringLiteral("purchase-already-received:%1").arg(purchaseId);
            db.rollback();
            return {};
        }
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE purchase_orders SET supplier_id = ?,"
                                      " total_piasters = ?, paid_piasters = ?, note = ?,"
                                      " paid_at = ?"
                                      " WHERE purchase_id = ?"));
        update.addBindValue(supplierId);
        update.addBindValue(total);
        update.addBindValue(paid);
        update.addBindValue(note);
        update.addBindValue(paid > 0 ? now : QStringLiteral(""));
        update.addBindValue(purchaseId);
        if (!update.exec()) {
            *error = QStringLiteral("update-purchase:%1").arg(update.lastError().text());
            db.rollback();
            return {};
        }
        QSqlQuery clear(db);
        clear.prepare(QStringLiteral("DELETE FROM purchase_lines WHERE purchase_id = ?"));
        clear.addBindValue(purchaseId);
        if (!clear.exec()) {
            *error = QStringLiteral("clear-purchase-lines:%1").arg(clear.lastError().text());
            db.rollback();
            return {};
        }
    }
    for (const QJsonValue &value : lines) {
        const QJsonObject line = value.toObject();
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO purchase_lines (purchase_id, line_no,"
                                      " medicine_id, quantity, unit_cost_piasters, batch, expiry)"
                                      " VALUES (?,?,?,?,?,?,?)"));
        insert.addBindValue(savedId);
        insert.addBindValue(line.value(QStringLiteral("line_no")).toInt());
        insert.addBindValue(line.value(QStringLiteral("medicine_id")).toString());
        insert.addBindValue(line.value(QStringLiteral("quantity")).toInt());
        insert.addBindValue(line.value(QStringLiteral("unit_cost_piasters")).isNull()
                                ? QVariant(QVariant::Int)
                                : QVariant(line.value(QStringLiteral("unit_cost_piasters")).toInt()));
        insert.addBindValue(line.value(QStringLiteral("batch")).toString());
        insert.addBindValue(line.value(QStringLiteral("expiry")).toString());
        if (!insert.exec()) {
            *error = QStringLiteral("insert-purchase-line:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("commit-purchase:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }
    return purchaseDocument(db, savedId);
}

// Receiving: the moment a plan becomes stock and a debt. Every line writes one
// batch at the line's price, and one movement that says the shelf went up by
// that many because of this purchase.
QJsonObject receivePurchase(QSqlDatabase &db, const QString &purchaseId, QString *error)
{
    QSqlQuery header(db);
    header.prepare(QStringLiteral("SELECT status FROM purchase_orders WHERE purchase_id = ?"));
    header.addBindValue(purchaseId);
    if (!header.exec() || !header.next()) {
        *error = QStringLiteral("unknown-purchase:%1").arg(purchaseId);
        return {};
    }
    if (header.value(0).toString() != QLatin1String("draft")) {
        *error = QStringLiteral("purchase-already-received:%1").arg(purchaseId);
        return {};
    }
    QSqlQuery lines(db);
    lines.prepare(QStringLiteral("SELECT line_no, medicine_id, quantity, unit_cost_piasters,"
                                 " batch, expiry FROM purchase_lines WHERE purchase_id = ?"
                                 " ORDER BY line_no"));
    lines.addBindValue(purchaseId);
    if (!lines.exec()) {
        *error = QStringLiteral("read-purchase-lines:%1").arg(lines.lastError().text());
        return {};
    }
    struct Line
    {
        int lineNo = 0;
        QString medicineId;
        int quantity = 0;
        int cost = 0;
        bool hasCost = false;
        QString batch;
        QString expiry;
    };
    QVector<Line> read;
    while (lines.next()) {
        Line line;
        line.lineNo = lines.value(0).toInt();
        line.medicineId = lines.value(1).toString();
        line.quantity = lines.value(2).toInt();
        line.hasCost = !lines.isNull(3);
        line.cost = lines.value(3).toInt();
        line.batch = lines.value(4).toString();
        line.expiry = lines.value(5).toString();
        read.append(line);
    }
    if (read.isEmpty()) {
        *error = QStringLiteral("purchase-no-lines");
        return {};
    }
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (!db.transaction()) {
        *error = QStringLiteral("transaction-failed:%1").arg(db.lastError().text());
        return {};
    }
    for (const Line &line : read) {
        QSqlQuery medicine(db);
        medicine.prepare(QStringLiteral("SELECT name_ar FROM medicines WHERE catalogue_id = ?"
                                        " AND is_active = 1"));
        medicine.addBindValue(line.medicineId);
        if (!medicine.exec() || !medicine.next()) {
            *error = QStringLiteral("purchase-line-unknown-medicine:%1").arg(line.medicineId);
            db.rollback();
            return {};
        }
        const QString lotId = QStringLiteral("lot-%1-%2")
                                  .arg(line.medicineId,
                                       QUuid::createUuid().toString(QUuid::Id128).left(12));
        QSqlQuery lot(db);
        lot.prepare(QStringLiteral("INSERT INTO stock_lots (lot_id, medicine_id, batch, quantity,"
                                   " expiry_date, received_at, note, unit_cost_piasters,"
                                   " purchase_id) VALUES (?,?,?,?,?,?,?,?,?)"));
        lot.addBindValue(lotId);
        lot.addBindValue(line.medicineId);
        lot.addBindValue(line.batch);
        lot.addBindValue(line.quantity);
        // No date is no date. An empty string is not NULL, and every reader in
        // the program asks "is there a date and is it past" - an empty string
        // passed "there is a date" and failed "it is in the future", so a batch
        // with no expiry was counted as expired and dropped out of what is on
        // hand at the same time.
        lot.addBindValue(line.expiry.isEmpty() ? QVariant(QVariant::String)
                                               : QVariant(line.expiry));
        lot.addBindValue(now);
        lot.addBindValue(QString());
        // The batch keeps the price the order paid for it, and keeps nothing
        // when the order carried no price.
        lot.addBindValue(line.hasCost ? QVariant(line.cost) : QVariant(QVariant::Int));
        lot.addBindValue(purchaseId);
        if (!lot.exec()) {
            *error = QStringLiteral("insert-purchase-lot:%1").arg(lot.lastError().text());
            db.rollback();
            return {};
        }
        QSqlQuery movement(db);
        movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id, medicine_id,"
                                        " sale_id, quantity_delta, reason, posted_at, lot_id)"
                                        " VALUES (?,?,?,?,?,?,?)"));
        movement.addBindValue(purchaseId + QStringLiteral("-") + QString::number(line.lineNo));
        movement.addBindValue(line.medicineId);
        movement.addBindValue(QString());
        movement.addBindValue(line.quantity);
        movement.addBindValue(QStringLiteral("purchase"));
        movement.addBindValue(now);
        movement.addBindValue(lotId);
        if (!movement.exec()) {
            *error = QStringLiteral("insert-purchase-movement:%1")
                         .arg(movement.lastError().text());
            db.rollback();
            return {};
        }
    }
    QSqlQuery mark(db);
    mark.prepare(QStringLiteral("UPDATE purchase_orders SET status = 'received', received_at = ?"
                                " WHERE purchase_id = ?"));
    mark.addBindValue(now);
    mark.addBindValue(purchaseId);
    if (!mark.exec()) {
        *error = QStringLiteral("mark-purchase-received:%1").arg(mark.lastError().text());
        db.rollback();
        return {};
    }
    if (!db.commit()) {
        *error = QStringLiteral("commit-receive:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }
    return purchaseDocument(db, purchaseId);
}

QJsonArray findPurchases(QSqlDatabase &db, const QString &query, const QString &status, int limit,
                         QString *error)
{
    QJsonArray out;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT p.purchase_id, p.supplier_id, s.name, p.status, p.created_at, p.received_at,"
        " p.total_piasters, p.paid_piasters,"
        " (SELECT COUNT(*) FROM purchase_lines l WHERE l.purchase_id = p.purchase_id),"
        " (SELECT COALESCE(SUM(l.quantity), 0) FROM purchase_lines l"
        "  WHERE l.purchase_id = p.purchase_id),"
        // A line nobody has priced makes the order's total not a total. The
        // list has to say so rather than print a zero that reads as free goods.
        " (SELECT COUNT(*) FROM purchase_lines l WHERE l.purchase_id = p.purchase_id"
        "  AND l.unit_cost_piasters IS NULL)"
        " FROM purchase_orders p LEFT JOIN suppliers s ON s.supplier_id = p.supplier_id"
        " WHERE (? = '' OR s.name LIKE ? OR p.purchase_id LIKE ?)"
        "   AND (? = '' OR p.status = ?)"
        " ORDER BY p.created_at DESC, p.purchase_id DESC"
        " LIMIT ?"));
    // An empty filter has to be an empty string, not a null one: a null binds
    // as SQL NULL, and "NULL = ''" is not true, so every row fell out of a list
    // that had no filter on it at all.
    const QString empty = QString::fromLatin1("");
    const QString trimmed = query.trimmed();
    const QString search = trimmed.isEmpty() ? empty : trimmed;
    const QString statusFilter = status.trimmed().isEmpty() ? empty : status.trimmed();
    rows.addBindValue(search);
    rows.addBindValue(QStringLiteral("%%%1%%").arg(search));
    rows.addBindValue(QStringLiteral("%%%1%%").arg(search));
    rows.addBindValue(statusFilter);
    rows.addBindValue(statusFilter);
    rows.addBindValue(limit);
    if (!rows.exec()) {
        *error = QStringLiteral("purchase-list:%1").arg(rows.lastError().text());
        return out;
    }
    while (rows.next()) {
        QJsonObject purchase;
        purchase.insert(QStringLiteral("purchase_id"), rows.value(0).toString());
        purchase.insert(QStringLiteral("supplier_id"), rows.value(1).toString());
        purchase.insert(QStringLiteral("supplier_name"), rows.value(2).toString());
        purchase.insert(QStringLiteral("status"), rows.value(3).toString());
        purchase.insert(QStringLiteral("created_at"), rows.value(4).toString());
        purchase.insert(QStringLiteral("received_at"), rows.value(5).toString());
        purchase.insert(QStringLiteral("total_piasters"), rows.value(6).toInt());
        purchase.insert(QStringLiteral("paid_piasters"), rows.value(7).toInt());
        purchase.insert(QStringLiteral("paid_now"), rows.value(6).toInt() > 0
                                                        && rows.value(7).toInt()
                                                               >= rows.value(6).toInt());
        purchase.insert(QStringLiteral("line_count"), rows.value(8).toInt());
        purchase.insert(QStringLiteral("unit_count"), rows.value(9).toInt());
        purchase.insert(QStringLiteral("unpriced_lines"), rows.value(10).toInt());
        out.append(purchase);
    }
    return out;
}

// ---- Finance --------------------------------------------------------------
//
// Money in is what was posted at the till: the day's sales, less the sales that
// were voided and the units that were returned, because a void or a return
// hands money back and the till's own record says so. Money out is what the
// shop paid: the purchase orders that were received (the price on each line,
// which is also the price on the batches they brought in) and the expenses the
// pharmacist enters - rent, wages, electricity, anything else.
//
// Nothing here is a stored running balance. Every figure is read from the
// documents that make it up, each time it is asked for, so the cash box and the
// papers behind it cannot drift apart.

QString expenseCategory(const QString &raw)
{
    const QString category = raw.trimmed().toLower();
    if (category == QLatin1String("rent") || category == QLatin1String("wages")
        || category == QLatin1String("electricity") || category == QLatin1String("other"))
        return category;
    return QString();
}

QJsonObject financeSummary(QSqlDatabase &db, const QString &day, QString *error);

// One field of a spreadsheet cell. Everything is quoted, and a quote inside is
// doubled, so a note that happens to hold a comma or a quote cannot move the
// columns of the file the accountant opens.
QString csvField(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

// Money for a spreadsheet: pounds and piasters, never grouped. moneyText groups
// its thousands for the eye, and a grouped figure in a CSV is text to Excel and
// cannot be added up.
QString csvMoney(int piasters)
{
    return QString::number(piasters / 100.0, 'f', 2);
}

// --- Stock take -----------------------------------------------------------
//
// The shelf is the lots, and a count is the only way to find out whether the
// lots match the shelf. A take stores, for each medicine counted, what the
// program had at that moment and what the shop counted, and it applies the
// difference to the lots in the same breath: a shortage comes off the
// nearest-expiry boxes first, the same order the till sells in, and a surplus
// goes on as a lot with no date. A box nobody has seen gets no invented expiry
// date; the take's own note says where the units came from.

const char *const kTakeColumns = " take_id, taken_at, note, staff_name, line_count, difference_units";

QJsonObject takeRow(const QSqlQuery &row)
{
    QJsonObject take;
    take.insert(QStringLiteral("take_id"), row.value(0).toString());
    take.insert(QStringLiteral("taken_at"), row.value(1).toString());
    take.insert(QStringLiteral("note"), row.value(2).toString());
    take.insert(QStringLiteral("staff_name"), row.value(3).toString());
    take.insert(QStringLiteral("line_count"), row.value(4).toInt());
    take.insert(QStringLiteral("difference_units"), row.value(5).toInt());
    return take;
}

int systemQuantity(QSqlDatabase &db, const QString &medicineId, QString *error)
{
    qint64 quantity = 0;
    // A shelf that could not be counted is not an empty shelf: a shortage of
    // "counted 0 against a system 0" would hide the whole stock of a medicine.
    if (!readAggregate(db,
                       QStringLiteral("SELECT COALESCE(SUM(quantity), 0) FROM stock_lots"
                                      " WHERE medicine_id = ?"),
                       {medicineId}, &quantity, error, "stock-read-failed"))
        return 0;
    return int(quantity);
}

QString takeLineName(QSqlDatabase &db, const QString &medicineId)
{
    QSqlQuery medicine(db);
    medicine.prepare(QStringLiteral("SELECT name_ar FROM medicines WHERE catalogue_id = ?"));
    medicine.addBindValue(medicineId);
    if (medicine.exec() && medicine.next())
        return medicine.value(0).toString();
    return QString();
}

QJsonArray takeLines(QSqlDatabase &db, const QString &takeId, int limit, bool *truncated)
{
    QJsonArray lines;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT l.medicine_id, l.system_quantity, l.counted_quantity, l.difference_units,"
        " l.note, m.name_ar FROM stock_take_lines l"
        " LEFT JOIN medicines m ON m.catalogue_id = l.medicine_id"
        " WHERE l.take_id = ? ORDER BY m.name_ar LIMIT ?"));
    rows.addBindValue(takeId);
    rows.addBindValue(limit + 1);
    if (rows.exec()) {
        while (rows.next()) {
            if (lines.size() >= limit) {
                if (truncated)
                    *truncated = true;
                break;
            }
            QJsonObject line;
            line.insert(QStringLiteral("medicine_id"), rows.value(0).toString());
            line.insert(QStringLiteral("system_quantity"), rows.value(1).toInt());
            line.insert(QStringLiteral("counted_quantity"), rows.value(2).toInt());
            line.insert(QStringLiteral("difference_units"), rows.value(3).toInt());
            line.insert(QStringLiteral("note"), rows.value(4).toString());
            line.insert(QStringLiteral("name"), rows.value(5).toString());
            lines.append(line);
        }
    }
    return lines;
}

QJsonObject takeWithLines(QSqlDatabase &db, const QString &takeId, int limit)
{
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT%1 FROM stock_takes WHERE take_id = ?")
                    .arg(QLatin1String(kTakeColumns)));
    row.addBindValue(takeId);
    if (!row.exec() || !row.next())
        return QJsonObject();
    QJsonObject take = takeRow(row);
    bool truncated = false;
    take.insert(QStringLiteral("lines"), takeLines(db, takeId, limit, &truncated));
    take.insert(QStringLiteral("lines_truncated"), truncated);
    return take;
}

bool postTakeMovement(QSqlDatabase &db, const QString &medicineId, const QString &lotId, int delta,
                      const QString &takeId, QString *error)
{
    QSqlQuery movement(db);
    movement.prepare(QStringLiteral(
        "INSERT INTO stock_movements (movement_id, medicine_id, lot_id, sale_id,"
        " quantity_delta, reason, posted_at) VALUES (?,?,?,?,?,?,?)"));
    movement.addBindValue(QStringLiteral("mov-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(16)));
    movement.addBindValue(medicineId);
    movement.addBindValue(lotId);
    movement.addBindValue(QString());
    movement.addBindValue(delta);
    movement.addBindValue(QStringLiteral("stock_take"));
    movement.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    if (!movement.exec()) {
        *error = QStringLiteral("movement-failed:%1:%2").arg(takeId, movement.lastError().text());
        return false;
    }
    return true;
}

// Puts the shelf where the count says it is. Returns false only when the lots
// cannot absorb the shortage, which means the shelf moved while the count was
// being typed.
bool applyCountToShelf(QSqlDatabase &db, const QString &medicineId, int difference,
                       const QString &takeId, QString *error)
{
    if (difference == 0)
        return true;
    if (difference > 0) {
        const QString lotId = QStringLiteral("lot-%1-%2")
                                  .arg(medicineId,
                                       QUuid::createUuid().toString(QUuid::Id128).left(12));
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral(
            "INSERT INTO stock_lots (lot_id, medicine_id, batch, quantity, expiry_date,"
            " received_at, note) VALUES (?,?,'',?,NULL,?,?)"));
        insert.addBindValue(lotId);
        insert.addBindValue(medicineId);
        insert.addBindValue(difference);
        insert.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
        insert.addBindValue(QStringLiteral("stock take %1").arg(takeId));
        if (!insert.exec()) {
            *error = QStringLiteral("surplus-lot-failed:%1").arg(insert.lastError().text());
            return false;
        }
        return postTakeMovement(db, medicineId, lotId, difference, takeId, error);
    }
    int remaining = -difference;
    QSqlQuery lots(db);
    lots.prepare(QStringLiteral("SELECT lot_id, quantity FROM stock_lots"
                                " WHERE medicine_id = ? AND quantity > 0"
                                " ORDER BY (expiry_date IS NULL), expiry_date ASC, received_at ASC"));
    lots.addBindValue(medicineId);
    QVector<QPair<QString, int>> shelf;
    if (lots.exec()) {
        while (lots.next())
            shelf.append(qMakePair(lots.value(0).toString(), lots.value(1).toInt()));
    }
    for (const QPair<QString, int> &lot : shelf) {
        if (remaining <= 0)
            break;
        const int taken = qMin(remaining, lot.second);
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE stock_lots SET quantity = quantity - ?"
                                      " WHERE lot_id = ?"));
        update.addBindValue(taken);
        update.addBindValue(lot.first);
        if (!update.exec()) {
            *error = QStringLiteral("shortage-failed:%1").arg(update.lastError().text());
            return false;
        }
        if (!postTakeMovement(db, medicineId, lot.first, -taken, takeId, error))
            return false;
        remaining -= taken;
    }
    if (remaining > 0) {
        *error = QStringLiteral("shelf-short:%1").arg(medicineId);
        return false;
    }
    return true;
}

// --- Returning goods to a supplier ---------------------------------------
//
// Stock leaves the shop two ways: sold, or sent back. A return is written
// against the purchase the goods came in on, so the boxes it takes from and the
// cost it is worth are both facts rather than guesses. What can still be
// returned is the purchase's own quantity less whatever was already returned
// against it: a shop cannot send back more than it received, however many times
// it presses the button.

const char *const kReturnColumns =
    " return_id, purchase_id, supplier_id, created_at, total_piasters, note, staff_name";

QJsonObject purchaseReturnDocument(QSqlDatabase &db, const QString &returnId)
{
    QSqlQuery header(db);
    header.prepare(QStringLiteral(
        "SELECT r.return_id, r.purchase_id, r.supplier_id, r.created_at, r.total_piasters,"
        " r.note, r.staff_name, s.name, p.received_at FROM purchase_returns r"
        " LEFT JOIN suppliers s ON s.supplier_id = r.supplier_id"
        " LEFT JOIN purchase_orders p ON p.purchase_id = r.purchase_id"
        " WHERE r.return_id = ?"));
    header.addBindValue(returnId);
    if (!header.exec() || !header.next())
        return {};
    QJsonObject doc;
    doc.insert(QStringLiteral("return_id"), header.value(0).toString());
    doc.insert(QStringLiteral("purchase_id"), header.value(1).toString());
    doc.insert(QStringLiteral("supplier_id"), header.value(2).toString());
    doc.insert(QStringLiteral("created_at"), header.value(3).toString());
    doc.insert(QStringLiteral("total_piasters"),
               header.isNull(4) ? QJsonValue() : QJsonValue(header.value(4).toInt()));
    doc.insert(QStringLiteral("cost_recorded"), !header.isNull(4));
    doc.insert(QStringLiteral("note"), header.value(5).toString());
    doc.insert(QStringLiteral("staff_name"), header.value(6).toString());
    doc.insert(QStringLiteral("supplier_name"), header.value(7).toString());
    doc.insert(QStringLiteral("received_at"), header.value(8).toString());
    QJsonArray lines;
    int units = 0;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT l.medicine_id, l.lot_id, l.quantity, l.unit_cost_piasters, m.name_ar, m.name_en"
        " FROM purchase_return_lines l LEFT JOIN medicines m ON m.catalogue_id = l.medicine_id"
        " WHERE l.return_id = ? ORDER BY l.line_no"));
    rows.addBindValue(returnId);
    if (rows.exec()) {
        while (rows.next()) {
            QJsonObject line;
            line.insert(QStringLiteral("medicine_id"), rows.value(0).toString());
            line.insert(QStringLiteral("lot_id"), rows.value(1).toString());
            line.insert(QStringLiteral("quantity"), rows.value(2).toInt());
            line.insert(QStringLiteral("unit_cost_piasters"),
                        rows.isNull(3) ? QJsonValue() : QJsonValue(rows.value(3).toInt()));
            line.insert(QStringLiteral("name_ar"), rows.value(4).toString());
            line.insert(QStringLiteral("name_en"), rows.value(5).toString());
            lines.append(line);
            units += rows.value(2).toInt();
        }
    }
    doc.insert(QStringLiteral("lines"), lines);
    doc.insert(QStringLiteral("unit_count"), units);
    return doc;
}

// How many of a medicine can still go back on this purchase.
int returnableQuantity(QSqlDatabase &db, const QString &purchaseId, const QString &medicineId)
{
    auto scalar = [&db](const QString &sql, const QString &purchase, const QString &medicine) {
        QSqlQuery query(db);
        query.prepare(sql);
        query.addBindValue(purchase);
        query.addBindValue(medicine);
        if (query.exec() && query.next())
            return query.value(0).toInt();
        return 0;
    };
    const int bought = scalar(QStringLiteral("SELECT COALESCE(SUM(quantity), 0) FROM purchase_lines"
                                             " WHERE purchase_id = ? AND medicine_id = ?"),
                              purchaseId, medicineId);
    const int returned = scalar(QStringLiteral(
                                    "SELECT COALESCE(SUM(l.quantity), 0) FROM purchase_return_lines l"
                                    " JOIN purchase_returns r ON r.return_id = l.return_id"
                                    " WHERE r.purchase_id = ? AND l.medicine_id = ?"),
                                purchaseId, medicineId);
    return bought - returned;
}

QJsonObject savePurchaseReturn(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString purchaseId = in.value(QStringLiteral("purchase_id")).toString().trimmed();
    if (purchaseId.isEmpty()) {
        *error = QStringLiteral("unknown-purchase:%1").arg(purchaseId);
        return {};
    }
    QSqlQuery purchase(db);
    purchase.prepare(QStringLiteral("SELECT supplier_id, status FROM purchase_orders"
                                    " WHERE purchase_id = ?"));
    purchase.addBindValue(purchaseId);
    if (!purchase.exec() || !purchase.next()) {
        *error = QStringLiteral("unknown-purchase:%1").arg(purchaseId);
        return {};
    }
    const QString supplierId = purchase.value(0).toString();
    if (purchase.value(1).toString() != QLatin1String("received")) {
        // Nothing came in on a draft, so nothing can go back on it.
        *error = QStringLiteral("purchase-not-received:%1").arg(purchaseId);
        return {};
    }
    const QJsonArray linesIn = in.value(QStringLiteral("lines")).toArray();
    if (linesIn.isEmpty()) {
        *error = QStringLiteral("no-lines");
        return {};
    }
    struct ReturnLine
    {
        QString medicineId;
        QString lotId;
        int quantity = 0;
        QVariant unitCost;
    };
    QVector<ReturnLine> lines;
    QSet<QString> seen;
    for (const QJsonValue &value : linesIn) {
        const QJsonObject line = value.toObject();
        const QString medicineId = line.value(QStringLiteral("medicine_id")).toString().trimmed();
        if (medicineId.isEmpty()) {
            *error = QStringLiteral("return-medicine-unknown:");
            return {};
        }
        if (seen.contains(medicineId)) {
            *error = QStringLiteral("return-duplicate:%1").arg(medicineId);
            return {};
        }
        seen.insert(medicineId);
        const QJsonValue quantityValue = line.value(QStringLiteral("quantity"));
        bool quantityOk = false;
        const int quantity = quantityValue.isDouble()
                                 ? quantityValue.toInt()
                                 : quantityValue.toString().trimmed().toInt(&quantityOk);
        if (!quantityValue.isDouble() && !quantityOk) {
            *error = QStringLiteral("return-quantity-bad:%1").arg(medicineId);
            return {};
        }
        if (quantity < 1 || quantity > 100000) {
            *error = QStringLiteral("return-quantity-bad:%1").arg(medicineId);
            return {};
        }
        const int returnable = returnableQuantity(db, purchaseId, medicineId);
        if (returnable <= 0) {
            *error = QStringLiteral("return-not-on-purchase:%1").arg(medicineId);
            return {};
        }
        if (quantity > returnable) {
            *error = QStringLiteral("return-too-many:%1:%2").arg(medicineId).arg(returnable);
            return {};
        }
        // The boxes this purchase brought in, nearest expiry first: the same
        // order the till sells in, so a return does not take a fresh box and
        // leave the shop holding the one that goes off first.
        QSqlQuery lots(db);
        lots.prepare(QStringLiteral(
            "SELECT lot_id, quantity, unit_cost_piasters FROM stock_lots"
            " WHERE medicine_id = ? AND purchase_id = ? AND quantity > 0"
            " ORDER BY (expiry_date IS NULL), expiry_date ASC, received_at ASC"));
        lots.addBindValue(medicineId);
        lots.addBindValue(purchaseId);
        int remaining = quantity;
        if (lots.exec()) {
            while (lots.next() && remaining > 0) {
                ReturnLine taken;
                taken.medicineId = medicineId;
                taken.lotId = lots.value(0).toString();
                taken.quantity = qMin(remaining, lots.value(1).toInt());
                taken.unitCost = lots.isNull(2) ? QVariant() : QVariant(lots.value(2).toInt());
                remaining -= taken.quantity;
                lines.append(taken);
            }
        }
        if (remaining > 0) {
            // The shelf no longer holds what the order brought in: some of it
            // has been sold, and a return of units the shop does not have is a
            // figure in a book, not a box going back.
            *error = QStringLiteral("return-not-enough-stock:%1").arg(medicineId);
            return {};
        }
    }

    const QString returnId = QStringLiteral("ret-%1")
                                 .arg(QUuid::createUuid().toString(QUuid::Id128).left(16));
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QString note = in.value(QStringLiteral("note")).toString().trimmed();
    if (note.isNull())
        note = QStringLiteral("");
    // How the shop got its money back: on the account, or in its hand. Cash
    // back settles the credit the return just created and puts the notes in
    // the drawer, so it is recorded as money that came in.
    QString refundMethod = in.value(QStringLiteral("refund_method")).toString().trimmed();
    if (refundMethod.isEmpty())
        refundMethod = QStringLiteral("account");
    if (refundMethod != QLatin1String("account") && refundMethod != QLatin1String("cash")
        && refundMethod != QLatin1String("bank") && refundMethod != QLatin1String("wallet")) {
        *error = QStringLiteral("return-refund-method-unknown:%1").arg(refundMethod);
        return {};
    }
    QString staffId = in.value(QStringLiteral("staff_id")).toString();
    QString staffName = in.value(QStringLiteral("staff_name")).toString().trimmed();
    if (staffId.isNull())
        staffId = QStringLiteral("");
    if (staffName.isNull())
        staffName = QStringLiteral("");
    if (staffName.isEmpty() && !staffId.isEmpty()) {
        QSqlQuery person(db);
        person.prepare(QStringLiteral("SELECT name FROM staff WHERE staff_id = ?"));
        person.addBindValue(staffId);
        if (person.exec() && person.next())
            staffName = person.value(0).toString();
    }

    if (!db.transaction()) {
        *error = QStringLiteral("transaction-failed:%1").arg(db.lastError().text());
        return {};
    }
    int lineNo = 0;
    bool costRecorded = true;
    int total = 0;
    for (const ReturnLine &line : lines) {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE stock_lots SET quantity = quantity - ?"
                                      " WHERE lot_id = ?"));
        update.addBindValue(line.quantity);
        update.addBindValue(line.lotId);
        if (!update.exec()) {
            *error = QStringLiteral("return-stock-failed:%1").arg(update.lastError().text());
            db.rollback();
            return {};
        }
        QSqlQuery movement(db);
        movement.prepare(QStringLiteral(
            "INSERT INTO stock_movements (movement_id, medicine_id, lot_id, sale_id,"
            " quantity_delta, reason, posted_at) VALUES (?,?,?,?,?,?,?)"));
        movement.addBindValue(
            QStringLiteral("mov-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(16)));
        movement.addBindValue(line.medicineId);
        movement.addBindValue(line.lotId);
        movement.addBindValue(QString());
        movement.addBindValue(-line.quantity);
        movement.addBindValue(QStringLiteral("supplier_return"));
        movement.addBindValue(now);
        if (!movement.exec()) {
            *error = QStringLiteral("return-movement-failed:%1").arg(movement.lastError().text());
            db.rollback();
            return {};
        }
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral(
            "INSERT INTO purchase_return_lines (return_id, line_no, medicine_id, lot_id,"
            " quantity, unit_cost_piasters) VALUES (?,?,?,?,?,?)"));
        insert.addBindValue(returnId);
        insert.addBindValue(++lineNo);
        insert.addBindValue(line.medicineId);
        insert.addBindValue(line.lotId);
        insert.addBindValue(line.quantity);
        insert.addBindValue(line.unitCost.isNull() ? QVariant(QVariant::Int) : line.unitCost);
        if (!insert.exec()) {
            *error = QStringLiteral("return-line-failed:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
        if (line.unitCost.isNull()) {
            // One unpriced line is enough to make the return's value unknown.
            costRecorded = false;
        } else {
            total += line.quantity * line.unitCost.toInt();
        }
    }
    QSqlQuery header(db);
    header.prepare(QStringLiteral(
        "INSERT INTO purchase_returns (return_id, purchase_id, supplier_id, created_at,"
        " total_piasters, note, staff_id, staff_name) VALUES (?,?,?,?,?,?,?,?)"));
    header.addBindValue(returnId);
    header.addBindValue(purchaseId);
    header.addBindValue(supplierId);
    header.addBindValue(now);
    header.addBindValue(costRecorded ? QVariant(total) : QVariant(QVariant::Int));
    header.addBindValue(note);
    header.addBindValue(staffId);
    header.addBindValue(staffName);
    if (!header.exec()) {
        *error = QStringLiteral("return-failed:%1").arg(header.lastError().text());
        db.rollback();
        return {};
    }
    if (refundMethod != QLatin1String("account")) {
        // A refund of a value nobody knows cannot be paid: the shop would be
        // handing over a figure it made up.
        if (!costRecorded || total <= 0) {
            *error = QStringLiteral("return-refund-unknown-value:%1").arg(returnId);
            db.rollback();
            return {};
        }
        QSqlQuery refund(db);
        refund.prepare(QStringLiteral(
            "INSERT INTO supplier_refunds (refund_id, return_id, supplier_id,"
            " amount_piasters, method, refunded_day, created_at, staff_id, staff_name)"
            " VALUES (?,?,?,?,?,?,?,?,?)"));
        refund.addBindValue(QStringLiteral("ref-%1").arg(
            QUuid::createUuid().toString(QUuid::Id128).left(16)));
        refund.addBindValue(returnId);
        refund.addBindValue(supplierId);
        refund.addBindValue(total);
        refund.addBindValue(refundMethod);
        refund.addBindValue(now.left(10));
        refund.addBindValue(now);
        refund.addBindValue(staffId);
        refund.addBindValue(staffName);
        if (!refund.exec()) {
            *error = QStringLiteral("return-refund-failed:%1").arg(refund.lastError().text());
            db.rollback();
            return {};
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("return-commit-failed:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }
    logLine(QStringLiteral("purchase return %1 on %2: %3 units, value %4")
                .arg(returnId, purchaseId)
                .arg(lineNo)
                .arg(costRecorded ? QString::number(total) : QStringLiteral("not recorded")));
    return purchaseReturnDocument(db, returnId);
}

// The close of a working day, read back as stored.
QJsonObject dayClosureRow(const QSqlQuery &row)
{
    QJsonObject closure;
    closure.insert(QStringLiteral("day"), row.value(0).toString());
    closure.insert(QStringLiteral("expected_cash_piasters"), row.value(1).toInt());
    closure.insert(QStringLiteral("counted_cash_piasters"), row.value(2).toInt());
    closure.insert(QStringLiteral("difference_piasters"), row.value(3).toInt());
    closure.insert(QStringLiteral("note"), row.value(4).toString());
    closure.insert(QStringLiteral("closed_at"), row.value(5).toString());
    closure.insert(QStringLiteral("staff_name"), row.value(6).toString());
    return closure;
}

const char *const kClosureColumns =
    " day, expected_cash_piasters, counted_cash_piasters, difference_piasters,"
    " note, closed_at, staff_name";

// What should be in the drawer when a day is closed.
//
// Two ways in. The first close of a shop's life starts from the figure the shop
// typed in Settings as the cash that was in the drawer before the program, and
// adds every day up to this one - which is what the Finance page already shows
// as the running cash box. Every close after that starts from what the shop
// counted at the last close, because that is the number it said was really
// there, and adds only this day's movement. A close therefore carries the
// drawer forward instead of pretending each day begins from the same figure.
QJsonObject dayCloseFigures(QSqlDatabase &db, const QString &day, QString *error)
{
    QJsonObject out;
    QSqlQuery closure(db);
    closure.prepare(QStringLiteral("SELECT%1 FROM day_closures WHERE day < ?"
                                   " ORDER BY day DESC LIMIT 1").arg(QLatin1String(kClosureColumns)));
    closure.addBindValue(day);
    const bool havePrevious = closure.exec() && closure.next();
    const QJsonObject previous = havePrevious ? dayClosureRow(closure) : QJsonObject();

    QJsonObject summary = financeSummary(db, day, error);
    if (summary.isEmpty()) {
        // No figures, no close. Printing one built on a failed read would put a
        // number in front of him that nothing supports.
        if (error && error->isEmpty())
            *error = QStringLiteral("finance-read-failed");
        return {};
    }
    const int openingCash = summary.value(QStringLiteral("opening_cash_piasters")).toInt();
    // The drawer moves with cash only. Counting the day's card takings here made
    // every close read short by the card total, which looks like a cashier with
    // a hand in the till. What a card took is money the shop has and the drawer
    // does not; it is reported beside the drawer, never inside it.
    const int dayIn = summary.value(QStringLiteral("today_cash_piasters")).toInt()
                      - summary.value(QStringLiteral("today_cash_refunded_piasters")).toInt();
    const int dayOut = summary.value(QStringLiteral("today_out_piasters")).toInt();
    // Cash a supplier handed back came into the drawer, so the close expects it
    // there. Left out, the drawer came up short by the refund with nothing on
    // the page to explain it.
    const int supplierRefundIn =
        summary.value(QStringLiteral("today_supplier_refund_piasters")).toInt();
    out.insert(QStringLiteral("day_card_piasters"),
               summary.value(QStringLiteral("today_card_piasters")).toInt()
                   - summary.value(QStringLiteral("today_card_refunded_piasters")).toInt());

    int start = 0;
    int expected = 0;
    if (havePrevious) {
        start = previous.value(QStringLiteral("counted_cash_piasters")).toInt();
        expected = start + dayIn + supplierRefundIn - dayOut;
        out.insert(QStringLiteral("starts_from"), QStringLiteral("previous-close"));
        out.insert(QStringLiteral("previous"), previous);
    } else {
        // No earlier close: the drawer began at the shop's own figure and has
        // moved by every day up to this one, so the running cash already
        // carries today and is not added again.
        const int runningCash = summary.value(QStringLiteral("running_cash_piasters")).toInt()
                                - summary.value(QStringLiteral("running_cash_refunded_piasters"))
                                      .toInt();
        const int runningOut = summary.value(QStringLiteral("running_out_piasters")).toInt();
        // The running refunds are part of the drawer too: the same money, on
        // the other side of it.
        const int runningRefundIn =
            summary.value(QStringLiteral("running_supplier_refund_piasters")).toInt();
        start = openingCash;
        expected = openingCash + runningCash + runningRefundIn - runningOut;
        out.insert(QStringLiteral("starts_from"),
                   openingCash > 0 ? QStringLiteral("opening-cash")
                                   : QStringLiteral("first-sale"));
        out.insert(QStringLiteral("opening_cash_piasters"), openingCash);
    }
    out.insert(QStringLiteral("day"), day);
    out.insert(QStringLiteral("start_cash_piasters"), start);
    out.insert(QStringLiteral("day_in_piasters"), dayIn);
    out.insert(QStringLiteral("day_out_piasters"), dayOut);
    out.insert(QStringLiteral("expected_cash_piasters"), expected);
    out.insert(QStringLiteral("figures"), summary);
    return out;
}

// A day's money in and money out, and the same for the month and the whole
// running life of the shop. A day that has not happened yet is an empty day,
// not an error.
QJsonObject financeSummary(QSqlDatabase &db, const QString &day, QString *error)
{
    QJsonObject summary;
    summary.insert(QStringLiteral("day"), day);
    const QDate date = QDate::fromString(day, Qt::ISODate);
    const QString monthStart = date.isValid() ? QDate(date.year(), date.month(), 1).toString(Qt::ISODate)
                                              : day;

    struct Figures
    {
        qint64 sales = 0;
        qint64 voids = 0;
        qint64 returns = 0;
        qint64 purchases = 0;
        qint64 expenses = 0;
        // The same money, split by how it arrived. Cash is what the drawer
        // holds; everything else - card, wallet, transfer - is money the shop
        // was paid without a note passing over the counter.
        qint64 cashSales = 0;
        qint64 cardSales = 0;
        // What went back, split the same way, so a card refund does not read as
        // cash leaving the drawer.
        qint64 cashRefunded = 0;
        qint64 cardRefunded = 0;
        // What the shop paid a supplier out of the drawer, apart from the
        // purchase orders it settled.
        qint64 supplierCash = 0;
        // Money a supplier handed back over the counter. It goes the other way
        // from supplierCash: the drawer ends the day heavier by it.
        qint64 supplierRefund = 0;
    };

    auto readFigures = [&db](const QString &from, const QString &to, Figures *figures,
                             QString *error) -> bool {
        const bool ok =
            readAggregate(db,
                          QStringLiteral("SELECT COALESCE(SUM(total_piasters), 0) FROM sales"
                                         " WHERE posted_day >= ? AND posted_day <= ?"),
                          {from, to}, &figures->sales, error, "sales-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0) FROM sale_voids"
                                            " WHERE posted_day >= ? AND posted_day <= ?"),
                             {from, to}, &figures->voids, error, "voids-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0)"
                                            " FROM sale_returns"
                                            " WHERE posted_day >= ? AND posted_day <= ?"),
                             {from, to}, &figures->returns, error, "returns-read-failed")
            // A purchase costs the shop money on the day the money left, not
            // the day the boxes arrived: an order paid at the counter on Monday
            // and delivered on Wednesday took the cash out of Wednesday, and an
            // order paid for and never delivered counted nowhere at all.
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(paid_piasters), 0)"
                                            " FROM purchase_orders WHERE paid_at <> ''"
                                            " AND substr(paid_at, 1, 10) >= ?"
                                            " AND substr(paid_at, 1, 10) <= ?"),
                             {from, to}, &figures->purchases, error, "purchases-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0) FROM expenses"
                                            " WHERE spent_day >= ? AND spent_day <= ?"),
                             {from, to}, &figures->expenses, error, "expenses-read-failed")
            // Money paid to a supplier in cash left the drawer, and the day's
            // money out is where the drawer learns it. A card, wallet or bank
            // payment to a supplier is money the shop paid without a note
            // passing over the counter: it is reported with the rest of the
            // money that never touched the drawer, and it is not subtracted
            // from cash the shop still has.
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0)"
                                            " FROM supplier_payments WHERE method = 'cash'"
                                            " AND substr(paid_at, 1, 10) >= ?"
                                            " AND substr(paid_at, 1, 10) <= ?"),
                             {from, to}, &figures->supplierCash, error,
                             "supplier-payments-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(amount_piasters), 0)"
                                            " FROM supplier_refunds WHERE method = 'cash'"
                                            " AND refunded_day >= ? AND refunded_day <= ?"),
                             {from, to}, &figures->supplierRefund, error,
                             "supplier-refunds-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(p.amount_piasters), 0)"
                                            " FROM sale_payments p JOIN sales s"
                                            " ON s.sale_id = p.sale_id"
                                            " WHERE s.posted_day >= ? AND s.posted_day <= ?"
                                            " AND p.method = 'cash'"),
                             {from, to}, &figures->cashSales, error, "cash-sales-read-failed")
            && readAggregate(db,
                             QStringLiteral("SELECT COALESCE(SUM(p.amount_piasters), 0)"
                                            " FROM sale_payments p JOIN sales s"
                                            " ON s.sale_id = p.sale_id"
                                            " WHERE s.posted_day >= ? AND s.posted_day <= ?"
                                            " AND p.method <> 'cash'"),
                             {from, to}, &figures->cardSales, error, "card-sales-read-failed")
            // A refund goes back the way it came: over the terminal up to what
            // the card took on that sale, and the rest in cash.
            && readAggregate(
                db,
                QStringLiteral(
                    "SELECT COALESCE(SUM(cash_part), 0) FROM ("
                    " SELECT CASE WHEN r.amount_piasters >"
                    "  COALESCE((SELECT SUM(p.amount_piasters) FROM sale_payments p"
                    "    WHERE p.sale_id = r.sale_id AND p.method <> 'cash'), 0)"
                    "  THEN r.amount_piasters - COALESCE((SELECT SUM(p.amount_piasters)"
                    "    FROM sale_payments p WHERE p.sale_id = r.sale_id"
                    "    AND p.method <> 'cash'), 0)"
                    "  ELSE 0 END AS cash_part"
                    " FROM sale_returns r WHERE r.posted_day >= ? AND r.posted_day <= ?"
                    " UNION ALL"
                    " SELECT CASE WHEN v.amount_piasters >"
                    "  COALESCE((SELECT SUM(p.amount_piasters) FROM sale_payments p"
                    "    WHERE p.sale_id = v.sale_id AND p.method <> 'cash'), 0)"
                    "  THEN v.amount_piasters - COALESCE((SELECT SUM(p.amount_piasters)"
                    "    FROM sale_payments p WHERE p.sale_id = v.sale_id"
                    "    AND p.method <> 'cash'), 0)"
                    "  ELSE 0 END"
                    " FROM sale_voids v WHERE v.posted_day >= ? AND v.posted_day <= ?"
                    ")"),
                {from, to, from, to}, &figures->cashRefunded, error, "refunds-read-failed");
        if (ok) {
            figures->cardRefunded = (figures->returns + figures->voids) - figures->cashRefunded;
            if (figures->cardRefunded < 0)
                figures->cardRefunded = 0;
        }
        return ok;
    };

    Figures today;
    Figures month;
    Figures running;
    if (!readFigures(day, day, &today, error) || !readFigures(monthStart, day, &month, error)
        || !readFigures(QStringLiteral("0000-01-01"), day, &running, error))
        return {};

    auto put = [](QJsonObject *into, const QString &prefix, const Figures &figures) {
        into->insert(prefix + QStringLiteral("_sales_piasters"), double(figures.sales));
        into->insert(prefix + QStringLiteral("_voids_piasters"), double(figures.voids));
        into->insert(prefix + QStringLiteral("_returns_piasters"), double(figures.returns));
        into->insert(prefix + QStringLiteral("_purchases_piasters"), double(figures.purchases));
        into->insert(prefix + QStringLiteral("_expenses_piasters"), double(figures.expenses));
        into->insert(prefix + QStringLiteral("_supplier_paid_piasters"), double(figures.supplierCash));
        into->insert(prefix + QStringLiteral("_supplier_refund_piasters"),
                     double(figures.supplierRefund));
        const qint64 in = figures.sales - figures.voids - figures.returns;
        const qint64 out = figures.purchases + figures.expenses + figures.supplierCash;
        into->insert(prefix + QStringLiteral("_in_piasters"), double(in));
        into->insert(prefix + QStringLiteral("_out_piasters"), double(out));
        into->insert(prefix + QStringLiteral("_net_piasters"), double(in - out));
        into->insert(prefix + QStringLiteral("_cash_piasters"), double(figures.cashSales));
        into->insert(prefix + QStringLiteral("_card_piasters"), double(figures.cardSales));
        into->insert(prefix + QStringLiteral("_cash_refunded_piasters"),
                     double(figures.cashRefunded));
        into->insert(prefix + QStringLiteral("_card_refunded_piasters"),
                     double(figures.cardRefunded));
    };
    put(&summary, QStringLiteral("today"), today);
    put(&summary, QStringLiteral("month"), month);
    put(&summary, QStringLiteral("running"), running);
    summary.insert(QStringLiteral("month_start"), monthStart);

    // The drawer before the program started, and what should be in it now. The
    // opening figure is his, typed once in Settings; nothing here invents it,
    // and with it left empty the running cash counts from the first sale this
    // database holds and the page says so.
    //
    // Only cash moves the drawer. A day that counted its card takings as notes
    // in the box came out short by exactly the card total every single day, and
    // a shortfall at the close reads as a cashier who took it.
    qint64 openingCash = 0;
    if (!readAggregate(db,
                       // COALESCE over a sub-select: a shop that has never typed
                       // an opening figure has no row there, and no row is a
                       // zero, not a failure to read.
                       QStringLiteral("SELECT COALESCE((SELECT value FROM shop_settings"
                                      " WHERE field = 'opening_cash_piasters'), '0')"),
                       {}, &openingCash, error, "opening-cash-read-failed"))
        return {};
    summary.insert(QStringLiteral("opening_cash_piasters"), double(openingCash));
    const qint64 cashInDrawer = running.cashSales - running.cashRefunded;
    // What the shop paid a supplier in cash left the drawer too. Leaving it out
    // here made this figure and the close's expected drawer disagree by exactly
    // that money, on the same page, with nothing to explain the difference.
    summary.insert(QStringLiteral("cash_box_piasters"), double(openingCash + cashInDrawer
                                                               - running.purchases
                                                               - running.expenses
                                                               - running.supplierCash
                                                               + running.supplierRefund));
    summary.insert(QStringLiteral("has_opening_cash"), openingCash > 0);

    // What the sold units cost the shop: the price on the batch each unit came
    // out of. A unit that came out of a batch nobody priced is counted apart,
    // because a cost of goods that quietly treats those as free is a lie about
    // the margin.
    qint64 cost = 0;
    qint64 unpricedUnits = 0;
    {
        QSqlQuery cogs(db);
        cogs.prepare(QStringLiteral(
            "SELECT COALESCE(SUM(CASE WHEN l.unit_cost_piasters IS NOT NULL"
            "  THEN -m.quantity_delta * l.unit_cost_piasters ELSE 0 END), 0),"
            " COALESCE(SUM(CASE WHEN l.unit_cost_piasters IS NULL THEN -m.quantity_delta ELSE 0 END), 0)"
            " FROM stock_movements m JOIN sales s ON s.sale_id = m.sale_id"
            " LEFT JOIN stock_lots l ON l.lot_id = m.lot_id"
            " WHERE s.posted_day = ? AND m.quantity_delta < 0"));
        cogs.addBindValue(day);
        if (!cogs.exec() || !cogs.next()) {
            if (error)
                *error = QStringLiteral("cost-read-failed:") + cogs.lastError().text();
            return {};
        }
        cost = cogs.value(0).toLongLong();
        unpricedUnits = cogs.value(1).toLongLong();
    }
    summary.insert(QStringLiteral("today_cost_piasters"), double(cost));
    summary.insert(QStringLiteral("today_unpriced_units"), double(unpricedUnits));
    return summary;
}

// An expense is money the shop paid out that no purchase order covers: the
// rent, the wages, the electricity bill, and whatever else he writes down. It
// carries a category so the month can be read by kind, and a note so a figure
// three months old still says what it was for.
QJsonObject expenseDocument(QSqlDatabase &db, const QString &expenseId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT expense_id, spent_day, category, amount_piasters, note,"
                                 " created_at FROM expenses WHERE expense_id = ?"));
    query.addBindValue(expenseId);
    if (!query.exec() || !query.next())
        return {};
    QJsonObject expense;
    expense.insert(QStringLiteral("expense_id"), query.value(0).toString());
    expense.insert(QStringLiteral("spent_day"), query.value(1).toString());
    expense.insert(QStringLiteral("category"), query.value(2).toString());
    expense.insert(QStringLiteral("amount_piasters"), query.value(3).toInt());
    expense.insert(QStringLiteral("note"), query.value(4).toString());
    expense.insert(QStringLiteral("created_at"), query.value(5).toString());
    return expense;
}

QJsonObject saveExpense(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString expenseId = in.value(QStringLiteral("expense_id")).toString().trimmed();
    QString day = in.value(QStringLiteral("spent_day")).toString().trimmed();
    if (day.isEmpty())
        day = QDate::currentDate().toString(Qt::ISODate);
    const QDate date = QDate::fromString(day, Qt::ISODate);
    if (!date.isValid()) {
        *error = QStringLiteral("expense-bad-day:%1").arg(day);
        return {};
    }
    const QString category = expenseCategory(in.value(QStringLiteral("category")).toString());
    if (category.isEmpty()) {
        *error = QStringLiteral("expense-bad-category:%1")
                     .arg(in.value(QStringLiteral("category")).toString());
        return {};
    }
    const int amount = in.value(QStringLiteral("amount_piasters")).toInt();
    if (amount <= 0 || amount > 100000000) {
        *error = QStringLiteral("expense-bad-amount:%1").arg(amount);
        return {};
    }
    QString note = in.value(QStringLiteral("note")).toString().trimmed();
    if (note.isNull())
        note = QStringLiteral("");
    const QString id = expenseId.isEmpty()
                           ? QStringLiteral("exp-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
                           : expenseId;
    if (expenseId.isEmpty()) {
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO expenses (expense_id, spent_day, category,"
                                      " amount_piasters, note, created_at) VALUES (?,?,?,?,?,?)"));
        insert.addBindValue(id);
        insert.addBindValue(day);
        insert.addBindValue(category);
        insert.addBindValue(amount);
        insert.addBindValue(note);
        insert.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
        if (!insert.exec()) {
            *error = QStringLiteral("insert-expense:%1").arg(insert.lastError().text());
            return {};
        }
    } else {
        if (expenseDocument(db, id).isEmpty()) {
            *error = QStringLiteral("expense-unknown:%1").arg(id);
            return {};
        }
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE expenses SET spent_day = ?, category = ?,"
                                      " amount_piasters = ?, note = ? WHERE expense_id = ?"));
        update.addBindValue(day);
        update.addBindValue(category);
        update.addBindValue(amount);
        update.addBindValue(note);
        update.addBindValue(id);
        if (!update.exec()) {
            *error = QStringLiteral("update-expense:%1").arg(update.lastError().text());
            return {};
        }
    }
    return expenseDocument(db, id);
}

QJsonArray findExpenses(QSqlDatabase &db, const QString &from, const QString &to, int limit,
                        QString *error)
{
    QJsonArray out;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral("SELECT expense_id FROM expenses WHERE spent_day >= ?"
                                " AND spent_day <= ? ORDER BY spent_day DESC, created_at DESC"
                                " LIMIT ?"));
    rows.addBindValue(from);
    rows.addBindValue(to);
    rows.addBindValue(limit > 0 ? limit : 200);
    if (!rows.exec()) {
        *error = QStringLiteral("expense-list:%1").arg(rows.lastError().text());
        return out;
    }
    while (rows.next()) {
        const QJsonObject expense = expenseDocument(db, rows.value(0).toString());
        if (!expense.isEmpty())
            out.append(expense);
    }
    return out;
}

// --- the supplier book -----------------------------------------------------
//
// A supplier is a shop the pharmacy buys from, and the balance the pharmacy
// owes is never a number typed into a box and left to drift: it is the opening
// balance recorded on the day the book started, plus every purchase that has
// actually been received from that supplier, summed when it is read. A draft
// purchase is a plan, not a debt.

// ---- The reports ---------------------------------------------------------
//
// Every figure below is a SUM or a COUNT over rows this database already holds.
// Nothing is estimated, nothing is projected and nothing is assumed. Where the
// records cannot answer, the report says so in words: a batch nobody priced has
// no cost and is counted as a unit with no cost, never as free stock, and an
// empty window is an empty list rather than a row of zeroes.
//
// Each list has a fixed, named window, because a report whose window moved
// quietly would make two printouts a month apart disagree for no visible
// reason: the day list is the last 30 days, the week list the last 12 weeks,
// the month list the last 12 months, the best sellers the last 30 days and the
// dead stock the last 90. The customer and supplier lists run from the first
// document in the database and say so.
//
// A voided sale is out of the money, and a returned line is out of the units and
// the value it came back with: a report that counted both would tell a shop it
// sold what it gave back.

struct ReportDay
{
    int sales = 0;
    int voids = 0;
    int returns = 0;
    int saleCount = 0;
    int unitCount = 0;
};

QJsonObject reportsBundle(QSqlDatabase &db, const QString &day, QString *error)
{
    const QDate today = QDate::fromString(day, Qt::ISODate);
    if (!today.isValid()) {
        *error = QStringLiteral("report-bad-day:%1").arg(day);
        return {};
    }
    auto iso = [](const QDate &date) { return date.toString(Qt::ISODate); };

    // One read of every sale, void and return in a window, keyed by its day.
    auto readDays = [&db](const QString &from, const QString &to, QMap<QString, ReportDay> *into) {
        QSqlQuery sales(db);
        sales.prepare(QStringLiteral("SELECT posted_day, COUNT(*), COALESCE(SUM(unit_count), 0),"
                                     " COALESCE(SUM(total_piasters), 0) FROM sales"
                                     " WHERE posted_day >= ? AND posted_day <= ?"
                                     " GROUP BY posted_day"));
        sales.addBindValue(from);
        sales.addBindValue(to);
        if (sales.exec()) {
            while (sales.next()) {
                ReportDay &row = (*into)[sales.value(0).toString()];
                row.saleCount += sales.value(1).toInt();
                row.unitCount += sales.value(2).toInt();
                row.sales += sales.value(3).toInt();
            }
        }
        QSqlQuery voids(db);
        voids.prepare(QStringLiteral("SELECT posted_day, COALESCE(SUM(amount_piasters), 0)"
                                     " FROM sale_voids WHERE posted_day >= ? AND posted_day <= ?"
                                     " GROUP BY posted_day"));
        voids.addBindValue(from);
        voids.addBindValue(to);
        if (voids.exec()) {
            while (voids.next())
                (*into)[voids.value(0).toString()].voids += voids.value(1).toInt();
        }
        QSqlQuery returns(db);
        returns.prepare(QStringLiteral("SELECT posted_day, COALESCE(SUM(amount_piasters), 0)"
                                       " FROM sale_returns WHERE posted_day >= ? AND posted_day <= ?"
                                       " GROUP BY posted_day"));
        returns.addBindValue(from);
        returns.addBindValue(to);
        if (returns.exec()) {
            while (returns.next())
                (*into)[returns.value(0).toString()].returns += returns.value(1).toInt();
        }
    };

    // The same rows rolled up by day, by week (the Monday it belongs to) or by
    // month (the first of it). Newest first, because the newest figure is the
    // one a shopkeeper looks for.
    auto rolled = [](const QMap<QString, ReportDay> &days, auto keyOf) {
        QMap<QString, ReportDay> totals;
        for (auto it = days.constBegin(); it != days.constEnd(); ++it) {
            const QDate date = QDate::fromString(it.key(), Qt::ISODate);
            if (!date.isValid())
                continue;
            ReportDay &row = totals[keyOf(date)];
            row.sales += it.value().sales;
            row.voids += it.value().voids;
            row.returns += it.value().returns;
            row.saleCount += it.value().saleCount;
            row.unitCount += it.value().unitCount;
        }
        QJsonArray rows;
        int net = 0;
        for (auto it = totals.constEnd(); it != totals.constBegin();) {
            --it;
            QJsonObject row;
            row.insert(QStringLiteral("label"), it.key());
            row.insert(QStringLiteral("sale_count"), it.value().saleCount);
            row.insert(QStringLiteral("unit_count"), it.value().unitCount);
            row.insert(QStringLiteral("sales_piasters"), it.value().sales);
            row.insert(QStringLiteral("voids_piasters"), it.value().voids);
            row.insert(QStringLiteral("returns_piasters"), it.value().returns);
            const int rowNet = it.value().sales - it.value().voids - it.value().returns;
            row.insert(QStringLiteral("net_piasters"), rowNet);
            net += rowNet;
            rows.append(row);
        }
        return std::pair<QJsonArray, int>(rows, net);
    };

    QJsonObject bundle;
    bundle.insert(QStringLiteral("day"), day);

    // Sales by day: the last thirty, the day itself included.
    {
        const QString from = iso(today.addDays(-29));
        QMap<QString, ReportDay> days;
        readDays(from, today.toString(Qt::ISODate), &days);
        auto weekKey = [](const QDate &date) {
            return date.addDays(-(date.dayOfWeek() - 1)).toString(Qt::ISODate);
        };
        auto monthKey = [](const QDate &date) {
            return QDate(date.year(), date.month(), 1).toString(Qt::ISODate);
        };
        const auto byDay = rolled(days, [](const QDate &date) { return date.toString(Qt::ISODate); });
        QJsonObject section;
        section.insert(QStringLiteral("from"), from);
        section.insert(QStringLiteral("to"), day);
        section.insert(QStringLiteral("rows"), byDay.first);
        section.insert(QStringLiteral("net_piasters"), byDay.second);
        bundle.insert(QStringLiteral("sales_by_day"), section);

        // Weeks and months need a longer window than the day list, so they read
        // their own days rather than cutting the same thirty.
        // Twelve whole weeks: the window starts on the Monday the rows are
        // keyed by, so the first row is not six days of takings wearing a
        // week's label, and the window above the table names the same date as
        // the first row.
        const QDate weeksFrom = today.addDays(-(today.dayOfWeek() - 1)).addDays(-77);
        QMap<QString, ReportDay> weeks;
        readDays(iso(weeksFrom), day, &weeks);
        const auto byWeek = rolled(weeks, weekKey);
        QJsonObject weekSection;
        weekSection.insert(QStringLiteral("from"), iso(weeksFrom));
        weekSection.insert(QStringLiteral("to"), day);
        weekSection.insert(QStringLiteral("rows"), byWeek.first);
        weekSection.insert(QStringLiteral("net_piasters"), byWeek.second);
        bundle.insert(QStringLiteral("sales_by_week"), weekSection);

        const QDate monthStart(today.year(), today.month(), 1);
        const QString monthsFrom = iso(monthStart.addMonths(-11));
        QMap<QString, ReportDay> months;
        readDays(monthsFrom, day, &months);
        const auto byMonth = rolled(months, monthKey);
        QJsonObject monthSection;
        monthSection.insert(QStringLiteral("from"), monthsFrom);
        monthSection.insert(QStringLiteral("to"), day);
        monthSection.insert(QStringLiteral("rows"), byMonth.first);
        monthSection.insert(QStringLiteral("net_piasters"), byMonth.second);
        bundle.insert(QStringLiteral("sales_by_month"), monthSection);
    }

    // The best sellers, by units and by money, over the same thirty days. A
    // voided sale is not a sale and a returned line went back on the shelf, so
    // both are taken out of the units and the value.
    {
        const QString from = iso(today.addDays(-29));
        auto bestSellers = [&db, &from, &day](const QString &orderBy, QString *failure) {
            QJsonArray rows;
            QSqlQuery query(db);
            query.prepare(QStringLiteral(
                              "SELECT x.medicine_id, COALESCE(m.name_ar, ''), COALESCE(m.name_en, ''),"
                              " x.q, x.v FROM (SELECT medicine_id, SUM(qty) AS q, SUM(val) AS v FROM ("
                              "  SELECT l.medicine_id AS medicine_id, l.quantity AS qty,"
                              "   l.line_total_piasters AS val FROM sale_lines l"
                              "   JOIN sales s ON s.sale_id = l.sale_id"
                              "   WHERE s.posted_day >= ? AND s.posted_day <= ?"
                              "   AND l.kind = 'medicine'"
                              "   AND NOT EXISTS (SELECT 1 FROM sale_voids v WHERE v.sale_id = s.sale_id)"
                              "  UNION ALL"
                              "  SELECT rl.medicine_id, -rl.quantity, -rl.line_total_piasters"
                              "   FROM sale_return_lines rl JOIN sale_returns r ON r.return_id = rl.return_id"
                              "   WHERE r.posted_day >= ? AND r.posted_day <= ?"
                              " ) GROUP BY medicine_id) x"
                              " LEFT JOIN medicines m ON m.catalogue_id = x.medicine_id"
                              " WHERE x.q > 0 OR x.v > 0 ORDER BY %1 DESC LIMIT 20")
                              .arg(orderBy));
            query.addBindValue(from);
            query.addBindValue(day);
            query.addBindValue(from);
            query.addBindValue(day);
            if (!query.exec()) {
                *failure = query.lastError().text();
                return rows;
            }
            while (query.next()) {
                QJsonObject row;
                row.insert(QStringLiteral("medicine_id"), query.value(0).toString());
                row.insert(QStringLiteral("name_ar"), query.value(1).toString());
                row.insert(QStringLiteral("name_en"), query.value(2).toString());
                row.insert(QStringLiteral("quantity"), query.value(3).toInt());
                row.insert(QStringLiteral("value_piasters"), query.value(4).toInt());
                rows.append(row);
            }
            return rows;
        };
        QString failure;
        QJsonObject byQuantity;
        byQuantity.insert(QStringLiteral("from"), from);
        byQuantity.insert(QStringLiteral("to"), day);
        byQuantity.insert(QStringLiteral("rows"), bestSellers(QStringLiteral("x.q"), &failure));
        bundle.insert(QStringLiteral("top_by_quantity"), byQuantity);
        QJsonObject byValue;
        byValue.insert(QStringLiteral("from"), from);
        byValue.insert(QStringLiteral("to"), day);
        byValue.insert(QStringLiteral("rows"), bestSellers(QStringLiteral("x.v"), &failure));
        bundle.insert(QStringLiteral("top_by_value"), byValue);
        if (!failure.isEmpty() && error->isEmpty())
            *error = failure;
    }

    // Sales by customer, from the first sale in the database. A sale with no
    // customer on it is a walk-in, and the walk-in money is its own row: a
    // customer list that dropped it would not add up to the till.
    {
        QJsonArray rows;
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT COALESCE(s.customer_id, ''), COALESCE(c.name, ''), COALESCE(c.phone, ''),"
            " COUNT(*), COALESCE(SUM(s.total_piasters), 0)"
            " FROM sales s LEFT JOIN customers c ON c.customer_id = s.customer_id"
            " WHERE NOT EXISTS (SELECT 1 FROM sale_voids v WHERE v.sale_id = s.sale_id)"
            " GROUP BY COALESCE(s.customer_id, '')"
            " ORDER BY 5 DESC"));
        if (query.exec()) {
            int walkInCount = 0;
            int walkInMoney = 0;
            while (query.next()) {
                const QString customerId = query.value(0).toString();
                if (customerId.isEmpty()) {
                    walkInCount = query.value(3).toInt();
                    walkInMoney = query.value(4).toInt();
                    continue;
                }
                QJsonObject row;
                row.insert(QStringLiteral("customer_id"), customerId);
                row.insert(QStringLiteral("name"), query.value(1).toString());
                row.insert(QStringLiteral("phone"), query.value(2).toString());
                row.insert(QStringLiteral("sale_count"), query.value(3).toInt());
                row.insert(QStringLiteral("total_piasters"), query.value(4).toInt());
                rows.append(row);
            }
            QJsonObject section;
            section.insert(QStringLiteral("rows"), rows);
            section.insert(QStringLiteral("walk_in_sales"), walkInCount);
            section.insert(QStringLiteral("walk_in_piasters"), walkInMoney);
            bundle.insert(QStringLiteral("sales_by_customer"), section);
        } else if (error->isEmpty()) {
            *error = query.lastError().text();
        }
    }

    // What the shelf is worth at what it cost. A batch received without a price
    // has no cost, and those units are counted apart so the figure is never
    // read as "the rest cost nothing".
    {
        QJsonObject section;
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT COALESCE(SUM(CASE WHEN unit_cost_piasters IS NOT NULL"
            "  THEN quantity * unit_cost_piasters ELSE 0 END), 0),"
            " COALESCE(SUM(quantity), 0),"
            " COALESCE(SUM(CASE WHEN unit_cost_piasters IS NULL THEN quantity ELSE 0 END), 0),"
            " COALESCE(SUM(CASE WHEN unit_cost_piasters IS NOT NULL THEN 1 ELSE 0 END), 0),"
            " COALESCE(SUM(CASE WHEN unit_cost_piasters IS NULL THEN 1 ELSE 0 END), 0)"
            " FROM stock_lots WHERE quantity > 0"));
        if (query.exec() && query.next()) {
            section.insert(QStringLiteral("at_cost_piasters"), query.value(0).toInt());
            section.insert(QStringLiteral("units"), query.value(1).toInt());
            section.insert(QStringLiteral("unpriced_units"), query.value(2).toInt());
            section.insert(QStringLiteral("priced_lots"), query.value(3).toInt());
            section.insert(QStringLiteral("unpriced_lots"), query.value(4).toInt());
            bundle.insert(QStringLiteral("stock_value"), section);
        } else if (error->isEmpty()) {
            *error = query.lastError().text();
        }
    }

    // What expires next, in the three windows a pharmacy orders by, and the
    // lots behind the nearest one so the report can be acted on rather than
    // only read. A lot already past its date is counted on its own: it is not
    // "within 30 days", it is gone, and hiding it would be the one thing a
    // pharmacist must never miss.
    {
        QJsonObject section;
        QJsonArray buckets;
        auto bucket = [&db, &today, error](int days) {
            QJsonObject out;
            QSqlQuery query(db);
            query.prepare(QStringLiteral(
                "SELECT COUNT(*), COALESCE(SUM(quantity), 0),"
                " COALESCE(SUM(CASE WHEN unit_cost_piasters IS NULL THEN quantity ELSE 0 END), 0),"
                " COALESCE(SUM(CASE WHEN unit_cost_piasters IS NOT NULL"
                "  THEN quantity * unit_cost_piasters ELSE 0 END), 0)"
                " FROM stock_lots WHERE quantity > 0 AND expiry_date IS NOT NULL"
                " AND expiry_date >= ? AND expiry_date <= ?"));
            query.addBindValue(today.toString(Qt::ISODate));
            query.addBindValue(today.addDays(days).toString(Qt::ISODate));
            if (query.exec() && query.next()) {
                out.insert(QStringLiteral("days"), days);
                out.insert(QStringLiteral("lots"), query.value(0).toInt());
                out.insert(QStringLiteral("units"), query.value(1).toInt());
                out.insert(QStringLiteral("unpriced_units"), query.value(2).toInt());
                out.insert(QStringLiteral("value_piasters"), query.value(3).toInt());
            } else if (error->isEmpty()) {
                *error = query.lastError().text();
            }
            return out;
        };
        buckets.append(bucket(30));
        buckets.append(bucket(60));
        buckets.append(bucket(90));
        section.insert(QStringLiteral("buckets"), buckets);

        QJsonObject expired;
        QSqlQuery expiredQuery(db);
        expiredQuery.prepare(QStringLiteral(
            "SELECT COUNT(*), COALESCE(SUM(quantity), 0) FROM stock_lots"
            " WHERE quantity > 0 AND expiry_date IS NOT NULL AND expiry_date < ?"));
        expiredQuery.addBindValue(today.toString(Qt::ISODate));
        if (expiredQuery.exec() && expiredQuery.next()) {
            expired.insert(QStringLiteral("lots"), expiredQuery.value(0).toInt());
            expired.insert(QStringLiteral("units"), expiredQuery.value(1).toInt());
        }
        section.insert(QStringLiteral("expired"), expired);

        QJsonArray lots;
        QSqlQuery lotQuery(db);
        lotQuery.prepare(QStringLiteral(
            "SELECT l.expiry_date, COALESCE(l.batch, ''), l.quantity, COALESCE(m.name_ar, ''),"
            " COALESCE(m.name_en, '') FROM stock_lots l"
            " LEFT JOIN medicines m ON m.catalogue_id = l.medicine_id"
            " WHERE l.quantity > 0 AND l.expiry_date IS NOT NULL"
            " AND l.expiry_date >= ? AND l.expiry_date <= ?"
            " ORDER BY l.expiry_date ASC, m.name_ar ASC LIMIT 40"));
        lotQuery.addBindValue(today.toString(Qt::ISODate));
        lotQuery.addBindValue(today.addDays(90).toString(Qt::ISODate));
        if (lotQuery.exec()) {
            while (lotQuery.next()) {
                QJsonObject lot;
                const QString expiry = lotQuery.value(0).toString();
                lot.insert(QStringLiteral("expiry"), expiry);
                lot.insert(QStringLiteral("days_left"),
                           today.daysTo(QDate::fromString(expiry, Qt::ISODate)));
                lot.insert(QStringLiteral("batch"), lotQuery.value(1).toString());
                lot.insert(QStringLiteral("quantity"), lotQuery.value(2).toInt());
                lot.insert(QStringLiteral("name_ar"), lotQuery.value(3).toString());
                lot.insert(QStringLiteral("name_en"), lotQuery.value(4).toString());
                lots.append(lot);
            }
        }
        section.insert(QStringLiteral("lots"), lots);
        bundle.insert(QStringLiteral("expiry"), section);
    }

    // What has stopped moving: a medicine with stock on the shelf, or one that
    // used to sell, and no sale line in ninety days. The catalogue's never-sold,
    // never-stocked records are left out on purpose - an imported list of ten
    // thousand medicines would bury the dozen the pharmacist can act on, and a
    // report nobody reads is a report that lies about being useful.
    {
        const QString from = iso(today.addDays(-90));
        QJsonObject section;
        section.insert(QStringLiteral("from"), from);
        section.insert(QStringLiteral("to"), day);
        section.insert(QStringLiteral("days"), 90);
        int count = 0;
        QJsonArray rows;
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT * FROM (SELECT m.catalogue_id, COALESCE(m.name_ar, ''),"
            " COALESCE(m.name_en, ''),"
            " COALESCE((SELECT SUM(l.quantity) FROM stock_lots l"
            "  WHERE l.medicine_id = m.catalogue_id AND l.quantity > 0), 0) AS on_hand,"
            " (SELECT MAX(s.posted_day) FROM sale_lines sl JOIN sales s ON s.sale_id = sl.sale_id"
            "  WHERE sl.medicine_id = m.catalogue_id) AS last_sale"
            " FROM medicines m)"
            " WHERE (on_hand > 0 OR last_sale IS NOT NULL)"
            " AND (last_sale IS NULL OR last_sale < ?)"
            " ORDER BY on_hand DESC, last_sale ASC LIMIT 200"));
        query.addBindValue(from);
        if (query.exec()) {
            while (query.next()) {
                ++count;
                if (rows.size() >= 20)
                    continue;
                QJsonObject row;
                row.insert(QStringLiteral("medicine_id"), query.value(0).toString());
                row.insert(QStringLiteral("name_ar"), query.value(1).toString());
                row.insert(QStringLiteral("name_en"), query.value(2).toString());
                row.insert(QStringLiteral("units_on_hand"), query.value(3).toInt());
                row.insert(QStringLiteral("last_sale"), query.value(4).toString());
                rows.append(row);
            }
            section.insert(QStringLiteral("count"), count);
            section.insert(QStringLiteral("rows"), rows);
            bundle.insert(QStringLiteral("no_sale_90"), section);
        } else if (error->isEmpty()) {
            *error = query.lastError().text();
        }
    }

    // What was bought from whom. A draft is not money and not stock, so only a
    // received order counts; the drafts are counted apart so a shop can see it
    // has orders waiting rather than wondering where they went.
    {
        QJsonArray rows;
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT p.supplier_id, COALESCE(s.name, ''), COUNT(*),"
            " COALESCE(SUM(p.total_piasters), 0), MAX(p.received_at)"
            " FROM purchase_orders p LEFT JOIN suppliers s ON s.supplier_id = p.supplier_id"
            " WHERE p.status = 'received' GROUP BY p.supplier_id ORDER BY 4 DESC"));
        int total = 0;
        if (query.exec()) {
            while (query.next()) {
                QJsonObject row;
                row.insert(QStringLiteral("supplier_id"), query.value(0).toString());
                row.insert(QStringLiteral("name"), query.value(1).toString());
                row.insert(QStringLiteral("order_count"), query.value(2).toInt());
                row.insert(QStringLiteral("total_piasters"), query.value(3).toInt());
                row.insert(QStringLiteral("last_received"), query.value(4).toString());
                total += query.value(3).toInt();
                rows.append(row);
            }
            QJsonObject section;
            section.insert(QStringLiteral("rows"), rows);
            section.insert(QStringLiteral("total_piasters"), total);
            QSqlQuery drafts(db);
            if (drafts.exec(QStringLiteral("SELECT COUNT(*) FROM purchase_orders"
                                           " WHERE status <> 'received'"))
                && drafts.next())
                section.insert(QStringLiteral("draft_count"), drafts.value(0).toInt());
            bundle.insert(QStringLiteral("purchases_by_supplier"), section);
        } else if (error->isEmpty()) {
            *error = query.lastError().text();
        }
    }

    return bundle;
}

// ---- The delivery order --------------------------------------------------
//
// An order taken on the telephone is a promise: a name, a phone that rings, an
// address and an area, the medicines the customer asked for, the fee agreed,
// who is carrying it and when it left the shop. It is a document of its own and
// not a sale, because the money arrives at the door - the sale is posted when
// the driver comes back, and until then the order says where it is.
//
// The five states are the five things that can be true of an order: new,
// preparing, out, delivered, returned. A returned order is one the customer
// would not take; it is not a void, because the order still happened.

QString deliveryStatusName(const QString &status)
{
    static const QStringList known = {QStringLiteral("new"), QStringLiteral("preparing"),
                                      QStringLiteral("out"), QStringLiteral("delivered"),
                                      QStringLiteral("returned")};
    return known.contains(status) ? status : QString();
}

QString deliveryStampField(const QString &status)
{
    if (status == QLatin1String("preparing"))
        return QStringLiteral("preparing_at");
    if (status == QLatin1String("out"))
        return QStringLiteral("out_at");
    if (status == QLatin1String("delivered"))
        return QStringLiteral("delivered_at");
    if (status == QLatin1String("returned"))
        return QStringLiteral("returned_at");
    return QString();
}

QJsonObject deliveryDocument(QSqlDatabase &db, const QString &orderId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT order_id, branch, number, created_at, created_day, customer_name, phone, address,"
        " area, fee_piasters, status, driver, note, preparing_at, out_at, delivered_at,"
        " returned_at, total_piasters, sale_id, sale_error FROM delivery_orders"
        " WHERE order_id = ?"));
    query.addBindValue(orderId);
    if (!query.exec() || !query.next())
        return {};
    QJsonObject order;
    order.insert(QStringLiteral("order_id"), query.value(0).toString());
    order.insert(QStringLiteral("branch"), query.value(1).toString());
    order.insert(QStringLiteral("number"), query.value(2).toInt());
    order.insert(QStringLiteral("created_at"), query.value(3).toString());
    order.insert(QStringLiteral("created_day"), query.value(4).toString());
    order.insert(QStringLiteral("customer_name"), query.value(5).toString());
    order.insert(QStringLiteral("phone"), query.value(6).toString());
    order.insert(QStringLiteral("address"), query.value(7).toString());
    order.insert(QStringLiteral("area"), query.value(8).toString());
    order.insert(QStringLiteral("fee_piasters"), query.value(9).toInt());
    order.insert(QStringLiteral("status"), query.value(10).toString());
    order.insert(QStringLiteral("driver"), query.value(11).toString());
    order.insert(QStringLiteral("note"), query.value(12).toString());
    order.insert(QStringLiteral("preparing_at"), query.value(13).toString());
    order.insert(QStringLiteral("out_at"), query.value(14).toString());
    order.insert(QStringLiteral("delivered_at"), query.value(15).toString());
    order.insert(QStringLiteral("returned_at"), query.value(16).toString());
    order.insert(QStringLiteral("total_piasters"), query.value(17).toInt());
    order.insert(QStringLiteral("sale_id"), query.value(18).toString());
    order.insert(QStringLiteral("sale_error"), query.value(19).toString());
    query.finish();

    QJsonArray lines;
    QSqlQuery lineQuery(db);
    lineQuery.prepare(QStringLiteral(
        "SELECT position, medicine_id, name_ar, unit_price_piasters, quantity, line_total_piasters"
        " FROM delivery_lines WHERE order_id = ? ORDER BY position"));
    lineQuery.addBindValue(orderId);
    if (lineQuery.exec()) {
        while (lineQuery.next()) {
            QJsonObject line;
            line.insert(QStringLiteral("position"), lineQuery.value(0).toInt());
            line.insert(QStringLiteral("medicine_id"), lineQuery.value(1).toString());
            line.insert(QStringLiteral("name_ar"), lineQuery.value(2).toString());
            line.insert(QStringLiteral("unit_price_piasters"), lineQuery.value(3).toInt());
            line.insert(QStringLiteral("quantity"), lineQuery.value(4).toInt());
            line.insert(QStringLiteral("line_total_piasters"), lineQuery.value(5).toInt());
            lines.append(line);
        }
    }
    order.insert(QStringLiteral("lines"), lines);
    order.insert(QStringLiteral("line_count"), lines.size());
    return order;
}

// Saving an order. A new one takes its number from the branch it belongs to,
// the way a sale does, so two counters never write the same number twice. An
// existing one keeps its number, its day and its state: editing what the
// customer asked for does not put the order back to new.
QJsonObject saveDelivery(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    // A field the request does not carry binds as SQL NULL, and these columns
    // are NOT NULL: an order with no address would be refused by the database
    // for a reason that has nothing to do with the order. Each one is made an
    // empty string here, which is what "he typed nothing" means.
    auto textField = [&in](const char *name) {
        QString value = in.value(QLatin1String(name)).toString().trimmed();
        if (value.isNull())
            value = QStringLiteral("");
        return value;
    };
    const QString orderId = textField("order_id");
    const QString customerName = textField("customer_name");
    const QString phone = textField("phone");
    const QString address = textField("address");
    const QString area = textField("area");
    const QString note = textField("note");
    // The driver's name is written when he is known, and the order form asks for
    // it: a name typed there is the record's, not a note thrown away on save.
    const QString driver = textField("driver");
    const int fee = in.value(QStringLiteral("fee_piasters")).toInt();
    // A delivery has to be reachable: a name to ask for and a phone that rings
    // are what the driver needs, and an order with neither is a note, not a
    // delivery.
    if (customerName.isEmpty() && phone.isEmpty()) {
        *error = QStringLiteral("delivery-name-or-phone-required");
        return {};
    }
    if (fee < 0 || fee > 1000000) {
        *error = QStringLiteral("delivery-bad-fee:%1").arg(fee);
        return {};
    }
    const QJsonArray linesIn = in.value(QStringLiteral("lines")).toArray();
    if (linesIn.isEmpty()) {
        *error = QStringLiteral("delivery-no-lines");
        return {};
    }

    struct Line
    {
        QString medicineId;
        QString nameAr;
        int price = 0;
        int quantity = 0;
    };
    QVector<Line> lines;
    int total = 0;
    for (const QJsonValue &value : linesIn) {
        const QJsonObject entry = value.toObject();
        const QString medicineId = entry.value(QStringLiteral("medicine_id")).toString();
        const int quantity = entry.value(QStringLiteral("quantity")).toInt();
        if (medicineId.isEmpty() || quantity <= 0) {
            *error = QStringLiteral("delivery-bad-line:%1").arg(medicineId);
            return {};
        }
        QSqlQuery medicine(db);
        medicine.prepare(QStringLiteral("SELECT name_ar, price_piasters FROM medicines"
                                        " WHERE catalogue_id = ?"));
        medicine.addBindValue(medicineId);
        if (!medicine.exec() || !medicine.next()) {
            *error = QStringLiteral("delivery-unknown-medicine:%1").arg(medicineId);
            return {};
        }
        Line line;
        line.medicineId = medicineId;
        line.nameAr = medicine.value(0).toString();
        line.price = medicine.value(1).toInt();
        line.quantity = quantity;
        total += line.price * quantity;
        lines.append(line);
        medicine.finish();
    }

    // An order that has already posted its sale is a record of money the shop
    // has counted and stock that has left the shelf. Changing its lines or its
    // fee afterwards leaves the order saying one thing and the sale behind it
    // another, with nothing on the screen to show which is true - and the driver
    // is sent for a total the till never took. The way to change it is to move
    // it back out of delivered, which voids the sale, and then edit it.
    if (!orderId.isEmpty()) {
        const QJsonObject stored = deliveryDocument(db, orderId);
        if (!stored.isEmpty()) {
            const QString saleId = stored.value(QStringLiteral("sale_id")).toString();
            const QString storedStatus = stored.value(QStringLiteral("status")).toString();
            const bool counted = !saleId.isEmpty()
                                 || storedStatus == QLatin1String("delivered")
                                 || storedStatus == QLatin1String("returned");
            if (counted) {
                bool changed =
                    stored.value(QStringLiteral("fee_piasters")).toInt() != fee;
                const QJsonArray storedLines = stored.value(QStringLiteral("lines")).toArray();
                if (!changed)
                    changed = storedLines.size() != lines.size();
                for (int index = 0; !changed && index < storedLines.size(); ++index) {
                    const QJsonObject line = storedLines.at(index).toObject();
                    changed = line.value(QStringLiteral("medicine_id")).toString()
                                  != lines.at(index).medicineId
                              || line.value(QStringLiteral("quantity")).toInt()
                                     != lines.at(index).quantity
                              || line.value(QStringLiteral("unit_price_piasters")).toInt()
                                     != lines.at(index).price;
                }
                if (changed) {
                    *error = QStringLiteral("delivery-sale-posted:%1").arg(orderId);
                    return {};
                }
            }
        }
    }

    if (!db.transaction()) {
        *error = QStringLiteral("cannot-start-transaction");
        return {};
    }

    QString savedId = orderId;
    if (savedId.isEmpty()) {
        const QDateTime now = QDateTime::currentDateTime();
        const QString branch = QStringLiteral("main");
        QSqlQuery next(db);
        next.prepare(QStringLiteral("SELECT COALESCE(MAX(number), 0) + 1 FROM delivery_orders"
                                    " WHERE branch = ?"));
        next.addBindValue(branch);
        int number = 1;
        if (next.exec() && next.next())
            number = next.value(0).toInt();
        savedId = QStringLiteral("delivery-%1-%2").arg(branch).arg(number, 6, 10, QLatin1Char('0'));
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral(
            "INSERT INTO delivery_orders (order_id, branch, number, created_at, created_day,"
            " customer_name, phone, address, area, fee_piasters, status, driver, note,"
            " preparing_at, out_at, delivered_at, returned_at, total_piasters, sale_id)"
            " VALUES (?,?,?,?,?,?,?,?,?,?,'new',?,?,'','','','',?,'')"));
        insert.addBindValue(savedId);
        insert.addBindValue(branch);
        insert.addBindValue(number);
        insert.addBindValue(now.toString(Qt::ISODate));
        insert.addBindValue(now.date().toString(Qt::ISODate));
        insert.addBindValue(customerName);
        insert.addBindValue(phone);
        insert.addBindValue(address);
        insert.addBindValue(area);
        insert.addBindValue(fee);
        insert.addBindValue(driver);
        insert.addBindValue(note);
        insert.addBindValue(total);
        if (!insert.exec()) {
            *error = QStringLiteral("insert-delivery:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
    } else {
        if (deliveryDocument(db, savedId).isEmpty()) {
            *error = QStringLiteral("delivery-unknown:%1").arg(savedId);
            db.rollback();
            return {};
        }
        QSqlQuery update(db);
        update.prepare(QStringLiteral(
            "UPDATE delivery_orders SET customer_name = ?, phone = ?, address = ?, area = ?,"
            " fee_piasters = ?, driver = ?, note = ?, total_piasters = ? WHERE order_id = ?"));
        update.addBindValue(customerName);
        update.addBindValue(phone);
        update.addBindValue(address);
        update.addBindValue(area);
        update.addBindValue(fee);
        update.addBindValue(driver);
        update.addBindValue(note);
        update.addBindValue(total);
        update.addBindValue(savedId);
        if (!update.exec()) {
            *error = QStringLiteral("update-delivery:%1").arg(update.lastError().text());
            db.rollback();
            return {};
        }
        QSqlQuery clear(db);
        clear.prepare(QStringLiteral("DELETE FROM delivery_lines WHERE order_id = ?"));
        clear.addBindValue(savedId);
        if (!clear.exec()) {
            *error = QStringLiteral("clear-delivery-lines:%1").arg(clear.lastError().text());
            db.rollback();
            return {};
        }
    }

    for (int position = 0; position < lines.size(); ++position) {
        const Line &line = lines.at(position);
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral(
            "INSERT INTO delivery_lines (order_id, position, medicine_id, name_ar,"
            " unit_price_piasters, quantity, line_total_piasters) VALUES (?,?,?,?,?,?,?)"));
        insert.addBindValue(savedId);
        insert.addBindValue(position);
        insert.addBindValue(line.medicineId);
        insert.addBindValue(line.nameAr);
        insert.addBindValue(line.price);
        insert.addBindValue(line.quantity);
        insert.addBindValue(line.price * line.quantity);
        if (!insert.exec()) {
            *error = QStringLiteral("insert-delivery-line:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("commit-delivery");
        return {};
    }
    return deliveryDocument(db, savedId);
}

// The sale posting the till uses, forward-declared because the delivery answer
// below reaches it before its definition in this file.
QJsonObject postSale(QSqlDatabase &db, const QJsonArray &linesIn, const QString &branch,
                     const QJsonArray &paymentsIn, const QJsonObject &legacyPayment,
                     const QString &customerId, const QString &staffId, QString *error);
// A void is a document, not a deletion: it reverses a sale's stock and its
// money and keeps both in the record. The delivery path uses it when a
// delivery is undone, so the sale does not linger behind an order that no
// longer says it was delivered.
QJsonObject voidSale(QSqlDatabase &db, const QString &saleId, const QString &reasonCode,
                     const QString &reason, QString *error, bool ownTransaction = true);
// The posting itself, with the charges a sale carries: a delivery charge is a
// line of the sale that is not a medicine. postSale is this with no charges.
QJsonObject postSaleImpl(QSqlDatabase &db, const QJsonArray &linesIn,
                         const QJsonArray &chargesIn, const QString &branch,
                         const QJsonArray &paymentsIn, const QJsonObject &legacyPayment,
                         const QString &customerId, const QString &staffId,
                         const QString &deliveryOrderId, QString *error,
                         bool ownTransaction = true);

// Whether marking an order delivered posts the sale. It is one answer, and this
// is the one place it lives: today the program records the order and the till
// rings the sale up at the counter, so the stored answer is no and nothing is
// posted. When he says yes, this setting flips and the sale goes through
// postSale - the same function the till uses - so the invoice, the drawer and
// the day's takings read it without a page being rebuilt.
// A delivered order posts its sale unless the shop turned that off. On by
// default: the customer paid the driver at the door, so the money is the
// shop's and the day's takings are short by a whole order if it is not
// counted. A shop that has never answered the question gets the answer that
// keeps its books right.
bool deliveryPostsSale(QSqlDatabase &db)
{
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT value FROM shop_settings WHERE field = ?"));
    row.addBindValue(QStringLiteral("delivery_posts_sale"));
    if (!row.exec() || !row.next())
        return true;
    return row.value(0).toString() != QLatin1String("0");
}

// The sale a delivered order posts: its medicines, paid in full in cash at the
// door, through the till's own posting path, so the lines, the stock movements
// and the payments are the same records a counter sale writes. The fare is not
// on it: a sale line names a medicine, and the fare is not one - it stays on the
// order, where the program already records it. What the customer hands the
// driver is the order plus the fare, and how that fare is recorded is part of
// the same open answer, so this does not guess at it.
QJsonObject postDeliverySale(QSqlDatabase &db, const QJsonObject &order, QString *error)
{
    QJsonArray lines;
    for (const QJsonValue &value : order.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject line = value.toObject();
        QJsonObject item;
        item.insert(QStringLiteral("medicine_id"),
                    line.value(QStringLiteral("medicine_id")).toString());
        item.insert(QStringLiteral("quantity"), line.value(QStringLiteral("quantity")).toInt());
        lines.append(item);
    }
    if (lines.isEmpty()) {
        *error = QStringLiteral("delivery-no-lines");
        return {};
    }
    QJsonArray payments;
    QJsonObject cash;
    cash.insert(QStringLiteral("method"), QStringLiteral("cash"));
    payments.append(cash);
    // The fare, as its own line on the sale. The customer handed the driver the
    // order and the delivery together, so the slip says both and the day's
    // takings include both; a sale that left the fare off would show less money
    // taken than the shop actually took.
    QJsonArray charges;
    const int fee = order.value(QStringLiteral("fee_piasters")).toInt();
    if (fee > 0) {
        QJsonObject charge;
        charge.insert(QStringLiteral("name_ar"), QStringLiteral("التوصيل"));
        charge.insert(QStringLiteral("name_en"), QStringLiteral("Delivery charge"));
        charge.insert(QStringLiteral("amount_piasters"), fee);
        charges.append(charge);
    }
    QString branch = order.value(QStringLiteral("branch")).toString();
    if (branch.isEmpty())
        branch = QStringLiteral("main");
    return postSaleImpl(db, lines, charges, branch, payments, QJsonObject(), QString(), QString(),
                        order.value(QStringLiteral("order_id")).toString(), error, false);
}

// Moving an order along. Each state stamps its own time, so the day list can
// say when it left the shop and how long the driver took, and the driver's name
// is kept with the state that needed him.
QJsonObject moveDelivery(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString orderId = in.value(QStringLiteral("order_id")).toString();
    const QString status = deliveryStatusName(in.value(QStringLiteral("status")).toString());
    const QString driver = in.value(QStringLiteral("driver")).toString().trimmed();
    const QJsonObject before = deliveryDocument(db, orderId);
    if (before.isEmpty()) {
        *error = QStringLiteral("delivery-unknown:%1").arg(orderId);
        return {};
    }
    if (status.isEmpty()) {
        *error = QStringLiteral("delivery-bad-status:%1")
                     .arg(in.value(QStringLiteral("status")).toString());
        return {};
    }
    const QString beforeStatus = before.value(QStringLiteral("status")).toString();
    // The state the screen was showing when the person pressed. A move made
    // from a screen that has gone stale is refused rather than applied on top
    // of whatever happened since.
    const QString expected = in.value(QStringLiteral("expected_status")).toString().trimmed();
    if (!expected.isEmpty() && expected != beforeStatus) {
        *error = QStringLiteral("delivery-changed:%1").arg(orderId);
        return {};
    }
    const QString postedSale = before.value(QStringLiteral("sale_id")).toString();

    // Leaving delivered undoes the sale with the delivery. The driver came
    // back, the medicines are on the shelf and the money is back in the
    // customer's hand, so the day's takings must drop by exactly that sale and
    // the order must stop pointing at it.
    const bool leavingDelivered =
        beforeStatus == QLatin1String("delivered") && status != QLatin1String("delivered")
        && !postedSale.isEmpty();

    // A day that has been closed is a day the shop signed off. Undoing a sale
    // it counted would make the closed figures and the sales behind them
    // disagree, and the difference would look like a cashier who took it. The
    // move is refused, and the correction is a return or an expense against
    // today - something the shop does on purpose, not something that happens
    // because a status was dragged backwards.
    if (leavingDelivered) {
        QSqlQuery saleDay(db);
        saleDay.prepare(QStringLiteral("SELECT posted_day FROM sales WHERE sale_id = ?"));
        saleDay.addBindValue(postedSale);
        if (saleDay.exec() && saleDay.next()) {
            const QString day = saleDay.value(0).toString();
            QSqlQuery closed(db);
            closed.prepare(QStringLiteral("SELECT 1 FROM day_closures WHERE day = ?"));
            closed.addBindValue(day);
            if (closed.exec() && closed.next()) {
                *error = QStringLiteral("day-closed:%1").arg(day);
                return {};
            }
        }
    }

    if (!db.transaction()) {
        *error = QStringLiteral("cannot-start-transaction");
        return {};
    }

    if (leavingDelivered) {
        QString voidFailure;
        // Inside this transaction: the void and the order's status land
        // together, so a failure between them cannot leave a sale voided with
        // the order still delivered, or the order returned with its sale still
        // counted.
        if (voidSale(db, postedSale, QStringLiteral("delivery-undone"),
                     QStringLiteral("the delivery was undone"), &voidFailure, false)
                .isEmpty()) {
            db.rollback();
            *error = QStringLiteral("delivery-sale-not-voided:%1").arg(voidFailure);
            return {};
        }
    }

    QSqlQuery update(db);
    const QString stamp = deliveryStampField(status);
    QString sql = QStringLiteral("UPDATE delivery_orders SET status = ?");
    if (!stamp.isEmpty())
        sql += QStringLiteral(", %1 = ?").arg(stamp);
    if (!driver.isEmpty())
        sql += QStringLiteral(", driver = ?");
    if (leavingDelivered)
        sql += QStringLiteral(", sale_id = ''");
    // The state the order was read at, so a move made from a stale screen
    // cannot overwrite a newer one: two people looking at the same order, and
    // the second one to press is told the order moved rather than undoing the
    // first one's work.
    sql += QStringLiteral(" WHERE order_id = ? AND status = ?");
    update.prepare(sql);
    update.addBindValue(status);
    if (!stamp.isEmpty())
        update.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    if (!driver.isEmpty())
        update.addBindValue(driver);
    update.addBindValue(orderId);
    update.addBindValue(beforeStatus);
    if (!update.exec()) {
        db.rollback();
        *error = QStringLiteral("update-delivery-status:%1").arg(update.lastError().text());
        return {};
    }
    if (update.numRowsAffected() != 1) {
        db.rollback();
        *error = QStringLiteral("delivery-changed:%1").arg(orderId);
        return {};
    }

    // The order is delivered. Whether that also posts a sale is the shop's
    // answer, kept in one setting: when it is on, the sale is posted once, in
    // this same transaction, and the order carries its id from then on.
    if (status == QLatin1String("delivered") && postedSale.isEmpty() && deliveryPostsSale(db)) {
        QString saleFailure;
        const QJsonObject sale = postDeliverySale(db, deliveryDocument(db, orderId), &saleFailure);
        if (sale.isEmpty()) {
            // A sale the shelf cannot cover is not a reason to refuse the
            // delivery - the driver did come back and the customer has the
            // medicine - so the delivery stands. But it stands on the record,
            // with the reason on the order and the order counted among the
            // deliveries that owe the till a sale: a shop whose day is short by
            // a whole order has to be able to see which order it was.
            db.rollback();
            if (!db.transaction()) {
                *error = QStringLiteral("cannot-start-transaction");
                return {};
            }
            QSqlQuery markDelivered(db);
            markDelivered.prepare(QStringLiteral(
                "UPDATE delivery_orders SET status = ?, delivered_at = ?, sale_error = ?"
                " WHERE order_id = ? AND status = ?"));
            markDelivered.addBindValue(status);
            markDelivered.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
            markDelivered.addBindValue(saleFailure);
            markDelivered.addBindValue(orderId);
            markDelivered.addBindValue(beforeStatus);
            if (!markDelivered.exec() || markDelivered.numRowsAffected() != 1) {
                db.rollback();
                *error = QStringLiteral("update-delivery-status:%1")
                             .arg(markDelivered.lastError().text());
                return {};
            }
            if (!db.commit()) {
                *error = QStringLiteral("commit:%1").arg(db.lastError().text());
                db.rollback();
                return {};
            }
            logLine(QStringLiteral("delivery %1 delivered, no sale posted: %2")
                        .arg(orderId, saleFailure));
            QJsonObject order = deliveryDocument(db, orderId);
            order.insert(QStringLiteral("sale_error"), saleFailure);
            return order;
        }
    }

    if (!db.commit()) {
        *error = QStringLiteral("commit:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }
    return deliveryDocument(db, orderId);
}

QJsonArray findDeliveries(QSqlDatabase &db, const QString &from, const QString &to,
                          const QString &status, const QString &query, int limit, QString *error)
{
    QJsonArray rows;
    QString sql = QStringLiteral(
        "SELECT order_id, number, created_at, customer_name, phone, area, address,"
        " total_piasters, fee_piasters, status, driver, out_at, delivered_at,"
        " sale_id, sale_error FROM delivery_orders WHERE created_day >= ? AND created_day <= ?");
    if (!status.isEmpty())
        sql += QStringLiteral(" AND status = ?");
    if (!query.trimmed().isEmpty())
        sql += QStringLiteral(" AND (customer_name LIKE ? OR phone LIKE ? OR area LIKE ?)");
    sql += QStringLiteral(" ORDER BY number DESC LIMIT ?");
    QSqlQuery statement(db);
    statement.prepare(sql);
    statement.addBindValue(from);
    statement.addBindValue(to);
    if (!status.isEmpty())
        statement.addBindValue(status);
    if (!query.trimmed().isEmpty()) {
        const QString like = QStringLiteral("%") + query.trimmed() + QStringLiteral("%");
        statement.addBindValue(like);
        statement.addBindValue(like);
        statement.addBindValue(like);
    }
    statement.addBindValue(limit > 0 ? limit : 200);
    if (!statement.exec()) {
        *error = statement.lastError().text();
        return rows;
    }
    while (statement.next()) {
        QJsonObject row;
        row.insert(QStringLiteral("order_id"), statement.value(0).toString());
        row.insert(QStringLiteral("number"), statement.value(1).toInt());
        row.insert(QStringLiteral("created_at"), statement.value(2).toString());
        row.insert(QStringLiteral("customer_name"), statement.value(3).toString());
        row.insert(QStringLiteral("phone"), statement.value(4).toString());
        row.insert(QStringLiteral("area"), statement.value(5).toString());
        row.insert(QStringLiteral("address"), statement.value(6).toString());
        row.insert(QStringLiteral("total_piasters"), statement.value(7).toInt());
        row.insert(QStringLiteral("fee_piasters"), statement.value(8).toInt());
        row.insert(QStringLiteral("status"), statement.value(9).toString());
        row.insert(QStringLiteral("driver"), statement.value(10).toString());
        row.insert(QStringLiteral("out_at"), statement.value(11).toString());
        row.insert(QStringLiteral("delivered_at"), statement.value(12).toString());
        row.insert(QStringLiteral("sale_id"), statement.value(13).toString());
        row.insert(QStringLiteral("sale_error"), statement.value(14).toString());
        rows.append(row);
    }
    return rows;
}

// What the day's deliveries add up to: how many are still owed to a customer,
// how many went out, and the fees collected with them. The fees are the shop's
// own figure from Settings, and an order that carries none adds nothing.
QJsonObject deliverySummary(QSqlDatabase &db, const QString &day, QString *error)
{
    QJsonObject summary;
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT status, COUNT(*), COALESCE(SUM(total_piasters), 0),"
        " COALESCE(SUM(fee_piasters), 0) FROM delivery_orders WHERE created_day = ?"
        " GROUP BY status"));
    query.addBindValue(day);
    QJsonObject byStatus;
    int orders = 0;
    int fees = 0;
    int feesCollected = 0;
    int value = 0;
    if (query.exec()) {
        while (query.next()) {
            const QString state = query.value(0).toString();
            QJsonObject bucket;
            bucket.insert(QStringLiteral("orders"), query.value(1).toInt());
            bucket.insert(QStringLiteral("value_piasters"), query.value(2).toInt());
            bucket.insert(QStringLiteral("fee_piasters"), query.value(3).toInt());
            byStatus.insert(state, bucket);
            orders += query.value(1).toInt();
            value += query.value(2).toInt();
            fees += query.value(3).toInt();
            // A fare is money in the drawer only once the driver came back with
            // it. An order still being prepared carries a fare on paper, and a
            // day that counted it would show cash nobody has yet.
            if (state == QLatin1String("delivered"))
                feesCollected += query.value(3).toInt();
        }
    } else if (error->isEmpty()) {
        *error = query.lastError().text();
    }
    summary.insert(QStringLiteral("day"), day);
    summary.insert(QStringLiteral("orders"), orders);
    summary.insert(QStringLiteral("value_piasters"), value);
    summary.insert(QStringLiteral("fee_piasters"), fees);
    summary.insert(QStringLiteral("fees_collected_piasters"), feesCollected);
    summary.insert(QStringLiteral("by_status"), byStatus);
    // Orders the shop delivered whose sale did not post. The day's takings are
    // short by these, and a figure that is short with nothing to explain it
    // reads as a cashier who took the difference. The count goes with the day's
    // deliveries so a screen can name it.
    {
        QSqlQuery unposted(db);
        unposted.prepare(QStringLiteral(
            "SELECT COUNT(*), COALESCE(SUM(total_piasters + fee_piasters), 0)"
            " FROM delivery_orders WHERE created_day = ? AND status = 'delivered'"
            " AND sale_id = '' AND sale_error != ''"));
        unposted.addBindValue(day);
        if (unposted.exec() && unposted.next()) {
            summary.insert(QStringLiteral("unposted_orders"), unposted.value(0).toInt());
            summary.insert(QStringLiteral("unposted_piasters"), unposted.value(1).toInt());
        }
    }
    return summary;
}

QJsonObject supplierDocument(QSqlDatabase &db, const QString &supplierId)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT supplier_id, name, phone, address, terms, credit_days,"
        " opening_balance_piasters, notes, created_at, updated_at"
        " FROM suppliers WHERE supplier_id = ?"));
    query.addBindValue(supplierId);
    if (!query.exec() || !query.next())
        return {};
    QJsonObject supplier;
    supplier.insert(QStringLiteral("supplier_id"), query.value(0).toString());
    supplier.insert(QStringLiteral("name"), query.value(1).toString());
    supplier.insert(QStringLiteral("phone"), query.value(2).toString());
    supplier.insert(QStringLiteral("address"), query.value(3).toString());
    supplier.insert(QStringLiteral("terms"), query.value(4).toString());
    supplier.insert(QStringLiteral("credit_days"), query.value(5).toInt());
    supplier.insert(QStringLiteral("opening_balance_piasters"), query.value(6).toInt());
    supplier.insert(QStringLiteral("notes"), query.value(7).toString());
    supplier.insert(QStringLiteral("created_at"), query.value(8).toString());
    supplier.insert(QStringLiteral("updated_at"), query.value(9).toString());
    QSqlQuery totals(db);
    totals.prepare(QStringLiteral(
        "SELECT COUNT(*), COALESCE(SUM(total_piasters), 0),"
        " COALESCE(MAX(received_at), ''),"
        " COALESCE(SUM(total_piasters - paid_piasters), 0)"
        " FROM purchase_orders WHERE supplier_id = ? AND status = 'received'"));
    totals.addBindValue(supplierId);
    if (totals.exec() && totals.next()) {
        const int purchased = totals.value(1).toInt();
        supplier.insert(QStringLiteral("purchase_count"), totals.value(0).toInt());
        supplier.insert(QStringLiteral("purchased_piasters"), purchased);
        supplier.insert(QStringLiteral("last_purchase_at"), totals.value(2).toString());
        // What the pharmacy owes is what it has not paid: the opening balance
        // recorded on the day the book started, plus the part of every received
        // order that was left on account. An order paid at the counter adds
        // nothing to it, however large it was.
        supplier.insert(QStringLiteral("unpaid_piasters"), totals.value(3).toInt());
        // What is owed is the opening balance plus the unpaid orders, less the
        // returns valued against them and less what has been paid since.
        QString accountError;
        const SupplierAccount account = supplierAccount(db, supplierId, &accountError);
        if (account.ok) {
            supplier.insert(QStringLiteral("owed_piasters"), account.balance());
            supplier.insert(QStringLiteral("returned_piasters"), account.returned);
            supplier.insert(QStringLiteral("paid_since_piasters"), account.paid);
            supplier.insert(QStringLiteral("refunded_piasters"), account.refunded);
            // Orders received with a line nobody has priced. Their total is not
            // a total, so they are outside the figure above; the page names
            // them rather than letting the debt look settled.
            supplier.insert(QStringLiteral("provisional_orders"), account.provisional);
        } else {
            // Not zero: nothing. The page says the balance could not be read
            // rather than telling him a supplier is square when nobody knows.
            supplier.insert(QStringLiteral("owed_piasters"), QJsonValue());
            supplier.insert(QStringLiteral("balance_error"), accountError);
        }
    }
    return supplier;
}

// Saving a supplier creates one or updates one. The name is what the shop will
// look for, so it is required; the phone is not unique because one wholesaler's
// salesman can carry two companies' books, and refusing the second would send
// the pharmacist to invent a number to get past the form.
QJsonObject saveSupplier(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QString supplierId = in.value(QStringLiteral("supplier_id")).toString();
    auto text = [&in](const char *key) {
        const QString value = in.value(QLatin1String(key)).toString().trimmed();
        return value.isNull() ? QString(QLatin1String("")) : value;
    };
    const QString name = text("name");
    const QString phone = text("phone");
    const QString address = text("address");
    const QString notes = text("notes");
    QString terms = text("terms");
    if (terms.isEmpty())
        terms = QStringLiteral("cash");
    int creditDays = in.value(QStringLiteral("credit_days")).toInt();
    const int opening = in.value(QStringLiteral("opening_balance_piasters")).toInt();
    if (name.isEmpty()) {
        *error = QStringLiteral("supplier-name-required");
        return {};
    }
    if (name.size() > 120 || phone.size() > 40 || address.size() > 400 || notes.size() > 400) {
        *error = QStringLiteral("supplier-field-too-long");
        return {};
    }
    if (terms != QLatin1String("cash") && terms != QLatin1String("credit")) {
        *error = QStringLiteral("supplier-terms-unknown:%1").arg(terms);
        return {};
    }
    if (terms == QLatin1String("cash"))
        creditDays = 0;
    if (creditDays < 0 || creditDays > 365) {
        *error = QStringLiteral("supplier-credit-days-out-of-range:%1").arg(creditDays);
        return {};
    }
    if (terms == QLatin1String("credit") && creditDays == 0) {
        *error = QStringLiteral("supplier-credit-days-required");
        return {};
    }
    if (opening < 0) {
        *error = QStringLiteral("supplier-opening-negative");
        return {};
    }
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QString savedId = supplierId;
    if (supplierId.isEmpty()) {
        savedId = QStringLiteral("supp-%1")
                      .arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO suppliers (supplier_id, name, phone, address,"
                                      " terms, credit_days, opening_balance_piasters, notes,"
                                      " created_at, updated_at) VALUES (?,?,?,?,?,?,?,?,?,?)"));
        insert.addBindValue(savedId);
        insert.addBindValue(name);
        insert.addBindValue(phone);
        insert.addBindValue(address);
        insert.addBindValue(terms);
        insert.addBindValue(creditDays);
        insert.addBindValue(opening);
        insert.addBindValue(notes);
        insert.addBindValue(now);
        insert.addBindValue(now);
        if (!insert.exec()) {
            *error = QStringLiteral("insert-supplier:%1").arg(insert.lastError().text());
            return {};
        }
    } else {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE suppliers SET name = ?, phone = ?, address = ?,"
                                      " terms = ?, credit_days = ?, opening_balance_piasters = ?,"
                                      " notes = ?, updated_at = ? WHERE supplier_id = ?"));
        update.addBindValue(name);
        update.addBindValue(phone);
        update.addBindValue(address);
        update.addBindValue(terms);
        update.addBindValue(creditDays);
        update.addBindValue(opening);
        update.addBindValue(notes);
        update.addBindValue(now);
        update.addBindValue(savedId);
        if (!update.exec()) {
            *error = QStringLiteral("update-supplier:%1").arg(update.lastError().text());
            return {};
        }
        if (update.numRowsAffected() == 0) {
            *error = QStringLiteral("unknown-supplier:%1").arg(savedId);
            return {};
        }
    }
    return supplierDocument(db, savedId);
}

QJsonArray findSuppliers(QSqlDatabase &db, const QString &query, int limit, QString *error)
{
    QJsonArray out;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT s.supplier_id, s.name, s.phone, s.address, s.terms, s.credit_days,"
        " s.opening_balance_piasters, s.notes,"
        " (SELECT COUNT(*) FROM purchase_orders p"
        "  WHERE p.supplier_id = s.supplier_id AND p.status = 'received'),"
        " (SELECT COALESCE(SUM(p.total_piasters), 0) FROM purchase_orders p"
        "  WHERE p.supplier_id = s.supplier_id AND p.status = 'received'),"
        " (SELECT COALESCE(SUM(p.total_piasters - p.paid_piasters), 0)"
        "  FROM purchase_orders p"
        "  WHERE p.supplier_id = s.supplier_id AND p.status = 'received')"
        " FROM suppliers s"
        " WHERE (? = '' OR s.name LIKE ? OR s.phone LIKE ?)"
        " ORDER BY s.name COLLATE NOCASE"
        " LIMIT ?"));
    const QString trimmed = query.trimmed();
    rows.addBindValue(trimmed);
    rows.addBindValue(QStringLiteral("%%%1%%").arg(trimmed));
    rows.addBindValue(QStringLiteral("%%%1%%").arg(trimmed));
    rows.addBindValue(limit);
    if (!rows.exec()) {
        *error = QStringLiteral("supplier-list:%1").arg(rows.lastError().text());
        return out;
    }
    while (rows.next()) {
        QJsonObject supplier;
        supplier.insert(QStringLiteral("supplier_id"), rows.value(0).toString());
        supplier.insert(QStringLiteral("name"), rows.value(1).toString());
        supplier.insert(QStringLiteral("phone"), rows.value(2).toString());
        supplier.insert(QStringLiteral("address"), rows.value(3).toString());
        supplier.insert(QStringLiteral("terms"), rows.value(4).toString());
        supplier.insert(QStringLiteral("credit_days"), rows.value(5).toInt());
        const int opening = rows.value(6).toInt();
        const int purchased = rows.value(9).toInt();
        const int unpaid = rows.value(10).toInt();
        supplier.insert(QStringLiteral("opening_balance_piasters"), opening);
        supplier.insert(QStringLiteral("notes"), rows.value(7).toString());
        supplier.insert(QStringLiteral("purchase_count"), rows.value(8).toInt());
        supplier.insert(QStringLiteral("purchased_piasters"), purchased);
        supplier.insert(QStringLiteral("unpaid_piasters"), unpaid);
        // The list and the supplier's own page have to agree, so both ask the
        // same question: opening, plus unpaid orders, less returns and payments.
        QString accountError;
        const SupplierAccount account = supplierAccount(db, rows.value(0).toString(), &accountError);
        if (account.ok) {
            supplier.insert(QStringLiteral("owed_piasters"), account.balance());
            supplier.insert(QStringLiteral("provisional_orders"), account.provisional);
        } else {
            supplier.insert(QStringLiteral("owed_piasters"), QJsonValue());
            supplier.insert(QStringLiteral("balance_error"), accountError);
        }
        out.append(supplier);
    }
    return out;
}

// The shop's own details, as the receipt header and the Settings screen see
// them. One list of field names, so a screen and a slip cannot disagree about
// which fields exist, and every field is answered even when it was never
// filled: an empty string means "print nothing here".
// The shop's own details, plus the cash that was in the drawer before the
// program started keeping records. That last one is money, stored as piastres
// in a text field like the rest, and it is what makes the running cash figure
// mean something on the first morning rather than starting from zero.
const char *const kShopFields[] = {"shop_name",  "address", "phone",
                                   "licence_number", "tax_number", "pharmacist_name",
                                   "pharmacist_syndicate", "opening_cash_piasters",
                                   "delivery_fee_piasters", "delivery_areas", "staff_sign_in_required",
                                   "delivery_posts_sale", "support_contact"};
constexpr int kShopFieldCount = static_cast<int>(sizeof(kShopFields) / sizeof(kShopFields[0]));

QJsonObject shopSettingsDocument(QSqlDatabase &db)
{
    QJsonObject settings;
    for (int i = 0; i < kShopFieldCount; ++i)
        settings.insert(QLatin1String(kShopFields[i]), QString(QLatin1String("")));
    QSqlQuery rows(db);
    if (rows.exec(QStringLiteral("SELECT field, value FROM shop_settings"))) {
        while (rows.next()) {
            const QString field = rows.value(0).toString();
            if (settings.contains(field))
                settings.insert(field, rows.value(1).toString());
        }
    }
    return settings;
}

// Saving the shop's details writes only the fields the request names, so a
// screen that shows one field cannot blank the six it does not show. A field
// sent empty is deleted rather than stored as an empty string: a shop that
// clears its phone number gets a receipt with no phone line on it, not a label
// with nothing after it.
QJsonObject saveShopSettings(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    for (int i = 0; i < kShopFieldCount; ++i) {
        const QString field = QLatin1String(kShopFields[i]);
        if (!in.contains(field))
            continue;
        const QString value = in.value(field).toString().trimmed();
        if (value.size() > 200) {
            *error = QStringLiteral("settings-field-too-long:%1").arg(field);
            return {};
        }
        if (field == QLatin1String("staff_sign_in_required")
            && value != QLatin1String("0") && value != QLatin1String("1")) {
            *error = QStringLiteral("settings-bad-staff-sign-in");
            return {};
        }
        if (field == QLatin1String("delivery_posts_sale")
            && value != QLatin1String("0") && value != QLatin1String("1")) {
            *error = QStringLiteral("settings-bad-delivery-sale");
            return {};
        }
        if (field == QLatin1String("opening_cash_piasters") && !value.isEmpty()) {
            bool ok = false;
            const qlonglong piasters = value.toLongLong(&ok);
            if (!ok || piasters < 0 || piasters > 1000000000000LL) {
                *error = QStringLiteral("settings-bad-opening-cash:%1").arg(value);
                return {};
            }
        }
    }
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (!db.transaction()) {
        *error = QStringLiteral("settings-transaction:%1").arg(db.lastError().text());
        return {};
    }
    for (int i = 0; i < kShopFieldCount; ++i) {
        const QString field = QLatin1String(kShopFields[i]);
        if (!in.contains(field))
            continue;
        const QString value = in.value(field).toString().trimmed();
        if (value.isEmpty()) {
            QSqlQuery remove(db);
            remove.prepare(QStringLiteral("DELETE FROM shop_settings WHERE field = ?"));
            remove.addBindValue(field);
            if (!remove.exec()) {
                db.rollback();
                *error = QStringLiteral("clear-settings:%1").arg(remove.lastError().text());
                return {};
            }
            continue;
        }
        QSqlQuery write(db);
        write.prepare(QStringLiteral("INSERT INTO shop_settings (field, value, updated_at)"
                                     " VALUES (?,?,?)"
                                     " ON CONFLICT(field) DO UPDATE SET value = excluded.value,"
                                     " updated_at = excluded.updated_at"));
        write.addBindValue(field);
        write.addBindValue(value);
        write.addBindValue(now);
        if (!write.exec()) {
            db.rollback();
            *error = QStringLiteral("save-settings:%1").arg(write.lastError().text());
            return {};
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("settings-commit:%1").arg(db.lastError().text());
        return {};
    }
    return shopSettingsDocument(db);
}

// The people who work the till.
//
// The role decides what a screen offers, the PIN decides who is at the till,
// and the sale records which account posted it. Nothing here reads a PIN back:
// a hash is compared with a hash.

const char *const kStaffRoles[] = {"owner", "pharmacist", "assistant"};
constexpr int kStaffRoleCount = 3;

bool knownStaffRole(const QString &role)
{
    for (int i = 0; i < kStaffRoleCount; ++i)
        if (role == QLatin1String(kStaffRoles[i]))
            return true;
    return false;
}

QString pinDigest(const QString &salt, const QString &pin)
{
    return QStringLiteral("pbkdf2:") + QString::fromLatin1(
        QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, pin.toUtf8(),
                                           salt.toUtf8(), 100000, 32).toHex());
}

QString newPinSalt()
{
    return QUuid::createUuid().toString(QUuid::Id128).left(24);
}

// A PIN is four to eight digits. Anything else is a typo, and a typo here is a
// door left open.
bool wellFormedPin(const QString &pin)
{
    if (pin.size() < 4 || pin.size() > 8)
        return false;
    for (const QChar c : pin)
        if (!c.isDigit())
            return false;
    return true;
}

QJsonObject staffFromRow(const QSqlQuery &row)
{
    QJsonObject staff;
    staff.insert(QStringLiteral("staff_id"), row.value(0).toString());
    staff.insert(QStringLiteral("name"), row.value(1).toString());
    staff.insert(QStringLiteral("phone"), row.value(2).toString());
    staff.insert(QStringLiteral("role"), row.value(3).toString());
    staff.insert(QStringLiteral("active"), row.value(4).toInt() != 0);
    staff.insert(QStringLiteral("created_at"), row.value(5).toString());
    staff.insert(QStringLiteral("last_seen_at"), row.value(6).toString());
    staff.insert(QStringLiteral("has_pin"), !row.value(7).toString().isEmpty());
    return staff;
}

QString currentStaffId(QSqlDatabase &db)
{
    if (g_signedInStaff.isEmpty())
        return QStringLiteral("");
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT staff_id FROM staff WHERE staff_id = ? AND active = 1"));
    row.addBindValue(g_signedInStaff);
    if (row.exec() && row.next())
        return g_signedInStaff;
    g_signedInStaff.clear();
    return QStringLiteral("");
}

bool hasStaff(QSqlDatabase &db)
{
    QSqlQuery query(db);
    // The first account must be owner; a failed check cannot reset setup mode.
    return !query.exec(QStringLiteral("SELECT 1 FROM staff LIMIT 1")) || query.next();
}

bool staffSignInRequired(QSqlDatabase &db)
{
    if (!hasStaff(db))
        return false;
    QSqlQuery row(db);
    return !row.exec(QStringLiteral("SELECT value FROM shop_settings WHERE field = 'staff_sign_in_required'"))
           || !row.next() || row.value(0).toString() != QLatin1String("0");
}

QJsonObject staffDocument(QSqlDatabase &db, const QString &staffId)
{
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT staff_id, name, phone, role, active, created_at,"
                               " last_seen_at, pin_hash FROM staff WHERE staff_id = ?"));
    row.addBindValue(staffId);
    if (!row.exec() || !row.next())
        return {};
    return staffFromRow(row);
}

QJsonArray listStaff(QSqlDatabase &db, QString *error)
{
    QJsonArray staff;
    QSqlQuery rows(db);
    if (!rows.exec(QStringLiteral("SELECT staff_id, name, phone, role, active, created_at,"
                                  " last_seen_at, pin_hash FROM staff"
                                  " ORDER BY CASE role WHEN 'owner' THEN 0 WHEN 'pharmacist'"
                                  " THEN 1 ELSE 2 END, name"))) {
        *error = rows.lastError().text();
        return staff;
    }
    while (rows.next())
        staff.append(staffFromRow(rows));
    return staff;
}

QJsonObject saveStaff(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    auto textField = [&in](const char *name) {
        QString value = in.value(QLatin1String(name)).toString().trimmed();
        if (value.isNull())
            value = QStringLiteral("");
        return value;
    };
    const QString staffId = textField("staff_id");
    const QString name = textField("name");
    const QString phone = textField("phone");
    const QString role = textField("role").isEmpty() ? QStringLiteral("assistant") : textField("role");
    const QString pin = in.value(QStringLiteral("pin")).toString().trimmed();
    const bool active = in.contains(QStringLiteral("active"))
                            ? in.value(QStringLiteral("active")).toBool()
                            : true;
    if (!hasStaff(db) && (!staffId.isEmpty() || role != QLatin1String("owner") || !active)) {
        *error = QStringLiteral("staff-first-owner");
        return {};
    }
    if (name.isEmpty()) {
        *error = QStringLiteral("staff-name-required");
        return {};
    }
    if (name.size() > 80) {
        *error = QStringLiteral("staff-name-too-long");
        return {};
    }
    if (!knownStaffRole(role)) {
        *error = QStringLiteral("staff-unknown-role:%1").arg(role);
        return {};
    }
    if (!pin.isEmpty() && !wellFormedPin(pin)) {
        *error = QStringLiteral("staff-bad-pin");
        return {};
    }
    if (staffId.isEmpty() && pin.isEmpty()) {
        *error = QStringLiteral("staff-pin-required");
        return {};
    }
    {
        QSqlQuery clash(db);
        clash.prepare(QStringLiteral("SELECT staff_id FROM staff WHERE name = ? AND staff_id <> ?"));
        clash.addBindValue(name);
        clash.addBindValue(staffId);
        if (clash.exec() && clash.next()) {
            *error = QStringLiteral("staff-name-taken:%1").arg(name);
            return {};
        }
    }
    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (!db.transaction()) {
        *error = QStringLiteral("staff-transaction:%1").arg(db.lastError().text());
        return {};
    }
    QString id = staffId;
    if (id.isEmpty()) {
        id = QStringLiteral("staff-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
        const QString salt = newPinSalt();
        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT INTO staff (staff_id, name, phone, role, pin_hash,"
                                      " pin_salt, active, created_at, last_seen_at)"
                                      " VALUES (?,?,?,?,?,?,?,?,'')"));
        insert.addBindValue(id);
        insert.addBindValue(name);
        insert.addBindValue(phone);
        insert.addBindValue(role);
        insert.addBindValue(pinDigest(salt, pin));
        insert.addBindValue(salt);
        insert.addBindValue(active ? 1 : 0);
        insert.addBindValue(now);
        if (!insert.exec()) {
            *error = QStringLiteral("insert-staff:%1").arg(insert.lastError().text());
            db.rollback();
            return {};
        }
    } else {
        if (staffDocument(db, id).isEmpty()) {
            *error = QStringLiteral("staff-unknown:%1").arg(id);
            db.rollback();
            return {};
        }
        QSqlQuery update(db);
        if (pin.isEmpty()) {
            update.prepare(QStringLiteral("UPDATE staff SET name = ?, phone = ?, role = ?,"
                                          " active = ? WHERE staff_id = ?"));
            update.addBindValue(name);
            update.addBindValue(phone);
            update.addBindValue(role);
            update.addBindValue(active ? 1 : 0);
            update.addBindValue(id);
        } else {
            const QString salt = newPinSalt();
            update.prepare(QStringLiteral("UPDATE staff SET name = ?, phone = ?, role = ?,"
                                          " active = ?, pin_hash = ?, pin_salt = ?"
                                          " WHERE staff_id = ?"));
            update.addBindValue(name);
            update.addBindValue(phone);
            update.addBindValue(role);
            update.addBindValue(active ? 1 : 0);
            update.addBindValue(pinDigest(salt, pin));
            update.addBindValue(salt);
            update.addBindValue(id);
        }
        if (!update.exec()) {
            *error = QStringLiteral("update-staff:%1").arg(update.lastError().text());
            db.rollback();
            return {};
        }
    }
    // A shop with no owner has nobody who can open the staff list again. The
    // last owner cannot be demoted or turned off.
    {
        QSqlQuery owners(db);
        if (owners.exec(QStringLiteral("SELECT COUNT(*) FROM staff WHERE role = 'owner' AND active = 1"))
            && owners.next() && owners.value(0).toInt() == 0) {
            *error = QStringLiteral("staff-last-owner");
            db.rollback();
            return {};
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("staff-commit:%1").arg(db.lastError().text());
        return {};
    }
    return staffDocument(db, id);
}

QJsonObject removeStaff(QSqlDatabase &db, const QString &staffId, QString *error)
{
    const QJsonObject staff = staffDocument(db, staffId);
    if (staff.isEmpty()) {
        *error = QStringLiteral("staff-unknown:%1").arg(staffId);
        return {};
    }
    if (staff.value(QStringLiteral("role")).toString() == QLatin1String("owner")
        && staff.value(QStringLiteral("active")).toBool()) {
        QSqlQuery owners(db);
        if (owners.exec(QStringLiteral("SELECT COUNT(*) FROM staff WHERE role = 'owner' AND active = 1"))
            && owners.next() && owners.value(0).toInt() <= 1) {
            *error = QStringLiteral("staff-last-owner");
            return {};
        }
    }
    if (!db.transaction()) {
        *error = QStringLiteral("staff-transaction:%1").arg(db.lastError().text());
        return {};
    }
    QSqlQuery remove(db);
    // Keep the account so the sales it posted still have a name.
    remove.prepare(QStringLiteral("UPDATE staff SET active = 0 WHERE staff_id = ?"));
    remove.addBindValue(staffId);
    if (!remove.exec()) {
        *error = QStringLiteral("delete-staff:%1").arg(remove.lastError().text());
        db.rollback();
        return {};
    }
    if (!db.commit()) {
        *error = QStringLiteral("staff-commit:%1").arg(db.lastError().text());
        return {};
    }
    // The till does not stay signed in as someone who no longer exists.
    if (currentStaffId(db) == staffId)
        g_signedInStaff.clear();
    return staff;
}

// Signing in: the account has to be active and the PIN has to hash to what is
// stored. An account with no PIN at all cannot be signed in - that is a record
// half filled in, not a door.
QJsonObject signInStaff(QSqlDatabase &db, const QString &staffId, const QString &pin, QString *error)
{
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT pin_hash, pin_salt, active FROM staff WHERE staff_id = ?"));
    row.addBindValue(staffId);
    if (!row.exec() || !row.next()) {
        *error = QStringLiteral("staff-unknown:%1").arg(staffId);
        return {};
    }
    if (row.value(2).toInt() == 0) {
        *error = QStringLiteral("staff-inactive");
        return {};
    }
    const QString stored = row.value(0).toString();
    const QString salt = row.value(1).toString();
    if (stored.isEmpty() || salt.isEmpty()) {
        *error = QStringLiteral("staff-no-pin");
        return {};
    }
    struct Attempts { int failures = 0; qint64 unlockAt = 0; };
    static QHash<QString, Attempts> attempts;
    auto &retry = attempts[staffId];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (retry.unlockAt > now) {
        *error = QStringLiteral("staff-pin-wait");
        return {};
    }
    if (retry.unlockAt != 0)
        retry = Attempts{};
    const QByteArray given = stored.startsWith(QLatin1String("pbkdf2:"))
        ? pinDigest(salt, pin).toUtf8()
        : QCryptographicHash::hash((salt + pin).toUtf8(), QCryptographicHash::Sha256).toHex();
    const QByteArray wanted = stored.toUtf8();
    unsigned char diff = given.size() == wanted.size() ? 0 : 1;
    for (int i = 0; i < qMin(given.size(), wanted.size()); ++i)
        diff |= static_cast<unsigned char>(given.at(i) ^ wanted.at(i));
    if (diff != 0) {
        if (++retry.failures >= 5)
            retry.unlockAt = now + 15000;
        *error = QStringLiteral("staff-wrong-pin");
        return {};
    }
    attempts.remove(staffId);
    if (!stored.startsWith(QLatin1String("pbkdf2:"))) {
        const QString newSalt = newPinSalt();
        QSqlQuery upgrade(db);
        upgrade.prepare(QStringLiteral("UPDATE staff SET pin_hash = ?, pin_salt = ? WHERE staff_id = ?"));
        upgrade.addBindValue(pinDigest(newSalt, pin));
        upgrade.addBindValue(newSalt);
        upgrade.addBindValue(staffId);
        if (!upgrade.exec()) {
            *error = QStringLiteral("staff-pin-upgrade");
            return {};
        }
    }
    g_signedInStaff = staffId;
    QSqlQuery seen(db);
    seen.prepare(QStringLiteral("UPDATE staff SET last_seen_at = ? WHERE staff_id = ?"));
    seen.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    seen.addBindValue(staffId);
    seen.exec();
    return staffDocument(db, staffId);
}

QJsonObject currentStaffDocument(QSqlDatabase &db)
{
    const QString id = currentStaffId(db);
    if (id.isEmpty())
        return {};
    return staffDocument(db, id);
}

QJsonObject rolePagesDocument(QSqlDatabase &db)
{
    QJsonObject document;
    QJsonArray pages;
    for (const char *page : {"overview", "selling", "products", "stock", "customers", "finance",
                             "reports", "purchasing", "suppliers", "delivery", "employees",
                             "printing", "settings"})
        pages.append(QString::fromLatin1(page));
    document.insert(QStringLiteral("pages"), pages);
    QJsonObject roles;
    for (int i = 0; i < kStaffRoleCount; ++i)
        roles.insert(QLatin1String(kStaffRoles[i]), QJsonArray());
    QSqlQuery rows(db);
    if (rows.exec(QStringLiteral("SELECT role, page, allowed FROM role_pages"
                                 " ORDER BY role, page"))) {
        while (rows.next()) {
            const QString role = rows.value(0).toString();
            if (!roles.contains(role) || rows.value(2).toInt() == 0)
                continue;
            QJsonArray allowed = roles.value(role).toArray();
            allowed.append(rows.value(1).toString());
            roles.insert(role, allowed);
        }
    }
    document.insert(QStringLiteral("roles"), roles);
    document.insert(QStringLiteral("configured"), hasStaff(db));
    document.insert(QStringLiteral("sign_in_required"), staffSignInRequired(db));
    return document;
}

QJsonObject saveRolePages(QSqlDatabase &db, const QJsonObject &in, QString *error)
{
    const QJsonObject roles = in.value(QStringLiteral("roles")).toObject();
    if (!db.transaction()) {
        *error = QStringLiteral("roles-transaction:%1").arg(db.lastError().text());
        return {};
    }
    for (auto it = roles.constBegin(); it != roles.constEnd(); ++it) {
        const QString role = it.key();
        if (!knownStaffRole(role))
            continue;
        QStringList wanted;
        for (const QJsonValue &value : it.value().toArray())
            wanted << value.toString();
        // The owner keeps every page whatever the screen sends: a shop that
        // closes the staff list to its owner cannot open it again.
        for (const char *page : {"overview", "selling", "products", "stock", "customers",
                                 "finance", "reports", "purchasing", "suppliers", "delivery",
                                 "employees", "printing", "settings"}) {
            const QString pageId = QString::fromLatin1(page);
            const bool allowed = role == QLatin1String("owner")
                                 || (pageId != QLatin1String("employees") && wanted.contains(pageId));
            QSqlQuery row(db);
            row.prepare(QStringLiteral("INSERT OR REPLACE INTO role_pages(role, page, allowed)"
                                       " VALUES (?,?,?)"));
            row.addBindValue(role);
            row.addBindValue(pageId);
            row.addBindValue(allowed ? 1 : 0);
            if (!row.exec()) {
                *error = QStringLiteral("roles-save:%1").arg(row.lastError().text());
                db.rollback();
                return {};
            }
        }
    }
    if (!db.commit()) {
        *error = QStringLiteral("roles-commit:%1").arg(db.lastError().text());
        return {};
    }
    return rolePagesDocument(db);
}

// Service checks also apply to requests made without navigating the UI.
bool staffAllows(QSqlDatabase &db, const QString &command, const QJsonObject &request)
{
    if (!hasStaff(db))
        return command != QLatin1String("staff_permissions_save")
               && !(command == QLatin1String("settings_save")
                    && request.contains(QStringLiteral("staff_sign_in_required")));
    if (command == QLatin1String("ping") || command == QLatin1String("shutdown")
        || command == QLatin1String("staff_current")
        || command == QLatin1String("staff_sign_in") || command == QLatin1String("staff_sign_out")
        || command == QLatin1String("staff_choices") || command == QLatin1String("settings_get"))
        return true;
    const QJsonObject staff = currentStaffDocument(db);
    const QString role = staff.value(QStringLiteral("role")).toString();
    if (role == QLatin1String("owner"))
        return true;
    auto may = [&](const char *page) {
        if (role.isEmpty())
            return !staffSignInRequired(db) && QLatin1String(page) == QLatin1String("selling");
        QSqlQuery row(db);
        row.prepare(QStringLiteral("SELECT allowed FROM role_pages WHERE role = ? AND page = ?"));
        row.addBindValue(role);
        row.addBindValue(QString::fromLatin1(page));
        return row.exec() && row.next() && row.value(0).toBool();
    };
    if (command.startsWith(QLatin1String("staff_"))
        || (command == QLatin1String("settings_save")
            && request.contains(QStringLiteral("staff_sign_in_required"))))
        return false;
    if (command.startsWith(QLatin1String("settings_"))) return may("settings");
    if (command == QLatin1String("post_sale")) return may("selling");
    if (command == QLatin1String("void_sale") || command == QLatin1String("return_sale"))
        return !role.isEmpty() && may("selling");
    if (command == QLatin1String("get_sale") || command == QLatin1String("last_sale"))
        return may("selling") || may("printing") || may("overview");
    if (command == QLatin1String("sale_summary")) return may("overview");
    if (command == QLatin1String("search"))
        return may("selling") || may("products") || may("stock") || may("delivery") || may("purchasing");
    if (command == QLatin1String("stock_for")) return may("stock") || may("selling") || may("products");
    if (command == QLatin1String("stock_summary")) return may("stock") || may("overview");
    if (command == QLatin1String("receive_stock")) return may("stock");
    if (command == QLatin1String("preview_allocation")) return may("selling");
    if (command == QLatin1String("medicine_save")) return may("products");
    // Setting one medicine's price from the till, when it has none recorded: the
    // shop is selling it, so the shop is the one who knows what it costs.
    if (command == QLatin1String("medicine_price")) return may("products") || may("selling");
    if (command == QLatin1String("catalogue_preview") || command == QLatin1String("catalogue_import"))
        return may("products");
    if (command == QLatin1String("medicine_get")) {
        return may("products") || may("stock") || may("selling");
    }
    if (command.startsWith(QLatin1String("customer_"))) return may("customers") || may("selling");
    if (command == QLatin1String("supplier_list") || command == QLatin1String("supplier_get"))
        return may("suppliers") || may("purchasing");
    if (command.startsWith(QLatin1String("supplier_"))) return may("suppliers");
    if (command.startsWith(QLatin1String("purchase_"))) return may("purchasing");
    if (command.startsWith(QLatin1String("delivery_"))) return may("delivery");
    if (command.startsWith(QLatin1String("expense_"))) return may("finance");
    if (command == QLatin1String("finance_summary")) return may("finance");
    // The close is the money page's own work: the drawer count and the day's
    // sign-off belong to whoever the shop trusted with Finance.
    if (command == QLatin1String("day_close_preview") || command == QLatin1String("day_close_save")
        || command == QLatin1String("day_close_list"))
        return may("finance");
    if (command == QLatin1String("reports_bundle")) return may("reports");
    if (command == QLatin1String("templates_get")) return may("printing") || may("selling");
    if (command == QLatin1String("templates_save")) return may("printing");
    return false;
}

// What a document prints before anyone has designed it: the slip exactly as the
// program printed it, and an invoice carrying the shop's own lines. Every key is
// present, so a body stored by an older version of the program still prints:
// a key the stored body does not have falls back to these values.
QJsonObject defaultTemplate(const QString &kind)
{
    QJsonObject body;
    // Where the shop has dragged each field of the sheet, in the paper's own
    // pixels. Empty until he moves something: a sheet nobody has arranged is
    // printed in the order the program has always printed it.
    body.insert(QStringLiteral("fields"), QJsonObject());
    if (kind == QLatin1String("receipt")) {
        body.insert(QStringLiteral("paper_mm"), 80);
        for (const char *flag : {"show_tagline", "show_branch", "show_address", "show_phone",
                                 "show_licence", "show_tax", "show_pharmacist"})
            body.insert(QString::fromLatin1(flag), true);
        body.insert(QStringLiteral("footer_line"), QString());
        return body;
    }
    body.insert(QStringLiteral("title"), QStringLiteral("invoice"));
    for (const char *flag : {"show_customer_phone", "show_customer_address", "show_licence",
                             "show_tax", "show_pharmacist"})
        body.insert(QString::fromLatin1(flag), true);
    body.insert(QStringLiteral("notes_line"), QString());
    body.insert(QStringLiteral("footer_line"), QString());
    return body;
}

QStringList templateKinds()
{
    return {QStringLiteral("receipt"), QStringLiteral("invoice")};
}

QJsonObject documentTemplate(QSqlDatabase &db, const QString &kind)
{
    QJsonObject body = defaultTemplate(kind);
    QSqlQuery row(db);
    row.prepare(QStringLiteral("SELECT body FROM document_templates WHERE kind = ?"));
    row.addBindValue(kind);
    if (row.exec() && row.next()) {
        const QJsonObject stored =
            QJsonDocument::fromJson(row.value(0).toString().toUtf8()).object();
        for (auto it = stored.begin(); it != stored.end(); ++it) {
            if (body.contains(it.key()))
                body.insert(it.key(), it.value());
        }
    }
    return body;
}

QJsonObject documentTemplatesDocument(QSqlDatabase &db)
{
    QJsonObject all;
    for (const QString &kind : templateKinds())
        all.insert(kind, documentTemplate(db, kind));
    return all;
}

// A stored template is checked before it is written, because the paper is what
// the customer walks out with: a paper width the printer does not have, or a
// footer line with a newline in it, would print something the designer never
// showed. A refusal names the field so the designer can say which one.
QJsonObject saveDocumentTemplate(QSqlDatabase &db, const QJsonObject &request, QString *error)
{
    const QString kind = request.value(QStringLiteral("kind")).toString();
    if (!templateKinds().contains(kind)) {
        *error = QStringLiteral("unknown-document:%1").arg(kind);
        return {};
    }
    const QJsonObject incoming = request.value(QStringLiteral("body")).toObject();
    QJsonObject merged = documentTemplate(db, kind);
    for (auto it = incoming.begin(); it != incoming.end(); ++it) {
        if (!merged.contains(it.key()))
            continue;
        merged.insert(it.key(), it.value());
    }
    if (kind == QLatin1String("receipt")) {
        const int paper = merged.value(QStringLiteral("paper_mm")).toInt(80);
        if (paper != 58 && paper != 80) {
            *error = QStringLiteral("paper-width:%1").arg(paper);
            return {};
        }
    } else {
        const QString title = merged.value(QStringLiteral("title")).toString();
        if (title != QLatin1String("invoice") && title != QLatin1String("delivery")) {
            *error = QStringLiteral("document-title:%1").arg(title);
            return {};
        }
    }
    for (const char *text : {"footer_line", "notes_line"}) {
        const QString key = QString::fromLatin1(text);
        if (!merged.contains(key))
            continue;
        QString value = merged.value(key).toString().trimmed();
        if (value.contains(QLatin1Char('\n')) || value.contains(QLatin1Char('\r'))) {
            *error = QStringLiteral("line-break-in:%1").arg(key);
            return {};
        }
        if (value.size() > 120) {
            *error = QStringLiteral("line-too-long:%1").arg(key);
            return {};
        }
        merged.insert(key, value);
    }
    // A dragged field is a place on the paper, so it is checked like one: whole
    // pixels, never above the top or left of the sheet, never wider than the
    // paper the sheet is printed on. Anything else is refused with the field
    // named, rather than stored and drawn off the edge where nobody can find it.
    {
        const QJsonValue fieldsValue = merged.value(QStringLiteral("fields"));
        if (!fieldsValue.isUndefined()) {
            if (!fieldsValue.isObject()) {
                *error = QStringLiteral("fields-not-an-object");
                return {};
            }
            const QJsonObject fields = fieldsValue.toObject();
            const int paperPx = int((merged.value(QStringLiteral("paper_mm")).toInt(80) / 25.4) * 300);
            QJsonObject checked;
            for (auto it = fields.begin(); it != fields.end(); ++it) {
                if (it.key().isEmpty() || it.key().size() > 40) {
                    *error = QStringLiteral("field-name:%1").arg(it.key());
                    return {};
                }
                if (!it.value().isObject()) {
                    *error = QStringLiteral("field-place:%1").arg(it.key());
                    return {};
                }
                const QJsonObject place = it.value().toObject();
                const double x = place.value(QStringLiteral("x")).toDouble(-1);
                const double y = place.value(QStringLiteral("y")).toDouble(-1);
                const double w = place.value(QStringLiteral("w")).toDouble(0);
                if (x < 0 || y < 0 || x > paperPx || y > paperPx * 40) {
                    *error = QStringLiteral("field-off-the-paper:%1").arg(it.key());
                    return {};
                }
                if (w < 0 || w > paperPx) {
                    *error = QStringLiteral("field-too-wide:%1").arg(it.key());
                    return {};
                }
                QJsonObject kept;
                kept.insert(QStringLiteral("x"), int(x));
                kept.insert(QStringLiteral("y"), int(y));
                if (w > 0)
                    kept.insert(QStringLiteral("w"), int(w));
                checked.insert(it.key(), kept);
            }
            merged.insert(QStringLiteral("fields"), checked);
        }
    }

    const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
    QSqlQuery write(db);
    write.prepare(QStringLiteral("INSERT INTO document_templates (kind, body, updated_at)"
                                 " VALUES (?,?,?)"
                                 " ON CONFLICT(kind) DO UPDATE SET body = excluded.body,"
                                 " updated_at = excluded.updated_at"));
    write.addBindValue(kind);
    write.addBindValue(QString::fromUtf8(QJsonDocument(merged).toJson(QJsonDocument::Compact)));
    write.addBindValue(now);
    if (!write.exec()) {
        *error = QStringLiteral("save-document:%1").arg(write.lastError().text());
        return {};
    }
    return documentTemplate(db, kind);
}

// Finding a customer: a phone typed at the counter, or a name. A phone is
// matched from the start so "010" does not bring back the whole city; a name is
// matched anywhere, because people are remembered by the end of it as often as
// the beginning.
//
// The row carries what the shop asks about a customer at the counter - how many
// times, how much, and when last - so the list and the panel under it can never
// disagree. Voided sales are left out of all three: a voided sale is not a
// purchase, and a count that included one was already contradicting the
// customer's own record.
QJsonArray findCustomers(QSqlDatabase &db, const QString &query, int limit, QString *error)
{
    QJsonArray array;
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT c.customer_id, c.name, c.phone, c.address,"
        " COALESCE(t.purchases, 0), COALESCE(t.spent, 0), COALESCE(t.last_day, '')"
        " FROM customers c"
        " LEFT JOIN (SELECT s.customer_id AS who, COUNT(*) AS purchases,"
        "                   SUM(s.total_piasters) AS spent, MAX(s.posted_at) AS last_day"
        "            FROM sales s"
        "            WHERE s.customer_id IS NOT NULL AND s.customer_id <> ''"
        "              AND s.sale_id NOT IN (SELECT sale_id FROM sale_voids)"
        "            GROUP BY s.customer_id) t ON t.who = c.customer_id"
        " WHERE c.phone LIKE ? OR c.name LIKE ?"
        " ORDER BY (c.phone = ?) DESC, c.name LIMIT ?"));
    rows.addBindValue(query + QStringLiteral("%"));
    rows.addBindValue(QStringLiteral("%") + query + QStringLiteral("%"));
    rows.addBindValue(query);
    rows.addBindValue(limit);
    if (!rows.exec()) {
        *error = QStringLiteral("read-customers:%1").arg(rows.lastError().text());
        return array;
    }
    while (rows.next()) {
        QJsonObject customer;
        customer.insert(QStringLiteral("customer_id"), rows.value(0).toString());
        customer.insert(QStringLiteral("name"), rows.value(1).toString());
        customer.insert(QStringLiteral("phone"), rows.value(2).toString());
        customer.insert(QStringLiteral("address"), rows.value(3).toString());
        customer.insert(QStringLiteral("sale_count"), rows.value(4).toInt());
        customer.insert(QStringLiteral("purchased_piasters"), rows.value(5).toInt());
        customer.insert(QStringLiteral("last_purchase_at"), rows.value(6).toString());
        array.append(customer);
    }
    return array;
}

// What this person actually bought, newest first. A pharmacy is asked "what did
// I take last time?" far more often than "how much have I spent", and the
// customer's record could only answer the second. Voided sales are left out for
// the same reason they are left out of the totals.
QJsonArray customerHistory(QSqlDatabase &db, const QString &customerId, int limit, QString *error)
{
    QJsonArray array;
    if (customerId.isEmpty()) {
        *error = QStringLiteral("unknown-customer:");
        return array;
    }
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT s.sale_id, s.number, s.posted_at, s.total_piasters, s.line_count"
        " FROM sales s"
        " WHERE s.customer_id = ? AND s.sale_id NOT IN (SELECT sale_id FROM sale_voids)"
        " ORDER BY s.posted_at DESC, s.number DESC LIMIT ?"));
    rows.addBindValue(customerId);
    rows.addBindValue(limit);
    if (!rows.exec()) {
        *error = QStringLiteral("read-customer-history:%1").arg(rows.lastError().text());
        return array;
    }
    while (rows.next()) {
        QJsonObject sale;
        sale.insert(QStringLiteral("sale_id"), rows.value(0).toString());
        sale.insert(QStringLiteral("number"), rows.value(1).toInt());
        sale.insert(QStringLiteral("posted_at"), rows.value(2).toString());
        sale.insert(QStringLiteral("total_piasters"), rows.value(3).toInt());
        sale.insert(QStringLiteral("line_count"), rows.value(4).toInt());
        array.append(sale);
    }
    return array;
}

// Receiving stock is how a medicine stops being uncounted: a lot arrives with a
// quantity and, if the box carries one, a date. It is the only way a quantity
// ever appears, and the inventory screen is the only thing that calls it.
QJsonObject receiveStock(QSqlDatabase &db, const QString &medicineId, int quantity,
                         const QString &batch, const QString &expiryDate, const QString &note,
                         QString *error)
{
    if (medicineId.isEmpty()) {
        *error = QStringLiteral("unknown-medicine:%1").arg(medicineId);
        return {};
    }
    QSqlQuery medicine(db);
    medicine.prepare(QStringLiteral("SELECT name_ar FROM medicines WHERE catalogue_id = ? "
                                    "AND is_active = 1"));
    medicine.addBindValue(medicineId);
    if (!medicine.exec() || !medicine.next()) {
        *error = QStringLiteral("unknown-medicine:%1").arg(medicineId);
        return {};
    }
    if (quantity < 1 || quantity > 100000) {
        *error = QStringLiteral("bad-quantity:%1").arg(quantity);
        return {};
    }
    QString expiry;
    if (!expiryDate.trimmed().isEmpty()) {
        const QDate date = QDate::fromString(expiryDate.trimmed(), Qt::ISODate);
        if (!date.isValid()) {
            *error = QStringLiteral("bad-expiry:%1").arg(expiryDate);
            return {};
        }
        expiry = date.toString(Qt::ISODate);
    }
    const QDateTime now = QDateTime::currentDateTime();
    // A lot id that cannot collide: two receipts a millisecond apart are two
    // boxes, and a timestamp alone would give them the same name.
    const QString lotId = QStringLiteral("lot-%1-%2")
                              .arg(medicineId, QUuid::createUuid().toString(QUuid::Id128).left(12));
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO stock_lots (lot_id, medicine_id, batch, quantity,"
                                  " expiry_date, received_at, note) VALUES (?,?,?,?,?,?,?)"));
    insert.addBindValue(lotId);
    insert.addBindValue(medicineId);
    insert.addBindValue(batch);
    insert.addBindValue(quantity);
    insert.addBindValue(expiry.isEmpty() ? QVariant(QVariant::String) : QVariant(expiry));
    insert.addBindValue(now.toString(Qt::ISODate));
    insert.addBindValue(note);
    if (!insert.exec()) {
        *error = QStringLiteral("insert-lot:%1").arg(insert.lastError().text());
        return {};
    }
    QJsonObject lot;
    lot.insert(QStringLiteral("lot_id"), lotId);
    lot.insert(QStringLiteral("medicine_id"), medicineId);
    lot.insert(QStringLiteral("name"), medicine.value(0).toString());
    lot.insert(QStringLiteral("quantity"), quantity);
    lot.insert(QStringLiteral("batch"), batch);
    lot.insert(QStringLiteral("expiry_date"), expiry);
    lot.insert(QStringLiteral("received_at"), now.toString(Qt::ISODate));
    lot.insert(QStringLiteral("note"), note);
    return lot;
}

// One medicine's shelf: its lots, and the numbers a cashier needs from them.
QJsonObject shelfFor(QSqlDatabase &db, const QString &medicineId, QString *error)
{
    QSqlQuery medicine(db);
    medicine.prepare(QStringLiteral("SELECT name_ar, price_piasters, sale_unit_name_ar, price_known,"
                                    " barcode, name_en"
                                    " FROM medicines WHERE catalogue_id = ?"));
    medicine.addBindValue(medicineId);
    if (!medicine.exec() || !medicine.next()) {
        *error = QStringLiteral("unknown-medicine:%1").arg(medicineId);
        return {};
    }
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QSqlQuery lots(db);
    lots.prepare(QStringLiteral("SELECT lot_id, batch, quantity, expiry_date, received_at, note,"
                                " unit_cost_piasters"
                                " FROM stock_lots WHERE medicine_id = ?"
                                " ORDER BY (expiry_date IS NULL), expiry_date ASC, received_at ASC"));
    lots.addBindValue(medicineId);
    QJsonArray array;
    int onHand = 0;
    int expired = 0;
    if (lots.exec()) {
        while (lots.next()) {
            QJsonObject lot;
            const QString expiry = lots.value(3).toString();
            const int quantity = lots.value(2).toInt();
            lot.insert(QStringLiteral("lot_id"), lots.value(0).toString());
            lot.insert(QStringLiteral("batch"), lots.value(1).toString());
            lot.insert(QStringLiteral("quantity"), quantity);
            lot.insert(QStringLiteral("expiry_date"), expiry);
            lot.insert(QStringLiteral("received_at"), lots.value(4).toString());
            lot.insert(QStringLiteral("note"), lots.value(5).toString());
            // What the box cost, when the order that brought it in carried a
            // price. A batch nobody priced has no cost, and says so.
            lot.insert(QStringLiteral("unit_cost_piasters"),
                       lots.isNull(6) ? QJsonValue() : QJsonValue(lots.value(6).toInt()));
            lot.insert(QStringLiteral("expired"), !expiry.isEmpty() && expiry < today);
            array.append(lot);
            if (!expiry.isEmpty() && expiry < today)
                expired += quantity;
            else
                onHand += quantity;
        }
    }
    QJsonObject shelf;
    shelf.insert(QStringLiteral("medicine_id"), medicineId);
    shelf.insert(QStringLiteral("name"), medicine.value(0).toString());
    shelf.insert(QStringLiteral("price_piasters"), medicine.value(1).toInt());
    // Whether the price means anything: a medicine the export never priced is
    // not free, and a label must not print 0.00 on it.
    shelf.insert(QStringLiteral("price_known"), medicine.value(3).toInt() != 0);
    // The barcode and the English name, for a label printed from this shelf.
    shelf.insert(QStringLiteral("barcode"), medicine.value(4).toString());
    shelf.insert(QStringLiteral("name_en"), medicine.value(5).toString());
    shelf.insert(QStringLiteral("unit"), medicine.value(2).toString());
    shelf.insert(QStringLiteral("tracked"), !array.isEmpty());
    shelf.insert(QStringLiteral("on_hand"), onHand);
    shelf.insert(QStringLiteral("expired_units"), expired);
    shelf.insert(QStringLiteral("lots"), array);
    return shelf;
}

// How much of the catalogue is counted at all, and what is about to go off. The
// gap is a number the shop can watch go down, not something hidden in a table.
QJsonObject stockSummary(QSqlDatabase &db, int expiryDays, QString *error)
{
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    const QString horizon = QDate::currentDate().addDays(expiryDays).toString(Qt::ISODate);
    auto scalar = [&db](const QString &sql, const QVariant &first, const QVariant &second) {
        QSqlQuery query(db);
        query.prepare(sql);
        if (!first.isNull())
            query.addBindValue(first);
        if (!second.isNull())
            query.addBindValue(second);
        if (query.exec() && query.next())
            return query.value(0).toInt();
        return 0;
    };
    const int catalogue = scalar(QStringLiteral("SELECT COUNT(*) FROM medicines"), {}, {});
    const int tracked = scalar(QStringLiteral("SELECT COUNT(DISTINCT medicine_id) FROM stock_lots"),
                               {}, {});
    const int onHand = scalar(QStringLiteral("SELECT COALESCE(SUM(quantity), 0) FROM stock_lots"
                                             " WHERE expiry_date IS NULL OR expiry_date >= ?"),
                              today, {});
    const int expired = scalar(QStringLiteral("SELECT COALESCE(SUM(quantity), 0) FROM stock_lots"
                                              " WHERE expiry_date IS NOT NULL AND expiry_date < ?"),
                               today, {});
    const int expiring = scalar(QStringLiteral("SELECT COUNT(*) FROM stock_lots"
                                               " WHERE quantity > 0 AND expiry_date IS NOT NULL"
                                               " AND expiry_date >= ? AND expiry_date <= ?"),
                                today, horizon);
    const int outOfStock = scalar(QStringLiteral(
                                      "SELECT COUNT(*) FROM (SELECT medicine_id,"
                                      " SUM(CASE WHEN expiry_date IS NULL OR expiry_date >= ?"
                                      " THEN quantity ELSE 0 END) AS sellable"
                                      " FROM stock_lots GROUP BY medicine_id HAVING sellable = 0)"),
                                  today, {});
    QJsonObject summary;
    summary.insert(QStringLiteral("catalogue_size"), catalogue);
    summary.insert(QStringLiteral("tracked_medicines"), tracked);
    summary.insert(QStringLiteral("untracked_medicines"), qMax(0, catalogue - tracked));
    summary.insert(QStringLiteral("units_on_hand"), onHand);
    summary.insert(QStringLiteral("expired_units"), expired);
    summary.insert(QStringLiteral("expiring_lots"), expiring);
    summary.insert(QStringLiteral("expiry_days"), expiryDays);
    summary.insert(QStringLiteral("out_of_stock"), outOfStock);
    return summary;
}

// The shelf, for the medicines that have one.
//
// A medicine with no lot at all has never been counted, so it sells freely and
// nothing is taken off a shelf that does not exist. Once a lot exists the count
// is the truth: a sale that would take more than the shelf holds is refused,
// and a lot whose date has passed is never handed to a customer. The lots are
// taken nearest expiry first, because that is how a pharmacy sells.
// One lot, as the shelf keeps it. The order below is the whole of the FEFO
// rule: nearest expiry first, lots with no date last, oldest received first
// among equals.
struct ShelfLot
{
    QString id;
    QString batch;
    int quantity = 0;
    QString expiry;
};

QVector<ShelfLot> readShelfLots(QSqlDatabase &db, const QString &medicineId, QString *error)
{
    QVector<ShelfLot> rows;
    QSqlQuery lots(db);
    lots.prepare(QStringLiteral("SELECT lot_id, batch, quantity, expiry_date FROM stock_lots"
                                " WHERE medicine_id = ?"
                                " ORDER BY (expiry_date IS NULL), expiry_date ASC, received_at ASC"));
    lots.addBindValue(medicineId);
    if (!lots.exec()) {
        *error = QStringLiteral("read-lots:%1").arg(lots.lastError().text());
        return rows;
    }
    while (lots.next()) {
        ShelfLot row;
        row.id = lots.value(0).toString();
        row.batch = lots.value(1).toString();
        row.quantity = lots.value(2).toInt();
        row.expiry = lots.value(3).toString();
        rows.append(row);
    }
    return rows;
}

// What a sale of this many would take off the shelf, and from which lots, in
// the order it would take them. This is the only place the FEFO order is
// decided: the till asks it to show the cashier the batches before the sale,
// and posting asks it again to take them, so what he was shown and what was
// taken cannot drift apart. A passed date is never in the plan.
bool planFromLots(const QVector<ShelfLot> &rows, int quantity, const QString &today,
                  QVector<QPair<QString, int>> *plan, int *sellable, int *expired)
{
    plan->clear();
    *sellable = 0;
    *expired = 0;
    for (const ShelfLot &row : rows) {
        if (!row.expiry.isEmpty() && row.expiry < today)
            *expired += row.quantity;
        else
            *sellable += row.quantity;
    }
    int left = quantity;
    for (const ShelfLot &row : rows) {
        if (left == 0)
            break;
        if (row.quantity <= 0)
            continue;
        if (!row.expiry.isEmpty() && row.expiry < today)
            continue;
        const int give = qMin(row.quantity, left);
        plan->append(qMakePair(row.id, give));
        left -= give;
    }
    return left == 0;
}

// What a line takes off the shelf when the cashier chose the boxes himself.
//
// The shelf still has the last word: the box has to belong to this medicine,
// still be in date, and hold what he says it holds, and the amounts have to
// come to the line exactly. A choice that is the plan the shelf would have made
// anyway is not a departure, so it is not an override and needs no reason. A
// real departure does: the record has to explain the older box still sitting
// there, and the shop has to be able to answer for it months later.
bool allocateForLine(QSqlDatabase &db, const QString &medicineId, int quantity,
                     const QVector<QPair<QString, int>> &chosen, const QString &reason,
                     QVector<QPair<QString, int>> *taken, bool *tracked, QString *error)
{
    taken->clear();
    if (chosen.isEmpty())
        return allocateFromLots(db, medicineId, quantity, taken, tracked, error);
    QString readError;
    const QVector<ShelfLot> rows = readShelfLots(db, medicineId, &readError);
    if (!readError.isEmpty()) {
        *error = readError;
        return false;
    }
    if (rows.isEmpty()) {
        // Never counted: there is no box to choose between, and a sale naming
        // one would take stock off a shelf the shop never counted.
        *error = QStringLiteral("lot-not-counted:%1").arg(medicineId);
        return false;
    }
    *tracked = true;
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    int total = 0;
    for (int index = 0; index < chosen.size(); ++index) {
        const QPair<QString, int> &step = chosen.at(index);
        for (int earlier = 0; earlier < index; ++earlier) {
            if (chosen.at(earlier).first == step.first) {
                *error = QStringLiteral("lot-twice:%1:%2").arg(medicineId).arg(step.first);
                return false;
            }
        }
        const ShelfLot *found = nullptr;
        for (const ShelfLot &row : rows)
            if (row.id == step.first)
                found = &row;
        if (!found) {
            *error = QStringLiteral("lot-not-on-shelf:%1:%2").arg(medicineId).arg(step.first);
            return false;
        }
        if (!found->expiry.isEmpty() && found->expiry < today) {
            *error = QStringLiteral("lot-expired:%1:%2").arg(medicineId).arg(step.first);
            return false;
        }
        if (step.second < 1 || step.second > found->quantity) {
            *error = QStringLiteral("lot-short:%1:%2:%3:%4").arg(medicineId).arg(step.first)
                         .arg(found->quantity).arg(step.second);
            return false;
        }
        total += step.second;
    }
    if (total != quantity) {
        *error = QStringLiteral("lot-sum:%1:%2:%3").arg(medicineId).arg(total).arg(quantity);
        return false;
    }
    int sellable = 0;
    int expired = 0;
    QVector<QPair<QString, int>> plan;
    planFromLots(rows, quantity, today, &plan, &sellable, &expired);
    bool sameAsPlan = plan.size() == chosen.size();
    if (sameAsPlan)
        for (int index = 0; index < plan.size(); ++index)
            if (plan.at(index).first != chosen.at(index).first
                || plan.at(index).second != chosen.at(index).second)
                sameAsPlan = false;
    if (!sameAsPlan && reason.trimmed().isEmpty()) {
        *error = QStringLiteral("override-needs-reason:%1").arg(medicineId);
        return false;
    }
    for (const QPair<QString, int> &step : chosen) {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE stock_lots SET quantity = quantity - ? "
                                      "WHERE lot_id = ?"));
        update.addBindValue(step.second);
        update.addBindValue(step.first);
        if (!update.exec()) {
            *error = QStringLiteral("take-from-lot:%1").arg(update.lastError().text());
            return false;
        }
        taken->append(step);
    }
    return true;
}

bool allocateFromLots(QSqlDatabase &db, const QString &medicineId, int quantity,
                      QVector<QPair<QString, int>> *taken, bool *tracked, QString *error)
{
    taken->clear();
    *tracked = false;
    QString readError;
    const QVector<ShelfLot> rows = readShelfLots(db, medicineId, &readError);
    if (!readError.isEmpty()) {
        *error = readError;
        return false;
    }
    if (rows.isEmpty())
        return true; // never counted: sells freely, as it does today
    *tracked = true;
    int sellable = 0;
    int expired = 0;
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QVector<QPair<QString, int>> plan;
    if (!planFromLots(rows, quantity, today, &plan, &sellable, &expired)) {
        *error = (sellable == 0 && expired > 0)
                     ? QStringLiteral("stock-expired:%1:%2").arg(medicineId).arg(quantity)
                     : QStringLiteral("out-of-stock:%1:%2:%3")
                           .arg(medicineId)
                           .arg(sellable)
                           .arg(quantity);
        return false;
    }
    for (const QPair<QString, int> &step : plan) {
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE stock_lots SET quantity = quantity - ? "
                                      "WHERE lot_id = ?"));
        update.addBindValue(step.second);
        update.addBindValue(step.first);
        if (!update.exec()) {
            *error = QStringLiteral("take-from-lot:%1").arg(update.lastError().text());
            return false;
        }
        taken->append(step);
    }
    return true;
}

// Give units back to the lots a sale line took them from. A return of part of a
// line goes back to the lots in the order the sale took them, so a box comes
// back with the date it went out with. A sale from before lots existed has no
// lots to restore, and returns an empty list: its reversal is the record it
// always was.
bool restoreToLots(QSqlDatabase &db, const QString &saleId, int salePosition, int quantity,
                   QVector<QPair<QString, int>> *restored, QString *error)
{
    restored->clear();
    QSqlQuery movements(db);
    movements.prepare(QStringLiteral(
        "SELECT lot_id, -quantity_delta FROM stock_movements"
        " WHERE sale_id = ? AND reason = 'sale' AND lot_id IS NOT NULL"
        " AND (movement_id = ? OR movement_id LIKE ?)"
        " ORDER BY movement_id"));
    movements.addBindValue(saleId);
    movements.addBindValue(QStringLiteral("%1-%2").arg(saleId).arg(salePosition));
    movements.addBindValue(QStringLiteral("%1-%2-%").arg(saleId).arg(salePosition)
                           + QStringLiteral("%"));
    if (!movements.exec()) {
        *error = QStringLiteral("read-sale-lots:%1").arg(movements.lastError().text());
        return false;
    }
    int left = quantity;
    while (movements.next() && left > 0) {
        const QString lotId = movements.value(0).toString();
        const int taken = movements.value(1).toInt();
        if (taken <= 0)
            continue;
        const int give = qMin(taken, left);
        QSqlQuery update(db);
        update.prepare(QStringLiteral("UPDATE stock_lots SET quantity = quantity + ? "
                                      "WHERE lot_id = ?"));
        update.addBindValue(give);
        update.addBindValue(lotId);
        if (!update.exec()) {
            *error = QStringLiteral("give-back-to-lot:%1").arg(update.lastError().text());
            return false;
        }
        restored->append(qMakePair(lotId, give));
        left -= give;
    }
    return true;
}

// Posting a sale is one transaction: the sale, its lines and the stock movements
// land together or not at all. Prices are read from the catalogue here, at the
// moment of posting, and copied into the line - the window never sends a price,
// so a till that has been open since morning cannot charge yesterday's price or
// today's price to a customer who was told another.
QJsonObject postSale(QSqlDatabase &db, const QJsonArray &linesIn, const QString &branch,
                     const QJsonArray &paymentsIn, const QJsonObject &legacyPayment,
                     const QString &customerId, const QString &staffId, QString *error)
{
    return postSaleImpl(db, linesIn, QJsonArray(), branch, paymentsIn, legacyPayment, customerId,
                        staffId, QString(), error);
}

QJsonObject postSaleImpl(QSqlDatabase &db, const QJsonArray &linesIn,
                         const QJsonArray &chargesIn, const QString &branch,
                         const QJsonArray &paymentsIn, const QJsonObject &legacyPayment,
                         const QString &customerId, const QString &staffId,
                         const QString &deliveryOrderId, QString *error, bool ownTransaction)
{
    // One order, one sale. The order carries the id of the sale it posted, so a
    // second posting of the same order is refused instead of writing a second
    // sale and pointing the order at it.
    if (!deliveryOrderId.isEmpty()) {
        QSqlQuery already(db);
        already.prepare(QStringLiteral("SELECT sale_id FROM delivery_orders WHERE order_id = ?"));
        already.addBindValue(deliveryOrderId);
        if (already.exec() && already.next()) {
            const QString posted = already.value(0).toString();
            if (!posted.isEmpty()) {
                *error = QStringLiteral("order-already-sold:%1").arg(posted);
                return {};
            }
        }
    }
    if (linesIn.isEmpty()) {
        *error = QStringLiteral("empty-sale");
        return {};
    }
    struct Line
    {
        QString medicineId;
        QString name;
        QString nameEn;
        QString unit;
        int unitPiasters = 0;
        int quantity = 0;
        // In 64 bits: a price and a quantity are each small enough on their own
        // and the product is not, and an amount that has quietly wrapped around
        // is a sale at a price nobody typed.
        qint64 totalPiasters = 0;
        // The boxes the cashier chose for this line, when he chose any, and the
        // reason he gave for departing from the nearest expiry.
        QVector<QPair<QString, int>> chosenLots;
        QString overrideReason;
    };
    QVector<Line> lines;
    int lineCount = 0;
    int unitCount = 0;
    qint64 totalPiasters = 0;
    for (const QJsonValue &value : linesIn) {
        const QJsonObject item = value.toObject();
        const QString medicineId = item.value(QStringLiteral("medicine_id")).toString();
        const int quantity = item.value(QStringLiteral("quantity")).toInt();
        if (medicineId.isEmpty() || quantity < 1 || quantity > 1000) {
            *error = QStringLiteral("bad-line");
            return {};
        }
        QSqlQuery medicine(db);
        medicine.prepare(QStringLiteral("SELECT name_ar, price_piasters, sale_unit_name_ar, name_en,"
                                        " COALESCE(price_known, 1)"
                                        " FROM medicines WHERE catalogue_id = ? AND is_active = 1"));
        medicine.addBindValue(medicineId);
        if (!medicine.exec() || !medicine.next()) {
            *error = QStringLiteral("unknown-medicine:%1").arg(medicineId);
            return {};
        }
        Line line;
        for (const QJsonValue &lotValue : item.value(QStringLiteral("lots")).toArray()) {
            const QJsonObject lot = lotValue.toObject();
            const QString lotId = lot.value(QStringLiteral("lot_id")).toString();
            const int take = lot.value(QStringLiteral("quantity")).toInt();
            if (lotId.isEmpty() || take < 1) {
                *error = QStringLiteral("bad-lot:%1").arg(medicineId);
                return {};
            }
            line.chosenLots.append(qMakePair(lotId, take));
        }
        line.overrideReason = item.value(QStringLiteral("reason")).toString().trimmed();
        line.medicineId = medicineId;
        line.name = medicine.value(0).toString();
        line.nameEn = medicine.value(3).toString();
        line.unit = medicine.value(2).toString();
        line.unitPiasters = medicine.value(1).toInt();
        // A medicine whose price nobody has written down is not free. The till
        // will not ring one, and the service will not write one: a sale at zero
        // is a box given away and a day whose takings come up short with no line
        // to explain it.
        if (line.unitPiasters <= 0 || medicine.value(4).toInt() != 1) {
            *error = QStringLiteral("price-unknown:%1").arg(medicineId);
            return {};
        }
        line.quantity = quantity;
        line.totalPiasters = qint64(line.unitPiasters) * line.quantity;
        lines.append(line);
        ++lineCount;
        unitCount += quantity;
        totalPiasters += line.totalPiasters;
    }

    // A total the rest of the program cannot hold is refused here rather than
    // wrapped around somewhere later: the sale document, the payment check and
    // the stored row all take an amount in piastres as an integer.
    if (totalPiasters > 2000000000LL) {
        *error = QStringLiteral("sale-total-too-large:%1").arg(QString::number(totalPiasters));
        return {};
    }
    if (totalPiasters <= 0) {
        *error = QStringLiteral("sale-total-not-positive");
        return {};
    }

    // The charges: lines of the sale that are not medicines. A delivered order
    // carries the fare the customer paid at the door, and the fare belongs on
    // the sale, because the slip has to add up to what he handed over and the
    // day's takings have to include it. It counts as a line and not as a unit:
    // nothing came off the shelf to earn it.
    struct Charge
    {
        QString name;
        QString nameEn;
        int amount = 0;
    };
    QVector<Charge> charges;
    for (const QJsonValue &value : chargesIn) {
        const QJsonObject item = value.toObject();
        Charge charge;
        charge.name = item.value(QStringLiteral("name_ar")).toString().trimmed();
        charge.nameEn = item.value(QStringLiteral("name_en")).toString().trimmed();
        charge.amount = item.value(QStringLiteral("amount_piasters")).toInt();
        if (charge.name.isEmpty()) {
            *error = QStringLiteral("charge-name-required");
            return {};
        }
        if (charge.amount < 1 || charge.amount > 100000000) {
            *error = QStringLiteral("charge-amount:%1").arg(charge.amount);
            return {};
        }
        charges.append(charge);
        ++lineCount;
        totalPiasters += charge.amount;
    }

    // How the money arrived: a list of payments, because a customer can hand
    // over part of the total in cash and put the rest on a card. The list is
    // the record; the three columns on the sale are its summary. The service
    // decides the arithmetic, never the window: the amounts must come to the
    // total exactly, and change is a property of the cash part alone, because a
    // card cannot give change.
    //
    // A refund goes back the way the money came. The shop takes cards, so a
    // return or a void on a card sale is refunded over the terminal, up to what
    // the card was actually charged; anything above that - the cash part of a
    // mixed sale - comes out of the drawer. The split is stored with the
    // reversal, because a customer who paid half on a card and half in cash is
    // owed each half back the way it was paid.
    struct Payment
    {
        QString method;
        QString cardType;  // which card, when the method is card; empty otherwise
        int amount = 0;    // the part of the total this payment covers
        int tendered = 0;  // what the customer actually handed over
        int change = 0;    // cash back; always tendered - amount
    };
    QVector<Payment> payments;

    QJsonArray rowsIn = paymentsIn;
    if (rowsIn.isEmpty() && !legacyPayment.isEmpty()) {
        // The shape before this change: one payment object carrying the method
        // and the cash received, which paid the whole sale.
        QJsonObject row = legacyPayment;
        row.insert(QStringLiteral("amount_piasters"), totalPiasters);
        if (!row.contains(QStringLiteral("tendered_piasters")))
            row.insert(QStringLiteral("tendered_piasters"),
                       row.value(QStringLiteral("received_piasters")));
        rowsIn.append(row);
    }
    if (rowsIn.isEmpty()) {
        // A sale has to say how the money arrived. Filling in a cash payment
        // for the whole total here put money in the day's takings that nobody
        // handed over, and the drawer then came up short against a figure the
        // program had invented. Refused instead.
        *error = QStringLiteral("empty-payment");
        return {};
    }

    int paidTotal = 0;
    // The summary columns keep the meaning they had when a sale could only be
    // paid in cash: what the customer handed over the counter, and the change
    // that went back over it. A card payment is in the list and in the method,
    // not in "received": nobody handed a card over to be counted.
    int received = 0;
    int change = 0;
    for (const QJsonValue &value : rowsIn) {
        const QJsonObject row = value.toObject();
        Payment payment;
        payment.method = row.value(QStringLiteral("method")).toString();
        if (payment.method.isEmpty())
            payment.method = QStringLiteral("cash");
        if (payment.method != QLatin1String("cash") && payment.method != QLatin1String("card")) {
            *error = QStringLiteral("unsupported-payment:%1").arg(payment.method);
            return {};
        }
        for (const Payment &seen : payments) {
            if (seen.method == payment.method) {
                // One drawer and one terminal: a second payment of the same kind
                // is the same payment told twice, not a mixed sale.
                *error = QStringLiteral("duplicate-payment:%1").arg(payment.method);
                return {};
            }
        }
        payment.amount = row.contains(QStringLiteral("amount_piasters"))
                             ? row.value(QStringLiteral("amount_piasters")).toInt()
                             : totalPiasters;
        if (payment.amount <= 0) {
            *error = QStringLiteral("empty-payment:%1").arg(payment.method);
            return {};
        }
        if (payment.amount > totalPiasters) {
            *error = QStringLiteral("payment-over:%1:%2").arg(payment.amount).arg(totalPiasters);
            return {};
        }
        payment.tendered = row.contains(QStringLiteral("tendered_piasters"))
                               ? row.value(QStringLiteral("tendered_piasters")).toInt()
                               : payment.amount;
        if (payment.method == QLatin1String("card")) {
            // Which card. Empty is allowed, because a sale can be rung without
            // the cashier naming it and a document with no type is better than
            // a document with a guessed one.
            payment.cardType = row.value(QStringLiteral("card_type")).toString();
            if (!payment.cardType.isEmpty()
                && !dawak::shared::isCardType(payment.cardType)) {
                *error = QStringLiteral("card-type:%1").arg(payment.cardType);
                return {};
            }
            // A card is charged an amount, not handed over. Anything else is a
            // mistake at the terminal, and change cannot come off a card.
            if (payment.tendered != payment.amount) {
                *error = QStringLiteral("card-not-exact:%1:%2")
                             .arg(payment.tendered)
                             .arg(payment.amount);
                return {};
            }
            payment.change = 0;
        } else {
            if (payment.tendered < payment.amount) {
                *error = QStringLiteral("payment-short:%1:%2")
                             .arg(payment.tendered)
                             .arg(payment.amount);
                return {};
            }
            payment.change = payment.tendered - payment.amount;
        }
        payments.append(payment);
        paidTotal += payment.amount;
        if (payment.method == QLatin1String("cash"))
            received += payment.tendered;
        change += payment.change;
    }
    if (paidTotal != totalPiasters) {
        *error = QStringLiteral("payment-sum:%1:%2").arg(paidTotal).arg(totalPiasters);
        return {};
    }
    const QString method = payments.size() == 1 ? payments.first().method
                                                : QStringLiteral("mixed");
    // A sale may name a customer, and most do not: a walk-in pays and leaves.
    // A name that is given has to exist, because a sale pointing at a customer
    // that is not there is a record nobody can use.
    if (!customerId.isEmpty()) {
        QSqlQuery customer(db);
        customer.prepare(QStringLiteral("SELECT 1 FROM customers WHERE customer_id = ?"));
        customer.addBindValue(customerId);
        if (!customer.exec() || !customer.next()) {
            *error = QStringLiteral("unknown-customer:%1").arg(customerId);
            return {};
        }
    }

    const QDateTime now = QDateTime::currentDateTime();
    const QString postedAt = now.toString(Qt::ISODate);
    const QString postedDay = now.date().toString(Qt::ISODate);

    if (ownTransaction && !db.transaction()) {
        *error = QStringLiteral("cannot-start-transaction");
        return {};
    }
    QSqlQuery next(db);
    next.prepare(QStringLiteral("SELECT COALESCE(MAX(number), 0) + 1 FROM sales WHERE branch = ?"));
    next.addBindValue(branch);
    int number = 1;
    if (next.exec() && next.next())
        number = next.value(0).toInt();
    const QString saleId = QStringLiteral("sale-%1-%2").arg(branch).arg(number, 6, 10, QLatin1Char('0'));

    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO sales (sale_id, branch, number, posted_at, posted_day,"
                                  " line_count, unit_count, total_piasters, currency,"
                                  " payment_method, amount_received_piasters, change_piasters,"
                                  " customer_id, staff_id) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    insert.addBindValue(saleId);
    insert.addBindValue(branch);
    insert.addBindValue(number);
    insert.addBindValue(postedAt);
    insert.addBindValue(postedDay);
    insert.addBindValue(lineCount);
    insert.addBindValue(unitCount);
    insert.addBindValue(totalPiasters);
    insert.addBindValue(QStringLiteral("EGP"));
    insert.addBindValue(method);
    insert.addBindValue(received);
    insert.addBindValue(change);
    insert.addBindValue(customerId);
    // Who is at the till. The screen does not have to remember it: the service
    // is the one place that knows who signed in, so the sale cannot be posted
    // under a name the window guessed. Nobody signed in is an empty string, not
    // a null: the column refuses null, and the sale would be lost with it.
    insert.addBindValue(staffId.isNull() ? QStringLiteral("") : staffId);
    if (!insert.exec()) {
        *error = QStringLiteral("insert-sale:%1").arg(insert.lastError().text());
        db.rollback();
        return {};
    }

    // The payments, in the order the customer paid them, in the same
    // transaction as the sale: a sale with no record of how it was paid, or a
    // payment with no sale, is not a state this database can hold.
    for (int position = 0; position < payments.size(); ++position) {
        const Payment &payment = payments.at(position);
        QSqlQuery paymentInsert(db);
        paymentInsert.prepare(QStringLiteral(
            "INSERT INTO sale_payments (sale_id, position, method, card_type,"
            " amount_piasters, tendered_piasters, change_piasters) VALUES (?,?,?,?,?,?,?)"));
        paymentInsert.addBindValue(saleId);
        paymentInsert.addBindValue(position);
        paymentInsert.addBindValue(payment.method);
        // A null QString binds as SQL NULL, and the column refuses it: a sale
        // paid in cash stores an empty type, not a missing one.
        paymentInsert.addBindValue(payment.cardType.isNull() ? QStringLiteral("")
                                                            : payment.cardType);
        paymentInsert.addBindValue(payment.amount);
        paymentInsert.addBindValue(payment.tendered);
        paymentInsert.addBindValue(payment.change);
        if (!paymentInsert.exec()) {
            *error = QStringLiteral("insert-payment:%1").arg(paymentInsert.lastError().text());
            db.rollback();
            return {};
        }
    }

    for (int position = 0; position < lines.size(); ++position) {
        const Line &line = lines.at(position);
        QSqlQuery lineInsert(db);
        lineInsert.prepare(QStringLiteral("INSERT INTO sale_lines (sale_id, position, medicine_id, name_ar,"
                                          " name_en, unit_ar, unit_price_piasters, quantity,"
                                          " line_total_piasters, override_reason)"
                                          " VALUES (?,?,?,?,?,?,?,?,?,?)"));
        lineInsert.addBindValue(saleId);
        lineInsert.addBindValue(position);
        lineInsert.addBindValue(line.medicineId);
        lineInsert.addBindValue(line.name);
        // A medicine typed in by hand may carry no English name, and the column
        // refuses null: an empty name prints nothing on the slip, which is what
        // "no English name" means, while a null fails the insert and the sale
        // cannot be posted at all.
        lineInsert.addBindValue(line.nameEn.isNull() ? QStringLiteral("") : line.nameEn);
        lineInsert.addBindValue(line.unit.isNull() ? QStringLiteral("") : line.unit);
        lineInsert.addBindValue(line.unitPiasters);
        lineInsert.addBindValue(line.quantity);
        lineInsert.addBindValue(line.totalPiasters);
        lineInsert.addBindValue(line.overrideReason.isEmpty()
                                    ? QVariant(QVariant::String)
                                    : QVariant(line.overrideReason));
        if (!lineInsert.exec()) {
            *error = QStringLiteral("insert-line:%1").arg(lineInsert.lastError().text());
            db.rollback();
            return {};
        }
        // What this line takes off the shelf, decided inside the transaction so
        // a refusal writes nothing at all. A tracked medicine that cannot cover
        // the line stops the whole sale; an untracked one takes nothing.
        QVector<QPair<QString, int>> taken;
        bool tracked = false;
        if (!allocateForLine(db, line.medicineId, line.quantity, line.chosenLots,
                             line.overrideReason, &taken, &tracked, error)) {
            db.rollback();
            return {};
        }
        if (taken.isEmpty()) {
            // Never counted: the movement is the record it always was, and it
            // names no lot because there is none.
            QSqlQuery movement(db);
            movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id, medicine_id,"
                                            " sale_id, quantity_delta, reason, posted_at)"
                                            " VALUES (?,?,?,?,?,?)"));
            movement.addBindValue(saleId + QStringLiteral("-") + QString::number(position));
            movement.addBindValue(line.medicineId);
            movement.addBindValue(saleId);
            movement.addBindValue(-line.quantity);
            movement.addBindValue(QStringLiteral("sale"));
            movement.addBindValue(postedAt);
            if (!movement.exec()) {
                *error = QStringLiteral("insert-movement:%1").arg(movement.lastError().text());
                db.rollback();
                return {};
            }
        } else {
            // One movement per lot, so the record says which box left the shelf
            // and a return can put it back where it came from.
            for (int index = 0; index < taken.size(); ++index) {
                QSqlQuery movement(db);
                movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id,"
                                                " medicine_id, sale_id, quantity_delta, reason,"
                                                " posted_at, lot_id) VALUES (?,?,?,?,?,?,?)"));
                movement.addBindValue(saleId + QStringLiteral("-") + QString::number(position)
                                      + QStringLiteral("-") + QString::number(index));
                movement.addBindValue(line.medicineId);
                movement.addBindValue(saleId);
                movement.addBindValue(-taken.at(index).second);
                movement.addBindValue(QStringLiteral("sale"));
                movement.addBindValue(postedAt);
                movement.addBindValue(taken.at(index).first);
                if (!movement.exec()) {
                    *error = QStringLiteral("insert-movement:%1").arg(movement.lastError().text());
                    db.rollback();
                    return {};
                }
            }
        }
    }

    // The charges go last, after every medicine, so a slip reads the medicines
    // first and the delivery under them, and a sale's positions never move
    // because it carries a fare. Nothing is allocated and no movement is
    // written: a charge takes nothing off the shelf.
    for (int index = 0; index < charges.size(); ++index) {
        const Charge &charge = charges.at(index);
        QSqlQuery chargeInsert(db);
        chargeInsert.prepare(QStringLiteral("INSERT INTO sale_lines (sale_id, position, kind,"
                                            " medicine_id, name_ar, name_en, unit_ar,"
                                            " unit_price_piasters, quantity, line_total_piasters,"
                                            " override_reason) VALUES (?,?,?,?,?,?,?,?,?,?,?)"));
        chargeInsert.addBindValue(saleId);
        chargeInsert.addBindValue(lines.size() + index);
        chargeInsert.addBindValue(QStringLiteral("charge"));
        chargeInsert.addBindValue(QStringLiteral(""));
        chargeInsert.addBindValue(charge.name);
        chargeInsert.addBindValue(charge.nameEn.isNull() ? QStringLiteral("") : charge.nameEn);
        chargeInsert.addBindValue(QStringLiteral(""));
        chargeInsert.addBindValue(charge.amount);
        chargeInsert.addBindValue(1);
        chargeInsert.addBindValue(charge.amount);
        chargeInsert.addBindValue(QVariant(QVariant::String));
        if (!chargeInsert.exec()) {
            *error = QStringLiteral("insert-charge:%1").arg(chargeInsert.lastError().text());
            db.rollback();
            return {};
        }
    }

    // The delivery order that posted this sale points at it inside the same
    // transaction as the sale itself. Two writes that had to agree, done as
    // two, can be torn apart by a crash between them: a sale nobody owns, or
    // an order pointing at a sale that was rolled back - and the retry after
    // that tear posts the delivery a second time. One transaction means either
    // both are written or neither is, and a retry after a failure posts one
    // sale, not two.
    if (!deliveryOrderId.isEmpty()) {
        QSqlQuery link(db);
        link.prepare(QStringLiteral("UPDATE delivery_orders SET sale_id = ? WHERE order_id = ?"));
        link.addBindValue(saleId);
        link.addBindValue(deliveryOrderId);
        if (!link.exec() || link.numRowsAffected() != 1) {
            *error = QStringLiteral("link-delivery-sale:%1").arg(link.lastError().text());
            db.rollback();
            return {};
        }
    }

    if (ownTransaction && !db.commit()) {
        *error = QStringLiteral("commit:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }
    return saleDocument(db, saleId);
}

// A void is a document, not a deletion. It points at the sale, reverses every
// stock movement that sale made, and leaves both in the record: the sale keeps
// its number and its lines, and the day shows the sale and its reversal.
QJsonObject voidSale(QSqlDatabase &db, const QString &saleId, const QString &reasonCode,
                     const QString &reason, QString *error, bool ownTransaction)
{
    QSqlQuery sale(db);
    sale.prepare(QStringLiteral("SELECT total_piasters, line_count, posted_day"
                                " FROM sales WHERE sale_id = ?"));
    sale.addBindValue(saleId);
    if (!sale.exec() || !sale.next()) {
        *error = QStringLiteral("unknown-sale");
        return {};
    }
    const int total = sale.value(0).toInt();
    const int lineCount = sale.value(1).toInt();
    const QString saleDay = sale.value(2).toString();

    // A day that has been closed is a day the shop signed off. A void moves the
    // day's takings, so undoing a sale the close already counted would leave the
    // closed figures and the sales behind them disagreeing, and the gap would
    // look like a cashier who took it. Refused; what came back goes in as a
    // return against today, which is a correction the shop makes on purpose.
    if (!saleDay.isEmpty()) {
        QSqlQuery closed(db);
        closed.prepare(QStringLiteral("SELECT 1 FROM day_closures WHERE day = ?"));
        closed.addBindValue(saleDay);
        if (closed.exec() && closed.next()) {
            *error = QStringLiteral("day-closed:%1").arg(saleDay);
            return {};
        }
    }

    QSqlQuery existing(db);
    existing.prepare(QStringLiteral("SELECT void_id FROM sale_voids WHERE sale_id = ?"));
    existing.addBindValue(saleId);
    if (existing.exec() && existing.next()) {
        *error = QStringLiteral("already-voided");
        return {};
    }

    // A void reverses the whole sale. A sale that has already given something
    // back would be reversed a second time - the stock would return to the
    // shelf twice and the day would count the refund and the void for the same
    // units - so a sale carrying a return is not voidable. What is left of it
    // comes back as a return, the way the first part did.
    QSqlQuery returned(db);
    returned.prepare(QStringLiteral("SELECT COUNT(*) FROM sale_returns WHERE sale_id = ?"));
    returned.addBindValue(saleId);
    if (returned.exec() && returned.next() && returned.value(0).toInt() > 0) {
        *error = QStringLiteral("sale-returned");
        return {};
    }

    const QDateTime now = QDateTime::currentDateTime();
    const QString postedAt = now.toString(Qt::ISODate);
    const QString postedDay = now.date().toString(Qt::ISODate);
    const QString voidId = QStringLiteral("void-") + saleId;

    if (ownTransaction && !db.transaction()) {
        *error = QStringLiteral("cannot-start-transaction");
        return {};
    }
    // A void is a full reversal, so it refunds the whole sale the way it was
    // paid: over the terminal up to what the card took, the rest in cash.
    QString cardError;
    const int voidCardCharged = cardChargedOnSale(db, saleId, &cardError);
    if (!cardError.isEmpty()) {
        *error = cardError;
        return {};
    }
    const int voidRefundCard = qMin(total, voidCardCharged);
    const int voidRefundCash = total - voidRefundCard;
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral("INSERT INTO sale_voids (void_id, sale_id, posted_at, posted_day,"
                                  " reason, reason_code, amount_piasters, stock_movement_count,"
                                  " refund_card_piasters, refund_cash_piasters)"
                                  " VALUES (?,?,?,?,?,?,?,?,?,?)"));
    insert.addBindValue(voidId);
    insert.addBindValue(saleId);
    insert.addBindValue(postedAt);
    insert.addBindValue(postedDay);
    insert.addBindValue(reason);
    insert.addBindValue(reasonCode);
    insert.addBindValue(total);
    insert.addBindValue(lineCount);
    insert.addBindValue(voidRefundCard);
    insert.addBindValue(voidRefundCash);
    if (!insert.exec()) {
        *error = QStringLiteral("insert-void:%1").arg(insert.lastError().text());
        db.rollback();
        return {};
    }

    // The reversal: the same medicines, the same quantities, the opposite sign.
    QSqlQuery lines(db);
    lines.prepare(QStringLiteral("SELECT medicine_id, quantity, position, kind FROM sale_lines"
                                 " WHERE sale_id = ? ORDER BY position"));
    lines.addBindValue(saleId);
    if (!lines.exec()) {
        *error = QStringLiteral("read-lines:%1").arg(lines.lastError().text());
        db.rollback();
        return {};
    }
    int movementCount = 0;
    while (lines.next()) {
        const QString medicineId = lines.value(0).toString();
        const int quantity = lines.value(1).toInt();
        const int salePosition = lines.value(2).toInt();
        // A charge put nothing on the shelf, so a void takes nothing off it.
        // Its money goes back with the rest of the sale, which the void refunds
        // as a whole.
        if (lines.value(3).toString() == QLatin1String("charge"))
            continue;
        // Back to the boxes they came from, so a voided sale leaves the shelf
        // exactly as it found it, dates and all.
        QVector<QPair<QString, int>> restored;
        if (!restoreToLots(db, saleId, salePosition, quantity, &restored, error)) {
            db.rollback();
            return {};
        }
        if (restored.isEmpty()) {
            QSqlQuery movement(db);
            movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id, medicine_id,"
                                            " sale_id, quantity_delta, reason, posted_at)"
                                            " VALUES (?,?,?,?,?,?)"));
            movement.addBindValue(voidId + QStringLiteral("-") + QString::number(movementCount));
            movement.addBindValue(medicineId);
            movement.addBindValue(saleId);
            movement.addBindValue(quantity);
            movement.addBindValue(QStringLiteral("void"));
            movement.addBindValue(postedAt);
            if (!movement.exec()) {
                *error = QStringLiteral("insert-reversal:%1").arg(movement.lastError().text());
                db.rollback();
                return {};
            }
            ++movementCount;
        } else {
            for (const QPair<QString, int> &give : restored) {
                QSqlQuery movement(db);
                movement.prepare(QStringLiteral("INSERT INTO stock_movements (movement_id,"
                                                " medicine_id, sale_id, quantity_delta, reason,"
                                                " posted_at, lot_id) VALUES (?,?,?,?,?,?,?)"));
                movement.addBindValue(voidId + QStringLiteral("-")
                                      + QString::number(movementCount));
                movement.addBindValue(medicineId);
                movement.addBindValue(saleId);
                movement.addBindValue(give.second);
                movement.addBindValue(QStringLiteral("void"));
                movement.addBindValue(postedAt);
                movement.addBindValue(give.first);
                if (!movement.exec()) {
                    *error = QStringLiteral("insert-reversal:%1").arg(movement.lastError().text());
                    db.rollback();
                    return {};
                }
                ++movementCount;
            }
        }
    }
    if (ownTransaction && !db.commit()) {
        *error = QStringLiteral("commit:%1").arg(db.lastError().text());
        db.rollback();
        return {};
    }

    QJsonObject document;
    document.insert(QStringLiteral("void_id"), voidId);
    document.insert(QStringLiteral("sale_id"), saleId);
    document.insert(QStringLiteral("posted_at"), postedAt);
    document.insert(QStringLiteral("posted_day"), postedDay);
    document.insert(QStringLiteral("reason"), reason);
    document.insert(QStringLiteral("reason_code"), reasonCode);
    document.insert(QStringLiteral("amount_piasters"), total);
    document.insert(QStringLiteral("stock_movement_count"), movementCount);
    return document;
}

class Service : public QObject
{
public:
    Service(QString token) : m_token(std::move(token)) {}

    bool listen()
    {
        const QString name = dawak::shared::socketNameFor(g_dataDir);
        QLocalServer::removeServer(name); // a socket left behind by a crash
        if (!m_server.listen(name)) {
            logLine(QStringLiteral("FATAL cannot listen on %1: %2").arg(name, m_server.errorString()));
            return false;
        }
        logLine(QStringLiteral("listening on local socket %1").arg(name));
        connect(&m_server, &QLocalServer::newConnection, this, &Service::onNewConnection);
        return true;
    }

private:
    void onNewConnection()
    {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            auto *buffer = new QByteArray();
            connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer] {
                buffer->append(socket->readAll());
                if (!buffer->contains('\n'))
                    return;
                answer(socket, *buffer);
            });
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(kTokenTimeoutMs, socket, [socket] {
                if (socket->state() == QLocalSocket::ConnectedState) {
                    socket->write("{\"status\":\"refused\",\"reason\":\"timeout\"}\n");
                    socket->flush();
                    socket->disconnectFromServer();
                }
            });
        }
    }

    void answer(QLocalSocket *socket, const QByteArray &buffer)
    {
        const QString peer = socket->fullServerName();
        // A request is any JSON object with a token and a command; unlike a
        // reply it carries no status field.
        QJsonParseError parseError{};
        const int end = buffer.indexOf('\n');
        const QJsonDocument document =
            QJsonDocument::fromJson(end < 0 ? buffer : buffer.left(end), &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            logLine(QStringLiteral("refused a client on %1: unreadable request (%2)")
                        .arg(peer, parseError.errorString()));
            refuse(socket, QStringLiteral("unreadable-request"));
            return;
        }
        const QJsonObject request = document.object();
        const QString presented = request.value(QStringLiteral("token")).toString();
        if (!tokensMatch(presented, m_token)) {
            logLine(QStringLiteral("refused a client on %1: bad or missing token").arg(peer));
            refuse(socket, QStringLiteral("bad-token"));
            return;
        }
        const QString command = request.value(QStringLiteral("command")).toString();
        if (command != QLatin1String("ping")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            if (!staffAllows(db, command, request)) {
                refuse(socket, QStringLiteral("staff-access-denied"));
                return;
            }
        }
        // One attempt at a money action, counted once. The window sends a key
        // with each attempt it makes; the first arrival claims it, and the same
        // key arriving again is answered with the answer the first one got.
        m_claimKey.clear();
        const QString requestKey =
            request.value(QStringLiteral("request_key")).toString().trimmed();
        if (!requestKey.isEmpty() && dawak::shared::writesData(command)) {
            QSqlDatabase claimDb = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QSqlQuery claim(claimDb);
            claim.prepare(QStringLiteral("INSERT INTO request_keys"
                                         "(request_key, command, claimed_at) VALUES(?, ?, ?)"));
            claim.addBindValue(requestKey);
            claim.addBindValue(command);
            claim.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
            if (claim.exec()) {
                m_claimKey = requestKey;
            } else {
                QSqlQuery stored(claimDb);
                stored.prepare(QStringLiteral("SELECT reply_json FROM request_keys"
                                              " WHERE request_key = ?"));
                stored.addBindValue(requestKey);
                QString answer;
                if (stored.exec() && stored.next())
                    answer = stored.value(0).toString();
                if (answer.isEmpty()) {
                    logLine(QStringLiteral("request %1 (%2) arrived again and the first attempt "
                                           "never finished")
                                .arg(requestKey, command));
                    refuse(socket, QStringLiteral("unfinished-attempt"));
                    return;
                }
                QJsonParseError replayError{};
                const QJsonDocument replay =
                    QJsonDocument::fromJson(answer.toUtf8(), &replayError);
                if (replayError.error != QJsonParseError::NoError || !replay.isObject()) {
                    logLine(QStringLiteral("request %1 has an unreadable stored answer: %2")
                                .arg(requestKey, replayError.errorString()));
                    refuse(socket, QStringLiteral("unfinished-attempt"));
                    return;
                }
                QJsonObject replayed = replay.object();
                replayed.insert(QStringLiteral("replayed"), true);
                logLine(QStringLiteral("request %1 (%2) arrived again; answered from the first")
                            .arg(requestKey, command));
                writeLine(socket, replayed);
                return;
            }
        }
        if (command == QStringLiteral("catalogue_preview")
            || command == QStringLiteral("catalogue_import")) {
            // The preview and the write read the same file the same way, so what
            // he is shown before he presses the button is what will happen when
            // he does.
            const QString path = request.value(QStringLiteral("path")).toString();
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const bool write = command == QStringLiteral("catalogue_import");
            const dawak::service::ImportStats stats =
                dawak::service::importCatalogueCsv(path, db, write);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("file"), QFileInfo(path).fileName());
            reply.insert(QStringLiteral("rows"), stats.rowsRead);
            reply.insert(QStringLiteral("new"), stats.newRows);
            reply.insert(QStringLiteral("existing"), stats.existingRows);
            reply.insert(QStringLiteral("without_price"), stats.withoutPrice);
            reply.insert(QStringLiteral("price_changes"), stats.priceWouldChange);
            {
                // The rows behind that count, so the preview can name the
                // medicine and the two prices instead of a number to hunt for.
                QJsonArray changes;
                for (const dawak::service::ImportStats::PriceChange &change : stats.priceChanges) {
                    QJsonObject one;
                    one.insert(QStringLiteral("name"), change.name);
                    one.insert(QStringLiteral("yours"), change.yours);
                    one.insert(QStringLiteral("yours_known"), change.yoursKnown);
                    one.insert(QStringLiteral("file"), change.file);
                    one.insert(QStringLiteral("file_known"), change.fileKnown);
                    changes.append(one);
                }
                reply.insert(QStringLiteral("price_change_rows"), changes);
            }
            reply.insert(QStringLiteral("rejected"), stats.rejected);
            reply.insert(QStringLiteral("inactive"), stats.rejectedInactive);
            reply.insert(QStringLiteral("imported"), stats.imported);
            reply.insert(QStringLiteral("with_barcode"), stats.withBarcode);
            // Named apart from the other rejections: a duplicated line or a
            // barcode the shop already has is a fault in the file that a
            // pharmacist can fix, not a row he has to retype.
            reply.insert(QStringLiteral("duplicate_ids"), stats.rejectedDuplicateId);
            reply.insert(QStringLiteral("barcode_taken"), stats.rejectedBarcodeTaken);
            reply.insert(QStringLiteral("elapsed_ms"), static_cast<int>(stats.elapsedMs));
            logLine(QStringLiteral("catalogue %1: %2 rows, %3 new, %4 already there, %5 without a "
                                   "price, %6 rejected")
                        .arg(write ? QStringLiteral("import") : QStringLiteral("preview"))
                        .arg(stats.rowsRead)
                        .arg(stats.newRows)
                        .arg(stats.existingRows)
                        .arg(stats.withoutPrice)
                        .arg(stats.rejected));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("shutdown")) {
            // The window that started this process asks it to stop when it
            // closes. The answer goes out before the process goes, so the window
            // is not left waiting on a process that has already gone.
            const QJsonObject reply{{QStringLiteral("status"), QStringLiteral("ok")}};
            writeLine(socket, reply);
            socket->flush();
            socket->waitForBytesWritten(500);
            logLine(QStringLiteral("shutdown asked for by the window"));
            QTimer::singleShot(0, qApp, []() { QCoreApplication::quit(); });
            return;
        }
        if (command == QStringLiteral("search")) {
            const QString text = request.value(QStringLiteral("query")).toString();
            const int limit = qBound(1, request.value(QStringLiteral("limit")).toInt(50), 200);
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QSqlQuery count(db);
            int total = 0;
            if (count.exec(QStringLiteral("SELECT COUNT(*) FROM medicines")) && count.next())
                total = count.value(0).toInt();

            const QString folded = dawak::shared::normalizeSearchText(text);
            QSqlQuery rows(db);
            // The last column says whether the medicine has ever been counted:
            // a row in the inventory list must not look the same whether it has
            // a shelf behind it or not.
            // What the six-column grid needs, so a page of rows is one query
            // and the window never asks the service per cell: how many batches
            // a medicine has, how many sellable units are on the shelf, when
            // the nearest of them goes off, and the pack and sale-unit factors
            // that turn those units into packs and loose pieces.
            const QString today = QDate::currentDate().toString(Qt::ISODate);
            const QString columns = QStringLiteral(
                "SELECT catalogue_id, name_ar, price_piasters, barcode, sale_unit_name_ar,"
                " sale_unit_name_en, name_en,"
                " (SELECT COUNT(*) FROM stock_lots l WHERE l.medicine_id = medicines.catalogue_id),"
                // Whether another medicine carries the same Arabic name. The
                // imported Arabic names are truncated at the source, so "3 فلي"
                // is four different strengths: a row that leads with it cannot
                // be told from its neighbours.
                " (SELECT COUNT(*) FROM medicines m2 WHERE m2.name_ar = medicines.name_ar) > 1,"
                " (SELECT COUNT(*) FROM stock_lots l WHERE l.medicine_id = medicines.catalogue_id"
                "  AND l.quantity > 0),"
                " (SELECT COALESCE(SUM(l.quantity), 0) FROM stock_lots l"
                "  WHERE l.medicine_id = medicines.catalogue_id AND l.quantity > 0"
                "  AND (l.expiry_date IS NULL OR l.expiry_date >= '%1')),"
                " (SELECT MIN(l.expiry_date) FROM stock_lots l WHERE l.medicine_id ="
                "  medicines.catalogue_id AND l.quantity > 0 AND l.expiry_date IS NOT NULL),"
                " COALESCE(pack_factor, 0), COALESCE(sale_unit_factor, 0),"
                " COALESCE(pack_unit_name_ar, ''),"
                // Whether a price was ever recorded. A medicine the file carried
                // with no price, or with a zero where a price belongs, is not a
                // free medicine: it is one whose price nobody has written down
                // yet, and the till must say so rather than sell it for nothing.
                " CASE WHEN COALESCE(price_known, 1) = 1 AND price_piasters > 0 THEN 1"
                " ELSE 0 END"
                " FROM medicines").arg(today);
            if (folded.isEmpty()) {
                rows.prepare(columns + QStringLiteral(" ORDER BY search_name LIMIT ?"));
                rows.addBindValue(limit);
            } else {
                rows.prepare(columns + QStringLiteral(" WHERE search_name >= ? AND search_name < ?"
                                                      " ORDER BY search_name LIMIT ?"));
                rows.addBindValue(folded);
                rows.addBindValue(folded + QChar(0xFFFF));
                rows.addBindValue(limit);
            }

            // Prefix first, because the index makes it a range scan. If that
            // finds nothing, fall back to a substring match: a shop assistant
            // types "بنادول" for "بانادول" and the prefix scan alone would tell
            // them the medicine does not exist. The fallback measured at about a
            // millisecond over 25,000 rows, so it costs nothing to be forgiving.
            // The first row is read where it is found. Stepping back with
            // previous() after peeking at it lost a search that matched exactly
            // one medicine - a barcode typed at the counter returned nothing at
            // all, because the driver could not step backwards onto the row it
            // had just read.
            QJsonArray items;
            auto appendRow = [&items](QSqlQuery &query) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), query.value(0).toString());
                item.insert(QStringLiteral("name"), query.value(1).toString());
                item.insert(QStringLiteral("price_piasters"), query.value(2).toInt());
                item.insert(QStringLiteral("barcode"), query.value(3).toString());
                item.insert(QStringLiteral("unit"), query.value(4).toString());
                item.insert(QStringLiteral("unit_en"), query.value(5).toString());
                // The English name is its own column in the export, and the
                // screen reads the name in the language it is in rather than
                // showing Arabic in an English window.
                item.insert(QStringLiteral("name_en"), query.value(6).toString());
                item.insert(QStringLiteral("tracked"), query.value(7).toInt() > 0);
                item.insert(QStringLiteral("name_ar_shared"), query.value(8).toInt() > 0);
                // The grid's own facts, one query for the whole page.
                item.insert(QStringLiteral("batch_count"), query.value(9).toInt());
                item.insert(QStringLiteral("on_hand"), query.value(10).toInt());
                item.insert(QStringLiteral("nearest_expiry"), query.value(11).toString());
                item.insert(QStringLiteral("pack_factor"), query.value(12).toInt());
                item.insert(QStringLiteral("sale_unit_factor"), query.value(13).toInt());
                item.insert(QStringLiteral("pack_unit"), query.value(14).toString());
                item.insert(QStringLiteral("price_known"), query.value(15).toInt() > 0);
                items.append(item);
            };
            bool searched = rows.exec();
            bool fallbackUsed = false;
            bool haveFirstRow = searched && rows.next();

            // A barcode scanned or typed at the counter has to find its one
            // medicine. The search column holds names only, so a barcode is
            // looked up as itself before the name search: a barcode is a whole
            // number, and a name search would only ever miss it.
            bool digitsOnly = !text.trimmed().isEmpty();
            for (const QChar ch : text.trimmed()) {
                if (!ch.isDigit()) {
                    digitsOnly = false;
                    break;
                }
            }
            if (digitsOnly && !haveFirstRow) {
                QSqlQuery byBarcode(db);
                byBarcode.prepare(columns + QStringLiteral(" WHERE barcode = ? LIMIT ?"));
                byBarcode.addBindValue(text.trimmed());
                byBarcode.addBindValue(limit);
                if (byBarcode.exec() && byBarcode.next()) {
                    rows = byBarcode;
                    searched = true;
                    haveFirstRow = true;
                    fallbackUsed = false;
                }
            }
            if (searched && !folded.isEmpty() && !haveFirstRow) {
                fallbackUsed = true;
                rows.finish();
                QSqlQuery like(db);
                like.prepare(columns + QStringLiteral(" WHERE search_name LIKE ? OR barcode = ?"
                                                      " ORDER BY search_name LIMIT ?"));
                like.addBindValue(QStringLiteral("%") + folded + QStringLiteral("%"));
                like.addBindValue(text.trimmed());
                like.addBindValue(limit);
                rows = like;
                searched = rows.exec();
                haveFirstRow = searched && rows.next();
            }

            if (searched) {
                if (haveFirstRow)
                    appendRow(rows);
                while (rows.next())
                    appendRow(rows);
            } else {
                logLine(QStringLiteral("search failed: %1").arg(rows.lastError().text()));
            }

            QJsonObject ok;
            ok.insert(QStringLiteral("status"), QStringLiteral("ok"));
            ok.insert(QStringLiteral("query"), text);
            ok.insert(QStringLiteral("catalogue_size"), total);
            ok.insert(QStringLiteral("returned"), items.size());
            ok.insert(QStringLiteral("rows"), items);
            ok.insert(QStringLiteral("substring_fallback"), fallbackUsed);
            logLine(QStringLiteral("search '%1' returned %2 of %3%4")
                        .arg(text)
                        .arg(items.size())
                        .arg(total)
                        .arg(fallbackUsed ? QStringLiteral(" (substring fallback)") : QString()));
            writeLine(socket, ok);
            return;
        }
        if (command == QStringLiteral("post_sale")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString branch = request.value(QStringLiteral("branch")).toString();
            if (branch.isEmpty())
                branch = QStringLiteral("main");
            QString failure;
            const QJsonObject document =
                postSale(db, request.value(QStringLiteral("lines")).toArray(), branch,
                         request.value(QStringLiteral("payments")).toArray(),
                         request.value(QStringLiteral("payment")).toObject(),
                         request.value(QStringLiteral("customer_id")).toString(),
                         currentStaffId(db), &failure);
            if (document.isEmpty()) {
                logLine(QStringLiteral("sale refused: %1").arg(failure));
                QJsonObject reply;
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("sale"), document);
            logLine(QStringLiteral("sale %1 posted: %2 lines, %3 units, %4 piastres")
                        .arg(document.value(QStringLiteral("sale_id")).toString())
                        .arg(document.value(QStringLiteral("line_count")).toInt())
                        .arg(document.value(QStringLiteral("unit_count")).toInt())
                        .arg(document.value(QStringLiteral("total_piasters")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("medicine_get")) {
            // One medicine, with every field the form shows. The catalogue grid
            // carries only what a row can draw - name, pack, discount, expiry,
            // barcode - so the record itself is read when someone opens it.
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString medicineId =
                request.value(QStringLiteral("medicine_id")).toString().trimmed();
            QJsonObject reply;
            auto refuseWith = [&](const QString &why) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), why);
                writeLine(socket, reply);
            };
            if (medicineId.isEmpty()) {
                refuseWith(QStringLiteral("id-required"));
                return;
            }
            QSqlQuery query(db);
            query.prepare(QStringLiteral(
                "SELECT catalogue_id, name_ar, name_en, scientific_name, manufacturer,"
                " drug_class, route, barcode, price_piasters, price_source, price_source_date,"
                " CASE WHEN COALESCE(price_known, 1) = 1 AND price_piasters > 0 THEN 1 ELSE 0 END"
                " FROM medicines WHERE catalogue_id = ? LIMIT 1"));
            query.addBindValue(medicineId);
            if (!query.exec()) {
                refuseWith(QStringLiteral("read-failed: ") + query.lastError().text());
                return;
            }
            if (!query.next()) {
                refuseWith(QStringLiteral("no-such-medicine"));
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("medicine_id"), query.value(0).toString());
            reply.insert(QStringLiteral("name_ar"), query.value(1).toString());
            reply.insert(QStringLiteral("name_en"), query.value(2).toString());
            reply.insert(QStringLiteral("scientific_name"), query.value(3).toString());
            reply.insert(QStringLiteral("manufacturer"), query.value(4).toString());
            reply.insert(QStringLiteral("drug_class"), query.value(5).toString());
            reply.insert(QStringLiteral("route"), query.value(6).toString());
            reply.insert(QStringLiteral("barcode"), query.value(7).toString());
            reply.insert(QStringLiteral("price_piasters"), query.value(8).toInt());
            reply.insert(QStringLiteral("price_source"), query.value(9).toString());
            reply.insert(QStringLiteral("price_source_date"), query.value(10).toString());
            // A medicine whose price was never recorded opens with an empty
            // price box. Filling it with 0.00 offers a price the shop never
            // set, and a saved form would then carry it as one.
            reply.insert(QStringLiteral("price_known"), query.value(11).toInt() > 0);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("medicine_save")) {
            // A medicine the shop adds itself. The catalogue import fills the
            // table in bulk; this is the one-record path from the products
            // screen, and it takes the same fields the import does.
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString nameAr = request.value(QStringLiteral("name_ar")).toString().trimmed();
            const QString nameEn = request.value(QStringLiteral("name_en")).toString().trimmed();
            const QString scientific =
                request.value(QStringLiteral("scientific_name")).toString().trimmed();
            const QString manufacturer =
                request.value(QStringLiteral("manufacturer")).toString().trimmed();
            const QString drugClass = request.value(QStringLiteral("drug_class")).toString().trimmed();
            const QString route = request.value(QStringLiteral("route")).toString().trimmed();
            const QString barcode = request.value(QStringLiteral("barcode")).toString().trimmed();
            const int price = request.value(QStringLiteral("price_piasters")).toInt();
            QJsonObject reply;
            auto refuseWith = [&](const QString &why) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), why);
                logLine(QStringLiteral("medicine refused: %1").arg(why));
                writeLine(socket, reply);
            };
            // A medicine with no name cannot be searched for or sold, and a
            // negative price is a typo, not a price.
            if (nameAr.isEmpty() && nameEn.isEmpty()) {
                refuseWith(QStringLiteral("name-required"));
                return;
            }
            if (price < 0) {
                refuseWith(QStringLiteral("price-negative"));
                return;
            }
            // A record being edited may keep its own barcode: the clash is with
            // another medicine, not with the row the pharmacist has open.
            const QString editingId =
                request.value(QStringLiteral("medicine_id")).toString().trimmed();
            if (!barcode.isEmpty()) {
                QSqlQuery clash(db);
                clash.prepare(QStringLiteral(
                    "SELECT catalogue_id FROM medicines WHERE barcode = ?"
                    " AND catalogue_id <> ? LIMIT 1"));
                clash.addBindValue(barcode);
                clash.addBindValue(editingId);
                if (clash.exec() && clash.next()) {
                    refuseWith(QStringLiteral("barcode-in-use"));
                    return;
                }
            }
            const QString searchName =
                (nameAr + QLatin1Char(' ') + nameEn).simplified().toLower();
            if (!editingId.isEmpty()) {
                // An existing medicine. The price keeps its recorded origin
                // unless the number changed: a price the shop retyped is the
                // shop's price, and saying so is the difference between a figure
                // that can be trusted and one whose origin nobody remembers.
                const QString today = QDate::currentDate().toString(Qt::ISODate);
                QSqlQuery update(db);
                update.prepare(QStringLiteral(
                    "UPDATE medicines SET name_ar = ?, name_en = ?, scientific_name = ?,"
                    " manufacturer = ?, drug_class = ?, route = ?, barcode = ?,"
                    " price_piasters = ?,"
                    " price_source = CASE WHEN price_piasters = ? THEN price_source"
                    " ELSE 'entered' END,"
                    " price_source_date = CASE WHEN price_piasters = ? THEN price_source_date"
                    " ELSE ? END,"
                    " search_name = ?, is_active = 1 WHERE catalogue_id = ?"));
                update.addBindValue(nameAr);
                update.addBindValue(nameEn);
                update.addBindValue(scientific);
                update.addBindValue(manufacturer);
                update.addBindValue(drugClass);
                update.addBindValue(route);
                update.addBindValue(barcode);
                update.addBindValue(price);
                update.addBindValue(price);
                update.addBindValue(price);
                update.addBindValue(today);
                update.addBindValue(searchName);
                update.addBindValue(editingId);
                if (!update.exec()) {
                    refuseWith(QStringLiteral("write-failed: ") + update.lastError().text());
                    return;
                }
                if (update.numRowsAffected() == 0) {
                    refuseWith(QStringLiteral("no-such-medicine"));
                    return;
                }
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("medicine_id"), editingId);
                reply.insert(QStringLiteral("updated"), true);
                logLine(QStringLiteral("medicine updated: %1").arg(editingId));
                writeLine(socket, reply);
                return;
            }
            const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QSqlQuery write(db);
            write.prepare(QStringLiteral(
                "INSERT INTO medicines (catalogue_id, name_ar, name_en, scientific_name,"
                " manufacturer, drug_class, route, barcode, price_piasters, price_source,"
                " price_source_date, is_active, search_name, imported_at)"
                " VALUES (?,?,?,?,?,?,?,?,?,?,?,1,?,?)"));
            write.addBindValue(id);
            write.addBindValue(nameAr);
            write.addBindValue(nameEn);
            write.addBindValue(scientific);
            write.addBindValue(manufacturer);
            write.addBindValue(drugClass);
            write.addBindValue(route);
            write.addBindValue(barcode);
            write.addBindValue(price);
            // The price came from the shop, not from a supplier file: saying so
            // is the difference between a figure the shop can trust and one
            // whose origin nobody remembers.
            write.addBindValue(QStringLiteral("entered"));
            write.addBindValue(QDate::currentDate().toString(Qt::ISODate));
            write.addBindValue(searchName);
            write.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
            if (!write.exec()) {
                refuseWith(QStringLiteral("write-failed: ")
                           + write.lastError().text());
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("medicine_id"), id);
            logLine(QStringLiteral("medicine saved: %1").arg(id));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("medicine_price")) {
            // One medicine's price, from the till. A medicine that came from the
            // catalogue with no price cannot be rung, and the person holding it
            // at the counter is the person who knows what it costs. Only the
            // price is written: the name, the barcode and the stock are not this
            // screen's business.
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString medicineId =
                request.value(QStringLiteral("medicine_id")).toString().trimmed();
            const int price = request.value(QStringLiteral("price_piasters")).toInt();
            QJsonObject reply;
            auto refuseWith = [&](const QString &why) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), why);
                logLine(QStringLiteral("medicine_price refused: %1").arg(why));
                writeLine(socket, reply);
            };
            if (medicineId.isEmpty()) {
                refuseWith(QStringLiteral("no-medicine"));
                return;
            }
            // A price of zero is the same as no price: the till would still have
            // nothing to charge, and a free medicine is a decision, not a typo.
            if (price <= 0) {
                refuseWith(QStringLiteral("price-not-positive"));
                return;
            }
            QSqlQuery update(db);
            update.prepare(QStringLiteral(
                "UPDATE medicines SET price_piasters = ?, price_known = 1,"
                " price_source = 'entered', price_source_date = ? WHERE catalogue_id = ?"));
            update.addBindValue(price);
            update.addBindValue(QDate::currentDate().toString(Qt::ISODate));
            update.addBindValue(medicineId);
            if (!update.exec()) {
                refuseWith(QStringLiteral("write-failed: ") + update.lastError().text());
                return;
            }
            if (update.numRowsAffected() == 0) {
                refuseWith(QStringLiteral("no-such-medicine"));
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("medicine_id"), medicineId);
            reply.insert(QStringLiteral("price_piasters"), price);
            logLine(QStringLiteral("medicine price set: %1 = %2").arg(medicineId).arg(price));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("customer_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject customer = saveCustomer(db, request, &failure);
            QJsonObject reply;
            if (customer.isEmpty()) {
                logLine(QStringLiteral("customer refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("customer"), customer);
            logLine(QStringLiteral("customer saved: %1")
                        .arg(customer.value(QStringLiteral("customer_id")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("customer_find")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            int limit = request.value(QStringLiteral("limit")).toInt();
            if (limit <= 0)
                limit = 20;
            const QJsonArray found =
                findCustomers(db, request.value(QStringLiteral("query")).toString(), limit, &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("customers"), found);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("customer_history")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            int limit = request.value(QStringLiteral("limit")).toInt();
            if (limit <= 0)
                limit = 5;
            const QJsonArray history =
                customerHistory(db, request.value(QStringLiteral("customer_id")).toString(), limit,
                                &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("sales"), history);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("customer_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QJsonObject customer =
                customerDocument(db, request.value(QStringLiteral("customer_id")).toString());
            QJsonObject reply;
            if (customer.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("unknown-customer:%1")
                                 .arg(request.value(QStringLiteral("customer_id")).toString()));
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("customer"), customer);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("supplier_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject supplier = saveSupplier(db, request, &failure);
            QJsonObject reply;
            if (supplier.isEmpty()) {
                logLine(QStringLiteral("supplier refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("supplier"), supplier);
            logLine(QStringLiteral("supplier saved: %1")
                        .arg(supplier.value(QStringLiteral("supplier_id")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("supplier_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            int limit = request.value(QStringLiteral("limit")).toInt();
            if (limit <= 0)
                limit = 200;
            QString failure;
            const QJsonArray found =
                findSuppliers(db, request.value(QStringLiteral("query")).toString(), limit, &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("suppliers"), found);
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("supplier_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QJsonObject supplier =
                supplierDocument(db, request.value(QStringLiteral("supplier_id")).toString());
            QJsonObject reply;
            if (supplier.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("unknown-supplier:%1")
                                 .arg(request.value(QStringLiteral("supplier_id")).toString()));
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("supplier"), supplier);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("finance_summary")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString day = request.value(QStringLiteral("day")).toString();
            if (day.isEmpty())
                day = QDate::currentDate().toString(Qt::ISODate);
            QString failure;
            const QJsonObject summary = financeSummary(db, day, &failure);
            QJsonObject reply;
            if (summary.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("error"));
                reply.insert(QStringLiteral("reason"),
                             failure.isEmpty() ? QStringLiteral("finance-read-failed") : failure);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("summary"), summary);
            }
            writeLine(socket, reply);
            return;
        }
        // What a day's close would say before it is signed: the figure the
        // program works out, where that figure starts, and what the day moved.
        if (command == QStringLiteral("day_close_preview")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString day = request.value(QStringLiteral("day")).toString().trimmed();
            if (day.isEmpty())
                day = QDate::currentDate().toString(Qt::ISODate);
            QString failure;
            QJsonObject figures = dayCloseFigures(db, day, &failure);
            if (figures.isEmpty()) {
                QJsonObject reply;
                reply.insert(QStringLiteral("status"), QStringLiteral("error"));
                reply.insert(QStringLiteral("reason"),
                             failure.isEmpty() ? QStringLiteral("finance-read-failed") : failure);
                writeLine(socket, reply);
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("preview"), figures);
            QSqlQuery closed(db);
            closed.prepare(QStringLiteral("SELECT%1 FROM day_closures WHERE day = ?")
                               .arg(QLatin1String(kClosureColumns)));
            closed.addBindValue(day);
            if (closed.exec() && closed.next())
                reply.insert(QStringLiteral("closed"), dayClosureRow(closed));
            else
                reply.insert(QStringLiteral("closed"), QJsonValue());
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        // Closing a day stores what the program expected, what the shop counted
        // and the difference. A day is closed once: a second close is refused,
        // because a close that can be quietly replaced is not a record of
        // anything.
        if (command == QStringLiteral("day_close_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            // A close with no day named is today's: the window closes the day it
            // is looking at, and the shop should not have to type a date to do
            // the thing it does every night.
            QString day = request.value(QStringLiteral("day")).toString().trimmed();
            if (day.isEmpty())
                day = QDate::currentDate().toString(Qt::ISODate);
            const QDate date = QDate::fromString(day, Qt::ISODate);
            QString refusal;
            if (!date.isValid())
                refusal = QStringLiteral("bad-day");
            else if (date > QDate::currentDate())
                refusal = QStringLiteral("day-not-yet");
            // The window sends the amount as a number of piasters and a test
            // sends it as text; both are the same figure, so both are read.
            bool countedOk = false;
            const QJsonValue countedValue =
                request.value(QStringLiteral("counted_cash_piasters"));
            int counted = 0;
            if (countedValue.isDouble()) {
                counted = countedValue.toInt();
                countedOk = true;
            } else {
                counted = countedValue.toString().toInt(&countedOk);
            }
            if (refusal.isEmpty() && (!countedOk || counted < 0))
                refusal = QStringLiteral("bad-counted-cash");
            QJsonObject stored;
            if (refusal.isEmpty()) {
                QSqlQuery existing(db);
                existing.prepare(QStringLiteral("SELECT 1 FROM day_closures WHERE day = ?"));
                existing.addBindValue(day);
                if (existing.exec() && existing.next())
                    refusal = QStringLiteral("day-already-closed");
            }
            if (refusal.isEmpty()) {
                QString failure;
                const QJsonObject figures = dayCloseFigures(db, day, &failure);
                const int expected =
                    figures.value(QStringLiteral("expected_cash_piasters")).toInt();
                const QString staffId = request.value(QStringLiteral("staff_id")).toString();
                QString staffName = request.value(QStringLiteral("staff_name")).toString().trimmed();
                if (staffName.isEmpty() && !staffId.isEmpty()) {
                    QSqlQuery person(db);
                    person.prepare(QStringLiteral("SELECT name FROM staff WHERE staff_id = ?"));
                    person.addBindValue(staffId);
                    if (person.exec() && person.next())
                        staffName = person.value(0).toString();
                }
                // An empty QString binds as SQL NULL, and these columns are
                // NOT NULL: a close with no note and no one signed in is an
                // empty string, not an absent one.
                QString note = request.value(QStringLiteral("note")).toString().trimmed();
                if (note.isNull())
                    note = QStringLiteral("");
                if (staffName.isNull())
                    staffName = QStringLiteral("");
                QString staffKey = staffId;
                if (staffKey.isNull())
                    staffKey = QStringLiteral("");
                QSqlQuery insert(db);
                insert.prepare(QStringLiteral(
                    "INSERT INTO day_closures (day, expected_cash_piasters, counted_cash_piasters,"
                    " difference_piasters, note, closed_at, staff_id, staff_name)"
                    " VALUES (?,?,?,?,?,?,?,?)"));
                insert.addBindValue(day);
                insert.addBindValue(expected);
                insert.addBindValue(counted);
                insert.addBindValue(counted - expected);
                insert.addBindValue(note);
                insert.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
                insert.addBindValue(staffKey);
                insert.addBindValue(staffName);
                if (!insert.exec()) {
                    logLine(QStringLiteral("day close refused: %1").arg(insert.lastError().text()));
                    refusal = QStringLiteral("day-close-failed");
                } else {
                    QSqlQuery read(db);
                    read.prepare(QStringLiteral("SELECT%1 FROM day_closures WHERE day = ?")
                                     .arg(QLatin1String(kClosureColumns)));
                    read.addBindValue(day);
                    if (read.exec() && read.next())
                        stored = dayClosureRow(read);
                    logLine(QStringLiteral("day %1 closed at %2 counted, %3 expected")
                                .arg(day)
                                .arg(counted)
                                .arg(expected));
                }
            }
            QJsonObject reply;
            if (stored.isEmpty()) {
                logLine(QStringLiteral("day close refused: %1").arg(refusal));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), refusal);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("closure"), stored);
            }
            writeLine(socket, reply);
            return;
        }
        // The period's movements as one file the accountant opens in Excel: every
        // sale, void, return, purchase and expense with its date, its reference
        // and its money, in the order it happened. Nothing is summarised and
        // nothing is left out, because a ledger with holes in it is worse than no
        // ledger at all.
        if (command == QStringLiteral("accountant_export")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString from = request.value(QStringLiteral("from")).toString().trimmed();
            const QString to = request.value(QStringLiteral("to")).toString().trimmed();
            QString path = request.value(QStringLiteral("path")).toString().trimmed();
            const bool arabic =
                request.value(QStringLiteral("lang")).toString() == QLatin1String("ar");
            const QDate fromDate = QDate::fromString(from, Qt::ISODate);
            const QDate toDate = QDate::fromString(to, Qt::ISODate);
            QString refusal;
            if (!fromDate.isValid() || !toDate.isValid())
                refusal = QStringLiteral("bad-period");
            else if (fromDate > toDate)
                refusal = QStringLiteral("period-backwards");
            if (refusal.isEmpty() && path.isEmpty()) {
                const QString folder = QDir(g_dataDir).filePath(QStringLiteral("exports"));
                QDir().mkpath(folder);
                path = QDir(folder).filePath(
                    QStringLiteral("dawak-%1-%2.csv").arg(from, to));
            }
            struct Line
            {
                QString day;
                QString kind;
                QString reference;
                QString description;
                int in = 0;
                int out = 0;
                QString payment;
                QString staff;
            };
            QVector<Line> lines;
            if (refusal.isEmpty()) {
                QSqlQuery sales(db);
                sales.prepare(QStringLiteral(
                    "SELECT s.posted_day, s.number, s.line_count, s.total_piasters,"
                    " s.payment_method, (SELECT name FROM staff WHERE staff_id = s.staff_id)"
                    " FROM sales s WHERE s.posted_day >= ? AND s.posted_day <= ?"));
                sales.addBindValue(from);
                sales.addBindValue(to);
                if (!sales.exec()) {
                    logLine(QStringLiteral("accountant export: sales unreadable: %1")
                                .arg(sales.lastError().text()));
                    refusal = QStringLiteral("export-failed");
                } else {
                    while (sales.next()) {
                        Line line;
                        line.day = sales.value(0).toString();
                        line.kind = arabic ? QStringLiteral("بيع") : QStringLiteral("sale");
                        line.reference = QString::number(sales.value(1).toInt());
                        // How many lines the sale had, counted the way each
                        // language counts: Arabic has a dual and a plural of its
                        // own, and "1 lines" is not English either.
                        const int lineCount = sales.value(2).toInt();
                        if (!arabic) {
                            line.description = lineCount == 1
                                                   ? QStringLiteral("1 line")
                                                   : QStringLiteral("%1 lines").arg(lineCount);
                        } else if (lineCount == 1) {
                            line.description = QStringLiteral("صنف واحد");
                        } else if (lineCount == 2) {
                            line.description = QStringLiteral("صنفان");
                        } else if (lineCount >= 3 && lineCount <= 10) {
                            line.description = QStringLiteral("%1 أصناف").arg(lineCount);
                        } else {
                            line.description = QStringLiteral("%1 صنفًا").arg(lineCount);
                        }
                        line.in = sales.value(3).toInt();
                        // The payment in the words the shop uses, not the key the
                        // database keeps: "cash" on the accountant's sheet is a
                        // word he has to translate back to himself.
                        const QString method = sales.value(4).toString();
                        if (arabic) {
                            line.payment = method == QLatin1String("card")
                                               ? QStringLiteral("بطاقة")
                                               : QStringLiteral("نقدي");
                        } else {
                            line.payment = method;
                        }
                        line.staff = sales.value(5).toString();
                        lines.append(line);
                    }
                }
                QSqlQuery voids(db);
                voids.prepare(QStringLiteral(
                    "SELECT v.posted_day, s.number, v.amount_piasters, v.reason FROM sale_voids v"
                    " LEFT JOIN sales s ON s.sale_id = v.sale_id"
                    " WHERE v.posted_day >= ? AND v.posted_day <= ?"));
                voids.addBindValue(from);
                voids.addBindValue(to);
                if (!voids.exec()) {
                    logLine(QStringLiteral("accountant export: voids unreadable: %1")
                                .arg(voids.lastError().text()));
                    refusal = QStringLiteral("export-failed");
                } else {
                    while (voids.next()) {
                        Line line;
                        line.day = voids.value(0).toString();
                        line.kind = arabic ? QStringLiteral("إلغاء بيع")
                                           : QStringLiteral("void");
                        line.reference = QString::number(voids.value(1).toInt());
                        line.description = voids.value(3).toString();
                        line.out = voids.value(2).toInt();
                        lines.append(line);
                    }
                }
                QSqlQuery returns(db);
                returns.prepare(QStringLiteral(
                    "SELECT r.posted_day, s.number, r.amount_piasters, r.reason FROM sale_returns r"
                    " LEFT JOIN sales s ON s.sale_id = r.sale_id"
                    " WHERE r.posted_day >= ? AND r.posted_day <= ?"));
                returns.addBindValue(from);
                returns.addBindValue(to);
                if (!returns.exec()) {
                    logLine(QStringLiteral("accountant export: returns unreadable: %1")
                                .arg(returns.lastError().text()));
                    refusal = QStringLiteral("export-failed");
                } else {
                    while (returns.next()) {
                        Line line;
                        line.day = returns.value(0).toString();
                        line.kind = arabic ? QStringLiteral("مرتجع")
                                           : QStringLiteral("return");
                        line.reference = QString::number(returns.value(1).toInt());
                        line.description = returns.value(3).toString();
                        line.out = returns.value(2).toInt();
                        lines.append(line);
                    }
                }
                QSqlQuery purchases(db);
                purchases.prepare(QStringLiteral(
                    "SELECT substr(received_at, 1, 10),"
                    " (SELECT name FROM suppliers WHERE supplier_id = purchase_orders.supplier_id),"
                    " paid_piasters, note FROM purchase_orders WHERE status = 'received'"
                    " AND substr(received_at, 1, 10) >= ? AND substr(received_at, 1, 10) <= ?"));
                purchases.addBindValue(from);
                purchases.addBindValue(to);
                if (!purchases.exec()) {
                    logLine(QStringLiteral("accountant export: purchases unreadable: %1")
                                .arg(purchases.lastError().text()));
                    refusal = QStringLiteral("export-failed");
                } else {
                    while (purchases.next()) {
                        Line line;
                        line.day = purchases.value(0).toString();
                        line.kind = arabic ? QStringLiteral("مشتريات")
                                           : QStringLiteral("purchase");
                        // The supplier is the reference the shop knows a purchase
                        // by; the order's own id is a string of letters nobody at
                        // the shop would recognise on paper.
                        line.reference = purchases.value(1).toString();
                        line.description = purchases.value(3).toString();
                        line.out = purchases.value(2).toInt();
                        lines.append(line);
                    }
                }
                QSqlQuery expenses(db);
                expenses.prepare(QStringLiteral(
                    "SELECT spent_day, category, amount_piasters, note FROM expenses"
                    " WHERE spent_day >= ? AND spent_day <= ?"));
                expenses.addBindValue(from);
                expenses.addBindValue(to);
                if (!expenses.exec()) {
                    logLine(QStringLiteral("accountant export: expenses unreadable: %1")
                                .arg(expenses.lastError().text()));
                    refusal = QStringLiteral("export-failed");
                } else {
                    while (expenses.next()) {
                        Line line;
                        line.day = expenses.value(0).toString();
                        line.kind = arabic ? QStringLiteral("مصروف")
                                           : QStringLiteral("expense");
                        const QString category = expenses.value(1).toString();
                        // The category in the words the shop reads on its own
                        // screen; the stored key is Latin and means nothing to
                        // an accountant holding the file.
                        if (arabic) {
                            if (category == QLatin1String("rent"))
                                line.reference = QStringLiteral("إيجار");
                            else if (category == QLatin1String("wages"))
                                line.reference = QStringLiteral("أجور");
                            else if (category == QLatin1String("electricity"))
                                line.reference = QStringLiteral("كهرباء");
                            else
                                line.reference = QStringLiteral("أخرى");
                        } else {
                            line.reference = category;
                        }
                        line.description = expenses.value(3).toString();
                        line.out = expenses.value(2).toInt();
                        lines.append(line);
                    }
                }
            }
            if (refusal.isEmpty() && lines.isEmpty())
                refusal = QStringLiteral("nothing-to-export");
            int totalIn = 0;
            int totalOut = 0;
            if (refusal.isEmpty()) {
                std::sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) {
                    return a.day < b.day;
                });
                QFile file(path);
                if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    refusal = QStringLiteral("export-unwritable");
                } else {
                    // The byte-order mark is what makes Excel read the Arabic
                    // headers as Arabic instead of as a row of punctuation.
                    file.write("\xEF\xBB\xBF");
                    QString csv;
                    const QStringList headers =
                        arabic ? QStringList{QStringLiteral("التاريخ"), QStringLiteral("النوع"),
                                             QStringLiteral("المرجع"), QStringLiteral("البيان"),
                                             QStringLiteral("داخل"), QStringLiteral("خارج"),
                                             QStringLiteral("طريقة الدفع"), QStringLiteral("الموظف")}
                               : QStringList{QStringLiteral("Date"), QStringLiteral("Kind"),
                                             QStringLiteral("Reference"),
                                             QStringLiteral("Description"),
                                             QStringLiteral("In"), QStringLiteral("Out"),
                                             QStringLiteral("Payment"), QStringLiteral("Staff")};
                    QStringList headerFields;
                    for (const QString &header : headers)
                        headerFields << csvField(header);
                    csv += headerFields.join(QLatin1Char(',')) + QLatin1Char('\n');
                    for (const Line &line : lines) {
                        totalIn += line.in;
                        totalOut += line.out;
                        QStringList fields;
                        fields << csvField(line.day) << csvField(line.kind)
                               << csvField(line.reference)
                               << csvField(line.description) << csvField(csvMoney(line.in))
                               << csvField(csvMoney(line.out)) << csvField(line.payment)
                               << csvField(line.staff);
                        csv += fields.join(QLatin1Char(',')) + QLatin1Char('\n');
                    }
                    file.write(csv.toUtf8());
                    file.close();
                }
            }
            QJsonObject reply;
            if (!refusal.isEmpty()) {
                logLine(QStringLiteral("accountant export refused: %1").arg(refusal));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), refusal);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("path"), path);
            reply.insert(QStringLiteral("rows"), lines.size());
            reply.insert(QStringLiteral("in_piasters"), totalIn);
            reply.insert(QStringLiteral("out_piasters"), totalOut);
            logLine(QStringLiteral("accountant export written: %1 rows to %2")
                        .arg(lines.size())
                        .arg(path));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("day_close_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            int limit = request.value(QStringLiteral("limit")).toString().toInt();
            if (limit <= 0 || limit > 60)
                limit = 14;
            QJsonArray closures;
            QSqlQuery rows(db);
            rows.prepare(QStringLiteral("SELECT%1 FROM day_closures ORDER BY day DESC LIMIT %2")
                             .arg(QLatin1String(kClosureColumns))
                             .arg(limit));
            if (rows.exec()) {
                while (rows.next())
                    closures.append(dayClosureRow(rows));
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("closures"), closures);
            writeLine(socket, reply);
            return;
        }
        // What a count of one medicine would be compared against, and what the
        // last count of it found. The card shows this before a figure is typed,
        // so the shop is never asked to count against a number it cannot see.
        if (command == QStringLiteral("stock_take_preview")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            QSqlQuery count(db);
            if (count.exec(QStringLiteral("SELECT COUNT(*) FROM stock_takes")) && count.next())
                reply.insert(QStringLiteral("takes"), count.value(0).toInt());
            QSqlQuery last(db);
            last.prepare(QStringLiteral("SELECT%1 FROM stock_takes ORDER BY taken_at DESC,"
                                        " rowid DESC LIMIT 1").arg(QLatin1String(kTakeColumns)));
            if (last.exec() && last.next())
                reply.insert(QStringLiteral("last_take"),
                             takeWithLines(db, last.value(0).toString(), 200));
            else
                reply.insert(QStringLiteral("last_take"), QJsonValue());
            const QString medicineId =
                request.value(QStringLiteral("medicine_id")).toString().trimmed();
            if (!medicineId.isEmpty()) {
                QJsonObject line;
                line.insert(QStringLiteral("medicine_id"), medicineId);
                line.insert(QStringLiteral("name"), takeLineName(db, medicineId));
                QString quantityError;
                const int systemOnShelf = systemQuantity(db, medicineId, &quantityError);
                if (quantityError.isEmpty())
                    line.insert(QStringLiteral("system_quantity"), systemOnShelf);
                else
                    line.insert(QStringLiteral("system_error"), quantityError);
                const QString today = QDate::currentDate().toString(Qt::ISODate);
                QSqlQuery expired(db);
                expired.prepare(QStringLiteral(
                    "SELECT COALESCE(SUM(quantity), 0) FROM stock_lots"
                    " WHERE medicine_id = ? AND expiry_date IS NOT NULL AND expiry_date < ?"));
                expired.addBindValue(medicineId);
                expired.addBindValue(today);
                line.insert(QStringLiteral("expired_units"),
                            (expired.exec() && expired.next()) ? expired.value(0).toInt() : 0);
                QSqlQuery previous(db);
                previous.prepare(QStringLiteral(
                    "SELECT t.taken_at, l.counted_quantity, l.difference_units"
                    " FROM stock_take_lines l JOIN stock_takes t ON t.take_id = l.take_id"
                    " WHERE l.medicine_id = ? ORDER BY t.taken_at DESC, t.rowid DESC LIMIT 1"));
                previous.addBindValue(medicineId);
                if (previous.exec() && previous.next()) {
                    QJsonObject prior;
                    prior.insert(QStringLiteral("taken_at"), previous.value(0).toString());
                    prior.insert(QStringLiteral("counted_quantity"), previous.value(1).toInt());
                    prior.insert(QStringLiteral("difference_units"), previous.value(2).toInt());
                    line.insert(QStringLiteral("last_count"), prior);
                } else {
                    line.insert(QStringLiteral("last_count"), QJsonValue());
                }
                reply.insert(QStringLiteral("line"), line);
            }
            writeLine(socket, reply);
            return;
        }
        // Recording a count. The system figure is read at the moment of the
        // save, not taken from the window: a sale made while the count was being
        // typed has already moved the shelf, and the difference has to be
        // against what the shelf holds now.
        if (command == QStringLiteral("stock_take_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QJsonArray linesIn = request.value(QStringLiteral("lines")).toArray();
            QString refusal;
            if (linesIn.isEmpty())
                refusal = QStringLiteral("no-lines");
            QString note = request.value(QStringLiteral("note")).toString().trimmed();
            if (note.isNull())
                note = QStringLiteral("");
            QString staffId = request.value(QStringLiteral("staff_id")).toString();
            QString staffName = request.value(QStringLiteral("staff_name")).toString().trimmed();
            if (staffId.isNull())
                staffId = QStringLiteral("");
            if (staffName.isNull())
                staffName = QStringLiteral("");
            if (staffName.isEmpty() && !staffId.isEmpty()) {
                QSqlQuery person(db);
                person.prepare(QStringLiteral("SELECT name FROM staff WHERE staff_id = ?"));
                person.addBindValue(staffId);
                if (person.exec() && person.next())
                    staffName = person.value(0).toString();
            }
            struct Counted
            {
                QString medicineId;
                int counted = 0;
                QString note;
            };
            QVector<Counted> counted;
            QSet<QString> seen;
            for (const QJsonValue &value : linesIn) {
                if (!refusal.isEmpty())
                    break;
                const QJsonObject line = value.toObject();
                const QString medicineId =
                    line.value(QStringLiteral("medicine_id")).toString().trimmed();
                if (medicineId.isEmpty()) {
                    refusal = QStringLiteral("bad-medicine");
                    break;
                }
                if (seen.contains(medicineId)) {
                    // One count per medicine per take: two lines for the same
                    // medicine would each apply their own correction to the same
                    // shelf, and the second would be against a shelf the first
                    // had already moved.
                    refusal = QStringLiteral("duplicate-medicine:%1").arg(medicineId);
                    break;
                }
                seen.insert(medicineId);
                const QJsonValue countedValue = line.value(QStringLiteral("counted_quantity"));
                bool countedOk = false;
                int amount = 0;
                if (countedValue.isDouble()) {
                    amount = countedValue.toInt();
                    countedOk = true;
                } else {
                    amount = countedValue.toString().trimmed().toInt(&countedOk);
                }
                if (!countedOk || amount < 0 || amount > 1000000) {
                    refusal = QStringLiteral("bad-counted:%1").arg(medicineId);
                    break;
                }
                QSqlQuery medicine(db);
                medicine.prepare(QStringLiteral("SELECT 1 FROM medicines WHERE catalogue_id = ?"));
                medicine.addBindValue(medicineId);
                if (!medicine.exec() || !medicine.next()) {
                    refusal = QStringLiteral("unknown-medicine:%1").arg(medicineId);
                    break;
                }
                Counted entry;
                entry.medicineId = medicineId;
                entry.counted = amount;
                entry.note = line.value(QStringLiteral("note")).toString().trimmed();
                if (entry.note.isNull())
                    entry.note = QStringLiteral("");
                counted.append(entry);
            }
            QJsonObject stored;
            if (refusal.isEmpty()) {
                const QString takeId = QStringLiteral("take-%1")
                                           .arg(QUuid::createUuid().toString(QUuid::Id128).left(16));
                const QString takenAt = QDateTime::currentDateTime().toString(Qt::ISODate);
                int differenceUnits = 0;
                bool wrote = db.transaction();
                QString failure = wrote ? QString()
                                        : QStringLiteral("transaction-failed:%1")
                                              .arg(db.lastError().text());
                for (const Counted &entry : counted) {
                    QString quantityError;
                    const int system = systemQuantity(db, entry.medicineId, &quantityError);
                    if (!quantityError.isEmpty()) {
                        // A failed read here would write off the whole shelf as
                        // a shortage: "counted 0, system 0" for a medicine that
                        // has twenty boxes in the back.
                        wrote = false;
                        failure = quantityError;
                        break;
                    }
                    const int difference = entry.counted - system;
                    if (!applyCountToShelf(db, entry.medicineId, difference, takeId, &failure)) {
                        wrote = false;
                        break;
                    }
                    QSqlQuery line(db);
                    line.prepare(QStringLiteral(
                        "INSERT INTO stock_take_lines (take_id, medicine_id, system_quantity,"
                        " counted_quantity, difference_units, note) VALUES (?,?,?,?,?,?)"));
                    line.addBindValue(takeId);
                    line.addBindValue(entry.medicineId);
                    line.addBindValue(system);
                    line.addBindValue(entry.counted);
                    line.addBindValue(difference);
                    line.addBindValue(entry.note);
                    if (!line.exec()) {
                        wrote = false;
                        failure = QStringLiteral("line-failed:%1").arg(line.lastError().text());
                        break;
                    }
                    differenceUnits += difference;
                }
                if (wrote) {
                    QSqlQuery take(db);
                    take.prepare(QStringLiteral(
                        "INSERT INTO stock_takes (take_id, taken_at, note, staff_id, staff_name,"
                        " line_count, difference_units) VALUES (?,?,?,?,?,?,?)"));
                    take.addBindValue(takeId);
                    take.addBindValue(takenAt);
                    take.addBindValue(note);
                    take.addBindValue(staffId);
                    take.addBindValue(staffName);
                    take.addBindValue(counted.size());
                    take.addBindValue(differenceUnits);
                    if (!take.exec()) {
                        wrote = false;
                        failure = QStringLiteral("take-failed:%1").arg(take.lastError().text());
                    }
                }
                if (wrote && !db.commit()) {
                    // The shelf moved and the record of it did not: without
                    // this check the count would be reported as saved while the
                    // database kept the old numbers.
                    failure = QStringLiteral("commit:%1").arg(db.lastError().text());
                    db.rollback();
                    wrote = false;
                }
                if (!wrote) {
                    db.rollback();
                    refusal = failure.isEmpty() ? QStringLiteral("take-failed") : failure;
                } else {
                    stored = takeWithLines(db, takeId, 200);
                    logLine(QStringLiteral("stock take %1: %2 lines, difference %3 units")
                                .arg(takeId)
                                .arg(counted.size())
                                .arg(differenceUnits));
                }
            }
            QJsonObject reply;
            if (stored.isEmpty()) {
                logLine(QStringLiteral("stock take refused: %1").arg(refusal));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), refusal);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("take"), stored);
            }
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("stock_take_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            int limit = request.value(QStringLiteral("limit")).toString().toInt();
            if (limit <= 0 || limit > 60)
                limit = 14;
            QJsonArray takes;
            QSqlQuery rows(db);
            rows.prepare(QStringLiteral("SELECT%1 FROM stock_takes ORDER BY taken_at DESC,"
                                        " rowid DESC LIMIT ?").arg(QLatin1String(kTakeColumns)));
            rows.addBindValue(limit);
            if (rows.exec()) {
                while (rows.next())
                    takes.append(takeWithLines(db, rows.value(0).toString(), 200));
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("takes"), takes);
            writeLine(socket, reply);
            return;
        }
        // Goods going back to the supplier. Written against the purchase they
        // came in on, so the boxes and the cost are the order's own.
        if (command == QStringLiteral("purchase_return_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject written = savePurchaseReturn(db, request, &failure);
            QJsonObject reply;
            if (written.isEmpty()) {
                logLine(QStringLiteral("purchase return refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("purchase_return"), written);
            }
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("purchase_return_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString purchaseId =
                request.value(QStringLiteral("purchase_id")).toString().trimmed();
            int limit = request.value(QStringLiteral("limit")).toString().toInt();
            if (limit <= 0 || limit > 200)
                limit = 50;
            QSqlQuery rows(db);
            if (purchaseId.isEmpty()) {
                rows.prepare(QStringLiteral("SELECT%1 FROM purchase_returns"
                                            " ORDER BY created_at DESC, rowid DESC LIMIT ?")
                                 .arg(QLatin1String(kReturnColumns)));
                rows.addBindValue(limit);
            } else {
                rows.prepare(QStringLiteral("SELECT%1 FROM purchase_returns WHERE purchase_id = ?"
                                            " ORDER BY created_at DESC, rowid DESC LIMIT ?")
                                 .arg(QLatin1String(kReturnColumns)));
                rows.addBindValue(purchaseId);
                rows.addBindValue(limit);
            }
            QJsonArray returns;
            if (rows.exec()) {
                while (rows.next())
                    returns.append(purchaseReturnDocument(db, rows.value(0).toString()));
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("returns"), returns);
            writeLine(socket, reply);
            return;
        }
        // A charge on a customer's account, or a payment against it.
        if (command == QStringLiteral("customer_entry_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject entry = saveCustomerEntry(db, request, &failure);
            QJsonObject reply;
            if (entry.isEmpty()) {
                logLine(QStringLiteral("customer entry refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("entry"), entry);
            }
            writeLine(socket, reply);
            return;
        }
        // Who owes the shop, biggest first: the figure the dashboard says it
        // cannot state, stated.
        if (command == QStringLiteral("customer_credit_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonArray owing;
            int total = 0;
            QSqlQuery rows(db);
            if (rows.exec(QStringLiteral(
                    "SELECT c.customer_id, c.name, c.phone,"
                    " COALESCE(SUM(CASE WHEN l.kind = 'charge' THEN l.amount_piasters"
                    " ELSE -l.amount_piasters END), 0) AS owed"
                    " FROM customers c JOIN customer_ledger l ON l.customer_id = c.customer_id"
                    " GROUP BY c.customer_id, c.name, c.phone"
                    " HAVING owed > 0 ORDER BY owed DESC"))) {
                while (rows.next()) {
                    QJsonObject customer;
                    customer.insert(QStringLiteral("customer_id"), rows.value(0).toString());
                    customer.insert(QStringLiteral("name"), rows.value(1).toString());
                    customer.insert(QStringLiteral("phone"), rows.value(2).toString());
                    customer.insert(QStringLiteral("owed_piasters"), rows.value(3).toInt());
                    owing.append(customer);
                    total += rows.value(3).toInt();
                }
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("customers"), owing);
            reply.insert(QStringLiteral("total_piasters"), total);
            writeLine(socket, reply);
            return;
        }
        // Paying a supplier what the shop owes on account.
        if (command == QStringLiteral("supplier_payment_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject written = saveSupplierPayment(db, request, &failure);
            QJsonObject reply;
            if (written.isEmpty()) {
                logLine(QStringLiteral("supplier payment refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
            } else {
                reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
                reply.insert(QStringLiteral("payment"), written);
            }
            writeLine(socket, reply);
            return;
        }
        // Who the shop owes, biggest first, with the parts of each balance: the
        // figure the dashboard said it could not state, and the reason for it.
        if (command == QStringLiteral("supplier_balances")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QVector<QJsonObject> owingList;
            QStringList unreadable;
            int total = 0;
            int creditTotal = 0;
            QSqlQuery rows(db);
            if (rows.exec(QStringLiteral("SELECT supplier_id, name, phone FROM suppliers"
                                         " ORDER BY name COLLATE NOCASE"))) {
                while (rows.next()) {
                    const QString supplierId = rows.value(0).toString();
                    QString accountError;
                    const SupplierAccount account = supplierAccount(db, supplierId, &accountError);
                    if (!account.ok) {
                        // Left out of the total and named apart: a balance that
                        // could not be read is not a supplier who is square.
                        unreadable.append(supplierId);
                        continue;
                    }
                    const int owed = account.balance();
                    // A supplier can end up owing the shop: a paid order that was
                    // partly returned leaves a credit. It is not a debt of zero,
                    // so it stays in the list and is named as a credit, and the
                    // totals keep the two directions apart instead of netting a
                    // credit off another supplier's debt.
                    if (owed == 0)
                        continue;
                    QJsonObject supplier;
                    supplier.insert(QStringLiteral("supplier_id"), supplierId);
                    supplier.insert(QStringLiteral("name"), rows.value(1).toString());
                    supplier.insert(QStringLiteral("phone"), rows.value(2).toString());
                    supplier.insert(QStringLiteral("opening_piasters"), account.opening);
                    supplier.insert(QStringLiteral("unpaid_piasters"), account.unpaid);
                    supplier.insert(QStringLiteral("returned_piasters"), account.returned);
                    supplier.insert(QStringLiteral("paid_since_piasters"), account.paid);
                    supplier.insert(QStringLiteral("owed_piasters"), owed);
                    supplier.insert(QStringLiteral("credit_piasters"),
                                    owed < 0 ? -owed : 0);
                    // Orders received with a line nobody has priced: their
                    // total is not a total, so they are left out of the figure
                    // above and named here, where the shop can see them.
                    supplier.insert(QStringLiteral("provisional_orders"),
                                    account.provisional);
                    owingList.append(supplier);
                    if (owed > 0)
                        total += owed;
                    else
                        creditTotal += -owed;
                }
            }
            // Biggest first: the shop pays the one that matters most.
            std::sort(owingList.begin(), owingList.end(),
                      [](const QJsonObject &a, const QJsonObject &b) {
                          return a.value(QStringLiteral("owed_piasters")).toInt()
                                 > b.value(QStringLiteral("owed_piasters")).toInt();
                      });
            QJsonArray owing;
            for (const QJsonObject &supplier : owingList)
                owing.append(supplier);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("suppliers"), owing);
            reply.insert(QStringLiteral("total_piasters"), total);
            // What the suppliers owe the shop, kept apart from what the shop
            // owes them: a net figure would let one hide the other.
            reply.insert(QStringLiteral("total_credit_piasters"), creditTotal);
            if (!unreadable.isEmpty()) {
                // The total is short by these, and it says so rather than
                // looking like the whole answer.
                reply.insert(QStringLiteral("warning"),
                             QStringLiteral("supplier-balances-unreadable:%1")
                                 .arg(unreadable.join(QLatin1Char(','))));
            }
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("expense_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject expense = saveExpense(db, request, &failure);
            QJsonObject reply;
            if (expense.isEmpty()) {
                logLine(QStringLiteral("expense refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("expense"), expense);
            logLine(QStringLiteral("expense saved: %1 %2 %3 piastres")
                        .arg(expense.value(QStringLiteral("expense_id")).toString(),
                             expense.value(QStringLiteral("category")).toString())
                        .arg(expense.value(QStringLiteral("amount_piasters")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("expense_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString from = request.value(QStringLiteral("from")).toString();
            QString to = request.value(QStringLiteral("to")).toString();
            if (from.isEmpty())
                from = QStringLiteral("0000-01-01");
            if (to.isEmpty())
                to = QStringLiteral("9999-12-31");
            QString failure;
            const QJsonArray found =
                findExpenses(db, from, to, request.value(QStringLiteral("limit")).toInt(), &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("expenses"), found);
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("expense_delete")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString expenseId = request.value(QStringLiteral("expense_id")).toString();
            QJsonObject reply;
            if (expenseDocument(db, expenseId).isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("expense-unknown:%1").arg(expenseId));
                writeLine(socket, reply);
                return;
            }
            QSqlQuery remove(db);
            remove.prepare(QStringLiteral("DELETE FROM expenses WHERE expense_id = ?"));
            remove.addBindValue(expenseId);
            if (!remove.exec()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("delete-expense:%1")
                                 .arg(remove.lastError().text()));
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("expense_id"), expenseId);
            logLine(QStringLiteral("expense deleted: %1").arg(expenseId));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_choices")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QSqlQuery rows(db);
            QJsonArray choices;
            if (rows.exec(QStringLiteral("SELECT staff_id, name FROM staff WHERE active = 1 ORDER BY name"))) {
                while (rows.next()) {
                    choices.append(QJsonObject{{QStringLiteral("staff_id"), rows.value(0).toString()},
                                               {QStringLiteral("name"), rows.value(1).toString()}});
                }
            }
            writeLine(socket, QJsonObject{{QStringLiteral("status"), QStringLiteral("ok")},
                                         {QStringLiteral("staff"), choices}});
            return;
        }
        if (command == QStringLiteral("staff_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("staff"), listStaff(db, &failure));
            reply.insert(QStringLiteral("current"), currentStaffDocument(db));
            reply.insert(QStringLiteral("permissions"), rolePagesDocument(db));
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject staff = saveStaff(db, request, &failure);
            QJsonObject reply;
            if (staff.isEmpty()) {
                logLine(QStringLiteral("staff refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("staff"), staff);
            reply.insert(QStringLiteral("current"), currentStaffDocument(db));
            logLine(QStringLiteral("staff saved: %1 (%2)")
                        .arg(staff.value(QStringLiteral("name")).toString(),
                             staff.value(QStringLiteral("role")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_remove")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject staff =
                removeStaff(db, request.value(QStringLiteral("staff_id")).toString(), &failure);
            QJsonObject reply;
            if (staff.isEmpty()) {
                logLine(QStringLiteral("staff not removed: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("staff"), staff);
            reply.insert(QStringLiteral("current"), currentStaffDocument(db));
            logLine(QStringLiteral("staff removed: %1")
                        .arg(staff.value(QStringLiteral("name")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_sign_in")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject staff = signInStaff(db, request.value(QStringLiteral("staff_id")).toString(),
                                                  request.value(QStringLiteral("pin")).toString(),
                                                  &failure);
            QJsonObject reply;
            if (staff.isEmpty()) {
                logLine(QStringLiteral("sign in refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("staff"), staff);
            reply.insert(QStringLiteral("permissions"), rolePagesDocument(db));
            logLine(QStringLiteral("signed in: %1 (%2)")
                        .arg(staff.value(QStringLiteral("name")).toString(),
                             staff.value(QStringLiteral("role")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_sign_out")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            g_signedInStaff.clear();
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("current"), QJsonObject());
            logLine(QStringLiteral("signed out"));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_current")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("current"), currentStaffDocument(db));
            reply.insert(QStringLiteral("permissions"), rolePagesDocument(db));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("staff_permissions_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject permissions = saveRolePages(db, request, &failure);
            QJsonObject reply;
            if (permissions.isEmpty()) {
                logLine(QStringLiteral("permissions refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("permissions"), permissions);
            logLine(QStringLiteral("role permissions saved"));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("delivery_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject order = saveDelivery(db, request, &failure);
            QJsonObject reply;
            if (order.isEmpty()) {
                logLine(QStringLiteral("delivery refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("order"), order);
            logLine(QStringLiteral("delivery saved: %1 for %2, %3 piastres")
                        .arg(order.value(QStringLiteral("order_id")).toString(),
                             order.value(QStringLiteral("customer_name")).toString())
                        .arg(order.value(QStringLiteral("total_piasters")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("delivery_status")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject order = moveDelivery(db, request, &failure);
            QJsonObject reply;
            if (order.isEmpty()) {
                logLine(QStringLiteral("delivery status refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("order"), order);
            logLine(QStringLiteral("delivery %1 is %2")
                        .arg(order.value(QStringLiteral("order_id")).toString(),
                             order.value(QStringLiteral("status")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("delivery_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString from = request.value(QStringLiteral("from")).toString();
            QString to = request.value(QStringLiteral("to")).toString();
            const QString day = QDate::currentDate().toString(Qt::ISODate);
            if (from.isEmpty())
                from = day;
            if (to.isEmpty())
                to = day;
            QString failure;
            const QJsonArray orders =
                findDeliveries(db, from, to, request.value(QStringLiteral("status")).toString(),
                               request.value(QStringLiteral("query")).toString(),
                               request.value(QStringLiteral("limit")).toInt(), &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("orders"), orders);
            reply.insert(QStringLiteral("summary"), deliverySummary(db, day, &failure));
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("delivery_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString orderId = request.value(QStringLiteral("order_id")).toString();
            const QJsonObject order = deliveryDocument(db, orderId);
            QJsonObject reply;
            if (order.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("delivery-unknown:%1").arg(orderId));
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("order"), order);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("reports_bundle")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString day = request.value(QStringLiteral("day")).toString();
            if (day.isEmpty())
                day = QDate::currentDate().toString(Qt::ISODate);
            QString failure;
            const QJsonObject bundle = reportsBundle(db, day, &failure);
            QJsonObject reply;
            if (bundle.isEmpty()) {
                logLine(QStringLiteral("reports refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("reports"), bundle);
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("overview_charts")) {
            // The two figures the Overview carries: what was sold on each of the
            // last days, and the medicines that moved the most. Posted sales
            // only, and a voided sale counts for nothing because the drawer
            // never kept that money.
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const int days = qBound(2, request.value(QStringLiteral("days")).toInt(7), 31);
            const int top = qBound(1, request.value(QStringLiteral("top")).toInt(5), 10);
            const QDate today = QDate::currentDate();
            const QDate first = today.addDays(-(days - 1));
            const QString from = first.toString(Qt::ISODate);
            const QString to = today.toString(Qt::ISODate);
            QJsonObject reply;

            QHash<QString, QPair<int, int>> byDay;
            QSqlQuery dayQuery(db);
            dayQuery.prepare(QStringLiteral(
                "SELECT s.posted_day, COALESCE(SUM(s.total_piasters), 0), COUNT(*)"
                " FROM sales s"
                " WHERE s.posted_day >= ? AND s.posted_day <= ?"
                "   AND NOT EXISTS (SELECT 1 FROM sale_voids v WHERE v.sale_id = s.sale_id)"
                " GROUP BY s.posted_day"));
            dayQuery.addBindValue(from);
            dayQuery.addBindValue(to);
            if (!dayQuery.exec()) {
                logLine(QStringLiteral("overview_charts refused: %1").arg(dayQuery.lastError().text()));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), QStringLiteral("read-failed"));
                writeLine(socket, reply);
                return;
            }
            while (dayQuery.next()) {
                byDay.insert(dayQuery.value(0).toString(),
                             qMakePair(dayQuery.value(1).toInt(), dayQuery.value(2).toInt()));
            }
            // A day with no sales is a day with a zero, not a missing day: the
            // series is the window, and the bars keep their places.
            QJsonArray series;
            for (QDate day = first; day <= today; day = day.addDays(1)) {
                const auto hit = byDay.value(day.toString(Qt::ISODate));
                QJsonObject point;
                point.insert(QStringLiteral("day"), day.toString(Qt::ISODate));
                point.insert(QStringLiteral("total_piasters"), hit.first);
                point.insert(QStringLiteral("sales_count"), hit.second);
                series.append(point);
            }
            reply.insert(QStringLiteral("days"), series);

            QSqlQuery topQuery(db);
            topQuery.prepare(QStringLiteral(
                "SELECT l.name_ar, l.name_en, SUM(l.quantity), SUM(l.line_total_piasters)"
                " FROM sale_lines l JOIN sales s ON s.sale_id = l.sale_id"
                " WHERE s.posted_day >= ? AND s.posted_day <= ?"
                "   AND l.kind = 'medicine'"
                "   AND NOT EXISTS (SELECT 1 FROM sale_voids v WHERE v.sale_id = s.sale_id)"
                " GROUP BY l.name_ar, l.name_en"
                " ORDER BY SUM(l.quantity) DESC, SUM(l.line_total_piasters) DESC"
                " LIMIT ?"));
            topQuery.addBindValue(from);
            topQuery.addBindValue(to);
            topQuery.addBindValue(top);
            QJsonArray best;
            if (topQuery.exec()) {
                while (topQuery.next()) {
                    QJsonObject item;
                    item.insert(QStringLiteral("name_ar"), topQuery.value(0).toString());
                    item.insert(QStringLiteral("name_en"), topQuery.value(1).toString());
                    item.insert(QStringLiteral("quantity"), topQuery.value(2).toInt());
                    item.insert(QStringLiteral("total_piasters"), topQuery.value(3).toInt());
                    best.append(item);
                }
            } else {
                logLine(QStringLiteral("overview_charts best sellers refused: %1")
                            .arg(topQuery.lastError().text()));
            }
            reply.insert(QStringLiteral("best"), best);
            reply.insert(QStringLiteral("from_day"), from);
            reply.insert(QStringLiteral("to_day"), to);
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("purchase_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject purchase = savePurchase(db, request, &failure);
            QJsonObject reply;
            if (purchase.isEmpty()) {
                logLine(QStringLiteral("purchase refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("purchase"), purchase);
            logLine(QStringLiteral("purchase saved: %1, %2 lines, %3 piastres")
                        .arg(purchase.value(QStringLiteral("purchase_id")).toString())
                        .arg(purchase.value(QStringLiteral("line_count")).toInt())
                        .arg(purchase.value(QStringLiteral("total_piasters")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("purchase_receive")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject purchase = receivePurchase(
                db, request.value(QStringLiteral("purchase_id")).toString(), &failure);
            QJsonObject reply;
            if (purchase.isEmpty()) {
                logLine(QStringLiteral("receive refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("purchase"), purchase);
            logLine(QStringLiteral("purchase received: %1, %2 units into stock")
                        .arg(purchase.value(QStringLiteral("purchase_id")).toString())
                        .arg(purchase.value(QStringLiteral("unit_count")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("purchase_list")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            int limit = request.value(QStringLiteral("limit")).toInt();
            if (limit <= 0)
                limit = 200;
            QString failure;
            const QJsonArray found =
                findPurchases(db, request.value(QStringLiteral("query")).toString(),
                              request.value(QStringLiteral("status")).toString(), limit, &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("purchases"), found);
            if (!failure.isEmpty())
                reply.insert(QStringLiteral("warning"), failure);
            logLine(QStringLiteral("purchase_list '%1' status '%2' -> %3 rows %4")
                        .arg(request.value(QStringLiteral("query")).toString(),
                             request.value(QStringLiteral("status")).toString())
                        .arg(found.size())
                        .arg(failure));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("purchase_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QJsonObject purchase =
                purchaseDocument(db, request.value(QStringLiteral("purchase_id")).toString());
            QJsonObject reply;
            if (purchase.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"),
                             QStringLiteral("unknown-purchase:%1")
                                 .arg(request.value(QStringLiteral("purchase_id")).toString()));
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("purchase"), purchase);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("receive_stock")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject lot = receiveStock(db,
                                                 request.value(QStringLiteral("medicine_id")).toString(),
                                                 request.value(QStringLiteral("quantity")).toInt(),
                                                 request.value(QStringLiteral("batch")).toString(),
                                                 request.value(QStringLiteral("expiry_date")).toString(),
                                                 request.value(QStringLiteral("note")).toString(),
                                                 &failure);
            QJsonObject reply;
            if (lot.isEmpty()) {
                logLine(QStringLiteral("stock refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("lot"), lot);
            reply.insert(QStringLiteral("shelf"), shelfFor(db, lot.value(QStringLiteral("medicine_id"))
                                                                  .toString(), &failure));
            logLine(QStringLiteral("stock received: %1 units of %2, lot %3")
                        .arg(lot.value(QStringLiteral("quantity")).toInt())
                        .arg(lot.value(QStringLiteral("medicine_id")).toString())
                        .arg(lot.value(QStringLiteral("lot_id")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("preview_allocation")) {
            // What a sale of this many would take, and from which lots, before
            // anything is written: the till shows the cashier these batches,
            // and posting asks the same function again.
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString medicineId = request.value(QStringLiteral("medicine_id")).toString();
            const int quantity = qMax(1, request.value(QStringLiteral("quantity")).toInt());
            QString readError;
            const QVector<ShelfLot> rows = readShelfLots(db, medicineId, &readError);
            if (!readError.isEmpty()) {
                QJsonObject reply;
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), readError);
                writeLine(socket, reply);
                return;
            }
            int sellable = 0;
            int expired = 0;
            QVector<QPair<QString, int>> plan;
            const QString today = QDate::currentDate().toString(Qt::ISODate);
            const bool covered = planFromLots(rows, quantity, today, &plan, &sellable, &expired);
            QJsonArray lotsOut;
            for (const ShelfLot &row : rows) {
                QJsonObject lot;
                int take = 0;
                for (const QPair<QString, int> &step : plan)
                    if (step.first == row.id)
                        take = step.second;
                lot.insert(QStringLiteral("lot_id"), row.id);
                lot.insert(QStringLiteral("batch"), row.batch);
                lot.insert(QStringLiteral("quantity"), row.quantity);
                lot.insert(QStringLiteral("expiry_date"), row.expiry);
                lot.insert(QStringLiteral("expired"),
                           !row.expiry.isEmpty() && row.expiry < today);
                lot.insert(QStringLiteral("take"), take);
                lotsOut.append(lot);
            }
            QJsonObject allocation;
            allocation.insert(QStringLiteral("tracked"), !rows.isEmpty());
            allocation.insert(QStringLiteral("covered"), covered);
            allocation.insert(QStringLiteral("sellable"), sellable);
            allocation.insert(QStringLiteral("expired"), expired);
            allocation.insert(QStringLiteral("lots"), lotsOut);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("allocation"), allocation);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("stock_for")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject shelf =
                shelfFor(db, request.value(QStringLiteral("medicine_id")).toString(), &failure);
            QJsonObject reply;
            if (shelf.isEmpty()) {
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("shelf"), shelf);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("stock_summary")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            int days = request.value(QStringLiteral("expiry_days")).toInt();
            if (days <= 0)
                days = 90;
            const QJsonObject summary = stockSummary(db, days, &failure);
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("summary"), summary);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("void_sale")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString saleId = request.value(QStringLiteral("sale_id")).toString();
            const QString reason = request.value(QStringLiteral("reason")).toString();
            const QString reasonCode = request.value(QStringLiteral("reason_code")).toString();
            QString failure;
            const QJsonObject document = voidSale(db, saleId, reasonCode, reason, &failure);
            if (document.isEmpty()) {
                logLine(QStringLiteral("void refused for %1: %2").arg(saleId, failure));
                QJsonObject reply;
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("void"), document);
            reply.insert(QStringLiteral("sale"), saleDocument(db, saleId));
            logLine(QStringLiteral("sale %1 voided by %2, %3 stock movements reversed")
                        .arg(saleId, document.value(QStringLiteral("void_id")).toString())
                        .arg(document.value(QStringLiteral("stock_movement_count")).toInt()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("return_sale")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString saleId = request.value(QStringLiteral("sale_id")).toString();
            QString failure;
            const QJsonObject document =
                returnSale(db, saleId, request.value(QStringLiteral("lines")).toArray(),
                           request.value(QStringLiteral("reason_code")).toString(),
                           request.value(QStringLiteral("reason")).toString(), &failure);
            if (document.isEmpty()) {
                logLine(QStringLiteral("return refused for %1: %2").arg(saleId, failure));
                QJsonObject reply;
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("return"), document);
            reply.insert(QStringLiteral("sale"), saleDocument(db, saleId));
            logLine(QStringLiteral("sale %1 returned %2 units for %3 piastres by %4")
                        .arg(saleId)
                        .arg(document.value(QStringLiteral("unit_count")).toInt())
                        .arg(document.value(QStringLiteral("amount_piasters")).toInt())
                        .arg(document.value(QStringLiteral("return_id")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("settings_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("settings"), shopSettingsDocument(db));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("settings_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject settings = saveShopSettings(db, request, &failure);
            QJsonObject reply;
            if (settings.isEmpty()) {
                logLine(QStringLiteral("settings refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("settings"), settings);
            logLine(QStringLiteral("shop settings saved"));
            writeLine(socket, reply);
            return;
        }
        // The last sale, so the designer can show the paper with the shop's own
        // items on it instead of an invented basket. A shop that has not sold
        // anything answers with no sale at all rather than with an empty one.
        if (command == QStringLiteral("last_sale")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            QSqlQuery newest(db);
            if (newest.exec(
                    QStringLiteral("SELECT sale_id FROM sales ORDER BY number DESC LIMIT 1"))
                && newest.next()) {
                reply.insert(QStringLiteral("sale"), saleDocument(db, newest.value(0).toString()));
            }
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("templates_get")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("templates"), documentTemplatesDocument(db));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("templates_save")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString failure;
            const QJsonObject saved = saveDocumentTemplate(db, request, &failure);
            QJsonObject reply;
            if (saved.isEmpty()) {
                logLine(QStringLiteral("document template refused: %1").arg(failure));
                reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
                reply.insert(QStringLiteral("reason"), failure);
                writeLine(socket, reply);
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("kind"), request.value(QStringLiteral("kind")));
            reply.insert(QStringLiteral("body"), saved);
            logLine(QStringLiteral("document template saved: %1")
                        .arg(request.value(QStringLiteral("kind")).toString()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("get_sale")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QJsonObject document =
                saleDocument(db, request.value(QStringLiteral("sale_id")).toString());
            if (document.isEmpty()) {
                refuse(socket, QStringLiteral("unknown-sale"));
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("sale"), document);
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("sale_summary")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            QString day = request.value(QStringLiteral("day")).toString();
            if (day.isEmpty())
                day = QDate::currentDate().toString(Qt::ISODate);

            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("day"), day);

            int saleCount = 0;
            int gross = 0;
            int units = 0;
            QSqlQuery today(db);
            today.prepare(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(total_piasters), 0),"
                                         " COALESCE(SUM(unit_count), 0) FROM sales WHERE posted_day = ?"));
            today.addBindValue(day);
            if (today.exec() && today.next()) {
                saleCount = today.value(0).toInt();
                gross = today.value(1).toInt();
                units = today.value(2).toInt();
            }
            int voidCount = 0;
            int voidTotal = 0;
            QSqlQuery voids(db);
            voids.prepare(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(amount_piasters), 0)"
                                         " FROM sale_voids WHERE posted_day = ?"));
            voids.addBindValue(day);
            if (voids.exec() && voids.next()) {
                voidCount = voids.value(0).toInt();
                voidTotal = voids.value(1).toInt();
            }

            int returnCount = 0;
            int returnTotal = 0;
            QSqlQuery returnQuery(db);
            returnQuery.prepare(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(amount_piasters), 0)"
                                               " FROM sale_returns WHERE posted_day = ?"));
            returnQuery.addBindValue(day);
            if (returnQuery.exec() && returnQuery.next()) {
                returnCount = returnQuery.value(0).toInt();
                returnTotal = returnQuery.value(1).toInt();
            }

            reply.insert(QStringLiteral("sale_count"), saleCount);
            reply.insert(QStringLiteral("gross_piasters"), gross);
            reply.insert(QStringLiteral("void_count"), voidCount);
            reply.insert(QStringLiteral("void_piasters"), voidTotal);
            reply.insert(QStringLiteral("return_count"), returnCount);
            reply.insert(QStringLiteral("return_piasters"), returnTotal);
            // Today's takings are what was taken minus what was given back -
            // voids and returns both - and every half is reported so the net
            // figure can always be checked.
            reply.insert(QStringLiteral("total_piasters"), gross - voidTotal - returnTotal);
            reply.insert(QStringLiteral("unit_count"), units);

            // The last few documents, sales and voids both, newest first: a
            // voided sale stays in the day's list with its own reversal beside
            // it, because a day that hides its corrections cannot be audited.
            QSqlQuery recent(db);
            recent.prepare(QStringLiteral(
                "SELECT 'sale' AS kind, s.sale_id, s.number, s.posted_at, s.line_count, s.unit_count,"
                " s.total_piasters, CASE WHEN v.sale_id IS NULL THEN 0 ELSE 1 END AS voided"
                " FROM sales s LEFT JOIN sale_voids v ON v.sale_id = s.sale_id"
                " UNION ALL"
                " SELECT 'void', v.sale_id, s.number, v.posted_at, 0, 0, -v.amount_piasters, 1"
                " FROM sale_voids v JOIN sales s ON s.sale_id = v.sale_id"
                " UNION ALL"
                " SELECT 'return', r.sale_id, s.number, r.posted_at, 0, r.unit_count,"
                " -r.amount_piasters, 1"
                " FROM sale_returns r JOIN sales s ON s.sale_id = r.sale_id"
                " ORDER BY 4 DESC, 3 DESC LIMIT 8"));
            QJsonArray recentArray;
            if (recent.exec()) {
                while (recent.next()) {
                    QJsonObject item;
                    item.insert(QStringLiteral("kind"), recent.value(0).toString());
                    item.insert(QStringLiteral("sale_id"), recent.value(1).toString());
                    item.insert(QStringLiteral("number"), recent.value(2).toInt());
                    item.insert(QStringLiteral("posted_at"), recent.value(3).toString());
                    item.insert(QStringLiteral("line_count"), recent.value(4).toInt());
                    item.insert(QStringLiteral("unit_count"), recent.value(5).toInt());
                    item.insert(QStringLiteral("total_piasters"), recent.value(6).toInt());
                    item.insert(QStringLiteral("voided"), recent.value(7).toInt() != 0);
                    recentArray.append(item);
                }
            }
            reply.insert(QStringLiteral("recent"), recentArray);

            QSqlQuery movements(db);
            int movementCount = 0;
            if (movements.exec(QStringLiteral("SELECT COUNT(*) FROM stock_movements"))
                && movements.next())
                movementCount = movements.value(0).toInt();
            reply.insert(QStringLiteral("stock_movement_count"), movementCount);
            writeLine(socket, reply);
            return;
        }
        // A copy of the books the shop can carry off the machine, and the way back
        // from one. SQLite's VACUUM INTO writes a single clean file with no
        // write-ahead log hanging off it, so the copy is a whole database the
        // moment it exists rather than a snapshot waiting for a journal.
        // The receipt that has just gone to the printer, recorded on the sale.
        // The first time answers already_printed false; every later time true,
        // so a reprint is named as one however long ago the first one was.
        if (command == QStringLiteral("receipt_mark_printed")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString saleId = request.value(QStringLiteral("sale_id")).toString().trimmed();
            if (saleId.isEmpty()) {
                refuse(socket, QStringLiteral("sale-id-required"));
                return;
            }
            QSqlQuery read(db);
            read.prepare(QStringLiteral("SELECT receipt_printed_at FROM sales WHERE sale_id = ?"));
            read.addBindValue(saleId);
            if (!read.exec() || !read.next()) {
                refuse(socket, QStringLiteral("unknown-sale:%1").arg(saleId));
                return;
            }
            const QString printedAt = read.value(0).toString();
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("sale_id"), saleId);
            if (!printedAt.isEmpty()) {
                reply.insert(QStringLiteral("already_printed"), true);
                reply.insert(QStringLiteral("printed_at"), printedAt);
                writeLine(socket, reply);
                return;
            }
            const QString now = QDateTime::currentDateTime().toString(Qt::ISODate);
            QSqlQuery mark(db);
            mark.prepare(QStringLiteral("UPDATE sales SET receipt_printed_at = ?"
                                        " WHERE sale_id = ? AND receipt_printed_at = ''"));
            mark.addBindValue(now);
            mark.addBindValue(saleId);
            if (!mark.exec()) {
                logLine(QStringLiteral("could not record the printed receipt for %1: %2")
                            .arg(saleId, mark.lastError().text()));
                refuse(socket, QStringLiteral("receipt-mark-failed"));
                return;
            }
            reply.insert(QStringLiteral("already_printed"), false);
            reply.insert(QStringLiteral("printed_at"), now);
            logLine(QStringLiteral("receipt for %1 went to the printer").arg(saleId));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("backup_create")) {
            QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
            const QString folder = backupFolder(request);
            if (!QDir().mkpath(folder)) {
                logLine(QStringLiteral("backup refused: cannot make %1").arg(folder));
                refuse(socket, QStringLiteral("backup-folder-unwritable"));
                return;
            }
            const QString stamp =
                QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"));
            QString path = QDir(folder).filePath(QStringLiteral("dawak-%1.db").arg(stamp));
            for (int n = 2; QFile::exists(path); ++n) {
                path = QDir(folder).filePath(
                    QStringLiteral("dawak-%1-%2.db").arg(stamp).arg(n));
            }
            QSqlQuery copy(db);
            copy.prepare(QStringLiteral("VACUUM INTO ?"));
            copy.addBindValue(path);
            if (!copy.exec()) {
                logLine(QStringLiteral("backup failed: %1").arg(copy.lastError().text()));
                refuse(socket, QStringLiteral("backup-failed"));
                return;
            }
            // A backup that was written is not a backup that is complete. The
            // copy is read back and counted against the database it came from,
            // and a copy that does not match is deleted rather than kept: a
            // short backup kept beside a good one is a trap for the day it is
            // needed.
            const QJsonObject copyCounts = databaseCounts(path);
            if (copyCounts.isEmpty()) {
                QFile::remove(path);
                logLine(QStringLiteral("backup refused: the copy at %1 could not be read back")
                            .arg(path));
                refuse(socket, QStringLiteral("backup-unreadable"));
                return;
            }
            const QJsonObject liveCounts = liveTableCounts(db);
            QString mismatched;
            for (auto it = liveCounts.constBegin(); it != liveCounts.constEnd(); ++it) {
                if (copyCounts.value(it.key()).toInt(-1) != it.value().toInt()) {
                    mismatched = it.key();
                    break;
                }
            }
            if (!mismatched.isEmpty()) {
                QFile::remove(path);
                logLine(QStringLiteral("backup refused: %1 rows do not match (%2 in the database, "
                                       "%3 in the copy)")
                            .arg(mismatched)
                            .arg(liveCounts.value(mismatched).toInt())
                            .arg(copyCounts.value(mismatched).toInt(-1)));
                refuse(socket, QStringLiteral("backup-mismatch:%1").arg(mismatched));
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("path"), path);
            reply.insert(QStringLiteral("bytes"), static_cast<double>(QFileInfo(path).size()));
            reply.insert(QStringLiteral("counts"), copyCounts);
            reply.insert(QStringLiteral("verified"), true);
            logLine(QStringLiteral("backup written to %1 and counted against the database: %2 "
                                   "tables match")
                        .arg(path)
                        .arg(copyCounts.size()));
            writeLine(socket, reply);
            return;
        }
        if (command == QStringLiteral("backup_list")) {
            const QString folder = backupFolder(request);
            QJsonArray backups;
            const QFileInfoList files =
                QDir(folder).entryInfoList(QStringList() << QStringLiteral("dawak-*.db"),
                                           QDir::Files, QDir::Time);
            for (const QFileInfo &file : files) {
                QJsonObject one;
                one.insert(QStringLiteral("path"), file.absoluteFilePath());
                one.insert(QStringLiteral("name"), file.fileName());
                one.insert(QStringLiteral("bytes"), static_cast<double>(file.size()));
                one.insert(QStringLiteral("made"),
                           file.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
                backups.append(one);
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("folder"), folder);
            reply.insert(QStringLiteral("backups"), backups);
            writeLine(socket, reply);
            return;
        }
        // What a file holds, read without touching anything: the shop is shown
        // the sales and medicines inside a copy before it is asked whether to go
        // back to it, so the answer is given to a question that has numbers in it.
        if (command == QStringLiteral("backup_inspect")) {
            const QString path = request.value(QStringLiteral("path")).toString().trimmed();
            QJsonObject reply;
            if (path.isEmpty() || !QFileInfo(path).isFile()) {
                refuse(socket, QStringLiteral("unknown-backup"));
                return;
            }
            const QJsonObject counts = databaseCounts(path);
            if (counts.isEmpty()) {
                refuse(socket, QStringLiteral("backup-unreadable"));
                return;
            }
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("path"), path);
            reply.insert(QStringLiteral("bytes"), static_cast<double>(QFileInfo(path).size()));
            reply.insert(QStringLiteral("made"),
                         QFileInfo(path).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
            reply.insert(QStringLiteral("counts"), counts);
            writeLine(socket, reply);
            return;
        }
        // Going back to a backup replaces the shop's books, so the file is read
        // before the live database is touched: one that will not open, or that
        // fails SQLite's own integrity check, or that has no sales table in it, is
        // not a reason to overwrite anything. What is on the machine now is kept
        // as well, so a restore the shop did not mean can be undone the same way.
        if (command == QStringLiteral("backup_restore")) {
            const QString path = request.value(QStringLiteral("path")).toString().trimmed();
            if (path.isEmpty() || !QFileInfo(path).isFile()) {
                refuse(socket, QStringLiteral("unknown-backup"));
                return;
            }
            QString trouble;
            {
                const QString name = QStringLiteral("dawak-restore-probe");
                QSqlDatabase probe = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
                probe.setDatabaseName(path);
                probe.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
                if (!probe.open()) {
                    trouble = QStringLiteral("backup-unreadable");
                } else {
                    QSqlQuery check(probe);
                    if (!check.exec(QStringLiteral("PRAGMA integrity_check")) || !check.next()
                        || check.value(0).toString() != QStringLiteral("ok")) {
                        trouble = QStringLiteral("backup-damaged");
                    } else if (!check.exec(QStringLiteral(
                                   "SELECT count(*) FROM sqlite_master WHERE type='table'"
                                   " AND name='sales'"))
                               || !check.next() || check.value(0).toInt() == 0) {
                        trouble = QStringLiteral("backup-not-dawak");
                    }
                    probe.close();
                }
            }
            // The probe is closed and out of scope before the connection is
            // dropped: removing a connection that still holds a query leaves
            // SQLite's own handle behind and warns on the next open.
            QSqlDatabase::removeDatabase(QStringLiteral("dawak-restore-probe"));
            if (!trouble.isEmpty()) {
                logLine(QStringLiteral("restore refused: %1 (%2)").arg(trouble, path));
                refuse(socket, trouble);
                return;
            }
            const QJsonObject wanted = databaseCounts(path);
            const QString livePath = QDir(g_dataDir).filePath(QStringLiteral("dawak.db"));
            const QString keep = QDir(g_dataDir).filePath(
                QStringLiteral("dawak-before-restore-%1.db")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmmss"))));
            {
                QSqlDatabase live = QSqlDatabase::database(QStringLiteral("dawak-writable"));
                live.close();
            }
            QSqlDatabase::removeDatabase(QStringLiteral("dawak-writable"));
            QFile::remove(livePath + QStringLiteral("-wal"));
            QFile::remove(livePath + QStringLiteral("-shm"));
            const bool kept = QFile::copy(livePath, keep);
            if (!QFile::remove(livePath) || !QFile::copy(path, livePath)) {
                if (kept) {
                    QFile::remove(livePath);
                    QFile::copy(keep, livePath);
                }
                openDatabase();
                logLine(QStringLiteral("restore failed while copying %1").arg(path));
                refuse(socket, QStringLiteral("restore-failed"));
                return;
            }
            if (!openDatabase()) {
                refuse(socket, QStringLiteral("restore-reopen-failed"));
                return;
            }
            QJsonObject reply;
            reply.insert(QStringLiteral("status"), QStringLiteral("ok"));
            reply.insert(QStringLiteral("path"), path);
            reply.insert(QStringLiteral("kept"), kept ? keep : QString());
            reply.insert(QStringLiteral("counts"), databaseCounts(livePath));
            reply.insert(QStringLiteral("asked_for"), wanted);
            logLine(QStringLiteral("restored from %1").arg(path));
            writeLine(socket, reply);
            return;
        }
        if (command != QStringLiteral("ping")) {
            logLine(QStringLiteral("refused a client on %1: unknown command %2").arg(peer, command));
            refuse(socket, QStringLiteral("unknown-command"));
            return;
        }
        QJsonObject ok;
        ok.insert(QStringLiteral("status"), QStringLiteral("ok"));
        ok.insert(QStringLiteral("service"), QStringLiteral("dawak_data"));
        ok.insert(QStringLiteral("schema_version"), kSchemaVersion);
        ok.insert(QStringLiteral("version"),
                  QString::fromStdString(dawak::domain::version_string()));
        logLine(QStringLiteral("answered an authenticated client on %1: ping").arg(peer));
        writeLine(socket, ok);
    }

    void refuse(QLocalSocket *socket, const QString &reason)
    {
        QJsonObject reply;
        reply.insert(QStringLiteral("status"), QStringLiteral("refused"));
        reply.insert(QStringLiteral("reason"), reason);
        writeLine(socket, reply);
    }

    void writeLine(QLocalSocket *socket, const QJsonObject &object)
    {
        recordAnswerForKey(object);
        QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact);
        line.append('\n');
        socket->write(line);
        socket->flush();
        socket->disconnectFromServer();
    }

    // The answer to an attempt that carried a key. A written answer is kept, so
    // the same attempt arriving again is answered the same way instead of being
    // done again. A refusal wrote nothing, so the claim is given back and the
    // attempt can be repeated with the same key.
    void recordAnswerForKey(const QJsonObject &object)
    {
        if (m_claimKey.isEmpty())
            return;
        const QString key = m_claimKey;
        m_claimKey.clear();
        QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
        QSqlQuery query(db);
        if (object.value(QStringLiteral("status")).toString() == QLatin1String("ok")) {
            query.prepare(QStringLiteral("UPDATE request_keys SET reply_json = ?"
                                         " WHERE request_key = ?"));
            query.addBindValue(
                QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
            query.addBindValue(key);
        } else {
            query.prepare(QStringLiteral("DELETE FROM request_keys WHERE request_key = ?"));
            query.addBindValue(key);
        }
        if (!query.exec()) {
            logLine(QStringLiteral("could not record the answer for request %1: %2")
                        .arg(key, query.lastError().text()));
        }
    }

    QLocalServer m_server;
    QString m_token;
    // The key this answer belongs to, while the request is being handled.
    QString m_claimKey;
};

} // namespace


int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("dawak_data"));

    bool serve = false;
    int runForMs = 0;
    QString importPath;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--serve")) {
            serve = true;
        } else if (arg == QStringLiteral("--data-dir") && i + 1 < argc) {
            g_dataDir = QString::fromLocal8Bit(argv[++i]);
        } else if (arg.startsWith(QStringLiteral("--data-dir="))) {
            g_dataDir = arg.mid(QStringLiteral("--data-dir=").size());
        } else if (arg == QStringLiteral("--run-for-ms") && i + 1 < argc) {
            runForMs = QString::fromLocal8Bit(argv[++i]).toInt();
        } else if (arg == QStringLiteral("--import-catalogue") && i + 1 < argc) {
            importPath = QString::fromLocal8Bit(argv[++i]);
        } else if (arg.startsWith(QStringLiteral("--import-catalogue="))) {
            importPath = arg.mid(QStringLiteral("--import-catalogue=").size());
        } else if (arg == QStringLiteral("--self-check") || arg == QStringLiteral("--help")) {
            // accepted; self-check is the default when --serve is absent
        } else {
            std::fprintf(stderr, "usage: dawak_data [--serve] [--data-dir PATH] [--run-for-ms N]\n");
            return 2;
        }
    }

    // The same answer the window gives, asked of the same function, so a
    // service started on its own opens the database the window would have
    // opened instead of creating a second one in whatever folder it was
    // started from.
    if (g_dataDir.isEmpty())
        g_dataDir = dawak::defaultDataFolder();
    if (!QDir().mkpath(g_dataDir)) {
        std::fprintf(stderr, "cannot create the data directory %s\n", qPrintable(g_dataDir));
        return 3;
    }
    g_logPath = QDir(g_dataDir).filePath(QStringLiteral("dawak_data.log"));

    logLine(QStringLiteral("dawak_data started, version %1, qt %2, baseline %3")
                .arg(QString::fromStdString(dawak::domain::version_string()), qVersion(),
                     QString::fromStdString(dawak::domain::qt_baseline_tag())));

    const QString token = ensureToken();
    if (token.isEmpty())
        return 4;
    if (!openDatabase())
        return 5;

    if (!importPath.isEmpty()) {
        QSqlDatabase db = QSqlDatabase::database(QStringLiteral("dawak-writable"));
        const dawak::service::ImportStats stats = dawak::service::importCatalogueCsv(importPath, db);
        logLine(QStringLiteral("catalogue import: %1 rows read, %2 imported, %3 rejected, "
                               "%4 with a barcode, %5 prices from the seed set and never checked, "
                               "%6 ms, %7 inactive rows left out")
                    .arg(stats.rowsRead)
                    .arg(stats.imported)
                    .arg(stats.rejected)
                    .arg(stats.withBarcode)
                    .arg(stats.unverifiedPrices)
                    .arg(stats.elapsedMs)
                    .arg(stats.rejectedInactive));
        if (stats.rejected > 0) {
            logLine(QStringLiteral("rejected: %1 without an id, %2 without an Arabic name, "
                                   "%3 with an unreadable price")
                        .arg(stats.rejectedMissingId)
                        .arg(stats.rejectedMissingName)
                        .arg(stats.rejectedBadPrice));
        }
        for (const QString &line : stats.sampleRejections)
            logLine(QStringLiteral("  %1").arg(line));
        if (!serve)
            return stats.rejected == 0 ? 0 : 7;
    }

    if (!serve) {
        logLine(QStringLiteral("self-check complete: database opened and closed, exiting 0"));
        return 0;
    }

    auto *service = new Service(token);
    if (!service->listen())
        return 6;
    if (runForMs > 0)
        QTimer::singleShot(runForMs, &app, &QCoreApplication::quit);
    return app.exec();
}
