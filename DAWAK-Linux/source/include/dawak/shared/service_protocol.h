// The wire between dawak_gui and dawak_data.
//
// One newline-terminated JSON object each way, over a local socket: a named
// pipe on Windows, a Unix domain socket on Linux. Qt does not authenticate a
// local socket by itself on either platform, and the Windows peer-identity
// checks have no Linux equivalent, so the service authenticates the client with
// a token instead: a file in the data directory that only the account running
// the service can read. The client must present its contents before the service
// answers anything.
//
// This header is the whole protocol. It is deliberately small enough to read in
// one sitting, and it holds no database code: dawak_gui includes this file and
// still cannot reach the database.

#ifndef DAWAK_SHARED_SERVICE_PROTOCOL_H
#define DAWAK_SHARED_SERVICE_PROTOCOL_H

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QString>

namespace dawak::shared {

// The socket name is derived from the data directory, so two installations on
// one machine cannot talk to each other's service and neither side has to be
// told the name.
inline QString socketNameFor(const QString &dataDir)
{
    const QString canonical = QFileInfo(dataDir).absoluteFilePath();
    const QByteArray hash =
        QCryptographicHash::hash(canonical.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return QStringLiteral("dawak-") + QString::fromLatin1(hash);
}

inline QString tokenPathFor(const QString &dataDir)
{
    return QDir(dataDir).filePath(QStringLiteral("service.token"));
}

// Read the token the service published. A client that cannot read it is not
// allowed to talk to the service, and says so instead of connecting anyway.
inline bool readToken(const QString &dataDir, QString *token, QString *error)
{
    QFile file(tokenPathFor(dataDir));
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot read %1: %2").arg(file.fileName(), file.errorString());
        return false;
    }
    const QString value = QString::fromUtf8(file.readAll()).trimmed();
    if (value.isEmpty()) {
        if (error)
            *error = QStringLiteral("%1 is empty").arg(file.fileName());
        return false;
    }
    if (token)
        *token = value;
    return true;
}


// Arabic search normalisation. The catalogue stores names as printed and a
// second, folded copy for searching: tashkeel and tatweel removed, alef
// variants folded to bare alef, alef maqsura to ya, ta marbuta to ha, Arabic
// and Persian digits to ASCII, spaces collapsed, Latin lowercased. Import and
// query must fold the same way or a name that is in the catalogue will not be
// found by the person typing it.
inline QString normalizeSearchText(const QString &input)
{
    QString out;
    out.reserve(input.size());
    for (const QChar ch : input) {
        ushort code = ch.unicode();
        if ((code >= 0x0610 && code <= 0x061A) || code == 0x0640 || code == 0x0621)
            continue; // tashkeel, tatweel, standalone hamza
        if (code == 0x0623 || code == 0x0625 || code == 0x0622)
            code = 0x0627; // أ إ آ -> ا
        else if (code == 0x0649)
            code = 0x064A; // ى -> ي
        else if (code == 0x0629)
            code = 0x0647; // ة -> ه
        else if (code >= 0x0660 && code <= 0x0669)
            code = static_cast<ushort>(0x0030 + (code - 0x0660));
        else if (code >= 0x06F0 && code <= 0x06F9)
            code = static_cast<ushort>(0x0030 + (code - 0x06F0));

        const QChar folded(code);
        if (folded.isSpace()) {
            if (!out.isEmpty() && !out.endsWith(QLatin1Char(' ')))
                out.append(QLatin1Char(' '));
            continue;
        }
        out.append(folded.toLower());
    }
    return out.trimmed();
}

// Whether a command writes something the shop would have to undo. These are
// the commands that are worth asking twice about: a read that arrives twice
// costs nothing, and a write that arrives twice sells the medicine twice.
inline bool writesData(const QString &command)
{
    static const char *const kWriting[] = {
        "post_sale",        "return_sale",          "void_sale",
        "customer_entry_save", "customer_save",     "supplier_payment_save",
        "supplier_save",    "purchase_save",        "purchase_receive",
        "receive_stock",    "stock_take_save",      "expense_save",
        "expense_delete",   "settings_save",        "delivery_save",
        "delivery_status",  "staff_save",           "staff_remove",
        "staff_permissions_save", "medicine_save",  "medicine_price",
        "catalogue_import", "backup_create",        "backup_restore",
        "day_close_save",   "templates_save",       "purchase_return_save",
        "receipt_mark_printed",
        "supplier_payment_save",
    };
    for (const char *name : kWriting) {
        if (command == QLatin1String(name))
            return true;
    }
    return false;
}

// Why the data service would not start, written where the window can read it.
//
// A service that cannot open the shop's database exits, and the window it
// belongs to then knows only that nothing answered. "Nothing answered" is the
// same sentence for a database that is corrupt, a folder that cannot be
// written, and a machine that is out of disk - and a shop told the wrong one
// chases the wrong thing. So the service leaves its reason in a file beside the
// token, and removes it when it starts cleanly.
struct ServiceFailure
{
    bool present = false;
    QString code;   // folder-unwritable, database-unreadable, wal-refused
    QString detail; // what the system said, for the log and for support
};

inline QString failurePathFor(const QString &dataDir)
{
    return QDir(dataDir).filePath(QStringLiteral("service.failure"));
}

inline void writeServiceFailure(const QString &dataDir, const QString &code, const QString &detail)
{
    QFile file(failurePathFor(dataDir));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    QJsonObject object;
    object.insert(QStringLiteral("code"), code);
    object.insert(QStringLiteral("detail"), detail);
    object.insert(QStringLiteral("at"),
                  QDateTime::currentDateTime().toString(Qt::ISODate));
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    file.close();
}

inline void clearServiceFailure(const QString &dataDir)
{
    QFile::remove(failurePathFor(dataDir));
}

inline ServiceFailure readServiceFailure(const QString &dataDir)
{
    ServiceFailure failure;
    QFile file(failurePathFor(dataDir));
    if (!file.open(QIODevice::ReadOnly))
        return failure;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!document.isObject())
        return failure;
    const QJsonObject object = document.object();
    failure.present = true;
    failure.code = object.value(QStringLiteral("code")).toString();
    failure.detail = object.value(QStringLiteral("detail")).toString();
    return failure;
}

inline QByteArray makeRequest(const QString &token, const QString &command,
                              const QJsonObject &extra = QJsonObject())
{
    QJsonObject request = extra;
    request.insert(QStringLiteral("token"), token);
    request.insert(QStringLiteral("command"), command);
    QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);
    line.append('\n');
    return line;
}

// A reply is one line. Anything else - no newline, not an object, no status -
// is an error, not an empty success.
inline bool parseReply(const QByteArray &buffer, QJsonObject *reply, QString *error)
{
    const int end = buffer.indexOf('\n');
    if (end < 0) {
        if (error)
            *error = QStringLiteral("no complete reply line");
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(buffer.left(end), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("reply is not a JSON object: %1").arg(parseError.errorString());
        return false;
    }
    const QJsonObject object = doc.object();
    if (!object.contains(QStringLiteral("status"))) {
        if (error)
            *error = QStringLiteral("reply has no status");
        return false;
    }
    if (reply)
        *reply = object;
    return true;
}

} // namespace dawak::shared

#endif // DAWAK_SHARED_SERVICE_PROTOCOL_H
