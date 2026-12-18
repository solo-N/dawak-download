// Counting in words, in both languages, in one place.
//
// The dashboard once said "1 lots expire within 90 days" and "1 lines, 1
// units": every count was a format string with the noun already plural in it.
// English agrees with its number, and Arabic does not agree the way English
// does at all - one and two have their own words, three to ten take a plural,
// and eleven and up go back to a singular noun.
//
// So every count the program says out loud is built here, and the test that
// reads the English wording at a count of one reads the same functions the
// screen calls. A count cannot be written one way on screen and another in the
// test if there is only one place that writes it.
//
// Nothing here touches the database, the window or the locale: these are
// functions of numbers and words, which is why they can be tested directly.

#ifndef DAWAK_SHARED_COUNTS_H
#define DAWAK_SHARED_COUNTS_H

#include <QString>
#include <QStringList>

namespace dawak::shared {

// A number a person reads: 25,069 and not 25069. The catalogue is twenty-five
// thousand rows, and a bare run of five digits is read a digit at a time.
inline QString groupedNumber(int value)
{
    const bool negative = value < 0;
    const QString digits = QString::number(negative ? -value : value);
    QString out;
    int sinceComma = 0;
    for (int i = digits.size() - 1; i >= 0; --i) {
        out.prepend(digits.at(i));
        if (++sinceComma == 3 && i > 0) {
            out.prepend(QLatin1Char(','));
            sinceComma = 0;
        }
    }
    return negative ? QStringLiteral("-") + out : out;
}

// English: the noun agrees with the number. "1 unit", "2 units", "0 units".
inline QString englishCount(int count, const char *one, const char *many)
{
    return QStringLiteral("%1 %2")
        .arg(groupedNumber(count))
        .arg(QLatin1String(count == 1 ? one : many));
}

// Arabic: one and two are words of their own and take no digit before them;
// three to ten take the plural; eleven and up go back to the singular.
inline QString arabicCount(int count, const char *one, const char *two, const char *few,
                           const char *many)
{
    if (count == 1)
        return QString::fromUtf8(one);
    if (count == 2)
        return QString::fromUtf8(two);
    const QString number = groupedNumber(count);
    if (count >= 3 && count <= 10)
        return number + QStringLiteral(" ") + QString::fromUtf8(few);
    return number + QStringLiteral(" ") + QString::fromUtf8(many);
}

// "1 sale today", "12 sales today".
inline QString salesToday(bool english, int sales)
{
    if (english)
        return englishCount(sales, "sale today", "sales today");
    return arabicCount(sales, "فاتورة واحدة اليوم", "فاتورتان اليوم", "فواتير اليوم",
                       "فاتورة اليوم");
}

// "1 voided", "2 voided" - the count of the day's sales that were voided.
inline QString voidedCount(bool english, int voided)
{
    if (english)
        return QStringLiteral("%1 voided").arg(voided);
    return arabicCount(voided, "واحدة ملغاة", "اثنتان ملغاتان", "ملغاة", "ملغاة");
}

// "1 returned", "2 returned" - the count of returns that came back today.
inline QString returnedCount(bool english, int returned)
{
    if (english)
        return QStringLiteral("%1 returned").arg(returned);
    return arabicCount(returned, "إرجاع واحد", "إرجاعان", "إرجاع", "إرجاع");
}

// "1 unit", "12 units" - how many units left the shelf.
inline QString unitsPhrase(bool english, int units)
{
    if (english)
        return englishCount(units, "unit", "units");
    return arabicCount(units, "وحدة واحدة", "وحدتان", "وحدات", "وحدة");
}

// "1 line, 1 unit" - one row of the recent sales list.
inline QString linesAndUnits(bool english, int lines, int units)
{
    if (english)
        return englishCount(lines, "line", "lines") + QStringLiteral(", ")
               + englishCount(units, "unit", "units");
    return arabicCount(lines, "صنف واحد", "صنفان", "أصناف", "صنفًا") + QStringLiteral(", ")
           + arabicCount(units, "وحدة واحدة", "وحدتان", "وحدات", "وحدة");
}

// "1 unit returned from sale #12".
inline QString unitsReturnedFromSale(bool english, int units, int saleNumber)
{
    if (english)
        return englishCount(units, "unit returned", "units returned")
               + QStringLiteral(" from sale #%1").arg(saleNumber);
    return arabicCount(units, "وحدة واحدة رجعت", "وحدتان رجعتا", "وحدات رجعت", "وحدة رجعت");
}

// The dashboard's inventory line. The dashboard's panel is narrow - half the
// page - so this carries the two figures the shop watches on the dashboard and
// nothing else: how much of the catalogue has been counted, and how much has
// not. What is close to its date or has gone off is the alerts panel's job, two
// panels down, and it says so there with the days it used.
inline QString inventoryLine(bool english, int counted, int total, int uncounted)
{
    if (english) {
        return QStringLiteral("counted: %1 of %2 · uncounted:\u00A0%3")
            .arg(groupedNumber(counted))
            .arg(englishCount(total, "item", "items"))
            .arg(groupedNumber(uncounted));
    }
    return QStringLiteral("محصى: %1 من %2 · غير محصى:\u00A0%3")
        .arg(groupedNumber(counted))
        .arg(arabicCount(total, "صنف واحد", "صنفين", "أصناف", "صنفًا"))
        .arg(groupedNumber(uncounted));
}

// The inventory screen's own line, which carries the out-of-stock figure too.
inline QString shelfLine(bool english, int counted, int total, int uncounted, int expiredUnits,
                         int expiringLots, int outOfStock)
{
    if (english) {
        return QStringLiteral("counted: %1 of %2 · uncounted:\u00A0%3 · %4 · %5 · %6")
            .arg(groupedNumber(counted))
            .arg(englishCount(total, "item", "items"))
            .arg(groupedNumber(uncounted))
            .arg(englishCount(expiredUnits, "expired unit", "expired units"))
            .arg(englishCount(expiringLots, "lot nearing expiry", "lots nearing expiry"))
            .arg(englishCount(outOfStock, "item out of stock", "items out of stock"));
    }
    return QStringLiteral("محصى: %1 من %2 · غير محصى:\u00A0%3 · %4 · %5 · %6")
        .arg(groupedNumber(counted))
        .arg(arabicCount(total, "صنف واحد", "صنفين", "أصناف", "صنفًا"))
        .arg(groupedNumber(uncounted))
        .arg(arabicCount(expiredUnits, "وحدة منتهية", "وحدتان منتهيتان", "وحدات منتهية",
                         "وحدة منتهية"))
        .arg(arabicCount(expiringLots, "دفعة تقارب الانتهاء", "دفعتان تقاربان الانتهاء",
                         "دفعات تقارب الانتهاء", "دفعة تقارب الانتهاء"))
        .arg(arabicCount(outOfStock, "صنف محصى نفد رصيده", "صنفان محصيان نفد رصيدهما",
                         "أصناف محصاة نفد رصيدها", "صنفًا محصى نفد رصيده"));
}

// The alerts panel: one sentence per thing worth telling the shop, and nothing
// at all when there is nothing to say.
inline QStringList alertLines(bool english, int expiredUnits, int expiringLots, int expiryDays,
                              int outOfStock)
{
    QStringList parts;
    if (english) {
        if (expiredUnits > 0)
            parts << englishCount(expiredUnits, "expired unit on the shelf",
                                  "expired units on the shelf");
        if (expiringLots > 0)
            parts << englishCount(expiringLots, "lot expires within %1 days",
                                  "lots expire within %1 days")
                         .arg(expiryDays);
        if (outOfStock > 0)
            parts << englishCount(outOfStock, "counted item is out of stock",
                                  "counted items are out of stock");
        return parts;
    }
    if (expiredUnits > 0)
        parts << arabicCount(expiredUnits, "وحدة منتهية الصلاحية على الرف",
                             "وحدتان منتهيتان الصلاحية على الرف", "وحدات منتهية الصلاحية على الرف",
                             "وحدة منتهية الصلاحية على الرف");
    if (expiringLots > 0)
        parts << arabicCount(expiringLots, "دفعة تنتهي خلال %1 يومًا",
                             "دفعتان تنتهيان خلال %1 يومًا", "دفعات تنتهي خلال %1 يومًا",
                             "دفعة تنتهي خلال %1 يومًا")
                     .arg(expiryDays);
    if (outOfStock > 0)
        parts << arabicCount(outOfStock, "صنف محصى نفد رصيده", "صنفان محصيان نفد رصيدهما",
                             "أصناف محصاة نفد رصيدها", "صنفًا محصى نفد رصيده");
    return parts;
}

// What the alerts panel says when it has nothing to say.
inline QString noAlertsSentence(bool english)
{
    return english ? QStringLiteral("No alerts: nothing has expired and nothing is close.")
                   : QString::fromUtf8("لا توجد تنبيهات: لا شيء منتهٍ ولا قريب من الانتهاء.");
}

} // namespace dawak::shared

#endif // DAWAK_SHARED_COUNTS_H
