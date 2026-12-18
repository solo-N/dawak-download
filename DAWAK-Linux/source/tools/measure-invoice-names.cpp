// Counts how many catalogue names need how many lines in an invoice row.
//
// The invoice row lets the identifying name wrap and grows to hold it, so the
// question "can any name still be cut?" is answered by the catalogue itself.
// This measures every name with the fonts the window draws with, at the narrow
// end of the invoice's name column, using the same greedy wrap the row uses.
//
//   Q=/path/to/Qt/5.15.2/gcc_64
//   g++ -fPIC -O1 -o measure tools/measure-invoice-names.cpp \
//       -I$Q/include -I$Q/include/QtGui -I$Q/include/QtCore -L$Q/lib -lQt5Gui -lQt5Core
//   sqlite3 dawak.db "SELECT name_ar FROM medicines;" > names_ar.txt
//   sqlite3 dawak.db "SELECT COALESCE(name_en,'') FROM medicines;" > names_en.txt
//   LD_LIBRARY_PATH=$Q/lib QT_QPA_PLATFORM=offscreen ./measure
//
// Measured 2026-12-17 on the shop catalogue, 25,069 names:
//   Arabic: 24,173 one line, 889 two, 7 three, none more.
//   Latin:  4,409 one, 17,722 two, 2,631 three, 279 four, 24 five, 4 six.

#include <QGuiApplication>
#include <QFont>
#include <QFontMetrics>
#include <QFontDatabase>
#include <QFile>
#include <QTextStream>
#include <QStringList>
#include <QDebug>
#include <QHash>
#include <algorithm>

static int lines(const QFontMetrics &fm, const QString &text, int width)
{
    int n = 1, w = 0;
    for (const QString &word : text.split(QLatin1Char(' '))) {
        const int ww = fm.horizontalAdvance(word);
        const int sw = w > 0 ? fm.horizontalAdvance(QLatin1Char(' ')) : 0;
        if (w > 0 && w + sw + ww > width) { ++n; w = ww; } else { w += sw + ww; }
    }
    return n;
}

static QStringList load(const QString &path)
{
    QStringList out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
    QTextStream in(&f);
    in.setCodec("UTF-8");
    while (!in.atEnd()) out << in.readLine();
    return out;
}

static void report(const char *label, const QStringList &names, const QFont &font, int width)
{
    const QFontMetrics fm(font);
    int over = 0;
    QStringList examples;
    for (const QString &name : names) {
        const int l = lines(fm, name, width);
        if (l > 2) { ++over; if (examples.size() < 8) examples << name; }
    }
    qInfo("%s: %d names, %d need more than two lines at %d px", label, names.size(), over, width);
    for (const QString &e : examples) qInfo("   example: %s", qPrintable(e));
    QHash<int,int> hist;
    for (const QString &name : names) hist[lines(fm, name, width)]++;
    QList<int> keys = hist.keys();
    std::sort(keys.begin(), keys.end());
    for (int k : keys) qInfo("   %d line(s): %d", k, hist.value(k));
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const int id = QFontDatabase::addApplicationFont(QStringLiteral("/home/sandbox/dawak-desktop/assets/Cairo-Regular.ttf"));
    const QStringList fams = QFontDatabase::applicationFontFamilies(id);
    QFont base = app.font();
    QFont arabic = base;
    if (!fams.isEmpty()) arabic.setFamily(fams.first());
    QFont smallLatin = base; smallLatin.setPixelSize(12);
    QFont smallArabic = arabic; smallArabic.setPixelSize(12);
    qInfo("latin family: %s | arabic family: %s", qPrintable(base.family()),
          fams.isEmpty() ? "(none)" : qPrintable(fams.first()));
    report("name_ar at 150 (Arabic face)", load(QStringLiteral("/tmp/cap/names_ar.txt")), smallArabic, 150);
    report("name_en at 150 (Latin face)", load(QStringLiteral("/tmp/cap/names_en.txt")), smallLatin, 150);
    return 0;
}
