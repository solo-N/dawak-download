// Loading the medicine catalogue from the Android app's CSV export.
//
// The import is one transaction: either every valid row lands or nothing does.
// Rows that cannot be understood are counted with the reason and their line
// number in the log, and the load carries on - a single bad line should not
// throw away twenty-five thousand good ones - but the count is reported, so a
// load that quietly dropped a thousand rows cannot pass as a clean one.

#ifndef DAWAK_SERVICE_CATALOGUE_IMPORT_H
#define DAWAK_SERVICE_CATALOGUE_IMPORT_H

#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

namespace dawak::service {

struct ImportStats
{
    int rowsRead = 0;
    int imported = 0;
    int rejected = 0;
    int rejectedMissingId = 0;
    int rejectedMissingName = 0;
    int rejectedBadPrice = 0;
    // The same medicine twice in one file. The later row used to overwrite the
    // earlier one - its name, its maker, its barcode - so a duplicated line
    // quietly replaced a medicine with whatever the copy said.
    int rejectedDuplicateId = 0;
    // A barcode that already belongs to a different medicine. Two medicines
    // with one barcode is a scan at the till that can sell the wrong one.
    int rejectedBarcodeTaken = 0;
    // A record the export marks inactive: still in the file, not on the shelf.
    int rejectedInactive = 0;
    int withBarcode = 0;
    int unverifiedPrices = 0;
    // A medicine the export carries without a price: it comes in with no price
    // and never with a made-up one, so the shop can see "not recorded" instead
    // of a zero it might sell at.
    int withoutPrice = 0;
    // What a preview counts and what a write counts, the same way: a row that is
    // already in his catalogue is matched, not added again, and keeps the price
    // he has, because the file's prices are a dated list and his shelf is the
    // truth.
    int newRows = 0;
    int existingRows = 0;
    int priceWouldChange = 0;
    // The rows behind that count, named. A preview that says "1 price differs"
    // without saying which medicine, and by how much, is a warning a pharmacist
    // cannot act on: he has to hunt through the file to find the row it means.
    struct PriceChange
    {
        QString name;
        int yours = 0;
        bool yoursKnown = false;
        int file = 0;
        bool fileKnown = false;
    };
    QVector<PriceChange> priceChanges;
    QStringList sampleRejections; // the first few, with line numbers
    qint64 elapsedMs = 0;
};

// Reads the export and matches it on catalogue_id, so running it twice does not
// double his catalogue. With write false nothing is written and the counts say
// what a write would do.
ImportStats importCatalogueCsv(const QString &path, QSqlDatabase &db, bool write = true);

} // namespace dawak::service

#endif // DAWAK_SERVICE_CATALOGUE_IMPORT_H
