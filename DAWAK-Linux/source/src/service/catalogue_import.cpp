#include "catalogue_import.h"

#include "dawak/shared/service_protocol.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QSqlError>
#include <QSqlQuery>
#include <QTextStream>
#include <QVariant>

namespace dawak::service {
namespace {

// A CSV line into fields, honouring quotes and doubled quotes. The export is
// comma separated and one record per line, but a medicine name can contain a
// comma inside quotes, so splitting on commas would quietly corrupt rows.
QStringList splitCsvLine(const QString &line)
{
    QStringList fields;
    QString current;
    bool inQuotes = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (inQuotes) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    current.append(QLatin1Char('"'));
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                current.append(ch);
            }
        } else if (ch == QLatin1Char('"')) {
            inQuotes = true;
        } else if (ch == QLatin1Char(',')) {
            fields.append(current);
            current.clear();
        } else {
            current.append(ch);
        }
    }
    fields.append(current);
    return fields;
}

} // namespace

ImportStats importCatalogueCsv(const QString &path, QSqlDatabase &db, bool write)
{
    ImportStats stats;
    QElapsedTimer timer;
    timer.start();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        stats.sampleRejections << QStringLiteral("cannot open %1: %2").arg(path, file.errorString());
        return stats;
    }

    QTextStream in(&file);
    in.setCodec("UTF-8");
    const QString header = in.readLine();
    if (!header.contains(QLatin1String("catalogue_id"))) {
        stats.sampleRejections << QStringLiteral("the first line is not the expected header");
        return stats;
    }

    // Column positions come from the header rather than from a fixed order, so a
    // reordered export does not silently load the wrong column into the price.
    const QStringList columns = splitCsvLine(header);
    auto column = [&columns](const char *name) { return columns.indexOf(QString::fromLatin1(name)); };
    const int idAt = column("catalogue_id");
    const int nameArAt = column("name_ar");
    const int nameEnAt = column("name_en");
    const int scientificAt = column("scientific_name");
    const int manufacturerAt = column("manufacturer");
    const int classAt = column("drug_class");
    const int routeAt = column("route");
    const int barcodeAt = column("barcode");
    const int priceAt = column("price_piasters");
    const int sourceAt = column("price_source");
    const int sourceDateAt = column("price_source_date");
    const int activeAt = column("is_active");
    const int saleUnitArAt = column("sale_unit_name_ar");
    const int saleUnitEnAt = column("sale_unit_name_en");
    const int saleFactorAt = column("sale_unit_factor");
    const int packUnitArAt = column("pack_unit_name_ar");
    const int packFactorAt = column("pack_factor");
    const int packPriceAt = column("pack_price_egp");

    if (idAt < 0 || nameArAt < 0 || priceAt < 0) {
        stats.sampleRejections << QStringLiteral("the header is missing catalogue_id, name_ar or price_piasters");
        return stats;
    }

    // A medicine that is not in his catalogue yet goes in with the file's price.
    QSqlQuery insert(db);
    insert.prepare(QStringLiteral(
        "INSERT INTO medicines (catalogue_id, name_ar, name_en, scientific_name, manufacturer,"
        " drug_class, route, barcode, price_piasters, price_known, price_source, price_source_date,"
        " is_active, sale_unit_name_ar, sale_unit_name_en, sale_unit_factor, pack_unit_name_ar,"
        " pack_factor, pack_price_egp, search_name, imported_at)"
        " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    // A medicine that is already his is corrected in everything the export owns -
    // its name, its maker, its barcode - and left alone in the one thing he owns:
    // the price on his shelf. The file's prices are a dated list from 13 December.
    QSqlQuery update(db);
    update.prepare(QStringLiteral(
        "UPDATE medicines SET name_ar=?, name_en=?, scientific_name=?, manufacturer=?,"
        " drug_class=?, route=?, barcode=?, is_active=?, sale_unit_name_ar=?, sale_unit_name_en=?,"
        " sale_unit_factor=?, pack_unit_name_ar=?, pack_factor=?, pack_price_egp=?, search_name=?,"
        " imported_at=? WHERE catalogue_id=?"));
    // Whether the medicine is his already, and what his price says.
    QSqlQuery find(db);
    find.prepare(QStringLiteral(
        "SELECT price_piasters, price_known FROM medicines WHERE catalogue_id = ?"));

    if (write && !db.transaction()) {
        stats.sampleRejections << QStringLiteral("cannot start a transaction: %1").arg(db.lastError().text());
        return stats;
    }

    const QString importedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    // The same id twice in one file: the first row is the medicine, and the
    // second is a mistake in the export. Keeping the last one silently renamed
    // a medicine and kept the first one's price.
    QHash<QString, int> seenIds;
    // A barcode belongs to one medicine. Two rows carrying it, or one row
    // carrying a barcode the shop already has on another medicine, would leave
    // the till unable to say which box was scanned.
    QSqlQuery barcodeTaken(db);
    barcodeTaken.prepare(QStringLiteral("SELECT catalogue_id FROM medicines"
                                        " WHERE barcode = ? AND catalogue_id <> ? LIMIT 1"));
    int lineNumber = 1; // the header was line 1
    while (!in.atEnd()) {
        const QString line = in.readLine();
        ++lineNumber;
        if (line.trimmed().isEmpty())
            continue;
        ++stats.rowsRead;

        const QStringList fields = splitCsvLine(line);
        auto value = [&fields](int index) {
            return (index >= 0 && index < fields.size()) ? fields.at(index).trimmed() : QString();
        };

        const QString id = value(idAt);
        const QString nameAr = value(nameArAt);
        if (!id.isEmpty() && seenIds.contains(id)) {
            ++stats.rejected;
            ++stats.rejectedDuplicateId;
            if (stats.sampleRejections.size() < 5)
                stats.sampleRejections
                    << QStringLiteral("line %1: catalogue_id %2 is already on line %3")
                           .arg(lineNumber)
                           .arg(id)
                           .arg(seenIds.value(id));
            continue;
        }
        if (!id.isEmpty())
            seenIds.insert(id, lineNumber);
        if (id.isEmpty()) {
            ++stats.rejected;
            ++stats.rejectedMissingId;
            if (stats.sampleRejections.size() < 5)
                stats.sampleRejections << QStringLiteral("line %1: no catalogue_id").arg(lineNumber);
            continue;
        }
        if (nameAr.isEmpty()) {
            ++stats.rejected;
            ++stats.rejectedMissingName;
            if (stats.sampleRejections.size() < 5)
                stats.sampleRejections << QStringLiteral("line %1: no name_ar").arg(lineNumber);
            continue;
        }

        // A retired medicine is not the shop's shelf. The export carries every
        // record it has ever held, active or not, and importing the retired
        // ones would put medicines the shop cannot sell in front of the clerk
        // at the till. A row with no is_active column at all is taken as
        // active, because the column is what says otherwise.
        if (activeAt >= 0) {
            const QString active = value(activeAt);
            if (!active.isEmpty() && active != QLatin1String("1")) {
                // Not a rejection: the record is well formed, the export says
                // the shop has retired it, so it stays out of the catalogue and
                // is counted on its own line.
                ++stats.rejectedInactive;
                continue;
            }
        }

        // An empty price is not a bad row: it is a medicine whose price the shop
        // has not been told, and it comes in with no price rather than a made-up
        // one. A price that is there but unreadable is still a bad row.
        const QString priceText = value(priceAt);
        bool priceOk = false;
        const int price = priceText.toInt(&priceOk);
        if (!priceText.isEmpty() && (!priceOk || price < 0)) {
            ++stats.rejected;
            ++stats.rejectedBadPrice;
            if (stats.sampleRejections.size() < 5)
                stats.sampleRejections
                    << QStringLiteral("line %1: price_piasters is not a number (%2)")
                           .arg(lineNumber)
                           .arg(priceText);
            continue;
        }
        // A price written as 0 is not a price: no pharmacy gives medicine away,
        // and a zero that reaches the till is the thing the price_known column
        // exists to stop. It counts with the rows that carry no price.
        const bool priceKnown = !priceText.isEmpty() && priceOk && price > 0;
        if (!priceKnown)
            ++stats.withoutPrice;

        const QString barcode = value(barcodeAt);
        if (!barcode.isEmpty()) {
            barcodeTaken.addBindValue(barcode);
            barcodeTaken.addBindValue(id);
            const bool taken = barcodeTaken.exec() && barcodeTaken.next();
            const QString owner = taken ? barcodeTaken.value(0).toString() : QString();
            barcodeTaken.finish();
            if (taken) {
                ++stats.rejected;
                ++stats.rejectedBarcodeTaken;
                if (stats.sampleRejections.size() < 5)
                    stats.sampleRejections
                        << QStringLiteral("line %1: barcode %2 already belongs to %3")
                               .arg(lineNumber)
                               .arg(barcode)
                               .arg(owner);
                continue;
            }
            ++stats.withBarcode;
        }
        const QString priceSource = value(sourceAt);
        if (priceSource == QLatin1String("seed"))
            ++stats.unverifiedPrices;

        bool hisPriceKnown = false;
        int hisPrice = 0;
        bool exists = false;
        find.addBindValue(id);
        if (find.exec() && find.next()) {
            exists = true;
            hisPrice = find.value(0).toInt();
            hisPriceKnown = find.value(1).toBool();
        }
        find.finish();

        // What the preview tells him he is leaving alone: a row already on his
        // shelf whose price is not the price in the file.
        if (exists) {
            ++stats.existingRows;
            if (priceKnown ? (!hisPriceKnown || hisPrice != price) : hisPriceKnown) {
                ++stats.priceWouldChange;
                ImportStats::PriceChange change;
                change.name = nameAr.trimmed().isEmpty() ? value(nameEnAt).trimmed()
                                                         : nameAr.trimmed();
                change.yours = hisPrice;
                change.yoursKnown = hisPriceKnown;
                change.file = price;
                change.fileKnown = priceKnown;
                stats.priceChanges.append(change);
            }
        } else {
            ++stats.newRows;
        }

        const QString searchName =
            dawak::shared::normalizeSearchText(nameAr + QLatin1Char(' ') + value(nameEnAt));
        const int active = value(activeAt).isEmpty() ? 1 : value(activeAt).toInt();
        bool written = true;
        if (write && exists) {
            update.addBindValue(nameAr);
            update.addBindValue(value(nameEnAt));
            update.addBindValue(value(scientificAt));
            update.addBindValue(value(manufacturerAt));
            update.addBindValue(value(classAt));
            update.addBindValue(value(routeAt));
            update.addBindValue(barcode);
            update.addBindValue(active);
            update.addBindValue(value(saleUnitArAt));
            update.addBindValue(value(saleUnitEnAt));
            update.addBindValue(value(saleFactorAt).toInt());
            update.addBindValue(value(packUnitArAt));
            update.addBindValue(value(packFactorAt).toInt());
            update.addBindValue(value(packPriceAt));
            update.addBindValue(searchName);
            update.addBindValue(importedAt);
            update.addBindValue(id);
            written = update.exec();
            if (!written && stats.sampleRejections.size() < 5)
                stats.sampleRejections
                    << QStringLiteral("line %1: %2").arg(lineNumber).arg(update.lastError().text());
            update.finish();
        } else if (write) {
            insert.addBindValue(id);
            insert.addBindValue(nameAr);
            insert.addBindValue(value(nameEnAt));
            insert.addBindValue(value(scientificAt));
            insert.addBindValue(value(manufacturerAt));
            insert.addBindValue(value(classAt));
            insert.addBindValue(value(routeAt));
            insert.addBindValue(barcode);
            insert.addBindValue(price);
            insert.addBindValue(priceKnown ? 1 : 0);
            insert.addBindValue(priceSource);
            insert.addBindValue(value(sourceDateAt));
            insert.addBindValue(active);
            insert.addBindValue(value(saleUnitArAt));
            insert.addBindValue(value(saleUnitEnAt));
            insert.addBindValue(value(saleFactorAt).toInt());
            insert.addBindValue(value(packUnitArAt));
            insert.addBindValue(value(packFactorAt).toInt());
            insert.addBindValue(value(packPriceAt));
            insert.addBindValue(searchName);
            insert.addBindValue(importedAt);
            written = insert.exec();
            if (!written && stats.sampleRejections.size() < 5)
                stats.sampleRejections
                    << QStringLiteral("line %1: %2").arg(lineNumber).arg(insert.lastError().text());
            insert.finish();
        }
        if (write && !written) {
            ++stats.rejected;
        } else if (write) {
            ++stats.imported;
        }
    }

    if (write && !db.commit()) {
        stats.sampleRejections << QStringLiteral("commit failed, nothing was loaded: %1")
                                      .arg(db.lastError().text());
        stats.imported = 0;
    }
    stats.elapsedMs = timer.elapsed();
    return stats;
}

} // namespace dawak::service
