// The dashboard's counts, read at a count of one.
//
// The dashboard said "1 lots expire within 90 days" and "1 lines, 1 units":
// every count was a format string with the noun already plural in it. These
// checks read the same functions the screen calls, at one and at two, in both
// languages - a count cannot be written one way on screen and another here if
// there is only one place that writes it.

#include "dawak/shared/counts.h"
#include "harness.h"

#include <QString>
#include <QStringList>

using namespace dawak::shared;

namespace {

// The harness prints a pass or a fail; a failing count is easier to fix with the
// sentence that failed printed next to it, so the detail goes in the same line.
void check(bool condition, const QString &what, const QString &detail = QString())
{
    const std::string line = detail.isEmpty()
                                 ? what.toStdString()
                                 : what.toStdString() + " [" + detail.toStdString() + "]";
    dawaktest::check(condition, line);
}

} // namespace

int main()
{
    // --- the two primitive forms -------------------------------------------
    check(englishCount(1, "unit", "units") == QStringLiteral("1 unit"),
                     "English says 1 unit, not 1 units");
    check(englishCount(2, "unit", "units") == QStringLiteral("2 units"),
                     "English says 2 units");
    check(englishCount(0, "unit", "units") == QStringLiteral("0 units"),
                     "English says 0 units");
    check(arabicCount(1, "وحدة", "وحدتان", "وحدات", "وحدة") == QStringLiteral("وحدة"),
                     "Arabic says وحدة for one, with no digit before it");
    check(arabicCount(2, "وحدة", "وحدتان", "وحدات", "وحدة")
                         == QStringLiteral("وحدتان"),
                     "Arabic says وحدتان for two");
    check(arabicCount(5, "وحدة", "وحدتان", "وحدات", "وحدة")
                         == QStringLiteral("5 وحدات"),
                     "Arabic takes the plural from three to ten");
    check(arabicCount(40, "وحدة", "وحدتان", "وحدات", "وحدة")
                         == QStringLiteral("40 وحدة"),
                     "Arabic goes back to the singular noun above ten");

    // --- the dashboard's sentences at a count of one ------------------------
    check(salesToday(true, 1) == QStringLiteral("1 sale today"),
                     "one sale reads 1 sale today", salesToday(true, 1));
    check(salesToday(true, 3) == QStringLiteral("3 sales today"),
                     "three sales reads 3 sales today", salesToday(true, 3));
    check(unitsPhrase(true, 1) == QStringLiteral("1 unit"),
                     "one unit reads 1 unit", unitsPhrase(true, 1));
    check(linesAndUnits(true, 1, 1) == QStringLiteral("1 line, 1 unit"),
                     "a one-line sale reads 1 line, 1 unit", linesAndUnits(true, 1, 1));
    check(linesAndUnits(true, 2, 3) == QStringLiteral("2 lines, 3 units"),
                     "a two-line sale reads 2 lines, 3 units", linesAndUnits(true, 2, 3));
    check(unitsReturnedFromSale(true, 1, 12)
                         == QStringLiteral("1 unit returned from sale #12"),
                     "one returned unit reads 1 unit returned from sale #12",
                     unitsReturnedFromSale(true, 1, 12));

    // --- the inventory line, at one item and at one lot ---------------------
    const QString oneItem = inventoryLine(true, 1, 1, 0);
    check(oneItem == QStringLiteral("counted: 1 of 1 item · uncounted:\u00A00"),
                     "the inventory line agrees with every number in it", oneItem);
    const QString manyItems = inventoryLine(true, 3, 12, 9);
    check(manyItems == QStringLiteral("counted: 3 of 12 items · uncounted:\u00A09"),
                     "and still agrees when the numbers are plural", manyItems);
    const QString shelf = shelfLine(true, 1, 1, 0, 1, 1, 1);
    check(shelf == QStringLiteral("counted: 1 of 1 item · uncounted:\u00A00 · 1 expired unit "
                                             "· 1 lot nearing expiry · 1 item out of stock"),
                     "the inventory screen's line agrees too", shelf);
    // A label and its number travel together. With an ordinary space the line
    // broke after "uncounted:" and left the figure stranded on its own line,
    // which is what the dashboard showed in both languages.
    check(oneItem.contains(QStringLiteral("uncounted:\u00A0"))
                         && !oneItem.contains(QStringLiteral("uncounted: ")),
                     "the label and its number are joined by a non-breaking space", oneItem);
    check(inventoryLine(false, 1, 1, 0).contains(QStringLiteral("غير محصى:\u00A0")),
                     "and the Arabic label keeps its number beside it",
                     inventoryLine(false, 1, 1, 0));

    // --- the alerts panel --------------------------------------------------
    const QStringList oneOfEach = alertLines(true, 1, 1, 90, 1);
    check(oneOfEach.size() == 3, "three alerts when three things are wrong",
                     QString::number(oneOfEach.size()));
    check(oneOfEach.value(0) == QStringLiteral("1 expired unit on the shelf"),
                     "one expired unit is singular", oneOfEach.value(0));
    check(oneOfEach.value(1) == QStringLiteral("1 lot expires within 90 days"),
                     "one lot is singular, and the days are still there", oneOfEach.value(1));
    check(oneOfEach.value(2) == QStringLiteral("1 counted item is out of stock"),
                     "one out-of-stock item is singular", oneOfEach.value(2));
    const QStringList many = alertLines(true, 4, 2, 90, 7);
    check(many.value(0) == QStringLiteral("4 expired units on the shelf")
                         && many.value(1) == QStringLiteral("2 lots expire within 90 days")
                         && many.value(2) == QStringLiteral("7 counted items are out of stock"),
                     "and plural when the numbers are plural", many.join(QStringLiteral(" | ")));
    check(alertLines(true, 0, 0, 90, 0).isEmpty(),
                     "no alerts when nothing is wrong");

    // --- nothing in the English wording says "1" with a plural noun ---------
    const QStringList englishSentences = {salesToday(true, 1), unitsPhrase(true, 1),
                                          linesAndUnits(true, 1, 1),
                                          unitsReturnedFromSale(true, 1, 7), oneItem, shelf,
                                          oneOfEach.value(0), oneOfEach.value(1),
                                          oneOfEach.value(2)};
    bool noSingularPlural = true;
    QString offender;
    const QStringList pluralNouns = {QStringLiteral("1 units"),  QStringLiteral("1 lines"),
                                     QStringLiteral("1 items"),  QStringLiteral("1 lots"),
                                     QStringLiteral("1 sales"),  QStringLiteral("1 days"),
                                     QStringLiteral("1 purchases"),
                                     QStringLiteral("1 returns")};
    for (const QString &sentence : englishSentences) {
        for (const QString &noun : pluralNouns) {
            if (sentence.contains(noun)) {
                noSingularPlural = false;
                offender = sentence;
            }
        }
    }
    check(noSingularPlural, "no English sentence puts 1 in front of a plural noun",
                     offender);

    // --- Arabic still reads as Arabic --------------------------------------
    check(salesToday(false, 1) == QString::fromUtf8("فاتورة واحدة اليوم"),
                     "one sale in Arabic is a phrase, not a digit and a plural");
    check(salesToday(false, 3) == QString::fromUtf8("3 فواتير اليوم"),
                     "three sales in Arabic take the plural", salesToday(false, 3));
    check(alertLines(false, 1, 1, 90, 0).size() == 2,
                     "the Arabic alerts panel still has its two sentences");
    check(!noAlertsSentence(false).isEmpty() && !noAlertsSentence(true).isEmpty(),
                     "the no-alerts sentence exists in both languages");

    return dawaktest::result("wording.counts");
}
