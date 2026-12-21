// dawak_gui - the window.
//
// The shape is the shop's, not a demo's: a header band with the shop and the
// language switch, a row of sections across the top with the dashboard first, a
// body of cards and panels, and a status strip along the bottom.
//
// What it refuses to do: invent a figure. Every number on the dashboard is read
// from the service or is an honest empty state. There is no sale yet, so the
// sales figures are zero and say so; there is no stock quantity in the medicine
// catalogue, so the inventory panel says there is nothing to show rather than
// drawing a shape.
//
//   dawak_gui                     open the window
//   dawak_gui --lang en           open it in English, left to right
//   dawak_gui --screenshot FILE   save the window as a PNG and exit
//   dawak_gui --data-dir PATH     where the service's token and socket live

#include "dawak/domain/version_info.h"
#include "dawak/shared/cards.h"
#include "dawak/shared/counts.h"
#include "dawak/shared/grid_units.h"
#include "dawak/shared/service_client.h"
#include "dawak/shared/service_protocol.h"
#include "ui_metrics.h"

#include <QApplication>
#include <QStyledItemDelegate>
#include <memory>
#include <QButtonGroup>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QEventLoop>
#include <QPalette>
#include <QDialogButtonBox>
#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QUuid>
#include <QDesktopServices>
#include <QScreen>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QImage>
#include <QIcon>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QMessageBox>
#include <QLibraryInfo>
#include <QTranslator>
#include <QHash>
#include <QMouseEvent>
#include <QLabel>
#include <QListWidget>
#include <QCheckBox>
#include <QLineEdit>
#include <QRadioButton>
#include <QResizeEvent>
#include <QTabWidget>
#include <QLocale>
#include <QLocalSocket>
#include <QPainter>
#include <QPdfWriter>
#include <QPainterPath>
#include <QPointer>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QShortcut>
#include <QKeySequence>
#include <QScrollArea>
#include <functional>
#include <memory>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSharedPointer>
#include <QSpinBox>
#include <QSplitter>
#include <QHeaderView>
#include <QStackedWidget>
#include <QTableWidget>
#include <QSysInfo>
#include <QTextLayout>
#include <QTextOption>
#include <QTextStream>
#include <QToolButton>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QSettings>

#include "dawak/data_location.h"
#include "dawak/printing/escpos_encoder.h"
#include "dawak/printing/qt_receipt_printer.h"
#include "dawak/printing/receipt_bitmap.h"
#include "dawak/printing/receipt_print_types.h"
#include "dawak/printing/windows_raw_spooler.h"
#include <QFileSystemModel>
#include <QIdentityProxyModel>
#include <QTreeView>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QtGlobal>

#include <functional>

namespace {

enum class Lang { Arabic, English };
Lang g_lang = Lang::Arabic;

// The leaner till, offered as an option: the tile strip is not drawn on the
// selling screen and the payment method sits on the amount row instead of a row
// of its own. Nothing else changes, and the default till is exactly as it was.
bool g_leanTill = false;

// The design preview: the dashboard drawn in the Behance pharmacy dashboard's
// language, and only the dashboard. The three faces it needs are set once at
// start-up; an empty family falls back to the bundled ones, so a build without
// the Poppins files still draws the page.
QString g_poppins;
QString g_poppinsMedium;
QString g_poppinsSemiBold;
bool g_designPreview = false;

// The family Cairo registered as, once main has loaded it. The windows pass it
// around in their own fonts, but a dialog that builds a label with a plain
// QFont() gets the application's default family instead, and the same name then
// draws its digits with a different shape than the list behind it.
QString g_arabicFamily;
// The family Inter registered as: the Latin face, used wherever a figure has to
// stay Latin inside an Arabic line.
QString g_latinFamily;

// One translation point for the whole window.
QString S(const char *ar, const char *en)
{
    return QString::fromUtf8(g_lang == Lang::Arabic ? ar : en);
}

// Arabic counts do not work like English ones: one and two have their own
// words, three to ten take a plural, and eleven and up go back to a singular
// noun. The forms live in dawak/shared/counts.h, where the test reads them too.
QString arCount(int n, const char *one, const char *two, const char *few, const char *many)
{
    return dawak::shared::arabicCount(n, one, two, few, many);
}

// The palette is the design Joa approved on 17 December: a deep teal sidebar,
// a light grey canvas, white cards with a hairline, lime for the one thing on
// the page that is the main action, and the status colours for pills. Red is
// kept for danger only.
const QColor kInk(QStringLiteral("#0B1F1C"));
const QColor kMuted(QStringLiteral("#6B7280"));
// One page size for every catalogue search: the till's list and the products
// window said "showing 50" and "showing 200" of the same catalogue in the same
// breath, and the two footers read as two different facts.
const int kCataloguePage = 200;
const QColor kPaper(QStringLiteral("#F7F7F7"));
const QColor kPanel(QStringLiteral("#FFFFFF"));
const QColor kRule(QStringLiteral("#E9ECEC"));
const QColor kAccent(QStringLiteral("#003032"));
const QColor kBand(QStringLiteral("#003032"));
// The one filled colour on a page: the main action, and the active nav row.
const QColor kPrimary(QStringLiteral("#D7F172"));
const QColor kOnPrimary(QStringLiteral("#003032"));
// The pale band the head of a table sits on, and the muted teal of a second
// dark surface.
const QColor kHead(QStringLiteral("#E1E7E5"));
const QColor kTealMid(QStringLiteral("#1E4741"));
// Status ink. The pills behind them are kMint, kPaleYellow and kPalePink.
const QColor kCardBlue(QStringLiteral("#003032"));
const QColor kCardGreen(QStringLiteral("#177245"));
const QColor kCardOrange(QStringLiteral("#8A6D00"));
const QColor kCardPurple(QStringLiteral("#1E4741"));

// Where the program writes its log. It follows the data folder, which is the
// one folder the program is certain it can write to, and it is the same folder
// the data service keeps its own log in, so one folder holds everything the
// shop would send when something goes wrong.
QString g_logDir;

void writeStartLine(const QString &name)
{
    const QString base = g_logDir.isEmpty() ? QDir::current().absolutePath() : g_logDir;
    const QString path = QDir(base).filePath(name + QStringLiteral(".log"));
    QFile log(path);
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    QTextStream out(&log);
    out << QDateTime::currentDateTime().toString(Qt::ISODate) << " " << name << " started, version "
        << QString::fromStdString(dawak::domain::version_string()) << ", qt " << qVersion()
        << ", baseline " << QString::fromStdString(dawak::domain::qt_baseline_tag()) << "\n";
    out.flush();
}

void appendLog(const QString &name, const QString &line)
{
    const QString base = g_logDir.isEmpty() ? QDir::current().absolutePath() : g_logDir;
    QFile log(QDir(base).filePath(name + QStringLiteral(".log")));
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    QTextStream out(&log);
    out << QDateTime::currentDateTime().toString(Qt::ISODate) << " " << line << "\n";
    out.flush();
}

// The shop's three faces, bundled beside the program as static instances of the
// variable originals its site is set in. Qt loads TTF, not woff2 and not the
// variable source, so the instances are made once when they are added here
// rather than at every start; assets/FONTS.md says where each came from and
// which axis values it was frozen at.
struct BundledFonts
{
    QString arabic;      // Cairo, the Arabic face
    QString latin;       // Inter, the Latin face
    QString poppins;     // Poppins Regular, the design preview's face
    QString poppinsMedium;
    QString poppinsSemiBold;
};

// Where the faces sit: beside the executable in an installed copy, one and two
// folders up in a build tree, and the repository's own assets folder when the
// program is run from the source tree.
QString assetsDir()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {appDir + QStringLiteral("/assets"),
                                    appDir + QStringLiteral("/../assets"),
                                    appDir + QStringLiteral("/../../assets"),
                                    QStringLiteral("assets")};
    for (const QString &path : candidates) {
        if (QFileInfo(path + QStringLiteral("/Cairo-Regular.ttf")).exists())
            return QFileInfo(path).absoluteFilePath();
    }
    return QString();
}

QString loadFamilyFile(const QString &dir, const QString &file)
{
    const QString path = dir + QLatin1Char('/') + file;
    if (!QFileInfo::exists(path))
        return QString();
    const int id = QFontDatabase::addApplicationFont(path);
    if (id < 0)
        return QString();
    const QStringList families = QFontDatabase::applicationFontFamilies(id);
    return families.isEmpty() ? QString() : families.first();
}

BundledFonts loadBundledFonts()
{
    BundledFonts out;
    const QString dir = assetsDir();
    if (dir.isEmpty())
        return out;
    // One weight of each. A heading that asks for bold gets the same file,
    // emboldened by the rasteriser: a second file per family is bytes the shop
    // pays for on every install to draw a word a little heavier.
    out.arabic = loadFamilyFile(dir, QStringLiteral("Cairo-Regular.ttf"));
    out.latin = loadFamilyFile(dir, QStringLiteral("Inter-Regular.ttf"));
    // The design preview's face. Poppins is SIL Open Font License, and its
    // licence file sits beside the three files it covers.
    out.poppins = loadFamilyFile(dir, QStringLiteral("Poppins-Regular.ttf"));
    out.poppinsMedium = loadFamilyFile(dir, QStringLiteral("Poppins-Medium.ttf"));
    out.poppinsSemiBold = loadFamilyFile(dir, QStringLiteral("Poppins-SemiBold.ttf"));
    return out;
}

// A container's own look belongs to the container. Qt cascades a widget's
// stylesheet to its children, so a box drawn with `QWidget { border: ... }`
// paints a border around every label inside it; scoping the rule to the box's
// object name keeps the frame on the box.
// One table style for the whole program: a white card, a hairline, the pale
// head band, and rows separated by a hairline instead of a grid of lines.
QString tableCss()
{
    return QStringLiteral("QTableView { background: #FFFFFF; border: 1px solid #E9ECEC;"
                          " border-radius: 10px; gridline-color: #F1F3F3;"
                          " selection-background-color: #E1FCEB; selection-color: #0B1F1C;"
                          " outline: 0; }"
                          "QTableView::item { border-bottom: 1px solid #F1F3F3; padding: 3px 8px; }"
                          "QHeaderView::section { background: #E1E7E5; color: #6B7280;"
                          " border: none; border-bottom: 1px solid #E9ECEC; padding: 6px 8px; }");
}

// A field: white, one hairline, a soft corner. Focus is the only thing that
// changes, and it changes to the deep teal rather than to a glow.
QString fieldCss()
{
    return QStringLiteral("background: #FFFFFF; border: 1px solid #E9ECEC; border-radius: 8px;"
                          " padding: 5px 9px; color: #0B1F1C;");
}

void styleBox(QWidget *widget, const QString &css)
{
    widget->setObjectName(QStringLiteral("box"));
    widget->setStyleSheet(QStringLiteral("QWidget#box { ") + css + QStringLiteral(" }"));
}

// Every text field in a form is the same box, and it keeps its own height.
//
// A grid given less room than its rows need squeezes the fields rather than
// growing the panel, and a field squeezed below its own text cuts the tops and
// bottoms off the letters - which is why a filled value read paler in the
// Arabic window than the same value in a list row above it. The height belongs
// to the field, so no language and no window can take it away.
QLineEdit *formField(const QFont &body, const QString &placeholder)
{
    auto *field = new QLineEdit;
    field->setFont(body);
    field->setPlaceholderText(placeholder);
    field->setStyleSheet(fieldCss());
    // The height the box asks for itself, at the size the box's own text and
    // padding need. Arabic metrics run taller than the Latin face, so the field
    // is taller in Arabic: that is the field's business, not a constant's.
    field->setFixedHeight(qMax(dawak::metrics::ControlHeight, field->sizeHint().height()));
    return field;
}

// A field holding an amount the cashier is about to replace.
//
// The till opens the cash box with the exact total already in it, and the
// cashier's next move is to type what the customer handed over. Without this,
// a click puts the caret in the middle of "45.00" and the note he types lands
// inside the figure: 100 becomes 45.1000, which reads as 45.10, and the screen
// tells him to give 0.10 change on a hundred. The first click selects the whole
// amount, so what he types replaces it. Every click on the field selects the
// whole figure, because a click that quietly puts a caret inside it is the
// mistake this guards against; a single wrong digit is corrected with the arrow
// keys, which do not go through here.
class AmountEdit : public QLineEdit
{
public:
    explicit AmountEdit(QWidget *parent = nullptr) : QLineEdit(parent) {}

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        QLineEdit::mousePressEvent(event);
        selectAll();
    }
};

// QLabel mirrors a side request (AlignLeft or AlignRight) against the direction
// of its own text, not against the widget's direction. So in the Arabic window
// AlignRight on Arabic text draws at the left edge, while the same request on a
// figure like "25069" draws at the right edge, because digits count as left to
// right. The alignment that lands on the reading edge therefore depends on the
// text, and this decides it: ask for the opposite side when the text reads
// right to left, and Qt's mirroring puts it where it belongs.
bool textStartsRightToLeft(const QString &text)
{
    for (const QChar character : text) {
        if (!character.isLetter())
            continue; // figures and punctuation are neutral here
        const ushort code = character.unicode();
        return (code >= 0x0590 && code <= 0x08FF) || (code >= 0xFB1D && code <= 0xFDFF)
               || (code >= 0xFE70 && code <= 0xFEFF);
    }
    return false;
}

Qt::Alignment leadAlign(const QString &text = QString())
{
    const bool textRightToLeft = textStartsRightToLeft(text);
    if (g_lang == Lang::Arabic)
        return (textRightToLeft ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter;
    return (textRightToLeft ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter;
}

// A label whose alignment is read from its text every time the text changes.
// makeLabel fixes the alignment from the text it is handed, which is right for a
// label that is written once; a label created empty and filled in later kept the
// left alignment an empty string gave it, so a customer's summary sat at the far
// left of an Arabic card under a name at the far right.
void setLeadText(QLabel *label, const QString &text)
{
    // The base direction decides where a line that starts with a number puts
    // that number. "3 عمليات شراء · 1,768.00 ج.م" in a left-to-right label read
    // as "3" at the far left with the currency first, which is the sentence
    // backwards. The paragraph runs right to left in Arabic, so the label does.
    label->setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    // A right-to-left mark in front of the line, because a line that starts with
    // a digit has no strong Arabic character to set its direction: without this
    // "3 عمليات شراء · 1,768.00 ج.م" painted the count at the far left and the
    // currency first, which is the sentence backwards. The mark is invisible.
    label->setText(g_lang == Lang::Arabic ? QString(QChar(0x200F)) + text : text);
    label->setAlignment(leadAlign(text));
}

// A note line that has nothing to say takes no room. The delivery panel needs
// every line it can get in Arabic, where the fields run taller than the Latin
// ones, and an empty hint sitting under the buttons was costing it a whole row.
void setNoteLine(QLabel *label, const QString &text)
{
    setLeadText(label, text);
    label->setVisible(!text.isEmpty());
}

QLabel *makeLabel(const QString &text, const QFont &font, const QColor &colour,
                  Qt::Alignment alignment = Qt::Alignment())
{
    auto *label = new QLabel(text);
    label->setFont(font);
    label->setAlignment(!alignment ? leadAlign(text) : alignment);
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(colour.name()));
    label->setWordWrap(true);
    return label;
}

// A medicine is named by two lines everywhere it is named, in both windows.
// The Arabic name in this catalogue is often only the beginning of the name:
// "5-HT 200 MG 60 CAPS. (ILLEGAL IMPORT)" has the Arabic name "5-هت", and two
// strengths of one drug read identically in Arabic. A line that reads "5-هت"
// cannot be dispensed from, so the Latin name sits under the Arabic one in a
// smaller, quieter style, and the Arabic name stays the line the shop reads.
QString isolateRuns(const QString &text);
// A date, held left to right inside whatever line it is put into. A right to
// left paragraph reverses the segments of 2026-11-30 and paints 30-11-2026,
// so the same date then has two shapes on one screen. Every date that goes
// into a line of text goes through here.
QString dateText(const QString &iso);
// The boxes a line takes, as the till writes them on the line.
QString lotsText(const QJsonArray &lots);

// A label that shortens its text with an ellipsis rather than clipping it. A
// clipped price is worse than a clipped name, and a clipped name has to look
// shortened so the cashier knows there is more of it.
class ElidedLabel : public QLabel
{
public:
    ElidedLabel(const QString &text, const QFont &font, const QColor &colour)
        : QLabel(text), m_full(text), m_colour(colour)
    {
        setFont(font);
        setAlignment(leadAlign(text));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        setMinimumWidth(0);
        setWordWrap(false);
    }
    // Its natural width is what it wants; it may shrink to nothing, which is
    // what makes the ellipsis appear. A zero width hint let the cell's layout
    // pack the label and the name drifted away from the column's edge.
    QSize sizeHint() const override
    {
        return QSize(fontMetrics().horizontalAdvance(m_full) + 2, QLabel::sizeHint().height());
    }
    QSize minimumSizeHint() const override { return QSize(0, fontMetrics().height()); }
    void setFullText(const QString &value)
    {
        m_full = value;
        updateGeometry();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setFont(font());
        painter.setPen(m_colour);
        painter.drawText(rect(), int(alignment() | Qt::AlignVCenter),
                         fontMetrics().elidedText(m_full, Qt::ElideRight, width()));
    }

private:
    QString m_full;
    QColor m_colour;
};

// A table cell that holds two lines. A cell widget was the wrong tool: the
// view gave it the width of the widget's own size hint, so the name sat at the
// left of a wide column while its header sat at the right. The delegate paints
// both lines against the cell's edge, in whichever direction the window reads.
class NameCellDelegate : public QStyledItemDelegate
{
public:
    explicit NameCellDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString latin = index.data(Qt::UserRole + 1).toString();
        const Qt::Alignment align =
            Qt::Alignment(index.data(Qt::UserRole + 2).toInt()) | Qt::AlignVCenter;
        opt.text.clear();
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        const bool selected = opt.state & QStyle::State_Selected;
        const QColor first = selected ? opt.palette.color(QPalette::HighlightedText) : kInk;
        const QColor second = selected ? first : kMuted;
        const QRect box = opt.rect.adjusted(6, 3, -6, -3);
        const QFontMetrics main(opt.font);
        QFont smallFont = opt.font;
        const qreal points = opt.font.pointSizeF() > 0 ? opt.font.pointSizeF() : 10.0;
        smallFont.setPointSizeF(points * 0.8);
        const QFontMetrics small(smallFont);

        // Placed by hand: an alignment flag is read in the text's own direction,
        // so Qt::AlignRight in a right-to-left window put the ink at the left
        // edge, under a header that was placed the other way.
        const bool toRight = bool(align & Qt::AlignRight);
        auto line = [&](const QFont &font, const QColor &colour, const QString &text, int top) {
            const QFontMetrics metrics(font);
            // simplified(), because a name that carries a line break of its own
            // drew a second line over the row below it: a cell is two lines,
            // the name and the Latin name, and never three.
            const QString shown = metrics.elidedText(text.simplified(), Qt::ElideRight, box.width());
            painter->setFont(font);
            painter->setPen(colour);
            // Drawn in a rectangle with the single-line flag rather than at a
            // point: a name that mixes Arabic letters with Latin digits needs
            // Qt's own bidi layout, and drawing it point by point put the runs
            // on top of each other.
            const QRect lineBox(box.left(), top, box.width(), metrics.height());
            const int flags = (toRight ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignTop
                              | Qt::TextSingleLine;
            painter->drawText(lineBox, flags, shown);
        };
        painter->save();
        // The medicine name is Arabic even in an English window, and a line
        // that takes its digits from Poppins and its letters from Cairo draws
        // them at two baselines inside one word. The name line is set in the
        // Arabic face entire.
        QFont nameFont = opt.font;
        if (!g_arabicFamily.isEmpty())
            nameFont.setFamilies(QStringList() << g_arabicFamily);
        line(nameFont, first, index.data(Qt::DisplayRole).toString(), box.top());
        if (!latin.isEmpty())
            // The second line starts under the first line's own face, not under
            // the cell's: the Arabic name is set in Cairo, whose line is taller
            // than Poppins', and measuring it with Poppins drew the two lines
            // into each other.
            // The cell is two slots, not two measured lines: the first name in
            // the top half and the second in the bottom half, so no pair of
            // faces can put them on one baseline whatever their metrics are.
            // The second name sits on the cell's bottom edge and the first on
            // its top, so the two slots are measured from the cell rather than
            // from a face whose line height changes with the language.
        if (!latin.isEmpty())
            line(smallFont, second, latin, box.top() + box.height() / 2);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return QSize(option.rect.width(), 44);
    }
};

QWidget *makeNameBlock(const QString &arabicName, const QString &latinName, const QFont &main,
                       const QFont &secondary, Qt::Alignment alignment = Qt::Alignment(),
                       bool elide = false)
{
    auto *block = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    block->setLayout(layout);
    if (elide) {
        // In the invoice a line may not grow: the name shortens with an ellipsis
        // and the Latin line, which only disambiguates, shortens too.
        block->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout->addWidget(new ElidedLabel(isolateRuns(arabicName), main, kInk));
        if (!latinName.trimmed().isEmpty())
            layout->addWidget(new ElidedLabel(isolateRuns(latinName), secondary, kMuted));
        return block;
    }
    layout->addWidget(makeLabel(isolateRuns(arabicName), main, kInk, alignment));
    if (!latinName.trimmed().isEmpty())
        layout->addWidget(makeLabel(isolateRuns(latinName), secondary, kMuted, alignment));
    return block;
}

// A catalogue has medicines whose Arabic name is only the strength - "1 2 3"
// for three different forms of the same thing - so two rows that lead with it
// are indistinguishable at a glance in the list the pharmacist picks from.
// A name with no Arabic letter in it gives way to the Latin name, in either
// language. Arabic-Indic digits count as digits, not letters.
bool arabicNameIdentifies(const QString &name)
{
    for (const QChar &ch : name) {
        const ushort u = ch.unicode();
        const bool letter = (u >= 0x0621 && u <= 0x064A) || (u >= 0x0671 && u <= 0x06D3)
                            || (u >= 0xFB50 && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFF);
        if (letter)
            return true;
    }
    return false;
}

// Which of a medicine's two names a surface leads with, and which it shows
// under it. Every surface the shop reads a medicine name on asks this one
// function: the till list, the products table, the invoice line, the return
// dialog, the printed slip and the inventory list. The rule is one rule: a name
// with no Arabic letter in it, or one that another medicine answers to, leads
// with its Latin name, because on its own the Arabic name cannot tell it from
// its neighbour; and an English window leads with the Latin name always.
//
// This function decides only which name goes first. Each surface draws its own
// runs through isolateRuns, so a digit run keeps its order inside a
// right-to-left line, and each surface draws in the window's own font.
struct MedicineNames
{
    QString lead;
    QString second;
    bool latinLeads = false;
};

MedicineNames medicineNames(const QString &nameAr, const QString &nameEn, bool nameArShared,
                            bool english)
{
    MedicineNames names;
    names.lead = nameAr;
    names.second = nameEn;
    if (!nameEn.trimmed().isEmpty()) {
        const bool ambiguous = !arabicNameIdentifies(nameAr) || nameArShared;
        names.latinLeads = english || ambiguous;
    }
    if (names.latinLeads) {
        names.lead = nameEn;
        names.second = nameAr;
    }
    return names;
}

// The invoice's own name block. The name that identifies the line may take two
// lines and the second name one; the row then grows to hold them, because a
// name that is cut short tells the cashier less than a name that wraps. The
// width is the invoice panel's name column, so the same name breaks at the
// same place in both languages.
// The room one line of this face really takes: the line spacing is the gap
// between baselines, and Cairo's Arabic descenders reach past it, so a label
// given exactly the spacing cut the bottom of its last line.
int nameLinePx(const QFont &font)
{
    const QFontMetrics metrics(font);
    return qMax(metrics.lineSpacing(),
                qMax(metrics.boundingRect(QStringLiteral("اج")).height(),
                     metrics.boundingRect(QStringLiteral("Ag")).height()));
}

QWidget *makeInvoiceNameBlock(const QString &lead, const QString &second, const QFont &leadFont,
                              const QFont &secondFont, int width, int *linesOut)
{
    auto *block = new QWidget;
    block->setObjectName(QStringLiteral("invoiceNameBlock"));
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    block->setLayout(layout);
    auto addWrapped = [&](const QString &text, const QFont &font, const QColor &colour, int maxLines) {
        auto *label = new QLabel(isolateRuns(text));
        label->setFont(font);
        label->setAlignment(leadAlign(text));
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color: %1;").arg(colour.name()));
        const QFontMetrics metrics(font);
        // Count the lines by wrapping the words the way the label will, at the
        // same width. Asking QFontMetrics for a wrapped bounding rect answers
        // with one line here, and a label given one line of height drops the
        // rest of a name that needs two.
        int lines = 1;
        int lineWidth = 0;
        for (const QString &word : text.split(QLatin1Char(' '))) {
            const int wordWidth = metrics.horizontalAdvance(word);
            const int spaceWidth = lineWidth > 0 ? metrics.horizontalAdvance(QLatin1Char(' ')) : 0;
            if (lineWidth > 0 && lineWidth + spaceWidth + wordWidth > width) {
                ++lines;
                lineWidth = wordWidth;
            } else {
                lineWidth += spaceWidth + wordWidth;
            }
        }
        lines = qMin(lines, maxLines);
        // The line spacing is the gap between baselines, not the room a glyph
        // takes: Cairo's Arabic descenders reach past it, and a label given
        // exactly the spacing cut the bottom of its last line. The tallest of
        // the two scripts decides.
        label->setFixedHeight(lines * nameLinePx(font));
        label->setMinimumWidth(0);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        layout->addWidget(label);
        return lines;
    };
    // The identifying name takes the lines it needs, up to six, and the second
    // name up to two. The catalogue was measured against this column: of 25,069
    // Arabic names none needs more than three lines, and the longest Latin name
    // needs six, so nothing in the catalogue is cut. A row that grows is a row
    // the cashier can scroll to; a name that is cut is a medicine the cashier
    // cannot identify.
    const int leadLines = addWrapped(lead, leadFont, kInk, 6);
    int secondLines = 0;
    if (!second.trimmed().isEmpty())
        secondLines = addWrapped(second, secondFont, kMuted, 2);
    if (linesOut)
        *linesOut = leadLines + secondLines;
    return block;
}

// The block is built before its row is laid out, so the width the name will be
// drawn at is not known when the labels are measured: the guess passed in was
// narrower than the column, which wrapped a name that fits on one line and gave
// the row twice the height the name needs. An over-tall row then had no room on
// the invoice and its second name was the part that got cut. So the block is
// measured again at its real width once it has one.
void fitInvoiceNameBlock(QWidget *block)
{
    if (!block)
        return;
    const int width = block->width();
    if (width <= 0)
        return;
    const QList<QLabel *> labels = block->findChildren<QLabel *>();
    int total = 0;
    int index = 0;
    for (QLabel *label : labels) {
        const int maxLines = index == 0 ? 6 : 2;
        ++index;
        const QFontMetrics metrics(label->font());
        const QRect wrapped = metrics.boundingRect(QRect(0, 0, width, 100000),
                                                   Qt::TextWordWrap, label->text());
        const int spacing = qMax(1, metrics.lineSpacing());
        int lines = qMax(1, qRound(double(wrapped.height()) / double(spacing)));
        lines = qMin(lines, maxLines);
        const int height = lines * nameLinePx(label->font());
        if (label->height() != height)
            label->setFixedHeight(height);
        total += height;
    }
    if (total > 0 && block->height() != total)
        block->setFixedHeight(total);
}

struct Handshake
{
    bool ok = false;
    QString detail;
    int schemaVersion = 0;
};

// Whether the service is there, and what schema it keeps. The window asks once
// at the start and says so in the corner, so a program whose data service did
// not start looks different from one that did.
Handshake handshakeWithService(const QString &dataDir)
{
    Handshake result;
    // Short: this runs while the window is coming up, and the answer is a
    // yes-or-no about a process on this machine.
    dawak::shared::Deadlines deadlines;
    deadlines.connectMs = 800;
    deadlines.readMs = 1500;
    QJsonObject reply;
    QString error;
    if (!dawak::shared::callService(dataDir, QStringLiteral("ping"), QJsonObject(), &reply, &error,
                                    deadlines)) {
        result.detail = QStringLiteral("unavailable (%1)").arg(error);
        return result;
    }
    result.ok = true;
    result.schemaVersion = reply.value(QStringLiteral("schema_version")).toInt();
    result.detail = QStringLiteral("ok (schema %1)").arg(result.schemaVersion);
    return result;
}

struct CatalogueRow
{
    QString id;
    QString name;
    QString nameEn;
    QString unit;
    QString unitEn;
    int pricePiasters = 0;
    // Whether a price was ever recorded for this medicine. A medicine the file
    // carried with no price, or with a zero where a price belongs, is not free:
    // it is one whose price nobody has written down, and the till must not ring
    // it at nothing.
    bool priceKnown = true;
    QString barcode;
    // Whether this medicine has ever been counted. The inventory list shows it
    // on the row, because a counted item and an uncounted one behave
    // differently and must not look the same.
    bool tracked = false;
    // What the six-column grid draws: how many batches the medicine has, how
    // many sellable units are on the shelf, when the nearest of them goes off,
    // and the pack factor that turns those units into packs and loose pieces.
    int batchCount = 0;
    int onHand = 0;
    QString nearestExpiry;
    int packFactor = 0;
    int saleUnitFactor = 0;
    QString packUnit;
    // Whether another medicine carries the same Arabic name, so a row that
    // leads with it cannot be told from its neighbour.
    bool nameArShared = false;
};

// Money a person reads: 10,141.00 and not 10141.00. The shop's day's takings
// are five figures before lunch, and a bare run of digits is read one digit at
// a time and miscounted. The grouping is the same one the catalogue counts use,
// so a number looks the same wherever it is printed.
QString moneyText(int piasters)
{
    const bool negative = piasters < 0;
    const int magnitude = negative ? -piasters : piasters;
    const QString text =
        QStringLiteral("%1.%2")
            .arg(dawak::shared::groupedNumber(magnitude / 100))
            .arg(magnitude % 100, 2, 10, QLatin1Char('0'));
    return negative ? QStringLiteral("-") + text : text;
}

// What an amount in a field is worth, in piasters, whether it was typed or the
// program wrote it there itself. moneyText groups its thousands ("2,500.00"),
// and reading one of those back with QString::toDouble fails on the comma: the
// cash field was filled with the total and the till then refused to post it,
// saying no amount had been entered. Every money field reads through here.
bool parseMoneyText(const QString &text, int *piasters)
{
    QString cleaned;
    cleaned.reserve(text.size());
    for (const QChar ch : text.trimmed()) {
        const ushort code = ch.unicode();
        // A comma or a space as a group separator, the two Arabic separators,
        // and the thin spaces a copied figure can carry.
        if (code == u',' || code == u' ' || code == 0x00A0 || code == 0x066C || code == 0x2009
            || code == 0x202F)
            continue;
        cleaned.append(ch);
    }
    if (cleaned.isEmpty())
        return false;
    bool ok = false;
    const double value = cleaned.toDouble(&ok);
    if (!ok)
        return false;
    if (piasters)
        *piasters = qRound(value * 100);
    return true;
}

// The currency word in the window's language, from one place. The Overview said
// "0.00 EGP" inside an Arabic window while the delivery page beside it said
// "ج.م", because each page wrote its own word.
QString currencyWord()
{
    return S(" ج.م", " EGP");
}

bool searchCatalogue(const QString &dataDir, const QString &text, int limit,
                     QVector<CatalogueRow> *rows, int *catalogueSize, QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("query"), text);
    extra.insert(QStringLiteral("limit"), limit);

    QJsonObject reply;
    // A search is a read: a short deadline is enough, and the person can type
    // again rather than wait on a service that is not answering.
    if (!dawak::shared::callService(dataDir, QStringLiteral("search"), extra, &reply, error,
                                    dawak::shared::deadlinesFor(QStringLiteral("search"))))
        return false;
    if (catalogueSize)
        *catalogueSize = reply.value(QStringLiteral("catalogue_size")).toInt();
    if (rows) {
        rows->clear();
        for (const QJsonValue &value : reply.value(QStringLiteral("rows")).toArray()) {
            const QJsonObject item = value.toObject();
            CatalogueRow row;
            row.id = item.value(QStringLiteral("id")).toString();
            row.name = item.value(QStringLiteral("name")).toString();
            row.nameEn = item.value(QStringLiteral("name_en")).toString();
            row.unit = item.value(QStringLiteral("unit")).toString();
            row.unitEn = item.value(QStringLiteral("unit_en")).toString();
            row.pricePiasters = item.value(QStringLiteral("price_piasters")).toInt();
            row.priceKnown = item.value(QStringLiteral("price_known")).toBool();
            row.barcode = item.value(QStringLiteral("barcode")).toString();
            row.tracked = item.value(QStringLiteral("tracked")).toBool();
            row.nameArShared = item.value(QStringLiteral("name_ar_shared")).toBool();
            row.batchCount = item.value(QStringLiteral("batch_count")).toInt();
            row.onHand = item.value(QStringLiteral("on_hand")).toInt();
            row.nearestExpiry = item.value(QStringLiteral("nearest_expiry")).toString();
            row.packFactor = item.value(QStringLiteral("pack_factor")).toInt();
            row.saleUnitFactor = item.value(QStringLiteral("sale_unit_factor")).toInt();
            row.packUnit = item.value(QStringLiteral("pack_unit")).toString();
            rows->append(row);
        }
    }
    return true;
}

// One attempt at a money action has one name.
//
// The service counts an attempt by the key it carries, so the same attempt
// arriving twice is one sale and not two. The key belongs to the attempt, not
// to the command: pressing the button again after a failure is the same
// attempt and keeps its name, while selling the same basket to the next
// customer is a new one and gets a new name. So a key is remembered against
// the exact request it was made for, and forgotten the moment that request
// succeeds.
QHash<QString, QPair<QString, QString>> g_requestKeys;

QString requestKeyFor(const QString &command, const QJsonObject &request)
{
    const QString fingerprint = QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(request).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha1)
            .toHex());
    const auto found = g_requestKeys.constFind(command);
    if (found != g_requestKeys.constEnd() && found->first == fingerprint)
        return found->second;
    const QString key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    g_requestKeys.insert(command, qMakePair(fingerprint, key));
    return key;
}

void forgetRequestKey(const QString &command)
{
    g_requestKeys.remove(command);
}

// What the window says when the service refuses. The code is for the log; the
// person gets a sentence in the language the window is in.
QString serviceFailureText(const QString &reason)
{
    return dawak::shared::failureTextFor(reason, g_lang == Lang::Arabic);
}

// One request to the service, one answer. Every caller that talks to the
// service goes through this, so the socket handling exists once, in
// service_client.h, where it is tested against a service that answers badly.
//
// A refusal is a failure here, not a success with a field in it: three of the
// callers used to check the status themselves and one of them forgot, which is
// how a refused write became a done one. The reply is still handed back, so a
// caller that knows a particular refusal by name can still say what it means.
bool serviceCall(const QString &dataDir, const QString &command, const QJsonObject &extra,
                 QJsonObject *reply, QString *error)
{
    QJsonObject answer;
    QString reason;
    const bool ok = dawak::shared::callService(dataDir, command, extra, &answer, &reason,
                                               dawak::shared::deadlinesFor(command));
    if (!answer.isEmpty() && reply)
        *reply = answer;
    if (!ok) {
        // The code goes where a person can look it up, and the window shows a
        // sentence. Without this line, a refusal leaves no trace at all.
        appendLog(QStringLiteral("service"),
                  QStringLiteral("%1 refused or failed: %2").arg(command, reason));
        if (error) {
            // "The shop said no" and "the program is not there" are different
            // things to a person at the counter: the first is about the work,
            // the second is about the machine. The prefix carries that
            // difference to whoever writes the sentence on the screen.
            const bool transport =
                reason.startsWith(QLatin1String("no-service"))
                || reason.startsWith(QLatin1String("no-answer"))
                || reason.startsWith(QLatin1String("closed"))
                || reason.startsWith(QLatin1String("cut-short"))
                || reason.startsWith(QLatin1String("unsent"));
            *error = (transport ? QStringLiteral("transport:") : QString())
                     + serviceFailureText(reason);
        }
        return false;
    }
    return true;
}

// The shop's own details: its name, where it is, what to call, the licence and
// tax numbers the inspector asks for, and who dispenses. They belong to the
// shop, not to the program, so they live in the database and are typed in
// Settings; a field the pharmacist never filled in is empty here, and the slip
// prints nothing for it rather than a label with a gap after it.
struct ShopDetails
{
    QString name;
    QString address;
    QString phone;
    QString licence;
    QString tax;
    QString pharmacist;
    QString syndicate;
    // Who the shop calls when the program will not start. Free text, empty
    // until the shop fills it in: the program has no number of its own to give,
    // and a made-up one would send a man to a stranger.
    QString supportContact;
    // The cash that was in the drawer before this program kept records. It is
    // the shop's own number, typed in Settings, and the running cash figure
    // starts from it rather than from an invented zero.
    int openingCashPiasters = 0;
    // What a delivery costs the customer, and the areas the shop delivers to.
    // Both are his to set: the program has no idea what a fare is in his town,
    // and an area list it invented would send a driver to a street that does
    // not exist.
    int deliveryFeePiasters = 0;
    QString deliveryAreas;
    // Whether a delivered order posts its sale into the till. On unless the
    // shop turned it off: the customer paid the driver, so the money is the
    // shop's and the day's takings are short if the order is not counted.
    bool deliveryPostsSale = true;
};

// The slip and the header band both read this, and Settings writes it, so the
// program shows the shop one name in both places.
ShopDetails g_shop;

ShopDetails shopDetailsFrom(const QJsonObject &settings)
{
    ShopDetails details;
    details.name = settings.value(QStringLiteral("shop_name")).toString().trimmed();
    details.address = settings.value(QStringLiteral("address")).toString().trimmed();
    details.phone = settings.value(QStringLiteral("phone")).toString().trimmed();
    details.licence = settings.value(QStringLiteral("licence_number")).toString().trimmed();
    details.tax = settings.value(QStringLiteral("tax_number")).toString().trimmed();
    details.pharmacist = settings.value(QStringLiteral("pharmacist_name")).toString().trimmed();
    details.syndicate =
        settings.value(QStringLiteral("pharmacist_syndicate")).toString().trimmed();
    details.openingCashPiasters =
        settings.value(QStringLiteral("opening_cash_piasters")).toString().toInt();
    details.deliveryFeePiasters =
        settings.value(QStringLiteral("delivery_fee_piasters")).toString().toInt();
    details.deliveryAreas = settings.value(QStringLiteral("delivery_areas")).toString().trimmed();
    details.supportContact = settings.value(QStringLiteral("support_contact")).toString().trimmed();
    // Absent means on: a shop that never answered is a shop where the delivery
    // was paid for, and the takings must include it.
    details.deliveryPostsSale =
        settings.value(QStringLiteral("delivery_posts_sale")).toString() != QLatin1String("0");
    return details;
}

// Reading them is not a fatal step: a shop that has filled nothing in, and a
// window opened before the service is up, both print the slip the program
// printed before these fields existed.
bool readShopDetails(const QString &dataDir, ShopDetails *details, QString *error)
{
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("settings_get"), QJsonObject(), &reply, error))
        return false;
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        *error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    *details = shopDetailsFrom(reply.value(QStringLiteral("settings")).toObject());
    return true;
}

// The two printed documents, as the designer last saved them. Read once at
// startup like the shop's own details: a slip printed after a sale carries the
// design that was saved, and a window that never opened the designer prints the
// defaults the service answers with.
QJsonObject g_receiptDesign;
QJsonObject g_invoiceDesign;

// A design answers "does this line print" with a boolean, and answers it for
// every line it knows. A key that is absent means the design predates that
// line, and a line the design says nothing about prints: losing a shop's
// address off its paper is the worse mistake.
bool designShows(const QJsonObject &design, const char *key)
{
    const QJsonValue value = design.value(QString::fromLatin1(key));
    return value.isUndefined() ? true : value.toBool();
}

QString designLine(const QJsonObject &design, const char *key)
{
    return design.value(QString::fromLatin1(key)).toString().trimmed();
}

// The paper the slip is printed on. 58 mm and 80 mm are the two widths a till
// printer takes, and the service refuses anything else, so this reads a width
// it can trust and falls back to the wider paper rather than to nothing.
int designPaperMm(const QJsonObject &design)
{
    const int paper = design.value(QStringLiteral("paper_mm")).toInt(80);
    return paper == 58 ? 58 : 80;
}

// Where one field of a printed sheet sits, in the paper's own pixels.
//
// A sheet used to be a fixed column of lines: the shop chose which lines printed
// and nothing else. The designer puts the lines on the paper where he drags
// them, so every field the sheet draws asks this for its place first. A field
// with no entry has never been dragged and sits where the flow puts it, which is
// exactly the sheet this program printed before the designer existed.
struct FieldPlace
{
    bool placed = false;
    int x = 0;
    int y = 0;
    int w = 0; // 0: as wide as the paper allows
};

// Where each field of the last sheet drawn actually landed, in the paper's own
// pixels. The designer draws the sheet and then puts a handle on each of these
// boxes, so what he drags is where the ink is, not a list of numbers beside it.
QHash<QString, QRect> g_fieldRects;

FieldPlace fieldPlace(const QJsonObject &design, const char *id)
{
    FieldPlace place;
    const QJsonObject fields = design.value(QStringLiteral("fields")).toObject();
    const QJsonValue entry = fields.value(QString::fromLatin1(id));
    if (!entry.isObject())
        return place;
    const QJsonObject rect = entry.toObject();
    place.placed = true;
    place.x = rect.value(QStringLiteral("x")).toInt();
    place.y = rect.value(QStringLiteral("y")).toInt();
    place.w = rect.value(QStringLiteral("w")).toInt();
    return place;
}

bool readDocumentDesigns(const QString &dataDir, QString *error)
{
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("templates_get"), QJsonObject(), &reply, error))
        return false;
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        *error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    const QJsonObject templates = reply.value(QStringLiteral("templates")).toObject();
    g_receiptDesign = templates.value(QStringLiteral("receipt")).toObject();
    g_invoiceDesign = templates.value(QStringLiteral("invoice")).toObject();
    return true;
}

// The day's sales as the service knows them. Nothing here is computed in the
// window: the figures are the database's answer to a question about the day.
struct SaleRow
{
    QString kind; // "sale" or "void"
    int number = 0;
    QString postedAt;
    int lineCount = 0;
    int unitCount = 0;
    int totalPiasters = 0;
    bool voided = false;
};

struct SaleSummary
{
    bool ok = false;
    QString error;
    int saleCount = 0;
    int grossPiasters = 0;
    int voidCount = 0;
    int voidPiasters = 0;
    int returnCount = 0;
    int returnPiasters = 0;
    int totalPiasters = 0; // the day's takings: gross minus voids
    int unitCount = 0;
    int stockMovementCount = 0;
    QVector<SaleRow> recent;
};

bool readSaleSummary(const QString &dataDir, SaleSummary *summary, const QString &day = QString())
{
    QJsonObject extra;
    extra.insert(QStringLiteral("day"), day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate)
                                                      : day);
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("sale_summary"), extra, &reply, &summary->error))
        return false;
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        summary->error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    summary->saleCount = reply.value(QStringLiteral("sale_count")).toInt();
    summary->grossPiasters = reply.value(QStringLiteral("gross_piasters")).toInt();
    summary->voidCount = reply.value(QStringLiteral("void_count")).toInt();
    summary->voidPiasters = reply.value(QStringLiteral("void_piasters")).toInt();
    summary->returnCount = reply.value(QStringLiteral("return_count")).toInt();
    summary->returnPiasters = reply.value(QStringLiteral("return_piasters")).toInt();
    summary->totalPiasters = reply.value(QStringLiteral("total_piasters")).toInt();
    summary->unitCount = reply.value(QStringLiteral("unit_count")).toInt();
    summary->stockMovementCount = reply.value(QStringLiteral("stock_movement_count")).toInt();
    summary->recent.clear();
    for (const QJsonValue &value : reply.value(QStringLiteral("recent")).toArray()) {
        const QJsonObject item = value.toObject();
        SaleRow row;
        row.kind = item.value(QStringLiteral("kind")).toString();
        row.number = item.value(QStringLiteral("number")).toInt();
        row.voided = item.value(QStringLiteral("voided")).toBool();
        row.postedAt = item.value(QStringLiteral("posted_at")).toString();
        row.lineCount = item.value(QStringLiteral("line_count")).toInt();
        row.unitCount = item.value(QStringLiteral("unit_count")).toInt();
        row.totalPiasters = item.value(QStringLiteral("total_piasters")).toInt();
        summary->recent.append(row);
    }
    summary->ok = true;
    return true;
}

struct CartLine
{
    QString medicineId;
    QString nameAr;
    QString nameEn;
    QString unitAr;
    QString unitEn;
    int unitPiasters = 0;
    int quantity = 1;
    bool nameArShared = false;
    // The boxes this line takes, when the cashier chose them himself instead of
    // letting the shelf decide: [{lot_id, quantity}], the reason he gave, and
    // the same plan as it is drawn on the line. All three empty means the line
    // follows the nearest expiry, which is what most lines do.
    QJsonArray chosenLots;
    QString lotReason;
    QString lotText;
};


// The price a medicine is missing, asked for at the till. Defined with the other
// forms further down; the till needs it by name.
int showPriceForm(QWidget *parent, const QFont &heading, const QFont &body, const QFont &small,
                  const QString &dataDir, const QString &nameAr, const QString &nameEn,
                  const QString &medicineId);

// Posting a sale sends the medicines, the quantities and how the money arrived,
// never a price: the service prices the sale from the catalogue at the moment it
// writes it, and it re-checks the payment arithmetic itself.
bool postSaleToService(const QString &dataDir, const QVector<CartLine> &lines,
                       const QJsonArray &payments, const QString &customerId, QJsonObject *sale,
                       QString *error)
{
    QJsonArray array;
    for (const CartLine &line : lines) {
        QJsonObject item;
        item.insert(QStringLiteral("medicine_id"), line.medicineId);
        item.insert(QStringLiteral("quantity"), line.quantity);
        // A line whose boxes the cashier chose carries them, and the reason, so
        // the shelf takes those boxes and the record says why.
        if (!line.chosenLots.isEmpty()) {
            item.insert(QStringLiteral("lots"), line.chosenLots);
            item.insert(QStringLiteral("reason"), line.lotReason);
        }
        array.append(item);
    }
    QJsonObject extra;
    extra.insert(QStringLiteral("lines"), array);
    extra.insert(QStringLiteral("branch"), QStringLiteral("main"));
    extra.insert(QStringLiteral("payments"), payments);
    if (!customerId.isEmpty())
        extra.insert(QStringLiteral("customer_id"), customerId);
    extra.insert(QStringLiteral("request_key"),
                 requestKeyFor(QStringLiteral("post_sale"), extra));
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("post_sale"), extra, &reply, error))
        return false;
    forgetRequestKey(QStringLiteral("post_sale"));
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        *error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    *sale = reply.value(QStringLiteral("sale")).toObject();
    return true;
}

// The reasons a shop actually gives, in the order they come up. The code is
// what is stored; the text is what the screen shows, so the record stays
// readable in either language.
struct ReasonOption
{
    const char *code;
    const char *ar;
    const char *en;
};

const ReasonOption kReasonOptions[] = {
    {"wrong-item", "صنف خطأ", "Wrong item"},
    {"customer-changed", "العميل غيّر رأيه", "Customer changed their mind"},
    {"damaged", "تالف أو منتهي", "Damaged or expired"},
    {"price-error", "خطأ في السعر", "Pricing error"},
    {"other", "سبب آخر", "Other reason"},
};
constexpr int kReasonCount = static_cast<int>(sizeof(kReasonOptions) / sizeof(kReasonOptions[0]));

QString reasonTextFor(const QString &code)
{
    for (int index = 0; index < kReasonCount; ++index) {
        if (code == QLatin1String(kReasonOptions[index].code))
            return S(kReasonOptions[index].ar, kReasonOptions[index].en);
    }
    // A record can carry a reason this version does not know - one written by a
    // later version, or by an import. The code is not a sentence: it was shown
    // to the cashier in English inside an Arabic window.
    return S("سبب غير مسجل", "Reason not recorded");
}

// A small modal: pick the reason from the short list, or type one. Returns
// false when the cashier cancels, and nothing is written in that case.
// Both dialogs are drawn inside the window rather than as separate windows.
// A second top-level window has nothing behind the parts its widgets do not
// paint, so on a server without a compositor - and on Windows 7 with DWM off -
// the till showed through the gaps between the fields. A child overlay paints
// its own scrim and its own panel, so it looks the same everywhere.
class Overlay : public QWidget
{
public:
    explicit Overlay(QWidget *host) : QWidget(host), host_(host)
    {
        setGeometry(host->rect());
        setFocusPolicy(Qt::StrongFocus);
        // Without this the widget is first filled with the parent's background,
        // so the scrim would blend against white instead of against the till.
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        host->installEventFilter(this);
    }
    ~Overlay() override { host_->removeEventFilter(this); }

    void setPanel(QWidget *panel) { panel_ = panel; }

    bool run()
    {
        setGeometry(host_->rect());
        // Take the window as it stands and dim that picture. Painting the tint
        // over live children leaves the ones that draw their own backgrounds
        // reading brighter than the rest; a snapshot recedes as one piece.
        snapshot_ = host_->grab();
        show();
        raise();
        setFocus();
        QEventLoop loop;
        loop_ = &loop;
        loop.exec();
        loop_ = nullptr;
        hide();
        return accepted_;
    }

    void finish(bool accepted)
    {
        accepted_ = accepted;
        if (loop_)
            loop_->quit();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        if (!snapshot_.isNull())
            painter.drawPixmap(rect(), snapshot_);
        painter.fillRect(rect(), QColor(11, 32, 58, 140));
        if (panel_) {
            painter.setPen(QPen(QColor(QStringLiteral("#9fb3c8")), 1));
            painter.drawRect(panel_->geometry().adjusted(0, 0, -1, -1));
        }
    }
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            finish(false);
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            finish(true);
            return;
        }
        QWidget::keyPressEvent(event);
    }
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == host_ && event->type() == QEvent::Resize)
            setGeometry(host_->rect());
        return false;
    }

private:
    QWidget *host_ = nullptr;
    QWidget *panel_ = nullptr;
    QPixmap snapshot_;
    QEventLoop *loop_ = nullptr;
    bool accepted_ = false;
};

// The dashboard's own layout answers a height-for-width, because some of its
// labels wrap, and QScrollArea takes that answer as the page's minimum: on a
// 1024x768 screen the page kept its natural 698px and the recent-sales panel ran
// under the status bar while the area scrolled a page that had room to fit. The
// page takes the height the viewport gives it whenever its real minimum fits;
// only below that minimum does the area scroll, which is what a short window
// needs.
class FitPageToViewport : public QObject
{
public:
    FitPageToViewport(QScrollArea *area, QWidget *page) : QObject(area), area_(area), page_(page) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show)
            fit();
        return false;
    }

private:
    void fit()
    {
        QLayout *layout = page_->layout();
        const int need = layout ? layout->totalMinimumSize().height() : 0;
        const int height = qMax(area_->viewport()->height(), need);
        if (height > 0 && page_->height() != height)
            page_->setFixedHeight(height);
        // The page also takes the width it is given and no more. Left to its own
        // size hint it asked for a few pixels more than the column has, and the
        // window grew to hold them: on a 1024 wide screen the last card lost its
        // right edge to the screen's own border.
        const int width = area_->viewport()->width();
        if (width > 0 && page_->width() > width)
            page_->setFixedWidth(width);
    }

    QScrollArea *area_;
    QWidget *page_;
};

// The day's list takes whatever height is left over, and that is rarely a whole
// number of rows: the leftover drew as a sliver of the next row, which reads as
// a clipped row rather than as a scroll hint, and it pushed the panel's own
// bottom border out of the page. The frame snaps to whole rows and keeps the
// rest as padding under the list, so the panel closes where its height says.
class SnapListToRows : public QObject
{
public:
    SnapListToRows(QWidget *panel, QScrollArea *scroll, QVBoxLayout *rows)
        : QObject(panel), panel_(panel), scroll_(scroll), rows_(rows) {}

    void snap()
    {
        if (!panel_ || !scroll_ || !rows_)
            return;
        QLayout *layout = panel_->layout();
        if (!layout)
            return;
        const int rowHeight = tallestRow();
        if (rowHeight <= 0 || rows_->count() == 0) {
            if (scroll_->maximumHeight() != QWIDGETSIZE_MAX)
                scroll_->setMaximumHeight(QWIDGETSIZE_MAX);
            return;
        }
        // The page lays itself out after this panel is built, so the first call
        // sees a panel with no height and would snap the list to one row. Wait
        // for a laid-out panel rather than measure a guess.
        int used = layout->contentsMargins().top() + layout->contentsMargins().bottom();
        bool laidOut = panel_->height() > 0;
        for (int i = 0; i < layout->count(); ++i) {
            QLayoutItem *item = layout->itemAt(i);
            if (!item || item->widget() == scroll_)
                continue;
            QWidget *other = item->widget();
            if (!other)
                continue;
            if (other->height() <= 0)
                laidOut = false;
            used += other->height();
        }
        if (!laidOut) {
            if (retries_++ < 40)
                QTimer::singleShot(50, this, [this]() { snap(); });
            return;
        }
        used += layout->spacing() * (layout->count() - 1);
        const int available = panel_->height() - used;
        const int spacing = rows_->spacing();
        int whole = (available + spacing) / (rowHeight + spacing);
        whole = qBound(1, whole, rows_->count());
        const int height = whole * rowHeight + (whole - 1) * spacing;
        if (scroll_->minimumHeight() != rowHeight)
            scroll_->setMinimumHeight(rowHeight);
        if (scroll_->maximumHeight() != height)
            scroll_->setMaximumHeight(height);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            QTimer::singleShot(0, this, [this]() { snap(); });
        return false;
    }

private:
    int tallestRow() const
    {
        int tallest = 0;
        for (int i = 0; i < rows_->count(); ++i) {
            QWidget *row = rows_->itemAt(i)->widget();
            if (!row)
                continue;
            tallest = qMax(tallest, row->height() > 0 ? row->height() : row->sizeHint().height());
        }
        return tallest;
    }

    QWidget *panel_;
    QScrollArea *scroll_;
    QVBoxLayout *rows_;
    int retries_ = 0;
};

// A click on a widget that is not a button. The invoice's lines are plain rows,
// and clicking one has to select it so the batch panel can follow it.
class ClickFilter : public QObject
{
public:
    ClickFilter(QObject *parent, std::function<void()> action)
        : QObject(parent), action_(std::move(action)) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonRelease) {
            action_();
            return true;
        }
        return false;
    }

private:
    std::function<void()> action_;
};

// A widget that changed size. The invoice's lines are cut to whole rows when
// the frame they sit in is resized, and a frame only knows its own height after
// the layout has run.
class ResizeFilter : public QObject
{
public:
    ResizeFilter(QObject *parent, std::function<void()> action)
        : QObject(parent), action_(std::move(action)) {}

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize)
            action_();
        return false;
    }

private:
    std::function<void()> action_;
};

// The white card the overlay carries, centred on the scrim.
QVBoxLayout *overlayPanel(Overlay *overlay, int width = 480)
{
    auto *panel = new QWidget(overlay);
    panel->setObjectName(QStringLiteral("overlayPanel"));
    panel->setStyleSheet(QStringLiteral(
        "QWidget#overlayPanel { background: #FFFFFF; border: 1px solid #E9ECEC; border-radius: 8px; }"
        "QWidget#overlayPanel QLabel { background: transparent; border: none; }"));
    panel->setFixedWidth(width);
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(20, 18, 20, 16);
    panelLayout->setSpacing(10);
    panel->setLayout(panelLayout);
    overlay->setPanel(panel);

    auto *outer = new QVBoxLayout;
    outer->setContentsMargins(40, 40, 40, 40);
    outer->addStretch(1);
    outer->addWidget(panel, 0, Qt::AlignHCenter);
    outer->addStretch(1);
    overlay->setLayout(outer);
    return panelLayout;
}

// A dialog's two buttons have to look like two different things: a confirm that
// is not allowed yet must read as unavailable, and the way out must read as
// live. Both were the same pale style, so a cashier could not see which one
// would work.
// A dialog's two buttons, in the order the screen reads in. The primary action
// sits at the leading edge, which is the left in an English window and the
// right in an Arabic one - the same edge Settings puts its Save on, so the
// button that commits is always in the place the cashier last found it. Qt's
// own button box keeps one order whatever the window's direction, which is how
// the Arabic return dialog ended up reading like the English one.
struct DialogButtons
{
    QWidget *box = nullptr;
    QPushButton *ok = nullptr;
    QPushButton *cancel = nullptr;
};

DialogButtons makeDialogButtons(const QString &okText)
{
    DialogButtons out;
    out.box = new QWidget;
    auto *row = new QHBoxLayout(out.box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    out.ok = new QPushButton(okText);
    out.cancel = new QPushButton(S("رجوع", "Cancel"));
    out.ok->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " padding: 6px 18px; font-weight: bold; min-width: 84px; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }"
        "QPushButton:disabled { background: #F1F3F3; color: #9AA3AF; border: 1px solid #E9ECEC;"
        " font-weight: normal; }").arg(kPrimary.name(), kOnPrimary.name()));
    out.cancel->setStyleSheet(QStringLiteral(
        "QPushButton { background: #FFFFFF; color: %1; border: 1px solid %2;"
        " border-radius: 8px; padding: 6px 18px; font-weight: normal; min-width: 84px; }"
        "QPushButton:hover { background: #F7F7F7; }")
        .arg(kInk.name(), kRule.name()));
    // Added once, in one order: a box laid out in a right-to-left window puts
    // the first widget at the right edge by itself, so the commit button lands
    // on the leading edge in both languages - the edge Settings puts its Save
    // on - without the code branching on the language.
    row->addWidget(out.ok);
    row->addStretch(1);
    row->addWidget(out.cancel);
    return out;
}

void styleDialogButtons(QDialogButtonBox *buttons)
{
    const QString primary = QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " padding: 6px 18px; font-weight: bold; min-width: 84px; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }"
        "QPushButton:disabled { background: #F1F3F3; color: #9AA3AF; border: 1px solid #E9ECEC;"
        " font-weight: normal; }").arg(kPrimary.name(), kOnPrimary.name());
    const QString secondary = QStringLiteral(
        "QPushButton { background: #FFFFFF; color: %1; border: 1px solid %2;"
        " border-radius: 8px; padding: 6px 18px; font-weight: normal; min-width: 84px; }"
        "QPushButton:hover { background: #F7F7F7; }")
        .arg(kInk.name(), kRule.name());
    buttons->button(QDialogButtonBox::Ok)->setStyleSheet(primary);
    buttons->button(QDialogButtonBox::Cancel)->setStyleSheet(secondary);
}

bool askReason(QWidget *parent, const QString &title, const QString &prompt, QString *code,
               QString *text)
{
    QWidget *host = parent ? parent->window() : nullptr;
    if (!host)
        return false;
    auto *overlay = new Overlay(host);
    QVBoxLayout *layout = overlayPanel(overlay);

    QFont heading;
    heading.setBold(true);
    heading.setPixelSize(17);
    layout->addWidget(makeLabel(title, heading, kInk));
    auto *promptLabel = makeLabel(prompt, QFont(), kMuted);
    promptLabel->setWordWrap(true);
    layout->addWidget(promptLabel);

    // Nothing is picked for the cashier. A reason that arrives pre-selected is
    // a reason nobody gave, and it is written on the void document as if it
    // were: the list opens on a blank line and Confirm stays dark until a
    // reason is chosen.
    auto *combo = new QComboBox;
    combo->addItem(S("— اختر سببًا —", "— choose a reason —"), QString());
    for (int index = 0; index < kReasonCount; ++index) {
        combo->addItem(S(kReasonOptions[index].ar, kReasonOptions[index].en),
                       QString::fromLatin1(kReasonOptions[index].code));
    }
    layout->addWidget(combo);

    auto *freeText = new QLineEdit;
    freeText->setPlaceholderText(S("تفصيل إضافي (اختياري)", "More detail (optional)"));
    layout->addWidget(freeText);

    const DialogButtons buttons = makeDialogButtons(S("تأكيد", "Confirm"));
    layout->addWidget(buttons.box);
    auto *okButton = buttons.ok;
    okButton->setEnabled(false);
    auto reasonChosen = [combo]() { return !combo->currentData().toString().isEmpty(); };
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), overlay,
                     [okButton, reasonChosen](int) { okButton->setEnabled(reasonChosen()); });
    QObject::connect(buttons.ok, &QPushButton::clicked, overlay,
                     [overlay, reasonChosen]() { if (reasonChosen()) overlay->finish(true); });
    QObject::connect(buttons.cancel, &QPushButton::clicked, overlay, [overlay]() { overlay->finish(false); });
    QObject::connect(freeText, &QLineEdit::returnPressed, overlay,
                     [overlay, reasonChosen]() { if (reasonChosen()) overlay->finish(true); });

    const bool accepted = overlay->run();
    const QString chosen = combo->currentData().toString();
    const QString detail = freeText->text().trimmed();
    delete overlay;
    if (!accepted || chosen.isEmpty())
        return false;
    *code = chosen;
    *text = detail;
    return true;
}

bool askReturnQuantities(QWidget *parent, const QJsonObject &sale,
                         QVector<QPair<int, int>> *lines, QString *code, QString *text)
{
    QWidget *host = parent ? parent->window() : nullptr;
    if (!host)
        return false;
    auto *overlay = new Overlay(host);
    QVBoxLayout *layout = overlayPanel(overlay);

    QFont heading;
    heading.setBold(true);
    heading.setPixelSize(17);
    layout->addWidget(makeLabel(S("إرجاع أصناف", "Return items"), heading, kInk));
    layout->addWidget(makeLabel(S("كم قطعة رجعت من كل صنف؟", "How many of each line came back?"),
                                QFont(), kMuted));

    QVector<QPair<int, QSpinBox *>> spins;
    for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject line = value.toObject();
        const int returnable = line.value(QStringLiteral("returnable_quantity")).toInt();
        if (returnable <= 0)
            continue;
        auto *row = new QWidget;
        auto *rowLayout = new QHBoxLayout;
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(10);
        row->setLayout(rowLayout);
        // The same name, the same way round, as the invoice line and the slip:
        // two rows in this dialog that read alike are two boxes the cashier
        // cannot tell apart while counting them back. The decision is the one
        // shared function every surface uses; the drawing is this dialog's own.
        const MedicineNames names =
            medicineNames(line.value(QStringLiteral("name")).toString(),
                          line.value(QStringLiteral("name_en")).toString(),
                          line.value(QStringLiteral("name_ar_shared")).toBool(),
                          g_lang != Lang::Arabic);
        // The same family the till list draws a name in, so a name that appears
        // in both places looks the same in both - down to the shape of its
        // digits.
        QFont nameFont;
        if (g_lang == Lang::Arabic && !g_arabicFamily.isEmpty())
            nameFont.setFamily(g_arabicFamily);
        auto *name = makeLabel(isolateRuns(names.lead), nameFont, kInk);
        name->setWordWrap(true);
        auto *spin = new QSpinBox;
        spin->setRange(0, returnable);
        spin->setValue(0);
        spin->setFixedWidth(70);
        auto *sold = makeLabel(S("من %1", "of %1").arg(returnable), QFont(), kMuted);
        sold->setWordWrap(true);
        rowLayout->addWidget(name, 1);
        rowLayout->addWidget(spin, 0);
        rowLayout->addWidget(sold, 0);
        layout->addWidget(row);
        spins.append(qMakePair(line.value(QStringLiteral("position")).toInt(), spin));
    }

    layout->addWidget(makeLabel(S("سبب الإرجاع", "Reason for the return"), QFont(), kInk));
    // Same rule as the void: no reason is chosen for the cashier.
    auto *combo = new QComboBox;
    combo->addItem(S("— اختر سببًا —", "— choose a reason —"), QString());
    for (int index = 0; index < kReasonCount; ++index) {
        combo->addItem(S(kReasonOptions[index].ar, kReasonOptions[index].en),
                       QString::fromLatin1(kReasonOptions[index].code));
    }
    layout->addWidget(combo);
    auto *freeText = new QLineEdit;
    freeText->setPlaceholderText(S("تفصيل إضافي (اختياري)", "More detail (optional)"));
    layout->addWidget(freeText);

    // Where the money goes back. The shop takes cards, so a return on a card
    // sale is refunded over the terminal, and the cashier should see that
    // before committing rather than read it on the slip afterwards.
    int cardCharged = 0;
    for (const QJsonValue &value : sale.value(QStringLiteral("payments")).toArray()) {
        const QJsonObject payment = value.toObject();
        if (payment.value(QStringLiteral("method")).toString() == QLatin1String("card"))
            cardCharged += payment.value(QStringLiteral("amount_piasters")).toInt();
    }
    const int alreadyOnCard = sale.value(QStringLiteral("returned_on_card_piasters")).toInt();
    auto *refundNote = makeLabel(
        cardCharged - alreadyOnCard > 0
            ? S("يُرد المرتجع على البطاقة حتى %1 ج.م، والباقي نقدًا.",
                "The return goes back on the card up to %1 EGP, and the rest in cash.")
                  .arg(moneyText(qMax(0, cardCharged - alreadyOnCard)))
            : S("هذه الفاتورة نقدية: يُرد المرتجع نقدًا.",
                "This sale was paid in cash: the return is refunded in cash."),
        QFont(), kMuted);
    refundNote->setWordWrap(true);
    layout->addWidget(refundNote);

    const DialogButtons buttons = makeDialogButtons(S("تأكيد الإرجاع", "Confirm return"));
    layout->addWidget(buttons.box);
    auto *okButton = buttons.ok;
    okButton->setEnabled(false);
    auto readyToConfirm = [combo, spins]() {
        if (combo->currentData().toString().isEmpty())
            return false;
        for (const auto &pair : spins)
            if (pair.second->value() > 0)
                return true;
        return false;
    };
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), overlay,
                     [okButton, readyToConfirm](int) { okButton->setEnabled(readyToConfirm()); });
    for (const auto &pair : spins)
        QObject::connect(pair.second, QOverload<int>::of(&QSpinBox::valueChanged), overlay,
                         [okButton, readyToConfirm](int) { okButton->setEnabled(readyToConfirm()); });
    QObject::connect(buttons.ok, &QPushButton::clicked, overlay,
                     [overlay, readyToConfirm]() { if (readyToConfirm()) overlay->finish(true); });
    QObject::connect(buttons.cancel, &QPushButton::clicked, overlay, [overlay]() { overlay->finish(false); });
    QObject::connect(freeText, &QLineEdit::returnPressed, overlay,
                     [overlay, readyToConfirm]() { if (readyToConfirm()) overlay->finish(true); });

    const bool accepted = overlay->run();
    QVector<QPair<int, int>> chosen;
    for (const auto &pair : spins) {
        if (pair.second->value() > 0)
            chosen.append(qMakePair(pair.first, pair.second->value()));
    }
    const QString reasonCode = combo->currentData().toString();
    const QString reasonText = freeText->text().trimmed();
    delete overlay;
    if (!accepted)
        return false;
    *lines = chosen;
    *code = reasonCode;
    *text = reasonText;
    return true;
}

// Choosing the boxes a line takes, when the shelf's own choice is not the one
// the shop wants.
//
// The nearest expiry is filled in, because that is what happens if the cashier
// does nothing. An expired box is listed and cannot be taken: the shop has to
// see it to know it is there, and a customer never leaves with it. A departure
// from the plan has to say why, because the record has to explain the older box
// still sitting on the shelf months later.
// Why a cashier took a box that is not the nearest to expiry. One list, so the
// dialog that used to open by itself and the panel that replaced it cannot drift
// apart on the words.
struct BatchReason
{
    const char *ar;
    const char *en;
    const char *code;
};

const BatchReason kBatchReasons[] = {
    {"طلب العميل تاريخًا أبعد", "Customer asked for a later date", "customer-asked"},
    {"العلبة الأقرب محجوزة", "The nearer box is held for someone", "held"},
    {"العلبة المخططة تالفة", "The planned box is damaged", "damaged"},
    {"سبب آخر", "Other reason", "other"},
};

bool askBatches(QWidget *parent, const QJsonArray &lots, const QString &nameAr,
                const QString &nameEn, bool nameArShared, int quantity,
                const QJsonArray &chosen, QJsonArray *result, QString *reason, QString *text)
{
    QWidget *host = parent ? parent->window() : nullptr;
    if (!host)
        return false;
    auto *overlay = new Overlay(host);
    QVBoxLayout *layout = overlayPanel(overlay, 520);

    QFont heading;
    heading.setBold(true);
    heading.setPixelSize(17);
    layout->addWidget(makeLabel(S("الدفعات التي ستُخصم", "The batches this line takes"), heading, kInk));
    QFont nameFont;
    if (g_lang == Lang::Arabic && !g_arabicFamily.isEmpty())
        nameFont.setFamily(g_arabicFamily);
    const MedicineNames names = medicineNames(nameAr, nameEn, nameArShared, g_lang != Lang::Arabic);
    layout->addWidget(makeLabel(isolateRuns(names.lead), nameFont, kInk));
    layout->addWidget(makeLabel(
        S("التوزيع التلقائي يأخذ الأقرب انتهاءً أولًا. الدفعة المنتهية لا تُخصم أبدًا.",
          "The automatic allocation takes the nearest expiry first. An expired box is never taken."),
        QFont(), kMuted));

    // The plan the shelf would make, to measure his choice against.
    QVector<QPair<QString, int>> plan;
    for (const QJsonValue &value : lots) {
        const QJsonObject lot = value.toObject();
        if (lot.value(QStringLiteral("take")).toInt() > 0)
            plan.append(qMakePair(lot.value(QStringLiteral("lot_id")).toString(),
                                  lot.value(QStringLiteral("take")).toInt()));
    }

    QVector<QPair<QString, QSpinBox *>> spins;
    for (const QJsonValue &value : lots) {
        const QJsonObject lot = value.toObject();
        const QString lotId = lot.value(QStringLiteral("lot_id")).toString();
        const bool expired = lot.value(QStringLiteral("expired")).toBool();
        const int available = lot.value(QStringLiteral("quantity")).toInt();
        int start = 0;
        for (const QPair<QString, int> &step : plan)
            if (step.first == lotId)
                start = step.second;
        for (const QJsonValue &picked : chosen) {
            const QJsonObject pick = picked.toObject();
            if (pick.value(QStringLiteral("lot_id")).toString() == lotId)
                start = pick.value(QStringLiteral("quantity")).toInt();
        }
        auto *row = new QWidget;
        auto *rowLayout = new QHBoxLayout;
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(10);
        row->setLayout(rowLayout);
        const QString batchName = lot.value(QStringLiteral("batch")).toString();
        auto *batchLabel =
            makeLabel(batchName.isEmpty() ? S("بلا رقم دفعة", "No batch number") : batchName,
                      QFont(), expired ? kMuted : kInk);
        batchLabel->setWordWrap(false);
        batchLabel->setFixedWidth(150);
        // A batch number is a run of Latin letters and digits: in an Arabic
        // window it is laid out left to right or its parts swap ends.
        batchLabel->setLayoutDirection(Qt::LeftToRight);
        const QString expiryDate = lot.value(QStringLiteral("expiry_date")).toString();
        auto *expiryLabel = makeLabel(expiryDate.isEmpty() ? S("بلا تاريخ", "No date") : expiryDate,
                                      QFont(), kMuted);
        expiryLabel->setWordWrap(false);
        expiryLabel->setFixedWidth(110);
        expiryLabel->setLayoutDirection(Qt::LeftToRight);
        auto *onHand = makeLabel(S("المتاح %1", "%1 on hand").arg(available), QFont(), kMuted);
        onHand->setWordWrap(true);
        rowLayout->addWidget(batchLabel, 0);
        rowLayout->addWidget(expiryLabel, 0);
        rowLayout->addWidget(onHand, 1);
        if (expired) {
            auto *mark = makeLabel(S("منتهية", "Expired"), QFont(), QColor(QStringLiteral("#B4232F")));
            mark->setWordWrap(false);
            rowLayout->addWidget(mark, 0);
        } else {
            auto *spin = new QSpinBox;
            spin->setRange(0, available);
            spin->setValue(qMin(start, available));
            spin->setFixedWidth(70);
            rowLayout->addWidget(spin, 0);
            spins.append(qMakePair(lotId, spin));
        }
        layout->addWidget(row);
    }
    if (spins.isEmpty()) {
        // Every box on this shelf has passed its date: there is nothing here to
        // choose, and the sale cannot be made from it at all.
        delete overlay;
        return false;
    }

    auto *sumLabel = makeLabel(QString(), QFont(), kMuted);
    sumLabel->setWordWrap(true);
    layout->addWidget(sumLabel);

    layout->addWidget(makeLabel(S("سبب الاختيار", "Why this choice"), QFont(), kInk));
    auto *combo = new QComboBox;
    combo->addItem(S("— التوزيع التلقائي —", "— the automatic allocation —"), QString());
    for (const BatchReason &option : kBatchReasons)
        combo->addItem(S(option.ar, option.en), QString::fromLatin1(option.code));
    layout->addWidget(combo);
    auto *freeText = new QLineEdit;
    freeText->setPlaceholderText(S("تفصيل إضافي (اختياري)", "More detail (optional)"));
    layout->addWidget(freeText);

    const DialogButtons buttons = makeDialogButtons(S("حفظ الاختيار", "Save the choice"));
    layout->addWidget(buttons.box);

    auto picked = [spins]() {
        QVector<QPair<QString, int>> out;
        for (const auto &pair : spins)
            if (pair.second->value() > 0)
                out.append(qMakePair(pair.first, pair.second->value()));
        return out;
    };
    auto refresh = [picked, sumLabel, quantity, plan, combo, freeText, buttons]() {
        const QVector<QPair<QString, int>> now = picked();
        int total = 0;
        for (const auto &pair : now)
            total += pair.second;
        const bool sameAsPlan = now == plan;
        if (total == quantity) {
            sumLabel->setText(sameAsPlan
                                  ? S("التوزيع التلقائي، %1 قطعة.", "The automatic allocation, %1 units.")
                                        .arg(quantity)
                                  : S("اختيار يدوي، %1 قطعة.", "%1 units, chosen by hand.").arg(quantity));
        } else {
            sumLabel->setText(S("المُوزَّع %1 من %2، ويتبقى %3.", "%1 of %2 allocated, %3 still to place.")
                                  .arg(total).arg(quantity).arg(quantity - total));
        }
        const bool reasonGiven = !combo->currentData().toString().isEmpty()
                                 || !freeText->text().trimmed().isEmpty();
        buttons.ok->setEnabled(total == quantity && (sameAsPlan || reasonGiven));
    };
    for (const auto &pair : spins)
        QObject::connect(pair.second, QOverload<int>::of(&QSpinBox::valueChanged), overlay,
                         [refresh](int) { refresh(); });
    QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), overlay,
                     [refresh](int) { refresh(); });
    QObject::connect(freeText, &QLineEdit::textChanged, overlay, [refresh](const QString &) { refresh(); });
    QObject::connect(buttons.ok, &QPushButton::clicked, overlay, [overlay]() { overlay->finish(true); });
    QObject::connect(buttons.cancel, &QPushButton::clicked, overlay, [overlay]() { overlay->finish(false); });
    refresh();

    const bool accepted = overlay->run();
    const QVector<QPair<QString, int>> pickedNow = picked();
    const bool sameAsPlan = pickedNow == plan;
    QString reasonText = combo->currentText();
    const QString detail = freeText->text().trimmed();
    if (!detail.isEmpty())
        reasonText = reasonText + QStringLiteral(" — ") + detail;
    // The choice as it will read on the line, built from the same lots and the
    // same formatter the plan uses.
    QJsonArray asLots;
    int placed = 0;
    for (const auto &pair : pickedNow) {
        placed += pair.second;
        for (const QJsonValue &value : lots) {
            QJsonObject candidate = value.toObject();
            if (candidate.value(QStringLiteral("lot_id")).toString() != pair.first)
                continue;
            candidate.insert(QStringLiteral("take"), pair.second);
            asLots.append(candidate);
            break;
        }
    }
    const QString planLine = lotsText(asLots);
    delete overlay;
    if (!accepted || placed != quantity)
        return false;
    if (sameAsPlan) {
        // The same boxes the shelf would have taken: nothing was overridden, so
        // there is nothing to record and nothing to explain.
        *result = QJsonArray();
        reason->clear();
        text->clear();
        return true;
    }
    QJsonArray out;
    for (const auto &pair : pickedNow) {
        QJsonObject item;
        item.insert(QStringLiteral("lot_id"), pair.first);
        item.insert(QStringLiteral("quantity"), pair.second);
        out.append(item);
    }
    *result = out;
    *reason = reasonText;
    *text = planLine;
    return true;
}

bool voidSaleInService(const QString &dataDir, const QString &saleId, const QString &reasonCode,
                       const QString &reason, QJsonObject *voidDocument, QJsonObject *sale,
                       QString *error)
{
    QJsonObject extra;
    extra.insert(QStringLiteral("sale_id"), saleId);
    extra.insert(QStringLiteral("reason_code"), reasonCode);
    extra.insert(QStringLiteral("reason"), reason);
    extra.insert(QStringLiteral("request_key"), requestKeyFor(QStringLiteral("void_sale"), extra));
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("void_sale"), extra, &reply, error))
        return false;
    forgetRequestKey(QStringLiteral("void_sale"));
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        *error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    *voidDocument = reply.value(QStringLiteral("void")).toObject();
    *sale = reply.value(QStringLiteral("sale")).toObject();
    return true;
}

// A return is its own document: part of the sale comes back, the rest stands.
bool returnSaleInService(const QString &dataDir, const QString &saleId,
                         const QVector<QPair<int, int>> &lines, const QString &reasonCode,
                         const QString &reason, QJsonObject *returnDocument, QJsonObject *sale,
                         QString *error)
{
    QJsonArray array;
    for (const auto &line : lines) {
        QJsonObject item;
        item.insert(QStringLiteral("position"), line.first);
        item.insert(QStringLiteral("quantity"), line.second);
        array.append(item);
    }
    QJsonObject extra;
    extra.insert(QStringLiteral("sale_id"), saleId);
    extra.insert(QStringLiteral("lines"), array);
    extra.insert(QStringLiteral("reason_code"), reasonCode);
    extra.insert(QStringLiteral("reason"), reason);
    extra.insert(QStringLiteral("request_key"), requestKeyFor(QStringLiteral("return_sale"), extra));
    QJsonObject reply;
    if (!serviceCall(dataDir, QStringLiteral("return_sale"), extra, &reply, error))
        return false;
    forgetRequestKey(QStringLiteral("return_sale"));
    if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        *error = reply.value(QStringLiteral("reason")).toString();
        return false;
    }
    *returnDocument = reply.value(QStringLiteral("return")).toObject();
    *sale = reply.value(QStringLiteral("sale")).toObject();
    return true;
}

// A receipt as a PDF file. This is the honest half of "printing" on Linux: a
// file that a shop can open, print from any machine, or hand over by email,
// without this program claiming a printer it has never talked to.
// Latin runs inside an Arabic paragraph get reordered by the bidi algorithm:
// the version string came out as "Dawak 0 1 0" and a date can swap its parts.
// Each Latin or numeric run is isolated as left-to-right, and drawn in a Latin
// face so its dots and digits are shaped by a font that has them.
// U+2066 and U+2069 are the isolate controls: they wall the run off from the
// paragraph around it without the reordering edge cases the old embedding
// controls (U+202A/U+202C) have, and they are what Qt and modern Windows
// expect. A price followed by an Arabic unit is exactly the case that goes
// wrong with an embedding and does not with an isolate.
QString ltrIsolate(const QString &text)
{
    return QChar(0x2066) + text + QChar(0x2069);
}

// The gap between what the drawer should hold and what was counted, with its
// sign and isolated left to right: the shop has to see at a glance whether the
// drawer was short or over, and inside an Arabic sentence a bare "-5.00" can
// lose its sign to the text direction and read as five pounds.
QString signedMoneyText(int piasters)
{
    if (piasters > 0)
        return ltrIsolate(QStringLiteral("+") + moneyText(piasters));
    if (piasters < 0)
        return ltrIsolate(moneyText(piasters));
    return moneyText(0);
}

// A name that carries a strength is read as a number first. Inside an Arabic
// paragraph the bidi algorithm moves a run of Latin or digits that sits next to
// a slash, a hyphen or a space to the wrong end of the name: "5-FLUOROURACIL
// 250MG" came out with its 5 and its 250 at the far ends, and one name lost both
// numbers. Each such run is isolated as left-to-right, so it keeps its internal
// order inside the right-to-left name. For a pharmacy this is not a layout
// detail: a strength drawn as the wrong number is a dispensing error.
QString dateText(const QString &iso)
{
    if (iso.isEmpty())
        return iso;
    // U+2066 LRI ... U+2069 PDI: a left-to-right island in a right-to-left
    // line. The grid paints the same date through the same isolation, so the
    // column and the sentence cannot disagree about which way a date reads.
    return QString(QChar(0x2066)) + iso + QString(QChar(0x2069));
}

// The dialog the program uses to choose a file or a folder.
//
// Qt draws that dialog's own list, and the date column in it is formatted by
// Qt's locale. In an Arabic window it printed "Dec 18 30:24", English month and
// Latin digits in an order the shop does not read. Setting the application
// locale to Arabic fixes the month and turns every figure in the program into an
// Arabic-Indic one, which is not what he wants: the figures stay Latin, always.
//
// So the dialog keeps the Latin-digit locale and this program draws the date
// column itself, through the language the window is in: a time for a file
// changed today, a date for anything older, and the column's own heading in the
// same language. Everything else in the dialog is Qt's, as before.
class ProgramDateColumn : public QStyledItemDelegate
{
public:
    ProgramDateColumn(QWidget *dialog, QObject *parent)
        : QStyledItemDelegate(parent), m_dialog(dialog)
    {
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        if (index.column() != kDateColumn) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        const QString when = dateFor(index);
        if (when.isEmpty()) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        // The cell is drawn by the style the rest of the list uses, with this
        // program's own text in place of Qt's: the row keeps its selection
        // colour, its focus and its elided width, and only the date changes.
        QStyleOptionViewItem cell(option);
        initStyleOption(&cell, index);
        cell.text = when;
        QStyle *style = cell.widget ? cell.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, cell.widget);
    }

private:
    // Qt's list has no column of its own for the path, so the name in the first
    // column and the folder the dialog is showing make it. A name that cannot be
    // placed falls back to Qt's own text rather than to an empty cell.
    QString dateFor(const QModelIndex &index) const
    {
        const QModelIndex nameIndex = index.sibling(index.row(), 0);
        if (!nameIndex.isValid())
            return QString();
        const QString name = nameIndex.data(Qt::DisplayRole).toString();
        if (name.isEmpty())
            return QString();
        const auto *dialog = qobject_cast<const QFileDialog *>(m_dialog);
        if (!dialog)
            return QString();
        const QFileInfo info(QDir(dialog->directory().absolutePath()), name);
        if (!info.exists())
            return QString();
        const QDateTime when = info.lastModified();
        if (!when.isValid())
            return QString();
        return when.date() == QDate::currentDate()
                   ? when.toString(QStringLiteral("HH:mm"))
                   : dateText(when.date().toString(Qt::ISODate));
    }

    static const int kDateColumn = 3;
    QWidget *m_dialog = nullptr;
};

// Puts the date column above into the dialog's list. The list keeps the model
// Qt gave it - sorting, filtering and the folder it shows are untouched - and
// only the drawing of that one column changes.
void drawProgramDateColumn(QFileDialog *dialog)
{
    if (!dialog)
        return;
    QTreeView *view = dialog->findChild<QTreeView *>();
    if (!view || !view->model())
        return;
    view->setItemDelegateForColumn(3, new ProgramDateColumn(dialog, view));
}

// One file, chosen the way every other dialog in the program is drawn.
QString chooseFileToOpen(QWidget *parent, const QString &title, const QString &filter)
{
    QFileDialog dialog(parent, title, QString(), filter);
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::ExistingFile);
    drawProgramDateColumn(&dialog);
    if (dialog.exec() != QDialog::Accepted)
        return QString();
    const QStringList chosen = dialog.selectedFiles();
    return chosen.isEmpty() ? QString() : chosen.first();
}

// Where a document goes, chosen the same way the program opens one: its own
// dialog rather than the system's, the date column beside every name, and the
// name the program would have used already in the box so that pressing Save
// without typing still writes a file. The folder he lands in is the one he
// picked last, because Qt remembers it for the program.
QString chooseFileToSave(QWidget *parent, const QString &title, const QString &suggestedPath,
                         const QString &filter)
{
    QFileDialog dialog(parent, title, suggestedPath, filter);
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setDefaultSuffix(QStringLiteral("pdf"));
    drawProgramDateColumn(&dialog);
    if (dialog.exec() != QDialog::Accepted)
        return QString();
    const QStringList chosen = dialog.selectedFiles();
    return chosen.isEmpty() ? QString() : chosen.first();
}

// One folder, chosen the same way.
QString chooseFolder(QWidget *parent, const QString &title)
{
    QFileDialog dialog(parent, title);
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);
    dialog.setOption(QFileDialog::ShowDirsOnly, true);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::Directory);
    drawProgramDateColumn(&dialog);
    if (dialog.exec() != QDialog::Accepted)
        return QString();
    const QStringList chosen = dialog.selectedFiles();
    return chosen.isEmpty() ? QString() : chosen.first();
}

QString isolateRuns(const QString &text)
{
    // A run is a stretch of one left-to-right island: Latin letters, the digits
    // and punctuation that belong with them, and the spaces inside the same
    // name. Two rules keep a name readable in a right-to-left line:
    //
    // - A space inside such a name stays in the same island. Neighbouring
    //   islands are ordered from the right in a right-to-left line, so
    //   "5 FU 250MG" split at its spaces came out with the 5 and the 250 at the
    //   far ends and the words between them reversed.
    // - Only a run that carries a Latin letter is isolated at all. A bare
    //   number already keeps its own order in Arabic text, and isolating it
    //   moved it away from the word it belongs to: the Arabic name "2م ..."
    //   drew its 2 at the far left of the line, which reads as another name.
    auto isRunChar = [](const QChar &ch) {
        return ch.isDigit() || (ch.isLetter() && ch.unicode() < 0x0590)
               || ch == QLatin1Char('.') || ch == QLatin1Char('/')
               || ch == QLatin1Char('-') || ch == QLatin1Char('+')
               || ch == QLatin1Char('%') || ch == QLatin1Char('(')
               || ch == QLatin1Char(')') || ch == QLatin1Char('[')
               || ch == QLatin1Char(']');
    };
    QString out;
    out.reserve(text.size() + 8);
    QString run;
    bool inRun = false;
    auto flush = [&out, &run, &inRun]() {
        if (!inRun)
            return;
        bool hasLatin = false;
        for (const QChar ch : run) {
            if (ch.isLetter() && ch.unicode() < 0x0590) {
                hasLatin = true;
                break;
            }
        }
        if (hasLatin)
            out += QChar(0x2066) + run + QChar(0x2069);
        else
            out += run;
        run.clear();
        inRun = false;
    };
    for (int index = 0; index < text.size(); ++index) {
        const QChar ch = text.at(index);
        bool runChar = isRunChar(ch);
        if (!runChar && ch == QLatin1Char(' ') && inRun) {
            int next = index;
            while (next < text.size() && text.at(next) == QLatin1Char(' '))
                ++next;
            if (next < text.size() && isRunChar(text.at(next)))
                runChar = true;
        }
        if (runChar) {
            inRun = true;
            run += ch;
        } else {
            flush();
            out += ch;
        }
    }
    flush();
    return out;
}

QString latinFamilyName()
{
    // The bundled Latin face first: a slip printed on a machine that has none
    // of the faces below still sets its figures in the shop's own type.
    if (!g_latinFamily.isEmpty())
        return g_latinFamily;
    const QStringList families = QFontDatabase().families();
    const char *candidates[] = {"DejaVu Sans", "Noto Sans", "Liberation Sans", "Arial"};
    for (const char *candidate : candidates) {
        const QString name = QString::fromLatin1(candidate);
        if (families.contains(name))
            return name;
    }
    return QString();
}

// The height of one line of text in a document, in either language.
//
// QFontMetrics::height() carries the face's own leading, and the Arabic face
// carries much more of it than the Latin one at the same pixel size: the same
// sale drew a slip and an invoice a third taller in Arabic, with every row
// spread out, which is why the Arabic slip ran past the fold while the English
// one fitted. The line box is therefore set here from the pixel size, so the
// drawing's own arithmetic does not depend on which face the machine has. Each
// face still places its own glyphs on the baseline inside that box.
int lineBox(const QFont &font)
{
    const int pixels = font.pixelSize();
    if (pixels <= 0)
        return QFontMetrics(font).height();
    return qMax(1, int(pixels * 1.2 + 0.5));
}

// The same rule for a block of wrapped text. The metrics report its height in
// the face's own line spacing, so the height is counted in lines and
// multiplied back out by the line box.
int wrappedHeight(const QFontMetrics &metrics, const QFont &font, const QRect &box, int flags,
                  const QString &text)
{
    const int faceLine = qMax(1, metrics.height());
    const int measured = metrics.boundingRect(box, flags, text).height();
    const int lines = qMax(1, (measured + faceLine - 1) / faceLine);
    // A wrapped block is drawn into exactly the height it was measured at, so
    // the box has to hold the face's own glyphs and not only the line box: the
    // Arabic face needs 55px for a 40px line where the line box is 48, and the
    // difference came off the top of the shop's note line on the invoice.
    return lines * qMax(lineBox(font), faceLine);
}

// A search field reads from the right in the Arabic window.
//
// QLineEdit does not take its alignment from the window's layout direction: it
// stays left whatever the direction is, so the Arabic window put the search
// term, and the caret, at the far left of a field whose label reads from the
// right. The term and the caret start at the right in Arabic, the way they do
// everywhere else in the shop's software.
void alignFieldForLanguage(QLineEdit *field)
{
    if (g_lang == Lang::Arabic)
        field->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
}

// The card's name in brackets after the amount, or nothing at all. A sale from
// before the type was recorded, or one whose card was not named, prints no
// brackets rather than empty ones.
QString cardTypeSuffix(const QJsonObject &payment)
{
    const QString label = dawak::shared::cardTypeLabel(
        payment.value(QStringLiteral("card_type")).toString(), g_lang == Lang::English);
    if (label.isEmpty())
        return QString();
    return QStringLiteral(" (") + label + QStringLiteral(")");
}

// The slip is drawn once to measure it and once to write it, so the page can
// be as tall as the sale and no taller: a till receipt is a slip, not a sheet.
int drawReceipt(QPainter &painter, int width, const QJsonObject &sale, const QFont &baseFont,
                const QJsonObject &design)
{
    painter.setRenderHint(QPainter::Antialiasing, true);
    g_fieldRects.clear();

    QFont title = baseFont;
    title.setPixelSize(30);
    title.setBold(true);
    QFont body = baseFont;
    body.setPixelSize(19);
    QFont small = baseFont;
    small.setPixelSize(15);
    QFont numbers = body;
    const QString latin = latinFamilyName();
    if (!latin.isEmpty())
        numbers.setFamily(latin);
    QFont numbersSmall = small;
    if (!latin.isEmpty())
        numbersSmall.setFamily(latin);

    const bool arabic = (g_lang == Lang::Arabic);
    const QColor ink(QStringLiteral("#0B1F1C"));
    const QColor muted(QStringLiteral("#6B7280"));
    const QColor rule(QStringLiteral("#E9ECEC"));

    int y = 0;
    // Where a field goes: the place the shop dragged it to, or the next free
    // line when he has never touched it. The flow never moves back up, so a
    // field left alone cannot land on top of one that was dragged.
    auto placedY = [&](const char *id, int natural) {
        const FieldPlace place = fieldPlace(design, id);
        return place.placed ? place.y : natural;
    };
    auto placedX = [&](const char *id) { return fieldPlace(design, id).x; };
    auto placedW = [&](const char *id, int natural) {
        const FieldPlace place = fieldPlace(design, id);
        return (place.placed && place.w > 0) ? qMin(place.w, natural) : natural;
    };
    auto centred = [&](const char *id, const QString &text, const QFont &font,
                       const QColor &colour) {
        painter.setFont(font);
        const int lineHeight = lineBox(font) + 6;
        const int top = placedY(id, y);
        const int left = placedX(id);
        const int boxWidth = placedW(id, width - left);
        painter.setPen(colour);
        painter.drawText(QRect(left, top, boxWidth, lineHeight),
                         Qt::AlignHCenter | Qt::AlignVCenter, text);
        g_fieldRects.insert(QString::fromLatin1(id), QRect(left, top, boxWidth, lineHeight));
        y = qMax(y, top + lineHeight);
    };
    auto ruleLine = [&]() {
        painter.setPen(QPen(rule, 2));
        painter.drawLine(0, y, width, y);
        painter.setPen(ink);
        y += 10;
    };
    // One row of the two-column blocks: a label on the reading side, a value on
    // the other. Both sides are positioned by hand because alignment flags are
    // mirrored by the text's own direction, not by the layout's.
    // A row the shop has not placed keeps the id of the row above it: a block of
    // rows (the payments, the licence lines) moves as one piece, because that is
    // what it is on the paper.
    QString carriedId;
    auto row = [&](const char *id, const QString &label, const QString &value,
                   const QFont &valueFont) {
        painter.setFont(body);
        const QFontMetrics labelMetrics(body);
        const int lineHeight = lineBox(body) + 8;
        const int top = placedY(id, y);
        const int left = placedX(id);
        const int right = width - left;
        const int baseline = top + labelMetrics.ascent() + 4;
        painter.setPen(muted);
        if (arabic)
            painter.drawText(right - labelMetrics.horizontalAdvance(label), baseline, label);
        else
            painter.drawText(left, baseline, label);
        painter.setFont(valueFont);
        const QFontMetrics valueMetrics(valueFont);
        painter.setPen(ink);
        const QString shown = ltrIsolate(value);
        if (arabic)
            painter.drawText(left, top + valueMetrics.ascent() + 4, shown);
        else
            painter.drawText(right - valueMetrics.horizontalAdvance(shown),
                             top + valueMetrics.ascent() + 4, shown);
        y = qMax(y, top + lineHeight);
        const QString fieldId = QString::fromLatin1(id);
        const QRect box(left, top, right - left, lineHeight);
        if (g_fieldRects.contains(fieldId))
            g_fieldRects.insert(fieldId, g_fieldRects.value(fieldId).united(box));
        else
            g_fieldRects.insert(fieldId, box);
        carriedId = fieldId;
    };
    // The rows that follow a placed row stay with it, one under another, so a
    // payment block dragged up carries its change line with it.
    auto followingRow = [&](const QString &label, const QString &value, const QFont &valueFont) {
        if (carriedId.isEmpty())
            return row("row", label, value, valueFont);
        return row(carriedId.toLatin1().constData(), label, value, valueFont);
    };

    // The shop's own name when the pharmacist has entered one, and the
    // program's wordmark when he has not: a slip with a blank line where the
    // shop's name goes would look like a broken slip.
    centred("shop_name", g_shop.name, title, ink);
    if (designShows(design, "show_tagline"))
        centred("tagline", S("صحتك أولًا", "Health is Our Care"), small, muted);

    // The branch the sale was posted to. The program holds a branch name and
    // nothing else about the shop: no street address, no phone number.
    const QString branch = sale.value(QStringLiteral("branch")).toString();
    const QString branchText = branch == QLatin1String("main")
                                   ? S("الفرع الرئيسي", "Main branch")
                                   : branch;
    if (designShows(design, "show_branch"))
        centred("branch", branchText, small, muted);
    // Where the shop is and what to call. Each line appears only when the
    // pharmacist has filled it in, so a shop that entered nothing gets exactly
    // the slip this program printed before these fields existed.
    if (!g_shop.address.isEmpty() && designShows(design, "show_address"))
        centred("address", g_shop.address, small, muted);
    if (!g_shop.phone.isEmpty() && designShows(design, "show_phone"))
        centred("phone", ltrIsolate(g_shop.phone), numbersSmall, muted);
    y += 4;
    ruleLine();

    const QString postedAt =
        QDateTime::fromString(sale.value(QStringLiteral("posted_at")).toString(), Qt::ISODate)
            .toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    row("sale_number", S("فاتورة رقم", "Sale number"),
        QString::number(sale.value(QStringLiteral("number")).toInt()), numbers);
    // A slip for a delivery order has to say whose order it is. A walk-in sale
    // names nobody, and the row simply does not appear.
    const QString customerName = sale.value(QStringLiteral("customer_name")).toString();
    if (!customerName.isEmpty())
        row("customer", S("العميل", "Customer"), customerName, numbersSmall);
    row("date", S("التاريخ", "Date"), postedAt, numbersSmall);
    ruleLine();

    // The items, with a header row so a customer can tell the unit price from
    // the line total.
    // The item column takes most of the slip: the quantity column needs about
    // seventy pixels and the total about eighty, and a printed receipt's name
    // must never wrap - a wrapped Arabic name stranded its "/" on a line of its
    // own above the Latin name.
    // Three columns with fixed widths: the name takes what is left, the quantity
    // column is as wide as the widest quantity on the slip, and the total column
    // as wide as the widest total. Each value is placed inside its own rectangle
    // with an absolute alignment, because an alignment flag is read in the
    // text's own direction: a right-to-left slip mirrored it, and the name and
    // the quantity ended up printed against each other.
    int totalColumn = 0;
    int detailColumn = 0;
    {
        const QFontMetrics valueMetrics(numbers);
        const QFontMetrics headMetrics(numbersSmall);
        // The header is part of its column's width, with the same slack: a
        // column one pixel short clipped a letter off a printed heading.
        detailColumn = headMetrics.horizontalAdvance(S("الكمية × السعر", "Qty x price")) + 14;
        totalColumn = headMetrics.horizontalAdvance(S("الإجمالي", "Total")) + 14;
        for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
            const QJsonObject item = value.toObject();
            const int quantity = item.value(QStringLiteral("quantity")).toInt();
            const int unit = item.value(QStringLiteral("unit_price_piasters")).toInt();
            const int lineTotal = item.value(QStringLiteral("line_total_piasters")).toInt();
            // Measured without the isolate marks, which take room in the
            // layout but none in the measurement, plus a little slack: a column
            // one pixel short clips a digit off a printed total.
            detailColumn = qMax(detailColumn,
                                valueMetrics.horizontalAdvance(
                                    QStringLiteral("%1 × %2").arg(quantity).arg(moneyText(unit)))
                                    + 14);
            totalColumn = qMax(totalColumn, valueMetrics.horizontalAdvance(moneyText(lineTotal)
                                                                           + currencyWord())
                                                 + 14);
        }
    }
    const int columnGap = 24;
    // The whole items block moves as one piece: the shop drags the list, not
    // each line of it, so only the first cell asks where it belongs.
    bool itemsPlaced = false;
    auto cells = [&](const QString &name, const QString &latin, const QString &detail,
                     const QString &total, const QFont &font, const QColor &colour) {
        painter.setFont(font);
        const QFontMetrics metrics(font);
        const int lineHeight = lineBox(font);
        const int top = itemsPlaced ? y : placedY("items", y);
        itemsPlaced = true;
        const QRect totalRect = arabic ? QRect(0, top, totalColumn, lineHeight)
                                       : QRect(width - totalColumn, top, totalColumn, lineHeight);
        const QRect detailRect =
            arabic ? QRect(totalColumn + columnGap, top, detailColumn, lineHeight)
                   : QRect(width - totalColumn - columnGap - detailColumn, top, detailColumn,
                           lineHeight);
        const QRect nameRect =
            arabic ? QRect(detailRect.right() + columnGap, top,
                           width - detailRect.right() - columnGap, lineHeight)
                   : QRect(0, top, detailRect.left() - columnGap, lineHeight);
        const Qt::Alignment nameAlign =
            (arabic ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignAbsolute | Qt::AlignVCenter;
        const Qt::Alignment valueAlign = Qt::AlignRight | Qt::AlignAbsolute | Qt::AlignVCenter;
        const Qt::Alignment totalAlign = (arabic ? Qt::AlignLeft : Qt::AlignRight)
                                         | Qt::AlignAbsolute | Qt::AlignVCenter;
        painter.setPen(colour);
        // The name wraps on the paper instead of being cut. A slip that reads
        // "PARACETAMOL 500 MG 20 T..." is a slip the customer cannot check
        // against the box, and the paper is the copy he keeps.
        const int nameFlags = int(nameAlign | Qt::TextWordWrap);
        const QRect nameMeasure(nameRect.left(), 0, nameRect.width(), 10000);
        const int nameHeight = wrappedHeight(metrics, font, nameMeasure, nameFlags, name);
        painter.drawText(QRect(nameRect.left(), top, nameRect.width(), nameHeight), nameFlags, name);
        painter.drawText(detailRect, int(valueAlign), detail);
        painter.drawText(totalRect, int(totalAlign), total);
        // The Latin name under the Arabic one: a receipt line that reads only
        // the Arabic name cannot be checked against the box by someone who
        // reads Latin.
        const QFontMetrics subMetrics(numbersSmall);
        int blockHeight = nameHeight;
        if (!latin.isEmpty()) {
            painter.setFont(numbersSmall);
            painter.setPen(muted);
            const int latinHeight =
                wrappedHeight(subMetrics, numbersSmall, nameMeasure, nameFlags, latin);
            painter.drawText(QRect(nameRect.left(), top + nameHeight + 2, nameRect.width(),
                                   latinHeight), nameFlags, latin);
            blockHeight = nameHeight + 2 + latinHeight;
        }
        y = qMax(y, top + blockHeight + 10);
        const QRect box(0, top, width, blockHeight);
        if (g_fieldRects.contains(QStringLiteral("items")))
            g_fieldRects.insert(QStringLiteral("items"),
                                g_fieldRects.value(QStringLiteral("items")).united(box));
        else
            g_fieldRects.insert(QStringLiteral("items"), box);
    };
    cells(S("الصنف", "Item"), QString(), S("الكمية × السعر", "Qty x price"),
          S("الإجمالي", "Total"), numbersSmall, muted);
    for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject item = value.toObject();
        const int quantity = item.value(QStringLiteral("quantity")).toInt();
        const int unit = item.value(QStringLiteral("unit_price_piasters")).toInt();
        const int total = item.value(QStringLiteral("line_total_piasters")).toInt();
        // The slip follows the window: an English slip leads with the Latin
        // name, the same way the English windows do. And the same test the
        // screen makes: a medicine whose Arabic name is shared with another, or
        // carries no Arabic letter at all, leads with the Latin name on the
        // Arabic slip too. The paper is the copy the customer keeps, so it must
        // not identify the medicine by a name two products answer to.
        const MedicineNames names =
            medicineNames(item.value(QStringLiteral("name")).toString(),
                          item.value(QStringLiteral("name_en")).toString(),
                          item.value(QStringLiteral("name_ar_shared")).toBool(), !arabic);
        cells(isolateRuns(names.lead), isolateRuns(names.second),
              ltrIsolate(QStringLiteral("%1 × %2").arg(quantity).arg(moneyText(unit))),
              ltrIsolate(moneyText(total)) + currencyWord(), numbers, ink);
    }
    ruleLine();

    row("total", S("الإجمالي", "Total"),
        ltrIsolate(moneyText(sale.value(QStringLiteral("total_piasters")).toInt()))
            + currencyWord(),
        numbers);
    // How the customer paid, one line per payment, in the order they paid it.
    // A card line is the amount charged; a cash line is what was handed over,
    // and the change that came back sits under it. A sale from before payments
    // were a list has no rows, and printed as one cash payment.
    const QJsonArray paidRows = sale.value(QStringLiteral("payments")).toArray();
    if (paidRows.isEmpty()) {
        row("payments", S("نقدًا، المستلم", "Cash received"),
            ltrIsolate(moneyText(sale.value(QStringLiteral("amount_received_piasters")).toInt()))
                + currencyWord(),
            numbers);
        followingRow(S("الباقي", "Change"),
            ltrIsolate(moneyText(sale.value(QStringLiteral("change_piasters")).toInt()))
                + currencyWord(),
            numbers);
    } else {
        for (const QJsonValue &value : paidRows) {
            const QJsonObject paid = value.toObject();
            if (paid.value(QStringLiteral("method")).toString() == QLatin1String("card")) {
                // The card's name rides with the label, not with the amount.
                // Appended to the amount it landed between the money and its
                // currency, and the Arabic line read "ج.م (فيزا) 55.00".
                row("payments", S("بالبطاقة", "On card") + cardTypeSuffix(paid),
                    ltrIsolate(moneyText(paid.value(QStringLiteral("amount_piasters")).toInt()))
                        + currencyWord(),
                    numbers);
            } else {
                const int applied = paid.value(QStringLiteral("amount_piasters")).toInt();
                const int handed = paid.value(QStringLiteral("tendered_piasters")).toInt();
                const int back = paid.value(QStringLiteral("change_piasters")).toInt();
                // The same shape as the till's status line: what the cash
                // covered, and what it was handed from, so a customer holding
                // the slip does not have to subtract to see why change came.
                followingRow(S("نقدًا", "Cash"),
                    back > 0 ? ltrIsolate(moneyText(applied)) + S(" من ", " of ")
                                   + ltrIsolate(moneyText(handed)) + currencyWord()
                             : ltrIsolate(moneyText(applied)) + currencyWord(),
                    numbers);
                if (back > 0) {
                    followingRow(S("الباقي للعميل", "Change"),
                        ltrIsolate(moneyText(back)) + currencyWord(),
                        numbers);
                }
            }
        }
    }

    // Each return as its own section, naming the medicine that came back, how
    // many, and why. A single total told the customer an amount and nothing
    // they could check against the box in their hand.
    const QJsonArray returns = sale.value(QStringLiteral("returns")).toArray();
    for (const QJsonValue &returnValue : returns) {
        const QJsonObject one = returnValue.toObject();
        y += 6;
        ruleLine();
        centred("returns", S("إرجاع", "RETURN"), body, QColor(QStringLiteral("#7a4b12")));
        const QDateTime when = QDateTime::fromString(
            one.value(QStringLiteral("posted_at")).toString(), Qt::ISODate);
        if (when.isValid())
            followingRow(S("وقت الإرجاع", "Returned at"),
                ltrIsolate(when.toString(QStringLiteral("yyyy-MM-dd HH:mm"))), numbersSmall);
        for (const QJsonValue &lineValue : one.value(QStringLiteral("lines")).toArray()) {
            const QJsonObject line = lineValue.toObject();
            // The same name and the same isolation as the sale line above, so
            // the medicine reads identically in both places and the customer
            // can match the returned box to the line it came from.
            const MedicineNames names =
                medicineNames(line.value(QStringLiteral("name")).toString(),
                              line.value(QStringLiteral("name_en")).toString(),
                              line.value(QStringLiteral("name_ar_shared")).toBool(), !arabic);
            followingRow(isolateRuns(names.lead),
                ltrIsolate(QString::number(line.value(QStringLiteral("quantity")).toInt()))
                    + S(" × ", " x ")
                    + ltrIsolate(moneyText(line.value(QStringLiteral("unit_price_piasters")).toInt()))
                    + currencyWord(),
                numbersSmall);
        }
        followingRow(S("قيمة المرتجع", "Returned"),
            ltrIsolate(moneyText(one.value(QStringLiteral("amount_piasters")).toInt()))
                + currencyWord(),
            numbers);
        // Where the money went back. A card refund is not cash out of the
        // drawer, and the customer is owed each part the way he paid it, so the
        // slip names the route rather than only the amount.
        const int refundCard = one.value(QStringLiteral("refund_card_piasters")).toInt();
        const int refundCash = one.value(QStringLiteral("refund_cash_piasters")).toInt();
        if (refundCard > 0)
            followingRow(S("أُعيد على البطاقة", "Back on card") + cardTypeSuffix(one),
                ltrIsolate(moneyText(refundCard)) + currencyWord(),
                numbers);
        if (refundCash > 0)
            followingRow(S("أُعيد نقدًا", "Back in cash"),
                ltrIsolate(moneyText(refundCash)) + currencyWord(), numbers);
        const QString returnNote = one.value(QStringLiteral("reason")).toString();
        QString returnWhy = reasonTextFor(one.value(QStringLiteral("reason_code")).toString());
        if (!returnNote.isEmpty())
            returnWhy += QStringLiteral(": ") + returnNote;
        if (!returnWhy.isEmpty())
            followingRow(S("سبب الإرجاع", "Return reason"), returnWhy, body);
    }
    if (sale.value(QStringLiteral("voided")).toBool()) {
        y += 8;
        centred("voided", S("فاتورة ملغاة", "SALE VOIDED"), title, QColor(QStringLiteral("#B4232F")));
        // The slip is the copy the customer and the inspector keep, and the
        // till window is not on it: it has to say when the sale was voided and
        // why, not only that it was.
        const QString reasonCode = sale.value(QStringLiteral("void_reason_code")).toString();
        const QString reasonNote = sale.value(QStringLiteral("void_reason")).toString();
        QString why = reasonTextFor(reasonCode);
        if (!reasonNote.isEmpty())
            why += QStringLiteral(": ") + reasonNote;
        if (!why.isEmpty())
            followingRow(S("سبب الإلغاء", "Void reason"), why, body);
        const QDateTime voidedWhen =
            QDateTime::fromString(sale.value(QStringLiteral("voided_at")).toString(), Qt::ISODate);
        if (voidedWhen.isValid())
            followingRow(S("أُلغيت في", "Voided at"),
                ltrIsolate(voidedWhen.toString(QStringLiteral("yyyy-MM-dd HH:mm"))), numbers);
        // A void gives the whole sale back, and a card sale is given back over
        // the terminal.
        const int voidCard = sale.value(QStringLiteral("void_refund_card_piasters")).toInt();
        const int voidCash = sale.value(QStringLiteral("void_refund_cash_piasters")).toInt();
        if (voidCard > 0)
            followingRow(S("أُعيد على البطاقة", "Back on card"),
                ltrIsolate(moneyText(voidCard)) + currencyWord(), numbers);
        if (voidCash > 0)
            followingRow(S("أُعيد نقدًا", "Back in cash"),
                ltrIsolate(moneyText(voidCash)) + currencyWord(), numbers);
    }

    // The licence and tax numbers an inspector asks to see, and who dispensed.
    // A slip for a shop that has entered none of them has none of these rows:
    // the labels would be the only thing on them.
    const bool showLicence = !g_shop.licence.isEmpty() && designShows(design, "show_licence");
    const bool showTax = !g_shop.tax.isEmpty() && designShows(design, "show_tax");
    const bool showPharmacist = !g_shop.pharmacist.isEmpty() && designShows(design, "show_pharmacist");
    if (showLicence || showTax || showPharmacist) {
        y += 8;
        ruleLine();
        if (showLicence)
            row("licence", S("رقم الترخيص", "Licence no."), g_shop.licence, numbersSmall);
        if (showTax)
            followingRow(S("الرقم الضريبي", "Tax no."), g_shop.tax, numbersSmall);
        if (showPharmacist) {
            const QString who = g_shop.syndicate.isEmpty()
                                    ? g_shop.pharmacist
                                    : g_shop.pharmacist + S(" - نقابة ", " - syndicate ")
                                          + g_shop.syndicate;
            followingRow(S("الصيدلي", "Pharmacist"), who, numbersSmall);
        }
    }

    // One line of the shop's own, written in the designer. It is the last thing
    // on the paper before the program says which build printed it, because a
    // thank-you under the program's name would read as the program's words.
    const QString shopFooter = designLine(design, "footer_line");
    if (!shopFooter.isEmpty()) {
        y += 8;
        ruleLine();
        centred("footer", isolateRuns(shopFooter), small, ink);
    }

    y += 12;
    ruleLine();
    centred("version",
            ltrIsolate(QStringLiteral("DAWAK ")
                       + QString::fromStdString(dawak::domain::version_string())),
            numbersSmall, muted);
    return y;
}

// The counter speaks in sentences. What the service, the file system or the PDF
// writer answered with goes to the log, where we can read it, and never onto
// the screen: a code, a path or a stack tells a pharmacist standing at the till
// nothing he can act on. Every refusal a sale can run into is dressed this way,
// and the technical text is kept whole in the log so a fault can still be found.
void logBehindTheCounter(const char *what, const QString &detail)
{
    qWarning("%s: %s", what, qPrintable(detail));
}

bool writeReceiptPdf(const QString &path, const QJsonObject &sale, const QFont &baseFont,
                     QString *error)
{
    const int dpi = 300;
    const double widthMm = double(designPaperMm(g_receiptDesign));
    const double marginMm = 6.0;
    // The width the receipt is drawn in, which is the page minus its margins -
    // not the roll's width. Measuring on the roll and painting inside the
    // margins wrapped the lines at one width and drew them at another, so the
    // page height and the text disagreed about how long the receipt was.
    const int widthPx = int((widthMm - 2 * marginMm) / 25.4 * dpi);

    // Measure first, on a throwaway image of the same pixel width.
    QImage probe(widthPx, 200, QImage::Format_ARGB32_Premultiplied);
    probe.fill(Qt::white);
    QPainter probePainter(&probe);
    const int contentHeight =
        drawReceipt(probePainter, widthPx, sale, baseFont, g_receiptDesign);
    probePainter.end();

    double heightMm = contentHeight / double(dpi) * 25.4 + 2 * marginMm + 4.0;
    heightMm = qMax(heightMm, 40.0);

    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QSizeF(widthMm, heightMm), QPageSize::Millimeter));
    writer.setResolution(dpi);
    writer.setPageMargins(QMarginsF(marginMm, marginMm, marginMm, marginMm), QPageLayout::Millimeter);
    QPainter painter(&writer);
    if (!painter.isActive()) {
        *error = QStringLiteral("the PDF could not be started");
        return false;
    }
    drawReceipt(painter, widthPx, sale, baseFont, g_receiptDesign);
    painter.end();
    return true;
}

// The designer's preview is the paper, not a picture of one: this paints the
// same drawing function the PDF writer calls onto an image of the same pixel
// width, so what the pharmacist sees beside the fields is what the printer gets.
QImage renderReceiptPreview(const QJsonObject &sale, const QFont &baseFont,
                            const QJsonObject &design, int widthPx)
{
    QImage probe(widthPx, 200, QImage::Format_ARGB32_Premultiplied);
    probe.fill(Qt::white);
    QPainter probePainter(&probe);
    const int height = drawReceipt(probePainter, widthPx, sale, baseFont, design);
    probePainter.end();

    QImage sheet(widthPx, qMax(height + 8, 40), QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::white);
    QPainter painter(&sheet);
    drawReceipt(painter, widthPx, sale, baseFont, design);
    painter.end();
    return sheet;
}

// --- the printer, as this computer has it -----------------------------------
//
// The queue name, the width of the print head and the command set belong to one
// machine in one shop. They are kept in this program's own settings file, never
// in the pharmacy's records: a backup carried to another computer must not
// bring a printer with it.
namespace {

QSettings printerSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("DAWAK"),
                     QStringLiteral("printer"));
}

} // namespace

dawak::printing::PrinterProfile loadPrinterProfile()
{
    using namespace dawak::printing;
    QSettings settings = printerSettings();
    PrinterProfile profile;
    profile.backend = settings.value(QStringLiteral("backend")).toString() == QLatin1String("escpos")
                          ? Backend::EscPosRaw
                          : Backend::WindowsDriver;
    profile.queueName = settings.value(QStringLiteral("queue")).toString();
    profile.paper = settings.value(QStringLiteral("paper")).toString() == QLatin1String("58")
                        ? PaperWidth::Mm58
                        : PaperWidth::Mm80;
    profile.resolutionDpi = settings.value(QStringLiteral("dpi"), 203).toInt();
    // No default width: a number invented here would be this printer's width
    // pretended onto another one, and a wrong width clips the price column.
    profile.printableDots = settings.value(QStringLiteral("dots"), 0).toInt();
    profile.raster = settings.value(QStringLiteral("raster")).toString() == QLatin1String("escstar")
                         ? RasterCommand::EscStar
                         : RasterCommand::GsV0;
    const QString cut = settings.value(QStringLiteral("cut")).toString();
    profile.cut = cut == QLatin1String("full")      ? CutMode::Full
                  : cut == QLatin1String("partial") ? CutMode::Partial
                                                    : CutMode::None;
    profile.feedLines = settings.value(QStringLiteral("feed"), 3).toInt();
    profile.threshold = settings.value(QStringLiteral("threshold"), 160).toInt();
    return profile;
}

void savePrinterProfile(const dawak::printing::PrinterProfile &profile)
{
    using namespace dawak::printing;
    QSettings settings = printerSettings();
    settings.setValue(QStringLiteral("backend"),
                      profile.backend == Backend::EscPosRaw ? QStringLiteral("escpos")
                                                            : QStringLiteral("driver"));
    settings.setValue(QStringLiteral("queue"), profile.queueName);
    settings.setValue(QStringLiteral("paper"),
                      profile.paper == PaperWidth::Mm58 ? QStringLiteral("58") : QStringLiteral("80"));
    settings.setValue(QStringLiteral("dpi"), profile.resolutionDpi);
    settings.setValue(QStringLiteral("dots"), profile.printableDots);
    settings.setValue(QStringLiteral("raster"),
                      profile.raster == RasterCommand::EscStar ? QStringLiteral("escstar")
                                                               : QStringLiteral("gsv0"));
    settings.setValue(QStringLiteral("cut"),
                      profile.cut == CutMode::Full      ? QStringLiteral("full")
                      : profile.cut == CutMode::Partial ? QStringLiteral("partial")
                                                        : QStringLiteral("none"));
    settings.setValue(QStringLiteral("feed"), profile.feedLines);
    settings.setValue(QStringLiteral("threshold"), profile.threshold);
    settings.sync();
}

// One drawing, two routes: whichever backend is configured, the paper carries
// the same picture. There is no fallback between them - a failure on one is a
// failure, because the spooler may already hold the job.
dawak::printing::PrintOutcome printImage(const QImage &image,
                                         const dawak::printing::PrinterProfile &profile,
                                         const QString &documentName)
{
    using namespace dawak::printing;
    PrintOutcome outcome;
    outcome.backend = profile.backend;
    // The width of the head comes first, for both routes. It is the one number
    // that decides whether the receipt fits on the paper, it is in the printer's
    // manual, and a program that invents it prints a receipt with its price
    // column cut off.
    if (profile.printableDots <= 0) {
        outcome.errorCode = QStringLiteral("printer-width-unknown");
        outcome.errorText =
            S("لم يُكتب عرض رأس الطابعة في الإعدادات، فلا يُطبع شيء. اكتبه من دليل الطابعة.",
              "The printer's printable width is not set in Settings, so nothing was printed. "
              "Take the number from the printer's manual.");
        return outcome;
    }
    if (image.isNull()) {
        outcome.errorCode = QStringLiteral("receipt-empty");
        outcome.errorText = S("لم يُرسم الإيصال.", "The receipt was not drawn.");
        return outcome;
    }
    if (profile.backend == Backend::WindowsDriver)
        return printReceiptWithDriver(image, profile, documentName);

    const MonoBitmap bitmap = toMonoBitmap(image, profile.threshold);
    QString errorCode;
    const QByteArray bytes = encodeRasterReceipt(bitmap, profile, &errorCode);
    if (bytes.isEmpty()) {
        outcome.errorCode = errorCode;
        outcome.errorText =
            errorCode == QLatin1String("printer-width-unknown")
                ? S("لم يُكتب عرض رأس الطابعة في الإعدادات، فلا يُطبع شيء.",
                    "The printer's printable width is not set, so nothing was printed.")
            : errorCode == QLatin1String("receipt-wider-than-printer")
                ? S("الإيصال أعرض من الطابعة. لم يُرسل شيء.",
                    "The receipt is wider than the printer. Nothing was sent.")
                : S("لم يُجهَّز الإيصال للطابعة.", "The receipt could not be prepared for the printer.");
        return outcome;
    }
    return sendRawToQueue(bytes, profile.queueName, documentName);
}

// The receipt as the printer will burn it: drawn at the head's own dot width,
// so one drawn pixel is one printed dot and the text keeps the size it has on
// the paper. A profile with no width draws nothing and says why.
QImage renderReceiptForPrinter(const QJsonObject &sale, const QFont &font,
                               const dawak::printing::PrinterProfile &profile)
{
    if (profile.printableDots <= 0)
        return QImage();
    return renderReceiptPreview(sale, font, g_receiptDesign, profile.printableDots);
}

// A small receipt-shaped test: the shop's own name, Arabic beside Latin digits,
// so a first print proves the shaping and the order on the paper before a
// customer's receipt is trusted to it.
QImage renderTestReceipt(const QFont &font, const dawak::printing::PrinterProfile &profile)
{
    if (profile.printableDots <= 0)
        return QImage();
    const int width = profile.printableDots;
    QImage sheet(width, 220, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::white);
    QPainter painter(&sheet);
    QFont big = font;
    big.setPixelSize(qMax(10, width / 22));
    big.setBold(true);
    QFont smallFont = font;
    smallFont.setPixelSize(qMax(9, width / 30));
    int y = 8;
    auto line = [&](const QString &text, const QFont &f, bool centre) {
        painter.setFont(f);
        painter.setPen(Qt::black);
        const QRect box(4, y, width - 8, f.pixelSize() * 2);
        painter.drawText(box, (centre ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignTop, text);
        y += f.pixelSize() * 2;
    };
    line(g_shop.name.isEmpty() ? S("صيدلية", "Pharmacy") : g_shop.name, big, true);
    line(S("اختبار الطباعة", "Printing test"), smallFont, true);
    line(S("دواء تجريبي 1 × 9.00 ج.م", "Test item 1 × 9.00 EGP"), smallFont, false);
    line(S("الإجمالي 9.00 ج.م", "Total 9.00 EGP"), smallFont, false);
    line(QStringLiteral("DAWAK %1").arg(QString::fromStdString(dawak::domain::version_string())),
         smallFont, true);
    painter.end();
    return sheet;
}

// Where the invoice's parts landed on the sheet, so the writer can break pages
// between two rows instead of through one, and give the money its own page when
// it no longer fits under the last row. Filled only when a measure is passed.
struct InvoiceMeasure {
    QVector<int> rowTops;
    QVector<int> rowBottoms;
    int tailTop = 0;
    int contentBottom = 0;
};

// The invoice: the sheet that goes with a delivery order, and the copy the
// shop files. It is a different document from the slip, not a bigger one - A4
// paper, a customer block, a numbered table of items and the shop's own lines
// at the foot - so it is drawn by its own function rather than by stretching
// the slip.
//
// The customer's phone and address are read from the customer record, which is
// where the shop keeps them; nothing here invents a second place to type them.
int drawInvoice(QPainter &painter, int width, const QJsonObject &sale,
                const QJsonObject &customer, const QFont &baseFont, const QJsonObject &design,
                InvoiceMeasure *measure = nullptr)
{
    painter.setRenderHint(QPainter::Antialiasing, true);

    // The page is 210 mm wide and its text is set in points, not in the slip's
    // pixel sizes: 20 px on a 300 dpi sheet is 1.7 mm, which is a footnote, and
    // an invoice is read across a counter. Everything here is sized against the
    // sheet's own width so the same drawing serves the PDF and the preview at
    // whatever width the preview is painted.
    const double scale = width / 2056.0; // A4 content width at 300 dpi
    auto px = [scale](double value) { return int(value * scale + 0.5); };
    QFont title = baseFont;
    title.setPixelSize(px(88));
    title.setBold(true);
    QFont heading = baseFont;
    heading.setPixelSize(px(52));
    heading.setBold(true);
    QFont body = baseFont;
    body.setPixelSize(px(40));
    QFont small = baseFont;
    small.setPixelSize(px(32));
    QFont numbers = body;
    QFont numbersSmall = small;
    const QString latin = latinFamilyName();
    if (!latin.isEmpty()) {
        numbers.setFamily(latin);
        numbersSmall.setFamily(latin);
    }

    const bool arabic = (g_lang == Lang::Arabic);
    const QColor ink(QStringLiteral("#0B1F1C"));
    const QColor muted(QStringLiteral("#6B7280"));
    const QColor rule(QStringLiteral("#E9ECEC"));

    int y = 0;
    auto centred = [&](const QString &text, const QFont &font, const QColor &colour) {
        painter.setFont(font);
        const QFontMetrics metrics(font);
        const int lineHeight = lineBox(font) + 6;
        painter.setPen(colour);
        painter.drawText(QRect(0, y, width, lineHeight), Qt::AlignHCenter | Qt::AlignVCenter, text);
        y += lineHeight;
    };
    auto ruleLine = [&]() {
        painter.setPen(QPen(rule, 2));
        painter.drawLine(0, y, width, y);
        painter.setPen(ink);
        y += 12;
    };
    // One labelled value: the label on the reading side, the value on the other.
    // Both are placed by hand because an alignment flag follows the text's own
    // direction and mirrors the two against each other on an Arabic sheet.
    auto row = [&](const QString &label, const QString &value, const QFont &valueFont) {
        painter.setFont(body);
        const QFontMetrics labelMetrics(body);
        const int lineHeight = lineBox(body) + 10;
        const int baseline = y + labelMetrics.ascent() + 5;
        painter.setPen(muted);
        if (arabic)
            painter.drawText(width - labelMetrics.horizontalAdvance(label), baseline, label);
        else
            painter.drawText(0, baseline, label);
        painter.setFont(valueFont);
        const QFontMetrics valueMetrics(valueFont);
        painter.setPen(ink);
        const QString shown = isolateRuns(value);
        if (arabic)
            painter.drawText(0, y + valueMetrics.ascent() + 5, shown);
        else
            painter.drawText(width - valueMetrics.horizontalAdvance(shown),
                             y + valueMetrics.ascent() + 5, shown);
        y += lineHeight;
    };

    // --- the shop ------------------------------------------------------------
    centred(g_shop.name, title, ink);
    if (designShows(design, "show_tagline"))
        centred(S("صحتك أولًا", "Health is Our Care"), small, muted);
    if (!g_shop.address.isEmpty() && designShows(design, "show_address"))
        centred(g_shop.address, small, muted);
    if (!g_shop.phone.isEmpty() && designShows(design, "show_phone"))
        centred(ltrIsolate(g_shop.phone), numbersSmall, muted);
    y += 6;
    ruleLine();

    // --- what this sheet is --------------------------------------------------
    const bool delivery = design.value(QStringLiteral("title")).toString() == QLatin1String("delivery");
    centred(delivery ? S("إذن تسليم", "Delivery note") : S("فاتورة", "Invoice"), heading, ink);
    y += 6;

    // --- the sale it belongs to ---------------------------------------------
    const QString postedAt =
        QDateTime::fromString(sale.value(QStringLiteral("posted_at")).toString(), Qt::ISODate)
            .toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    row(S("رقم الفاتورة", "Invoice number"),
        QString::number(sale.value(QStringLiteral("number")).toInt()), numbers);
    row(S("التاريخ", "Date"), postedAt, numbersSmall);
    const QString branch = sale.value(QStringLiteral("branch")).toString();
    row(S("الفرع", "Branch"),
        branch == QLatin1String("main") ? S("الفرع الرئيسي", "Main branch") : branch, numbersSmall);
    y += 4;
    ruleLine();

    // --- whose order it is ---------------------------------------------------
    // A walk-in sale names nobody, and then the block does not appear at all
    // rather than appearing with three empty lines on it.
    const QString customerName = sale.value(QStringLiteral("customer_name")).toString();
    if (!customerName.isEmpty()) {
        const QString phone = customer.value(QStringLiteral("phone")).toString().trimmed();
        const QString address = customer.value(QStringLiteral("address")).toString().trimmed();
        painter.setFont(body);
        painter.setPen(ink);
        painter.drawText(QRect(0, y, width, lineBox(body) + 6), Qt::AlignHCenter
                         | Qt::AlignVCenter, S("بيانات العميل", "Customer"));
        y += lineBox(body) + 8;
        row(S("الاسم", "Name"), customerName, body);
        if (!phone.isEmpty() && designShows(design, "show_customer_phone"))
            row(S("الهاتف", "Phone"), phone, numbersSmall);
        if (!address.isEmpty() && designShows(design, "show_customer_address"))
            row(S("العنوان", "Address"), address, body);
        y += 4;
        ruleLine();
    }

    // --- the items -----------------------------------------------------------
    // Five columns: a number, the medicine, how many, the unit price and the
    // line total. The name column takes what the four fixed columns leave, and
    // the name wraps inside it: an invoice the customer files must carry the
    // name in full, so a long name takes two lines rather than losing its end.
    const int numberColumn = px(140);
    const int qtyColumn = px(200);
    const int unitColumn = px(380);
    const int totalColumn = px(420);
    const int gap = px(40);
    const int nameColumn = width - numberColumn - qtyColumn - unitColumn - totalColumn - 4 * gap;

    auto columnLeft = [&](int index) {
        // The columns run from the reading side outwards, so an Arabic sheet
        // mirrors the table instead of printing a Latin one right to left.
        const int widths[] = {numberColumn, nameColumn, qtyColumn, unitColumn, totalColumn};
        int left = 0;
        for (int i = 0; i < index; ++i)
            left += widths[i] + gap;
        return arabic ? width - left - widths[index] : left;
    };
    auto columnWidth = [&](int index) {
        const int widths[] = {numberColumn, nameColumn, qtyColumn, unitColumn, totalColumn};
        return widths[index];
    };
    auto cellAlign = [&](int index) -> Qt::Alignment {
        if (index == 1)
            return (arabic ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignAbsolute;
        return Qt::AlignHCenter;
    };

    painter.setFont(numbersSmall);
    painter.setPen(muted);
    {
        const QFontMetrics headMetrics(numbersSmall);
        const int lineHeight = lineBox(numbersSmall) + 10;
        const QString heads[] = {S("م", "No."), S("الصنف", "Item"), S("الكمية", "Qty"),
                                 S("سعر الوحدة", "Unit price"), S("الإجمالي", "Total")};
        for (int i = 0; i < 5; ++i)
            painter.drawText(QRect(columnLeft(i), y, columnWidth(i), lineHeight),
                             int(cellAlign(i) | Qt::AlignVCenter), heads[i]);
        y += lineHeight;
    }
    ruleLine();

    int position = 0;
    for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
        const QJsonObject item = value.toObject();
        ++position;
        if (measure)
            measure->rowTops.append(y);
        const int quantity = item.value(QStringLiteral("quantity")).toInt();
        const int unit = item.value(QStringLiteral("unit_price_piasters")).toInt();
        const int lineTotal = item.value(QStringLiteral("line_total_piasters")).toInt();
        const MedicineNames names =
            medicineNames(item.value(QStringLiteral("name")).toString(),
                          item.value(QStringLiteral("name_en")).toString(),
                          item.value(QStringLiteral("name_ar_shared")).toBool(), !arabic);
        const QString lead = isolateRuns(names.lead);
        const QString second = isolateRuns(names.second);

        painter.setFont(numbers);
        const QFontMetrics metrics(numbers);
        const int lineHeight = lineBox(numbers);
        const int nameFlags = int(cellAlign(1) | Qt::AlignTop | Qt::TextWordWrap);
        const QRect nameMeasure(0, 0, columnWidth(1), 10000);
        int nameHeight = wrappedHeight(metrics, numbers, nameMeasure, nameFlags, lead);
        int secondHeight = 0;
        if (!second.isEmpty()) {
            const QFontMetrics subMetrics(numbersSmall);
            secondHeight =
                wrappedHeight(subMetrics, numbersSmall, nameMeasure, nameFlags, second) + 4;
        }
        const int rowHeight = qMax(lineHeight, nameHeight + secondHeight) + 14;

        painter.setPen(ink);
        painter.setFont(numbers);
        painter.drawText(QRect(columnLeft(0), y + 7, columnWidth(0), lineHeight),
                         int(cellAlign(0) | Qt::AlignTop), QString::number(position));
        painter.drawText(QRect(columnLeft(1), y + 7, columnWidth(1), nameHeight), nameFlags, lead);
        if (!second.isEmpty()) {
            painter.setFont(numbersSmall);
            painter.setPen(muted);
            painter.drawText(QRect(columnLeft(1), y + 7 + nameHeight + 4, columnWidth(1),
                                   secondHeight),
                             nameFlags, second);
            painter.setPen(ink);
            painter.setFont(numbers);
        }
        painter.drawText(QRect(columnLeft(2), y + 7, columnWidth(2), lineHeight),
                         int(cellAlign(2) | Qt::AlignTop), ltrIsolate(QString::number(quantity)));
        painter.drawText(QRect(columnLeft(3), y + 7, columnWidth(3), lineHeight),
                         int(cellAlign(3) | Qt::AlignTop), ltrIsolate(moneyText(unit)));
        painter.drawText(QRect(columnLeft(4), y + 7, columnWidth(4), lineHeight),
                         int(cellAlign(4) | Qt::AlignTop), ltrIsolate(moneyText(lineTotal)));
        y += rowHeight;
        painter.setPen(QPen(rule, 1));
        painter.drawLine(0, y, width, y);
        painter.setPen(ink);
        if (measure)
            measure->rowBottoms.append(y);
    }
    y += 16;
    if (measure)
        measure->tailTop = y;

    // --- the money -----------------------------------------------------------
    // The totals sit under the amount column, so the eye follows one column
    // down to the figure it adds up to, in either language.
    {
        const int labelWidth = px(560);
        const int blockLeft = arabic ? 0 : width - labelWidth - totalColumn - gap;
        auto totalRow = [&](const QString &label, const QString &amount, const QFont &font,
                            const QColor &colour) {
            const QFontMetrics metrics(font);
            const int lineHeight = lineBox(font) + 10;
            painter.setFont(font);
            painter.setPen(colour);
            const int baseline = y + metrics.ascent() + 5;
            const int labelX = arabic ? blockLeft + labelWidth - metrics.horizontalAdvance(label)
                                      : blockLeft + labelWidth - metrics.horizontalAdvance(label);
            painter.drawText(labelX, baseline, label);
            const QString shown = ltrIsolate(amount);
            const int valueX = arabic ? 0 : width - metrics.horizontalAdvance(shown);
            painter.drawText(valueX, baseline, shown);
            y += lineHeight;
        };
        totalRow(S("الإجمالي", "Total"),
                 ltrIsolate(moneyText(sale.value(QStringLiteral("total_piasters")).toInt()))
                     + currencyWord(),
                 numbers, ink);
        // A rate can go here when the shop has one: the sheet prints the total
        // it charged today and nothing it cannot stand behind.
        const int change = sale.value(QStringLiteral("change_piasters")).toInt();
        if (change > 0)
            totalRow(S("الباقي", "Change"),
                     ltrIsolate(moneyText(change)) + currencyWord(), numbersSmall, muted);
    }

    // --- the shop's own note -------------------------------------------------
    const QString notes = designLine(design, "notes_line");
    if (!notes.isEmpty()) {
        y += 10;
        painter.setFont(body);
        painter.setPen(ink);
        const QFontMetrics metrics(body);
        const QRect box(0, y, width, 10000);
        const int height = wrappedHeight(metrics, body, box,
                                         int(Qt::TextWordWrap | Qt::AlignAbsolute),
                                         isolateRuns(notes));
        painter.drawText(QRect(0, y, width, height),
                         int(Qt::TextWordWrap | Qt::AlignAbsolute), isolateRuns(notes));
        y += height + 10;
    }

    // --- the shop's own lines at the foot -----------------------------------
    const bool showLicence = !g_shop.licence.isEmpty() && designShows(design, "show_licence");
    const bool showTax = !g_shop.tax.isEmpty() && designShows(design, "show_tax");
    const bool showPharmacist =
        !g_shop.pharmacist.isEmpty() && designShows(design, "show_pharmacist");
    if (showLicence || showTax || showPharmacist) {
        y += 10;
        ruleLine();
        if (showLicence)
            row(S("رقم الترخيص", "Licence no."), g_shop.licence, numbersSmall);
        if (showTax)
            row(S("الرقم الضريبي", "Tax no."), g_shop.tax, numbersSmall);
        if (showPharmacist) {
            const QString who = g_shop.syndicate.isEmpty()
                                    ? g_shop.pharmacist
                                    : g_shop.pharmacist + S(" - نقابة ", " - syndicate ")
                                          + g_shop.syndicate;
            row(S("الصيدلي", "Pharmacist"), who, numbersSmall);
        }
    }

    const QString shopFooter = designLine(design, "footer_line");
    if (!shopFooter.isEmpty()) {
        y += 10;
        ruleLine();
        centred(isolateRuns(shopFooter), small, ink);
    }

    y += 14;
    centred(ltrIsolate(QStringLiteral("DAWAK ") + QString::fromStdString(dawak::domain::version_string())),
            numbersSmall, muted);
    if (measure)
        measure->contentBottom = y;
    return y;
}

// The head that repeats at the top of every page after the first, and the line
// at the foot that says which page this is. A second page that opened with rows
// and no heading would read as a different document, and a stack of sheets with
// no numbers cannot be put back in order once it is off the printer.
int invoiceStripHeight(int width)
{
    return int(120.0 * width / 2056.0 + 0.5);
}

void drawInvoiceContinuation(QPainter &painter, int width, const QJsonObject &sale,
                             const QFont &baseFont, int pageNumber, int pageCount)
{
    const double scale = width / 2056.0;
    auto px = [scale](double value) { return int(value * scale + 0.5); };
    const bool arabic = (g_lang == Lang::Arabic);
    const QColor ink(QStringLiteral("#0B1F1C"));
    const QColor muted(QStringLiteral("#6B7280"));
    const QColor rule(QStringLiteral("#E9ECEC"));
    const int side = int((arabic ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignAbsolute);

    QFont heading = baseFont;
    heading.setPixelSize(px(52));
    heading.setBold(true);
    QFont small = baseFont;
    small.setPixelSize(px(32));

    int y = 0;
    painter.setFont(heading);
    painter.setPen(ink);
    const int headingLine = lineBox(heading) + 6;
    painter.drawText(QRect(0, y, width, headingLine), side | Qt::AlignVCenter,
                     isolateRuns(g_shop.name));
    y += headingLine;

    painter.setFont(small);
    painter.setPen(muted);
    const QString number = QString::number(sale.value(QStringLiteral("number")).toInt());
    const QString label = S("فاتورة رقم ", "Invoice no. ") + ltrIsolate(number)
                          + S(" - تابع، صفحة ", " - continued, page ")
                          + ltrIsolate(QString::number(pageNumber)) + S(" من ", " of ")
                          + ltrIsolate(QString::number(pageCount));
    const int smallLine = lineBox(small) + 6;
    painter.drawText(QRect(0, y, width, smallLine), side | Qt::AlignVCenter, label);
    y += smallLine;

    painter.setPen(QPen(rule, 2));
    painter.drawLine(0, y, width, y);
}

void drawInvoicePageNumber(QPainter &painter, int width, int pageHeight, const QFont &baseFont,
                           int pageNumber, int pageCount)
{
    const double scale = width / 2056.0;
    QFont small = baseFont;
    small.setPixelSize(int(32 * scale + 0.5));
    painter.setFont(small);
    painter.setPen(QColor(QStringLiteral("#6B7280")));
    const QString label = S("صفحة ", "Page ") + ltrIsolate(QString::number(pageNumber))
                          + S(" من ", " of ") + ltrIsolate(QString::number(pageCount));
    painter.drawText(QRect(0, pageHeight - int(58 * scale + 0.5), width, int(36 * scale + 0.5)),
                     Qt::AlignHCenter | Qt::AlignVCenter, label);
}

// A4 at the printer's resolution, the same way the slip is written: measured
// first so a long order can run onto a second page rather than off the bottom
// of the first.
bool writeInvoicePdf(const QString &path, const QJsonObject &sale, const QJsonObject &customer,
                     const QFont &baseFont, QString *error)
{
    const int dpi = 300;
    const double widthMm = 210.0;
    const double heightMm = 297.0;
    const double marginMm = 18.0;
    // The painter's own coordinates start inside the margins, so the sheet is
    // drawn at the width it will actually be painted on: a width taken from the
    // paper instead put every right-hand value off the edge of the page.
    const int widthPx = int((widthMm - 2 * marginMm) / 25.4 * dpi);

    InvoiceMeasure measure;
    QImage probe(widthPx, 400, QImage::Format_ARGB32_Premultiplied);
    probe.fill(Qt::white);
    QPainter probePainter(&probe);
    drawInvoice(probePainter, widthPx, sale, customer, baseFont, g_invoiceDesign, &measure);
    probePainter.end();

    const int pageHeightPx = int((heightMm - 2 * marginMm) / 25.4 * dpi);
    const int strip = invoiceStripHeight(widthPx);
    const int foot = int(150.0 * widthPx / 2056.0 + 0.5); // the page number's own band
    const int limit = pageHeightPx - foot;

    // Pages break between two rows, never through one: a sheet that ends in
    // half a row loses that line's price on both sheets. Every page after the
    // first starts below the repeated head, and the money takes a page of its
    // own when it no longer fits under the last row.
    QVector<int> offsets;
    QVector<int> lastRows; // the row each page ends on, so its clip stops there
    int next = 0;
    while (true) {
        const int anchor = next < measure.rowTops.size() ? measure.rowTops.at(next)
                                                         : measure.tailTop;
        // The first page is the drawing itself, head and all, so it starts at
        // zero. Later pages start at the repeated head, with the first row of
        // that page placed just under it.
        const int shift = offsets.isEmpty() ? 0 : strip - anchor;
        if (measure.contentBottom + shift <= limit) {
            offsets.append(shift);
            lastRows.append(measure.rowTops.size() - 1);
            break;
        }
        int last = next - 1;
        for (int row = next; row < measure.rowBottoms.size(); ++row) {
            if (measure.rowBottoms.at(row) + shift <= limit)
                last = row;
            else
                break;
        }
        if (last < next) {
            if (next >= measure.rowTops.size()) {
                offsets.append(shift); // the money alone on its own sheet
                lastRows.append(next - 1);
                break;
            }
            last = next; // one row taller than a page: it is drawn and clipped
        }
        offsets.append(shift);
        lastRows.append(last);
        next = last + 1;
        if (offsets.size() > 60)
            break;
    }
    const int pageCount = int(offsets.size());

    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QSizeF(widthMm, heightMm), QPageSize::Millimeter));
    writer.setResolution(dpi);
    writer.setPageMargins(QMarginsF(marginMm, marginMm, marginMm, marginMm),
                          QPageLayout::Millimeter);
    QPainter painter(&writer);
    if (!painter.isActive()) {
        *error = QStringLiteral("the PDF could not be started");
        return false;
    }
    for (int page = 0; page < pageCount; ++page) {
        if (page > 0)
            writer.newPage();
        painter.save();
        // A page that is not the last one stops at the bottom of its last row:
        // the clip, not the paper's edge, is what keeps the next page's rows off
        // this sheet, or a row would appear on both.
        int clipTop = page == 0 ? 0 : strip;
        int clipBottom = pageHeightPx;
        if (page + 1 < pageCount) {
            const int lastRow = lastRows.at(page);
            clipBottom = lastRow >= 0 ? measure.rowBottoms.at(lastRow) + offsets.at(page) : limit;
        }
        painter.setClipRect(0, clipTop, widthPx, clipBottom - clipTop);
        painter.translate(0, offsets.at(page));
        drawInvoice(painter, widthPx, sale, customer, baseFont, g_invoiceDesign);
        painter.restore();
        if (page > 0)
            drawInvoiceContinuation(painter, widthPx, sale, baseFont, page + 1, pageCount);
        if (pageCount > 1)
            drawInvoicePageNumber(painter, widthPx, pageHeightPx, baseFont, page + 1, pageCount);
    }
    painter.end();
    return true;
}

// The invoice's preview, painted by the function that writes the PDF so the
// designer is looking at the sheet and not at a picture of one.
// The sheet a shop sees before its first sale. It is paper, drawn the way the
// printed one is, with the shop's own head on it and one line saying there is
// nothing to show yet: the page looks the same on his first morning as it does
// on his hundredth, and no sale is invented to make it look complete.
QImage renderWaitingPaper(int widthPx, int heightPx, const QFont &baseFont,
                          const QString &headline, const QString &note)
{
    QImage image(widthPx, heightPx, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);

    QFont title = baseFont;
    title.setPixelSize(qMax(20, widthPx / 16));
    title.setWeight(QFont::DemiBold);
    QFont body = baseFont;
    body.setPixelSize(qMax(14, widthPx / 30));

    painter.setFont(title);
    painter.setPen(kInk);
    painter.drawText(QRect(0, heightPx / 12, widthPx, title.pixelSize() * 2),
                     Qt::AlignHCenter | Qt::AlignTop,
                     g_shop.name);

    painter.setFont(body);
    painter.setPen(kMuted);
    const QRect noteRect(widthPx / 12, heightPx / 2 - body.pixelSize() * 3,
                         widthPx - widthPx / 6, body.pixelSize() * 10);
    painter.drawText(noteRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                     headline + QLatin1Char('\n') + note);
    painter.end();
    return image;
}

QImage renderInvoicePreview(const QJsonObject &sale, const QJsonObject &customer,
                            const QFont &baseFont, const QJsonObject &design, int widthPx)
{
    QImage probe(widthPx, 400, QImage::Format_ARGB32_Premultiplied);
    probe.fill(Qt::white);
    QPainter probePainter(&probe);
    const int height = drawInvoice(probePainter, widthPx, sale, customer, baseFont, design);
    probePainter.end();

    // A4 is a fixed sheet: 210 by 297, whatever is written on it. The preview is
    // the whole page, so a shop with one item and a shop with twenty see the same
    // paper, and the sheet does not change size when the first sale arrives.
    const int pageHeight = int(widthPx * 297.0 / 210.0 + 0.5);
    QImage sheet(widthPx, pageHeight, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::white);
    QPainter painter(&sheet);
    painter.setClipRect(0, 0, widthPx, pageHeight);
    drawInvoice(painter, widthPx, sale, customer, baseFont, design);
    painter.end();
    return sheet;
}

// Whether the command line carries this flag at all, as opposed to carrying a
// value for it. A folder named on the command line is a decision the shop
// already made, and the program does not ask a question about it.
bool argumentGiven(int argc, char **argv, const QString &flag)
{
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromUtf8(argv[i]);
        if (arg == flag || arg.startsWith(flag + QLatin1Char('=')))
            return true;
    }
    return false;
}

QString argumentValue(int argc, char **argv, const QString &flag, const QString &fallback)
{
    // Arguments are UTF-8, not the C locale's 8-bit codec: a search typed as
    // Arabic arrives as UTF-8 bytes, and fromLocal8Bit turns them into boxes
    // whenever the locale is C. A path that is not valid UTF-8 is rare enough
    // to prefer the correct answer for the common case.
    auto toText = [](const char *bytes) {
        const QByteArray raw(bytes);
        const QString utf8 = QString::fromUtf8(raw);
        return utf8.contains(QChar(0xFFFD)) ? QString::fromLocal8Bit(raw) : utf8;
    };
    for (int i = 1; i < argc; ++i) {
        const QString arg = toText(argv[i]);
        if (arg == flag && i + 1 < argc)
            return toText(argv[i + 1]);
        if (arg.startsWith(flag + QLatin1Char('=')))
            return arg.mid(flag.size() + 1);
    }
    return fallback;
}

// The navigation is this table. A section is a row: id, both names, an icon and
// what its page shows. Adding one is adding a row.
// The section row's icons are drawn here rather than taken from the style or a
// font: the style's icons come in different weights and shapes, and a font's
// glyphs do whatever the font does. These are all one weight, one size, one
// shape language - outlined, 2 units of stroke on a 24-unit square, round caps
// and joins - so the row reads as a set at 22 pixels on a low-DPI screen.
QPixmap drawSectionIcon(const QString &id, const QColor &colour, int pixels)
{
    QPixmap pixmap(pixels, pixels);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(pixels / 24.0, pixels / 24.0);
    QPen pen(colour, 2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    if (id == QLatin1String("dashboard")) {
        // Four tiles: the dashboard as a board of small panels.
        painter.drawRoundedRect(QRectF(3.5, 3.5, 7, 7), 1.5, 1.5);
        painter.drawRoundedRect(QRectF(13.5, 3.5, 7, 7), 1.5, 1.5);
        painter.drawRoundedRect(QRectF(3.5, 13.5, 7, 7), 1.5, 1.5);
        painter.drawRoundedRect(QRectF(13.5, 13.5, 7, 7), 1.5, 1.5);
    } else if (id == QLatin1String("pos")) {
        // A till trolley: handle, basket, two wheels.
        painter.drawLine(QPointF(2.5, 4.5), QPointF(5.2, 4.5));
        painter.drawLine(QPointF(5.2, 4.5), QPointF(7.6, 15.4));
        painter.drawLine(QPointF(7.6, 15.4), QPointF(18.4, 15.4));
        QPainterPath basket;
        basket.moveTo(6.4, 7.4);
        basket.lineTo(20.0, 7.4);
        basket.lineTo(18.4, 13.0);
        basket.lineTo(8.2, 13.0);
        basket.closeSubpath();
        painter.drawPath(basket);
        painter.drawEllipse(QPointF(9.6, 18.8), 1.4, 1.4);
        painter.drawEllipse(QPointF(17.2, 18.8), 1.4, 1.4);
    } else if (id == QLatin1String("products")) {
        // A capsule, lying flat with its seam across the middle and one half
        // filled. Rotated onto the diagonal it read as a chain link, which is
        // what a link between two things looks like and not what a medicine
        // does.
        QPainterPath capsule;
        capsule.addRoundedRect(QRectF(2.6, 7.6, 18.8, 8.8), 4.4, 4.4);
        painter.save();
        painter.setClipPath(capsule);
        painter.fillRect(QRectF(2.6, 7.6, 9.4, 8.8), QBrush(colour));
        painter.restore();
        painter.drawPath(capsule);
        painter.drawLine(QPointF(12.0, 7.6), QPointF(12.0, 16.4));
    } else if (id == QLatin1String("inventory")) {
        // A crate: lid across the top, divider down the middle.
        painter.drawRoundedRect(QRectF(3.8, 5.6, 16.4, 14.4), 1.6, 1.6);
        painter.drawLine(QPointF(3.8, 10.2), QPointF(20.2, 10.2));
        painter.drawLine(QPointF(12.0, 10.2), QPointF(12.0, 20.0));
    } else if (id == QLatin1String("purchasing")) {
        // Goods coming in: an arrow into a tray.
        painter.drawLine(QPointF(12, 3.2), QPointF(12, 14.0));
        painter.drawLine(QPointF(7.8, 10.2), QPointF(12, 14.4));
        painter.drawLine(QPointF(16.2, 10.2), QPointF(12, 14.4));
        painter.drawLine(QPointF(4.0, 16.2), QPointF(4.0, 20.0));
        painter.drawLine(QPointF(4.0, 20.0), QPointF(20.0, 20.0));
        painter.drawLine(QPointF(20.0, 20.0), QPointF(20.0, 16.2));
    } else if (id == QLatin1String("suppliers")) {
        // A van: body, cab, two wheels.
        painter.drawRoundedRect(QRectF(2.5, 7.5, 10.8, 8.0), 1.2, 1.2);
        QPainterPath cab;
        cab.moveTo(13.3, 10.0);
        cab.lineTo(17.6, 10.0);
        cab.lineTo(20.8, 13.2);
        cab.lineTo(20.8, 15.5);
        cab.lineTo(13.3, 15.5);
        cab.closeSubpath();
        painter.drawPath(cab);
        painter.drawEllipse(QPointF(7.0, 17.8), 1.6, 1.6);
        painter.drawEllipse(QPointF(17.2, 17.8), 1.6, 1.6);
    } else if (id == QLatin1String("customers")) {
        // Two people, one standing behind the other.
        painter.drawEllipse(QPointF(9.2, 7.8), 2.7, 2.7);
        QPainterPath front;
        front.moveTo(3.8, 19.4);
        front.cubicTo(3.8, 14.6, 6.4, 12.6, 9.2, 12.6);
        front.cubicTo(12.0, 12.6, 14.6, 14.6, 14.6, 19.4);
        painter.drawPath(front);
        painter.drawEllipse(QPointF(17.0, 9.0), 2.2, 2.2);
        QPainterPath back;
        back.moveTo(15.4, 13.2);
        back.cubicTo(18.4, 13.2, 20.4, 15.2, 20.4, 19.4);
        painter.drawPath(back);
    } else if (id == QLatin1String("finance")) {
        // A banknote.
        painter.drawRoundedRect(QRectF(2.5, 7.0, 19.0, 10.0), 1.5, 1.5);
        painter.drawEllipse(QPointF(12, 12), 2.6, 2.6);
        painter.drawLine(QPointF(6.2, 10.2), QPointF(6.2, 13.8));
        painter.drawLine(QPointF(17.8, 10.2), QPointF(17.8, 13.8));
    } else if (id == QLatin1String("reports")) {
        // A chart: an axis and three bars.
        painter.drawLine(QPointF(3.5, 20.2), QPointF(21.0, 20.2));
        painter.drawRoundedRect(QRectF(5.5, 12.5, 3.6, 7.7), 0.8, 0.8);
        painter.drawRoundedRect(QRectF(10.6, 8.0, 3.6, 12.2), 0.8, 0.8);
        painter.drawRoundedRect(QRectF(15.7, 14.6, 3.6, 5.6), 0.8, 0.8);
    } else if (id == QLatin1String("employees")) {
        // A person wearing a staff badge: head and shoulders, and the badge on
        // the chest. A person inside a plain frame reads as a photograph.
        painter.drawEllipse(QPointF(9.4, 7.0), 2.9, 2.9);
        QPainterPath shoulders;
        shoulders.moveTo(3.6, 19.6);
        shoulders.cubicTo(3.6, 13.6, 6.4, 11.4, 9.4, 11.4);
        shoulders.cubicTo(11.2, 11.4, 12.8, 12.1, 13.9, 13.6);
        painter.drawPath(shoulders);
        painter.drawRoundedRect(QRectF(13.2, 13.8, 8.2, 6.6), 1.2, 1.2);
        painter.drawLine(QPointF(15.0, 16.4), QPointF(19.6, 16.4));
        painter.drawLine(QPointF(15.0, 18.3), QPointF(18.0, 18.3));
    } else if (id == QLatin1String("delivery")) {
        // A delivery pin: where the order is going.
        QPainterPath pin;
        pin.moveTo(12.0, 21.0);
        pin.cubicTo(12.0, 21.0, 19.0, 14.4, 19.0, 9.6);
        pin.cubicTo(19.0, 5.7, 15.9, 2.6, 12.0, 2.6);
        pin.cubicTo(8.1, 2.6, 5.0, 5.7, 5.0, 9.6);
        pin.cubicTo(5.0, 14.4, 12.0, 21.0, 12.0, 21.0);
        pin.closeSubpath();
        painter.drawPath(pin);
        painter.drawEllipse(QPointF(12.0, 9.6), 2.5, 2.5);
    } else if (id == QLatin1String("documents")) {
        // A printed sheet: a page with a folded corner and three lines of type.
        QPainterPath sheet;
        sheet.moveTo(5.0, 2.6);
        sheet.lineTo(14.4, 2.6);
        sheet.lineTo(19.0, 7.2);
        sheet.lineTo(19.0, 21.4);
        sheet.lineTo(5.0, 21.4);
        sheet.closeSubpath();
        painter.drawPath(sheet);
        painter.drawLine(QPointF(14.4, 2.6), QPointF(14.4, 7.2));
        painter.drawLine(QPointF(14.4, 7.2), QPointF(19.0, 7.2));
        painter.drawLine(QPointF(7.6, 11.4), QPointF(16.4, 11.4));
        painter.drawLine(QPointF(7.6, 14.6), QPointF(16.4, 14.6));
        painter.drawLine(QPointF(7.6, 17.8), QPointF(12.8, 17.8));
    } else {
        // Settings: three sliders.
        painter.drawLine(QPointF(2.8, 7.0), QPointF(21.2, 7.0));
        painter.drawLine(QPointF(2.8, 12.0), QPointF(21.2, 12.0));
        painter.drawLine(QPointF(2.8, 17.0), QPointF(21.2, 17.0));
        painter.setBrush(colour);
        painter.drawEllipse(QPointF(8.2, 7.0), 2.0, 2.0);
        painter.drawEllipse(QPointF(15.6, 12.0), 2.0, 2.0);
        painter.drawEllipse(QPointF(10.4, 17.0), 2.0, 2.0);
        painter.setBrush(Qt::NoBrush);
    }
    painter.end();
    return pixmap;
}

// The icon for a section in both of its states: readable in the pale band
// colour when the section is not current, pure white when it is.
QIcon sectionIcon(const QString &id)
{
    const QColor resting(QStringLiteral("#BBD3CC"));
    const QColor current(QStringLiteral("#FFFFFF"));
    QIcon icon;
    for (int pixels : {20, 40, 60}) {
        const QPixmap restingPixmap = drawSectionIcon(id, resting, pixels);
        const QPixmap currentPixmap = drawSectionIcon(id, current, pixels);
        icon.addPixmap(restingPixmap, QIcon::Normal, QIcon::Off);
        icon.addPixmap(restingPixmap, QIcon::Active, QIcon::Off);
        icon.addPixmap(currentPixmap, QIcon::Normal, QIcon::On);
        icon.addPixmap(currentPixmap, QIcon::Active, QIcon::On);
        icon.addPixmap(currentPixmap, QIcon::Selected, QIcon::On);
        icon.addPixmap(restingPixmap, QIcon::Selected, QIcon::Off);
    }
    return icon;
}

struct Section
{
    const char *id;
    const char *name;
    const char *nameEn;
    const char *emptyTitle;
    const char *emptyBody;
    const char *emptyTitleEn;
    const char *emptyBodyEn;
};

const Section kSections[] = {
    {"dashboard", "الرئيسية", "Dashboard", nullptr, nullptr, nullptr, nullptr},
    // نقطة البيع, not البيع: the tile's subtitle is البيع, and a title and a
    // subtitle with the same word read as one word printed twice.
    {"pos", "نقطة البيع", "POS", nullptr, nullptr, nullptr, nullptr},
    // The catalogue is loaded now, so this section must not claim it is empty:
    // the medicines are there and the till searches them, and what is missing
    // is the screen that manages them.
    {"products", "الأدوية", "Products", nullptr, nullptr, nullptr, nullptr},
    {"inventory", "المخزون", "Inventory", "لا يوجد رصيد مخزون",
     "الكتالوج يحتوي على الأصناف والأسعار، ولا يحتوي على كميات أو تواريخ صلاحية. "
     "المخزون يحتاج جدولًا يُدخله الصيدلي.",
     "No stock levels", "The catalogue has items and prices, but no quantities and no expiry "
     "dates. Stock needs its own table, entered by the pharmacist."},
    {"purchasing", "المشتريات", "Purchasing", "المشتريات غير مبنية", "لا يوجد موردون ولا فواتير شراء بعد.",
     "Purchasing is not built", "There are no suppliers and no purchase invoices yet."},
    {"suppliers", "الموردون", "Suppliers", "لا يوجد موردون", "لم يُسجَّل أي مورد بعد.",
     "No suppliers", "No supplier has been recorded."},
    {"customers", "العملاء", "Customers", "لا يوجد عملاء", "لم يُسجَّل أي عميل بعد.",
     "No customers", "No customer has been recorded."},
    {"finance", "المالية", "Finance", "المالية غير مبنية", "لا توجد حركة مالية قبل أول عملية بيع.",
     "Finance is not built", "There is no money movement before the first sale."},
    {"reports", "التقارير", "Reports", "لا توجد تقارير", "التقارير تحتاج بيانات أولًا.",
     "No reports", "Reports need data first."},
    {"employees", "الموظفون", "Employees", "الموظفون غير مبنيين", "لا توجد حسابات موظفين بعد.",
     "Employees are not built", "There are no staff accounts yet."},
    {"delivery", "التوصيل", "Delivery", "التوصيل غير مبني", "لا توجد طلبات توصيل.",
     "Delivery is not built", "There are no delivery orders."},
    {"settings", "الإعدادات", "Settings", nullptr, nullptr, nullptr, nullptr},
    // The slip and the invoice are printed, not configured: their own page
    // under Admin, because what the pharmacist changes here is paper.
    {"documents", "الطباعة", "Printing", nullptr, nullptr, nullptr, nullptr},
    // Help is a page, not a box: the version, the paths, the folder to open and
    // the one line to follow when the program will not start.
    {"help", "المساعدة", "Help and support", nullptr, nullptr, nullptr, nullptr},
};
constexpr int kSectionCount = static_cast<int>(sizeof(kSections) / sizeof(kSections[0]));

QWidget *makeCard(const QFont &valueFont, const QFont &small, const QString &title,
                  const QString &value, const QString &note, const QColor &accent,
                  QLabel **valueOut = nullptr, QLabel **noteOut = nullptr)
{
    auto *card = new QWidget;
    styleBox(card, QStringLiteral("background: %1; border: 1px solid %1; border-radius: 6px;")
                            .arg(accent.name()));
    auto *layout = new QVBoxLayout;
    // Tighter than a panel's padding on purpose: the card carries a caption, a
    // rule, a figure and a note in a row that has to leave the panels below it
    // room on a 768-tall screen.
    layout->setContentsMargins(14, 5, 14, 5);
    layout->setSpacing(1);
    card->setLayout(layout);
    // The same shape as a panel below it: a caption, a rule, then the content.
    // Joa reads one kind of frame across the page, and the caption, the figure
    // and the note are all centred like the rest of the program.
    layout->addWidget(makeLabel(title, small, QColor(QStringLiteral("#E1E7E5")), Qt::AlignCenter));
    auto *rule = new QWidget;
    rule->setFixedHeight(1);
    rule->setStyleSheet(QStringLiteral("background: rgba(255, 255, 255, 90);"));
    layout->addWidget(rule);
    auto *valueLabel = makeLabel(value, valueFont, QColor(QStringLiteral("#FFFFFF")),
                                 Qt::AlignCenter);
    // The caption and the note wrap; the figure does not. A wrapped figure made
    // the label claim a second line it never drew, the card row grew by 28 px,
    // and the Arabic page needed a scrollbar again.
    valueLabel->setWordWrap(false);
    layout->addWidget(valueLabel);
    auto *noteLabel = makeLabel(note, small, QColor(QStringLiteral("#E1E7E5")), Qt::AlignCenter);
    layout->addWidget(noteLabel);
    layout->addStretch(1);
    // A minimum and not a fixed height: four cards plus three panel rows have
    // to fit above the status bar on a 768-tall screen in Arabic as well as
    // English, and a fixed height cut a note that wrapped to a second line
    // rather than letting the card take the line it needed.
    card->setMinimumHeight(96);
    if (valueOut)
        *valueOut = valueLabel;
    if (noteOut)
        *noteOut = noteLabel;
    return card;
}

QWidget *makePanel(const QFont &titleFont, const QFont &body, const QString &title,
                   const QString &message, QLabel **bodyOut = nullptr)
{
    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    auto *shadow = new QGraphicsDropShadowEffect(panel);
    shadow->setBlurRadius(10);
    shadow->setOffset(0, 2);
    shadow->setColor(QColor(20, 40, 70, 40));
    panel->setGraphicsEffect(shadow);
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(16, 9, 16, 9);
    layout->setSpacing(5);
    panel->setLayout(layout);
    layout->addWidget(makeLabel(title, titleFont, kInk, Qt::AlignCenter));
    auto *rule = new QFrame;
    rule->setFrameShape(QFrame::HLine);
    rule->setStyleSheet(QStringLiteral("color: %1;").arg(kRule.name()));
    layout->addWidget(rule);
    auto *bodyLabel = makeLabel(message, body, kMuted, Qt::AlignCenter);
    // A panel's line wraps instead of being cut at the card's edge: the offline
    // sentence on the Alerts card ran out of card and stopped at "servic".
    bodyLabel->setWordWrap(true);
    layout->addWidget(bodyLabel, 1);
    if (bodyOut)
        *bodyOut = bodyLabel;
    return panel;
}

// Set by buildDashboard and called again after a sale posts, so the figure on
// the dashboard is the database's answer at that moment and not a number the
// window remembered from startup.
std::function<void()> g_refreshDashboard;

// The dashboard shows only what the database can answer. Every figure here is
// read from the service when the page is built and again after a sale: today's
// takings, the day's sale count, the catalogue size, how many customers are
// recorded, the recent sales. What does not exist yet - deliveries - is said in
// words rather than drawn as a number.
// ---------------------------------------------------------------------------
// Design preview: the dashboard in the language of the Behance pharmacy
// dashboard Joa sent - flat, teal and lime, hairline cards, one type family,
// white space and no decoration. It is one screen, and only the dashboard:
// every other page is untouched, and the till is exactly as it was.
//
// The design is drawn about 1440 wide with a main column and a right rail. At
// 1024 the rail does not fit beside the column, so it is folded under it: the
// three small cards that would have stood on the right sit in a row beneath the
// table. Nothing is shrunk to make the wide layout fit.
// ---------------------------------------------------------------------------
namespace preview {

const QColor kTeal(QStringLiteral("#003032"));
const QColor kLime(QStringLiteral("#D7F172"));
const QColor kCanvas(QStringLiteral("#F7F7F7"));
const QColor kCard(QStringLiteral("#FFFFFF"));
const QColor kHair(QStringLiteral("#E9ECEC"));
const QColor kInkDeep(QStringLiteral("#0B1F1C"));
const QColor kMutedText(QStringLiteral("#6B7280"));
const QColor kMint(QStringLiteral("#E1FCEB"));
const QColor kGreenText(QStringLiteral("#177245"));
const QColor kPaleYellow(QStringLiteral("#FAF7CE"));
const QColor kAmberText(QStringLiteral("#8A6D00"));
const QColor kPalePink(QStringLiteral("#FDE8EA"));
const QColor kRedText(QStringLiteral("#B4232F"));

QFont face(int pixelSize, int weight = QFont::Normal, bool semibold = false, bool medium = false)
{
    QFont font;
    QStringList families;
    if (semibold && !g_poppinsSemiBold.isEmpty())
        families << g_poppinsSemiBold;
    else if (medium && !g_poppinsMedium.isEmpty())
        families << g_poppinsMedium;
    else if (!g_poppins.isEmpty())
        families << g_poppins;
    // Arabic is not this face: Poppins has no Arabic glyphs, so the Arabic
    // names and words on the page fall back to Cairo until the Arabic side of
    // this design is drawn.
    if (!g_arabicFamily.isEmpty())
        families << g_arabicFamily;
    if (families.isEmpty())
        families = QFont().families();
    font.setFamilies(families);
    font.setPixelSize(pixelSize);
    font.setWeight(static_cast<QFont::Weight>(weight));
    return font;
}

QLabel *text(const QString &value, const QFont &font, const QColor &colour,
             Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter)
{
    auto *label = new QLabel(value);
    label->setFont(font);
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(colour.name()));
    // Qt mirrors AlignLeft and AlignRight for a right-to-left window when the
    // label paints, so a label on the reading edge here is on the reading edge
    // in Arabic too, without a branch for each one.
    label->setAlignment(align);
    return label;
}

QWidget *card()
{
    auto *widget = new QWidget;
    styleBox(widget, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 10px;")
                         .arg(kCard.name(), kHair.name()));
    return widget;
}

QLabel *pill(const QString &value, const QColor &background, const QColor &colour, const QFont &font)
{
    auto *label = new QLabel(value);
    label->setFont(font);
    label->setAlignment(Qt::AlignCenter);
    label->setFixedHeight(20);
    label->setStyleSheet(QStringLiteral("background: %1; color: %2; border-radius: 10px;"
                                        " padding: 0 9px;")
                             .arg(background.name(), colour.name()));
    return label;
}

// The sidebar's icons are drawn here, not shipped as image files: one set, one
// size, one colour, so the active row can take the ink colour and every other
// row the pale one.
QPixmap navIcon(int kind, const QColor &colour)
{
    const qreal k = 18.0;
    QPixmap pixmap(int(k * 2), int(k * 2));
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(2.0);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    // The pixmap carries a device pixel ratio of 2, so the painter works in
    // the 18 unit square and lands on twice the pixels: no manual scale here.
    QPen pen(colour, 1.5);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    switch (kind) {
    case 0: { // overview: four panes
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        for (int x = 0; x < 2; ++x)
            for (int y = 0; y < 2; ++y)
                p.drawRoundedRect(QRectF(2.2 + x * 7.4, 2.2 + y * 7.4, 6.2, 6.2), 1.6, 1.6);
        break;
    }
    case 1: { // selling: a receipt with a torn foot
        QPainterPath path;
        path.moveTo(4.5, 2.5);
        path.lineTo(13.5, 2.5);
        path.lineTo(13.5, 15.5);
        path.lineTo(12.0, 14.2);
        path.lineTo(10.5, 15.5);
        path.lineTo(9.0, 14.2);
        path.lineTo(7.5, 15.5);
        path.lineTo(6.0, 14.2);
        path.lineTo(4.5, 15.5);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(6.8, 6.6), QPointF(11.2, 6.6));
        p.drawLine(QPointF(6.8, 9.6), QPointF(11.2, 9.6));
        break;
    }
    case 2: { // products: a box
        p.drawRoundedRect(QRectF(2.5, 5.0, 13.0, 10.5), 1.8, 1.8);
        p.drawLine(QPointF(2.5, 8.6), QPointF(15.5, 8.6));
        break;
    }
    case 3: { // stock: three stacked layers
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawRoundedRect(QRectF(2.5, 3.0, 13.0, 3.3), 1.4, 1.4);
        p.drawRoundedRect(QRectF(2.5, 7.4, 13.0, 3.3), 1.4, 1.4);
        p.drawRoundedRect(QRectF(2.5, 11.8, 13.0, 3.3), 1.4, 1.4);
        break;
    }
    case 4: { // customers: a head and shoulders
        p.drawEllipse(QPointF(9, 6), 2.9, 2.9);
        p.drawArc(QRectF(3.6, 9.6, 10.8, 10.8), 0, 180 * 16);
        break;
    }
    case 5: { // finance: money
        p.drawRoundedRect(QRectF(2.0, 4.5, 14.0, 9.0), 1.8, 1.8);
        p.drawEllipse(QPointF(9, 9), 2.2, 2.2);
        break;
    }
    case 6: { // reports: bars
        QPen bars(colour, 1.9);
        bars.setCapStyle(Qt::RoundCap);
        p.setPen(bars);
        p.drawLine(QPointF(5.8, 13.2), QPointF(5.8, 9.2));
        p.drawLine(QPointF(9.0, 13.2), QPointF(9.0, 5.6));
        p.drawLine(QPointF(12.2, 13.2), QPointF(12.2, 7.6));
        QPen base(colour, 1.5);
        base.setCapStyle(Qt::RoundCap);
        p.setPen(base);
        p.drawLine(QPointF(3.6, 15.2), QPointF(14.4, 15.2));
        break;
    }
    case 7: { // help
        p.drawEllipse(QPointF(9, 9), 6.9, 6.9);
        QFont question = face(9, QFont::DemiBold, true);
        p.setFont(question);
        p.setPen(colour);
        p.drawText(QRectF(0, -0.5, 18, 18), Qt::AlignCenter, QStringLiteral("?"));
        break;
    }
    case 8: { // settings: sliders
        p.drawLine(QPointF(3.0, 6.0), QPointF(4.8, 6.0));
        p.drawLine(QPointF(9.2, 6.0), QPointF(15.0, 6.0));
        p.drawLine(QPointF(3.0, 12.0), QPointF(9.8, 12.0));
        p.drawLine(QPointF(14.2, 12.0), QPointF(15.0, 12.0));
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawEllipse(QPointF(7.0, 6.0), 2.2, 2.2);
        p.drawEllipse(QPointF(12.0, 12.0), 2.2, 2.2);
        break;
    }
    case 9: { // log out: the door and the way out of it
        QPainterPath door;
        door.moveTo(10.5, 3.0);
        door.lineTo(4.0, 3.0);
        door.lineTo(4.0, 15.0);
        door.lineTo(10.5, 15.0);
        p.drawPath(door);
        p.drawLine(QPointF(8.0, 9.0), QPointF(15.5, 9.0));
        p.drawLine(QPointF(13.0, 6.6), QPointF(15.5, 9.0));
        p.drawLine(QPointF(13.0, 11.4), QPointF(15.5, 9.0));
        break;
    }
    case 10: { // purchasing: a cart
        p.drawLine(QPointF(2.2, 3.2), QPointF(4.2, 3.2));
        p.drawLine(QPointF(4.2, 3.2), QPointF(6.2, 11.6));
        p.drawLine(QPointF(6.2, 11.6), QPointF(14.2, 11.6));
        p.drawLine(QPointF(5.2, 6.2), QPointF(15.4, 6.2));
        p.drawLine(QPointF(15.4, 6.2), QPointF(14.2, 11.6));
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawEllipse(QPointF(7.4, 14.6), 1.3, 1.3);
        p.drawEllipse(QPointF(13.2, 14.6), 1.3, 1.3);
        break;
    }
    case 11: { // suppliers: a shop
        p.drawRoundedRect(QRectF(3.0, 7.6, 12.0, 7.6), 1.4, 1.4);
        QPainterPath roof;
        roof.moveTo(2.2, 7.6);
        roof.lineTo(4.4, 3.2);
        roof.lineTo(13.6, 3.2);
        roof.lineTo(15.8, 7.6);
        p.drawPath(roof);
        p.drawLine(QPointF(9.0, 15.2), QPointF(9.0, 11.2));
        break;
    }
    case 12: { // delivery: a truck
        p.drawRoundedRect(QRectF(2.0, 5.6, 8.4, 7.2), 1.4, 1.4);
        QPainterPath cab;
        cab.moveTo(10.4, 8.0);
        cab.lineTo(13.6, 8.0);
        cab.lineTo(16.0, 10.6);
        cab.lineTo(16.0, 12.8);
        cab.lineTo(10.4, 12.8);
        p.drawPath(cab);
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        p.drawEllipse(QPointF(5.6, 14.0), 1.4, 1.4);
        p.drawEllipse(QPointF(13.2, 14.0), 1.4, 1.4);
        break;
    }
    case 13: { // employees: a badge
        p.drawRoundedRect(QRectF(2.4, 3.0, 13.2, 12.0), 1.8, 1.8);
        p.drawEllipse(QPointF(9.0, 7.0), 1.9, 1.9);
        p.drawArc(QRectF(5.6, 9.0, 6.8, 6.8), 0, 180 * 16);
        break;
    }
    case 14: { // printing: a printer
        p.drawRoundedRect(QRectF(3.4, 7.0, 11.2, 5.6), 1.4, 1.4);
        p.drawLine(QPointF(5.4, 7.0), QPointF(5.4, 3.2));
        p.drawLine(QPointF(5.4, 3.2), QPointF(12.6, 3.2));
        p.drawLine(QPointF(12.6, 3.2), QPointF(12.6, 7.0));
        p.drawLine(QPointF(5.8, 12.6), QPointF(5.8, 15.4));
        p.drawLine(QPointF(5.8, 15.4), QPointF(12.2, 15.4));
        p.drawLine(QPointF(12.2, 15.4), QPointF(12.2, 12.6));
        break;
    }
    default:
        break;
    }
    return pixmap;
}

// The System card's Service row and the red strip above the pages are one fact.
// The strip is what the shop sees when the data process stops answering, and a
// card still saying "connected" beside it is the program contradicting itself.
// The card registers its label here and the strip's watcher sets it.
QPointer<QLabel> g_serviceStateLabel;

void setServiceState(bool connected)
{
    if (g_serviceStateLabel)
        g_serviceStateLabel->setText(connected ? S("متصلة", "connected")
                                               : S("غير متصلة", "not connected"));
}

// The two figures the Overview carries under its cards: a bar for each of the
// last days, and a bar for each of the medicines that moved the most. Painted
// rather than assembled from widgets: a bar is a bar, not a stack of frames
// that each cost a layout pass on a page that already carries plenty.
class ChartCard : public QWidget
{
public:
    enum Kind { Days, Best };

    ChartCard(Kind kind, const QString &title, QWidget *parent = nullptr)
        : QWidget(parent), m_kind(kind), m_title(title)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(176);
    }

    void setDays(const QVector<QPair<QString, int>> &days)
    {
        m_days = days;
        m_hasData = !days.isEmpty();
        m_unavailable = false;
        update();
    }

    void setBest(const QVector<QPair<QString, int>> &items)
    {
        m_best = items;
        m_hasData = !items.isEmpty();
        m_unavailable = false;
        update();
    }

    // Nothing to draw and nothing wrong: no sale yet, or the service is not
    // answering. The two are said differently, because they mean different
    // things to the person reading the page.
    void setEmpty(bool unavailable)
    {
        m_hasData = false;
        m_unavailable = unavailable;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QPen(kHair, 1));
        painter.setBrush(kCard);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

        const bool rtl = g_lang == Lang::Arabic;
        // The paragraph direction belongs to the page, not to the first
        // character of each name: without this a name that begins with a digit
        // is laid out left-to-right and the digit jumps to the wrong end of it.
        painter.setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);
        const QRectF inner = QRectF(rect()).adjusted(16, 12, -16, -12);
        painter.setPen(kInkDeep);
        painter.setFont(face(14, QFont::DemiBold, true));
        painter.drawText(QRectF(inner.left(), inner.top(), inner.width(), 22),
                         (rtl ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, m_title);

        QRectF body = inner;
        body.setTop(inner.top() + 28);
        painter.setFont(face(11));
        if (!m_hasData) {
            painter.setPen(kMutedText);
            painter.drawText(body, Qt::AlignCenter,
                             m_unavailable
                                 ? S("الخدمة غير متصلة", "the service is not connected")
                                 : S("لا توجد مبيعات بعد", "No sales yet"));
            return;
        }
        if (m_kind == Days)
            paintDays(painter, body, rtl);
        else
            paintBest(painter, body, rtl);
    }

private:
    void paintDays(QPainter &painter, const QRectF &body, bool rtl)
    {
        int peak = 0;
        for (const QPair<QString, int> &day : m_days)
            peak = qMax(peak, day.second);
        const int count = m_days.size();
        const qreal valueHeight = 15;
        const qreal labelHeight = 16;
        const QRectF plot(body.left(), body.top() + valueHeight, body.width(),
                          body.height() - valueHeight - labelHeight - 4);
        painter.setPen(QPen(kHair, 1));
        painter.drawLine(QPointF(plot.left(), plot.bottom()), QPointF(plot.right(), plot.bottom()));
        const qreal slot = plot.width() / qMax(1, count);
        const qreal barWidth = qMin<qreal>(30, slot * 0.5);
        const QDate today = QDate::currentDate();
        for (int i = 0; i < count; ++i) {
            const QPair<QString, int> &day = m_days.at(i);
            const QDate date = QDate::fromString(day.first, Qt::ISODate);
            const qreal centre = rtl ? plot.right() - slot * (i + 0.5) : plot.left() + slot * (i + 0.5);
            // A day with nothing on it still gets a bar: a hairline on the
            // baseline, so the week reads as seven days and not five.
            const qreal height = peak > 0 ? plot.height() * (qreal(day.second) / qreal(peak)) : 0;
            const QRectF bar(centre - barWidth / 2, plot.bottom() - qMax<qreal>(height, 2),
                             barWidth, qMax<qreal>(height, 2));
            painter.setPen(Qt::NoPen);
            painter.setBrush(date == today ? kLime : kTeal);
            QPainterPath path;
            path.addRoundedRect(bar, 6, 6);
            painter.drawPath(path);
            painter.setFont(face(10));
            painter.setPen(kMutedText);
            if (day.second > 0)
                painter.drawText(QRectF(centre - slot / 2, bar.top() - valueHeight, slot, valueHeight),
                                 Qt::AlignCenter,
                                 dawak::shared::groupedNumber(day.second / 100));
            painter.drawText(QRectF(centre - slot / 2, plot.bottom() + 2, slot, labelHeight),
                             Qt::AlignCenter, QString::number(date.day()));
        }
    }

    void paintBest(QPainter &painter, const QRectF &body, bool rtl)
    {
        int peak = 0;
        for (const QPair<QString, int> &item : m_best)
            peak = qMax(peak, item.second);
        const int count = m_best.size();
        const qreal rowHeight = body.height() / qMax(1, count);
        for (int i = 0; i < count; ++i) {
            const QPair<QString, int> &item = m_best.at(i);
            const qreal top = body.top() + rowHeight * i;
            painter.setFont(face(11));
            painter.setPen(kInkDeep);
            const QString name =
                painter.fontMetrics().elidedText(item.first, Qt::ElideRight,
                                                 int(body.width() - 48));
            painter.drawText(QRectF(body.left(), top, body.width(), 15),
                             (rtl ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, name);
            painter.setPen(kMutedText);
            painter.drawText(QRectF(body.left(), top, body.width(), 15),
                             (rtl ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter,
                             dawak::shared::groupedNumber(item.second));
            const QRectF track(body.left(), top + 17, body.width(), 7);
            painter.setPen(Qt::NoPen);
            painter.setBrush(kHair);
            painter.drawRoundedRect(track, 3.5, 3.5);
            const qreal width = peak > 0 ? track.width() * (qreal(item.second) / qreal(peak)) : 0;
            QRectF fill = track;
            fill.setWidth(qMax<qreal>(width, 7));
            if (rtl)
                fill.moveRight(track.right());
            painter.setBrush(kTeal);
            painter.drawRoundedRect(fill, 3.5, 3.5);
        }
    }

    Kind m_kind;
    QString m_title;
    QVector<QPair<QString, int>> m_days;
    QVector<QPair<QString, int>> m_best;
    bool m_hasData = false;
    bool m_unavailable = false;
};

} // namespace preview

QWidget *buildDashboardPreview(const QString &dataDir, const Handshake &handshake)
{
    using namespace preview;
    // --- the main column ---------------------------------------------------
    auto *main = new QWidget;
    auto *mainLayout = new QVBoxLayout;
    // The same inset the other pages carry. Full bleed, the third figure card
    // ended on the window's last pixel and read as a card that had been cut.
    mainLayout->setContentsMargins(18, 14, 18, 14);
    mainLayout->setSpacing(14);
    main->setLayout(mainLayout);

    // the three figures
    auto *figures = new QHBoxLayout;
    figures->setSpacing(14);
    QLabel *salesValue = nullptr;
    QLabel *salesNote = nullptr;
    QLabel *productsValue = nullptr;
    QLabel *productsNote = nullptr;
    QLabel *customersValue = nullptr;
    QLabel *customersNote = nullptr;
    auto figure = [&](const QString &label, const QString &value, QLabel **valueOut,
                      const QString &note, QLabel **noteOut) {
        auto *box = card();
        auto *boxLayout = new QVBoxLayout;
        boxLayout->setContentsMargins(14, 12, 14, 12);
        boxLayout->setSpacing(2);
        box->setLayout(boxLayout);
        boxLayout->addWidget(text(label, face(12), kMutedText), 0);
        // The figure sits on the reading edge of its card in both languages.
        auto *valueLabel = text(value, face(22, QFont::DemiBold, true), kInkDeep,
                                (g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft)
                                    | Qt::AlignVCenter);
        boxLayout->addWidget(valueLabel, 0);
        auto *noteLabel = text(note, face(11), kMutedText);
        boxLayout->addWidget(noteLabel, 0);
        *valueOut = valueLabel;
        *noteOut = noteLabel;
        return box;
    };
    figures->addWidget(figure(S("مبيعات اليوم", "Today's sales"), QStringLiteral("—"), &salesValue,
                              S("تُقرأ من قاعدة البيانات", "read from the database"), &salesNote), 1);
    figures->addWidget(figure(S("الأدوية", "Products"), QStringLiteral("—"), &productsValue,
                              S("في كتالوج الأدوية", "in the medicine catalogue"), &productsNote), 1);
    figures->addWidget(figure(S("العملاء", "Customers"), QStringLiteral("—"), &customersValue,
                              S("في سجل العملاء", "in the customer book"), &customersNote), 1);
    mainLayout->addLayout(figures, 0);

    // recent sales, the table
    auto *table = card();
    auto *tableLayout = new QVBoxLayout;
    tableLayout->setContentsMargins(16, 12, 16, 12);
    tableLayout->setSpacing(8);
    table->setLayout(tableLayout);
    auto *tableHead = new QWidget;
    auto *tableHeadLayout = new QHBoxLayout;
    tableHeadLayout->setContentsMargins(0, 0, 0, 0);
    tableHead->setLayout(tableHeadLayout);
    tableHeadLayout->addWidget(text(S("أحدث المبيعات", "Recent sales"), face(15, QFont::DemiBold, true), kInkDeep), 0);
    tableHeadLayout->addSpacing(8);
    // No period tag beside the title: the list is the newest documents the
    // program holds, and each row says when it happened - a time for today, a
    // date for anything older. A tag saying "today" was a claim the list did
    // not keep.
    tableHeadLayout->addStretch(1);
    tableLayout->addWidget(tableHead, 0);

    auto *columnHead = new QWidget;
    columnHead->setFixedHeight(28);
    columnHead->setStyleSheet(QStringLiteral("background: %1; border-radius: 8px;").arg(kHead.name()));
    auto *columnHeadLayout = new QHBoxLayout;
    columnHeadLayout->setContentsMargins(12, 0, 12, 0);
    columnHeadLayout->setSpacing(10);
    columnHead->setLayout(columnHeadLayout);
    auto column = [&](const QString &label, int width, Qt::Alignment align) {
        auto *cell = text(label, face(11, QFont::Medium, false, true), kMutedText, align);
        if (width > 0)
            cell->setFixedWidth(width);
        columnHeadLayout->addWidget(cell, width > 0 ? 0 : 1);
    };
    column(S("فاتورة", "Sale"), 64, Qt::AlignLeft | Qt::AlignVCenter);
    column(S("الوقت", "Time"), 88, Qt::AlignLeft | Qt::AlignVCenter);
    column(S("التفاصيل", "Details"), 0, Qt::AlignLeft | Qt::AlignVCenter);
    column(S("الإجمالي", "Total"), 104, Qt::AlignRight | Qt::AlignVCenter);
    column(S("الحالة", "Status"), 74, Qt::AlignRight | Qt::AlignVCenter);
    tableLayout->addWidget(columnHead, 0);

    auto *rowsArea = new QScrollArea;
    rowsArea->setWidgetResizable(true);
    rowsArea->setFrameShape(QFrame::NoFrame);
    rowsArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rowsArea->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    auto *rowsBody = new QWidget;
    rowsBody->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *rowsLayout = new QVBoxLayout;
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->setSpacing(0);
    rowsBody->setLayout(rowsLayout);
    rowsArea->setWidget(rowsBody);
    tableLayout->addWidget(rowsArea, 1);
    // The table card is the height of the rows it holds, not the height of the
    // page: a card stretched past its last row leaves a band of white under it
    // that reads as rows that failed to load.
    mainLayout->addWidget(table, 0);

    // the rail, folded under the column
    auto *rail = new QHBoxLayout;
    rail->setSpacing(14);
    auto railCard = [&](const QString &title) {
        auto *box = card();
        auto *boxLayout = new QVBoxLayout;
        boxLayout->setContentsMargins(14, 12, 14, 12);
        boxLayout->setSpacing(6);
        box->setLayout(boxLayout);
        boxLayout->addWidget(text(title, face(15, QFont::DemiBold, true), kInkDeep), 0);
        return qMakePair(box, boxLayout);
    };
    auto inventoryCard = railCard(S("المخزون", "Inventory"));
    auto *inventoryNumbers = new QHBoxLayout;
    inventoryNumbers->setSpacing(18);
    auto miniFigure = [&](const QString &label, QLabel **out) {
        auto *holder = new QWidget;
        auto *holderLayout = new QVBoxLayout;
        holderLayout->setContentsMargins(0, 0, 0, 0);
        holderLayout->setSpacing(0);
        holder->setLayout(holderLayout);
        auto *value = text(QStringLiteral("—"), face(17, QFont::DemiBold, true), kInkDeep,
                           (g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft)
                               | Qt::AlignVCenter);
        holderLayout->addWidget(value, 0);
        holderLayout->addWidget(text(label, face(11), kMutedText), 0);
        *out = value;
        return holder;
    };
    QLabel *trackedValue = nullptr;
    QLabel *untrackedValue = nullptr;
    inventoryNumbers->addWidget(miniFigure(S("محسوب", "counted"), &trackedValue), 0);
    inventoryNumbers->addWidget(miniFigure(S("غير محسوب", "not counted"), &untrackedValue), 0);
    inventoryNumbers->addStretch(1);
    inventoryCard.second->addLayout(inventoryNumbers);
    inventoryCard.second->addStretch(1);
    rail->addWidget(inventoryCard.first, 1);

    auto alertsCard = railCard(S("التنبيهات", "Alerts"));
    // Three states, three rows, always drawn: a card that is empty when nothing
    // is wrong cannot be told apart from a card that failed to load.
    auto *alertsColumn = new QVBoxLayout;
    alertsColumn->setSpacing(6);
    alertsCard.second->addLayout(alertsColumn);
    alertsCard.second->addStretch(1);
    rail->addWidget(alertsCard.first, 1);

    auto systemCard = railCard(S("النظام", "System"));
    auto *systemGrid = new QGridLayout;
    systemGrid->setHorizontalSpacing(10);
    systemGrid->setVerticalSpacing(2);
    auto systemRow = [&](int row, const QString &name, const QString &value) -> QLabel * {
        systemGrid->addWidget(text(name, face(11), kMutedText), row, 0);
        auto *valueLabel = text(value, face(11, QFont::Medium, false, true), kInkDeep);
        systemGrid->addWidget(valueLabel, row, 1);
        return valueLabel;
    };
    systemRow(0, S("الإصدار", "Version"),
              QString::fromStdString(dawak::domain::version_string()));
    systemRow(1, S("Qt", "Qt"), QString::fromLatin1(qVersion()));
    g_serviceStateLabel = systemRow(2, S("الخدمة", "Service"),
                                    handshake.ok ? S("متصلة", "connected")
                                                 : S("غير متصلة", "not connected"));
    systemCard.second->addLayout(systemGrid);
    systemCard.second->addStretch(1);
    rail->addWidget(systemCard.first, 1);

    // What is owed, and what cannot be said. Who owes the shop and whom the
    // shop owes is the second question at nine in the morning. This program
    // records every sale paid in full at the counter, and it records no
    // payment to a supplier at all: the customer side is a fact, the supplier
    // side is not known. The card says both, because a figure here that was
    // really the total of everything ever bought would be a debt the shop does
    // not have.
    auto owedCard = railCard(S("المستحق", "Owed"));
    auto *owedGrid = new QGridLayout;
    owedGrid->setHorizontalSpacing(10);
    owedGrid->setVerticalSpacing(2);
    auto owedRow = [&](int row, const QString &name, const QString &value) -> QLabel * {
        owedGrid->addWidget(text(name, face(11), kMutedText), row, 0);
        auto *valueLabel = text(value, face(11, QFont::Medium, false, true), kInkDeep);
        owedGrid->addWidget(valueLabel, row, 1);
        return valueLabel;
    };
    QLabel *supplierOwedValue = owedRow(0, S("للموردين", "to suppliers"), QStringLiteral("—"));
    QLabel *customerOwedValue = owedRow(1, S("على العملاء", "by customers"), QStringLiteral("—"));
    owedCard.second->addLayout(owedGrid);
    auto *owedNote = text(QString(), face(10), kMutedText);
    owedNote->setWordWrap(true);
    owedCard.second->addWidget(owedNote, 0);
    owedCard.second->addStretch(1);
    rail->addWidget(owedCard.first, 1);
    mainLayout->addLayout(rail, 0);
    // The two figures under the cards: the week day by day, and what sold most.
    // Both read the same service answer, so they cannot disagree about which
    // days they cover.
    auto *charts = new QHBoxLayout;
    charts->setSpacing(14);
    auto *daysCard = new ChartCard(ChartCard::Days, S("المبيعات بالأيام", "Sales by day"));
    auto *bestCard = new ChartCard(ChartCard::Best, S("الأكثر بيعًا", "Best sellers"));
    charts->addWidget(daysCard, 1);
    charts->addWidget(bestCard, 1);
    mainLayout->addLayout(charts, 0);
    // Whatever height is left over is canvas, not card.
    mainLayout->addStretch(1);

    // --- what the page shows, read from the service -------------------------
    auto refresh = [dataDir, handshake, salesValue, salesNote, productsValue, productsNote,
                    customersValue, customersNote, rowsLayout, rowsArea, trackedValue,
                    untrackedValue, alertsColumn, daysCard, bestCard, supplierOwedValue,
                    customerOwedValue, owedNote]() {
        while (QLayoutItem *item = rowsLayout->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        while (QLayoutItem *item = alertsColumn->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        const bool english = g_lang != Lang::Arabic;

        int catalogueSize = 0;
        QString catalogueError;
        QVector<CatalogueRow> unused;
        const bool catalogueOk =
            handshake.ok && searchCatalogue(dataDir, QString(), 1, &unused, &catalogueSize,
                                            &catalogueError);
        productsValue->setText(catalogueOk ? dawak::shared::groupedNumber(catalogueSize)
                                           : QStringLiteral("—"));
        productsNote->setText(catalogueOk ? S("في كتالوج الأدوية", "in the medicine catalogue")
                                          : S("الكتالوج غير متاح", "catalogue unavailable"));

        {
            QJsonObject extra;
            extra.insert(QStringLiteral("query"), QString());
            extra.insert(QStringLiteral("limit"), 500);
            QJsonObject reply;
            QString error;
            if (!handshake.ok
                || !serviceCall(dataDir, QStringLiteral("customer_find"), extra, &reply, &error)) {
                customersValue->setText(QStringLiteral("—"));
                customersNote->setText(S("العملاء غير متاحين", "customers unavailable"));
            } else {
                const int recorded = reply.value(QStringLiteral("customers")).toArray().size();
                customersValue->setText(recorded >= 500 ? QStringLiteral("500+")
                                                        : dawak::shared::groupedNumber(recorded));
                customersNote->setText(recorded == 0 ? S("لا يوجد عميل مسجل", "no customer recorded")
                                                     : S("في سجل العملاء", "in the customer book"));
            }
        }

        {
            QJsonObject supplierReply;
            QJsonObject creditReply;
            QString supplierError;
            QString creditError;
            const bool suppliersOk =
                handshake.ok
                && serviceCall(dataDir, QStringLiteral("supplier_balances"), QJsonObject(),
                               &supplierReply, &supplierError);
            const bool creditOk =
                handshake.ok
                && serviceCall(dataDir, QStringLiteral("customer_credit_list"), QJsonObject(),
                               &creditReply, &creditError);
            const int supplierCount =
                suppliersOk ? supplierReply.value(QStringLiteral("suppliers")).toArray().size() : 0;
            const int customerCount =
                creditOk ? creditReply.value(QStringLiteral("customers")).toArray().size() : 0;
            supplierOwedValue->setText(
                suppliersOk ? (supplierCount == 0
                                   ? S("لا شيء", "nothing")
                                   : moneyText(supplierReply.value(QStringLiteral("total_piasters"))
                                                   .toInt())
                                         + currencyWord())
                            : QStringLiteral("—"));
            customerOwedValue->setText(
                creditOk ? (customerCount == 0
                                ? S("لا شيء", "nothing")
                                : moneyText(creditReply.value(QStringLiteral("total_piasters"))
                                                .toInt())
                                      + currencyWord())
                         : QStringLiteral("—"));
            if (!suppliersOk || !creditOk)
                owedNote->setText(S("لم تُقرأ إحدى الدفاتر، فالمجموع ناقص.",
                                    "One of the books could not be read, so the total is incomplete."));
            else if (supplierCount == 0 && customerCount == 0)
                owedNote->setText(S("لا شيء مستحق لأي مورد ولا على أي عميل.",
                                    "Nothing is owed to a supplier or by a customer."));
            else
                owedNote->setText(
                    S("مجموع الأرصدة المفتوحة: ما على الموردين بعد المرتجعات والدفعات، وما تبقّى على العملاء.",
                      "The total of the open balances: what is owed to suppliers after returns "
                      "and payments, and what is left on customer accounts."));
        }

        QJsonObject stockReply;
        QString stockError;
        if (serviceCall(dataDir, QStringLiteral("stock_summary"), QJsonObject(), &stockReply,
                        &stockError)) {
            const QJsonObject stock = stockReply.value(QStringLiteral("summary")).toObject();
            trackedValue->setText(dawak::shared::groupedNumber(
                stock.value(QStringLiteral("tracked_medicines")).toInt()));
            untrackedValue->setText(dawak::shared::groupedNumber(
                stock.value(QStringLiteral("untracked_medicines")).toInt()));
            const int expired = stock.value(QStringLiteral("expired_units")).toInt();
            const int expiring = stock.value(QStringLiteral("expiring_lots")).toInt();
            const int outOfStock = stock.value(QStringLiteral("out_of_stock")).toInt();
            // One row per state, in the order of how much it matters at the
            // counter: what has gone off, what is about to, and what cannot be
            // sold at all. A state with nothing in it still gets its row, with
            // a zero, so the card is never an empty box that could equally be a
            // card that failed to load.
            auto alertRow = [&](int count, const char *ar, const char *en, const QColor &background,
                                const QColor &colour) {
                auto *row = new QWidget;
                auto *rowLayout = new QHBoxLayout;
                rowLayout->setContentsMargins(0, 0, 0, 0);
                rowLayout->setSpacing(8);
                row->setLayout(rowLayout);
                rowLayout->addWidget(text(S(ar, en), face(12), kMutedText), 1);
                rowLayout->addWidget(pill(dawak::shared::groupedNumber(count), background, colour,
                                          face(11, QFont::Medium, false, true)),
                                     0);
                alertsColumn->addWidget(row, 0);
            };
            alertRow(expired, "منتهي الصلاحية", "Expired", kPalePink, kRedText);
            alertRow(expiring, "ينتهي خلال 90 يومًا", "Expiring within 90 days", kPaleYellow,
                     kAmberText);
            alertRow(outOfStock, "نفد المخزون", "Out of stock", kMint, kGreenText);
        } else {
            trackedValue->setText(QStringLiteral("—"));
            untrackedValue->setText(QStringLiteral("—"));
            // The sentence wraps inside the card: unwrapped it ran out of card
            // and stopped at "servic".
            auto *offlineLine = text(S("لا يمكن قراءة المخزون بدون الخدمة",
                                       "Stock cannot be read without the service"),
                                     face(12), kMutedText);
            offlineLine->setWordWrap(true);
            alertsColumn->addWidget(offlineLine, 0);
        }

        {
            QJsonObject chartReply;
            QString chartError;
            if (!handshake.ok
                || !serviceCall(dataDir, QStringLiteral("overview_charts"), QJsonObject(),
                                &chartReply, &chartError)) {
                daysCard->setEmpty(true);
                bestCard->setEmpty(true);
            } else {
                QVector<QPair<QString, int>> days;
                for (const QJsonValue &value : chartReply.value(QStringLiteral("days")).toArray()) {
                    const QJsonObject point = value.toObject();
                    days.append(qMakePair(point.value(QStringLiteral("day")).toString(),
                                          point.value(QStringLiteral("total_piasters")).toInt()));
                }
                daysCard->setDays(days);
                QVector<QPair<QString, int>> best;
                for (const QJsonValue &value : chartReply.value(QStringLiteral("best")).toArray()) {
                    const QJsonObject item = value.toObject();
                    // The row is named in the window's language, and falls back
                    // to the other name rather than to an empty bar.
                    QString name = english ? item.value(QStringLiteral("name_en")).toString()
                                           : item.value(QStringLiteral("name_ar")).toString();
                    if (name.isEmpty())
                        name = english ? item.value(QStringLiteral("name_ar")).toString()
                                       : item.value(QStringLiteral("name_en")).toString();
                    best.append(qMakePair(name, item.value(QStringLiteral("quantity")).toInt()));
                }
                bestCard->setBest(best);
            }
        }

        SaleSummary summary;
        if (!readSaleSummary(dataDir, &summary)) {
            salesValue->setText(QStringLiteral("—"));
            salesNote->setText(S("المبيعات غير متاحة", "sales unavailable"));
            rowsLayout->addWidget(text(S("لا يمكن قراءة المبيعات بدون الخدمة.", "Sales cannot be read without the service."),
                                       face(12), kMutedText, Qt::AlignCenter));
            return;
        }
        salesValue->setText(moneyText(summary.totalPiasters) + currencyWord());
        // Yesterday, beside today: the morning question is what came in, and
        // today is empty at nine o'clock. Read from the same summary call the
        // page already trusts, for the day before.
        SaleSummary yesterday;
        const bool yesterdayOk =
            readSaleSummary(dataDir, &yesterday,
                            QDate::currentDate().addDays(-1).toString(Qt::ISODate));
        const QString yesterdayText =
            !yesterdayOk
                ? S("أمس غير متاح", "yesterday unavailable")
                : (yesterday.saleCount == 0
                       ? S("أمس لا شيء", "nothing yesterday")
                       : S("أمس %1 ج.م", "yesterday %1 EGP").arg(moneyText(yesterday.totalPiasters)));
        salesNote->setText(
            (summary.saleCount == 0
                 ? S("لا توجد مبيعات مسجّلة اليوم", "no sales recorded today")
                 : dawak::shared::salesToday(english, summary.saleCount))
            + S(" · ", " · ") + yesterdayText);
        if (summary.recent.isEmpty()) {
            rowsLayout->addWidget(text(S("لا توجد مبيعات بعد.", "There are no sales yet."), face(12), kMutedText,
                                       Qt::AlignCenter));
            rowsLayout->addStretch(1);
            rowsArea->setFixedHeight(96);
            return;
        }
        int rowsShown = 0;
        for (const SaleRow &row : summary.recent) {
            const bool isVoid = row.kind == QLatin1String("void");
            const bool isReturn = row.kind == QLatin1String("return");
            auto *line = new QWidget;
            line->setFixedHeight(30);
            line->setStyleSheet(QStringLiteral("background: transparent;"
                                               " border-bottom: 1px solid %1;")
                                    .arg(kHair.name()));
            auto *lineLayout = new QHBoxLayout;
            lineLayout->setContentsMargins(12, 0, 12, 0);
            lineLayout->setSpacing(10);
            line->setLayout(lineLayout);
            const QString number = isVoid ? QStringLiteral("void #%1").arg(row.number)
                                          : isReturn ? QStringLiteral("return #%1").arg(row.number)
                                                     : QStringLiteral("#%1").arg(row.number);
            auto *numberCell = text(number, face(12, QFont::Medium, false, true), kInkDeep);
            numberCell->setFixedWidth(64);
            lineLayout->addWidget(numberCell, 0);
            // A time for today, a date for anything older: a bare 21:28 on a
            // row that happened yesterday is a time nobody can place.
            const QDateTime whenAt = QDateTime::fromString(row.postedAt, Qt::ISODate);
            const QString when =
                whenAt.date() == QDate::currentDate()
                    ? whenAt.toString(QStringLiteral("HH:mm"))
                    : dateText(whenAt.date().toString(Qt::ISODate));
            auto *whenCell = text(when, face(12), kMutedText);
            whenCell->setFixedWidth(88);
            lineLayout->addWidget(whenCell, 0);
            QString details;
            if (isVoid)
                details = QStringLiteral("reverses the stock movement of sale #%1").arg(row.number);
            else if (isReturn)
                details = dawak::shared::unitsReturnedFromSale(english, row.unitCount, row.number);
            else
                details = dawak::shared::linesAndUnits(english, row.lineCount, row.unitCount);
            lineLayout->addWidget(text(details, face(12), kMutedText), 1);
            auto *totalCell = text(moneyText(qAbs(row.totalPiasters)) + currencyWord(),
                                   face(12, QFont::Medium, false, true), kInkDeep,
                                   Qt::AlignRight | Qt::AlignVCenter);
            totalCell->setFixedWidth(104);
            lineLayout->addWidget(totalCell, 0);
            auto *statusCell = new QWidget;
            auto *statusLayout = new QHBoxLayout;
            statusLayout->setContentsMargins(0, 0, 0, 0);
            statusLayout->setSpacing(0);
            statusCell->setFixedWidth(74);
            statusCell->setLayout(statusLayout);
            statusLayout->addStretch(1);
            if (isVoid)
                statusLayout->addWidget(pill(S("ملغاة", "voided"), kPalePink, kRedText, face(11, QFont::Medium, false, true)), 0);
            else if (isReturn)
                statusLayout->addWidget(pill(S("مرتجعة", "returned"), kPaleYellow, kAmberText, face(11, QFont::Medium, false, true)), 0);
            else
                statusLayout->addWidget(pill(S("مدفوعة", "paid"), kMint, kGreenText, face(11, QFont::Medium, false, true)), 0);
            lineLayout->addWidget(statusCell, 0);
            rowsLayout->addWidget(line);
            ++rowsShown;
        }
        rowsLayout->addStretch(1);
        // Three whole rows is what the page has room for now that the two charts
        // sit under the cards: ten rows pushed them off the bottom of a
        // 768-tall screen, and a figure nobody can see is not on the page. Three
        // and not four, because four left a sliver of the next row under the
        // card's edge that read as a list that had been cut.
        rowsArea->setFixedHeight(qMin(rowsShown, 3) * 30);
    };
    refresh();
    g_refreshDashboard = refresh;
    return main;
}

QWidget *buildDashboard(const QFont &heading, const QFont &cardFont, const QFont &body,
                        const QFont &small, const QString &dataDir, const Handshake &handshake)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 2, 18, 2);
    layout->setSpacing(4);
    page->setLayout(layout);

    int catalogueSize = 0;
    QString catalogueError;
    QVector<CatalogueRow> unused;
    const bool catalogueOk = handshake.ok && searchCatalogue(dataDir, QString(), 1, &unused,
                                                             &catalogueSize, &catalogueError);

    QLabel *todayValue = nullptr;
    QLabel *todayNote = nullptr;
    QLabel *productsValue = nullptr;
    QLabel *productsNote = nullptr;
    QLabel *customersValue = nullptr;
    QLabel *customersNote = nullptr;
    auto *cards = new QHBoxLayout;
    cards->setSpacing(12);
    cards->addWidget(makeCard(cardFont, small, S("مبيعات اليوم", "Today's sales"),
                              QStringLiteral("—"), S("تُقرأ من قاعدة البيانات", "read from the database"),
                              kCardBlue, &todayValue, &todayNote));
    cards->addWidget(makeCard(cardFont, small, S("إجمالي الأصناف", "Total products"),
                              catalogueOk ? dawak::shared::groupedNumber(catalogueSize)
                                          : QStringLiteral("—"),
                              catalogueOk ? S("من كتالوج الأدوية", "from the medicine catalogue")
                                          : S("الكتالوج غير متاح", "catalogue unavailable"),
                              kCardGreen, &productsValue, &productsNote));
    cards->addWidget(makeCard(cardFont, small, S("العملاء", "Customers"), QStringLiteral("—"),
                              S("يُقرأ من قاعدة البيانات", "read from the database"),
                              kCardOrange, &customersValue, &customersNote));
    cards->addWidget(makeCard(cardFont, small, S("التوصيل", "Deliveries"), QStringLiteral("—"),
                              S("غير مبني بعد", "not built yet"),
                              kCardPurple));
    layout->addLayout(cards);

    QLabel *overviewBody = nullptr;
    QLabel *inventoryBody = nullptr;
    auto *middle = new QHBoxLayout;
    middle->setSpacing(12);
    auto *overviewPanel = makePanel(heading, body, S("نظرة على المبيعات", "Sales overview"),
                                    QString(), &overviewBody);
    middle->addWidget(overviewPanel, 2);
    // The inventory and the alerts panels are both filled from one reply, in
    // refresh() below, and nowhere else. They disagreed once because each had
    // its own way of asking, and two panels on one screen showing one database
    // two different numbers is worse than either number being wrong.
    auto *inventoryPanel = makePanel(heading, body, S("حالة المخزون", "Inventory status"),
                                S("يُقرأ من قاعدة البيانات", "read from the database"),
                                &inventoryBody);
    middle->addWidget(inventoryPanel, 1);
    layout->addLayout(middle, 0);

    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(12);

    auto *systemInfo = new QWidget;
    styleBox(systemInfo, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                                  .arg(kPanel.name(), kRule.name()));
    auto *infoLayout = new QVBoxLayout;
    infoLayout->setContentsMargins(16, 6, 16, 6);
    infoLayout->setSpacing(0);
    systemInfo->setLayout(infoLayout);
    infoLayout->addWidget(makeLabel(S("معلومات النظام", "System info"), heading, kInk,
                                    Qt::AlignCenter));
    // Two columns, so six facts take three rows and the panel stays short.
    auto *infoGrid = new QGridLayout;
    infoGrid->setHorizontalSpacing(20);
    infoGrid->setVerticalSpacing(0);
    auto addInfo = [&](int row, int column, const QString &name, const QString &value) {
        auto *line = new QHBoxLayout;
        line->setSpacing(8);
        // The pair is centred as one unit, the way every other line on this
        // page is: the name stays muted and the fact stays in ink, and the two
        // sit together in the middle of their column instead of at its edges.
        line->addStretch(1);
        line->addWidget(makeLabel(name, small, kMuted), 0);
        line->addWidget(makeLabel(value, body, kInk), 0);
        line->addStretch(1);
        infoGrid->addLayout(line, row, column);
    };
    addInfo(0, 0, S("الإصدار", "Version"),
            QString::fromStdString(dawak::domain::version_string()));
    addInfo(0, 1, QStringLiteral("Qt"), QString::fromLatin1(qVersion()));
    // The product first, the adjective after it: "SQLite محلية", not the
    // other way round, and the isolate keeps the Latin run at the left of the
    // Arabic value where the product name belongs.
    addInfo(1, 0, S("قاعدة البيانات", "Database"),
            ltrIsolate(S("SQLite محلية", "SQLite (local)")));
    addInfo(1, 1, S("نظام التشغيل", "Operating system"), QSysInfo::prettyProductName());
    addInfo(2, 0, S("الخدمة", "Service"),
            handshake.ok ? S("متصلة", "connected") : S("غير متصلة", "not connected"));
    infoLayout->addLayout(infoGrid);
    infoLayout->addStretch(1);
    bottom->addWidget(systemInfo, 1);

    // Alerts used to say they needed stock and dates. They have both now, so
    // this panel carries what the shelf is actually saying: what has gone off,
    // what is close to it, and what has run out.
    QLabel *alertsBody = nullptr;
    auto *alertsPanel = makePanel(heading, body, S("التنبيهات", "Alerts"), QString(), &alertsBody);
    bottom->addWidget(alertsPanel, 1);
    layout->addLayout(bottom, 0);

    // Recent sales: a real list once there are sales, and a sentence when there
    // are none. Rebuilt from the service on every refresh.
    auto *recentPanel = new QWidget;
    styleBox(recentPanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                                    .arg(kPanel.name(), kRule.name()));
    auto *recentLayout = new QVBoxLayout;
    // Six pixels above and below rather than eight, and two between the
    // caption, the rule, the headings and the list: the four pixels that gave
    // the list its second row at 1024x768 in Arabic.
    recentLayout->setContentsMargins(16, 6, 16, 6);
    recentLayout->setSpacing(2);
    recentPanel->setLayout(recentLayout);
    // The caption centres like every other caption on the page. It used to
    // carry an "and N more in today's log" count at the far end, because the
    // list stopped at two rows; the list no longer stops, so there is nothing
    // to count and nothing is left out.
    auto *recentHeadRow = new QWidget;
    auto *recentHeadRowLayout = new QHBoxLayout;
    recentHeadRowLayout->setContentsMargins(0, 0, 0, 0);
    recentHeadRowLayout->setSpacing(8);
    recentHeadRow->setLayout(recentHeadRowLayout);
    // The caption and the column headings are one line each and never take
    // height from the list: left free, they grew to 42px apiece in a squeezed
    // panel and stole the rows the list was there to show.
    recentHeadRow->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    recentHeadRowLayout->addStretch(1);
    recentHeadRowLayout->addWidget(
        makeLabel(S("أحدث المبيعات", "Recent sales"), heading, kInk, Qt::AlignCenter), 0);
    recentHeadRowLayout->addStretch(1);
    recentLayout->addWidget(recentHeadRow);
    auto *recentRule = new QFrame;
    recentRule->setFrameShape(QFrame::HLine);
    recentRule->setStyleSheet(QStringLiteral("color: %1;").arg(kRule.name()));
    recentLayout->addWidget(recentRule);
    // A row of figures with no names above it has to be read by inference, so
    // the list carries its own headings, in the same widths as its rows.
    auto *recentHead = new QWidget;
    auto *headLayout = new QHBoxLayout;
    headLayout->setContentsMargins(0, 0, 0, 0);
    headLayout->setSpacing(14);
    recentHead->setLayout(headLayout);
    recentHead->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto headLabel = [small](const QString &text, Qt::Alignment align, int width) {
        auto *label = makeLabel(text, small, kMuted, align);
        if (width > 0)
            label->setFixedWidth(width);
        return label;
    };
    headLayout->addWidget(headLabel(S("الفاتورة", "Sale"), Qt::AlignCenter, 84), 0);
    headLayout->addWidget(headLabel(S("الوقت", "Time"), Qt::AlignCenter, 56), 0);
    headLayout->addWidget(headLabel(S("التفاصيل", "Details"), Qt::AlignCenter, 0), 1);
    headLayout->addWidget(headLabel(S("الإجمالي", "Total"), Qt::AlignCenter, 150), 0);
    recentHead->setVisible(false);
    recentLayout->addWidget(recentHead);
    // The day's list is the one flexible element on this page. It takes what
    // is left after the cards and the panels, and scrolls inside its own frame
    // when the day runs past it, so the page itself always fits a 1024x768
    // screen and no sale is dropped to make it fit.
    auto *recentScroll = new QScrollArea;
    recentScroll->setWidgetResizable(true);
    recentScroll->setFrameShape(QFrame::NoFrame);
    recentScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    recentScroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; }"));
    auto *recentBody = new QWidget;
    auto *recentRows = new QVBoxLayout;
    recentRows->setContentsMargins(0, 0, 0, 0);
    recentRows->setSpacing(2);
    recentBody->setLayout(recentRows);
    // The list keeps its own height inside the scroll area, which is what makes
    // the area scroll: a day with forty sales asks for room for forty rows
    // inside the frame, and the frame stays the height the page left it. The
    // frame's floor is one row, set by SnapListToRows once a row exists: a floor
    // of two rows here made the panel taller than the page could give it, so the
    // page squeezed the panel and its bottom border fell off the screen.
    recentScroll->setWidget(recentBody);
    recentLayout->addWidget(recentScroll, 1);
    layout->addWidget(recentPanel, 1);
    auto *snapRows = new SnapListToRows(recentPanel, recentScroll, recentRows);
    recentPanel->installEventFilter(snapRows);

    auto refresh = [dataDir, todayValue, todayNote, overviewBody, inventoryBody, alertsBody,
                    recentRows, recentHead, snapRows, body, small, handshake, customersValue,
                    customersNote]() {
        while (QLayoutItem *item = recentRows->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        recentHead->setVisible(false);

        // The customers card counts the book the customers screen shows. It asks
        // the same command that screen asks, so the card and the list behind it
        // cannot drift apart. Five hundred is more people than one pharmacy's
        // book holds; past that the card says 500+ rather than a wrong figure.
        {
            QJsonObject extra;
            extra.insert(QStringLiteral("query"), QString());
            extra.insert(QStringLiteral("limit"), 500);
            QJsonObject reply;
            QString error;
            if (!handshake.ok
                || !serviceCall(dataDir, QStringLiteral("customer_find"), extra, &reply, &error)) {
                customersValue->setText(QStringLiteral("—"));
                customersNote->setText(S("العملاء غير متاحين", "customers unavailable"));
            } else {
                const int recorded = reply.value(QStringLiteral("customers")).toArray().size();
                customersValue->setText(recorded >= 500
                                            ? QStringLiteral("500+")
                                            : dawak::shared::groupedNumber(recorded));
                customersNote->setText(recorded == 0
                                           ? S("لم يُسجَّل أي عميل", "no customer recorded")
                                           : S("مسجّلون في دفتر العملاء",
                                               "recorded in the customer book"));
            }
        }
        SaleSummary summary;
        if (!readSaleSummary(dataDir, &summary)) {
            // A window that cannot reach the database does not know the day's
            // takings, and a zero would be a claim it cannot make.
            todayValue->setText(QStringLiteral("—"));
            todayNote->setText(S("المبيعات غير متاحة", "sales unavailable"));
            overviewBody->setText(S("لا تُقرأ المبيعات بدون الخدمة.", "Sales cannot be read without the service."));
            recentRows->addWidget(makeLabel(S("لا تُقرأ المبيعات بدون الخدمة.",
                                              "Sales cannot be read without the service."),
                                            body, kMuted, Qt::AlignCenter));
            QTimer::singleShot(0, snapRows, [snapRows]() { snapRows->snap(); });
            return;
        }
        // Today's figure is the day's takings: what was taken minus what was
        // given back. When something was voided the card says so, and the
        // overview spells out both halves so the net can be checked by hand.
        todayValue->setText(moneyText(summary.totalPiasters) + currencyWord());
        if (summary.saleCount == 0) {
            todayNote->setText(S("لا توجد مبيعات مسجّلة اليوم", "no sales recorded today"));
            overviewBody->setText(S("لا توجد مبيعات مسجّلة، ولا يُرسم رسم بياني بلا بيانات.",
                                    "No sales recorded, and no chart is drawn without data."));
        } else {
            // One sale is "1 sale", not "1 sales": a dashboard that cannot
            // count to two in words reads as machine output. The words are in
            // dawak/shared/counts.h, where the test reads the same ones.
            const bool english = g_lang != Lang::Arabic;
            QString countText = dawak::shared::salesToday(english, summary.saleCount);
            if (summary.voidCount > 0)
                countText += S("، و", ", ")
                             + dawak::shared::voidedCount(english, summary.voidCount);
            if (summary.returnCount > 0)
                countText += S("، و", ", ")
                             + dawak::shared::returnedCount(english, summary.returnCount);
            todayNote->setText(countText);
            QString overview =
                S("%1 بإجمالي %2 ج.م، و%3.", "%1 totalling %2 EGP, %3.")
                    .arg(countText)
                    .arg(moneyText(summary.grossPiasters))
                    .arg(dawak::shared::unitsPhrase(english, summary.unitCount));
            if (summary.voidCount > 0) {
                const QString voidPhrase =
                    summary.voidCount == 1
                        ? S("أُلغيت منها فاتورة واحدة بقيمة %1 ج.م.",
                            "1 of them was voided for %1 EGP.")
                              .arg(moneyText(summary.voidPiasters))
                        : S("أُلغيت منها %1 فاتورة بقيمة %2 ج.م.",
                            "%1 of them were voided for %2 EGP.")
                              .arg(summary.voidCount)
                              .arg(moneyText(summary.voidPiasters));
                overview += QStringLiteral(" ") + voidPhrase;
            }
            if (summary.returnCount > 0) {
                overview += QStringLiteral(" ")
                            + (summary.returnCount == 1
                                   ? S("ورجعت أصناف بقيمة %1 ج.م.",
                                       "1 return of %1 EGP came back.")
                                         .arg(moneyText(summary.returnPiasters))
                                   : S("ورجعت أصناف بقيمة %1 ج.م في %2 إرجاع.",
                                       "%1 EGP came back in %2 returns.")
                                         .arg(moneyText(summary.returnPiasters))
                                         .arg(summary.returnCount));
            }
            if (summary.voidCount > 0 || summary.returnCount > 0) {
                overview += QStringLiteral(" ")
                            + S("فالصافي %1 ج.م.", "The net is %1 EGP.")
                                  .arg(moneyText(summary.totalPiasters));
            }
            overview += QStringLiteral(" ")
                        + S("الرسم البياني لم يُبنَ بعد.", "The chart itself is not built yet.");
            overviewBody->setText(overview);
        }
        // The shelf's own numbers, read fresh on every refresh: how much of the
        // catalogue is counted at all, what is still uncounted, what is close
        // to its date and what has already gone off. The uncounted number is
        // the one the shop can watch go down as he counts.
        QJsonObject stockReply;
        QString stockError;
        if (serviceCall(dataDir, QStringLiteral("stock_summary"), QJsonObject(), &stockReply,
                        &stockError)) {
            const QJsonObject stock = stockReply.value(QStringLiteral("summary")).toObject();
            const bool english = g_lang != Lang::Arabic;
            inventoryBody->setText(dawak::shared::inventoryLine(
                english, stock.value(QStringLiteral("tracked_medicines")).toInt(),
                stock.value(QStringLiteral("catalogue_size")).toInt(),
                stock.value(QStringLiteral("untracked_medicines")).toInt()));
            if (alertsBody) {
                const QStringList parts = dawak::shared::alertLines(
                    english, stock.value(QStringLiteral("expired_units")).toInt(),
                    stock.value(QStringLiteral("expiring_lots")).toInt(),
                    stock.value(QStringLiteral("expiry_days")).toInt(),
                    stock.value(QStringLiteral("out_of_stock")).toInt());
                alertsBody->setText(parts.isEmpty() ? dawak::shared::noAlertsSentence(english)
                                                   : parts.join(S(" · ", " · ")));
            }
        } else {
            inventoryBody->setText(S("لا يُقرأ المخزون بدون الخدمة",
                                     "Stock cannot be read without the service"));
        }
        if (summary.recent.isEmpty()) {
            recentRows->addWidget(makeLabel(S("لا توجد مبيعات بعد.", "There are no sales yet."),
                                            body, kMuted, Qt::AlignCenter));
            return;
        }
        // Every sale of the day is drawn. The list scrolls inside its own
        // frame, so there is no cap and no "and N more" to explain the rest.
        if (!summary.recent.isEmpty())
            recentHead->setVisible(true);
        for (const SaleRow &row : summary.recent) {
            auto *line = new QWidget;
            // A row is as tall as the words in it and no taller. Left to
            // stretch, the English rows took the panel's spare height and drew
            // one line of text at the bottom of a hundred pixels of white,
            // while the Arabic rows, with no spare height to take, sat at
            // forty. The row decides its own height in both languages.
            line->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            auto *lineLayout = new QHBoxLayout;
            lineLayout->setContentsMargins(0, 1, 0, 1);
            lineLayout->setSpacing(14);
            line->setLayout(lineLayout);
            const bool isVoid = row.kind == QLatin1String("void");
            const bool isReturn = row.kind == QLatin1String("return");
            // A void or a return is its own line in the list, marked and
            // negative, so the day's list adds up to the day's figure.
            const QString number = isVoid
                                       ? S("إلغاء #%1", "void #%1").arg(row.number)
                                       : isReturn ? S("إرجاع #%1", "return #%1").arg(row.number)
                                                  : QStringLiteral("#%1").arg(row.number);
            auto *numberLabel = makeLabel(number, body, isVoid ? kMuted : kInk, Qt::AlignCenter);
            numberLabel->setFixedWidth(84);
            const QString when =
                QDateTime::fromString(row.postedAt, Qt::ISODate).toString(QStringLiteral("HH:mm"));
            auto *whenLabel = makeLabel(when, body, kMuted, Qt::AlignCenter);
            whenLabel->setFixedWidth(56);
            QString units;
            const bool english = g_lang != Lang::Arabic;
            if (isVoid) {
                units = S("عكس حركة المخزون للفاتورة #%1", "reverses the stock movement of sale #%1")
                            .arg(row.number);
            } else if (isReturn) {
                units = dawak::shared::unitsReturnedFromSale(english, row.unitCount, row.number);
            } else {
                units = dawak::shared::linesAndUnits(english, row.lineCount, row.unitCount);
                if (row.voided)
                    units += S(" — ملغاة", " - voided");
            }
            // A minus sign in an Arabic run reads as a hyphen, so the direction
            // is said in words on the description line and the amount stays a
            // plain positive number in the same column as every other row.
            const QString total = moneyText(qAbs(row.totalPiasters)) + currencyWord();
            if (isReturn)
                units = S("مرتجع — ", "returned — ") + units;
            else if (isVoid)
                units = S("ملغاة — ", "voided — ") + units;
            lineLayout->addWidget(numberLabel, 0);
            lineLayout->addWidget(whenLabel, 0);
            lineLayout->addWidget(makeLabel(units, small, kMuted, Qt::AlignCenter), 1);
            auto *totalLabel = makeLabel(total, body, isVoid ? kMuted : kInk, Qt::AlignCenter);
            totalLabel->setFixedWidth(150);
            lineLayout->addWidget(totalLabel, 0);
            recentRows->addWidget(line);
        }
        QTimer::singleShot(0, snapRows, [snapRows]() { snapRows->snap(); });
    };
    g_refreshDashboard = refresh;
    refresh();
    return page;
}

// A catalogue row you can click. The whole row is the target, because a
// pharmacist aiming at a 12-pixel button between customers misses it.
class ClickableRow : public QWidget
{
public:
    explicit ClickableRow(QWidget *parent = nullptr) : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
    }
    std::function<void()> onClick;
    QString baseStyle;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
        QWidget::mouseReleaseEvent(event);
    }
    void enterEvent(QEvent *) override { setStyleSheet(baseStyle + QStringLiteral("background: #F7F7F7;")); }
    void leaveEvent(QEvent *) override { setStyleSheet(baseStyle); }
};

// Set by buildTill: the invoice re-renders itself through this when a quantity
// changes or a line is removed, so the buttons do not have to hold the panel.
std::function<void()> g_rerenderTill;

// The till's whole state: the lines being built, and the document that was
// posted last. Both live here so a rebuild of the panel cannot lose them.
struct TillState
{
    QVector<CartLine> lines;
    // The line the batch panel follows: the one the cashier last added or
    // clicked. -1 means nothing is selected and the panel stays closed.
    int selectedLine = -1;
    int lastTotal = 0;
    // How this sale is being paid for: cash, card, or part of each. It lives
    // here, not in the widgets, so adding a line to the cart never quietly puts
    // the payment back to cash under the cashier's hands.
    QString payMethod = QStringLiteral("cash");
    // The customer this sale is being made for, if any. Most sales have none:
    // a walk-in pays and leaves, and the till must not stand in the way of that.
    QString customerId;
    QString customerName;
    // The cash figure the till filled in itself. While the field still holds it,
    // the till may move it as the total or the card amount changes; once the
    // cashier types over it, it is theirs.
    int lastCashAuto = 0;
    QJsonObject lastSale;
    QJsonObject lastVoid;
    QJsonObject lastReturn;
    QString lastError;
};

// The inventory screen. Counting a shelf has to be fast or it never happens:
// search a medicine, type the quantity, type the date, add, next. Until an item
// has its first lot it is uncounted and sells freely, and this screen says that
// in as many words rather than showing an empty shelf as if it were out of
// stock.
// A grid row is as tall as the two names it draws: the lead at the view's font
// and the second at 0.82 of it, with the padding the delegate leaves. A fixed
// number that happened to suit one pair of faces slices the second line in half
// with another - in Arabic it was the Latin name under the Arabic one that went.
// The expiry column is measured, not guessed: "2027-06-…" is what a fixed 96
// gave on the first medicine that had a date, and an expiry a pharmacist cannot
// read is the one thing this column exists to say.
int expiryColumnWidth(const QFont &font)
{
    const QFontMetrics metrics(font);
    return qMax(96, metrics.horizontalAdvance(QStringLiteral("0000-00-00")) + 26);
}

int gridRowHeight(const QFont &font)
{
    // Measured in the Arabic face, because that is the face the medicine name
    // is drawn in: the Latin face is shorter, and a row measured with it cuts
    // the Arabic name's descenders.
    QFont second = font;
    second.setPointSizeF(qMax(6.0, font.pointSizeF() * 0.72));
    // The padding is 8, not 10: the Arabic font is taller than the Latin one at
    // the same size, and two pixels a row is the difference between five rows on
    // the screen and six.
    return QFontMetrics(font).height() + 2 + QFontMetrics(second).height() + 12;
}

// The medicine grid, as a model rather than as widgets.
//
// A widget per cell costs memory and time on the machine this program is for,
// and a QTableWidget keeps one item object per cell whether or not it is on
// screen. This model holds a page of medicines and is asked only about the
// cells the view is painting.
//
// The columns are the six the shop asked for: No., the name, the quantity
// column (one column split into sub-cells, packs then loose pieces, with the
// batch count as a third sub-cell in the inventory), the supplier's discount,
// the expiry date and the barcode. The name is the only cell that is not
// centred: a centred name cannot be read down a column.
class MedicineGridModel : public QAbstractTableModel
{
public:
    enum Column { NumberColumn, NameColumn, QuantityColumn, DiscountColumn, ExpiryColumn,
                  BarcodeColumn, ColumnCount };
    // What the delegate reads instead of parsing the display text back out.
    enum Role { SecondNameRole = Qt::UserRole + 1, NameAlignRole, PacksRole, PiecesRole,
                BatchesRole };

    explicit MedicineGridModel(bool withBatches, QObject *parent = nullptr)
        : QAbstractTableModel(parent), m_withBatches(withBatches)
    {
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : m_rows.size();
    }
    int columnCount(const QModelIndex &parent = QModelIndex()) const override
    {
        return parent.isValid() ? 0 : int(ColumnCount);
    }
    bool withBatches() const { return m_withBatches; }

    void setRows(const QVector<CatalogueRow> &rows)
    {
        beginResetModel();
        m_rows = rows;
        endResetModel();
    }
    const CatalogueRow &rowAt(int row) const { return m_rows.at(row); }

    // The shelf count split the way the column shows it: whole packs first, the
    // loose pieces after them. A medicine with no pack factor has no packs to
    // show: its count is pieces, the same unit the shelf line and the stock
    // take under the list count in. The rule itself lives in the shared header
    // so the two screens and the test cannot drift apart.
    static int packCount(const CatalogueRow &row)
    {
        return dawak::shared::packUnits(row.packFactor, row.onHand);
    }
    static int pieceCount(const CatalogueRow &row)
    {
        return dawak::shared::pieceUnits(row.packFactor, row.onHand);
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= m_rows.size())
            return {};
        const CatalogueRow &row = m_rows.at(index.row());
        const bool english = g_lang != Lang::Arabic;
        const MedicineNames names = medicineNames(row.name, row.nameEn, row.nameArShared, english);
        const int align = int((english ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter);
        switch (role) {
        case Qt::DisplayRole:
            switch (index.column()) {
            case NumberColumn:
                return index.row() + 1;
            case NameColumn:
                return isolateRuns(names.lead);
            case QuantityColumn:
                return QStringLiteral("%1 / %2").arg(packCount(row)).arg(pieceCount(row));
            case DiscountColumn:
                // The catalogue holds no supplier discount, and none is
                // invented for a medicine nobody quoted one for.
                return QStringLiteral("—");
            case ExpiryColumn:
                return row.nearestExpiry.isEmpty() ? QStringLiteral("—")
                                                   : row.nearestExpiry;
            case BarcodeColumn:
                return row.barcode.isEmpty()
                           ? QStringLiteral("—")
                           : QChar(0x200E) + row.barcode;
            }
            return {};
        case SecondNameRole:
            return index.column() == NameColumn && !names.second.trimmed().isEmpty()
                       ? isolateRuns(names.second)
                       : QString();
        case NameAlignRole:
            return align;
        case PacksRole:
            return packCount(row);
        case PiecesRole:
            return pieceCount(row);
        case BatchesRole:
            return row.batchCount;
        case Qt::TextAlignmentRole:
            return index.column() == NameColumn ? align : int(Qt::AlignCenter);
        case Qt::ToolTipRole:
            return isolateRuns(names.lead);
        default:
            return {};
        }
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal)
            return {};
        if (role == Qt::DisplayRole) {
            switch (section) {
            case NumberColumn:
                return S("م", "No.");
            case NameColumn:
                return S("الصنف", "Item");
            // The quantity column's title is its sub-headers, so the column
            // header itself stays empty.
            case QuantityColumn:
                return QString();
            case DiscountColumn:
                return S("خصم المورد", "Supplier disc.");
            case ExpiryColumn:
                return S("الانتهاء", "Expiry");
            case BarcodeColumn:
                return S("الباركود", "Barcode");
            }
            return {};
        }
        if (role == Qt::TextAlignmentRole) {
            // The item name is a word, so its cells sit on the reading edge and
            // its heading sits over them. A centred heading over a left-aligned
            // name pointed at the middle of the column: 133 pixels from the name
            // in English, 138 in Arabic.
            if (section == NameColumn)
                return int(Qt::AlignLeft | Qt::AlignVCenter);
            return int(Qt::AlignCenter);
        }
        return {};
    }

private:
    QVector<CatalogueRow> m_rows;
    bool m_withBatches = false;
};

// The sub-cells of the quantity column, in the order the column reads: packs
// first, then the loose pieces, then the batch count in the inventory. In an
// Arabic window the first sub-cell sits at the right, because the window
// mirrors; the header uses the same slot for the same reason. That mirror is
// also what puts the unit on the left and the sub-unit on the right in English,
// which is the arrangement Joa asked for, so the two languages are not laid out
// the same way and must not be made to match.
int quantitySubCellSlot(int part, int parts)
{
    return g_lang == Lang::Arabic ? parts - 1 - part : part;
}

// A count of pieces in words, in the words the quantity column already uses:
// the sub-cell is "Piece" and "قطعة", so the shelf counts the same thing and
// not a second thing under the same name. Arabic has its own forms for one,
// two, three to ten and eleven and up, and a count of one carries no figure.
QString pieceCountText(int count)
{
    if (g_lang == Lang::Arabic)
        return dawak::shared::arabicCount(count, "قطعة واحدة", "قطعتان", "قطع", "قطعة");
    return dawak::shared::englishCount(count, "piece", "pieces");
}

// A heading over a column of names, put where the names are.
//
// Every list in the program has one word column and a row of figures after it.
// The figures are centred, heading and cells alike, and that reads well. A name
// is a word, so its cells sit on the reading edge - and a centred heading over
// them points at the middle of the column instead of at the names. In the
// customer book that was 167 pixels in English and 165 in Arabic; in the
// purchase orders it was 102 and 100. One call per list, so the next list
// cannot be built with the same mismatch.
void alignNameHeading(QTableWidget *table, int column)
{
    if (auto *heading = table->horizontalHeaderItem(column))
        heading->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}

QStringList quantitySubCellLabels(bool withBatches)
{
    if (withBatches)
        return {S("عبوة", "Pack"), S("قطعة", "Piece"), S("دفعات", "Batches")};
    return {S("عبوة", "Pack"), S("قطعة", "Piece")};
}

// Paints the two cells the default delegate cannot: the name, which carries two
// lines, and the quantity column, which is one column split into sub-cells.
class MedicineGridDelegate : public QStyledItemDelegate
{
public:
    explicit MedicineGridDelegate(bool withBatches, QObject *parent = nullptr)
        : QStyledItemDelegate(parent), m_withBatches(withBatches)
    {
    }

    // A name cell is two lines, so the row is two lines tall.
    //
    // The view's default section size was a number that happened to suit the
    // faces the program used to carry: with the shop's own faces the second
    // line was drawn past the bottom of the row and sliced in half - in Arabic
    // it was the Latin name under the Arabic one that disappeared. The height
    // is measured from the same two fonts paintName draws, so a face with a
    // taller line box makes a taller row instead of a cut line.
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize base = QStyledItemDelegate::sizeHint(option, index);
        if (index.column() != MedicineGridModel::NameColumn)
            return base;
        const QFont main = option.font;
        QFont secondFont = main;
        secondFont.setPointSizeF(qMax(6.0, main.pointSizeF() * 0.72));
        const QString lead = index.data(Qt::DisplayRole).toString();
        const QString second = index.data(MedicineGridModel::SecondNameRole).toString();
        // The width the cell will be drawn at: the column's, not whatever the
        // option happens to carry, or a wrapped name is measured against the
        // wrong width and the row comes out one line short.
        int width = option.rect.width();
        if (const QTableView *view = qobject_cast<const QTableView *>(option.widget)) {
            if (view->columnWidth(index.column()) > 0)
                width = view->columnWidth(index.column());
        }
        const int textWidth = qMax(40, width - 16);
        const QFontMetrics metrics(main);
        const QFontMetrics secondMetrics(secondFont);
        const QRect measure(0, 0, textWidth, 10000);
        const int leadHeight = metrics.boundingRect(measure, Qt::TextWordWrap, lead).height();
        const int secondHeight =
            second.trimmed().isEmpty()
                ? 0
                : secondMetrics.boundingRect(measure, Qt::TextWordWrap, second).height();
        const int block = leadHeight + (secondHeight > 0 ? 2 + secondHeight : 0);
        // 10, not 6: the small second line is measured by boundingRect, which
        // leaves out the descender room the pen needs, and a name with a tail
        // letter came out sliced along the bottom of the row.
        return QSize(base.width(), qMax(base.height(), block + 10));
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        if (index.column() == MedicineGridModel::NameColumn) {
            paintName(painter, option, index);
            return;
        }
        if (index.column() == MedicineGridModel::QuantityColumn) {
            paintQuantity(painter, option, index);
            return;
        }
        QStyledItemDelegate::paint(painter, option, index);
    }

private:
    void paintBackground(QPainter *painter, const QStyleOptionViewItem &option,
                         const QModelIndex &index) const
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        opt.text.clear();
        const QWidget *widget = opt.widget;
        QStyle *style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
    }

    void paintName(QPainter *painter, const QStyleOptionViewItem &option,
                   const QModelIndex &index) const
    {
        paintBackground(painter, option, index);
        const QString lead = index.data(Qt::DisplayRole).toString();
        const QString second = index.data(MedicineGridModel::SecondNameRole).toString();
        const Qt::Alignment align =
            Qt::Alignment(index.data(MedicineGridModel::NameAlignRole).toInt());
        QFont main = option.font;
        QFont secondFont = main;
        secondFont.setPointSizeF(qMax(6.0, main.pointSizeF() * 0.72));
        const QFontMetrics metrics(main);
        const QFontMetrics secondMetrics(secondFont);
        const QRect box = option.rect.adjusted(8, 2, -8, -2);
        painter->save();
        // The last row of a scrolled grid is drawn only in part; the name block
        // is taller than that part, so it is clipped to the row it belongs to.
        painter->setClipRect(option.rect);
        painter->setPen(option.palette.color(option.state & QStyle::State_Selected
                                                 ? QPalette::HighlightedText
                                                 : QPalette::Text));
        // A name is wrapped, never shortened: the shop reads a medicine off this
        // list and has to be able to tell two of them apart. The row is made
        // tall enough for the tallest name in it by sizeHint below.
        // A physical edge, not a mirrored flag: Qt treats AlignLeft/AlignRight
        // as leading/trailing, so the side a name lands on follows the line's
        // direction. The direction is set per line below, and the edge has to
        // stay put - an Arabic name sits at the right of an Arabic cell and a
        // Latin one at the left of an English cell, whatever the line is made
        // of.
        Q_UNUSED(align)
        const int measureFlags = int(Qt::AlignAbsolute | Qt::AlignLeft) | Qt::TextWordWrap;
        const QRect leadBox(box.left(), 0, box.width(), 10000);
        const int leadHeight = metrics.boundingRect(leadBox, measureFlags, lead).height();
        const int secondHeight =
            second.isEmpty() ? 0 : secondMetrics.boundingRect(leadBox, measureFlags, second).height();
        // The two blocks are centred as one in the row, so the second name sits
        // inside the cell instead of on its bottom edge.
        const int blockHeight = leadHeight + (second.isEmpty() ? 0 : 2 + secondHeight);
        const int top = box.top() + qMax(0, (box.height() - blockHeight) / 2);
        // A name is painted, not labelled, so setLeadText's rule has to be
        // applied here by hand: a line whose first strong character is a figure
        // or a Latin fragment ("5-فلورويوراسيل...") had no Arabic character to
        // set its direction, and Qt painted the "5-" at the far left with the
        // line broken at the wrong end. The mark in front is invisible.
        const auto withBidiMark = [](const QString &text) {
            const auto arabicCode = [](ushort code) {
                return (code >= 0x0590 && code <= 0x08FF) || (code >= 0xFB1D && code <= 0xFDFF)
                       || (code >= 0xFE70 && code <= 0xFEFF);
            };
            bool hasArabic = false;
            for (const QChar character : text) {
                if (arabicCode(character.unicode())) {
                    hasArabic = true;
                    break;
                }
            }
            if (!hasArabic)
                return text;
            for (const QChar character : text) {
                if (character.isSpace())
                    continue;
                if (!character.isLetter() && !character.isDigit())
                    continue;
                if (arabicCode(character.unicode()))
                    return text;
                return QString(QChar(0x200F)) + text;
            }
            return text;
        };
        // The paragraph direction is the line's own: a right-to-left line is
        // laid out right to left whatever language the window is in, so a
        // name that opens with a figure keeps the figure at the leading end
        // instead of throwing it to the far side and breaking the line.
        const auto drawLine = [&](const QString &text, const QFont &font, int y, int height) {
            // The line is laid out by hand with its paragraph direction stated,
            // because drawText takes the direction from the text's first strong
            // character and a name that opens with a figure then reads as a
            // Latin line: "5-فلووروراسيل..." painted the "5-" at the far left
            // and broke the line at the wrong end. QTextLayout is told the
            // direction, so the figure stays where the name puts it.
            // The model wraps every figure and Latin run in its own
            // left-to-right embedding, one run per token: "1 2 3" arrived as
            // three embeds with the spaces between them free, so the bidi
            // algorithm read the spaces right to left and the name was painted
            // "3 2 1". Figures that belong together are grouped into one run
            // here, and the paragraph direction is stated below, so the group
            // keeps its own order and still sits where an Arabic line puts it.
            QString plain;
            plain.reserve(text.size());
            for (const QChar character : text) {
                const ushort code = character.unicode();
                if (code == 0x202A || code == 0x202B || code == 0x202C
                    || (code >= 0x2066 && code <= 0x2069))
                    continue;
                plain += character;
            }
            const auto runCharacter = [](QChar character) {
                return character.isDigit() || (character.isLetter() && character.unicode() < 0x0590);
            };
            QString grouped;
            grouped.reserve(plain.size() + 8);
            for (int index = 0; index < plain.size();) {
                if (!runCharacter(plain.at(index))) {
                    grouped += plain.at(index);
                    ++index;
                    continue;
                }
                int end = index;
                while (end < plain.size()) {
                    if (runCharacter(plain.at(end))) {
                        ++end;
                        continue;
                    }
                    if (plain.at(end) == QLatin1Char(' ') && end + 1 < plain.size()
                        && runCharacter(plain.at(end + 1))) {
                        end += 2;
                        continue;
                    }
                    break;
                }
                grouped += QChar(0x2066);
                grouped += plain.mid(index, end - index);
                grouped += QChar(0x2069);
                index = end;
            }
            const QString &lineText = grouped;
            bool arabicLine = false;
            for (const QChar character : plain) {
                const ushort code = character.unicode();
                if ((code >= 0x0590 && code <= 0x08FF) || (code >= 0xFB1D && code <= 0xFDFF)
                    || (code >= 0xFE70 && code <= 0xFEFF)) {
                    arabicLine = true;
                    break;
                }
            }
            QTextOption option;
            option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
            option.setTextDirection(arabicLine ? Qt::RightToLeft : Qt::LeftToRight);
            option.setAlignment(Qt::AlignAbsolute
                                | (g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft));
            QTextLayout layout(lineText, font);
            layout.setTextOption(option);
            layout.beginLayout();
            int lineTop = y;
            while (true) {
                QTextLine line = layout.createLine();
                if (!line.isValid())
                    break;
                line.setLineWidth(box.width());
                line.setPosition(QPointF(box.left(), lineTop));
                lineTop += int(line.height());
                if (lineTop > y + height + 4)
                    break;
            }
            layout.endLayout();
            layout.draw(painter, QPointF(0, 0));
        };
        drawLine(lead, main, top, leadHeight);
        if (!second.isEmpty())
            drawLine(second, secondFont, top + leadHeight + 2, secondHeight + 2);
        painter->restore();
    }

    void paintQuantity(QPainter *painter, const QStyleOptionViewItem &option,
                       const QModelIndex &index) const
    {
        paintBackground(painter, option, index);
        // Counted is not the same as stocked. A medicine whose only batch has
        // expired, or whose shelf has been sold down to nothing, still has a
        // batch on record and must not read like one nobody has ever counted:
        // the batch count is what tells them apart, so the zeros are printed
        // and the dash is kept for a medicine with no batch at all.
        const bool tracked = index.data(MedicineGridModel::BatchesRole).toInt() > 0
                             || index.data(MedicineGridModel::PacksRole).toInt() > 0
                             || index.data(MedicineGridModel::PiecesRole).toInt() > 0;
        painter->save();
        painter->setPen(option.palette.color(option.state & QStyle::State_Selected
                                                 ? QPalette::HighlightedText
                                                 : QPalette::Text));
        painter->setFont(option.font);
        const QFontMetrics metrics(option.font);
        // A medicine nobody has counted has no split to show: one dash says
        // "never counted", where zeros would claim a count that was never made.
        if (!tracked) {
            painter->drawText(option.rect, int(Qt::AlignCenter), QStringLiteral("—"));
            painter->restore();
            return;
        }
        QStringList texts{QString::number(index.data(MedicineGridModel::PacksRole).toInt()),
                          QString::number(index.data(MedicineGridModel::PiecesRole).toInt())};
        if (m_withBatches)
            texts.append(QString::number(index.data(MedicineGridModel::BatchesRole).toInt()));
        const int parts = texts.size();
        const QRect box = option.rect;
        const int width = box.width() / parts;
        for (int part = 0; part < parts; ++part) {
            const int slot = quantitySubCellSlot(part, parts);
            const QRect cell(box.left() + slot * width, box.top(), width, box.height());
            if (slot > 0) {
                painter->save();
                painter->setPen(kRule);
                painter->drawLine(cell.left(), cell.top() + 6, cell.left(), cell.bottom() - 6);
                painter->restore();
            }
            painter->drawText(cell.adjusted(2, 2, -2, -2),
                             int(Qt::AlignCenter | Qt::TextWordWrap), texts.at(part));
        }
        painter->restore();
    }

    bool m_withBatches = false;
};

// The header of the grid. The quantity column's header is its sub-headers, one
// over each sub-cell, so the two numbers under it cannot be mistaken for one.
class MedicineGridHeader : public QHeaderView
{
public:
    explicit MedicineGridHeader(bool withBatches, QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent), m_withBatches(withBatches)
    {
        setSectionsClickable(false);
        setHighlightSections(false);
    }

protected:
    // The sub-headers are drawn over the header once it has painted itself,
    // rather than through paintSection: the window's stylesheet paints the
    // section through the style, and an overlay here is what actually lands on
    // the pixels whatever the style does.
    void paintEvent(QPaintEvent *event) override
    {
        QHeaderView::paintEvent(event);
        const int section = MedicineGridModel::QuantityColumn;
        if (isSectionHidden(section) || sectionSize(section) <= 0)
            return;
        const QRect rect(sectionViewportPosition(section), 0, sectionSize(section), height());
        const QStringList labels = quantitySubCellLabels(m_withBatches);
        const int parts = labels.size();
        const int width = rect.width() / parts;
        QFont font = this->font();
        font.setPointSizeF(qMax(6.0, font.pointSizeF() * 0.9));
        const QFontMetrics metrics(font);
        QPainter painter(viewport());
        painter.setFont(font);
        painter.setPen(kMuted);
        for (int part = 0; part < parts; ++part) {
            const int slot = quantitySubCellSlot(part, parts);
            const QRect cell(rect.left() + slot * width, rect.top(), width, rect.height());
            if (slot > 0) {
                painter.save();
                painter.setPen(kRule);
                painter.drawLine(cell.left(), cell.top() + 4, cell.left(), cell.bottom() - 4);
                painter.restore();
            }
            // "عبوة" and "قطعة" are short, but the header is the one place a
            // column's meaning is written, so it wraps rather than losing a
            // letter: the header's own height leaves room for two lines.
            painter.drawText(cell.adjusted(2, 2, -2, -2),
                             int(Qt::AlignCenter | Qt::TextWordWrap), labels.at(part));
        }
    }

private:
    bool m_withBatches = false;
};

// A search box is a question about the page it is on, not a setting that
// follows him to the next page: leaving the page empties it, so the list he
// comes back to is the list he starts from.
// last filter and the page came back looking like an empty catalogue: a trap
// for anyone who left it mid-search. The field is cleared when the page is
// left, and the page returns showing the shelf.
class ClearSearchOnHide : public QObject
{
public:
    explicit ClearSearchOnHide(QLineEdit *field, QObject *parent)
        : QObject(parent), m_field(field)
    {
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Hide && m_field)
            m_field->clear();
        return QObject::eventFilter(watched, event);
    }

private:
    QLineEdit *m_field = nullptr;
};

// --- Price labels ---------------------------------------------------------
//
// A shelf label is read at arm's length by a customer and scanned by a till, so
// it carries the medicine's name, its price and its barcode. The barcode is
// drawn from the number the catalogue already holds, as EAN-13 bars when the
// number is a full EAN-13 and as plain digits when it is not: bars that decode
// to a different number would be worse than no bars at all.

// The 95 modules of an EAN-13 barcode, as a string of 0 (space) and 1 (bar).
// An empty string means the number cannot be drawn as EAN-13.
QString ean13Modules(const QString &digits)
{
    static const char *leftOdd[] = {"0001101", "0011001", "0010011", "0111101", "0100011",
                                    "0110001", "0101111", "0111011", "0110111", "0001011"};
    static const char *leftEven[] = {"0100111", "0110011", "0011011", "0100001", "0011101",
                                     "0111001", "0000101", "0010001", "0001001", "0010111"};
    static const char *right[] = {"1110010", "1100110", "1101100", "1000010", "1011100",
                                  "1001110", "1010000", "1000100", "1001000", "1110100"};
    static const char *parity[] = {"LLLLLL", "LLGLGG", "LLGGLG", "LLGGGL", "LGLLGG",
                                   "LGGLLG", "LGGGLL", "LGLGLG", "LGLGGL", "LGGLGL"};
    QString clean;
    for (const QChar c : digits) {
        if (c.isDigit())
            clean.append(c);
    }
    if (clean.size() != 13)
        return QString();
    // The thirteenth digit is the check digit, and it has to be the right one
    // for the other twelve or the label prints a barcode no till will read.
    int sum = 0;
    for (int i = 0; i < 12; ++i) {
        const int digit = clean.at(i).digitValue();
        sum += (i % 2 == 0) ? digit : digit * 3;
    }
    const int check = (10 - (sum % 10)) % 10;
    if (check != clean.at(12).digitValue())
        return QString();
    const QString first = clean.left(1);
    const int firstDigit = first.toInt();
    QString modules = QStringLiteral("101");
    for (int i = 1; i <= 6; ++i) {
        const int digit = clean.at(i).digitValue();
        const bool even = parity[firstDigit][i - 1] == QLatin1Char('G');
        modules += QString::fromLatin1(even ? leftEven[digit] : leftOdd[digit]);
    }
    modules += QStringLiteral("01010");
    for (int i = 7; i <= 12; ++i)
        modules += QString::fromLatin1(right[clean.at(i).digitValue()]);
    modules += QStringLiteral("101");
    return modules;
}

// One sheet of labels, A4, three across and eight down: 24 to a page, which is
// what a sheet of Avery labels a pharmacy buys holds. Each label is the same
// medicine, because the shop prints labels for what it has just put on the
// shelf.
bool writeLabelSheet(const QString &path, const QString &nameAr, const QString &nameEn,
                     const QString &priceText, const QString &barcode, int copies,
                     const QFont &baseFont, QString *error)
{
    const int dpi = 300;
    const double labelWidthMm = 63.5;
    const double labelHeightMm = 33.9;
    const int columns = 3;
    const int rows = 8;
    const int perPage = columns * rows;
    if (copies < 1)
        copies = 1;
    const int pages = (copies + perPage - 1) / perPage;

    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setResolution(dpi);
    writer.setPageMargins(QMarginsF(4.0, 12.0, 4.0, 12.0), QPageLayout::Millimeter);
    QPainter painter(&writer);
    if (!painter.isActive()) {
        *error = QStringLiteral("the PDF could not be started");
        return false;
    }
    const int pageWidth = writer.width();
    const int pageHeight = writer.height();
    const double mm = dpi / 25.4;
    const int labelW = int(labelWidthMm * mm);
    const int labelH = int(labelHeightMm * mm);
    const QString modules = ean13Modules(barcode);

    QFont nameFont = baseFont;
    nameFont.setPixelSize(int(3.4 * mm));
    QFont priceFont = baseFont;
    priceFont.setPixelSize(int(5.2 * mm));
    priceFont.setBold(true);
    QFont digitFont = baseFont;
    digitFont.setPixelSize(int(2.6 * mm));

    int drawn = 0;
    for (int page = 0; page < pages; ++page) {
        if (page > 0)
            writer.newPage();
        for (int index = 0; index < perPage && drawn < copies; ++index, ++drawn) {
            const int column = index % columns;
            const int row = index / columns;
            const int x = column * labelW + (pageWidth - columns * labelW) / 2;
            const int y = row * labelH;
            const QRect box(x + 4, y + 4, labelW - 8, labelH - 8);
            // The name, in the window's language, shortened rather than
            // spilling out of the label.
            painter.setPen(Qt::black);
            painter.setFont(nameFont);
            const QString name = g_lang == Lang::Arabic || nameEn.isEmpty() ? nameAr : nameEn;
            const QString shown = painter.fontMetrics().elidedText(name, Qt::ElideRight, box.width());
            painter.drawText(QRect(box.left(), box.top(), box.width(), int(9 * mm)),
                             Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, shown);
            // The price, big: it is the thing the customer looks for.
            painter.setFont(priceFont);
            painter.drawText(QRect(box.left(), box.top() + int(10 * mm), box.width(), int(8 * mm)),
                             Qt::AlignLeft | Qt::AlignVCenter, priceText);
            if (!modules.isEmpty()) {
                // Bars: 95 modules across the label's width, quiet zones at both
                // ends, and the number under them for a person to read.
                const int barTop = box.top() + int(19 * mm);
                const int barHeight = int(9 * mm);
                const double moduleWidth = double(box.width() - int(6 * mm)) / 95.0;
                int cursor = box.left() + int(3 * mm);
                painter.setPen(Qt::NoPen);
                painter.setBrush(Qt::black);
                for (int i = 0; i < modules.size(); ++i) {
                    const double next = box.left() + int(3 * mm) + (i + 1) * moduleWidth;
                    if (modules.at(i) == QLatin1Char('1'))
                        painter.drawRect(QRectF(cursor, barTop, next - cursor + 0.5, barHeight));
                    cursor = int(next);
                }
                painter.setBrush(Qt::NoBrush);
                painter.setPen(Qt::black);
                painter.setFont(digitFont);
                painter.drawText(QRect(box.left(), barTop + barHeight, box.width(), int(4 * mm)),
                                 Qt::AlignHCenter | Qt::AlignTop, ltrIsolate(barcode));
            } else if (!barcode.isEmpty()) {
                // A number that is not a full EAN-13: the digits, and no bars.
                painter.setFont(digitFont);
                painter.drawText(QRect(box.left(), box.top() + int(20 * mm), box.width(),
                                       int(6 * mm)),
                                 Qt::AlignLeft | Qt::AlignVCenter, ltrIsolate(barcode));
            }
        }
    }
    painter.end();
    return true;
}

QWidget *buildInventory(const QFont &heading, const QFont &body, const QFont &small,
                        const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString medicineId;
        QString name;
        // The shelf as last read, so printing a label uses the same price and
        // barcode the panel is showing rather than reading them again.
        QJsonObject shelf;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    auto *summaryLabel = makeLabel(QString(), small, kMuted);
    summaryLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    layout->addWidget(summaryLabel);

    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث باسم الدواء أو الباركود",
                                 "Search a medicine or a barcode"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    layout->addWidget(search);
    alignFieldForLanguage(search);
    page->installEventFilter(new ClearSearchOnHide(search, page));

    // The same model-backed grid the products screen uses, with the batch count
    // as a third sub-cell of the quantity column: how many batches this
    // medicine has on the shelf, beside how many packs and loose pieces.
    auto *model = new MedicineGridModel(true, page);
    auto *results = new QTableView;
    results->setFont(body);
    results->setModel(model);
    results->setItemDelegate(new MedicineGridDelegate(true, results));
    // The row height comes from the names in it, not from one number for the
    // whole grid: a name that wraps to a second line in a narrow column needs
    // the row to be taller, or it draws over the row below it.
    results->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto *gridHeader = new MedicineGridHeader(true, results);
    gridHeader->setFont(small);
    gridHeader->setDefaultAlignment(Qt::AlignCenter);
    gridHeader->setMinimumHeight(34);
    results->setHorizontalHeader(gridHeader);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setWordWrap(false);
    results->setAlternatingRowColors(true);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(gridRowHeight(results->font()));
    // The header's minimum section size defaults to the style's idea of a
    // comfortable header, 141 px with this font and stylesheet. Every narrower
    // width set below was silently raised to 141, the columns outgrew the view
    // and the last one went off-screen behind a horizontal scrollbar. A grid of
    // numbers needs sections narrower than that, so the floor is stated.
    results->horizontalHeader()->setMinimumSectionSize(30);
    results->horizontalHeader()->setSectionResizeMode(MedicineGridModel::NameColumn,
                                                      QHeaderView::Stretch);
    for (int column : {int(MedicineGridModel::NumberColumn),
                       int(MedicineGridModel::QuantityColumn),
                       int(MedicineGridModel::DiscountColumn),
                       int(MedicineGridModel::ExpiryColumn),
                       int(MedicineGridModel::BarcodeColumn)})
        results->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    results->setColumnWidth(MedicineGridModel::NumberColumn, 44);
    results->setColumnWidth(MedicineGridModel::QuantityColumn, 210);
    results->setColumnWidth(MedicineGridModel::DiscountColumn, 92);
    results->setColumnWidth(MedicineGridModel::ExpiryColumn, expiryColumnWidth(results->font()));
    results->setColumnWidth(MedicineGridModel::BarcodeColumn, 132);
    results->setStyleSheet(tableCss());
    // The shelf answers a question about one medicine, so it has nothing to say
    // until one is picked: it is hidden, and the grid takes the height it
    // leaves, which is the height a page of rows needs.
    layout->addWidget(results, 3);

    // A search that finds nothing says so, in the words the catalogue list
    // uses. An empty grid with nothing under it reads the same whether the
    // medicine is not there or the page never answered.
    auto *footer = makeLabel(QString(), small, kMuted);
    footer->setAlignment(Qt::AlignCenter);
    layout->addWidget(footer);

    auto *shelfPanel = new QWidget;
    styleBox(shelfPanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    auto *shelfLayout = new QVBoxLayout;
    shelfLayout->setContentsMargins(14, 12, 14, 12);
    shelfLayout->setSpacing(8);
    shelfPanel->setLayout(shelfLayout);
    auto *shelfTitle = makeLabel(S("اختر صنفًا لعرض رصيده", "Pick an item to see its shelf"),
                                 heading, kInk);
    shelfLayout->addWidget(shelfTitle);
    auto *shelfMeta = makeLabel(QString(), small, kMuted);
    shelfLayout->addWidget(shelfMeta);

    auto *lotsArea = new QScrollArea;
    lotsArea->setWidgetResizable(true);
    lotsArea->setFrameShape(QFrame::NoFrame);
    auto *lotsWidget = new QWidget;
    styleBox(lotsWidget, QStringLiteral("background: transparent;"));
    auto *lotsLayout = new QVBoxLayout;
    lotsLayout->setContentsMargins(0, 0, 0, 0);
    lotsLayout->setSpacing(4);
    lotsWidget->setLayout(lotsLayout);
    lotsArea->setWidget(lotsWidget);
    shelfLayout->addWidget(lotsArea, 1);

    auto makeField = [body](const QString &placeholder, int width) {
        auto *field = formField(body, placeholder);
        // The hint is the only thing in an empty field, so the field is wide
        // enough to show all of it. "Expiry 2027-01-…" is a field whose shape
        // nobody can read, and the same cut happens in Arabic.
        const int needed = field->fontMetrics().horizontalAdvance(placeholder) + 26;
        field->setMinimumWidth(qMax(90, qMin(width, needed)));
        field->setMaximumWidth(qMax(width, needed));
        return field;
    };
    auto *formRow = new QWidget;
    auto *formLayout = new QHBoxLayout;
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->setSpacing(8);
    formRow->setLayout(formLayout);
    auto *quantity = makeField(S("الكمية", "Quantity"), 90);
    auto *expiry = makeField(S("الانتهاء 2027-01-31", "Expiry 2027-01-31"), 180);
    auto *batch = makeField(S("رقم الدفعة", "Batch"), 140);
    auto *addButton = new QPushButton(S("أضف إلى المخزون", "Add to stock"));
    addButton->setFont(body);
    addButton->setCursor(Qt::PointingHandCursor);
    addButton->setMinimumHeight(32);
    addButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: #fff; border: 1px solid %1; border-radius: 4px;"
        " padding: 0 14px; }"
        "QPushButton:disabled { background: #9AA3AF; border-color: #9AA3AF; }").arg(kAccent.name()));
    addButton->setEnabled(false);
    formLayout->addWidget(quantity, 0);
    formLayout->addWidget(expiry, 0);
    formLayout->addWidget(batch, 0);
    formLayout->addWidget(addButton, 0);
    formLayout->addStretch(1);
    shelfLayout->addWidget(formRow);
    // Counting the shelf. The figure the count is compared against is the one
    // the program holds, printed beside the field: nobody is asked to count
    // against a number they cannot see, and the last count of the same medicine
    // sits under it so a second count has something to be read against.
    auto *takeMeta = makeLabel(QString(), small, kMuted);
    auto *countedField = formField(body, S("المعدود على الرف", "Counted on the shelf"));
    // The hint is the only thing in an empty field, so the field is wide enough
    // to show all of it: "Counted on the s..." is a field nobody can read.
    {
        const int needed = countedField->fontMetrics()
                               .horizontalAdvance(countedField->placeholderText())
                           + 30;
        countedField->setMinimumWidth(qMax(150, qMin(280, needed)));
        countedField->setMaximumWidth(qMax(150, qMin(280, needed)));
    }
    auto *takeButton = new QPushButton(S("سجّل الجرد", "Record the count"));
    takeButton->setFont(body);
    takeButton->setCursor(Qt::PointingHandCursor);
    takeButton->setMinimumHeight(32);
    takeButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid %1; border-radius: 4px;"
        " padding: 0 14px; }"
        "QPushButton:disabled { color: #9AA3AF; border-color: #C9CFD6; }").arg(kAccent.name()));
    takeButton->setEnabled(false);
    auto *takeNote = makeLabel(QString(), small, kMuted);

    // Price labels: the shelf's own name, price and barcode, printed on a sheet
    // the shop puts on the boxes. The count is how many labels, not how many
    // units: one label per box is the usual thing.
    //
    // The field carries its name on screen and not only as a placeholder: the
    // placeholder goes when the figure goes in, and a bare "12" beside a print
    // button says nothing about what the twelve counts.
    auto *labelRow = new QWidget;
    auto *labelLayout = new QHBoxLayout;
    labelLayout->setContentsMargins(0, 0, 0, 0);
    labelLayout->setSpacing(8);
    labelRow->setLayout(labelLayout);
    auto *labelCaption = makeLabel(S("عدد البطاقات", "Number of labels"), small, kMuted);
    auto *labelCopies = formField(body, S("عدد البطاقات", "Number of labels"));
    labelCopies->setText(QStringLiteral("12"));
    labelCopies->setMinimumWidth(140);
    labelCopies->setMaximumWidth(170);
    auto *labelButton = new QPushButton(S("اطبع بطاقات الأسعار", "Print price labels"));
    labelButton->setFont(body);
    labelButton->setCursor(Qt::PointingHandCursor);
    labelButton->setMinimumHeight(32);
    labelButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %1;"
                       " border-radius: 4px; padding: 0 14px; }"
                       "QPushButton:disabled { color: #9AA3AF; border-color: #C9CFD6; }")
            .arg(kAccent.name()));
    labelButton->setEnabled(false);
    labelLayout->addWidget(labelCaption, 0);
    labelLayout->addWidget(labelCopies, 0);
    labelLayout->addWidget(labelButton, 0);
    labelLayout->addStretch(1);
    auto *labelNote = makeLabel(QString(), small, kMuted);

    auto *formNote = makeLabel(QString(), small, kMuted);
    shelfLayout->addWidget(formNote);

    // The count sits under the add-to-stock row, because it is the other thing
    // the shop does at the shelf: one row puts units on it, the other says how
    // many are really there.
    auto *takeRow = new QWidget;
    auto *takeLayout = new QHBoxLayout;
    takeLayout->setContentsMargins(0, 0, 0, 0);
    takeLayout->setSpacing(8);
    takeRow->setLayout(takeLayout);
    takeLayout->addWidget(countedField, 0);
    takeLayout->addWidget(takeButton, 0);
    takeLayout->addStretch(1);
    shelfLayout->addWidget(takeMeta);
    shelfLayout->addWidget(takeRow);
    shelfLayout->addWidget(takeNote);
    shelfLayout->addWidget(labelRow);
    shelfLayout->addWidget(labelNote);


    shelfPanel->setVisible(false);
    layout->addWidget(shelfPanel, 1);
    // No stretch under the grid: the grid is the page, and every spare pixel of
    // height belongs to it. A stretch here took the slack instead and left the
    // card ending two thirds down the page with a band of empty canvas below.

    auto refreshSummary = [summaryLabel, dataDir]() {
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("stock_summary"), QJsonObject(), &reply, &error)) {
            summaryLabel->setText(S("لا يُقرأ المخزون بدون الخدمة",
                                    "Stock cannot be read without the service"));
            return;
        }
        const QJsonObject summary = reply.value(QStringLiteral("summary")).toObject();
        summaryLabel->setText(dawak::shared::shelfLine(
            g_lang != Lang::Arabic, summary.value(QStringLiteral("tracked_medicines")).toInt(),
            summary.value(QStringLiteral("catalogue_size")).toInt(),
            summary.value(QStringLiteral("untracked_medicines")).toInt(),
            summary.value(QStringLiteral("expired_units")).toInt(),
            summary.value(QStringLiteral("expiring_lots")).toInt(),
            summary.value(QStringLiteral("out_of_stock")).toInt()));
    };

    auto refreshShelf = [state, shelfPanel, shelfTitle, shelfMeta, lotsLayout, formNote, addButton,
                         small, quantity, expiry, batch, dataDir, takeMeta, countedField,
                         takeButton, takeNote, labelButton, labelNote]() {
        QLayoutItem *item = nullptr;
        while ((item = lotsLayout->takeAt(0)) != nullptr) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        if (state->medicineId.isEmpty()) {
            shelfPanel->setVisible(false);
            shelfTitle->setText(S("اختر صنفًا لعرض رصيده", "Pick an item to see its shelf"));
            shelfMeta->clear();
            formNote->clear();
            addButton->setEnabled(false);
            takeMeta->clear();
            takeNote->clear();
            countedField->clear();
            takeButton->setEnabled(false);
            labelButton->setEnabled(false);
            labelNote->clear();
            return;
        }
        shelfPanel->setVisible(true);
        QJsonObject extra;
        extra.insert(QStringLiteral("medicine_id"), state->medicineId);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("stock_for"), extra, &reply, &error)) {
            shelfMeta->setText(S("لا يُقرأ الرصيد بدون الخدمة",
                                 "The shelf cannot be read without the service"));
            return;
        }
        const QJsonObject shelf = reply.value(QStringLiteral("shelf")).toObject();
        state->shelf = shelf;
        // The name the list showed, so picking an item does not rename it.
        shelfTitle->setText(isolateRuns(state->name.isEmpty()
                                            ? shelf.value(QStringLiteral("name")).toString()
                                            : state->name));
        const bool tracked = shelf.value(QStringLiteral("tracked")).toBool();
        if (tracked) {
            shelfMeta->setText(
                S("على الرف: %1 · منتهي: %2", "on the shelf: %1 · expired: %2")
                    .arg(pieceCountText(shelf.value(QStringLiteral("on_hand")).toInt()))
                    .arg(pieceCountText(shelf.value(QStringLiteral("expired_units")).toInt())));
        } else {
            shelfMeta->setText(S("غير محصى: يُباع بحرية حتى تُسجَّل أول كمية له.",
                                 "Not counted: it sells freely until its first quantity is "
                                 "recorded."));
        }
        const QJsonArray lots = shelf.value(QStringLiteral("lots")).toArray();
        for (const QJsonValue &value : lots) {
            const QJsonObject lot = value.toObject();
            const QString expiryDate = lot.value(QStringLiteral("expiry_date")).toString();
            const bool expired = lot.value(QStringLiteral("expired")).toBool();
            // Each of the three numbers says what it is. A line of bare
            // figures separated by dots is three guesses for a pharmacist
            // reading a batch at the counter.
            const QString batchName = lot.value(QStringLiteral("batch")).toString();
            QStringList parts;
            parts << pieceCountText(lot.value(QStringLiteral("quantity")).toInt());
            parts << (expiryDate.isEmpty() ? S("بلا تاريخ", "no date")
                                           : S("ينتهي %1", "expires %1").arg(dateText(expiryDate)));
            parts << (batchName.isEmpty() ? S("بلا دفعة", "no batch")
                                          : S("دفعة %1", "batch %1").arg(batchName));
            if (expired)
                parts << S("منتهي", "expired");
            const QString text = parts.join(S(" · ", " · "));
            lotsLayout->addWidget(makeLabel(text, small, expired ? kCardOrange : kInk));
        }
        if (lots.isEmpty())
            lotsLayout->addWidget(makeLabel(S("لا توجد دفعات مسجّلة لهذا الصنف.",
                                              "No lots are recorded for this item."),
                                            small, kMuted));
        lotsLayout->addStretch(1);
        formNote->setText(tracked
                              ? S("الكمية تُضاف كدفعة جديدة بتاريخها.",
                                  "The quantity is added as a new lot with its own date.")
                              : S("أول كمية تجعل هذا الصنف محصى، ويبدأ البيع يخصم منها.",
                                  "The first quantity makes this item counted, and sales start "
                                  "taking from it."));
        addButton->setEnabled(true);
        quantity->clear();
        expiry->clear();
        batch->clear();

        // What the count will be compared against. The program's own figure, in
        // the words the shelf uses, and the last count of this medicine when
        // there is one. A medicine the program has never held says so instead of
        // showing a zero it cannot vouch for.
        QJsonObject takeExtra;
        takeExtra.insert(QStringLiteral("medicine_id"), state->medicineId);
        QJsonObject takeReply;
        QString takeError;
        int system = shelf.value(QStringLiteral("on_hand")).toInt();
        QString lastCount;
        if (serviceCall(dataDir, QStringLiteral("stock_take_preview"), takeExtra, &takeReply,
                        &takeError)) {
            const QJsonObject line = takeReply.value(QStringLiteral("line")).toObject();
            system = line.value(QStringLiteral("system_quantity")).toInt();
            const QJsonObject prior = line.value(QStringLiteral("last_count")).toObject();
            if (!prior.isEmpty()) {
                // The day and the clock time, not the stored timestamp: a
                // column of "2026-12-18T21:53:27" is a database talking.
                const QString stamped = prior.value(QStringLiteral("taken_at")).toString();
                const QString when = stamped.size() >= 16
                                         ? dateText(stamped.left(10)) + QLatin1Char(' ')
                                               + stamped.mid(11, 5)
                                         : dateText(stamped);
                const int difference = prior.value(QStringLiteral("difference_units")).toInt();
                lastCount =
                    S(" · آخر جرد %1: %2، فرق %3", " · last count %1: %2, difference %3")
                        .arg(when,
                             pieceCountText(prior.value(QStringLiteral("counted_quantity")).toInt()),
                             QString::number(difference));
            }
        }
        takeMeta->setText(tracked
                              ? S("الجرد: المسجل على الرف %1%2",
                                  "Stock take: the program holds %1%2").arg(pieceCountText(system),
                                                                            lastCount)
                              : S("الجرد: البرنامج لا يحمل رصيدًا لهذا الصنف بعد%1",
                                  "Stock take: the program holds no quantity for this item yet%1")
                                    .arg(lastCount));
        takeNote->clear();
        countedField->clear();
        takeButton->setEnabled(true);
        labelButton->setEnabled(true);
        labelNote->clear();
    };

    auto select = [state, refreshShelf](const QString &id, const QString &name) {
        state->medicineId = id;
        state->name = name;
        refreshShelf();
    };

    auto searchNow = [results, model, select, state, footer, dataDir](const QString &text) {
        QVector<CatalogueRow> rows;
        int catalogueSize = 0;
        QString error;
        if (!searchCatalogue(dataDir, text, kCataloguePage, &rows, &catalogueSize, &error))
            return;
        model->setRows(rows);
        const bool searching = !text.trimmed().isEmpty();
        // The count is in the language of the window, not the language of the
        // catalogue: an English page says "25,069 items" and not the Arabic
        // word for the same number.
        const QString total =
            g_lang == Lang::Arabic
                ? dawak::shared::arabicCount(catalogueSize, "صنف واحد", "صنفين", "أصناف", "صنفًا")
                : dawak::shared::englishCount(catalogueSize, "item", "items");
        footer->setText(!searching
                            ? QString()
                            : (rows.isEmpty()
                                   ? S("لا يوجد دواء يطابق هذا البحث · الكتالوج فيه %1.",
                                       "no medicine matches that search · the catalogue holds %1.")
                                         .arg(total)
                                   : S("معروض %1 من %2 في الكتالوج.",
                                       "showing %1 of %2 in the catalogue.")
                                         .arg(rows.size())
                                         .arg(total)));
        // The shelf stays with the row it belongs to. Reloading the model drops
        // the selection, and the panel below would then describe an item no row
        // is pointing at - or, after a quantity was added, describe a shelf the
        // row above it still reports at the old count.
        for (int row = 0; row < rows.size(); ++row) {
            if (!state->medicineId.isEmpty() && rows.at(row).id == state->medicineId) {
                results->selectRow(row);
                return;
            }
        }
        // A single result is the item the shop meant: picking it here saves a
        // click at the counter, and it is the same shelf the list would open.
        if (rows.size() == 1) {
            const MedicineNames names =
                medicineNames(rows.at(0).name, rows.at(0).nameEn, rows.at(0).nameArShared,
                              g_lang != Lang::Arabic);
            select(rows.at(0).id, names.lead);
        }
    };

    QObject::connect(results->selectionModel(), &QItemSelectionModel::currentRowChanged, page,
                     [select, model](const QModelIndex &current, const QModelIndex &) {
                         if (!current.isValid())
                             return;
                         const CatalogueRow &row = model->rowAt(current.row());
                         const MedicineNames names =
                             medicineNames(row.name, row.nameEn, row.nameArShared,
                                           g_lang != Lang::Arabic);
                         select(row.id, names.lead);
                     });

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    QObject::connect(debounce, &QTimer::timeout, page, [searchNow, search]() {
        searchNow(search->text());
    });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });

    QObject::connect(addButton, &QPushButton::clicked, page,
                     [state, quantity, expiry, batch, formNote, refreshShelf, refreshSummary,
                      searchNow, search, dataDir, addButton]() {
                         bool quantityOk = false;
                         const int amount = quantity->text().trimmed().toInt(&quantityOk);
                         if (!quantityOk || amount < 1) {
                             formNote->setText(S("أدخل كمية أكبر من صفر",
                                                 "Enter a quantity greater than zero"));
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("medicine_id"), state->medicineId);
                         extra.insert(QStringLiteral("quantity"), amount);
                         extra.insert(QStringLiteral("expiry_date"), expiry->text().trimmed());
                         extra.insert(QStringLiteral("batch"), batch->text().trimmed());
                         QJsonObject reply;
                         QString error;
                         addButton->setEnabled(false);
                         if (!serviceCall(dataDir, QStringLiteral("receive_stock"), extra, &reply,
                                          &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             logBehindTheCounter("receive_stock refused",
                                                 reply.value(QStringLiteral("reason")).toString()
                                                     + error);
                             formNote->setText(S("لم تُضف الكمية. جرّب مرة أخرى.",
                                                 "The quantity was not added. Try again."));
                             addButton->setEnabled(true);
                             return;
                         }
                         refreshShelf();
                         refreshSummary();
                         // The row above carries the same count this click
                         // changed. Reloaded now, so the list and the panel
                         // cannot disagree about how much is on the shelf.
                         searchNow(search->text());
                     });

    QObject::connect(takeButton, &QPushButton::clicked, page,
                     [state, countedField, takeNote, takeButton, refreshShelf, refreshSummary,
                      searchNow, search, dataDir]() {
                         const QString typed = countedField->text().trimmed();
                         bool countedOk = false;
                         const int amount = typed.toInt(&countedOk);
                         if (!countedOk || amount < 0) {
                             takeNote->setText(
                                 S("أدخل العدد الذي عدَدته، رقمًا صحيحًا.",
                                   "Enter the number you counted, as a whole number."));
                             return;
                         }
                         QJsonObject entry;
                         entry.insert(QStringLiteral("medicine_id"), state->medicineId);
                         entry.insert(QStringLiteral("counted_quantity"), amount);
                         QJsonArray lines;
                         lines.append(entry);
                         QJsonObject extra;
                         extra.insert(QStringLiteral("lines"), lines);
                         QJsonObject reply;
                         QString error;
                         takeButton->setEnabled(false);
                         if (!serviceCall(dataDir, QStringLiteral("stock_take_save"), extra, &reply,
                                          &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             logBehindTheCounter("stock_take_save refused",
                                                 reply.value(QStringLiteral("reason")).toString()
                                                     + error);
                             takeNote->setText(S("لم يُسجَّل الجرد. جرّب مرة أخرى.",
                                                 "The count was not recorded. Try again."));
                             takeButton->setEnabled(true);
                             return;
                         }
                         const QJsonObject take = reply.value(QStringLiteral("take")).toObject();
                         const int difference =
                             take.value(QStringLiteral("difference_units")).toInt();
                         // The count is recorded and the shelf has moved; the
                         // panel and the row above are reloaded before the note
                         // says so, so nothing on the page disagrees.
                         refreshShelf();
                         refreshSummary();
                         searchNow(search->text());
                         takeNote->setText(
                             difference == 0
                                 ? S("تم تسجيل الجرد: مطابق لما في البرنامج.",
                                     "Count recorded: it matches what the program holds.")
                                 : S("تم تسجيل الجرد وتعديل الرصيد. الفرق: %1",
                                     "Count recorded and the shelf corrected. Difference: %1")
                                       .arg(QString::number(difference)));
                     });

    QObject::connect(labelButton, &QPushButton::clicked, page,
                     [state, labelCopies, labelButton, labelNote, body, dataDir]() {
                         bool copiesOk = false;
                         const int copies = labelCopies->text().trimmed().toInt(&copiesOk);
                         if (!copiesOk || copies < 1 || copies > 240) {
                             labelNote->setText(S("عدد البطاقات من 1 إلى 240، أي عشر ورقات.",
                                                  "The number of labels is 1 to 240, which is "
                                                  "ten sheets."));
                             return;
                         }
                         const QJsonObject shelf = state->shelf;
                         const QString barcode = shelf.value(QStringLiteral("barcode")).toString();
                         // A price nobody recorded is not zero: the label says so
                         // rather than printing a price the shop would have to
                         // honour.
                         const QString price =
                             shelf.value(QStringLiteral("price_known")).toBool()
                                 ? moneyText(shelf.value(QStringLiteral("price_piasters")).toInt())
                                       + currencyWord()
                                 : S("بلا سعر", "no price");
                         const QString folder = QDir(dataDir).filePath(QStringLiteral("labels"));
                         QDir().mkpath(folder);
                         const QString path = QDir(folder).filePath(
                             QStringLiteral("labels-%1.pdf").arg(state->medicineId));
                         QString error;
                         labelButton->setEnabled(false);
                         if (!writeLabelSheet(path, shelf.value(QStringLiteral("name")).toString(),
                                              shelf.value(QStringLiteral("name_en")).toString(),
                                              price, barcode, copies, body, &error)) {
                             logBehindTheCounter("labels failed", error);
                             labelNote->setText(S("لم تُكتب البطاقات. جرّب مرة أخرى.",
                                                  "The labels were not written. Try again."));
                             labelButton->setEnabled(true);
                             return;
                         }
                         labelButton->setEnabled(true);
                         labelNote->setText(
                             barcode.isEmpty()
                                 ? S("كُتبت %1 بطاقة في %2. لا باركود لهذا الصنف، فالبطاقة تحمل الاسم والسعر.",
                                     "Wrote %1 labels to %2. This item has no barcode, so the "
                                     "label carries the name and the price.")
                                       .arg(QString::number(copies), ltrIsolate(path))
                                 : S("كُتبت %1 بطاقة في %2.", "Wrote %1 labels to %2.")
                                       .arg(QString::number(copies), ltrIsolate(path)));
                     });

    refreshSummary();
    refreshShelf();
    searchNow(QString());
    return page;
}

// The customers screen. A shop knows its regulars by the phone they call on, so
// the search takes a phone or a name and the list answers at once. The panel
// below is one customer: what the shop knows about them, what they have bought,
// and a place to correct any of it.
QWidget *buildCustomers(const QFont &heading, const QFont &body, const QFont &small,
                        const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString customerId;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    // The same shape as Products and Inventory: a centred heading, then one row
    // with the search box on the reading edge and the action on the other. The
    // three list pages are read in the same order or the shop has to hunt for
    // the box on each of them.

    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث بالهاتف أو بالاسم", "Search by phone or name"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    auto *newButton = new QPushButton(S("عميل جديد", "New customer"));
    newButton->setFont(body);
    newButton->setCursor(Qt::PointingHandCursor);
    newButton->setFixedHeight(dawak::metrics::ControlHeight);
    newButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(newButton);
    layout->addLayout(searchRow);
    alignFieldForLanguage(search);

    // A list of names with no headings over it was a blank white strip that
    // read as a list still loading. The strip is a table with named columns,
    // and with nobody in the book it says so in words instead of showing it.
    auto *results = new QTableWidget(0, 4);
    results->setFont(body);
    // A name and a phone is a contacts list, not a customer book. What the shop
    // asks at the counter is how often this person comes and when they were last
    // in, so those are columns too, read from the same record the panel shows.
    results->setHorizontalHeaderLabels({S("الاسم", "Name"), S("الهاتف", "Phone"),
                                        S("المشتريات", "Purchases"), S("آخر زيارة", "Last visit")});
    // The three figure columns are centred, heading and cells alike. The name
    // is a word, so its cells sit on the reading edge - and a centred heading
    // over them pointed at the middle of a 427-pixel column, 165 pixels away
    // from the names it named, in both languages.
    alignNameHeading(results, 0);
    results->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    results->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    results->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    results->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    results->setColumnWidth(1, 150);
    results->setColumnWidth(2, 110);
    results->setColumnWidth(3, 130);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setAlternatingRowColors(true);
    results->setWordWrap(false);
    // The same card and the same header the two medicine lists wear: a customer
    // list is a list like any other, and a bare table beside a styled one reads
    // as a screen someone forgot to finish.
    results->setStyleSheet(tableCss());
    results->horizontalHeader()->setMinimumSectionSize(60);
    results->horizontalHeader()->setFixedHeight(34);
    // The list is the page: it takes every pixel of height the search row and
    // the customer panel leave, and scrolls inside its own card. Pinned to 160
    // pixels it left two thirds of the screen as blank canvas.
    layout->addWidget(results, 1);
    auto *emptyList = makeLabel(
        S("لا يوجد عميل مسجّل بعد: اكتب اسمًا في البحث أو أضف عميلًا جديدًا.",
          "No customer recorded yet: search by name, or add a new one."),
        small, kMuted);
    layout->addWidget(emptyList);
    // With the list hidden the sentence was the only thing left in a card as
    // tall as the page, and the layout split the spare height around it, so it
    // floated in the middle of nothing. This takes that height instead and
    // keeps the sentence under the search box where it is read.
    auto *listTail = new QWidget;
    listTail->setStyleSheet(QStringLiteral("background: transparent;"));
    listTail->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    layout->addWidget(listTail);

    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 12, 14, 12);
    panelLayout->setSpacing(8);
    panel->setLayout(panelLayout);
    auto *panelTitle = makeLabel(S("اختر عميلًا أو أضف عميلًا جديدًا",
                                   "Pick a customer, or add a new one"),
                                 heading, kInk);
    panelLayout->addWidget(panelTitle);
    auto *panelMeta = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelMeta);

    auto makeField = [body](const QString &placeholder) {
        return formField(body, placeholder);
    };
    // Each box is named above itself. Four unlabelled boxes made the clerk
    // count from the top, and in English the values inside are Arabic, so the
    // contents could not tell them apart either.
    // Two columns, name and phone above address and notes, so all four boxes
    // are on screen at 768 without scrolling. The grid mirrors itself in Arabic.
    auto *fieldGrid = new QGridLayout;
    fieldGrid->setHorizontalSpacing(10);
    fieldGrid->setVerticalSpacing(2);
    auto addLabelled = [fieldGrid, small](int row, int column, const QString &text,
                                          QLineEdit *field) {
        fieldGrid->addWidget(makeLabel(text, small, kMuted), row * 2, column);
        fieldGrid->addWidget(field, row * 2 + 1, column);
    };
    auto *name = makeField(QString());
    // A hint is a shape, not a value. "01001234567" is a real Cairo mobile
    // number, and a clerk reading it in an empty box believes the field is
    // already filled in; the x's say "type a number of this length here".
    auto *phone = makeField(QStringLiteral("01xxxxxxxxx"));
    auto *address = makeField(QString());
    auto *note = makeField(QString());
    addLabelled(0, 0, S("الاسم", "Name"), name);
    addLabelled(0, 1, S("الهاتف", "Phone"), phone);
    addLabelled(1, 0, S("العنوان", "Address"), address);
    addLabelled(1, 1, S("ملاحظة", "Notes"), note);

    // What they actually bought, newest first, beside the fields rather than
    // under them. A pharmacy is asked "what did I take last time?" far more
    // often than "how much have I spent", and the panel could only answer the
    // second. Stacked under the fields it took the height the customer list
    // needs and cut the list to two rows; beside them both fit. It reads from
    // the same voided-excluded sales the two figures above are summed from, so
    // the rows and the totals cannot disagree.
    auto *historyBox = new QWidget;
    historyBox->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *historyLayout = new QVBoxLayout;
    historyLayout->setContentsMargins(0, 0, 0, 0);
    historyLayout->setSpacing(2);
    historyBox->setLayout(historyLayout);
    // Body size, like the list's own column headings: at the caption size the
    // madda in آخر is a speck, and on the same page as "آخر زيارة" the two words
    // read as two different words.
    auto *historyTitle = makeLabel(S("آخر المشتريات", "Recent purchases"), body, kMuted);
    historyLayout->addWidget(historyTitle);
    auto *history = new QTableWidget(0, 4);
    history->setFont(small);
    history->setHorizontalHeaderLabels({S("التاريخ", "Date"), S("الفاتورة", "Sale"),
                                        S("الأصناف", "Items"), S("الإجمالي", "Total")});
    history->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    history->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    history->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    history->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    history->setColumnWidth(0, 130);
    history->setColumnWidth(1, 55);
    history->setColumnWidth(2, 55);
    history->verticalHeader()->setVisible(false);
    history->verticalHeader()->setDefaultSectionSize(30);
    history->setSelectionMode(QAbstractItemView::NoSelection);
    history->setEditTriggers(QAbstractItemView::NoEditTriggers);
    history->setShowGrid(false);
    history->setAlternatingRowColors(true);
    history->setWordWrap(false);
    history->setStyleSheet(tableCss());
    history->horizontalHeader()->setMinimumSectionSize(50);
    history->horizontalHeader()->setFixedHeight(30);
    historyLayout->addWidget(history);
    auto *historyEmpty = makeLabel(S("لا مشتريات بعد.", "No purchases yet."), small, kMuted);
    historyLayout->addWidget(historyEmpty);
    historyLayout->addStretch(1);

    auto *detailRow = new QHBoxLayout;
    detailRow->setContentsMargins(0, 0, 0, 0);
    detailRow->setSpacing(16);
    // The purchases take the wider half: four columns of date, invoice, items
    // and money need the room, and a name, a phone, an address and a note do
    // not. Squeezed the other way the money column was cut off mid-figure.
    // The grid sits in a box with a stretch under it. Dropped straight into the
    // row it stretched with the panel: on a page with no list above it - a
    // search that matched nobody - the name, the phone, the address and the
    // note were spread over 300 pixels with the labels stranded above their
    // boxes, which reads as a form still loading.
    auto *fieldBox = new QWidget;
    fieldBox->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *fieldBoxLayout = new QVBoxLayout;
    fieldBoxLayout->setContentsMargins(0, 0, 0, 0);
    fieldBoxLayout->setSpacing(0);
    fieldBox->setLayout(fieldBoxLayout);
    fieldBoxLayout->addLayout(fieldGrid);
    fieldBoxLayout->addStretch(1);
    detailRow->addWidget(fieldBox, 10);
    detailRow->addWidget(historyBox, 9);
    panelLayout->addLayout(detailRow);

    auto *saveRow = new QWidget;
    // The row is a plain widget inside the white panel, and without this it
    // painted the window's own grey behind the button: a band that looked like
    // a disabled strip across the form.
    saveRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *saveLayout = new QHBoxLayout;
    saveLayout->setContentsMargins(0, 0, 0, 0);
    saveLayout->setSpacing(8);
    saveRow->setLayout(saveLayout);
    auto *saveButton = new QPushButton(S("احفظ", "Save"));
    saveButton->setFont(body);
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setMinimumHeight(32);
    saveButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " padding: 0 18px; font-weight: bold; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
        .arg(kPrimary.name(), kOnPrimary.name()));
    saveLayout->addWidget(saveButton, 0);
    saveLayout->addStretch(1);
    panelLayout->addWidget(saveRow);

    // The account: what the customer owes, and the two things a shop does about
    // it - put goods on the account, or take a payment against it.
    auto *accountRow = new QWidget;
    accountRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *accountLayout = new QHBoxLayout;
    accountLayout->setContentsMargins(0, 0, 0, 0);
    accountLayout->setSpacing(8);
    accountRow->setLayout(accountLayout);
    auto *accountLabel = makeLabel(QString(), small, kMuted);
    auto *accountAmount = formField(body, S("المبلغ", "Amount"));
    {
        const int needed =
            accountAmount->fontMetrics().horizontalAdvance(accountAmount->placeholderText()) + 40;
        accountAmount->setMinimumWidth(qMax(120, qMin(200, needed)));
        accountAmount->setMaximumWidth(qMax(120, qMin(200, needed)));
    }
    auto *chargeButton = new QPushButton(S("على الحساب", "Put on the account"));
    auto *payButton = new QPushButton(S("سجّل دفعة", "Record a payment"));
    for (QPushButton *button : {chargeButton, payButton}) {
        button->setFont(body);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(32);
        button->setStyleSheet(
            QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %1;"
                           " border-radius: 8px; padding: 0 16px; }"
                           "QPushButton:hover { background: %2; }"
                           "QPushButton:disabled { color: #9AA3AF; border-color: #C9CFD6; }")
                .arg(kInk.name(), kPaper.name()));
        button->setEnabled(false);
    }
    accountLayout->addWidget(accountLabel, 0);
    accountLayout->addWidget(accountAmount, 0);
    accountLayout->addWidget(chargeButton, 0);
    accountLayout->addWidget(payButton, 0);
    accountLayout->addStretch(1);
    panelLayout->addWidget(accountRow);
    auto *panelNote = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelNote);

    layout->addWidget(panel, 0);
    // No stretch under the panel: the customer list is the expanding thing on
    // this page now, and a stretch beside it split the slack with the list and
    // left half the screen empty under a card that stopped in the middle.
    // The form is not on the page until the clerk asks for it: an empty form
    // standing open under a "New customer" button reads as two ways to do the
    // same thing, and it takes the room the list needs.
    panel->setVisible(false);

    auto showCustomer = [state, panelTitle, panelMeta, panelNote, name, phone, address, note,
                         dataDir, accountRow, accountLabel, accountAmount, chargeButton,
                         payButton](const QJsonObject &customer) {
        if (customer.isEmpty()) {
            state->customerId.clear();
            setLeadText(panelTitle, S("عميل جديد", "New customer"));
            panelMeta->clear();
            panelNote->clear();
            name->clear();
            phone->clear();
            address->clear();
            note->clear();
            // Nothing to put on an account that does not exist yet: the row
            // waits until the record is saved. Open on a new customer, an
            // amount typed there was dropped by Save without a word.
            accountRow->setVisible(false);
            accountLabel->setText(S("على الحساب: لا شيء", "On the account: nothing"));
            accountAmount->clear();
            chargeButton->setEnabled(false);
            payButton->setEnabled(false);
            return;
        }
        {
            accountRow->setVisible(true);
            // The account is what the entries say it is: a customer with none
            // has nothing on it, and says so rather than showing a zero.
            const int owed = customer.value(QStringLiteral("owed_piasters")).toInt();
            accountLabel->setText(
                owed == 0 ? S("على الحساب: لا شيء", "On the account: nothing")
                          : S("على الحساب: %1 ج.م", "On the account: %1 EGP")
                                .arg(moneyText(owed)));
            accountAmount->clear();
            chargeButton->setEnabled(true);
            payButton->setEnabled(owed > 0);
        }
        state->customerId = customer.value(QStringLiteral("customer_id")).toString();
        setLeadText(panelTitle, customer.value(QStringLiteral("name")).toString());
        const int sales = customer.value(QStringLiteral("sale_count")).toInt();
        const int purchased = customer.value(QStringLiteral("purchased_piasters")).toInt();
        // Arabic counts in four forms and English has a singular: "4 مرة" is
        // wrong Arabic, and "1 purchases" is wrong English.
        // Each form is filled on its own, in its own language: "twice" carries
        // no count, so the money is that string's only placeholder. Chaining one
        // arg() pair across two languages put the count where the money goes.
        // A customer who has bought nothing is told so once, under the
        // "Recent purchases" heading that the sentence belongs to. Said here
        // as well it was the same five words twice inside one card, 45 pixels
        // apart.
        QString bought;
        if (sales == 0) {
            bought.clear();
        } else {
            const QString money = moneyText(purchased);
            if (g_lang == Lang::Arabic) {
                // A label and two figures, never a verb. "اشترى" is written for
                // a man and "اشترت" for a woman, and the name on the record does
                // not tell the program which one this customer is. The label
                // also starts the line with an Arabic word: a line that starts
                // with a digit has no strong Arabic character to set its
                // direction and painted backwards.
                bought = QStringLiteral("المشتريات: %1 · %2 ج.م").arg(sales).arg(money);
            } else {
                bought = QStringLiteral("Purchases: %1 · %2 EGP").arg(sales).arg(money);
            }
        }
        setLeadText(panelMeta, bought);
        name->setText(customer.value(QStringLiteral("name")).toString());
        phone->setText(customer.value(QStringLiteral("phone")).toString());
        address->setText(customer.value(QStringLiteral("address")).toString());
        note->setText(customer.value(QStringLiteral("note")).toString());
        panelNote->clear();
        Q_UNUSED(dataDir)
    };

    // The purchases themselves, from the same sales the two figures above are
    // summed from. A new customer has none and does not get an empty table: the
    // section is not on the page until there is something in it.
    auto fillHistory = [history, historyBox, historyTitle, historyEmpty, dataDir](const QString &customerId) {
        history->setRowCount(0);
        const bool known = !customerId.isEmpty();
        // The block stays in the row either way: it is what keeps the fields
        // from spreading across the whole panel for a customer who has bought
        // nothing, and its sentence is the answer to "what has she had?".
        historyBox->setVisible(known);
        historyTitle->setVisible(known);
        history->setVisible(false);
        historyEmpty->setVisible(false);
        if (!known)
            return;
        QJsonObject extra;
        extra.insert(QStringLiteral("customer_id"), customerId);
        extra.insert(QStringLiteral("limit"), 8);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("customer_history"), extra, &reply, &error)) {
            for (const QJsonValue &value : reply.value(QStringLiteral("sales")).toArray()) {
                const QJsonObject sale = value.toObject();
                const int row = history->rowCount();
                history->insertRow(row);
                const QString at = sale.value(QStringLiteral("posted_at")).toString();
                history->setItem(row, 0, new QTableWidgetItem(
                                             ltrIsolate(at.left(10)) + QStringLiteral(" ")
                                             + ltrIsolate(at.mid(11, 5))));
                history->setItem(row, 1, new QTableWidgetItem(QString::number(
                                             sale.value(QStringLiteral("number")).toInt())));
                history->setItem(row, 2, new QTableWidgetItem(QString::number(
                                             sale.value(QStringLiteral("line_count")).toInt())));
                history->setItem(row, 3, new QTableWidgetItem(
                                             moneyText(sale.value(QStringLiteral("total_piasters")).toInt())));
            }
        }
        // The table is as tall as what is in it, up to four purchases: a fixed
        // four-row box under two purchases painted two empty striped rows that
        // read as a list still loading.
        const int rows = qMin(4, history->rowCount());
        history->setFixedHeight(30 + qMax(1, rows) * 30 + 2);
        // A customer who has bought nothing gets the sentence, not a table with
        // its headings over an empty row.
        history->setVisible(history->rowCount() > 0);
        historyEmpty->setVisible(history->rowCount() == 0);
    };

    // The list row carries a name and a phone; what the shop needs under it -
    // how many times this person has bought and for how much - is in the
    // customer document, so selecting a row reads it rather than trusting the
    // row to be complete.
    auto loadCustomer = [showCustomer, fillHistory, panel, dataDir](const QString &customerId) {
        if (customerId.isEmpty()) {
            showCustomer(QJsonObject());
            fillHistory(QString());
            return;
        }
        QJsonObject extra;
        extra.insert(QStringLiteral("customer_id"), customerId);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("customer_get"), extra, &reply, &error)) {
            panel->setVisible(true);
            showCustomer(reply.value(QStringLiteral("customer")).toObject());
            fillHistory(customerId);
        }
    };

    auto postEntry = [state, accountAmount, panelNote, chargeButton, payButton, loadCustomer,
                      dataDir](const QString &kind) {
        if (state->customerId.isEmpty()) {
            panelNote->setText(S("اختر عميلًا أولًا.", "Pick a customer first."));
            return;
        }
        const QString typed = accountAmount->text().trimmed();
        int amount = 0;
        if (!parseMoneyText(typed, &amount) || amount < 1) {
            panelNote->setText(S("أدخل مبلغًا أكبر من صفر، مثل 25.50.",
                                 "Enter an amount greater than zero, as in 25.50."));
            return;
        }
        QJsonObject extra;
        extra.insert(QStringLiteral("customer_id"), state->customerId);
        extra.insert(QStringLiteral("kind"), kind);
        extra.insert(QStringLiteral("amount_piasters"), amount);
        extra.insert(QStringLiteral("request_key"),
                     requestKeyFor(QStringLiteral("customer_entry_save"), extra));
        QJsonObject reply;
        QString error;
        chargeButton->setEnabled(false);
        payButton->setEnabled(false);
        if (!serviceCall(dataDir, QStringLiteral("customer_entry_save"), extra, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            logBehindTheCounter("customer_entry_save refused", reason + error);
            if (reason.startsWith(QStringLiteral("ledger-payment-too-much")))
                panelNote->setText(S("الدفعة أكبر من المبلغ المطلوب على الحساب.",
                                     "The payment is more than is owed on the account."));
            else
                panelNote->setText(S("لم يُسجَّل المبلغ. جرّب مرة أخرى.",
                                     "The amount was not recorded. Try again."));
            loadCustomer(state->customerId);
            return;
        }
        forgetRequestKey(QStringLiteral("customer_entry_save"));
        const QJsonObject written = reply.value(QStringLiteral("entry")).toObject();
        // The panel is reloaded before the note speaks, so the balance on the
        // page and the sentence about it are the same fact.
        loadCustomer(state->customerId);
        panelNote->setText(
            kind == QLatin1String("charge")
                ? S("سُجّل على الحساب %1 ج.م. المطلوب الآن %2 ج.م.",
                    "Put %1 EGP on the account. Now owed: %2 EGP.")
                      .arg(moneyText(amount),
                           moneyText(written.value(QStringLiteral("owed_piasters")).toInt()))
                : S("سُجّلت دفعة %1 ج.م. المطلوب الآن %2 ج.م.",
                    "Payment of %1 EGP recorded. Now owed: %2 EGP.")
                      .arg(moneyText(amount),
                           moneyText(written.value(QStringLiteral("owed_piasters")).toInt())));
    };

    QObject::connect(chargeButton, &QPushButton::clicked, page,
                     [postEntry]() { postEntry(QStringLiteral("charge")); });
    QObject::connect(payButton, &QPushButton::clicked, page,
                     [postEntry]() { postEntry(QStringLiteral("payment")); });

    auto find = [results, emptyList, listTail, dataDir](const QString &text) {
        results->setRowCount(0);
        QJsonObject extra;
        extra.insert(QStringLiteral("query"), text);
        extra.insert(QStringLiteral("limit"), 30);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("customer_find"), extra, &reply, &error))
            return;
        for (const QJsonValue &value : reply.value(QStringLiteral("customers")).toArray()) {
            const QJsonObject customer = value.toObject();
            const int row = results->rowCount();
            results->insertRow(row);
            auto *nameItem = new QTableWidgetItem(customer.value(QStringLiteral("name")).toString());
            nameItem->setData(Qt::UserRole, customer);
            results->setItem(row, 0, nameItem);
            const QString phoneText = customer.value(QStringLiteral("phone")).toString();
            // A walk-in whose name was written down has no phone; a dash says
            // "none given" where an empty cell reads as a column still loading.
            auto *phoneItem = new QTableWidgetItem(
                phoneText.isEmpty() ? QStringLiteral("\u2014") : ltrIsolate(phoneText));
            phoneItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 1, phoneItem);
            auto *countItem = new QTableWidgetItem(
                QString::number(customer.value(QStringLiteral("sale_count")).toInt()));
            countItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 2, countItem);
            const QString lastAt = customer.value(QStringLiteral("last_purchase_at")).toString();
            auto *lastItem = new QTableWidgetItem(
                lastAt.isEmpty() ? QStringLiteral("\u2014") : ltrIsolate(lastAt.left(10)));
            lastItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 3, lastItem);
        }
        const bool any = results->rowCount() > 0;
        results->setVisible(any);
        // An empty book and a search that matched nobody are two different
        // sentences: telling a clerk with "zzz" in the box that no customer has
        // ever been recorded is not true, and it reads as the book being lost.
        setLeadText(emptyList,
                    text.trimmed().isEmpty()
                        ? S("لا يوجد عميل مسجّل بعد: اكتب اسمًا في البحث أو أضف عميلًا جديدًا.",
                            "No customer recorded yet: search by name, or add a new one.")
                        : S("لا يوجد عميل بهذا الاسم أو هذا الهاتف.",
                            "No customer with that name or phone."));
        emptyList->setVisible(!any);
        listTail->setVisible(!any);
    };

    QObject::connect(results, &QTableWidget::cellClicked, page,
                     [loadCustomer, results](int row, int) {
                         if (auto *item = results->item(row, 0))
                             loadCustomer(item->data(Qt::UserRole).toJsonObject()
                                              .value(QStringLiteral("customer_id")).toString());
                     });

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    QObject::connect(debounce, &QTimer::timeout, page, [find, search]() { find(search->text()); });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });

    QObject::connect(newButton, &QPushButton::clicked, page,
                     [showCustomer, fillHistory, panel, name]() {
                         panel->setVisible(true);
                         showCustomer(QJsonObject());
                         fillHistory(QString());
                         name->setFocus();
                     });

    QObject::connect(saveButton, &QPushButton::clicked, page,
                     [state, name, phone, address, note, panelNote, find, search, showCustomer,
                      fillHistory, dataDir, saveButton]() {
                         if (name->text().trimmed().isEmpty()) {
                             setLeadText(panelNote, S("الاسم مطلوب: عميل بلا اسم لا يمكن البحث عنه.",
                                                  "A name is required: a customer with no name "
                                                  "cannot be found again."));
                             return;
                         }
                         QJsonObject extra;
                         if (!state->customerId.isEmpty())
                             extra.insert(QStringLiteral("customer_id"), state->customerId);
                         extra.insert(QStringLiteral("name"), name->text().trimmed());
                         extra.insert(QStringLiteral("phone"), phone->text().trimmed());
                         extra.insert(QStringLiteral("address"), address->text().trimmed());
                         extra.insert(QStringLiteral("note"), note->text().trimmed());
                         extra.insert(QStringLiteral("request_key"),
                                      requestKeyFor(QStringLiteral("customer_save"), extra));
                         QJsonObject reply;
                         QString error;
                         saveButton->setEnabled(false);
                         const bool ok = serviceCall(dataDir, QStringLiteral("customer_save"), extra,
                                                     &reply, &error)
                                         && reply.value(QStringLiteral("status")).toString()
                                                == QLatin1String("ok");
                         saveButton->setEnabled(true);
                         if (!ok) {
                             const QString reason =
                                 reply.value(QStringLiteral("reason")).toString();
                             if (reason.startsWith(QStringLiteral("phone-in-use"))) {
                                 setLeadText(panelNote,
                                     S("هذا الهاتف مسجّل لعميل آخر: افتحه من القائمة بدل إنشاء "
                                       "سجل ثانٍ لنفس الشخص.",
                                       "That phone is already another customer's: open it from "
                                       "the list instead of making a second record for the same "
                                       "person."));
                             } else {
                                 logBehindTheCounter("customer_save refused", reason + error);
                                 setLeadText(panelNote, S("لم يُحفظ العميل. جرّب مرة أخرى.",
                                                      "The customer was not saved. Try again."));
                             }
                             return;
                         }
                         forgetRequestKey(QStringLiteral("customer_save"));
                         showCustomer(reply.value(QStringLiteral("customer")).toObject());
                         fillHistory(state->customerId);
                         find(search->text());
                         // A save that landed says so, in words, where the form
                         // was: the panel reloading is not the same as being
                         // told the record is kept.
                         setLeadText(panelNote,
                                     S("حُفظ العميل.", "The customer was saved."));
                     });

    showCustomer(QJsonObject());
    find(QString());
    return page;
}

// What the till says when the service refuses. The code is for whoever reads
// the log; the person in front of the screen is a pharmacist at a counter, and
// "out-of-stock:12a4fc75-...:1:2" tells him nothing he can act on. Every code
// the till can bring up has a sentence, and the raw code always goes to the log
// so nothing is lost when the sentence is all he sees.
QString tillMessage(const QString &error)
{
    // A service that did not answer is not the shop refusing the work. The
    // sentence for it was written where the failure was known, and it is passed
    // through here rather than being turned into "nothing was saved".
    if (error.startsWith(QLatin1String("transport:")))
        return error.mid(10);
    const QStringList parts = error.split(QLatin1Char(':'));
    const QString code = parts.value(0);
    auto arg = [&parts](int index) { return parts.value(index); };
    if (code == QLatin1String("out-of-stock"))
        return S("المتاح من هذا الصنف %1 فقط، والكمية المطلوبة %2.",
                 "Only %1 of this item is on the shelf and the line asks for %2.")
            .arg(arg(2), arg(3));
    if (code == QLatin1String("stock-expired"))
        return S("كل دفعات هذا الصنف منتهية الصلاحية.", "Every batch of this item has expired.");
    if (code == QLatin1String("lot-sum"))
        return S("مجموع الدفعات %1 والكمية المطلوبة %2.", "The batches add up to %1 and the line is %2.")
            .arg(arg(2), arg(3));
    if (code == QLatin1String("lot-short"))
        return S("هذه الدفعة فيها %1 والمطلوب منها %2.", "That batch holds %1 and the split asks it for %2.")
            .arg(arg(3), arg(4));
    if (code == QLatin1String("lot-expired"))
        return S("هذه الدفعة منتهية الصلاحية.", "That batch has expired.");
    if (code == QLatin1String("lot-not-on-shelf"))
        return S("هذه الدفعة ليست في مخزون هذا الصنف.", "That batch is not on this item's shelf.");
    if (code == QLatin1String("lot-not-counted"))
        return S("هذا الصنف لم تُحصَ دفعاته في المخزون.",
                 "This item has no counted batches in the stock.");
    if (code == QLatin1String("lot-twice"))
        return S("الدفعة نفسها مكررة في التوزيع.", "The same batch is in the split twice.");
    if (code == QLatin1String("override-needs-reason"))
        return S("اختر سببًا لصرف دفعة غير الأقرب انتهاءً.",
                 "Choose a reason for taking a batch other than the nearest expiry.");
    if (code == QLatin1String("unknown-medicine"))
        return S("هذا الصنف لم يعد في الكتالوج.", "This item is no longer in the catalogue.");
    if (code == QLatin1String("bad-quantity"))
        return S("الكمية في هذا السطر غير صحيحة.", "The quantity on that line is not valid.");
    if (code == QLatin1String("day-closed"))
        return S("يوم هذه الفاتورة مغلق، فلا تُلغى بعده. أرجع الأصناف في فاتورة إرجاع بتاريخ اليوم.",
                 "The day this sale belongs to is closed, so it cannot be voided now. Give the "
                 "items back on a return dated today.");
    if (code == QLatin1String("empty-payment"))
        return S("لم يُدخل أي مبلغ مدفوع.", "No payment has been entered.");
    if (code == QLatin1String("payment-sum") || code == QLatin1String("payment-short")
        || code == QLatin1String("payment-over"))
        return S("المدفوع لا يطابق إجمالي الفاتورة.", "The payment does not come to the invoice total.");
    if (code == QLatin1String("duplicate-payment"))
        return S("طريقة الدفع نفسها مكررة.", "The same payment method is in twice.");
    if (code == QLatin1String("unsupported-payment"))
        return S("هذه ليست طريقة دفع يقبلها البرنامج.",
                 "That is not a payment method this till takes.");
    if (code == QLatin1String("card-not-exact"))
        return S("مبلغ البطاقة يجب أن يطابق المدفوع بالبطاقة تمامًا.",
                 "The card amount has to match the card payment exactly.");
    if (code == QLatin1String("card-type"))
        return S("اختر نوع البطاقة.", "Choose the card type.");
    if (code == QLatin1String("unknown-customer"))
        return S("هذا العميل لم يعد مسجلًا.", "That customer is no longer on file.");
    if (code == QLatin1String("over-return"))
        return S("هذا أكثر مما بيع في هذا السطر.", "That is more than was sold on this line.");
    if (code == QLatin1String("unknown-line"))
        return S("هذا السطر لم يعد في الفاتورة.", "That line is no longer on the invoice.");
    if (code == QLatin1String("give-back-to-lot"))
        return S("تعذّر إرجاع الكمية إلى دفعاتها.", "The returned units could not go back to their batches.");
    // Everything else is storage: the sale did not save. The cashier's move is
    // to try again, and then to restart the program, not to read a code.
    qWarning("till refused: %s", qPrintable(error));
    return S("لم يُحفظ شيء. أعد المحاولة، فإن تكرر الأمر فأعد تشغيل البرنامج.",
             "Nothing was saved. Try again, and if it keeps happening restart the program.");
}

// The batches an invoice line will take, nearest expiry first, as the service
// plans them. The plan is asked for, never recomputed here: posting asks the
// same function, so what the till shows the cashier is what leaves the shelf.
// What the shelf says about a medicine's boxes, and which of three answers it
// really is. An empty list used to stand for all three - the service did not
// answer, the medicine is not counted in boxes at all, and it is counted but has
// no boxes - so the panel under the invoice could name a medicine with two boxes
// and say it had none. A sentence at the till has to be true, so the caller is
// told which case it is holding.
struct LotPreview
{
    bool read = false;      // the service answered
    bool tracked = false;   // the medicine is counted in boxes
    QJsonArray lots;
};

LotPreview previewLots(const QString &dataDir, const QString &medicineId, int quantity)
{
    LotPreview preview;
    QJsonObject extra;
    extra.insert(QStringLiteral("medicine_id"), medicineId);
    extra.insert(QStringLiteral("quantity"), quantity);
    QJsonObject reply;
    QString error;
    if (!serviceCall(dataDir, QStringLiteral("preview_allocation"), extra, &reply, &error)) {
        logBehindTheCounter("preview_allocation failed", error);
        return preview;
    }
    preview.read = true;
    const QJsonObject allocation = reply.value(QStringLiteral("allocation")).toObject();
    preview.tracked = allocation.value(QStringLiteral("tracked")).toBool();
    if (preview.tracked)
        preview.lots = allocation.value(QStringLiteral("lots")).toArray();
    return preview;
}

// "B-1 x3 · 2027-05-01  B-2 x2 · 2027-09-01": the boxes and how many come out
// of each. The plan and a plan the cashier chose himself are written by the
// same code, so the line reads the same way whichever it is.
QString lotsText(const QJsonArray &lots)
{
    QStringList parts;
    for (const QJsonValue &value : lots) {
        const QJsonObject lot = value.toObject();
        const int take = lot.value(QStringLiteral("take")).toInt();
        if (take <= 0)
            continue;
        const QString batch = lot.value(QStringLiteral("batch")).toString();
        const QString expiry = lot.value(QStringLiteral("expiry_date")).toString();
        const QString name = batch.isEmpty() ? S("بلا رقم", "no batch") : batch;
        parts.append(expiry.isEmpty() ? QStringLiteral("%1 x%2").arg(name).arg(take)
                                      : QStringLiteral("%1 x%2 · %3").arg(name).arg(take).arg(expiry));
    }
    return parts.join(QStringLiteral("  "));
}

QString batchPlanText(const QString &dataDir, const QString &medicineId, int quantity)
{
    return lotsText(previewLots(dataDir, medicineId, quantity).lots);
}

QWidget *buildTill(const QFont &heading, const QFont &body, const QFont &small, const QString &dataDir,
                   const Handshake &handshake)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(dawak::metrics::PanelPadding, dawak::metrics::Space + 4,
                               dawak::metrics::PanelPadding, dawak::metrics::Space + 4);
    layout->setSpacing(dawak::metrics::Space);
    page->setLayout(layout);

    auto state = QSharedPointer<TillState>::create();
    // The catalogue is built before the invoice, so the row click has to reach a
    // render function that does not exist yet. One indirection, filled in below.
    auto renderFn = QSharedPointer<std::function<void()>>::create();
    // The batch panel draws from the same state as the invoice, and it is
    // defined after render: one indirection, filled in below.
    auto renderBatchesFn = QSharedPointer<std::function<void()>>::create();

    auto *medicines = new QWidget;
    styleBox(medicines, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                                 .arg(kPanel.name(), kRule.name()));
    auto *medLayout = new QVBoxLayout;
    // Six pixels above and below the box, not twelve: the batch panel under the
    // invoice needs the height, and the card is a box with a card around it.
    medLayout->setContentsMargins(14, 3, 14, 3);
    medLayout->setSpacing(8);
    medicines->setLayout(medLayout);
    // No heading over the box: the page already says which screen this is, and
    // the invoice below needs every pixel the title would take.

    auto *search = new QLineEdit;
    // Named, because the window now has more than one text field and --search
    // has to land in this one, not in the first field the tree happens to offer.
    search->setObjectName(QStringLiteral("medicineSearch"));
    search->setFont(body);
    search->setPlaceholderText(S("ابحث بالاسم أو الباركود", "Search by name or barcode"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px; "
                                         "padding: 4px;")
                              .arg(kRule.name()));
    medLayout->addWidget(search);
    alignFieldForLanguage(search);

    // The same six-column grid the products and inventory screens use, with the
    // barcode column kept: a barcode can be read off the list when the scanner
    // fails. It appears under the search box only when there is something to
    // list, so the invoice stays the body of the page.
    auto *resultsModel = new MedicineGridModel(false, page);
    auto *results = new QTableView(page);
    results->setFont(body);
    results->setModel(resultsModel);
    results->setItemDelegate(new MedicineGridDelegate(false, results));
    results->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto *tillHeader = new MedicineGridHeader(false, results);
    tillHeader->setFont(small);
    tillHeader->setDefaultAlignment(Qt::AlignCenter);
    tillHeader->setMinimumHeight(34);
    results->setHorizontalHeader(tillHeader);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setWordWrap(false);
    results->setAlternatingRowColors(true);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(gridRowHeight(results->font()));
    results->horizontalHeader()->setMinimumSectionSize(30);
    results->horizontalHeader()->setSectionResizeMode(MedicineGridModel::NameColumn,
                                                      QHeaderView::Stretch);
    for (int column : {int(MedicineGridModel::NumberColumn),
                       int(MedicineGridModel::QuantityColumn),
                       int(MedicineGridModel::DiscountColumn),
                       int(MedicineGridModel::ExpiryColumn),
                       int(MedicineGridModel::BarcodeColumn)})
        results->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    results->setColumnWidth(MedicineGridModel::NumberColumn, 44);
    results->setColumnWidth(MedicineGridModel::QuantityColumn, 150);
    results->setColumnWidth(MedicineGridModel::DiscountColumn, 96);
    results->setColumnWidth(MedicineGridModel::ExpiryColumn, expiryColumnWidth(results->font()));
    results->setColumnWidth(MedicineGridModel::BarcodeColumn, 132);
    results->setStyleSheet(tableCss());
    results->setVisible(false);

    // The answer to the box is a card of its own, between the box and the
    // invoice. It used to float over the invoice, starting just under the
    // "Current invoice" heading, so the results read as the invoice's own table
    // and the invoice's totals closed the results list: one table with two
    // owners, and the results cut off mid-row where the totals began.
    auto *resultsCard = new QWidget;
    styleBox(resultsCard, QStringLiteral("background: %1; border: 1px solid %2;"
                                         " border-radius: 10px;")
                              .arg(kPanel.name(), kRule.name()));
    auto *resultsLayout = new QVBoxLayout;
    resultsLayout->setContentsMargins(10, 6, 10, 6);
    resultsLayout->setSpacing(4);
    resultsCard->setLayout(resultsLayout);
    auto *resultsTitle = new QLabel(S("نتائج البحث", "Search results"));
    resultsTitle->setFont(preview::face(15, QFont::DemiBold, true));
    resultsTitle->setStyleSheet(QStringLiteral("color: %1;").arg(preview::kInkDeep.name()));
    resultsTitle->setAlignment(leadAlign(S("نتائج البحث", "Search results")));
    resultsTitle->setObjectName(QStringLiteral("resultsTitle"));
    resultsLayout->addWidget(resultsTitle);
    resultsLayout->addWidget(results);
    auto *listFooter = makeLabel(QString(), small, kMuted);
    listFooter->setVisible(false);
    resultsLayout->addWidget(listFooter);
    resultsCard->setVisible(false);

    auto addToCart = [state, renderFn, page, heading, body, small, dataDir](const CatalogueRow &row) {
        // A medicine whose price was never recorded is not a free medicine. The
        // till asks for the price once, saves it onto the medicine, and rings the
        // line at it; cancelling rings nothing and writes nothing.
        int unitPiasters = row.pricePiasters;
        if (!row.priceKnown || unitPiasters <= 0) {
            unitPiasters = showPriceForm(page, heading, body, small, dataDir, row.name, row.nameEn,
                                         row.id);
            if (unitPiasters <= 0)
                return;
        }
        for (int index = 0; index < state->lines.size(); ++index) {
            if (state->lines[index].medicineId != row.id)
                continue;
            ++state->lines[index].quantity;
            // The line the cashier just touched is the line the batch panel
            // follows, so choosing an item shows its lots without another click.
            state->selectedLine = index;
            if (*renderFn)
                (*renderFn)();
            return;
        }
        CartLine line;
        line.medicineId = row.id;
        line.nameAr = row.name;
        line.nameEn = row.nameEn;
        line.unitAr = row.unit;
        line.unitEn = row.unitEn;
        line.unitPiasters = unitPiasters;
        line.nameArShared = row.nameArShared;
        line.quantity = 1;
        state->lines.append(line);
        state->selectedLine = state->lines.size() - 1;
        if (renderFn->operator bool())
            (*renderFn)();
    };

    // A click on a row adds it. The whole row is the target, because a
    // pharmacist aiming at a small button between customers misses it.
    QObject::connect(results, &QTableView::clicked, page,
                     [resultsModel, addToCart, search](const QModelIndex &index) {
                         if (!index.isValid())
                             return;
                         addToCart(resultsModel->rowAt(index.row()));
                         search->clear();
                         search->setFocus();
                     });

    // A barcode scanner types the digits and presses Enter. The list of what the
    // last search returned is kept here so Enter can add the one row it found,
    // and so every add clears the box for the next scan. Without this a second
    // scan landed on the end of the first barcode and found nothing.
    auto currentRows = std::make_shared<QVector<CatalogueRow>>();

    // The invoice's empty state stays where it is: the answer now has its own
    // card above the invoice and nothing is drawn over anything.
    auto emptyState = QSharedPointer<QVector<QWidget *>>::create();
    // Whether the answer to the box is open. The batch panel stands down while
    // it is: both live under the invoice and neither is read with the other.
    auto searchOpen = QSharedPointer<bool>::create(false);
    // How many rows the answer's card can show, and the function that measures
    // it against the page once the invoice and the batch panel exist.
    auto shownRows = QSharedPointer<int>::create(0);
    auto fitResults = QSharedPointer<std::function<void()>>::create();
    auto fitting = QSharedPointer<bool>::create(false);
    auto preciseFit = QSharedPointer<bool>::create(false);

    auto rebuild = [resultsModel, results, resultsCard, listFooter, dataDir, currentRows, search,
                    page, shownRows, fitResults, searchOpen](const QString &text) {
        QVector<CatalogueRow> rows;
        int catalogueSize = 0;
        QString error;
        if (!searchCatalogue(dataDir, text, kCataloguePage, &rows, &catalogueSize, &error)) {
            resultsModel->setRows(QVector<CatalogueRow>());
            results->setVisible(false);
            resultsCard->setVisible(true);
            listFooter->setVisible(true);
            logBehindTheCounter("catalogue_search failed", error);
            listFooter->setText(S("لا تُقرأ قائمة الأدوية بدون الخدمة. أعد تشغيل البرنامج.",
                                  "The medicine list cannot be read without the service. "
                                  "Restart the program."));
            *shownRows = 0;
            if (*fitResults)
                (*fitResults)();
            return;
        }
        *currentRows = rows;
        resultsModel->setRows(rows);
        // The answer is a card of its own under the box: the invoice under it
        // keeps its heading, its lines and its totals to itself, and the card is
        // there exactly while there is something in the box to answer.
        const bool asked = !text.trimmed().isEmpty();
        // While the answer is open it takes the batch panel's place: that panel
        // is the lots of the selected line, and nobody reads those while typing
        // a search. It is back the moment an item is chosen and the box clears,
        // and the answers get five rows instead of three.
        *searchOpen = asked;
        if (QWidget *panel = page->findChild<QWidget *>(QStringLiteral("batchPanel")))
            panel->setVisible(!asked);
        *shownRows = qMin(8, int(rows.size()));
        results->setVisible(asked && !rows.isEmpty());
        resultsCard->setVisible(asked);
        listFooter->setVisible(asked);
        const bool tillEnglish = g_lang != Lang::Arabic;
        const QString listTotalPhrase =
            tillEnglish ? dawak::shared::englishCount(catalogueSize, "item", "items")
                        : dawak::shared::arabicCount(catalogueSize, "صنف واحد", "صنفين", "أصناف",
                                                     "صنفًا");
        listFooter->setText(rows.isEmpty()
                                ? S("لا يوجد دواء يطابق هذا البحث · الكتالوج فيه %1.",
                                    "no medicine matches that search · the catalogue holds %1.")
                                      .arg(listTotalPhrase)
                                : S("معروض %1 من %2 في الكتالوج · انقر الصنف لإضافته إلى "
                                    "الفاتورة.",
                                    "showing %1 of %2 in the catalogue · click an item to add it "
                                    "to the invoice.")
                                      .arg(rows.size())
                                      .arg(listTotalPhrase));
        if (*fitResults)
            (*fitResults)();
    };

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    // rebuild is copied, not referenced: the lambda lives on as long as the
    // timer, and a reference to a stack lambda dangles the moment buildTill
    // returns.
    QObject::connect(debounce, &QTimer::timeout, page, [rebuild, search]() { rebuild(search->text()); });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });
    // Enter takes the single row the scan found. More than one row means the
    // text was a name, not a barcode, and the shopkeeper picks from the list.
    QObject::connect(search, &QLineEdit::returnPressed, page,
                     [currentRows, addToCart, search]() {
                         if (currentRows->size() == 1) {
                             addToCart(currentRows->at(0));
                             search->clear();
                         } else if (currentRows->isEmpty()) {
                             // An unknown code leaves its text selected rather
                             // than sitting under the cursor: a scanner sends
                             // the next barcode a second later and there is
                             // nobody at the keyboard to clear the box, so an
                             // unknown code would poison every scan after it.
                             search->selectAll();
                         }
                     });
    rebuild(QString());
    // The list is placed in page coordinates, and the page has no coordinates
    // until it has been laid out: the first pass ran before the window was
    // shown and put the list over the invoice's caption. One pass after the
    // event loop starts places it where it belongs.
    QTimer::singleShot(0, page, [rebuild, search]() { rebuild(search->text()); });

    // Joa's till, in his order: the search box at the top, the list under it
    // when there is something to list, and the invoice as the body of the page.
    // The invoice is not a side panel: side by side, the six columns and the
    // invoice fought over 1100 px and the list lost its last column.
    medicines->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    layout->addWidget(medicines);
    // The answer to the box, between the box and the invoice, in its own card.
    layout->addWidget(resultsCard, 0);

    auto *invoice = new QWidget;
    styleBox(invoice, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 10px;")
                               .arg(kPanel.name(), kRule.name()));
    auto *invLayout = new QVBoxLayout;
    // A till's invoice panel is short and everything in it has to fit: the
    // lines get the height, so the blocks under them are tight.
    invLayout->setContentsMargins(10, 4, 10, 4);
    invLayout->setSpacing(2);
    invoice->setLayout(invLayout);
    // Every other caption on the page centres, and so does this one. It also
    // keeps its place when the invoice is empty: it used to be covered by the
    // floating result list, so the panel's heading appeared only once a line
    // was in it and the page moved under the cashier's hand.
    // The panel's own name, on the card's leading edge: the page's title is in
    // the header strip, and a second centred heading inside a card is the old
    // shape, not this one.
    auto *invoiceTitle = new QLabel(S("الفاتورة الحالية", "Current invoice"));
    invoiceTitle->setFont(preview::face(15, QFont::DemiBold, true));
    invoiceTitle->setStyleSheet(QStringLiteral("color: %1;").arg(preview::kInkDeep.name()));
    invoiceTitle->setAlignment(leadAlign(S("الفاتورة الحالية", "Current invoice")));
    invoiceTitle->setObjectName(QStringLiteral("invoiceTitle"));
    invLayout->addWidget(invoiceTitle);

    // The lines scroll on their own so a long invoice can never push into the
    // totals block; the totals keep their own row whatever the line count is.
    auto *lineArea = new QScrollArea;
    lineArea->setWidgetResizable(true);
    lineArea->setFrameShape(QFrame::NoFrame);
    lineArea->setStyleSheet(QStringLiteral("background: transparent;"));
    lineArea->viewport()->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *linesWidget = new QWidget;
    styleBox(linesWidget, QStringLiteral("background: transparent;"));
    auto *linesLayout = new QVBoxLayout;
    linesLayout->setContentsMargins(0, 0, 0, 0);
    linesLayout->setSpacing(6);
    linesWidget->setLayout(linesLayout);
    lineArea->setWidget(linesWidget);
    // A vertical scrollbar for a long invoice, and never a horizontal one: a
    // sideways scrollbar at a till hides a line's total and eats the height the
    // lines need. The name wraps inside its own column instead.
    lineArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lineArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // The invoice is the body of the page now, so the lines get the room that is
    // left after the search box and the results: a floor of two lines keeps the
    // totals and the button on the panel instead of overflowing it.
    lineArea->setMinimumHeight(72);
    // The invoice lines are a group of their own, framed the way the payment
    // rows are framed below them: the panel then reads as title, lines, totals,
    // payment, button, and a cashier can see where one block ends.
    auto *linesBlock = new QWidget;
    styleBox(linesBlock, QStringLiteral("background: #FFFFFF; border: 1px solid %1;"
                                        " border-radius: 8px;")
                             .arg(kRule.name()));
    auto *linesBlockLayout = new QVBoxLayout;
    linesBlockLayout->setContentsMargins(0, 0, 0, 0);
    linesBlockLayout->setSpacing(0);
    linesBlock->setLayout(linesBlockLayout);
    linesBlockLayout->addWidget(lineArea);
    invLayout->addWidget(linesBlock, 1);

    // Whole rows only. The frame takes a multiple of the row height and the
    // spare pixels stay as padding under the list, the way the day's list does
    // it: a half line at the fold reads as a broken frame, and Joa's rule is
    // that nothing clips. The row height is the tallest row the cart draws, so
    // it is known only after the lines are built; render sets it and calls the
    // snap, and the frame calls it again whenever it is resized.
    auto lineRow = QSharedPointer<int>::create(72);
    auto snapLines = QSharedPointer<std::function<void()>>::create();
    *snapLines = [lineArea, linesBlock, lineRow, linesLayout]() {
        // The row height is measured from the rows themselves once the layout
        // has run: Cairo's line height makes a row a few pixels taller than its
        // size hint, and a multiple that is even one pixel short cuts the row it
        // was meant to fit.
        int row = qMax(1, *lineRow);
        for (int i = 0; i < linesLayout->count(); ++i) {
            QLayoutItem *item = linesLayout->itemAt(i);
            if (item && item->widget() && item->widget()->isVisible())
                row = qMax(row, qMax(item->widget()->height(),
                                     item->widget()->sizeHint().height()));
        }
        const int inner = linesBlock->height() - 2;
        const int snapped = qMax(qMax(row, lineArea->minimumHeight()), (inner / row) * row);
        if (lineArea->maximumHeight() != snapped)
            lineArea->setMaximumHeight(snapped);
    };
    linesBlock->installEventFilter(new ResizeFilter(linesBlock, [snapLines]() { (*snapLines)(); }));

    auto *totals = new QWidget;
    styleBox(totals, QStringLiteral("background: #FFFFFF; border: 1px solid %1; border-radius: 8px;")
                         .arg(kRule.name()));
    auto *totalsLayout = new QVBoxLayout;
    totalsLayout->setContentsMargins(12, 2, 12, 2);
    totalsLayout->setSpacing(1);
    totals->setLayout(totalsLayout);
    QLabel *itemsValue = nullptr;
    QLabel *unitsValue = nullptr;
    QLabel *totalValue = nullptr;
    auto addTotalRow = [totalsLayout, body, heading](const QString &name, QLabel **valueOut,
                                                     bool strong) {
        auto *row = new QWidget;
        auto *rowLayout = new QHBoxLayout;
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(12);
        row->setLayout(rowLayout);
        // The figure row is as tall as the type it draws. The total is set in
        // the heading face, and an 18 px row cut the bottom off its band.


        // The totals are their own two columns - the name and the figure at
        // the far edge - so they do not reserve the form's label column: a
        // bordered empty cell beside the figure is not a column, it is a hole.
        auto *nameLabel = makeLabel(name, strong ? heading : body, strong ? kInk : kMuted);
        nameLabel->setWordWrap(false);
        // The figure has its own column with a floor width, so a long label
        // and a long amount never share the same pixels.
        auto *valueLabel = makeLabel(QStringLiteral("0"), strong ? heading : body, kInk,
                                     leadAlign(QStringLiteral("0")));
        valueLabel->setWordWrap(false);
        valueLabel->setMinimumWidth(110);
        rowLayout->addWidget(nameLabel, 1);
        rowLayout->addWidget(valueLabel, 0);
        // The row is as tall as the type it draws, measured from the labels
        // themselves: the Arabic face is taller than the Latin one, and a fixed
        // 18 cut the bottom off the figure's band.
        // A few pixels past the hint: the Arabic face draws below its own
        // metrics line, and a row exactly as tall as the hint cut the bottom of
        // the total's letters.
        row->setFixedHeight(qMax(nameLabel->sizeHint().height(),
                                 valueLabel->sizeHint().height()) + 4);
        totalsLayout->addWidget(row);
        *valueOut = valueLabel;
    };
    // The two counts share a row. At 1024x768 the invoice has to hold its
    // lines, the totals, the customer, the payment and the button, and two
    // full-width rows for two small numbers cost the invoice a whole line once
    // the batch panel took the height under it.
    {
        auto *row = new QWidget;
        auto *rowLayout = new QHBoxLayout;
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(6);
        row->setLayout(rowLayout);
        auto addPair = [rowLayout, body](const QString &name, QLabel **valueOut) {
            auto *nameLabel = makeLabel(name, body, kMuted);
            nameLabel->setWordWrap(false);
            auto *valueLabel = makeLabel(QStringLiteral("0"), body, kInk,
                                         leadAlign(QStringLiteral("0")));
            valueLabel->setWordWrap(false);
            valueLabel->setMinimumWidth(28);
            rowLayout->addWidget(nameLabel, 0);
            rowLayout->addWidget(valueLabel, 0);
            *valueOut = valueLabel;
            return qMax(nameLabel->sizeHint().height(), valueLabel->sizeHint().height());
        };
        const int first = addPair(S("عدد الأصناف", "Items"), &itemsValue);
        rowLayout->addStretch(1);
        const int second = addPair(S("الكمية", "Quantity"), &unitsValue);
        row->setFixedHeight(qMax(first, second) + 4);
        totalsLayout->addWidget(row);
    }
    addTotalRow(S("الإجمالي", "Total"), &totalValue, true);
    invLayout->addWidget(totals);

    // Who the sale is for. A phone typed here finds the customer the shop
    // already knows; leaving it empty is the ordinary walk-in sale.
    auto *customerRow = new QWidget;
    auto *customerLayout = new QHBoxLayout;
    customerLayout->setContentsMargins(0, 0, 0, 0);
    customerLayout->setSpacing(8);
    customerRow->setLayout(customerLayout);
    auto *customerField = new QLineEdit;
    customerField->setFont(body);
    customerField->setPlaceholderText(S("العميل: هاتف أو اسم", "Customer: phone or name"));
    // The field keeps room for its whole prompt in either language: in English
    // "Customer: phone or name" was being cut to "Customer: pho...".
    customerField->setMinimumWidth(210);
    // The field takes the row: the prompt was cut to "Customer: phone or na...".
    customerField->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    customerField->setFixedHeight(30);
    customerRow->setFixedHeight(30);
    customerField->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                                " border-radius: 4px; padding: 6px;")
                                     .arg(kRule.name()));
    auto *customerLabel = makeLabel(QString(), small, kMuted);
    customerLabel->setWordWrap(false);
    // The field starts where the amount fields start: the customer row is a
    // form row too, and its label column is empty because the prompt is inside
    // the field.
    auto *customerSpacer = new QWidget;
    customerSpacer->setFixedWidth(dawak::metrics::FormLabelWidth);
    // The spacer goes in first, so in a right-to-left window it lands on the
    // right - the label column - and the field starts in the field column like
    // the amount fields below it.
    customerLayout->addWidget(customerSpacer, 0);
    customerLayout->addWidget(customerField, 1);
    customerLayout->addWidget(customerLabel, 0);
    invLayout->addWidget(customerRow);

    // How the sale is paid for. Three buttons, not a drop-down: the cashier's
    // hand is at the counter and a payment method is one tap, not two. Card and
    // mixed exist because a customer can put part of the money on a card; the
    // change is always the cash part's, because a card cannot give change.
    auto *methodRow = new QWidget;
    auto *methodLayout = new QHBoxLayout;
    methodLayout->setContentsMargins(0, 0, 0, 0);
    methodLayout->setSpacing(6);
    methodRow->setLayout(methodLayout);
    auto *methodLabel = makeLabel(S("الدفع", "Payment"), body, kInk);
    methodLabel->setWordWrap(true);
    methodLabel->setFixedWidth(dawak::metrics::FormLabelWidth);
    methodLayout->addWidget(methodLabel, 0);
    auto makeMethodButton = [methodLayout, body](const QString &text) {
        auto *button = new QPushButton(text);
        button->setFont(body);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(28);
        button->setStyleSheet(QStringLiteral(
            "QPushButton { background: #fff; color: %1; border: 1px solid %2; border-radius: 4px;"
            " padding: 0 10px; }"
            "QPushButton:checked { background: %3; color: #fff; border-color: %3; }")
                                  .arg(kInk.name(), kRule.name(), kAccent.name()));
        methodLayout->addWidget(button, 0);
        return button;
    };
    auto *cashButton = makeMethodButton(S("نقدًا", "Cash"));
    auto *cardButton = makeMethodButton(S("بطاقة", "Card"));
    auto *mixedButton = makeMethodButton(S("مختلط", "Mixed"));
    auto *methodGroup = new QButtonGroup(page);
    methodGroup->setExclusive(true);
    methodGroup->addButton(cashButton);
    methodGroup->addButton(cardButton);
    methodGroup->addButton(mixedButton);
    methodLayout->addStretch(1);
    methodRow->setFixedHeight(28);
    // The payment rows read as one group: how the money arrived, what was
    // handed over, and what is still owed. A frame around them says so without
    // a second title - the group's own label is inside it.
    auto *paymentBlock = new QWidget;
    styleBox(paymentBlock, QStringLiteral("background: #FFFFFF; border: 1px solid %1;"
                                          " border-radius: 8px;")
                               .arg(kRule.name()));
    auto *paymentBlockLayout = new QVBoxLayout;
    paymentBlockLayout->setContentsMargins(dawak::metrics::Space, 2, dawak::metrics::Space, 2);
    paymentBlockLayout->setSpacing(1);
    paymentBlock->setLayout(paymentBlockLayout);
    paymentBlockLayout->addWidget(methodRow);
    invLayout->addWidget(paymentBlock);

    auto *paymentRow = new QWidget;
    auto *paymentLayout = new QHBoxLayout;
    paymentLayout->setContentsMargins(0, 0, 0, 0);
    paymentLayout->setSpacing(8);
    paymentRow->setLayout(paymentLayout);
    auto makeAmountField = [paymentLayout, body](const QString &labelText, QLabel **labelOut) {
        auto *label = makeLabel(labelText, body, kInk);
        // A label wraps inside its column; only a figure is kept on one line,
        // because a price broken between two digits cannot be read at all.
        label->setWordWrap(true);
        label->setFixedWidth(dawak::metrics::FormLabelWidth);
        auto *field = new AmountEdit;
        field->setFont(body);
        field->setAlignment(Qt::AlignCenter);
        field->setMaximumWidth(110);
        field->setFixedHeight(30);
        field->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; "
                                            "border-radius: 4px; padding: 6px;")
                                 .arg(kRule.name()));
        paymentLayout->addWidget(label, 0);
        paymentLayout->addStretch(1);
        paymentLayout->addWidget(field, 0);
        *labelOut = label;
        return field;
    };
    QLabel *cardLabel = nullptr;
    auto *card = makeAmountField(S("على البطاقة", "On card"), &cardLabel);
    // Which card, when a card is in the payment. Empty is never an option here:
    // the till always names one, and the service still accepts an empty type
    // from an older till or a reader that does not know about types.
    auto *cardType = new QComboBox;
    cardType->setFont(body);
    cardType->setFixedHeight(30);
    cardType->setMaximumWidth(130);
    cardType->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                           " border-radius: 4px; padding: 4px;")
                                .arg(kRule.name()));
    for (const dawak::shared::CardType &type : dawak::shared::cardTypes())
        cardType->addItem(QString::fromUtf8(g_lang == Lang::Arabic ? type.ar : type.en),
                          QString::fromUtf8(type.id));
    paymentLayout->addWidget(cardType, 0);
    QLabel *receivedLabel = nullptr;
    auto *received = makeAmountField(S("المستلم نقدًا", "Cash received"), &receivedLabel);
    paymentRow->setFixedHeight(30);
    paymentBlockLayout->addWidget(paymentRow);
    if (g_leanTill) {
        // The leaner till: how the money arrived takes the same line as the
        // amounts. The change line and the exact-amount hint stay where they
        // are, and the frame around the group stays too, so the block still
        // reads as one block.
        paymentBlockLayout->removeWidget(methodRow);
        methodRow->hide();
        methodLabel->setFixedWidth(QFontMetrics(body).horizontalAdvance(methodLabel->text()) + 10);
        paymentLayout->insertWidget(0, methodLabel, 0);
        paymentLayout->insertWidget(1, cashButton, 0);
        paymentLayout->insertWidget(2, cardButton, 0);
        paymentLayout->insertWidget(3, mixedButton, 0);
        auto *gap = new QWidget;
        gap->setFixedWidth(10);
        paymentLayout->insertWidget(4, gap, 0);
    }

    // What is still owed, or what the till owes back, in words. In a mixed
    // payment the cashier needs the shortfall while typing: that is the moment
    // the mistake happens, not after the sale is posted.
    auto *changeLabel = makeLabel(QString(), small, kMuted);
    changeLabel->setWordWrap(true);
    changeLabel->setMinimumHeight(14);
    paymentBlockLayout->addWidget(changeLabel);

    auto *actionRow = new QWidget;
    auto *actionLayout = new QHBoxLayout;
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    actionRow->setLayout(actionLayout);

    auto *postButton = new QPushButton(S("إتمام البيع", "Complete sale"));
    postButton->setFont(heading);
    postButton->setCursor(Qt::PointingHandCursor);
    // 30, not 34: the 4 px the totals block needs come from here. The sale is
    // posted with a mouse on a Windows 7 desktop, not a finger on a phone.
    postButton->setFixedHeight(30);
    postButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " font-weight: bold; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }"
        "QPushButton:disabled { background: #E1E7E5; border-color: #E1E7E5; color: #9AA3AF; }")
                                  .arg(kPrimary.name(), kOnPrimary.name()));
    actionLayout->addWidget(postButton, 1);

    // Voiding is offered only on a sale that was just posted and is not voided
    // already. It writes a reversal; it never removes the sale.
    auto *voidButton = new QPushButton(S("إلغاء الفاتورة", "Void sale"));
    // Three actions share a 430 px panel beside the primary button: the small
    // face keeps every word whole where "Return item" was cut to "eturn iter".
    voidButton->setFont(small);
    voidButton->setCursor(Qt::PointingHandCursor);
    voidButton->setFixedHeight(38);
    voidButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: #B4232F; border: 1px solid #d9b3b3; "
        "border-radius: 4px; padding: 0 12px; }"
        "QPushButton:hover { background: #FDE8EA; }"));
    voidButton->setVisible(false);
    actionLayout->addWidget(voidButton, 0);

    auto *returnButton = new QPushButton(S("إرجاع أصناف", "Return items"));
    returnButton->setFont(small);
    returnButton->setCursor(Qt::PointingHandCursor);
    returnButton->setMinimumHeight(40);
    returnButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid #E9ECEC; "
        "border-radius: 4px; padding: 0 12px; }"
        "QPushButton:hover { background: #F7F7F7; }").arg(kInk.name()));
    returnButton->setShortcut(QKeySequence(Qt::Key_F9));
    returnButton->setVisible(false);
    actionLayout->addWidget(returnButton, 0);

    // A receipt as a file, not a claim about a printer.
    auto *pdfButton = new QPushButton(S("حفظ الإيصال PDF", "Save receipt PDF"));
    pdfButton->setFont(small);
    pdfButton->setCursor(Qt::PointingHandCursor);
    pdfButton->setMinimumHeight(40);
    pdfButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid #E9ECEC; "
        "border-radius: 4px; padding: 0 12px; }"
        "QPushButton:hover { background: #F7F7F7; }").arg(kInk.name()));
    pdfButton->setShortcut(QKeySequence(Qt::Key_F7));
    pdfButton->setVisible(false);
    actionLayout->addWidget(pdfButton, 0);

    // The invoice is a second document, not a second copy: A4, with the
    // customer's name, phone and address on it for a delivery order.
    auto *invoiceButton = new QPushButton(S("حفظ الفاتورة PDF", "Save invoice PDF"));
    invoiceButton->setFont(small);
    invoiceButton->setCursor(Qt::PointingHandCursor);
    invoiceButton->setMinimumHeight(40);
    invoiceButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid #E9ECEC; "
        "border-radius: 4px; padding: 0 12px; }"
        "QPushButton:hover { background: #F7F7F7; }").arg(kInk.name()));
    invoiceButton->setShortcut(QKeySequence(Qt::Key_F6));
    invoiceButton->setVisible(false);
    actionLayout->addWidget(invoiceButton, 0);

    // Paper, not a file. Printing is a separate act from saving: a shop does
    // one without the other, and a failed print must not look like a failed
    // sale, because the sale is already posted by the time this can be pressed.
    auto *printButton = new QPushButton(S("طباعة الإيصال", "Print receipt"));
    printButton->setFont(small);
    printButton->setCursor(Qt::PointingHandCursor);
    printButton->setMinimumHeight(40);
    printButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: #fff; border: 1px solid %1; "
        "border-radius: 4px; padding: 0 12px; font-weight: bold; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; color: %2; }")
                                   .arg(kPrimary.name(), kOnPrimary.name()));
    printButton->setShortcut(QKeySequence(Qt::Key_F8));
    printButton->setVisible(false);
    actionLayout->addWidget(printButton, 0);
    invLayout->addWidget(actionRow);

    auto *status = makeLabel(QString(), small, kMuted);
    status->setWordWrap(true);
    invLayout->addWidget(status);

    // --- the selected line's batches, on the page --------------------------
    // Joa's words: choosing an item shows its available batches arranged by
    // nearest expiry. A dialog on every item is the fastest way to slow a till
    // down, and it hides the lots behind a button. This panel sits under the
    // invoice, follows the line the cashier last touched, and shows the lots
    // themselves, nearest expiry first, with the ones the automatic allocation
    // has already picked marked.
    auto *batchPanel = new QWidget;
    styleBox(batchPanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    // Named after the styling, not before it: styleBox names the widget "box" for
    // the shared sheet, and the name set before it was the one that got lost.
    // While the search answer is open it takes this panel's place, and the till
    // finds it by name.
    batchPanel->setObjectName(QStringLiteral("batchPanel"));
    auto *batchLayout = new QVBoxLayout;
    // Tight on purpose: at 1024x768 this panel shares the page with the invoice,
    // and every pixel it takes comes out of the invoice's lines.
    batchLayout->setContentsMargins(12, 1, 12, 1);
    batchLayout->setSpacing(0);
    batchPanel->setLayout(batchLayout);
    auto *batchCaption = makeLabel(S("دفعات السطر المختار", "The selected line's batches"),
                                   preview::face(13, QFont::DemiBold, true), preview::kInkDeep);
    batchCaption->setFixedHeight(20);
    batchLayout->addWidget(batchCaption);
    auto *batchRows = new QWidget;
    auto *batchRowsLayout = new QVBoxLayout;
    batchRowsLayout->setContentsMargins(0, 0, 0, 0);
    batchRowsLayout->setSpacing(1);
    batchRows->setLayout(batchRowsLayout);
    // The lots scroll inside the panel and the panel keeps one height whether
    // it holds two lots or six, so a medicine with a deep shelf cannot push the
    // page past the screen and nothing under the panel moves when the number of
    // lots changes.
    auto *batchScroll = new QScrollArea;
    batchScroll->setWidget(batchRows);
    batchScroll->setWidgetResizable(true);
    batchScroll->setFrameShape(QFrame::NoFrame);
    batchScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    batchScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    batchScroll->setFixedHeight(45);
    batchScroll->viewport()->setAutoFillBackground(false);
    batchRows->setAutoFillBackground(false);
    batchLayout->addWidget(batchScroll);
    auto *batchReasonRow = new QWidget;
    auto *batchReasonLayout = new QHBoxLayout;
    batchReasonLayout->setContentsMargins(0, 0, 0, 0);
    batchReasonLayout->setSpacing(6);
    batchReasonRow->setLayout(batchReasonLayout);
    auto *batchReason = new QComboBox;
    batchReason->setFont(small);
    batchReason->addItem(S("— اختر سببًا —", "— choose a reason —"), QString());
    for (const BatchReason &option : kBatchReasons)
        batchReason->addItem(S(option.ar, option.en), QString::fromLatin1(option.code));
    auto *batchDetail = new QLineEdit;
    batchDetail->setFont(small);
    batchDetail->setPlaceholderText(S("تفصيل إضافي (اختياري)", "More detail (optional)"));
    batchReasonLayout->addWidget(batchReason, 1);
    batchReasonLayout->addWidget(batchDetail, 1);
    auto *batchSave = new QPushButton(S("التوزيع التلقائي", "The automatic allocation"));
    batchSave->setFont(small);
    batchSave->setCursor(Qt::PointingHandCursor);
    batchSave->setFixedHeight(24);
    batchSave->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid #E9ECEC; border-radius: 4px; "
        "padding: 0 12px; }"
        "QPushButton:hover { background: #F7F7F7; }"
        "QPushButton:disabled { color: #9aa6b2; border-color: #e2e8f0; }").arg(kInk.name()));
    batchReasonLayout->addWidget(batchSave, 0);
    auto *batchReset = new QPushButton(S("تلقائي", "Automatic"));
    batchReset->setFont(small);
    batchReset->setCursor(Qt::PointingHandCursor);
    batchReset->setFixedHeight(24);
    batchReset->setToolTip(S("إرجاع السطر إلى التوزيع التلقائي", "Back to the automatic allocation"));
    batchReset->setStyleSheet(QStringLiteral(
        "QPushButton { background: #fff; color: %1; border: 1px solid #E9ECEC; border-radius: 4px; "
        "padding: 0 10px; }"
        "QPushButton:hover { background: #F7F7F7; }").arg(kInk.name()));
    batchReasonLayout->addWidget(batchReset, 0);
    batchLayout->addWidget(batchReasonRow);
    // The reason slot keeps its height even when there is nothing to explain: a
    // row that appeared and disappeared would move the page under the hand that
    // is working the till.
    batchReasonRow->setFixedHeight(24);
    batchReason->setVisible(false);
    batchDetail->setVisible(false);
    batchSave->setVisible(false);
    batchReset->setVisible(false);

    // render draws the invoice from the state: the lines being built, the
    // document that was posted, or the empty state. Every path through it ends
    // with the totals showing what the lines actually add up to.
    auto render = [state, linesLayout, linesWidget, itemsValue, unitsValue, totalValue, postButton,
                   status, invoiceTitle, body, small, heading, dataDir, handshake, received,
                   changeLabel, paymentRow, voidButton, returnButton, pdfButton, invoiceButton, printButton,
                   methodRow,
                   cashButton, cardButton, mixedButton, cardLabel, receivedLabel, card, cardType,
                   emptyState, lineArea, renderBatchesFn, lineRow, snapLines]() {
        // The old rows go now, so any pointer kept to the empty-state labels is
        // cleared here: those labels are about to be destroyed, and a later
        // setVisible on a destroyed label is a crash, not a redraw.
        emptyState->clear();
        if (*renderBatchesFn)
            (*renderBatchesFn)();
        // The tallest cart row this pass draws. The line area is given that
        // height, so one line in the cart never brings a scrollbar with it: the
        // two arrows at the edge of the row were a 72 px area holding a row
        // that measured more.
        int tallestRow = 0;
        QLayoutItem *item = nullptr;
        while ((item = linesLayout->takeAt(0)) != nullptr) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        auto addLineRow = [linesWidget, linesLayout, body, small, state, dataDir,
                           &tallestRow](const QString &name,
                                                                        const QString &latinName,
                                                                        int quantity,
                                                                        int unitPiasters,
                                                                        int lineTotal,
                                                                        int index, bool editable,
                                                                        bool nameArShared,
                                                                        const QString &suffix,
                                                                        const QString &batchText) {
            auto *row = new QWidget(linesWidget);
            auto *rowLayout = new QHBoxLayout;
            rowLayout->setContentsMargins(0, 1, 0, 1);
            rowLayout->setSpacing(6);
            row->setLayout(rowLayout);
            // The batch panel follows the line the cashier last touched, and a
            // row is the whole target: clicking the name selects the line and
            // the lots under the invoice change with it.
            row->setCursor(Qt::PointingHandCursor);
            row->installEventFilter(new ClickFilter(row, [state, index]() {
                state->selectedLine = index;
                if (g_rerenderTill)
                    g_rerenderTill();
            }));
            if (index == state->selectedLine)
                row->setStyleSheet(QStringLiteral("background: #eaf2fd; border-radius: 4px;"));
            // The row is as tall as its names need. It used to keep room for
            // two lines of one name and no more, so a long name grew to three
            // lines and pushed the other invoice lines out of a panel that
            // could not scroll: the totals said three items and the cashier
            // could see one.
            // The same decision every other surface makes. The suffix (a
            // "1 returned" marker) goes on whichever name leads, so the line
            // that carries the mark is the line that names the medicine.
            const MedicineNames names =
                medicineNames(name, latinName, nameArShared, g_lang != Lang::Arabic);
            // The invoice panel is 430 wide at its narrowest; the quantity
            // controls, the two price columns and the remove button take about
            // 240 of that, and the row's own spacing the rest. The names are
            // measured against the narrow end of what is left, so a name is
            // never given fewer lines than it turns out to need: a label that
            // wraps to two lines inside a one-line box loses its second line.
            int nameLines = 2;
            auto *nameBlock = makeInvoiceNameBlock(names.lead + suffix, names.second, body, small,
                                                   150, &nameLines);
            nameBlock->setMinimumWidth(90);
            nameBlock->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            // One height in both languages: the Arabic font is taller, so a row
            // that let its font decide showed two lines where English showed
            // three and the count no longer matched what the cashier could see.
            // Two lines is the base row; a name that needs a third line gets the
            // height for it rather than losing the end of the name.
            // The block's own height, not the line count times one font's
            // spacing: the Arabic lead name is set in a taller face than the
            // Latin second name, so counting lines with one metric cut the last
            // line of an Arabic name that had already been given the room for it.
            row->setFixedHeight(qMax(44, qMax(nameLines * QFontMetrics(small).lineSpacing(),
                                              nameBlock->sizeHint().height()) + 8));
            // The size hint as well as the height: Cairo's line height makes an
            // Arabic row a few pixels taller than the height it is given on the
            // first pass, and a row measured short is a row that gets cut.
            tallestRow = qMax(tallestRow, qMax(row->height(), row->sizeHint().height()));
            row->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
            rowLayout->addWidget(nameBlock, 1);
            if (!batchText.isEmpty()) {
                // Which boxes this line takes, nearest expiry first. It sits in
                // its own column so a long batch name never pushes the price or
                // the stepper out of the row.
                //
                // The column is measured, never guessed. A fixed width narrower
                // than the text draws it centred and cuts both ends, which read
                // "-1 x3 ... 2027-09-0": the cashier could not tell which box
                // or which date the line was taking. Width comes from the text
                // itself, and past the cap the text is elided while the tooltip
                // still carries all of it.
                // The column takes the width its text wants up to a cap, and
                // wraps past the cap: a batch and its date are both needed to
                // pick the box off the shelf, so neither is shortened away.
                const QFontMetrics batchMetrics(small);
                const int batchNatural = batchMetrics.horizontalAdvance(batchText) + 12;
                const int batchCap = 300;
                const QString batchShown = batchText;
                const int batchWidth = qMin(batchNatural, batchCap);
                const QString batchTip =
                    editable
                        ? S("الدفعات التي ستُخصم من المخزون، الأقرب انتهاءً أولًا. اضغط لتغييرها",
                            "The batches this line takes, nearest expiry first. Click to change them")
                        : S("الدفعات التي ستُخصم من المخزون، الأقرب انتهاءً أولًا",
                            "The batches this line takes, nearest expiry first");
                if (editable) {
                    // On the till the column is the way into the choice: the
                    // shelf's own answer until the cashier says otherwise.
                    auto *batchButton = new QToolButton;
                    batchButton->setText(batchShown);
                    batchButton->setFont(small);
                    batchButton->setCursor(Qt::PointingHandCursor);
                    // Two lines of room: a line that takes two boxes with dates
                    // wraps inside the column instead of being cut.
                    batchButton->setFixedSize(batchWidth, qMax(24, batchMetrics.height() * 2 + 6));
                    batchButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
                    batchButton->setToolTip(batchTip);
                    batchButton->setStyleSheet(QStringLiteral(
                        "QToolButton { background: transparent; border: none; color: %1; }"
                        "QToolButton:hover { color: %2; text-decoration: underline; }")
                                                   .arg(kMuted.name(), kAccent.name()));
                    // "B-1 x3 · 2027-05-01" is a run of Latin letters and
                    // digits: in an Arabic window it is laid out left to right
                    // or the batch and its date swap ends and the line reads as
                    // gibberish.
                    batchButton->setLayoutDirection(Qt::LeftToRight);
                    QObject::connect(batchButton, &QToolButton::clicked, row,
                                     [row, state, index, dataDir]() {
                                         if (index >= state->lines.size())
                                             return;
                                         CartLine &line = state->lines[index];
                                         const QJsonArray lots =
                                             previewLots(dataDir, line.medicineId, line.quantity)
                                                 .lots;
                                         if (lots.isEmpty())
                                             return;
                                         QJsonArray chosenLots;
                                         QString reason;
                                         QString text;
                                         if (!askBatches(row, lots, line.nameAr, line.nameEn,
                                                         line.nameArShared, line.quantity,
                                                         line.chosenLots, &chosenLots, &reason,
                                                         &text))
                                             return;
                                         line.chosenLots = chosenLots;
                                         line.lotReason = reason;
                                         line.lotText = text;
                                         if (g_rerenderTill)
                                             g_rerenderTill();
                                     });
                    rowLayout->addWidget(batchButton, 0);
                } else {
                    auto *batchLabel = makeLabel(batchShown, small, kMuted, Qt::AlignCenter);
                    batchLabel->setFixedWidth(batchWidth);
                    batchLabel->setWordWrap(true);
                    batchLabel->setLayoutDirection(Qt::LeftToRight);
                    batchLabel->setToolTip(batchTip);
                    rowLayout->addWidget(batchLabel, 0);
                }
            }
            if (editable) {
                auto makeStep = [](const QString &text) {
                    auto *button = new QToolButton;
                    button->setText(text);
                    button->setFixedSize(24, 24);
                    button->setCursor(Qt::PointingHandCursor);
                    button->setStyleSheet(QStringLiteral(
                        "QToolButton { background: #fff; border: 1px solid #E9ECEC; border-radius: 3px; "
                        "color: #0B1F1C; font-size: 15px; }"
                        "QToolButton:hover { background: #F7F7F7; }"));
                    return button;
                };
                auto *minus = makeStep(QStringLiteral("−"));
                auto *plus = makeStep(QStringLiteral("+"));
                auto *quantityLabel = makeLabel(QString::number(quantity), body, kInk, Qt::AlignCenter);
                quantityLabel->setFixedWidth(26);
                quantityLabel->setWordWrap(false);
                // A choice of boxes was made for the count that was on the
                // line; the count just changed, so the line goes back to the
                // plan the shelf would make rather than posting a split that no
                // longer adds up to what is being sold.
                QObject::connect(minus, &QToolButton::clicked, row, [state, index]() {
                    if (index < state->lines.size() && state->lines[index].quantity > 1) {
                        --state->lines[index].quantity;
                        state->lines[index].chosenLots = QJsonArray();
                        state->lines[index].lotReason.clear();
                        state->lines[index].lotText.clear();
                    }
                    if (g_rerenderTill)
                        g_rerenderTill();
                });
                QObject::connect(plus, &QToolButton::clicked, row, [state, index]() {
                    if (index < state->lines.size() && state->lines[index].quantity < 1000) {
                        ++state->lines[index].quantity;
                        state->lines[index].chosenLots = QJsonArray();
                        state->lines[index].lotReason.clear();
                        state->lines[index].lotText.clear();
                    }
                    if (g_rerenderTill)
                        g_rerenderTill();
                });
                rowLayout->addWidget(minus, 0);
                rowLayout->addWidget(quantityLabel, 0);
                rowLayout->addWidget(plus, 0);
            } else {
                // "2 × 54.00" and then the line total in its own column: a bare
                // "2 × 108.00" next to 108.00 reads as a line that should be 216.
                auto *quantityLabel = makeLabel(QStringLiteral("%1 × %2").arg(quantity).arg(
                                                    moneyText(unitPiasters)),
                                                body, kMuted, Qt::AlignCenter);
                quantityLabel->setFixedWidth(100);
                rowLayout->addWidget(quantityLabel, 0);
            }
            const QString total = moneyText(lineTotal) + currencyWord();
            // The price column is fixed and is never cut: "74.00 E" is worse
            // than useless at a till.
            auto *totalLabel = makeLabel(total, body, kInk, leadAlign(total));
            totalLabel->setWordWrap(false);
            totalLabel->setFixedWidth(96);
            rowLayout->addWidget(totalLabel, 0);
            if (editable) {
                auto *remove = new QToolButton;
                remove->setText(QStringLiteral("×"));
                remove->setFixedSize(24, 24);
                remove->setCursor(Qt::PointingHandCursor);
                remove->setStyleSheet(QStringLiteral(
                    "QToolButton { background: transparent; border: none; color: #B4232F; "
                    "font-size: 15px; }"));
                remove->setToolTip(S("احذف السطر", "Remove the line"));
                QObject::connect(remove, &QToolButton::clicked, row, [state, index]() {
                    if (index < state->lines.size())
                        state->lines.removeAt(index);
                    if (state->selectedLine == index)
                        state->selectedLine = -1;
                    else if (state->selectedLine > index)
                        --state->selectedLine;
                    if (g_rerenderTill)
                        g_rerenderTill();
                });
                rowLayout->addWidget(remove, 0);
            }
            linesLayout->addWidget(row);
        };

        if (!state->lines.isEmpty()) {
            invoiceTitle->setText(S("الفاتورة الحالية", "Current invoice"));
            int units = 0;
            int total = 0;
            for (int index = 0; index < state->lines.size(); ++index) {
                const CartLine &line = state->lines.at(index);
                addLineRow(line.nameAr, line.nameEn, line.quantity, line.unitPiasters,
                           line.unitPiasters * line.quantity, index, true, line.nameArShared,
                           QString(),
                           line.lotText.isEmpty()
                               ? batchPlanText(dataDir, line.medicineId, line.quantity)
                               : line.lotText + S(" · يدوي", " · manual"));
                units += line.quantity;
                total += line.unitPiasters * line.quantity;
            }
            linesLayout->addStretch(1);
            itemsValue->setText(QString::number(state->lines.size()));
            unitsValue->setText(QString::number(units));
            totalValue->setText(moneyText(total) + currencyWord());
            totalValue->setAlignment(leadAlign(totalValue->text()));

            methodRow->setVisible(true);
            paymentRow->setVisible(true);
            changeLabel->setVisible(true);
            postButton->setVisible(true);
            voidButton->setVisible(false);
            returnButton->setVisible(false);

            const bool cardMode = state->payMethod == QLatin1String("card");
            const bool mixedMode = state->payMethod == QLatin1String("mixed");
            cashButton->setChecked(!cardMode && !mixedMode);
            cardButton->setChecked(cardMode);
            mixedButton->setChecked(mixedMode);
            // A card takes the whole total, so there is nothing to type for it;
            // the fields that belong to this method are the only ones shown.
            cardLabel->setVisible(mixedMode);
            card->setVisible(mixedMode);
            cardType->setVisible(cardMode || mixedMode);
            receivedLabel->setVisible(!cardMode);
            received->setVisible(!cardMode);

            // What the card covers, and therefore what the cash still has to
            // cover. A card is never for more than the sale: change cannot come
            // off a card, so an overpayment on one is a mistake at the terminal.
            bool cardOk = true;
            int cardPiasters = 0;
            if (mixedMode) {
                const QString typed = card->text().trimmed();
                cardOk = parseMoneyText(typed, &cardPiasters);
                if (typed.isEmpty()) {
                    cardOk = false;
                    cardPiasters = 0;
                } else if (cardOk && cardPiasters > total) {
                    cardOk = false;
                }
            }
            const int onCard = cardMode ? total : (mixedMode && cardOk ? cardPiasters : 0);
            const int onCash = total - onCard;

            // The cash field follows what is still owed until the cashier types
            // over it, so the exact-amount sale needs no typing and a note value
            // is never silently replaced by a total that changed underneath it.
            if (!cardMode) {
                const QString autoText = moneyText(state->lastCashAuto);
                const bool untouched = received->text().isEmpty()
                                       || received->text() == autoText;
                if (untouched)
                    received->setText(moneyText(onCash));
                state->lastCashAuto = onCash;
            }
            state->lastTotal = total;

            bool amountOk = true;
            int given = 0;
            if (!cardMode) {
                amountOk = parseMoneyText(received->text(), &given);
                if (received->text().trimmed().isEmpty())
                    amountOk = false;
            }
            bool ready = handshake.ok;
            int change = 0;
            QString note;
            QColor noteColour = kMuted;
            if (cardMode) {
                note = S("تُحصَّل %1 ج.م بالبطاقة، ولا يوجد باقٍ.", "%1 EGP is charged to the "
                                                                  "card; there is no change.")
                           .arg(moneyText(total));
            } else if (mixedMode && !cardOk) {
                note = card->text().trimmed().isEmpty()
                           ? S("أدخل المبلغ الذي على البطاقة", "Enter the amount on the card")
                           : S("البطاقة أكثر من الإجمالي", "The card is more than the total");
                noteColour = kInk;
                ready = false;
            } else if (!amountOk) {
                note = S("أدخل المبلغ المستلم", "Enter the amount received");
                ready = false;
            } else if (given < onCash) {
                note = S("الباقي على العميل %1 ج.م", "%1 EGP is still due from the customer")
                           .arg(moneyText(onCash - given));
                noteColour = kInk;
                ready = false;
            } else {
                change = given - onCash;
                note = change > 0
                           ? S("الباقي للعميل %1 ج.م", "%1 EGP change for the customer")
                                 .arg(moneyText(change))
                           : S("المبلغ مطابق، لا يوجد باقٍ.", "The exact amount, no change.");
                noteColour = change > 0 ? kCardGreen : kMuted;
            }
            changeLabel->setText(note);
            changeLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                           .arg(noteColour.name()));
            postButton->setEnabled(ready);
            if (!handshake.ok)
                status->setText(S("لا تُسجَّل الفاتورة بدون الخدمة",
                                  "A sale cannot be posted without the service"));
            // The area is as tall as the tallest row it draws, so a line in the
            // cart never brings a scrollbar with it. This runs on the cart path
            // too, not only when the cart is empty.
            lineArea->setMinimumHeight(qBound(56, tallestRow, 240));
            if (tallestRow > 0)
                *lineRow = tallestRow;
            (*snapLines)();
            QTimer::singleShot(0, lineArea, [snapLines]() { (*snapLines)(); });
            // The name is measured again at the width the row actually gives
            // it, then the row and the area take the height that name needs.
            QTimer::singleShot(0, lineArea, [lineArea, linesLayout, lineRow, snapLines]() {
                int tallest = 0;
                for (int i = 0; i < linesLayout->count(); ++i) {
                    QLayoutItem *item = linesLayout->itemAt(i);
                    QWidget *row = item ? item->widget() : nullptr;
                    if (!row)
                        continue;
                    auto *block = row->findChild<QWidget *>(QStringLiteral("invoiceNameBlock"));
                    if (!block)
                        continue;
                    fitInvoiceNameBlock(block);
                    const int height = qMax(44, block->height() + 8);
                    if (row->height() != height)
                        row->setFixedHeight(height);
                    tallest = qMax(tallest, height);
                }
                if (tallest > 0) {
                    *lineRow = tallest;
                    lineArea->setMinimumHeight(qBound(56, tallest, 240));
                }
                (*snapLines)();
            });
            return;
        }

        itemsValue->setText(QStringLiteral("0"));
        unitsValue->setText(QStringLiteral("0"));
        totalValue->setText(moneyText(0) + currencyWord());
        totalValue->setAlignment(leadAlign(totalValue->text()));
        postButton->setEnabled(false);
        methodRow->setVisible(false);
        paymentRow->setVisible(false);
        changeLabel->setVisible(false);
        state->lastCashAuto = 0;
        voidButton->setVisible(false);
        returnButton->setVisible(false);
        pdfButton->setVisible(false);
        invoiceButton->setVisible(false);
        printButton->setVisible(false);
        state->lastTotal = 0;

        if (!state->lastSale.isEmpty()) {
            // The receipt is the document the service wrote and read back, not
            // the lines the window had on screen a moment ago.
            const QJsonObject sale = state->lastSale;
            const bool voided = sale.value(QStringLiteral("voided")).toBool();
            invoiceTitle->setText(voided
                                      ? S("فاتورة ملغاة رقم %1", "Sale %1, voided")
                                            .arg(sale.value(QStringLiteral("number")).toInt())
                                      : S("فاتورة رقم %1", "Sale %1")
                                            .arg(sale.value(QStringLiteral("number")).toInt()));
            // A sale that was just posted and is not voided can still be
            // voided; a voided one offers nothing further.
            // The paper receipt prints the customer above the items; the screen
            // shows the same sale, so it says the same thing.
            const QString receiptCustomer =
                sale.value(QStringLiteral("customer_name")).toString();
            if (!receiptCustomer.isEmpty())
                linesLayout->addWidget(makeLabel(S("العميل: %1", "Customer: %1")
                                                     .arg(receiptCustomer),
                                                 small, kMuted));
            // The sale is posted, so there is nothing to complete: the primary
            // button gave way to the three actions that belong to a posted sale
            // and was left on screen clipped to "mplete s".
            postButton->setVisible(false);
            // A sale that has already given something back is not voidable: a
            // void reverses every line, so the units that came back would be
            // reversed twice. What is left of it comes back as a return.
            int returnedSoFar = 0;
            for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray())
                returnedSoFar +=
                    value.toObject().value(QStringLiteral("returned_quantity")).toInt();
            voidButton->setVisible(!voided && returnedSoFar == 0);
            pdfButton->setVisible(true);
            invoiceButton->setVisible(true);
            printButton->setVisible(true);
            methodRow->setVisible(false);
            paymentRow->setVisible(false);
            changeLabel->setVisible(false);
            // Something can still come back only if the sale stands and a line
            // has units left after earlier returns.
            int returnable = 0;
            for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray())
                returnable += value.toObject().value(QStringLiteral("returnable_quantity")).toInt();
            returnButton->setVisible(!voided && returnable > 0);
            for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
                const QJsonObject line = value.toObject();
                const int returnedHere = line.value(QStringLiteral("returned_quantity")).toInt();
                addLineRow(line.value(QStringLiteral("name")).toString(),
                           line.value(QStringLiteral("name_en")).toString(),
                           line.value(QStringLiteral("quantity")).toInt(),
                           line.value(QStringLiteral("unit_price_piasters")).toInt(),
                           line.value(QStringLiteral("line_total_piasters")).toInt(), 0, false,
                           line.value(QStringLiteral("name_ar_shared")).toBool(),
                           returnedHere > 0
                               ? S(" (مرتجع %1)", " (%1 returned)").arg(returnedHere)
                               : QString(),
                           QString());
            }
            linesLayout->addStretch(1);
            // The receipt's lines are measured at the width the row gives them,
            // the same second pass the cart makes: the first measurement is a
            // guess at a narrow column, and a posted sale was drawing its two
            // medicines as two rows twice the height the names needed.
            QTimer::singleShot(0, lineArea, [lineArea, linesLayout, lineRow, snapLines]() {
                int tallest = 0;
                for (int i = 0; i < linesLayout->count(); ++i) {
                    QLayoutItem *item = linesLayout->itemAt(i);
                    QWidget *row = item ? item->widget() : nullptr;
                    if (!row)
                        continue;
                    auto *block = row->findChild<QWidget *>(QStringLiteral("invoiceNameBlock"));
                    if (!block)
                        continue;
                    fitInvoiceNameBlock(block);
                    const int height = qMax(44, block->height() + 8);
                    if (row->height() != height)
                        row->setFixedHeight(height);
                    tallest = qMax(tallest, height);
                }
                if (tallest > 0) {
                    *lineRow = tallest;
                    lineArea->setMinimumHeight(qBound(56, tallest, 240));
                }
                (*snapLines)();
            });
            // The totals under a posted sale are that sale's own figures, read
            // from the document, not the zeros of an empty cart.
            itemsValue->setText(QString::number(sale.value(QStringLiteral("line_count")).toInt()));
            unitsValue->setText(QString::number(sale.value(QStringLiteral("unit_count")).toInt()));
            totalValue->setText(moneyText(sale.value(QStringLiteral("total_piasters")).toInt())
                                + currencyWord());
            totalValue->setAlignment(leadAlign(totalValue->text()));
            const QString postedAt = QDateTime::fromString(
                                         sale.value(QStringLiteral("posted_at")).toString(),
                                         Qt::ISODate)
                                         .toString(QStringLiteral("HH:mm"));
            const int saleTotal = sale.value(QStringLiteral("total_piasters")).toInt();
            if (voided) {
                const QString voidedAt =
                    QDateTime::fromString(sale.value(QStringLiteral("voided_at")).toString(),
                                          Qt::ISODate)
                        .toString(QStringLiteral("HH:mm"));
                const QString reasonCode =
                    sale.value(QStringLiteral("void_reason_code")).toString();
                const QString reasonNote =
                    sale.value(QStringLiteral("void_reason")).toString();
                QString why = reasonTextFor(reasonCode);
                if (!reasonNote.isEmpty())
                    why += QStringLiteral(": ") + reasonNote;
                status->setText(
                    S("أُلغيت الفاتورة رقم %1 الساعة %2 بمستند إلغاء مقابل محفوظ، وعُكس أثرها على "
                      "المخزون. السبب: %3. الفاتورة لم تُحذف: ما زالت في سجل اليوم.",
                      "Sale %1 was voided at %2 by a stored reversing document, and its stock "
                      "movement was reversed. Reason: %3. The sale was not deleted: it is still "
                      "in the day's record.")
                        .arg(sale.value(QStringLiteral("number")).toInt())
                        .arg(voidedAt)
                        .arg(why));
            } else {
                // How the money arrived, read from the document the service
                // wrote and handed back, not from what the window was showing.
                int cashTendered = 0;
                int cardPaid = 0;
                int changeDue = 0;
                QJsonObject cardRow;
                for (const QJsonValue &value : sale.value(QStringLiteral("payments")).toArray()) {
                    const QJsonObject paid = value.toObject();
                    if (paid.value(QStringLiteral("method")).toString() == QLatin1String("card")) {
                        cardPaid += paid.value(QStringLiteral("amount_piasters")).toInt();
                        cardRow = paid;
                    }
                    else {
                        cashTendered += paid.value(QStringLiteral("tendered_piasters")).toInt();
                        changeDue += paid.value(QStringLiteral("change_piasters")).toInt();
                    }
                }
                // The cash part is named outright, not left for the cashier to
                // work out: "140.00 of 200.00" is what went towards the sale,
                // and 200.00 alone next to a 240.00 total reads like a short
                // payment until the change is subtracted by hand.
                const bool english = g_lang == Lang::English;
                const int cashApplied = saleTotal - cardPaid;
                QString how;
                if (cardPaid > 0 && cashTendered == 0) {
                    how = S("بالبطاقة %1 ج.م.", "%1 EGP on a card.")
                              .arg(moneyText(cardPaid) + cardTypeSuffix(cardRow));
                } else {
                    if (changeDue > 0) {
                        how = english
                                  ? QStringLiteral("cash %1 EGP of %2 EGP")
                                        .arg(moneyText(cashApplied), moneyText(cashTendered))
                                  : QStringLiteral("نقدًا %1 ج.م. من %2 ج.م.")
                                        .arg(moneyText(cashApplied), moneyText(cashTendered));
                    } else {
                        how = english ? QStringLiteral("cash %1 EGP").arg(moneyText(cashApplied))
                                      : QStringLiteral("نقدًا %1 ج.م.").arg(moneyText(cashApplied));
                    }
                    if (cardPaid > 0) {
                        how += english
                                   ? QStringLiteral(", card %1 EGP%2")
                                         .arg(moneyText(cardPaid), cardTypeSuffix(cardRow))
                                   : QStringLiteral("، وبالبطاقة %1 ج.م.")
                                         .arg(moneyText(cardPaid) + cardTypeSuffix(cardRow));
                    }
                    if (changeDue > 0) {
                        how += english ? QStringLiteral(", %1 change.").arg(moneyText(changeDue))
                                       : QStringLiteral("، والباقي للعميل %1 ج.م.")
                                             .arg(moneyText(changeDue));
                    } else {
                        how += QStringLiteral(".");
                    }
                }
                status->setText(
                    S("أُتمّت الفاتورة رقم %1 الساعة %2 بإجمالي %3 ج.م. %4 اختر صنفًا لبدء فاتورة "
                      "جديدة.",
                      "Sale %1 posted at %2 for %3 EGP, %4 Pick an item to start the next one.")
                        .arg(sale.value(QStringLiteral("number")).toInt())
                        .arg(postedAt)
                        .arg(moneyText(saleTotal))
                        .arg(how));
                // A counted medicine that has just sold its last unit says so,
                // once and quietly, so the shop reorders before a customer asks
                // for it and it is gone. An uncounted medicine never says it:
                // nobody knows what is on that shelf.
                QString runningOut;
                for (const QJsonValue &value : sale.value(QStringLiteral("lines")).toArray()) {
                    const QJsonObject soldLine = value.toObject();
                    if (soldLine.value(QStringLiteral("tracked")).toBool()
                        && soldLine.value(QStringLiteral("stock_remaining")).toInt() == 0)
                        runningOut = soldLine.value(QStringLiteral("name")).toString();
                }
                if (!runningOut.isEmpty()) {
                    status->setText(status->text()
                                    + S(" نفدت كمية %1: أعد الطلب.",
                                        " %1 is now out of stock: reorder it.")
                                          .arg(runningOut));
                }
                const int returnedTotal =
                    sale.value(QStringLiteral("returned_piasters")).toInt();
                if (returnedTotal > 0) {
                    status->setText(
                        status->text()
                        + QStringLiteral(" ")
                        + S("وأُرجعت أصناف بقيمة %1 ج.م من هذه الفاتورة، والباقي قائم.",
                            "%1 EGP of this sale has been returned, and the rest stands.")
                              .arg(moneyText(returnedTotal)));
                }
            }
            return;
        }
        // A cart row taller than the area is the one case that still scrolls.
        lineArea->setMinimumHeight(qBound(56, tallestRow + 4, 240));
        if (tallestRow > 0)
            *lineRow = tallestRow + 4;
        (*snapLines)();
        // Again once the layout has run: the rows only know their real height
        // after they have been laid out.
        QTimer::singleShot(0, lineArea, [snapLines]() { (*snapLines)(); });

        // The empty invoice keeps a row's worth of height so the panel does not
        // jump when the first line arrives.
        lineArea->setMinimumHeight(qBound(56, tallestRow + 4, 240));
        auto *noInvoice = makeLabel(S("لا توجد فاتورة", "No invoice yet"), heading, kMuted,
                                    Qt::AlignCenter);
        auto *hint = makeLabel(S("ابحث عن دواء بالأعلى ثم أضفه، ليظهر هنا.",
                                 "Search for a medicine above and add it, and it appears here."),
                               body, kMuted, Qt::AlignCenter);
        emptyState->append(noInvoice);
        emptyState->append(hint);
        linesLayout->addWidget(noInvoice);
        linesLayout->addWidget(hint);
        linesLayout->addStretch(1);
        status->clear();
    };
    // The panel's own drawing. It asks the service for the line's allocation
    // only when the line, the medicine or the quantity changed: render runs on
    // every keystroke in the cash field, and a service call per keystroke is a
    // till that stutters.
    // A sentinel, not an empty string: the key for "nothing selected" is empty,
    // and a key that starts empty would match it and skip the very first draw.
    auto batchKey = QSharedPointer<QString>::create(QStringLiteral("init"));
    *renderBatchesFn = [state, batchPanel, batchCaption, batchRowsLayout, batchReasonRow,
                        batchReason, batchDetail, batchSave, batchReset, batchKey, dataDir, small,
                        body, heading, searchOpen]() {
        const int index = state->selectedLine;
        const bool any = index >= 0 && index < state->lines.size();
        const QString key =
            any ? QStringLiteral("%1|%2|%3").arg(index)
                      .arg(state->lines.at(index).medicineId)
                      .arg(state->lines.at(index).quantity)
                : QString();
        if (*batchKey == key)
            return;
        *batchKey = key;
        QObject::disconnect(batchSave, nullptr, nullptr, nullptr);
        QObject::disconnect(batchReset, nullptr, nullptr, nullptr);
        while (QLayoutItem *item = batchRowsLayout->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        batchReasonRow->setVisible(true);
        batchReason->setVisible(false);
        batchDetail->setVisible(false);
        batchSave->setVisible(false);
        batchReset->setVisible(false);
        auto addHint = [batchRowsLayout, small](const QString &text) {
            auto *hintRow = makeLabel(text, small, kMuted);
            hintRow->setWordWrap(false);
            batchRowsLayout->addWidget(hintRow);
        };
        if (!any) {
            // The frame stays put. The panel is under the invoice, and the
            // invoice grows when nothing is selected: a panel that vanished
            // would move everything under it the moment the cashier clicked
            // away from a line.
            batchCaption->setText(S("دفعات السطر المختار", "The selected line's batches"));
            addHint(S("اختر سطرًا من الفاتورة لترى دفعاته",
                      "Select an invoice line to see its batches"));
            batchPanel->setVisible(!*searchOpen);
            return;
        }
        const CartLine line = state->lines.at(index);
        // The panel names its medicine: the invoice's lines can be a scroll
        // away while the cashier is choosing, and a lot list with no name on it
        // is a list of numbers.
        const MedicineNames names =
            medicineNames(line.nameAr, line.nameEn, line.nameArShared, g_lang != Lang::Arabic);
        // The name is a run of Latin letters and digits inside an Arabic
        // sentence: without the isolate its parts swap ends and the medicine
        // reads as a number, a bracket and a stray word.
        const LotPreview preview = previewLots(dataDir, line.medicineId, line.quantity);
        const QJsonArray lots = preview.lots;
        if (!preview.read) {
            // The medicine is named, because that much is known, and the panel
            // says what actually happened: the shelf could not be read.
            batchCaption->setText(S("دفعات: %1", "Batches: %1").arg(isolateRuns(names.lead)));
            addHint(S("تعذّرت قراءة دفعات هذا الصنف. أعد المحاولة.",
                      "This item's batches could not be read. Try again."));
            batchPanel->setVisible(!*searchOpen);
            return;
        }
        if (!preview.tracked) {
            batchCaption->setText(S("دفعات: %1", "Batches: %1").arg(isolateRuns(names.lead)));
            addHint(S("هذا الصنف غير محسوب بالدفعات: يُباع من الرصيد المتاح.",
                      "This item is not counted in batches: it sells from the stock on hand."));
            batchPanel->setVisible(!*searchOpen);
            return;
        }
        if (lots.isEmpty()) {
            batchCaption->setText(S("دفعات: %1", "Batches: %1").arg(isolateRuns(names.lead)));
            addHint(S("لا دفعات مسجلة لهذا الصنف", "No lots recorded for this item"));
            batchPanel->setVisible(!*searchOpen);
            return;
        }
        int shelf = 0;
        for (const QJsonValue &value : lots) {
            const QJsonObject lot = value.toObject();
            if (!lot.value(QStringLiteral("expired")).toBool())
                shelf += lot.value(QStringLiteral("quantity")).toInt();
        }
        QString captionText = S("دفعات: %1", "Batches: %1").arg(isolateRuns(names.lead));
        if (shelf < line.quantity)
            captionText += S(" · الدفعات تغطي %1 من %2", " · the lots cover %1 of %2")
                               .arg(shelf)
                               .arg(line.quantity);
        batchCaption->setText(captionText);
        // What the shelf would take, to tell a hand-picked split from it and to
        // mark the lots the automatic allocation has already chosen.
        QVector<QPair<QString, int>> plan;
        for (const QJsonValue &value : lots) {
            const QJsonObject lot = value.toObject();
            if (lot.value(QStringLiteral("take")).toInt() > 0)
                plan.append(qMakePair(lot.value(QStringLiteral("lot_id")).toString(),
                                      lot.value(QStringLiteral("take")).toInt()));
        }
        QVector<QPair<QString, QSpinBox *>> spins;
        for (const QJsonValue &value : lots) {
            const QJsonObject lot = value.toObject();
            const QString lotId = lot.value(QStringLiteral("lot_id")).toString();
            const bool expired = lot.value(QStringLiteral("expired")).toBool();
            const int onHand = lot.value(QStringLiteral("quantity")).toInt();
            int planned = 0;
            for (const QPair<QString, int> &step : plan)
                if (step.first == lotId)
                    planned = step.second;
            int start = planned;
            for (const QJsonValue &pickedValue : line.chosenLots) {
                const QJsonObject pick = pickedValue.toObject();
                if (pick.value(QStringLiteral("lot_id")).toString() == lotId)
                    start = pick.value(QStringLiteral("quantity")).toInt();
            }
            auto *row = new QWidget;
            row->setFixedHeight(21);
            auto *rowLayout = new QHBoxLayout;
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(8);
            row->setLayout(rowLayout);
            const QString batchName = lot.value(QStringLiteral("batch")).toString();
            auto *batchLabel = makeLabel(
                batchName.isEmpty() ? S("بلا رقم دفعة", "No batch number") : batchName, small,
                expired ? kMuted : kInk);
            batchLabel->setWordWrap(false);
            batchLabel->setFixedWidth(110);
            // A batch number is Latin letters and digits: in an Arabic window it
            // is laid out left to right or its parts swap ends.
            batchLabel->setLayoutDirection(Qt::LeftToRight);
            const QString expiry = lot.value(QStringLiteral("expiry_date")).toString();
            auto *expiryLabel = makeLabel(expiry.isEmpty() ? S("بلا تاريخ", "No date") : expiry,
                                          small, kMuted);
            expiryLabel->setWordWrap(false);
            expiryLabel->setFixedWidth(92);
            expiryLabel->setLayoutDirection(Qt::LeftToRight);
            auto *onHandLabel = makeLabel(S("المتاح %1", "%1 on hand").arg(onHand), small, kMuted);
            onHandLabel->setWordWrap(false);
            rowLayout->addWidget(batchLabel, 0);
            rowLayout->addWidget(expiryLabel, 0);
            rowLayout->addWidget(onHandLabel, 1);
            auto *mark = makeLabel(planned > 0 ? S("مخطط", "planned") : QString(), small, kAccent);
            mark->setFixedWidth(56);
            mark->setWordWrap(false);
            rowLayout->addWidget(mark, 0);
            if (expired) {
                auto *expiredLabel =
                    makeLabel(S("منتهية", "Expired"), small, QColor(QStringLiteral("#B4232F")));
                expiredLabel->setFixedWidth(56);
                rowLayout->addWidget(expiredLabel, 0);
            } else {
                auto *spin = new QSpinBox;
                spin->setFont(small);
                spin->setRange(0, onHand);
                spin->setValue(qMin(start, onHand));
                spin->setFixedWidth(56);
                // A shelf that cannot cover the line has nothing to choose
                // between: the lots are shown, the plan is marked, and the
                // caption says how short it is. The service refuses a sale
                // beyond the shelf for a counted medicine, and a spin that
                // could be turned but never saved would be a lie.
                spin->setEnabled(shelf >= line.quantity);
                rowLayout->addWidget(spin, 0);
                spins.append(qMakePair(lotId, spin));
            }
            batchRowsLayout->addWidget(row);
        }
        if (spins.isEmpty()) {
            addHint(S("كل دفعات هذا الصنف منتهية", "Every lot for this item has expired"));
            batchPanel->setVisible(!*searchOpen);
            return;
        }
        auto picked = [spins]() {
            QVector<QPair<QString, int>> out;
            for (const auto &pair : spins)
                if (pair.second->value() > 0)
                    out.append(qMakePair(pair.first, pair.second->value()));
            return out;
        };
        // The spins always add up to what the line takes. Left to themselves
        // they could be saved with the line allocated nothing, and the invoice
        // and the shelf would then disagree with nothing on screen saying so.
        // The one exception is a line the shelf cannot cover: it takes what the
        // lots hold, and the caption says how much that is.
        int capacity = 0;
        for (const auto &pair : spins)
            capacity += pair.second->maximum();
        const int target = qMin(line.quantity, capacity);
        auto balance = [spins, target](int changed) {
            QVector<int> values;
            for (const auto &pair : spins)
                values.append(pair.second->value());
            int total = 0;
            for (int value : values)
                total += value;
            int need = target - total;
            // Nearest expiry first: those are the lots the shelf would take
            // first, so a spin pushed down gives its units to the lot that
            // expires soonest, and a spin pushed up takes them from it.
            for (int i = 0; i < spins.size() && need != 0; ++i) {
                if (i == changed)
                    continue;
                const int limit = spins.at(i).second->maximum();
                if (need > 0) {
                    const int add = qMin(need, limit - values.at(i));
                    values[i] += add;
                    need -= add;
                } else {
                    const int take = qMin(-need, values.at(i));
                    values[i] -= take;
                    need += take;
                }
            }
            if (need != 0 && changed >= 0 && changed < spins.size())
                values[changed] =
                    qBound(0, values.at(changed) + need, spins.at(changed).second->maximum());
            for (int i = 0; i < spins.size(); ++i) {
                if (spins.at(i).second->value() == values.at(i))
                    continue;
                const QSignalBlocker block(spins.at(i).second);
                spins.at(i).second->setValue(values.at(i));
            }
        };
        auto refresh = [plan, picked, spins, line, batchReasonRow, batchReason, batchDetail,
                        batchSave, batchReset, target, shelf]() {
            int total = 0;
            for (const auto &pair : picked())
                total += pair.second;
            const bool manual = picked() != plan;
            const bool reasonGiven = !batchReason->currentData().toString().isEmpty()
                                     || !batchDetail->text().trimmed().isEmpty();
            const bool wasManual = !line.chosenLots.isEmpty();
            // The row holds the reason and the button that commits it, and it
            // is also where a hand-picked split is undone. Its height stays
            // whether or not it has anything in it.
            // The service takes a hand-picked split only when it comes to the
            // line exactly, so the button says the same thing: a split that
            // adds up to less than the line is not offered.
            const bool canSplit = shelf >= line.quantity;
            batchReasonRow->setVisible(true);
            batchReason->setVisible(manual && canSplit);
            batchDetail->setVisible(manual && canSplit);
            batchReset->setVisible((manual && canSplit) || wasManual);
            if (manual && canSplit) {
                batchSave->setText(S("حفظ الاختيار", "Save the choice"));
                batchSave->setVisible(true);
                batchSave->setEnabled(total == line.quantity && reasonGiven);
            } else if (!manual && wasManual) {
                batchSave->setText(S("إرجاع للتوزيع التلقائي", "Back to the automatic allocation"));
                batchSave->setVisible(true);
                batchSave->setEnabled(true);
            } else {
                batchSave->setVisible(false);
            }
        };
        for (int i = 0; i < spins.size(); ++i)
            QObject::connect(spins.at(i).second, QOverload<int>::of(&QSpinBox::valueChanged),
                             batchPanel, [refresh, balance, i](int) { balance(i); refresh(); });
        QObject::connect(batchReset, &QPushButton::clicked, batchPanel,
                         [state, index, batchKey]() {
                             if (index < 0 || index >= state->lines.size())
                                 return;
                             CartLine &line = state->lines[index];
                             line.chosenLots = QJsonArray();
                             line.lotReason.clear();
                             line.lotText.clear();
                             *batchKey = QString();
                             if (g_rerenderTill)
                                 g_rerenderTill();
                         });
        QObject::connect(batchReason, QOverload<int>::of(&QComboBox::currentIndexChanged), batchPanel,
                         [refresh](int) { refresh(); });
        QObject::connect(batchDetail, &QLineEdit::textChanged, batchPanel,
                         [refresh](const QString &) { refresh(); });
        QObject::connect(batchSave, &QPushButton::clicked, batchPanel,
                         [state, index, lots, plan, picked, batchReason, batchDetail, batchKey]() {
                             if (index < 0 || index >= state->lines.size())
                                 return;
                             CartLine &line = state->lines[index];
                             if (picked() == plan) {
                                 // Back to what the shelf would do on its own.
                                 line.chosenLots = QJsonArray();
                                 line.lotReason.clear();
                                 line.lotText.clear();
                             } else {
                                 QJsonArray chosen;
                                 for (const QPair<QString, int> &pair : picked()) {
                                     for (const QJsonValue &value : lots) {
                                         QJsonObject candidate = value.toObject();
                                         if (candidate.value(QStringLiteral("lot_id")).toString()
                                             != pair.first)
                                             continue;
                                         candidate.insert(QStringLiteral("take"), pair.second);
                                         chosen.append(candidate);
                                         break;
                                     }
                                 }
                                 line.chosenLots = chosen;
                                 line.lotText = lotsText(chosen);
                                 QString reason = batchReason->currentText();
                                 const QString detail = batchDetail->text().trimmed();
                                 if (!detail.isEmpty())
                                     reason = reason + QStringLiteral(" — ") + detail;
                                 line.lotReason = reason;
                             }
                             *batchKey = QString();
                             if (g_rerenderTill)
                                 g_rerenderTill();
                         });
        balance(-1);
        refresh();
        batchPanel->setVisible(!*searchOpen);
    };

    *renderFn = render;
    g_rerenderTill = render;
    render();

    // Typing the amount updates the change at once, without waiting for the
    // next cart change: the change is the number the cashier reads to the
    // customer, and a stale one is worse than none.
    QObject::connect(received, &QLineEdit::textChanged, page, [render]() { render(); });
    QObject::connect(card, &QLineEdit::textChanged, page, [render]() { render(); });
    // The customer is found, not created, at the till: a phone that matches one
    // record attaches it, and a phone that matches nothing says so rather than
    // silently selling to nobody. Adding a new customer is the customers
    // screen's job, where the address and the note have somewhere to live.
    auto *customerDebounce = new QTimer(page);
    customerDebounce->setSingleShot(true);
    customerDebounce->setInterval(200);
    QObject::connect(customerDebounce, &QTimer::timeout, page,
                     [state, customerField, customerLabel, dataDir]() {
                         const QString typed = customerField->text().trimmed();
                         if (typed.isEmpty()) {
                             state->customerId.clear();
                             state->customerName.clear();
                             customerLabel->clear();
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("query"), typed);
                         extra.insert(QStringLiteral("limit"), 5);
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("customer_find"), extra, &reply,
                                          &error)) {
                             customerLabel->setText(S("لا يُقرأ العميل بدون الخدمة",
                                                      "The customer cannot be read without the "
                                                      "service"));
                             return;
                         }
                         const QJsonArray found =
                             reply.value(QStringLiteral("customers")).toArray();
                         if (found.size() == 1) {
                             const QJsonObject customer = found.at(0).toObject();
                             state->customerId =
                                 customer.value(QStringLiteral("customer_id")).toString();
                             state->customerName = customer.value(QStringLiteral("name")).toString();
                             customerLabel->setText(S("لـ %1", "for %1").arg(state->customerName));
                         } else {
                             state->customerId.clear();
                             state->customerName.clear();
                             customerLabel->setText(
                                 found.isEmpty()
                                     ? S("لا يوجد عميل بهذا الرقم: أضفه من شاشة العملاء",
                                         "No customer with that: add them from the customers "
                                         "screen")
                                     : S("%1 عميل بهذا البحث: اكتب أكثر",
                                         "%1 customers match: type more")
                                           .arg(found.size()));
                         }
                     });
    QObject::connect(customerField, &QLineEdit::textChanged, customerDebounce,
                     [customerDebounce]() { customerDebounce->start(); });
    // The method buttons only choose which fields are shown and what the note
    // under them says; the service checks the arithmetic again when the sale is
    // posted, so a wrong figure cannot reach the database through this screen.
    auto chooseMethod = [state, render](const QString &method) {
        if (state->payMethod == method)
            return;
        state->payMethod = method;
        // -1 is not a figure the cash field can be holding, so the till takes
        // the field back and fills in what this method leaves for cash.
        state->lastCashAuto = -1;
        render();
    };
    QObject::connect(cashButton, &QPushButton::clicked, page,
                     [chooseMethod]() { chooseMethod(QStringLiteral("cash")); });
    QObject::connect(cardButton, &QPushButton::clicked, page,
                     [chooseMethod]() { chooseMethod(QStringLiteral("card")); });
    QObject::connect(mixedButton, &QPushButton::clicked, page,
                     [chooseMethod]() { chooseMethod(QStringLiteral("mixed")); });

    QObject::connect(postButton, &QPushButton::clicked, page, [state, render, postButton, status,
                                                              dataDir, received, card, cardType]() {
        if (state->lines.isEmpty())
            return;
        // What the customer is paying with, as a list. The service checks every
        // figure again and refuses the sale if the parts do not come to the
        // total, so this screen cannot write a sale the drawer did not see.
        const int total = state->lastTotal;
        const bool cardMode = state->payMethod == QLatin1String("card");
        const bool mixedMode = state->payMethod == QLatin1String("mixed");
        int onCard = 0;
        if (cardMode) {
            onCard = total;
        } else if (mixedMode) {
            bool cardOk = parseMoneyText(card->text(), &onCard);
            if (!cardOk || onCard <= 0 || onCard > total) {
                status->setText(S("المبلغ على البطاقة غير صالح: أدخل مبلغًا أكبر من صفر ولا يزيد "
                                  "على الإجمالي",
                                  "The amount on the card is not valid: it must be more than "
                                  "zero and no more than the total"));
                return;
            }
        }
        int given = 0;
        if (!cardMode) {
            bool amountOk = parseMoneyText(received->text(), &given);
            if (!amountOk || given < total - onCard) {
                status->setText(S("المبلغ المستلم أقل من الباقي المطلوب نقدًا",
                                  "The amount received is short of what is due in cash"));
                return;
            }
        }
        QJsonArray payments;
        if (onCard > 0) {
            QJsonObject row;
            row.insert(QStringLiteral("method"), QStringLiteral("card"));
            row.insert(QStringLiteral("card_type"), cardType->currentData().toString());
            row.insert(QStringLiteral("amount_piasters"), onCard);
            row.insert(QStringLiteral("tendered_piasters"), onCard);
            payments.append(row);
        }
        if (!cardMode) {
            QJsonObject row;
            row.insert(QStringLiteral("method"), QStringLiteral("cash"));
            row.insert(QStringLiteral("amount_piasters"), total - onCard);
            row.insert(QStringLiteral("tendered_piasters"), given);
            payments.append(row);
        }
        postButton->setEnabled(false);
        status->setText(S("جارٍ تسجيل الفاتورة…", "Posting the sale…"));
        QJsonObject sale;
        QString error;
        if (!postSaleToService(dataDir, state->lines, payments, state->customerId, &sale, &error)) {
            state->lastError = error;
            qWarning("post_sale refused: %s", qPrintable(error));
            status->setText(S("لم تُسجَّل الفاتورة: ", "The sale was not posted: ")
                            + tillMessage(error));
            postButton->setEnabled(true);
            return;
        }
        state->lastSale = sale;
        state->lastError.clear();
        state->lines.clear();
        state->selectedLine = -1;
        render();
        if (g_refreshDashboard)
            g_refreshDashboard();
    });

    // F8 voids the sale that was just posted, for a till where the cashier is
    // on the keyboard and not on the mouse. The key is bound to the page and
    // not to the button: a sale that has given something back answers the key
    // with the reason it cannot be voided, where a key bound to a button that
    // is no longer on screen would answer with silence.
    auto *voidShortcut = new QShortcut(QKeySequence(Qt::Key_F8), page);
    QObject::connect(voidShortcut, &QShortcut::activated, voidButton,
                     [voidButton]() { voidButton->click(); });

    QObject::connect(voidButton, &QPushButton::clicked, page,
                     [state, render, status, dataDir, voidButton]() {
                         if (state->lastSale.isEmpty())
                             return;
                         const QString saleId =
                             state->lastSale.value(QStringLiteral("sale_id")).toString();
                         if (saleId.isEmpty())
                             return;
                         // F8 still reaches here on a sale that has given
                         // something back, where the button is gone. Say why
                         // instead of asking for a reason that cannot be used.
                         int alreadyBack = 0;
                         for (const QJsonValue &value :
                              state->lastSale.value(QStringLiteral("lines")).toArray())
                             alreadyBack += value.toObject()
                                                .value(QStringLiteral("returned_quantity"))
                                                .toInt();
                         if (alreadyBack > 0) {
                             status->setText(S(
                                 "لم تُلغَ الفاتورة: عليها إرجاع مسجّل، فإلغاؤها يعكسها مرتين. "
                                 "أعِد ما تبقّى منها بدل إلغائها.",
                                 "The sale was not voided: it has a return recorded against it, "
                                 "and voiding it would reverse it twice. Return what is left of "
                                 "it instead."));
                             return;
                         }
                         QString code;
                         QString text;
                         if (!askReason(voidButton->window(), S("إلغاء الفاتورة", "Void sale"),
                                        S("لماذا تُلغى الفاتورة؟ يُحفظ السبب مع مستند الإلغاء.",
                                          "Why is this sale being voided? The reason is stored "
                                          "with the reversing document."),
                                        &code, &text))
                             return;
                         voidButton->setEnabled(false);
                         QJsonObject voidDocument;
                         QJsonObject sale;
                         QString error;
                         if (!voidSaleInService(dataDir, saleId, code, text, &voidDocument, &sale,
                                                &error)) {
                             qWarning("void_sale refused: %s", qPrintable(error));
                             const QString said =
                                 error == QLatin1String("sale-returned")
                                     ? S("عليها إرجاع مسجّل، فإلغاؤها يعكسها مرتين. أعِد ما تبقّى منها.",
                                         "it has a return recorded against it, and voiding it "
                                         "would reverse it twice. Return what is left of it.")
                                     : tillMessage(error);
                             status->setText(S("لم تُلغَ الفاتورة: ", "The sale was not voided: ")
                                             + said);
                             voidButton->setEnabled(true);
                             return;
                         }
                         state->lastSale = sale;
                         state->lastVoid = voidDocument;
                         render();
                         if (g_refreshDashboard)
                             g_refreshDashboard();
                     });

    QObject::connect(returnButton, &QPushButton::clicked, page,
                     [state, render, status, dataDir, returnButton]() {
                         if (state->lastSale.isEmpty())
                             return;
                         const QString saleId =
                             state->lastSale.value(QStringLiteral("sale_id")).toString();
                         if (saleId.isEmpty())
                             return;
                         QVector<QPair<int, int>> lines;
                         QString code;
                         QString text;
                         if (!askReturnQuantities(returnButton->window(), state->lastSale, &lines,
                                                  &code, &text))
                             return;
                         if (lines.isEmpty()) {
                             status->setText(S("لم تُحدَّد كمية للإرجاع، فلم يُسجَّل شيء.",
                                               "No quantity was chosen, so nothing was returned."));
                             return;
                         }
                         returnButton->setEnabled(false);
                         QJsonObject returnDocument;
                         QJsonObject sale;
                         QString error;
                         if (!returnSaleInService(dataDir, saleId, lines, code, text,
                                                  &returnDocument, &sale, &error)) {
                             qWarning("return_sale refused: %s", qPrintable(error));
                             status->setText(S("لم يُسجَّل الإرجاع: ", "The return was not recorded: ")
                                             + tillMessage(error));
                             returnButton->setEnabled(true);
                             return;
                         }
                         state->lastSale = sale;
                         state->lastReturn = returnDocument;
                         // A sale can come back in pieces: the customer brings
                         // one box now and another next week. The button was
                         // switched off before the call and switched back on
                         // only when the call failed, so after the first return
                         // the rest of the sale could never be returned. It
                         // goes back on here, and the dialog decides what is
                         // still returnable from the sale the service just
                         // handed back.
                         returnButton->setEnabled(true);
                         render();
                         if (g_refreshDashboard)
                             g_refreshDashboard();
                     });

    QObject::connect(pdfButton, &QPushButton::clicked, page,
                     [state, status, dataDir, pdfButton]() {
                         if (state->lastSale.isEmpty())
                             return;
                         const QString directory = QDir(dataDir).filePath(QStringLiteral("receipts"));
                         if (!QDir().mkpath(directory)) {
                             logBehindTheCounter("receipts folder could not be made", directory);
                             status->setText(S("تعذّر تجهيز مجلد الإيصالات. تحقّق من مساحة القرص ثم أعد المحاولة.",
                                               "The receipts folder could not be prepared. Check the "
                                               "disk space and try again."));
                             return;
                         }
                         // He decides where the slip goes: the name the
                         // program would use is filled in, the folder is his
                         // own to change, and the dialog that asks is this
                         // program's own, drawn like every other one here.
                         const QString suggested = QDir(directory).filePath(
                             QStringLiteral("receipt-%1.pdf")
                                 .arg(state->lastSale.value(QStringLiteral("number")).toInt(), 6, 10,
                                      QLatin1Char('0')));
                         const QString path =
                             chooseFileToSave(pdfButton,
                                              S("أين يُحفظ الإيصال؟",
                                                "Where should the receipt be saved?"),
                                              suggested, S("ملف PDF (*.pdf)", "PDF file (*.pdf)"));
                         if (path.isEmpty())
                             return;
                         QString error;
                         if (!writeReceiptPdf(path, state->lastSale, pdfButton->font(), &error)) {
                             logBehindTheCounter("receipt pdf failed",
                                                 path + QLatin1String(": ") + error);
                             status->setText(S("لم يُحفظ الإيصال. جرّب مرة أخرى.",
                                               "The receipt was not saved. Try again."));
                             return;
                         }
                         logBehindTheCounter("receipt pdf saved", path);
                         status->setText(S("حُفظ الإيصال.", "The receipt was saved."));
                     });

    QObject::connect(invoiceButton, &QPushButton::clicked, page,
                     [state, status, dataDir, invoiceButton]() {
                         if (state->lastSale.isEmpty())
                             return;
                         const QString directory = QDir(dataDir).filePath(QStringLiteral("receipts"));
                         if (!QDir().mkpath(directory)) {
                             logBehindTheCounter("invoices folder could not be made", directory);
                             status->setText(S("تعذّر تجهيز مجلد الفواتير. تحقّق من مساحة القرص ثم أعد المحاولة.",
                                               "The invoices folder could not be prepared. Check the "
                                               "disk space and try again."));
                             return;
                         }
                         // The customer's phone and address come from the
                         // customer record the sale points at. A walk-in sale
                         // points at nobody and the invoice prints without a
                         // customer block.
                         QJsonObject customer;
                         const QString customerId =
                             state->lastSale.value(QStringLiteral("customer_id")).toString();
                         if (!customerId.isEmpty()) {
                             QJsonObject extra;
                             extra.insert(QStringLiteral("customer_id"), customerId);
                             QJsonObject reply;
                             QString error;
                             if (serviceCall(dataDir, QStringLiteral("customer_get"), extra, &reply,
                                             &error))
                                 customer = reply.value(QStringLiteral("customer")).toObject();
                         }
                         const QString path = QDir(directory).filePath(
                             QStringLiteral("invoice-%1.pdf")
                                 .arg(state->lastSale.value(QStringLiteral("number")).toInt(), 6, 10,
                                      QLatin1Char('0')));
                         QString error;
                         if (!writeInvoicePdf(path, state->lastSale, customer, invoiceButton->font(),
                                              &error)) {
                             logBehindTheCounter("invoice pdf failed",
                                                 path + QLatin1String(": ") + error);
                             status->setText(S("لم تُحفظ الفاتورة. جرّب مرة أخرى.",
                                               "The invoice was not saved. Try again."));
                             return;
                         }
                         logBehindTheCounter("invoice pdf saved", path);
                         status->setText(S("حُفظت الفاتورة.", "The invoice was saved."));
                     });

    QObject::connect(printButton, &QPushButton::clicked, page,
                     [state, status, printButton, dataDir]() {
                         if (state->lastSale.isEmpty())
                             return;
                         const dawak::printing::PrinterProfile profile = loadPrinterProfile();
                         const QImage sheet =
                             renderReceiptForPrinter(state->lastSale, printButton->font(), profile);
                         const int number =
                             state->lastSale.value(QStringLiteral("number")).toInt();
                         // The attempt is the sale: the same sale printed
                         // twice is the same document in the queue, which is
                         // how a retry after a timeout is recognised instead
                         // of arriving as a second receipt.
                         const QString attempt =
                             state->lastSale.value(QStringLiteral("sale_id")).toString();
                         const dawak::printing::PrintOutcome outcome =
                             printImage(sheet, profile,
                                        attempt.isEmpty()
                                            ? QStringLiteral("DAWAK receipt %1").arg(number)
                                            : attempt);
                         if (outcome.submitted) {
                             // Whether this is a reprint is asked of the sale in
                             // the database, not of this run's memory: the
                             // paper jam and the reprint have a restart between
                             // them, and a count kept in the window forgot.
                             QJsonObject printedExtra;
                             printedExtra.insert(QStringLiteral("sale_id"),
                                                 state->lastSale.value(QStringLiteral("sale_id"))
                                                     .toString());
                             QJsonObject printedReply;
                             QString printedError;
                             bool reprint = false;
                             if (serviceCall(dataDir, QStringLiteral("receipt_mark_printed"),
                                             printedExtra, &printedReply, &printedError)) {
                                 reprint = printedReply.value(QStringLiteral("already_printed"))
                                               .toBool();
                             } else {
                                 logBehindTheCounter("receipt_mark_printed failed", printedError);
                             }
                             logBehindTheCounter("receipt submitted to printer",
                                                 QStringLiteral("%1 via %2")
                                                     .arg(number)
                                                     .arg(profile.queueName));
                             status->setText(
                                 (reprint ? S("أُعيد إرسال الإيصال إلى الطابعة. ", "The receipt was sent again. ")
                                          : S("أُرسل الإيصال إلى الطابعة. ", "The receipt was sent to the printer. "))
                                 + S("الورقة نفسها هي الدليل على الطباعة.",
                                     "The paper itself is the proof it printed."));
                             return;
                         }
                         // The sale stands whatever happened here. Printing is
                         // downstream of a posted sale and never touches it.
                         status->setText(outcome.errorText.isEmpty()
                                             ? S("لم يُطبع الإيصال.", "The receipt was not printed.")
                                             : outcome.errorText);
                     });

    layout->addWidget(invoice, 1);
    // Under the invoice, where Joa asked for it: the lots of the selected line,
    // on the page rather than in a box that has to be dismissed between items.
    layout->addWidget(batchPanel, 0);
    // The invoice is the working surface at a till and the catalogue is
    // reference, so the invoice takes about 45% of the window and the list has
    // the rest. It was the other way round: a 330 px invoice beside a 650 px
    // list could not show three lines and its price column was clipped.
    invoice->setMinimumWidth(340);

    // How tall the answer's card may be. The invoice keeps its own floor, so a
    // search can never push the totals, the customer field or the pay button
    // under the fold; what is left over goes to the results, one whole row at a
    // time, up to eight rows, and the rest of the list is reached by its own
    // scrollbar. The card's height is measured from the live page, not from a
    // number of pixels guessed for one language: the Arabic row is taller.
    *fitResults = [page, layout, medicines, results, resultsCard, resultsTitle, resultsLayout,
                   listFooter, invoice, batchPanel, shownRows, fitResults, fitting,
                   preciseFit]() {
        if (!resultsCard->isVisible())
            return;
        const int rowHeight = qMax(1, gridRowHeight(results->font()));
        const int headerHeight = qMax(34, results->horizontalHeader()->height());
        const QMargins pageMargins = layout->contentsMargins();
        const QMargins cardMargins = resultsLayout->contentsMargins();
        // The card's own furniture - its heading, its count and the gaps between
        // them - is part of what it needs; leaving it out of the sum squeezed the
        // table until the count was printed over its last row.
        const int chrome = resultsTitle->sizeHint().height() + listFooter->sizeHint().height()
                           + 2 * resultsLayout->spacing() + cardMargins.top() + cardMargins.bottom();
        const int invoiceFloor = qMax(220, invoice->minimumSizeHint().height());
        const int panelHeight = batchPanel->isVisible() ? batchPanel->height() : 0;
        const int room = page->height() - pageMargins.top() - pageMargins.bottom()
                         - medicines->height() - panelHeight - invoiceFloor
                         - 3 * layout->spacing() - chrome;
        // Rows are measured one at a time from the rows themselves, not from one
        // row height for both languages: an Arabic answer carries a two-line name
        // and is taller than the Latin one, and a height counted with the Latin
        // number cut the last Arabic answer through its middle. The card takes as
        // many whole rows as the page has room for, and no more.
        // A row's own height, asked of the delegate that will draw it. The grid's
        // row height is the floor; a name that wraps to a second line makes the
        // row taller, and Arabic names do that more often than Latin ones.
        const bool precise = *preciseFit;
        auto rowPixels = [results, rowHeight, precise](int row) {
            // On the second pass the header has already sized every row for the
            // width it is drawn at, and its own section height is the truth. The
            // measurement below is the first pass, before any of that exists.
            if (precise) {
                const int section = results->verticalHeader()->sectionSize(row);
                if (section > 0)
                    return qMax(rowHeight, section);
            }
            const QModelIndex index = results->model()->index(row, MedicineGridModel::NameColumn);
            QStyleOptionViewItem option;
            option.font = results->font();
            option.widget = results;
            option.rect = QRect(0, 0,
                                qMax(60, results->columnWidth(MedicineGridModel::NameColumn)),
                                rowHeight);
            const int measured = results->itemDelegate()->sizeHint(option, index).height();
            // The header settles on the height the row is actually drawn at, and
            // that is the number that counts; the measurement above is a first
            // pass and runs a few pixels a row short.
            return qMax(rowHeight, measured);
        };
        // No padding under the rows: ten spare pixels showed the top of the next
        // answer as a strip of letters under the last whole row.
        int tableHeight = headerHeight;
        int rows = 0;
        while (rows < *shownRows) {
            const int next = rowPixels(rows);
            if (tableHeight + next > room)
                break;
            tableHeight += next;
            ++rows;
        }
        if (rows <= 0) {
            // No room for a single row without taking the invoice's floor: the
            // count still says how many matched, and the card says only that.
            if (results->isVisible())
                results->setVisible(false);
            return;
        }
        // The table and its card are both pinned to the whole rows that fit: the
        // card is the thing the layout measures, so it is the thing that must be
        // exact. A card left to its own size hint was squeezed under the table's
        // height and the last answer came out cut in half.
        const int cardHeight = tableHeight + chrome;
        if (results->minimumHeight() != tableHeight || results->maximumHeight() != tableHeight)
            results->setFixedHeight(tableHeight);
        if (resultsCard->minimumHeight() != cardHeight
            || resultsCard->maximumHeight() != cardHeight)
            resultsCard->setFixedHeight(cardHeight);
        if (!results->isVisible() && *shownRows > 0)
            results->setVisible(true);
        // And once more after the layout has run, with the row heights the header
        // has settled on. The guard keeps the two passes from chasing each other.
        if (!*fitting && !precise && *shownRows > 0) {
            *fitting = true;
            *preciseFit = true;
            QTimer::singleShot(0, page, [fitResults, fitting, preciseFit]() {
                *fitting = false;
                (*fitResults)();
                *preciseFit = false;
            });
        }
    };
    page->installEventFilter(new ResizeFilter(page, [fitResults]() { (*fitResults)(); }));
    return page;
}

// The shop's own details, typed here once and printed on every receipt.
//
// This screen exists because the slip needs a name, an address, a phone and the
// two numbers an inspector asks for, and the program cannot know any of them.
// Nothing here is required: a field left empty prints nothing at all, so a shop
// that fills in only its name gets a slip with only its name on it.
// Money typed into a box, read the same way everywhere it is typed. Defined
// with the other money helpers below; Settings needs it before that point.
bool piastersFromText(const QString &text, int *piasters);

QWidget *buildSettings(const QFont &heading, const QFont &body, const QFont &small,
                       const QString &dataDir, QLabel *brandLabel, bool canEditStaffSignIn,
                       bool requireStaffSignIn)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    auto *titleRow = new QWidget;
    auto *titleLayout = new QHBoxLayout;
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(8);
    titleRow->setLayout(titleLayout);
    titleLayout->addWidget(makeLabel(S("بيانات الصيدلية", "The shop's details"), heading, kInk), 1);
    layout->addWidget(titleRow);

    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 12, 14, 12);
    panelLayout->setSpacing(8);
    panel->setLayout(panelLayout);
    panelLayout->addWidget(makeLabel(S("تُطبع هذه البيانات في رأس كل إيصال. الحقل الفارغ لا يُطبع. "
                                       "ما تراه بحروف x هو شكل الحقل، وليس قيمة محفوظة.",
                                       "These details print in the header of every receipt. An "
                                       "empty field prints nothing. The x's show the shape of a "
                                       "field; they are not saved values."),
                                     small, kMuted));

    auto makeField = [body](const QString &placeholder) {
        return formField(body, placeholder);
    };
    // Two columns, the way the customer form is laid out: a label above every
    // box, and the grid mirrors itself in Arabic.
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(2);
    auto addLabelled = [grid, small](int row, int column, const QString &text,
                                     QLineEdit *field) {
        grid->addWidget(makeLabel(text, small, kMuted), row * 2, column);
        grid->addWidget(field, row * 2 + 1, column);
    };
    auto *name = makeField(QString());
    // Every hint on this screen is a shape, not a value: a plausible phone
    // number sitting in an empty box reads as a number already saved, and the
    // first thing a pharmacist would do is press Save believing it was set.
    auto *phone = makeField(QStringLiteral("04xxxxxxxx"));
    auto *address = makeField(QString());
    auto *licence = makeField(QStringLiteral("xxxx/xxxx"));
    auto *tax = makeField(QStringLiteral("xxx-xxx-xxx"));
    auto *pharmacist = makeField(QString());
    auto *syndicate = makeField(QStringLiteral("xxxxx"));
    addLabelled(0, 0, S("اسم الصيدلية", "Shop name"), name);
    addLabelled(0, 1, S("الهاتف", "Phone"), phone);
    addLabelled(1, 0, S("العنوان", "Address"), address);
    addLabelled(1, 1, S("رقم الترخيص", "Licence number"), licence);
    addLabelled(2, 0, S("الرقم الضريبي", "Tax registration number"), tax);
    addLabelled(2, 1, S("اسم الصيدلي", "Pharmacist's name"), pharmacist);
    addLabelled(3, 0, S("رقم نقابة الصيادلة", "Pharmacist's syndicate number"), syndicate);
    auto *openingCash = makeField(QStringLiteral("0.00"));
    addLabelled(3, 1, S("النقد الموجود قبل البرنامج (ج.م)",
                        "Cash before this program (EGP)"), openingCash);
    // The delivery fare and the areas he delivers to. Both are his numbers: the
    // program does not know what a fare is where he is, and an area list it
    // made up would send a driver to a street that does not exist.
    auto *deliveryFee = makeField(QStringLiteral("0.00"));
    addLabelled(4, 0, S("أجرة التوصيل (ج.م)", "Delivery fee (EGP)"), deliveryFee);
    auto *deliveryAreas = makeField(S("مثال: أول المدينة، شارع البحر",
                                      "For example: downtown, the sea road"));
    addLabelled(4, 1, S("مناطق التوصيل، مفصولة بفاصلة", "Delivery areas, separated by commas"),
                deliveryAreas);
    // Who to call when the program will not start. Free text, empty by default,
    // and the Help page shows it only once the shop has put something in it.
    auto *support = makeField(S("اسم ورقم من يُتَّصل به", "A name and a number to call"));
    addLabelled(5, 0, S("رقم الدعم", "Support contact"), support);
    panelLayout->addLayout(grid);
    auto *signInRequired = new QCheckBox(S("اطلب تسجيل الدخول قبل البيع", "Require staff sign-in before selling"));
    signInRequired->setFont(body);
    signInRequired->setChecked(requireStaffSignIn);
    signInRequired->setVisible(canEditStaffSignIn);
    panelLayout->addWidget(signInRequired);

    // A delivered order posting its sale is a setting, not a question: the
    // customer paid the driver at the door, so the money is in the drawer and
    // the day's takings have to show it. On by default, and the line under it
    // says what turning it off means, because a switch that quietly leaves
    // money out of the takings is worse than no switch.
    auto *postsSale = new QCheckBox(S("الطلب المُسلَّم يُسجّل بيعه",
                                      "A delivered order posts its sale"));
    postsSale->setFont(body);
    postsSale->setChecked(g_shop.deliveryPostsSale);
    panelLayout->addWidget(postsSale);
    auto *postsSaleNote = makeLabel(
        S("مفعّل: يُحسب الطلب وأجرة التوصيل في مبيعات اليوم. متوقف: تبقى الطلبات "
          "المُسلَّمة خارج المبيعات، وتبقى الأجرة على الطلب وحده.",
          "On: the order and its delivery charge count in the day's takings. Off: delivered "
          "orders stay out of the takings and the fare stays on the order only."),
        small, kMuted);
    postsSaleNote->setWordWrap(true);
    postsSaleNote->setContentsMargins(24, 0, 0, 0);
    panelLayout->addWidget(postsSaleNote);

    auto *saveRow = new QWidget;
    saveRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *saveLayout = new QHBoxLayout;
    saveLayout->setContentsMargins(0, 0, 0, 0);
    saveLayout->setSpacing(8);
    saveRow->setLayout(saveLayout);
    auto *saveButton = new QPushButton(S("احفظ", "Save"));
    saveButton->setFont(body);
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setMinimumHeight(32);
    saveButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " padding: 0 18px; font-weight: bold; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
        .arg(kPrimary.name(), kOnPrimary.name()));
    saveLayout->addWidget(saveButton, 0);
    saveLayout->addStretch(1);
    panelLayout->addWidget(saveRow);
    auto *note = makeLabel(QString(), small, kMuted);
    note->setWordWrap(true);
    panelLayout->addWidget(note);
    layout->addWidget(panel, 0);
    layout->addStretch(1);

    // The boxes show what is stored, not what this window remembers: the page
    // is filled from the database when it opens.
    auto fill = [name, phone, address, licence, tax, pharmacist, syndicate, openingCash,
                 deliveryFee, deliveryAreas, support](const ShopDetails &details) {
        name->setText(details.name);
        phone->setText(details.phone);
        address->setText(details.address);
        licence->setText(details.licence);
        tax->setText(details.tax);
        pharmacist->setText(details.pharmacist);
        syndicate->setText(details.syndicate);
        openingCash->setText(details.openingCashPiasters > 0
                                 ? moneyText(details.openingCashPiasters)
                                 : QString());
        deliveryFee->setText(details.deliveryFeePiasters > 0
                                 ? moneyText(details.deliveryFeePiasters)
                                 : QString());
        deliveryAreas->setText(details.deliveryAreas);
        support->setText(details.supportContact);
    };
    QString error;
    if (readShopDetails(dataDir, &g_shop, &error))
        fill(g_shop);
    else {
        logBehindTheCounter("shop details read failed", error);
        setLeadText(note, S("تعذّرت قراءة البيانات المحفوظة. أعد تشغيل البرنامج.",
                            "The stored details could not be read. Restart the program."));
    }

    QObject::connect(saveButton, &QPushButton::clicked, [=]() {
        QJsonObject request;
        request.insert(QStringLiteral("shop_name"), name->text());
        request.insert(QStringLiteral("phone"), phone->text());
        request.insert(QStringLiteral("address"), address->text());
        request.insert(QStringLiteral("licence_number"), licence->text());
        request.insert(QStringLiteral("tax_number"), tax->text());
        request.insert(QStringLiteral("pharmacist_name"), pharmacist->text());
        request.insert(QStringLiteral("pharmacist_syndicate"), syndicate->text());
        request.insert(QStringLiteral("support_contact"), support->text());
        // The drawer figure is money: a number of pounds, never negative, and
        // left empty it means nothing was recorded rather than zero in the till.
        int openingPiasters = 0;
        if (!openingCash->text().trimmed().isEmpty()
            && !piastersFromText(openingCash->text(), &openingPiasters)) {
            note->setStyleSheet(QStringLiteral("color: #B4232F; background: transparent;"));
            setLeadText(note, S("النقد الموجود قبل البرنامج مبلغ بالجنيه، ولا يكون سالبًا.",
                                "The cash before this program is an amount in pounds, and not "
                                "negative."));
            return;
        }
        request.insert(QStringLiteral("opening_cash_piasters"),
                       openingCash->text().trimmed().isEmpty()
                           ? QString()
                           : QString::number(openingPiasters));
        int deliveryPiasters = 0;
        if (!deliveryFee->text().trimmed().isEmpty()
            && !piastersFromText(deliveryFee->text(), &deliveryPiasters)) {
            note->setStyleSheet(QStringLiteral("color: #B4232F; background: transparent;"));
            setLeadText(note, S("أجرة التوصيل مبلغ بالجنيه، ولا تكون سالبة.",
                                "The delivery fee is an amount in pounds, and not negative."));
            return;
        }
        request.insert(QStringLiteral("delivery_fee_piasters"),
                       deliveryFee->text().trimmed().isEmpty()
                           ? QString()
                           : QString::number(deliveryPiasters));
        request.insert(QStringLiteral("delivery_areas"), deliveryAreas->text().trimmed());
        if (canEditStaffSignIn)
            request.insert(QStringLiteral("staff_sign_in_required"),
                           signInRequired->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
        request.insert(QStringLiteral("delivery_posts_sale"),
                       postsSale->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
        request.insert(QStringLiteral("request_key"),
                       requestKeyFor(QStringLiteral("settings_save"), request));
        QJsonObject reply;
        QString failure;
        if (!serviceCall(dataDir, QStringLiteral("settings_save"), request, &reply, &failure)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            setLeadText(note, S("لم تُحفظ البيانات: ", "The details were not saved: ")
                            + (reason.isEmpty() ? failure : reason));
            note->setStyleSheet(QStringLiteral("color: #B4232F; background: transparent;"));
            return;
        }
        forgetRequestKey(QStringLiteral("settings_save"));
        // The slip and the header band read this copy, so a receipt saved right
        // after this click carries what was just typed.
        g_shop = shopDetailsFrom(reply.value(QStringLiteral("settings")).toObject());
        fill(g_shop);
        postsSale->setChecked(g_shop.deliveryPostsSale);
        if (brandLabel && !g_shop.name.isEmpty())
            brandLabel->setText(g_shop.name);
        note->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(kMuted.name()));
        // On the side the page starts from: the label is made empty and filled
        // in later, and an empty label takes the left edge whatever the
        // language, which put this line at the far left of an Arabic card with
        // its button at the right.
        setLeadText(note, S("حُفظت بيانات الصيدلية.", "The shop's details are saved."));
    });
    // A copy of the books in one file, and the way back to it. It sits in
    // Settings because it is the shop's own business rather than a daily task:
    // it is done before the machine goes for repair, at the end of a month, or
    // before something big changes.
    auto *backupPanel = new QWidget;
    styleBox(backupPanel,
             QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                 .arg(kPanel.name(), kRule.name()));
    auto *backupLayout = new QVBoxLayout;
    backupLayout->setContentsMargins(14, 12, 14, 12);
    backupLayout->setSpacing(8);
    backupPanel->setLayout(backupLayout);
    backupLayout->addWidget(makeLabel(
        S("نسخة احتياطية: كل ما في البرنامج - الأدوية والمبيعات والأرصدة - في ملف واحد "
          "يمكن نقله على فلاشة أو إرساله. الاستعادة تُرجع البيانات إلى اللحظة التي أُخذت "
          "فيها النسخة.",
          "A backup is everything the program holds - medicines, sales and balances - in one "
          "file you can carry on a flash drive. Restoring puts the data back to the moment the "
          "copy was taken."),
        small, kMuted));

    const QString primaryCss =
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name());
    const QString quietCss =
        QStringLiteral("QPushButton { background: #FFFFFF; color: %1; border: 1px solid %2;"
                       " border-radius: 8px; padding: 0 18px; font-weight: normal; }"
                       "QPushButton:hover { background: #F7F7F7; }")
            .arg(kInk.name(), kRule.name());

    auto *backupRow = new QHBoxLayout;
    backupRow->setContentsMargins(0, 0, 0, 0);
    backupRow->setSpacing(8);
    auto *backupNow = new QPushButton(S("احفظ نسخة", "Save a copy"));
    backupNow->setFont(body);
    backupNow->setCursor(Qt::PointingHandCursor);
    backupNow->setMinimumHeight(32);
    backupNow->setStyleSheet(primaryCss);
    auto *backupElsewhere =
        new QPushButton(S("احفظ نسخة في مجلد آخر", "Save a copy to another folder"));
    backupElsewhere->setFont(body);
    backupElsewhere->setCursor(Qt::PointingHandCursor);
    backupElsewhere->setMinimumHeight(32);
    backupElsewhere->setStyleSheet(quietCss);
    backupRow->addWidget(backupNow, 0);
    backupRow->addWidget(backupElsewhere, 0);
    backupRow->addStretch(1);
    backupLayout->addLayout(backupRow);

    auto *restoreRow = new QHBoxLayout;
    restoreRow->setContentsMargins(0, 0, 0, 0);
    restoreRow->setSpacing(8);
    auto *restoreFrom = new QPushButton(S("استعِد من ملف", "Restore from a file"));
    restoreFrom->setFont(body);
    restoreFrom->setCursor(Qt::PointingHandCursor);
    restoreFrom->setMinimumHeight(32);
    restoreFrom->setStyleSheet(quietCss);
    restoreRow->addWidget(restoreFrom, 0);
    restoreRow->addStretch(1);
    backupLayout->addLayout(restoreRow);

    auto *backupNote = makeLabel(QString(), small, kMuted);
    backupNote->setWordWrap(true);
    backupLayout->addWidget(backupNote);
    // The folder the program keeps its own copies in, on a line of its own and
    // in a left-to-right run: a path is Latin whatever the page's language, and
    // an Arabic window would otherwise bend it round the words beside it.
    auto *backupWhere = makeLabel(QString(), small, kMuted);
    backupWhere->setWordWrap(true);
    backupLayout->addWidget(backupWhere);
    auto *backupPathLabel = makeLabel(QString(), small, kMuted);
    backupPathLabel->setLayoutDirection(Qt::LeftToRight);
    backupPathLabel->setAlignment(Qt::AlignLeft);
    backupPathLabel->setWordWrap(true);
    backupLayout->addWidget(backupPathLabel);

    auto *backupList = new QWidget;
    backupList->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *backupListLayout = new QVBoxLayout;
    backupListLayout->setContentsMargins(0, 0, 0, 0);
    backupListLayout->setSpacing(4);
    backupList->setLayout(backupListLayout);
    backupLayout->addWidget(backupList);
    layout->addWidget(backupPanel, 0);

    auto setBackupNote = [backupNote](const QString &text, bool bad) {
        backupNote->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                      .arg(bad ? QStringLiteral("#B4232F") : kMuted.name()));
        setLeadText(backupNote, text);
    };
    // What a copy holds, in the words the shop reads it in. A copy with no
    // sales in it is not a fault - a new shop's first backup has none - so the
    // sentence counts what is there instead of warning about what is not.
    // What is inside a copy, as labelled figures. A count written into a
    // sentence would have to agree with an Arabic noun - two of a thing is a
    // dual and eleven of it is a singular - so the copy says what it holds the
    // way the dashboard does, with the name of the thing and the number.
    auto describe = [](const QJsonObject &counts) {
        return S("المبيعات: %1، الأدوية: %2",
                 "Sales: %1, medicines: %2")
            .arg(counts.value(QStringLiteral("sales")).toInt())
            .arg(counts.value(QStringLiteral("medicines")).toInt());
    };

    // Three of these call each other - a row's Restore button asks, the answer
    // runs, the run refreshes the list - so the refresh is held on the heap and
    // copied around: a plain std::function captured before it was filled in
    // would be an empty one, and calling it throws.
    auto refreshBackups = std::make_shared<std::function<void()>>();
    std::function<void(const QString &)> askToRestore;
    auto runRestore = [=](const QString &path) {
        QJsonObject request;
        request.insert(QStringLiteral("path"), path);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("backup_restore"), request, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            QString said = S("لم تُستعد النسخة.", "The copy was not restored.");
            if (reason == QLatin1String("backup-unreadable")
                || reason == QLatin1String("backup-damaged")
                || reason == QLatin1String("backup-not-dawak"))
                said = S("هذا الملف ليس نسخة من بيانات البرنامج، ولم يُغيَّر شيء.",
                         "That file is not a copy of the program's data, and nothing was "
                         "changed.");
            else if (reason == QLatin1String("unknown-backup"))
                said = S("الملف غير موجود.", "That file is not there.");
            else if (!reason.isEmpty())
                said += QStringLiteral(" ") + reason;
            else if (!error.isEmpty())
                said += QStringLiteral(" ") + error;
            setBackupNote(said, true);
            return;
        }
        const QJsonObject counts = reply.value(QStringLiteral("counts")).toObject();
        setBackupNote(S("تمّت الاستعادة. ", "Restored. ") + describe(counts)
                          + S(" أغلق البرنامج وافتحه من جديد لتظهر البيانات في كل الصفحات.",
                              " Close the program and open it again so every page shows it."),
                      false);
        (*refreshBackups)();
    };
    askToRestore = [=](const QString &path) {
        QJsonObject request;
        request.insert(QStringLiteral("path"), path);
        QJsonObject inspected;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("backup_inspect"), request, &inspected, &error)
            || inspected.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            setBackupNote(S("تعذّرت قراءة هذا الملف، ولم يُغيَّر شيء.",
                            "That file could not be read, and nothing was changed."),
                          true);
            return;
        }
        const QJsonObject counts = inspected.value(QStringLiteral("counts")).toObject();
        QDialog dialog(page);
        dialog.setWindowTitle(S("الاستعادة من نسخة", "Restore from a copy"));
        // A solid card, not a wash: the page behind a dialog must not show
        // through the words that ask about replacing the shop's books.
        dialog.setObjectName(QStringLiteral("restoreCopyDialog"));
        dialog.setStyleSheet(QStringLiteral("#restoreCopyDialog { background: #FFFFFF;"
                                            " border: 1px solid %1; }")
                                 .arg(kRule.name()));
        dialog.setMinimumWidth(440);
        auto *dl = new QVBoxLayout(&dialog);
        dl->setContentsMargins(18, 14, 18, 14);
        dl->setSpacing(8);
        auto *head = makeLabel(S("نسخة بتاريخ", "A copy taken"), body, kInk);
        head->setWordWrap(true);
        dl->addWidget(head);
        // The moment the copy was taken, on its own line and left to right: an
        // Arabic paragraph given the whole stamp puts the time before the date.
        auto *when = makeLabel(inspected.value(QStringLiteral("made")).toString(), body, kInk);
        when->setLayoutDirection(Qt::LeftToRight);
        // The digits read left to right, but the line stays on the side the
        // page starts from: an Arabic dialog with its date pinned to the far
        // left reads as a line that lost its heading.
        when->setAlignment(g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft);
        dl->addWidget(when);
        auto *bodyText = makeLabel(describe(counts), body, kInk);
        bodyText->setWordWrap(true);
        dl->addWidget(bodyText);
        auto *warn = makeLabel(
            S("سيُستبدل ما في البرنامج الآن ببيانات هذه النسخة، وكل ما سُجّل بعدها لن يبقى "
              "في البرنامج. يُحفظ ما هو الآن في ملف قبل الاستبدال، ويمكن الرجوع إليه بنفس "
              "الطريقة.",
              "What the program holds now will be replaced by this copy, and anything recorded "
              "after it will no longer be in the program. What is there now is saved to a file "
              "before the change, and can be brought back the same way."),
            small, kMuted);
        warn->setWordWrap(true);
        dl->addWidget(warn);
        auto *buttons = new QHBoxLayout;
        buttons->setContentsMargins(0, 6, 0, 0);
        buttons->setSpacing(8);
        auto *go = new QPushButton(S("استعِد", "Restore"));
        go->setFont(body);
        go->setCursor(Qt::PointingHandCursor);
        go->setMinimumHeight(32);
        go->setStyleSheet(primaryCss);
        auto *cancel = new QPushButton(S("إلغاء", "Cancel"));
        cancel->setFont(body);
        cancel->setCursor(Qt::PointingHandCursor);
        cancel->setMinimumHeight(32);
        cancel->setStyleSheet(quietCss);
        buttons->addWidget(go, 0);
        buttons->addWidget(cancel, 0);
        buttons->addStretch(1);
        dl->addLayout(buttons);
        QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
        QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
        if (dialog.exec() != QDialog::Accepted)
            return;
        runRestore(path);
    };

    *refreshBackups = [=]() {
        while (QLayoutItem *item = backupListLayout->takeAt(0)) {
            if (QWidget *widget = item->widget())
                widget->deleteLater();
            delete item;
        }
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("backup_list"), QJsonObject(), &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            backupWhere->setText(QString());
            return;
        }
        const QString folder = reply.value(QStringLiteral("folder")).toString();
        const QJsonArray backups = reply.value(QStringLiteral("backups")).toArray();
        backupWhere->setText(backups.isEmpty()
                                 ? S("لا نسخة محفوظة بعد.", "No copy kept yet.")
                                 : S("النسخ المحفوظة:", "The copies kept:"));
        // The folder on its own line, left to right: a path is Latin whatever
        // the page's language, and on an Arabic page the path would otherwise be
        // bent round the words beside it and lose its first slash.
        backupPathLabel->setText(folder);
        // The five newest, which is what a shop reaches for; an older one is
        // still on the disk and can be brought back with the button above.
        for (int i = 0; i < backups.size() && i < 5; ++i) {
            const QJsonObject one = backups.at(i).toObject();
            auto *row = new QWidget;
            row->setStyleSheet(QStringLiteral("background: transparent;"));
            auto *rowLayout = new QHBoxLayout;
            rowLayout->setContentsMargins(0, 0, 0, 0);
            rowLayout->setSpacing(8);
            row->setLayout(rowLayout);
            const double bytes = one.value(QStringLiteral("bytes")).toDouble();
            // The date and the time read left to right in both languages: they
            // are digits and punctuation, and an Arabic paragraph puts the time
            // before the date when it is handed the whole thing as one line.
            auto *when = makeLabel(one.value(QStringLiteral("made")).toString(), small, kInk);
            when->setLayoutDirection(Qt::LeftToRight);
            rowLayout->addWidget(when, 1);
            // Kilobytes stop being readable at a shop's size, so a copy over a
            // megabyte is described in megabytes.
            auto *size = makeLabel(
                bytes >= 1024.0 * 1024.0
                    ? S("%1 ميجابايت", "%1 MB")
                          .arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1))
                    : S("%1 كيلوبايت", "%1 KB").arg(QString::number(bytes / 1024.0, 'f', 0)),
                small, kMuted);
            rowLayout->addWidget(size, 0);
            auto *take = new QPushButton(S("استعِد", "Restore"));
            take->setFont(small);
            take->setCursor(Qt::PointingHandCursor);
            take->setMinimumHeight(26);
            take->setStyleSheet(quietCss);
            const QString path = one.value(QStringLiteral("path")).toString();
            QObject::connect(take, &QPushButton::clicked, page,
                             [askToRestore, path]() { askToRestore(path); });
            rowLayout->addWidget(take, 0);
            backupListLayout->addWidget(row);
        }
    };

    QObject::connect(backupNow, &QPushButton::clicked, page, [=]() {
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("backup_create"), QJsonObject(), &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            setBackupNote(S("لم تُحفظ النسخة: ", "The copy was not saved: ")
                              + (error.isEmpty() ? reply.value(QStringLiteral("reason")).toString()
                                                 : error),
                          true);
            return;
        }
        const QJsonObject counts = reply.value(QStringLiteral("counts")).toObject();
        (*refreshBackups)();
        // The path goes on the line of its own, left to right, rather than into
        // the sentence: a Latin path inside an Arabic sentence loses its first
        // slash to the text direction.
        backupPathLabel->setText(reply.value(QStringLiteral("path")).toString());
        setBackupNote(S("حُفظت نسخة. ", "A copy is saved. ") + describe(counts), false);
    });
    QObject::connect(backupElsewhere, &QPushButton::clicked, page, [=]() {
        const QString folder =
            chooseFolder(page, S("اختر مجلد النسخة", "Choose the folder for the copy"));
        if (folder.isEmpty())
            return;
        QJsonObject request;
        request.insert(QStringLiteral("folder"), folder);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("backup_create"), request, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            setBackupNote(S("لم تُحفظ النسخة في هذا المجلد: ",
                            "The copy could not be saved in that folder: ")
                              + (error.isEmpty() ? reply.value(QStringLiteral("reason")).toString()
                                                 : error),
                          true);
            return;
        }
        const QJsonObject counts = reply.value(QStringLiteral("counts")).toObject();
        (*refreshBackups)();
        backupPathLabel->setText(reply.value(QStringLiteral("path")).toString());
        setBackupNote(S("حُفظت نسخة. ", "A copy is saved. ") + describe(counts), false);
    });
    QObject::connect(restoreFrom, &QPushButton::clicked, page, [=]() {
        const QString path = chooseFileToOpen(
            page, S("اختر ملف النسخة", "Choose the copy"),
            QStringLiteral("DAWAK (*.db);;All files (*)"));
        if (path.isEmpty())
            return;
        askToRestore(path);
    });
    (*refreshBackups)();

    // --- the printer ------------------------------------------------------
    // Nothing here is detected and presented as fact. The queue is the one
    // Windows lists, but the width of the head, the command set and the cut are
    // what the printer's own manual says and what its paper proved, and they
    // are typed in by whoever installs it.
    dawak::printing::PrinterProfile saved = loadPrinterProfile();
    auto *printerPanel = new QWidget;
    styleBox(printerPanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                               .arg(kPanel.name(), kRule.name()));
    auto *printerLayout = new QVBoxLayout;
    printerLayout->setContentsMargins(14, 12, 14, 12);
    printerLayout->setSpacing(8);
    printerPanel->setLayout(printerLayout);
    printerLayout->addWidget(makeLabel(
        S("الطابعة الحرارية. الاسم هو اسم الطابعة في ويندوز. عرض الرأس بالأ dots مكتوب في "
          "دليل الطابعة، ولا يُخمَّن: عرض خاطئ يقص عمود السعر.",
          "The thermal printer. The name is the printer's name in Windows. The head width in "
          "dots is in the printer's manual and is never guessed: a wrong width cuts the price "
          "column off the paper."),
        small, kMuted));

    auto *backendBox = new QComboBox;
    backendBox->addItem(S("طابعة ويندوز (الافتراضي)", "Windows printer (default)"),
                        QStringLiteral("driver"));
    backendBox->addItem(S("ESC/POS مباشر", "Raw ESC/POS"), QStringLiteral("escpos"));
    backendBox->setCurrentIndex(saved.backend == dawak::printing::Backend::EscPosRaw ? 1 : 0);

    auto *queueBox = new QComboBox;
    queueBox->setEditable(true);
    queueBox->addItems(dawak::printing::installedQueueNames());
    queueBox->setCurrentText(saved.queueName);

    auto *paperBox = new QComboBox;
    paperBox->addItem(QStringLiteral("58 mm"), QStringLiteral("58"));
    paperBox->addItem(QStringLiteral("80 mm"), QStringLiteral("80"));
    paperBox->setCurrentIndex(saved.paper == dawak::printing::PaperWidth::Mm58 ? 0 : 1);

    auto *dotsBox = new QSpinBox;
    dotsBox->setRange(0, 4096);
    dotsBox->setValue(saved.printableDots);
    dotsBox->setSpecialValueText(S("غير معروف", "not known"));

    auto *dpiBox = new QSpinBox;
    dpiBox->setRange(72, 600);
    dpiBox->setValue(saved.resolutionDpi);

    auto *rasterBox = new QComboBox;
    rasterBox->addItem(QStringLiteral("GS v 0"), QStringLiteral("gsv0"));
    rasterBox->addItem(QStringLiteral("ESC *"), QStringLiteral("escstar"));
    rasterBox->setCurrentIndex(saved.raster == dawak::printing::RasterCommand::EscStar ? 1 : 0);

    auto *cutBox = new QComboBox;
    cutBox->addItem(S("بلا قطع", "No cut"), QStringLiteral("none"));
    cutBox->addItem(S("قطع كامل", "Full cut"), QStringLiteral("full"));
    cutBox->addItem(S("قطع جزئي", "Partial cut"), QStringLiteral("partial"));
    cutBox->setCurrentIndex(saved.cut == dawak::printing::CutMode::Full      ? 1
                            : saved.cut == dawak::printing::CutMode::Partial ? 2
                                                                            : 0);

    auto *thresholdBox = new QSpinBox;
    thresholdBox->setRange(1, 254);
    thresholdBox->setValue(saved.threshold);

    auto *printerGrid = new QGridLayout;
    printerGrid->setHorizontalSpacing(10);
    printerGrid->setVerticalSpacing(2);
    auto addPrinterField = [printerGrid, small](int row, int column, const QString &caption,
                                                QWidget *field) {
        printerGrid->addWidget(makeLabel(caption, small, kMuted), row * 2, column);
        printerGrid->addWidget(field, row * 2 + 1, column);
    };
    addPrinterField(0, 0, S("الطريقة", "Route"), backendBox);
    addPrinterField(0, 1, S("الطابعة في ويندوز", "Printer in Windows"), queueBox);
    addPrinterField(1, 0, S("عرض الورق", "Roll width"), paperBox);
    addPrinterField(1, 1, S("عرض الرأس (نقطة)", "Head width (dots)"), dotsBox);
    addPrinterField(2, 0, S("الدقة", "Resolution"), dpiBox);
    addPrinterField(2, 1, S("أمر الصورة", "Image command"), rasterBox);
    addPrinterField(3, 0, S("القطع", "Cut"), cutBox);
    addPrinterField(3, 1, S("حد الأسود", "Black threshold"), thresholdBox);
    printerLayout->addLayout(printerGrid);

    auto *printerNote = makeLabel(QString(), small, kMuted);
    printerNote->setWordWrap(true);
    auto *printerRow = new QHBoxLayout;
    printerRow->setContentsMargins(0, 0, 0, 0);
    printerRow->setSpacing(8);
    auto *savePrinter = new QPushButton(S("احفظ إعدادات الطابعة", "Save the printer settings"));
    savePrinter->setFont(body);
    savePrinter->setCursor(Qt::PointingHandCursor);
    savePrinter->setMinimumHeight(32);
    savePrinter->setStyleSheet(primaryCss);
    auto *testPrint = new QPushButton(S("اطبع ورقة اختبار", "Print a test sheet"));
    testPrint->setFont(body);
    testPrint->setCursor(Qt::PointingHandCursor);
    testPrint->setMinimumHeight(32);
    testPrint->setStyleSheet(quietCss);
    printerRow->addWidget(savePrinter, 0);
    printerRow->addWidget(testPrint, 0);
    printerRow->addStretch(1);
    printerLayout->addLayout(printerRow);
    printerLayout->addWidget(printerNote);
    layout->addWidget(printerPanel);

    auto profileFromFields = [=]() {
        dawak::printing::PrinterProfile profile;
        profile.backend = backendBox->currentData().toString() == QLatin1String("escpos")
                              ? dawak::printing::Backend::EscPosRaw
                              : dawak::printing::Backend::WindowsDriver;
        profile.queueName = queueBox->currentText().trimmed();
        profile.paper = paperBox->currentData().toString() == QLatin1String("58")
                            ? dawak::printing::PaperWidth::Mm58
                            : dawak::printing::PaperWidth::Mm80;
        profile.printableDots = dotsBox->value();
        profile.resolutionDpi = dpiBox->value();
        profile.raster = rasterBox->currentData().toString() == QLatin1String("escstar")
                             ? dawak::printing::RasterCommand::EscStar
                             : dawak::printing::RasterCommand::GsV0;
        const QString cut = cutBox->currentData().toString();
        profile.cut = cut == QLatin1String("full")      ? dawak::printing::CutMode::Full
                      : cut == QLatin1String("partial") ? dawak::printing::CutMode::Partial
                                                        : dawak::printing::CutMode::None;
        profile.threshold = thresholdBox->value();
        return profile;
    };

    QObject::connect(savePrinter, &QPushButton::clicked, page, [=]() {
        savePrinterProfile(profileFromFields());
        setLeadText(printerNote, S("حُفظت إعدادات الطابعة على هذا الجهاز.",
                                   "The printer settings are saved on this computer."));
        printerNote->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(kMuted.name()));
    });

    QObject::connect(testPrint, &QPushButton::clicked, page, [=]() {
        const dawak::printing::PrinterProfile profile = profileFromFields();
        savePrinterProfile(profile);
        const QImage sheet = renderTestReceipt(body, profile);
        const dawak::printing::PrintOutcome outcome =
            printImage(sheet, profile, QStringLiteral("DAWAK printing test"));
        // Submitted, not printed: only the person holding the paper knows that.
        setLeadText(printerNote,
                    outcome.submitted
                        ? S("أُرسلت ورقة الاختبار إلى الطابعة. الورقة نفسها هي الدليل.",
                            "The test sheet was submitted to the printer. The paper itself is "
                            "the proof.")
                        : outcome.errorText);
        printerNote->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                       .arg(outcome.submitted ? kMuted.name()
                                                              : QColor(QStringLiteral("#B4232F")).name()));
    });

    return page;
}

// The price a medicine is missing, asked for once at the till.
//
// A medicine can arrive from the catalogue with no price at all, or with a zero
// where a price belongs. Neither is a free medicine: the till would put nothing
// on the line and the shop would hand it over. The person holding it at the
// counter is the one who knows what it costs, so the till asks, writes the price
// onto the medicine so it is never asked again, and puts the line on the
// invoice. Cancelling writes nothing and rings nothing.
int showPriceForm(QWidget *parent, const QFont &heading, const QFont &body, const QFont &small,
                  const QString &dataDir, const QString &nameAr, const QString &nameEn,
                  const QString &medicineId)
{
    QWidget *window = parent ? parent->window() : nullptr;
    QWidget *scrim = nullptr;
    if (window) {
        scrim = new QWidget(window);
        scrim->setGeometry(window->rect());
        scrim->setStyleSheet(QStringLiteral("background: rgba(15, 23, 42, 0.62);"));
        scrim->show();
        scrim->raise();
    }

    auto *dialog = new QDialog(window);
    dialog->setWindowTitle(S("سعر الدواء", "The medicine's price"));
    dialog->setModal(true);
    dialog->setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    auto *dialogLayout = new QVBoxLayout;
    dialogLayout->setContentsMargins(0, 0, 0, 0);
    dialog->setLayout(dialogLayout);

    auto *card = new QFrame(dialog);
    card->setObjectName(QStringLiteral("priceFormCard"));
    card->setStyleSheet(QStringLiteral("#priceFormCard { background: #FFFFFF;"
                                       " border: 1px solid %1; border-radius: 8px; }")
                            .arg(kRule.name()));
    dialogLayout->addWidget(card);

    auto *outer = new QVBoxLayout;
    outer->setContentsMargins(20, 16, 20, 16);
    outer->setSpacing(10);
    card->setLayout(outer);
    outer->addWidget(makeLabel(S("هذا الدواء بلا سعر مسجّل", "This medicine has no price recorded"),
                               heading, kInk));
    // The medicine is named: the pharmacist may have scanned it off the shelf
    // and a form that does not say which medicine it is asking about is a form
    // that gets a price typed against the wrong box.
    const MedicineNames names = medicineNames(nameAr, nameEn, false, g_lang != Lang::Arabic);
    auto *name = makeLabel(isolateRuns(names.lead), body, kMuted);
    name->setWordWrap(true);
    outer->addWidget(name);

    auto *fieldRow = new QHBoxLayout;
    fieldRow->setContentsMargins(0, 0, 0, 0);
    fieldRow->setSpacing(8);
    auto *priceLabel = makeLabel(S("السعر ج.م", "Price, EGP"), body, kInk);
    priceLabel->setFixedWidth(dawak::metrics::FormLabelWidth);
    auto *field = new QLineEdit;
    field->setObjectName(QStringLiteral("priceField"));
    field->setFont(body);
    field->setFixedHeight(dawak::metrics::ControlHeight);
    field->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                        " border-radius: 4px; padding: 4px 6px;")
                             .arg(kRule.name()));
    fieldRow->addWidget(priceLabel, 0);
    fieldRow->addWidget(field, 1);
    outer->addLayout(fieldRow);

    auto *note = makeLabel(S("يُحفظ السعر على الدواء، فلا يُسأل عنه مرة أخرى.",
                             "The price is saved on the medicine, so it is not asked for again."),
                           small, kMuted);
    note->setWordWrap(true);
    outer->addWidget(note);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(8);
    buttonRow->addStretch(1);
    auto *cancel = new QPushButton(S("إلغاء", "Cancel"));
    cancel->setFont(body);
    cancel->setFixedHeight(dawak::metrics::ControlHeight);
    auto *save = new QPushButton(S("حفظ السعر", "Save the price"));
    save->setFont(body);
    save->setFixedHeight(dawak::metrics::ControlHeight);
    save->setObjectName(QStringLiteral("primaryAction"));
    // The same clothes as Complete sale: the till's one green button is the
    // button that finishes the job, and this form is a step of the same job.
    save->setStyleSheet(QStringLiteral("QPushButton#primaryAction { background: %1; color: %2;"
                                       " border: 1px solid %1; border-radius: 8px;"
                                       " font-weight: bold; padding: 0 16px; }")
                            .arg(kPrimary.name(), kOnPrimary.name()));
    buttonRow->addWidget(cancel, 0);
    buttonRow->addWidget(save, 0);
    outer->addLayout(buttonRow);

    int saved = 0;
    QObject::connect(cancel, &QPushButton::clicked, dialog, [dialog]() { dialog->reject(); });
    QObject::connect(field, &QLineEdit::returnPressed, save, &QPushButton::click);
    QObject::connect(save, &QPushButton::clicked, dialog,
                     [=, &saved]() {
                         int piasters = 0;
                         if (!parseMoneyText(field->text(), &piasters) || piasters <= 0) {
                             note->setText(S("أدخل سعرًا أكبر من صفر: السعر صفر يعني أن الدواء "
                                             "يُعطى بلا مقابل، وهذا قرار لا يُتخذ في التلي.",
                                             "Enter a price above zero: a price of zero means the "
                                             "medicine is given away, and that is not a decision "
                                             "for the till."));
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("medicine_id"), medicineId);
                         extra.insert(QStringLiteral("price_piasters"), piasters);
                         QJsonObject reply;
                         QString error;
                         save->setEnabled(false);
                         const bool ok =
                             serviceCall(dataDir, QStringLiteral("medicine_price"), extra, &reply,
                                         &error)
                             && reply.value(QStringLiteral("status")).toString()
                                    == QLatin1String("ok");
                         save->setEnabled(true);
                         if (!ok) {
                             logBehindTheCounter("medicine_price refused",
                                                 reply.value(QStringLiteral("reason")).toString()
                                                     + error);
                             note->setText(S("لم يُحفظ السعر. جرّب مرة أخرى.",
                                             "The price was not saved. Try again."));
                             return;
                         }
                         saved = piasters;
                         dialog->accept();
                     });
    field->setFocus();
    dialog->resize(460, dialog->sizeHint().height());
    if (window) {
        const QPoint origin = window->mapToGlobal(QPoint(0, 0));
        dialog->move(origin.x() + (window->width() - dialog->width()) / 2,
                     origin.y() + (window->height() - dialog->height()) / 2);
    }
    dialog->exec();
    dialog->deleteLater();
    if (scrim) {
        scrim->hide();
        scrim->deleteLater();
    }
    return saved;
}

// The medicine form. Two fields to a row: the labels keep one column and the
// fields the next, so the long name and the short barcode line up down the
// dialog instead of each field starting where its own label happens to end.
void showMedicineForm(QWidget *parent, const QFont &heading, const QFont &body, const QFont &small,
                      const QString &dataDir, const std::function<void()> &onSaved,
                      const QJsonObject &existing = QJsonObject())
{
    // The same form adds a medicine and edits one. Two forms would drift: the
    // validation, the price rule and the field order are the same either way,
    // and only the heading, the button and the id that goes back differ.
    const bool editing = !existing.value(QStringLiteral("medicine_id")).toString().isEmpty();
    // A form over a page that stays bright is read as a panel lying on the
    // table: the table's rows and the search box show past its edges. The page
    // is dimmed behind it, the form carries its own frame and its own heading,
    // and it sits in the middle of the window rather than wherever it lands.
    QWidget *window = parent ? parent->window() : nullptr;
    QWidget *scrim = nullptr;
    if (window) {
        scrim = new QWidget(window);
        scrim->setGeometry(window->rect());
        // The wash covers the whole window, the band above the pages included.
        // At 45% the band only moved from (18,63,115) to (17,45,83) and read as
        // full colour next to the dimmed page; the pharmacist cannot tell a
        // dimmed header from a bright one, so the wash is heavy enough to see.
        scrim->setStyleSheet(QStringLiteral("background: rgba(15, 23, 42, 0.62);"));
        scrim->show();
        scrim->raise();
    }

    auto *dialog = new QDialog(window);
    dialog->setWindowTitle(editing ? S("تعديل دواء", "Edit a medicine")
                                   : S("إضافة دواء", "Add a medicine"));
    dialog->setModal(true);
    dialog->setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    auto *dialogLayout = new QVBoxLayout;
    dialogLayout->setContentsMargins(0, 0, 0, 0);
    dialog->setLayout(dialogLayout);

    // The dialog is a top-level window, and with no window manager it draws no
    // edge of its own, so the frame and the white ground belong to the card.
    auto *card = new QFrame(dialog);
    card->setObjectName(QStringLiteral("medicineFormCard"));
    card->setStyleSheet(QStringLiteral("#medicineFormCard { background: #FFFFFF;"
                                       " border: 1px solid %1; border-radius: 8px; }")
                            .arg(kRule.name()));
    dialogLayout->addWidget(card);

    auto *outer = new QVBoxLayout;
    outer->setContentsMargins(20, 16, 20, 16);
    outer->setSpacing(10);
    card->setLayout(outer);

    outer->addWidget(makeLabel(editing ? S("تعديل دواء", "Edit a medicine")
                                       : S("إضافة دواء", "Add a medicine"),
                               heading, kInk));
    auto *headRule = new QFrame;
    headRule->setFrameShape(QFrame::HLine);
    headRule->setStyleSheet(QStringLiteral("color: %1;").arg(kRule.name()));
    outer->addWidget(headRule);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(8);
    outer->addLayout(grid);
    grid->setColumnMinimumWidth(0, dawak::metrics::FormLabelWidth);
    grid->setColumnMinimumWidth(2, dawak::metrics::FormLabelWidth);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);

    auto addField = [grid, body](int row, int column, const QString &labelText) {
        auto *label = makeLabel(labelText, body, kInk);
        label->setWordWrap(false);
        label->setFixedWidth(dawak::metrics::FormLabelWidth);
        auto *field = new QLineEdit;
        field->setFont(body);
        field->setFixedHeight(dawak::metrics::ControlHeight);
        field->setMinimumWidth(170);
        field->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                            " border-radius: 4px; padding: 4px 6px;")
                                 .arg(kRule.name()));
        grid->addWidget(label, row, column);
        grid->addWidget(field, row, column + 1);
        return field;
    };

    auto *nameAr = addField(0, 0, S("الاسم بالعربية", "Arabic name"));
    auto *nameEn = addField(0, 2, S("الاسم بالإنجليزية", "English name"));
    auto *scientific = addField(1, 0, S("المادة العلمية", "Scientific name"));
    auto *manufacturer = addField(1, 2, S("الشركة المصنعة", "Manufacturer"));
    auto *drugClass = addField(2, 0, S("التصنيف", "Class"));
    auto *route = addField(2, 2, S("طريقة الاستخدام", "Route"));
    auto *barcode = addField(3, 0, S("الباركود", "Barcode"));
    auto *price = addField(3, 2, S("السعر ج.م", "Price, EGP"));
    barcode->setLayoutDirection(Qt::LeftToRight);

    if (editing) {
        nameAr->setText(existing.value(QStringLiteral("name_ar")).toString());
        nameEn->setText(existing.value(QStringLiteral("name_en")).toString());
        scientific->setText(existing.value(QStringLiteral("scientific_name")).toString());
        manufacturer->setText(existing.value(QStringLiteral("manufacturer")).toString());
        drugClass->setText(existing.value(QStringLiteral("drug_class")).toString());
        route->setText(existing.value(QStringLiteral("route")).toString());
        barcode->setText(existing.value(QStringLiteral("barcode")).toString());
        // No price recorded means an empty box, not 0.00: the form would
        // otherwise present a zero as the medicine's price and save it back.
        if (existing.value(QStringLiteral("price_known")).toBool()) {
            const int piasters = existing.value(QStringLiteral("price_piasters")).toInt();
            price->setText(QString::number(piasters / 100.0, 'f', 2));
        }
    }

    auto *note = makeLabel(QString(), small, kMuted);
    note->setWordWrap(true);
    outer->addWidget(note);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto *cancel = new QPushButton(S("إلغاء", "Cancel"));
    cancel->setFont(body);
    cancel->setFixedHeight(dawak::metrics::ControlHeight);
    auto *save = new QPushButton(editing ? S("حفظ التعديل", "Save changes")
                                         : S("حفظ الدواء", "Save medicine"));
    save->setFont(body);
    save->setFixedHeight(dawak::metrics::ControlHeight);
    save->setStyleSheet(QStringLiteral("QPushButton { background: %1; color: #fff; border: none;"
                                       " border-radius: 4px; padding: 0 18px; }")
                            .arg(kAccent.name()));
    buttons->addWidget(cancel);
    buttons->addWidget(save);
    outer->addLayout(buttons);
    QObject::connect(cancel, &QPushButton::clicked, dialog, [dialog]() { dialog->reject(); });

    QObject::connect(save, &QPushButton::clicked, dialog,
                     [=]() {
                         const QString arabic = nameAr->text().trimmed();
                         const QString english = nameEn->text().trimmed();
                         if (arabic.isEmpty() && english.isEmpty()) {
                             note->setText(S("اسم الدواء مطلوب بالعربية أو بالإنجليزية: بلا اسم "
                                             "لا يمكن البحث عنه ولا بيعه.",
                                             "A name is required in Arabic or English: without one "
                                             "the medicine cannot be found or sold."));
                             return;
                         }
                         int pricePiasters = 0;
                         const bool ok = price->text().trimmed().isEmpty()
                                             || parseMoneyText(price->text(), &pricePiasters);
                         const double egp = pricePiasters / 100.0;
                         if (!ok || egp < 0) {
                             note->setText(S("السعر رقم بالجنيه، ولا يكون سالبًا.",
                                             "The price is a number of pounds, and not negative."));
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("name_ar"), arabic);
                         extra.insert(QStringLiteral("name_en"), english);
                         extra.insert(QStringLiteral("scientific_name"),
                                      scientific->text().trimmed());
                         extra.insert(QStringLiteral("manufacturer"), manufacturer->text().trimmed());
                         extra.insert(QStringLiteral("drug_class"), drugClass->text().trimmed());
                         extra.insert(QStringLiteral("route"), route->text().trimmed());
                         extra.insert(QStringLiteral("barcode"), barcode->text().trimmed());
                         extra.insert(QStringLiteral("price_piasters"), qRound(egp * 100));
                         if (editing)
                             extra.insert(QStringLiteral("medicine_id"),
                                          existing.value(QStringLiteral("medicine_id")));
                         extra.insert(QStringLiteral("request_key"),
                                      requestKeyFor(QStringLiteral("medicine_save"), extra));
                         QJsonObject reply;
                         QString error;
                         save->setEnabled(false);
                         const bool saved =
                             serviceCall(dataDir, QStringLiteral("medicine_save"), extra, &reply,
                                         &error)
                             && reply.value(QStringLiteral("status")).toString()
                                    == QLatin1String("ok");
                         save->setEnabled(true);
                         if (!saved) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             if (reason == QLatin1String("barcode-in-use"))
                                 note->setText(S("هذا الباركود مسجل لدواء آخر.",
                                                 "That barcode already belongs to another medicine."));
                             else if (reason == QLatin1String("no-such-medicine"))
                                 note->setText(S("هذا الدواء لم يعد في الكتالوج. أغلق النموذج "
                                                 "وابحث عنه من جديد.",
                                                 "This medicine is no longer in the catalogue. "
                                                 "Close the form and search for it again."));
                             else {
                                 logBehindTheCounter("medicine_save refused", reason + error);
                                 note->setText(S("لم يُحفظ الدواء. جرّب مرة أخرى.",
                                                 "The medicine was not saved. Try again."));
                             }
                             return;
                         }
                         forgetRequestKey(QStringLiteral("medicine_save"));
                         // The form says it saved before it goes. A form that
                         // closes on success and leaves the page behind it
                         // unchanged is a form the cashier saves twice.
                         note->setText(S("حُفظ الدواء.", "The medicine was saved."));
                         note->setStyleSheet(QStringLiteral("color: #177245;"
                                                            " background: transparent;"));
                         QTimer::singleShot(700, dialog, [dialog, onSaved]() {
                             dialog->accept();
                             onSaved();
                         });
                     });
    dialog->resize(760, dialog->sizeHint().height());
    if (window) {
        const QPoint origin = window->mapToGlobal(QPoint(0, 0));
        dialog->move(origin.x() + (window->width() - dialog->width()) / 2,
                     origin.y() + (window->height() - dialog->height()) / 2);
    }
    dialog->exec();
    dialog->deleteLater();
    if (scrim) {
        scrim->hide();
        scrim->deleteLater();
    }
}

// The paper in the designer's preview: the sheet is painted at the printer's
// own width, and this draws it to fit the pane it is in. It rescales whenever
// the pane changes size - a different window, a different language, a slip that
// grew a line - instead of being scaled once against a size that was not final
// yet. That is what put the Arabic slip's foot behind a scrollbar while the
// English one fitted.
class PaperLabel : public QLabel
{
public:
    explicit PaperLabel(QWidget *parent = nullptr) : QLabel(parent)
    {
        setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }

    // referenceWidth is the width the sheet would have at the largest paper the
    // page offers. Every sheet is scaled by the same factor, so 58 mm comes out
    // narrower than 80 mm instead of being stretched to fill the pane, and the
    // pane's height is the only cap: a sheet is never cut off at the bottom.
    void setPaper(const QImage &image, int referenceWidth = 0)
    {
        m_image = image;
        m_referenceWidth = referenceWidth;
        rescale();
    }

    // The designer: the sheet is not only looked at, it is dragged on. The box
    // of each field comes from the sheet that was drawn, so a field is grabbed
    // where its ink is. Dragging writes the new place into the design and the
    // sheet is drawn again where it was dropped; the edge handle changes how
    // wide the field is.
    void setInteractive(bool on)
    {
        m_interactive = on;
        setCursor(on ? Qt::OpenHandCursor : Qt::ArrowCursor);
        setMouseTracking(on);
    }

    // The field under a point of the paper, or an empty name.
    QString fieldAt(const QPointF &paper) const;

    std::function<void(const QString &, int, int)> onFieldMoved;
    std::function<void(const QString &, int)> onFieldResized;
    std::function<void()> onFieldDropped;

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        rescale();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (!m_interactive) {
            QLabel::mousePressEvent(event);
            return;
        }
        const QPointF paper = toPaper(event->pos());
        m_dragField = fieldAt(paper);
        if (m_dragField.isEmpty()) {
            QLabel::mousePressEvent(event);
            return;
        }
        const QRect box = g_fieldRects.value(m_dragField);
        m_dragging = true;
        m_resizing = paper.x() > box.right() - 18 / qMax(0.01, m_scale);
        m_dragOrigin = paper;
        m_dragBox = box;
        setCursor(m_resizing ? Qt::SizeHorCursor : Qt::ClosedHandCursor);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!m_dragging) {
            if (m_interactive) {
                const QPointF paper = toPaper(event->pos());
                const QString id = fieldAt(paper);
                const QRect box = g_fieldRects.value(id);
                const bool overEdge =
                    !id.isEmpty() && paper.x() > box.right() - 18 / qMax(0.01, m_scale);
                setCursor(id.isEmpty() ? Qt::ArrowCursor
                                       : (overEdge ? Qt::SizeHorCursor : Qt::OpenHandCursor));
            }
            QLabel::mouseMoveEvent(event);
            return;
        }
        const QPointF paper = toPaper(event->pos());
        const int dx = int(paper.x() - m_dragOrigin.x());
        const int dy = int(paper.y() - m_dragOrigin.y());
        if (m_resizing) {
            if (onFieldResized)
                onFieldResized(m_dragField, qMax(60, m_dragBox.width() + dx));
        } else if (onFieldMoved) {
            onFieldMoved(m_dragField, qMax(0, m_dragBox.x() + dx),
                         qMax(0, m_dragBox.y() + dy));
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_dragging) {
            m_dragging = false;
            m_resizing = false;
            setCursor(Qt::OpenHandCursor);
            if (onFieldDropped)
                onFieldDropped();
            return;
        }
        QLabel::mouseReleaseEvent(event);
    }

private:
    // A point on the widget as a point on the paper, in the paper's own pixels.
    QPointF toPaper(const QPoint &widgetPoint) const
    {
        const qreal scale = m_scale > 0 ? m_scale : 1.0;
        return QPointF((widgetPoint.x() - m_offsetX) / scale,
                       (widgetPoint.y() - m_offsetY) / scale);
    }

private:
    void rescale()
    {
        if (m_image.isNull())
            return;
        const int w = qMax(80, width() - 8);
        const int h = qMax(80, height() - 8);
        const int reference = m_referenceWidth > 0 ? m_referenceWidth : m_image.width();
        const qreal byWidth = qreal(w) / qreal(reference);
        const qreal byHeight = qreal(h) / qreal(m_image.height());
        const qreal scale = qMin(byWidth, byHeight);
        const int shownW = qMax(1, int(m_image.width() * scale));
        const int shownH = qMax(1, int(m_image.height() * scale));
        // Kept for the designer: the widget point of the paper's own origin, and
        // the factor between the two.
        m_scale = scale;
        m_offsetX = (width() - shownW - 2) / 2.0 + 1;
        m_offsetY = 1;
        // A hairline around the sheet. The pane is white and the paper is white:
        // without an edge the sheet read as a blank panel, and the margin it had
        // could not be seen at all.
        QImage framed(shownW + 2, shownH + 2, QImage::Format_ARGB32_Premultiplied);
        framed.fill(kRule);
        QPainter painter(&framed);
        painter.drawImage(1, 1, m_image.scaled(shownW, shownH, Qt::IgnoreAspectRatio,
                                               Qt::SmoothTransformation));
        painter.end();
        setPixmap(QPixmap::fromImage(framed));
    }

    QImage m_image;
    int m_referenceWidth = 0;
    bool m_interactive = false;
    bool m_dragging = false;
    bool m_resizing = false;
    qreal m_scale = 1.0;
    qreal m_offsetX = 0;
    qreal m_offsetY = 0;
    QPointF m_dragOrigin;
    QRect m_dragBox;
    QString m_dragField;
};

QString PaperLabel::fieldAt(const QPointF &paper) const
{
    QString found;
    int smallest = 0;
    for (auto it = g_fieldRects.constBegin(); it != g_fieldRects.constEnd(); ++it) {
        const QRect box = it.value().adjusted(-4, -4, 4, 4);
        if (!box.contains(paper.toPoint()))
            continue;
        const int area = box.width() * box.height();
        if (found.isEmpty() || area < smallest) {
            found = it.key();
            smallest = area;
        }
    }
    return found;
}

// The receipt designer: the choices on one side, the paper on the other. The
// preview is painted by the same function that writes the PDF - not a picture
// of a slip drawn to look like one - so what the pharmacist sees beside the
// fields is what comes out of the printer, and it redraws as he ticks a box
// rather than when he saves.
QWidget *buildDocumentDesigner(const QFont &heading, const QFont &body, const QFont &small,
                               const QString &dataDir)
{
    auto *page = new QWidget;
    auto *layout = new QHBoxLayout;
    // The inset every other page carries: with none, both cards ran into the
    // window's edges and their rounded bottoms were cut off by the frame.
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(dawak::metrics::SpaceWide);

    // The paper shows the shop's last sale, with the shop's own items on it. A
    // shop that has not sold anything yet is told so: a preview built from an
    // invented basket would be a mock wearing the shop's name.
    QJsonObject lastSale;
    {
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("last_sale"), QJsonObject(), &reply, &error))
            lastSale = reply.value(QStringLiteral("sale")).toObject();
    }

    // An invoice names the customer the sale was posted to, so the preview reads
    // the same record the printed sheet reads.
    QJsonObject invoiceCustomer;
    {
        const QString customerId = lastSale.value(QStringLiteral("customer_id")).toString();
        if (!customerId.isEmpty()) {
            QJsonObject extra;
            extra.insert(QStringLiteral("customer_id"), customerId);
            QJsonObject reply;
            QString error;
            if (serviceCall(dataDir, QStringLiteral("customer_get"), extra, &reply, &error))
                invoiceCustomer = reply.value(QStringLiteral("customer")).toObject();
        }
    }

    // What the fields are editing. It starts as what is stored and changes as
    // he touches a control; Save is what makes it the shop's paper. It is held
    // in a shared pointer because the controls outlive this function and each
    // of them edits the same design.
    auto working = std::make_shared<QJsonObject>(g_receiptDesign);

    auto *fields = new QWidget;
    // The border belongs to the card that holds these fields and the Save row
    // under them, so the fields carry only the background.
    styleBox(fields, QStringLiteral("background: %1;").arg(kPanel.name()));
    auto *fieldsLayout = new QVBoxLayout;
    fieldsLayout->setContentsMargins(16, 10, 16, 10);
    // Six pixels between the rows: at eight the column of seven lines, the two
    // notes and the own-line box came to more than the 768-tall page holds, and
    // the own-line box was cut in half by the pinned Save row under it.
    fieldsLayout->setSpacing(4);
    fields->setLayout(fieldsLayout);
    fields->setFixedWidth(360);

    // The tab names this pane, so the card does not name it a second time: two
    // names for one thing on one screen is what a pharmacist notices first.
    // The paragraph under it is given the height its wrapped text needs, which
    // a squeezed layout will not give it on its own.
    auto *slipIntro = makeLabel(
        S("ما يُطبع بعد كل عملية بيع. البيانات نفسها تأتي من الإعدادات، وهنا تختار ما يظهر منها.",
          "What prints after every sale. The values come from Settings; here you choose which of "
          "them show."),
        small, kMuted);
    slipIntro->setMinimumHeight(slipIntro->fontMetrics().lineSpacing() * 3 + 4);
    fieldsLayout->addWidget(slipIntro);

    // --- paper ---------------------------------------------------------------
    fieldsLayout->addWidget(makeLabel(S("عرض الورق", "Paper width"), body, kInk));
    auto *paperRow = new QWidget;
    auto *paperLayout = new QHBoxLayout;
    paperLayout->setContentsMargins(0, 0, 0, 0);
    paperLayout->setSpacing(16);
    paperRow->setLayout(paperLayout);
    auto *paper58 = new QRadioButton(S("58 مم", "58 mm"));
    auto *paper80 = new QRadioButton(S("80 مم", "80 mm"));
    for (QRadioButton *button : {paper58, paper80})
        button->setFont(body);
    paperLayout->addWidget(paper58);
    paperLayout->addWidget(paper80);
    paperLayout->addStretch(1);
    fieldsLayout->addWidget(paperRow);

    // --- the lines that can print -------------------------------------------
    fieldsLayout->addWidget(makeLabel(S("السطور", "Lines"), body, kInk));
    struct Toggle
    {
        const char *key;
        const char *ar;
        const char *en;
    };
    const Toggle toggles[] = {
        {"show_tagline", "الشعار", "The slogan"},
        {"show_branch", "الفرع", "The branch"},
        {"show_address", "العنوان", "The address"},
        {"show_phone", "الهاتف", "The phone"},
        {"show_licence", "رقم الترخيص", "The licence number"},
        {"show_tax", "الرقم الضريبي", "The tax number"},
        {"show_pharmacist", "اسم الصيدلي", "The pharmacist's name"},
    };
    QVector<QCheckBox *> boxes;
    for (const Toggle &toggle : toggles) {
        auto *box = new QCheckBox(S(toggle.ar, toggle.en));
        box->setFont(body);
        box->setChecked(designShows(*working, toggle.key));
        // The band is on the row, not behind part of it: a stylesheet
        // background paints the widget's whole rectangle, and the padding keeps
        // the box and its name off the edges, in either direction. Left to the
        // platform style the band stopped short of the name in Arabic and the
        // row read as a ticked box on a stripe with its name off the end.
        box->setStyleSheet(QStringLiteral(
            "QCheckBox { background: #F7F7F7; border: 1px solid #E9ECEC;"
            " border-radius: 5px; padding: 2px 10px; spacing: 8px; }"));
        fieldsLayout->addWidget(box);
        boxes.append(box);
    }
    // A line whose value is empty prints nothing whatever the box says, and
    // saying so here is the difference between a switch that looks broken and a
    // rule the pharmacist can see.
    fieldsLayout->addWidget(makeLabel(
        S("السطر الذي لا قيمة له في الإعدادات لا يُطبع.",
          "A line with no value in Settings prints nothing."),
        small, kMuted));

    // --- one line of the shop's own ------------------------------------------
    fieldsLayout->addWidget(makeLabel(S("سطر من عندك", "Your own line"), body, kInk));
    auto *footerLine = new QLineEdit(designLine(*working, "footer_line"));
    footerLine->setFont(body);
    footerLine->setMaxLength(120);
    footerLine->setPlaceholderText(S("مثال: شكرًا لثقتكم", "For example: Thank you"));
    fieldsLayout->addWidget(footerLine);
    fieldsLayout->addWidget(makeLabel(
        S("سطر واحد فقط، ويُطبع كما كتبته.", "One line only, printed exactly as you type it."),
        small, kMuted));

    auto *saveButton = new QPushButton(S("احفظ", "Save"));
    saveButton->setFont(body);
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setFixedHeight(34);
    auto *note = makeLabel(QString(), small, kMuted);
    note->setWordWrap(true);
    fieldsLayout->addStretch(1);

    // --- the paper -----------------------------------------------------------
    auto *paperPanel = new QWidget;
    styleBox(paperPanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    auto *paperPanelLayout = new QVBoxLayout;
    paperPanelLayout->setContentsMargins(16, 12, 16, 12);
    paperPanelLayout->setSpacing(6);
    paperPanel->setLayout(paperPanelLayout);
    paperPanelLayout->addWidget(makeLabel(S("المعاينة", "Preview"), heading, kInk));
    paperPanelLayout->addWidget(makeLabel(
        S("مرسومة بلا هامش الطابعة، ليبقى النص مقروءًا بهذا الحجم.",
          "Drawn without the printer's own margin, so the text stays readable at this size."),
        small, kMuted));
    // The width is named beside the paper, so a choice between 58 and 80 cannot
    // be invisible: the sheet itself shows it in its proportions, and the line
    // under the pane says it in words.
    auto *paperWidthNote = makeLabel(QString(), small, kMuted);
    auto *preview = new PaperLabel;
    // The paper is the designer: a field is grabbed where it is printed and
    // dropped where he wants it.
    preview->setInteractive(true);
    paperPanelLayout->addWidget(paperWidthNote);
    paperPanelLayout->addWidget(preview, 1);

    // One place that redraws the paper, held so every control can call it
    // without capturing a local by reference: the controls outlive this scope.
    auto redraw = std::make_shared<std::function<void()>>();
    *redraw = [preview, paperWidthNote, lastSale, body, working]() {
        // The paper every sheet is measured against: the widest one this page
        // offers. Both widths are scaled by the same factor, so 58 mm is
        // narrower on the pane than 80 mm, as it is on the printer.
        const int referencePx = int(80 / 25.4 * 300);
        const int paperMm = designPaperMm(*working);
        const int widthPx = int(paperMm / 25.4 * 300);
        paperWidthNote->setText(S("عرض الورق: %1 مم", "Paper width: %1 mm").arg(paperMm));
        if (lastSale.isEmpty()) {
            // A slip with nothing on it is short: the roll is cut where the ink
            // stops. 60 mm of it, at the chosen width, is the shape of the paper
            // a first morning produces - and because it is short, the pane's
            // height does not cap it, so the width it is drawn at is the width
            // the filled slip beside it would be drawn at.
            preview->setPaper(renderWaitingPaper(widthPx, int(60 / 25.4 * 300), body,
                                                 S("لا توجد عملية بيع بعد", "No sale yet"),
                                                 S("أول عملية بيع ستظهر على هذه الورقة.",
                                                   "The first sale will appear on this sheet.")),
                              referencePx);
            return;
        }
        // The paper is drawn at the printer's own resolution, not at screen
        // resolution: the slip's column widths are measured in pixels, and at
        // 96 dpi the name column has no room left and the medicine's name broke
        // into slivers. The sheet is then scaled down to fit the pane, which
        // changes how big it looks and nothing about what is on it.
        preview->setPaper(renderReceiptPreview(lastSale, body, *working, widthPx), referencePx);
    };
    auto refresh = [redraw]() { (*redraw)(); };

    // Dragging writes the place into the design being edited, so the next draw
    // - and the save - already hold it. A field that has never been placed keeps
    // no entry until it is touched, which is why an untouched sheet saves
    // exactly what it saved before the designer existed.
    auto placeField = [working](const QString &id, int x, int y, int widthPx) {
        QJsonObject fields = working->value(QStringLiteral("fields")).toObject();
        QJsonObject rect = fields.value(id).toObject();
        const QRect box = g_fieldRects.value(id);
        if (!rect.contains(QStringLiteral("x")))
            rect.insert(QStringLiteral("x"), box.x());
        if (!rect.contains(QStringLiteral("y")))
            rect.insert(QStringLiteral("y"), box.y());
        if (x >= 0)
            rect.insert(QStringLiteral("x"), x);
        if (y >= 0)
            rect.insert(QStringLiteral("y"), y);
        if (widthPx > 0)
            rect.insert(QStringLiteral("w"), widthPx);
        fields.insert(id, rect);
        working->insert(QStringLiteral("fields"), fields);
    };
    preview->onFieldMoved = [placeField, refresh](const QString &id, int x, int y) {
        placeField(id, x, y, 0);
        refresh();
    };
    preview->onFieldResized = [placeField, refresh](const QString &id, int widthPx) {
        placeField(id, -1, -1, widthPx);
        refresh();
    };

    QObject::connect(paper58, &QRadioButton::toggled, paper58, [working, refresh](bool on) {
        if (on) {
            working->insert(QStringLiteral("paper_mm"), 58);
            refresh();
        }
    });
    QObject::connect(paper80, &QRadioButton::toggled, paper80, [working, refresh](bool on) {
        if (on) {
            working->insert(QStringLiteral("paper_mm"), 80);
            refresh();
        }
    });
    if (designPaperMm(*working) == 58)
        paper58->setChecked(true);
    else
        paper80->setChecked(true);

    for (int i = 0; i < boxes.size(); ++i) {
        const QString key = QString::fromLatin1(toggles[i].key);
        QObject::connect(boxes.at(i), &QCheckBox::toggled, boxes.at(i),
                         [working, refresh, key](bool on) {
                             working->insert(key, on);
                             refresh();
                         });
    }
    QObject::connect(footerLine, &QLineEdit::textChanged, footerLine,
                     [working, refresh](const QString &text) {
                         working->insert(QStringLiteral("footer_line"), text);
                         refresh();
                     });

    auto saveDesign = [=]() {
        const QJsonObject design = *working;
        QJsonObject request;
        request.insert(QStringLiteral("kind"), QStringLiteral("receipt"));
        request.insert(QStringLiteral("body"), design);
        QJsonObject reply;
        QString failure;
        if (!serviceCall(dataDir, QStringLiteral("templates_save"), request, &reply, &failure)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            note->setStyleSheet(QStringLiteral("color: #B4232F; background: transparent;"));
            note->setText(S("لم يُحفظ التصميم: ", "The design was not saved: ")
                          + (reason.isEmpty() ? failure : reason));
            return;
        }
        // The slip printed after the next sale reads this copy, so a design
        // saved here is on the paper straight away.
        g_receiptDesign = reply.value(QStringLiteral("body")).toObject();
        note->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(kMuted.name()));
        note->setText(S("حُفظ تصميم الإيصال.", "The slip design is saved."));
    };
    QObject::connect(saveButton, &QPushButton::clicked, saveButton, saveDesign);
    // Dropping a field is a decision, not a gesture: it saves, so the slip the
    // printer produces next is the one he just arranged.
    preview->onFieldDropped = saveDesign;

    refresh();
    QTimer::singleShot(0, page, refresh);

    // The card keeps its own height and scrolls: a squeezed layout took the
    // third line of the description away instead of making room for it.
    auto *fieldsArea = new QScrollArea;
    fieldsArea->setWidgetResizable(true);
    fieldsArea->setFrameShape(QFrame::NoFrame);
    fieldsArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fieldsArea->setStyleSheet(QStringLiteral("background: %1;").arg(kPanel.name()));
    // The fields are taller than the pane on a 768-tall screen, and the card
    // has to end inside the page: the scroll area takes whatever height is
    // left and scrolls, and Save stays pinned under it. Left to its own size
    // hint the area claimed the height of its contents, the card grew past the
    // window and Save was drawn on top of the own-line box.
    fieldsArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    fieldsArea->setMinimumHeight(0);
    fieldsArea->setWidget(fields);

    // Save is pinned under the scrolling fields, not inside them. A shop that
    // has filled the form in has to reach Save without scrolling back up, and
    // the invoice tab carries more fields than the slip.
    auto *fieldsCard = new QWidget;
    styleBox(fieldsCard, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    auto *fieldsCardLayout = new QVBoxLayout;
    fieldsCardLayout->setContentsMargins(0, 0, 0, 0);
    fieldsCardLayout->setSpacing(0);
    fieldsCard->setLayout(fieldsCardLayout);
    fieldsCard->setFixedWidth(376);
    fieldsCardLayout->addWidget(fieldsArea, 1);
    auto *saveRow = new QWidget;
    auto *saveRowLayout = new QVBoxLayout;
    saveRowLayout->setContentsMargins(16, 8, 16, 12);
    saveRowLayout->setSpacing(6);
    saveRow->setLayout(saveRowLayout);
    saveRowLayout->addWidget(saveButton, 0,
                             g_lang == Lang::Arabic ? Qt::AlignLeft : Qt::AlignRight);
    saveRowLayout->addWidget(note);
    fieldsCardLayout->addWidget(saveRow, 0);

    layout->addWidget(fieldsCard, 0);
    layout->addWidget(paperPanel, 1);

    // --- the invoice's own tab ----------------------------------------------
    // The same page, the same rule: the fields on one side and the sheet on the
    // other, painted by the function that writes the PDF.
    auto invoiceWorking = std::make_shared<QJsonObject>(g_invoiceDesign);

    auto *invoiceFields = new QWidget;
    styleBox(invoiceFields, QStringLiteral("background: %1;").arg(kPanel.name()));
    auto *invoiceFieldsLayout = new QVBoxLayout;
    invoiceFieldsLayout->setContentsMargins(16, 10, 16, 10);
    invoiceFieldsLayout->setSpacing(4);
    invoiceFields->setLayout(invoiceFieldsLayout);
    invoiceFields->setFixedWidth(360);

    auto *invoiceIntro = makeLabel(
        S("الورقة التي تُطبع مع طلب التوصيل. بيانات الصيدلية من الإعدادات، وبيانات العميل من "
          "بطاقته.",
          "The sheet that goes with a delivery order. The shop's details come from Settings, the "
          "customer's from their record."),
        small, kMuted);
    invoiceIntro->setMinimumHeight(invoiceIntro->fontMetrics().lineSpacing() * 3 + 4);
    invoiceFieldsLayout->addWidget(invoiceIntro);

    invoiceFieldsLayout->addWidget(makeLabel(S("العنوان", "The title"), body, kInk));
    auto *invoiceTitleRow = new QWidget;
    auto *invoiceTitleLayout = new QHBoxLayout;
    invoiceTitleLayout->setContentsMargins(0, 0, 0, 0);
    invoiceTitleLayout->setSpacing(16);
    invoiceTitleRow->setLayout(invoiceTitleLayout);
    auto *asInvoice = new QRadioButton(S("فاتورة", "Invoice"));
    auto *asDelivery = new QRadioButton(S("إذن تسليم", "Delivery note"));
    for (QRadioButton *button : {asInvoice, asDelivery})
        button->setFont(body);
    invoiceTitleLayout->addWidget(asInvoice);
    invoiceTitleLayout->addWidget(asDelivery);
    invoiceTitleLayout->addStretch(1);
    invoiceFieldsLayout->addWidget(invoiceTitleRow);

    invoiceFieldsLayout->addWidget(makeLabel(S("السطور", "Lines"), body, kInk));
    struct InvoiceToggle
    {
        const char *key;
        const char *ar;
        const char *en;
    };
    const InvoiceToggle invoiceToggles[] = {
        {"show_tagline", "الشعار", "The slogan"},
        {"show_address", "عنوان الصيدلية", "The shop's address"},
        {"show_phone", "هاتف الصيدلية", "The shop's phone"},
        {"show_customer_phone", "هاتف العميل", "The customer's phone"},
        {"show_customer_address", "عنوان العميل", "The customer's address"},
        {"show_licence", "رقم الترخيص", "The licence number"},
        {"show_tax", "الرقم الضريبي", "The tax number"},
        {"show_pharmacist", "اسم الصيدلي", "The pharmacist's name"},
    };
    QVector<QCheckBox *> invoiceBoxes;
    for (const InvoiceToggle &toggle : invoiceToggles) {
        auto *box = new QCheckBox(S(toggle.ar, toggle.en));
        box->setFont(body);
        box->setChecked(designShows(*invoiceWorking, toggle.key));
        // The band is on the row, not behind part of it: a stylesheet
        // background paints the widget's whole rectangle, and the padding keeps
        // the box and its name off the edges, in either direction. Left to the
        // platform style the band stopped short of the name in Arabic and the
        // row read as a ticked box on a stripe with its name off the end.
        box->setStyleSheet(QStringLiteral(
            "QCheckBox { background: #F7F7F7; border: 1px solid #E9ECEC;"
            " border-radius: 5px; padding: 6px 10px; spacing: 8px; }"));
        invoiceFieldsLayout->addWidget(box);
        invoiceBoxes.append(box);
    }

    invoiceFieldsLayout->addWidget(makeLabel(S("سطر ملاحظة", "A note line"), body, kInk));
    auto *notesLine = new QLineEdit(designLine(*invoiceWorking, "notes_line"));
    notesLine->setFont(body);
    notesLine->setMaxLength(120);
    notesLine->setPlaceholderText(S("مثال: التسليم بعد الخامسة مساءً",
                                    "For example: delivered after five"));
    invoiceFieldsLayout->addWidget(notesLine);

    invoiceFieldsLayout->addWidget(makeLabel(S("سطر التذييل", "The footer line"), body, kInk));
    auto *invoiceFooter = new QLineEdit(designLine(*invoiceWorking, "footer_line"));
    invoiceFooter->setFont(body);
    invoiceFooter->setMaxLength(120);
    invoiceFooter->setPlaceholderText(S("مثال: شكرًا لثقتكم", "For example: Thank you"));
    invoiceFieldsLayout->addWidget(invoiceFooter);

    auto *invoiceSave = new QPushButton(S("احفظ", "Save"));
    invoiceSave->setFont(body);
    invoiceSave->setCursor(Qt::PointingHandCursor);
    invoiceSave->setFixedHeight(34);
    auto *invoiceNote = makeLabel(QString(), small, kMuted);
    invoiceNote->setWordWrap(true);
    invoiceFieldsLayout->addStretch(1);

    auto *invoicePanel = new QWidget;
    styleBox(invoicePanel,
             QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                 .arg(kPanel.name(), kRule.name()));
    auto *invoicePanelLayout = new QVBoxLayout;
    invoicePanelLayout->setContentsMargins(16, 12, 16, 12);
    invoicePanelLayout->setSpacing(6);
    invoicePanel->setLayout(invoicePanelLayout);
    invoicePanelLayout->addWidget(makeLabel(S("المعاينة", "Preview"), heading, kInk));
    invoicePanelLayout->addWidget(makeLabel(
        S("مرسومة بلا هامش الطابعة، ليبقى النص مقروءًا بهذا الحجم.",
          "Drawn without the printer's own margin, so the text stays readable at this size."),
        small, kMuted));
    auto *invoiceWidthNote = makeLabel(QString(), small, kMuted);
    auto *invoicePreview = new PaperLabel;
    invoicePanelLayout->addWidget(invoiceWidthNote);
    invoicePanelLayout->addWidget(invoicePreview, 1);

    auto invoiceRedraw = std::make_shared<std::function<void()>>();
    *invoiceRedraw = [invoicePreview, invoiceWidthNote, lastSale, invoiceCustomer, body,
                      invoiceWorking]() {
        const int widthPx = 2056; // A4 content width at 300 dpi, as the PDF draws it
        invoiceWidthNote->setText(S("ورق A4", "A4 paper"));
        if (lastSale.isEmpty()) {
            invoicePreview->setPaper(renderWaitingPaper(widthPx, int(widthPx * 297.0 / 210.0 + 0.5),
                                                        body,
                                                        S("لا توجد عملية بيع بعد", "No sale yet"),
                                                        S("أول عملية بيع ستظهر على هذه الورقة.",
                                                          "The first sale will appear on this sheet.")),
                                     widthPx);
            return;
        }
        invoicePreview->setPaper(
            renderInvoicePreview(lastSale, invoiceCustomer, body, *invoiceWorking, widthPx),
            widthPx);
    };
    auto invoiceRefresh = [invoiceRedraw]() { (*invoiceRedraw)(); };

    QObject::connect(asInvoice, &QRadioButton::toggled, asInvoice,
                     [invoiceWorking, invoiceRefresh](bool on) {
                         if (on) {
                             invoiceWorking->insert(QStringLiteral("title"),
                                                    QStringLiteral("invoice"));
                             invoiceRefresh();
                         }
                     });
    QObject::connect(asDelivery, &QRadioButton::toggled, asDelivery,
                     [invoiceWorking, invoiceRefresh](bool on) {
                         if (on) {
                             invoiceWorking->insert(QStringLiteral("title"),
                                                    QStringLiteral("delivery"));
                             invoiceRefresh();
                         }
                     });
    if (invoiceWorking->value(QStringLiteral("title")).toString() == QLatin1String("delivery"))
        asDelivery->setChecked(true);
    else
        asInvoice->setChecked(true);

    for (int i = 0; i < invoiceBoxes.size(); ++i) {
        const QString key = QString::fromLatin1(invoiceToggles[i].key);
        QObject::connect(invoiceBoxes.at(i), &QCheckBox::toggled, invoiceBoxes.at(i),
                         [invoiceWorking, invoiceRefresh, key](bool on) {
                             invoiceWorking->insert(key, on);
                             invoiceRefresh();
                         });
    }
    QObject::connect(notesLine, &QLineEdit::textChanged, notesLine,
                     [invoiceWorking, invoiceRefresh](const QString &text) {
                         invoiceWorking->insert(QStringLiteral("notes_line"), text);
                         invoiceRefresh();
                     });
    QObject::connect(invoiceFooter, &QLineEdit::textChanged, invoiceFooter,
                     [invoiceWorking, invoiceRefresh](const QString &text) {
                         invoiceWorking->insert(QStringLiteral("footer_line"), text);
                         invoiceRefresh();
                     });
    QObject::connect(invoiceSave, &QPushButton::clicked, invoiceSave, [=]() {
        const QJsonObject design = *invoiceWorking;
        QJsonObject request;
        request.insert(QStringLiteral("kind"), QStringLiteral("invoice"));
        request.insert(QStringLiteral("body"), design);
        QJsonObject reply;
        QString failure;
        if (!serviceCall(dataDir, QStringLiteral("templates_save"), request, &reply, &failure)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            invoiceNote->setStyleSheet(QStringLiteral("color: #B4232F; background: transparent;"));
            invoiceNote->setText(S("لم يُحفظ التصميم: ", "The design was not saved: ")
                                 + (reason.isEmpty() ? failure : reason));
            return;
        }
        g_invoiceDesign = reply.value(QStringLiteral("body")).toObject();
        invoiceNote->setStyleSheet(
            QStringLiteral("color: %1; background: transparent;").arg(kMuted.name()));
        invoiceNote->setText(S("حُفظ تصميم الفاتورة.", "The invoice design is saved."));
    });

    invoiceRefresh();
    QTimer::singleShot(0, page, invoiceRefresh);

    auto *invoicePane = new QWidget;
    auto *invoicePaneLayout = new QHBoxLayout;
    invoicePaneLayout->setContentsMargins(0, 0, 0, 0);
    invoicePaneLayout->setSpacing(dawak::metrics::SpaceWide);
    invoicePane->setLayout(invoicePaneLayout);
    auto *invoiceFieldsArea = new QScrollArea;
    invoiceFieldsArea->setWidgetResizable(true);
    invoiceFieldsArea->setFrameShape(QFrame::NoFrame);
    invoiceFieldsArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    invoiceFieldsArea->setStyleSheet(QStringLiteral("background: %1;").arg(kPanel.name()));
    invoiceFieldsArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    invoiceFieldsArea->setMinimumHeight(0);
    invoiceFieldsArea->setWidget(invoiceFields);

    auto *invoiceFieldsCard = new QWidget;
    styleBox(invoiceFieldsCard,
             QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                 .arg(kPanel.name(), kRule.name()));
    auto *invoiceFieldsCardLayout = new QVBoxLayout;
    invoiceFieldsCardLayout->setContentsMargins(0, 0, 0, 0);
    invoiceFieldsCardLayout->setSpacing(0);
    invoiceFieldsCard->setLayout(invoiceFieldsCardLayout);
    invoiceFieldsCard->setFixedWidth(376);
    invoiceFieldsCardLayout->addWidget(invoiceFieldsArea, 1);
    auto *invoiceSaveRow = new QWidget;
    auto *invoiceSaveRowLayout = new QVBoxLayout;
    invoiceSaveRowLayout->setContentsMargins(16, 8, 16, 12);
    invoiceSaveRowLayout->setSpacing(6);
    invoiceSaveRow->setLayout(invoiceSaveRowLayout);
    invoiceSaveRowLayout->addWidget(invoiceSave, 0,
                                    g_lang == Lang::Arabic ? Qt::AlignLeft : Qt::AlignRight);
    invoiceSaveRowLayout->addWidget(invoiceNote);
    invoiceFieldsCardLayout->addWidget(invoiceSaveRow, 0);

    invoicePaneLayout->addWidget(invoiceFieldsCard, 0);
    invoicePaneLayout->addWidget(invoicePanel, 1);

    auto *slipPane = new QWidget;
    slipPane->setLayout(layout);

    auto *tabs = new QTabWidget;
    tabs->setFont(body);
    tabs->setStyleSheet(QStringLiteral(
        "QTabBar::tab { background: #FFFFFF; color: %1; border: 1px solid %2;"
        " border-radius: 8px; padding: 6px 16px; margin-right: 6px; }"
        // The hover rule comes first on purpose. Two rules of the same weight
        // are settled by the later one, so a hover rule written after the
        // selected rule wins while the pointer rests on the tab that is
        // selected - and the tab the pharmacist just clicked went grey and
        // looked like the one he had left.
        "QTabBar::tab:hover { background: #F7F7F7; }"
        "QTabBar::tab:selected { background: %3; color: #FFFFFF; border-color: %3; }"
        "QTabWidget::pane { border: none; background: transparent; }")
                             .arg(kMuted.name(), kRule.name(), kAccent.name()));
    tabs->addTab(slipPane, S("الإيصال", "The slip"));
    tabs->addTab(invoicePane, S("الفاتورة", "The invoice"));

    auto *pageLayout = new QVBoxLayout;
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(0);
    page->setLayout(pageLayout);
    pageLayout->addWidget(tabs, 1);
    return page;
}

// The catalogue's page is built once and kept, so the search field kept the

QWidget *buildProducts(const QFont &heading, const QFont &body, const QFont &small,
                       const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);


    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث بالاسم أو بالباركود", "Search by name or barcode"));
    page->installEventFilter(new ClearSearchOnHide(search, page));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    auto *addMedicineButton = new QPushButton(S("إضافة دواء", "Add medicine"));
    addMedicineButton->setFont(body);
    addMedicineButton->setCursor(Qt::PointingHandCursor);
    addMedicineButton->setFixedHeight(dawak::metrics::ControlHeight);
    addMedicineButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(addMedicineButton);
    // Opening a record is not a thing to hide behind a double-click: a clerk
    // who has never tried it would say the page cannot change a medicine. The
    // button says it can, and the double-click does the same thing.
    auto *editMedicineButton = new QPushButton(S("تعديل الدواء", "Edit medicine"));
    editMedicineButton->setFont(body);
    editMedicineButton->setCursor(Qt::PointingHandCursor);
    editMedicineButton->setFixedHeight(dawak::metrics::ControlHeight);
    editMedicineButton->setEnabled(false);
    editMedicineButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #FFFFFF; color: %1; border: 1px solid %2;"
                       " border-radius: 8px; padding: 0 16px; }"
                       "QPushButton:hover { background: #F3F5F4; }"
                       "QPushButton:disabled { color: #9AA6A0; border-color: #DDE3E0; }")
            .arg(kInk.name(), kRule.name()));
    searchRow->addWidget(editMedicineButton);
    // The list arrives as a file. Twenty-five thousand medicines is not
    // something a shop types, and the import writes nothing until he presses
    // the button that comes after he has seen the counts.
    auto *importButton = new QPushButton(S("استيراد قائمة الأدوية", "Import the medicine list"));
    importButton->setFont(body);
    importButton->setCursor(Qt::PointingHandCursor);
    importButton->setFixedHeight(dawak::metrics::ControlHeight);
    importButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #FFFFFF; color: %1; border: 1px solid %2;"
                       " border-radius: 8px; padding: 0 16px; }"
                       "QPushButton:hover { background: #F3F5F4; }")
            .arg(kInk.name(), kRule.name()));
    searchRow->addWidget(importButton);
    layout->addLayout(searchRow);

    // A model-backed grid rather than a widget per cell. The catalogue holds
    // twenty-five thousand medicines and the machine this runs on has a
    // gigabyte of memory: the view is handed a page of rows and paints the
    // dozen it can see, and nothing else is built.
    auto *model = new MedicineGridModel(false, page);
    auto *table = new QTableView;
    table->setFont(body);
    table->setModel(model);
    table->setItemDelegate(new MedicineGridDelegate(false, table));
    table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto *gridHeader = new MedicineGridHeader(false, table);
    gridHeader->setFont(small);
    gridHeader->setDefaultAlignment(Qt::AlignCenter);
    gridHeader->setMinimumHeight(34);
    table->setHorizontalHeader(gridHeader);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(gridRowHeight(table->font()));
    // Same floor as the other grids: the style's default minimum is 141 px and
    // every narrower column was silently widened to it.
    table->horizontalHeader()->setMinimumSectionSize(30);
    table->horizontalHeader()->setSectionResizeMode(MedicineGridModel::NameColumn,
                                                    QHeaderView::Stretch);
    for (int column : {int(MedicineGridModel::NumberColumn),
                       int(MedicineGridModel::QuantityColumn),
                       int(MedicineGridModel::DiscountColumn),
                       int(MedicineGridModel::ExpiryColumn),
                       int(MedicineGridModel::BarcodeColumn)})
        table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    table->setColumnWidth(MedicineGridModel::NumberColumn, 44);
    table->setColumnWidth(MedicineGridModel::QuantityColumn, 150);
    table->setColumnWidth(MedicineGridModel::DiscountColumn, 92);
    table->setColumnWidth(MedicineGridModel::ExpiryColumn, expiryColumnWidth(table->font()));
    table->setColumnWidth(MedicineGridModel::BarcodeColumn, 132);
    table->setStyleSheet(tableCss());
    layout->addWidget(table, 1);

    auto *footer = makeLabel(QString(), small, kMuted);
    footer->setAlignment(Qt::AlignCenter);
    layout->addWidget(footer);

    auto runSearch = [model, footer, dataDir](const QString &text) {
        QVector<CatalogueRow> rows;
        int catalogueSize = 0;
        QString error;
        if (!searchCatalogue(dataDir, text, kCataloguePage, &rows, &catalogueSize, &error)) {
            logBehindTheCounter("catalogue_search failed", error);
            footer->setText(S("لا يُقرأ الكتالوج بدون الخدمة. أعد تشغيل البرنامج.",
                              "The catalogue cannot be read without the service. "
                              "Restart the program."));
            return;
        }
        model->setRows(rows);
        const bool english = g_lang != Lang::Arabic;
        const QString totalPhrase =
            english ? dawak::shared::englishCount(catalogueSize, "item", "items")
                    : dawak::shared::arabicCount(catalogueSize, "صنف واحد", "صنفين", "أصناف",
                                                 "صنفًا");
        footer->setText(rows.isEmpty()
                            ? S("لا يوجد دواء يطابق هذا البحث · الكتالوج فيه %1.",
                                "no medicine matches that search · the catalogue holds %1.")
                                  .arg(totalPhrase)
                            : S("معروض %1 من %2 في الكتالوج · خصم المورد غير مسجّل بعد، "
                                "واختيار دواء ثم تعديله يفتح بياناته.",
                                "showing %1 of %2 in the catalogue · no supplier discount is "
                                "recorded yet, and selecting a medicine lets you edit it.")
                                  .arg(rows.size())
                                  .arg(totalPhrase));
    };

    // The import: he picks the file, sees what it holds, and only then presses
    // the button that writes. The preview and the write read the file with the
    // same code, so the counts he is shown are the ones that happen.
    QObject::connect(importButton, &QPushButton::clicked, page,
                     [page, dataDir, body, small, runSearch, search]() {
                         const QString path = chooseFileToOpen(
                             page, S("اختر ملف قائمة الأدوية", "Choose the medicine list file"),
                             QStringLiteral("CSV (*.csv)"));
                         if (path.isEmpty())
                             return;
                         QJsonObject request;
                         request.insert(QStringLiteral("path"), path);
                         QJsonObject preview;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("catalogue_preview"), request,
                                          &preview, &error)) {
                             QMessageBox failed(QMessageBox::Warning,
                                                S("تعذّرت قراءة الملف", "The file could not be read"),
                                                error, QMessageBox::NoButton, page);
                             failed.addButton(S("حسنًا", "OK"), QMessageBox::AcceptRole);
                             failed.exec();
                             return;
                         }
                         QDialog dialog(page);
                         dialog.setWindowTitle(S("استيراد قائمة الأدوية", "Import the medicine list"));
                         dialog.setMinimumWidth(460);
                         auto *dl = new QVBoxLayout(&dialog);
                         dl->setContentsMargins(18, 14, 18, 14);
                         dl->setSpacing(6);
                         auto *name = makeLabel(preview.value(QStringLiteral("file")).toString(),
                                                body, kInk);
                         name->setWordWrap(true);
                         dl->addWidget(name);
                         auto line = [small](const QString &caption, int value) {
                             return makeLabel(QStringLiteral("%1: %2").arg(caption).arg(value),
                                              small, kMuted);
                         };
                         dl->addWidget(line(S("الصفوف في الملف", "Rows in the file"),
                                            preview.value(QStringLiteral("rows")).toInt()));
                         dl->addWidget(line(S("أدوية جديدة ستُضاف", "New medicines to add"),
                                            preview.value(QStringLiteral("new")).toInt()));
                         dl->addWidget(line(S("أدوية موجودة عندك", "Already in your catalogue"),
                                            preview.value(QStringLiteral("existing")).toInt()));
                         dl->addWidget(line(S("بلا سعر في الملف", "Without a price in the file"),
                                            preview.value(QStringLiteral("without_price")).toInt()));
                         dl->addWidget(line(
                             S("سعرها في الملف يختلف عن سعرك",
                               "Their price in the file differs from yours"),
                             preview.value(QStringLiteral("price_changes")).toInt()));
                         // Named, not counted: "one price differs" sends him
                         // hunting through a thousand rows for the one the file
                         // disagrees about. Each line says which medicine, what
                         // he charges and what the file says, so he can decide
                         // before he presses Import. Four is what fits without
                         // pushing the buttons off a 768-pixel screen.
                         {
                             const QJsonArray priceRows =
                                 preview.value(QStringLiteral("price_change_rows")).toArray();
                             int shown = 0;
                             for (const QJsonValue &rowValue : priceRows) {
                                 if (shown == 3)
                                     break;
                                 const QJsonObject row = rowValue.toObject();
                                 const QString yours =
                                     row.value(QStringLiteral("yours_known")).toBool()
                                         ? moneyText(row.value(QStringLiteral("yours")).toInt())
                                         : S("غير مسجّل", "not recorded");
                                 const QString theirs =
                                     row.value(QStringLiteral("file_known")).toBool()
                                         ? moneyText(row.value(QStringLiteral("file")).toInt())
                                         : S("بلا سعر", "no price");
                                 // The name on its own line, the two prices
                                 // under it: one line holding an Arabic name
                                 // and an English sentence puts the colon and
                                 // the number on the wrong sides of each other.
                                 dl->addWidget(makeLabel(
                                     QStringLiteral("· ")
                                         + isolateRuns(
                                             row.value(QStringLiteral("name")).toString()),
                                     small, kInk));
                                 dl->addWidget(makeLabel(
                                     S("سعرك %1، في الملف %2", "yours %1, in the file %2")
                                         .arg(yours, theirs),
                                     small, kMuted));
                                 ++shown;
                             }
                             const int hidden = priceRows.size() - shown;
                             if (hidden > 0) {
                                 const QString more =
                                     g_lang == Lang::Arabic
                                         ? S("و%1", "and %1 more")
                                               .arg(dawak::shared::arabicCount(
                                                   hidden, "دواء آخر", "دواءان آخران",
                                                   "أدوية أخرى", "دواءًا آخر"))
                                         : S("و%1", "and %1 more")
                                               .arg(dawak::shared::englishCount(
                                                   hidden, "more medicine", "more medicines"));
                                 dl->addWidget(makeLabel(QStringLiteral("· ") + more, small,
                                                         kMuted));
                             }
                         }
                         // A duplicated line and a barcode the shop already has
                         // are faults in the file, not rows to retype: named
                         // here so they can be fixed in the export and the file
                         // loaded again. They are taken out of the unreadable
                         // count first, so the numbers add up to the rows in the
                         // file instead of reading as more faults than rows.
                         const int duplicates =
                             preview.value(QStringLiteral("duplicate_ids")).toInt();
                         const int barcodes =
                             preview.value(QStringLiteral("barcode_taken")).toInt();
                         const int unreadable =
                             qMax(0, preview.value(QStringLiteral("rejected")).toInt() - duplicates
                                         - barcodes);
                         dl->addWidget(line(S("صفوف لا تُقرأ لسبب آخر",
                                              "Rows that cannot be read for another reason"),
                                            unreadable));
                         dl->addWidget(line(S("صفوف تكرّر دواءً في سطر سابق",
                                              "Rows repeating a medicine from an earlier line"),
                                            duplicates));
                         dl->addWidget(line(S("باركود مسجّل لدواء آخر",
                                              "Barcodes already on another medicine"),
                                            barcodes));
                         // A retired medicine is left out of his catalogue, and a
                         // file with a thousand retired rows must not look like a
                         // file with a thousand holes in it.
                         dl->addWidget(line(S("متوقفة في الملف، لا تدخل الكتالوج",
                                              "Inactive in the file, kept out of the catalogue"),
                                            preview.value(QStringLiteral("inactive")).toInt()));
                         auto *note = makeLabel(
                             S("لن يُكتب شيء حتى تضغط استيراد. الدواء الموجود عندك يحتفظ بسعرك، "
                               "والدواء الذي لا سعر له يبقى بلا سعر ولا يُخترع له واحد.",
                               "Nothing is written until you press Import. A medicine you already "
                               "have keeps your price, and a row with no price stays without one."),
                             small, kMuted);
                         note->setWordWrap(true);
                         dl->addWidget(note);
                         auto *buttons = new QHBoxLayout;
                         buttons->addStretch(1);
                         auto *cancel = new QPushButton(S("إلغاء", "Cancel"));
                         cancel->setFont(body);
                         auto *go = new QPushButton(S("استيراد", "Import"));
                         go->setFont(body);
                         go->setStyleSheet(
                             QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                                            " border-radius: 8px; padding: 6px 18px; font-weight: bold; }")
                                 .arg(kPrimary.name(), kOnPrimary.name()));
                         buttons->addWidget(cancel, 0);
                         buttons->addWidget(go, 0);
                         dl->addLayout(buttons);
                         QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
                         QObject::connect(go, &QPushButton::clicked, &dialog, &QDialog::accept);
                         if (dialog.exec() != QDialog::Accepted)
                             return;
                         QJsonObject done;
                         if (!serviceCall(dataDir, QStringLiteral("catalogue_import"), request, &done,
                                          &error)) {
                             QMessageBox failed(QMessageBox::Warning,
                                                S("تعذّر الاستيراد", "The import failed"), error,
                                                QMessageBox::NoButton, page);
                             failed.addButton(S("حسنًا", "OK"), QMessageBox::AcceptRole);
                             failed.exec();
                             return;
                         }
                         runSearch(search->text());
                         const int imported = done.value(QStringLiteral("imported")).toInt();
                         const int updated = done.value(QStringLiteral("existing")).toInt();
                         const bool english = g_lang != Lang::Arabic;
                         QString sentence;
                         if (english) {
                             sentence = dawak::shared::englishCount(
                                            imported, "medicine was added", "medicines were added")
                                        + (updated == 0
                                               ? QStringLiteral(", and none of yours were updated.")
                                               : QStringLiteral(", and %1 of yours were updated.")
                                                     .arg(updated));
                         } else {
                             sentence = QStringLiteral("أُضيف ")
                                        + dawak::shared::arabicCount(
                                              imported, "دواء واحد", "دواءان جديدان",
                                              "أدوية جديدة", "دواءً جديدًا")
                                        + (updated == 0
                                               ? QStringLiteral("، ولم يُحدَّث أي دواء من أدويتك.")
                                               : QStringLiteral("، وحُدّث %1 من أدويتك.")
                                                     .arg(updated));
                         }
                         QMessageBox finished(QMessageBox::Information,
                                              S("تم الاستيراد", "The list was imported"), sentence,
                                              QMessageBox::NoButton, page);
                         finished.addButton(S("حسنًا", "OK"), QMessageBox::AcceptRole);
                         finished.exec();
                     });

    // Typing is debounced: a search per keystroke over twenty-five thousand
    // rows is wasted work on a machine this slow, and only the last answer is
    // the one that matters.
    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(200);
    QObject::connect(search, &QLineEdit::textChanged, debounce,
                     [debounce]() { debounce->start(); });
    QObject::connect(debounce, &QTimer::timeout, page, [runSearch, search]() {
        runSearch(search->text());
    });
    QObject::connect(addMedicineButton, &QPushButton::clicked, page,
                     [page, heading, body, small, dataDir, runSearch, search]() {
                         showMedicineForm(page, heading, body, small, dataDir, [runSearch, search]() {
                             runSearch(search->text());
                         });
                     });

    // The grid carries a page of rows and knows which medicine each one is, so
    // the record is read from the service when it is opened rather than kept in
    // the row: the row shows a name, a pack and a barcode, and a form needs
    // eight fields.
    auto openMedicine = [page, heading, body, small, dataDir, model, runSearch,
                         search](int row) {
        if (row < 0 || row >= model->rowCount())
            return;
        QJsonObject extra;
        extra.insert(QStringLiteral("medicine_id"), model->rowAt(row).id);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("medicine_get"), extra, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            logBehindTheCounter("medicine_get failed",
                                error + reply.value(QStringLiteral("reason")).toString());
            return;
        }
        showMedicineForm(page, heading, body, small, dataDir,
                         [runSearch, search]() { runSearch(search->text()); }, reply);
    };
    // One way in for both the keyboard and the mouse: `activated` covers Enter
    // and the double-click, and a second signal on the same double-click would
    // open the form twice, the second time after the first one closed.
    QObject::connect(table, &QTableView::activated, page,
                     [openMedicine](const QModelIndex &index) { openMedicine(index.row()); });
    QObject::connect(editMedicineButton, &QPushButton::clicked, page,
                     [table, openMedicine]() { openMedicine(table->currentIndex().row()); });
    QObject::connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, page,
                     [table, editMedicineButton]() {
                         editMedicineButton->setEnabled(table->currentIndex().isValid());
                     });
    runSearch(QString());
    return page;
}

// Money typed into a box. "1,234.50", "1234.5", "١٢٣٤" are the same amount of
// money, and the separators a person types are not part of the number. Returns
// false for anything that is not a non-negative amount, so the caller can say
// so instead of saving a zero the pharmacist did not mean.
bool piastersFromText(const QString &text, int *piasters)
{
    QString digits;
    bool seenDot = false;
    for (const QChar ch : text) {
        const int value = ch.digitValue();
        if (value >= 0 && value <= 9) {
            digits.append(QChar(QLatin1Char('0').unicode() + value));
            continue;
        }
        if (ch == QLatin1Char('.') || ch.unicode() == 0x066B) {
            if (seenDot)
                return false;
            seenDot = true;
            digits.append(QLatin1Char('.'));
            continue;
        }
        if (ch == QLatin1Char(',') || ch.unicode() == 0x066C || ch.isSpace())
            continue;
        return false;
    }
    if (digits.isEmpty() || digits == QLatin1String("."))
        return false;
    bool ok = false;
    const double egp = digits.toDouble(&ok);
    if (!ok || egp < 0.0 || egp > 100000000.0)
        return false;
    *piasters = qRound(egp * 100.0);
    return true;
}

// How a supplier sells, in the words the shop uses: cash at the door, or on
// account for a number of days. The number is written in each language's own
// count forms - "30 يومًا" and "30 days" are not the same words.
QString supplierTermsText(const QString &terms, int days)
{
    if (terms != QLatin1String("credit"))
        return S("نقدًا", "Cash");
    if (g_lang == Lang::Arabic)
        return QStringLiteral("آجل ")
               + dawak::shared::arabicCount(days, "يوم واحد", "يومان", "أيام", "يومًا");
    return QStringLiteral("Credit ") + dawak::shared::englishCount(days, "day", "days");
}

// The supplier book. Who the pharmacy buys from, how to reach them, how they
// sell, and what the pharmacy owes them. The balance is not typed in and not
// stored as a number of its own: it is the opening balance he recorded plus
// every purchase that has been received from that supplier, added up when the
// page reads it, so it cannot drift away from the documents behind it.
QWidget *buildSuppliers(const QFont &heading, const QFont &body, const QFont &small,
                        const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString supplierId;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    // The same shape as Customers and Products: the search box on the reading
    // edge, the action on the other, then the list, then the form under it.
    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث بالاسم أو بالهاتف", "Search by name or phone"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    auto *newButton = new QPushButton(S("مورد جديد", "New supplier"));
    newButton->setFont(body);
    newButton->setCursor(Qt::PointingHandCursor);
    newButton->setFixedHeight(dawak::metrics::ControlHeight);
    newButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(newButton);
    layout->addLayout(searchRow);
    alignFieldForLanguage(search);

    auto *results = new QTableWidget(0, 5);
    results->setFont(body);
    // The owed figure leaves out any order with a line nobody has priced, so
    // the count of those orders sits beside it: a debt that is short because
    // nobody has priced it yet must not read as a debt that is settled.
    results->setHorizontalHeaderLabels(
        {S("المورد", "Supplier"), S("الهاتف", "Phone"), S("الشروط", "Terms"),
         S("المستحق (ج.م)", "Owed (EGP)"), S("بلا سعر", "Unpriced")});
    // The supplier is a name: its heading sits over the names, not in the middle
    // of a column stretched to fill the window.
    alignNameHeading(results, 0);
    for (int column = 0; column < 5; ++column)
        results->horizontalHeader()->setSectionResizeMode(
            column, column == 0 ? QHeaderView::Stretch : QHeaderView::Fixed);
    results->setColumnWidth(1, 130);
    results->setColumnWidth(2, 120);
    results->setColumnWidth(3, 130);
    results->setColumnWidth(4, 100);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setAlternatingRowColors(true);
    results->setWordWrap(false);
    results->setStyleSheet(tableCss());
    results->horizontalHeader()->setMinimumSectionSize(60);
    results->horizontalHeader()->setFixedHeight(34);

    // The list keeps its card and its named columns whether or not anybody is
    // in it: an empty table with headings reads as a list waiting for a first
    // supplier, where a hidden table left a blank page with one line of grey
    // text floating in the middle of it.
    auto *emptyList = makeLabel(
        S("لا يوجد مورد مسجّل بعد: أضف أول مورد من الزر أعلى القائمة.",
          "No supplier recorded yet: add the first one with the button above the list."),
        small, kMuted);
    layout->addWidget(emptyList);
    layout->addWidget(results, 1);
    auto *unpricedNote = makeLabel(
        S("أوامر فيها بند بلا سعر لا تدخل في المستحق: بند بلا سعر ليس صفرًا.",
          "Orders with a line that has no price are not in what is owed: a line with no "
          "price is not a zero."),
        small, kMuted);
    unpricedNote->setWordWrap(true);
    unpricedNote->setVisible(false);
    layout->addWidget(unpricedNote);
    auto *creditNote = makeLabel(
        S("المورد الذي يظهر رصيده بالسالب دائن لنا: هذا مال لنا عنده، لا دين عليه.",
          "A supplier shown with a minus owes the shop: that is money to collect, not a debt."),
        small, kMuted);
    creditNote->setWordWrap(true);
    creditNote->setVisible(false);
    layout->addWidget(creditNote);

    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 10, 14, 10);
    panelLayout->setSpacing(6);
    panel->setLayout(panelLayout);
    auto *panelTitle = makeLabel(S("مورد جديد", "New supplier"), heading, kInk);
    panelLayout->addWidget(panelTitle);
    auto *panelMeta = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelMeta);
    // The owed figure is a sum, so it says what it is made of: the balance the
    // shop started with and the orders it has not paid for. A single number
    // with no parts is a number nobody can check against his own book.
    auto *panelOwed = makeLabel(QString(), small, kMuted);
    panelOwed->setWordWrap(true);
    panelLayout->addWidget(panelOwed);

    auto makeField = [body](const QString &placeholder) {
        return formField(body, placeholder);
    };
    auto *fieldGrid = new QGridLayout;
    fieldGrid->setHorizontalSpacing(10);
    fieldGrid->setVerticalSpacing(2);
    auto addLabelled = [fieldGrid, small](int row, int column, const QString &labelText,
                                          QWidget *field) {
        fieldGrid->addWidget(makeLabel(labelText, small, kMuted), row * 2, column);
        fieldGrid->addWidget(field, row * 2 + 1, column);
    };
    auto *name = makeField(QString());
    auto *phone = makeField(QStringLiteral("01xxxxxxxxx"));
    auto *address = makeField(QString());
    auto *opening = makeField(QStringLiteral("0.00"));
    auto *notes = makeField(QString());
    addLabelled(0, 0, S("اسم المورد", "Supplier name"), name);
    addLabelled(0, 1, S("الهاتف", "Phone"), phone);
    addLabelled(1, 0, S("العنوان", "Address"), address);
    addLabelled(1, 1, S("الرصيد الافتتاحي (ج.م)", "Opening balance (EGP)"), opening);
    // Terms: two states and the days that belong to the second one. The days
    // box is dead for a cash supplier, because a cash supplier has no term.
    auto *termsRow = new QWidget;
    termsRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *termsLayout = new QHBoxLayout;
    termsLayout->setContentsMargins(0, 0, 0, 0);
    termsLayout->setSpacing(8);
    termsRow->setLayout(termsLayout);
    auto *cashButton = new QRadioButton(S("نقدًا", "Cash"));
    auto *creditButton = new QRadioButton(S("آجل", "On account"));
    cashButton->setFont(body);
    creditButton->setFont(body);
    auto *creditDays = new QSpinBox;
    creditDays->setFont(body);
    // Zero is a real state for this box: a cash supplier has no term at all, and
    // a dead box holding "1" reads as a one-day term nobody can change.
    creditDays->setRange(0, 365);
    creditDays->setValue(0);
    creditDays->setFixedWidth(80);
    creditDays->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                             " border-radius: 4px; padding: 2px;")
                                  .arg(kRule.name()));
    termsLayout->addWidget(cashButton);
    termsLayout->addWidget(creditButton);
    termsLayout->addWidget(creditDays);
    termsLayout->addStretch(1);
    addLabelled(2, 0, S("طريقة الدفع", "How they sell"), termsRow);
    addLabelled(2, 1, S("ملاحظات", "Notes"), notes);
    panelLayout->addLayout(fieldGrid);

    auto *saveRow = new QWidget;
    saveRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *saveLayout = new QHBoxLayout;
    saveLayout->setContentsMargins(0, 0, 0, 0);
    saveLayout->setSpacing(8);
    saveRow->setLayout(saveLayout);
    auto *saveButton = new QPushButton(S("احفظ", "Save"));
    saveButton->setFont(body);
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setMinimumHeight(32);
    saveButton->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %1; border-radius: 8px;"
        " padding: 0 18px; font-weight: bold; }"
        "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
        .arg(kPrimary.name(), kOnPrimary.name()));
    saveLayout->addWidget(saveButton, 0);
    saveLayout->addStretch(1);
    panelLayout->addWidget(saveRow);

    // Paying the supplier. The debt is what it is; this is the row that moves
    // it, and it takes the amount in pounds as the shop would say it.
    auto *payRow = new QWidget;
    payRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *payLayout = new QHBoxLayout;
    payLayout->setContentsMargins(0, 0, 0, 0);
    payLayout->setSpacing(8);
    payRow->setLayout(payLayout);
    auto *payAmount = formField(body, S("المبلغ المدفوع", "Amount paid"));
    {
        const int needed =
            payAmount->fontMetrics().horizontalAdvance(payAmount->placeholderText()) + 34;
        payAmount->setMinimumWidth(qMax(140, qMin(230, needed)));
        payAmount->setMaximumWidth(qMax(140, qMin(230, needed)));
    }
    auto *payMethod = new QComboBox;
    payMethod->setFont(body);
    payMethod->setMinimumHeight(32);
    payMethod->setCursor(Qt::PointingHandCursor);
    // How the money left, because the day's drawer depends on it: cash comes
    // out of the till, a card, a wallet or a bank transfer does not.
    payMethod->addItem(S("نقدًا", "Cash"), QStringLiteral("cash"));
    payMethod->addItem(S("بطاقة", "Card"), QStringLiteral("card"));
    payMethod->addItem(S("تحويل بنكي", "Bank transfer"), QStringLiteral("bank"));
    payMethod->addItem(S("محفظة", "Wallet"), QStringLiteral("wallet"));
    auto *payButton = new QPushButton(S("سجّل دفعة للمورد", "Record a payment to the supplier"));
    payButton->setFont(body);
    payButton->setCursor(Qt::PointingHandCursor);
    payButton->setMinimumHeight(32);
    payButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; }"
                       "QPushButton:hover { background: %2; }"
                       "QPushButton:disabled { color: #9AA3AF; border-color: #C9CFD6; }")
            .arg(kInk.name(), kPaper.name()));
    payButton->setEnabled(false);
    payLayout->addWidget(payAmount, 0);
    payLayout->addWidget(payMethod, 0);
    payLayout->addWidget(payButton, 0);
    payLayout->addStretch(1);
    panelLayout->addWidget(payRow);
    auto *panelNote = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelNote);
    layout->addWidget(panel, 0);
    // The form is not on the page until he asks for it: an empty form standing
    // open under a "New supplier" button reads as two ways to do one thing.
    panel->setVisible(false);

    auto showSupplier = [state, panelTitle, panelMeta, panelOwed, panelNote, name, phone, address,
                         opening, notes, cashButton, creditButton, creditDays, payAmount,
                         payButton](const QJsonObject &supplier) {
        if (supplier.isEmpty()) {
            state->supplierId.clear();
            panelTitle->setText(S("مورد جديد", "New supplier"));
            panelMeta->clear();
            panelOwed->clear();
            panelNote->clear();
            payAmount->clear();
            payButton->setEnabled(false);
            name->clear();
            phone->clear();
            address->clear();
            opening->clear();
            notes->clear();
            cashButton->setChecked(true);
            creditDays->setValue(0);
            creditDays->setEnabled(false);
            return;
        }
        state->supplierId = supplier.value(QStringLiteral("supplier_id")).toString();
        panelTitle->setText(supplier.value(QStringLiteral("name")).toString());
        const int purchases = supplier.value(QStringLiteral("purchase_count")).toInt();
        const int owed = supplier.value(QStringLiteral("owed_piasters")).toInt();
        // Paying is offered only where there is something to pay.
        payAmount->clear();
        payButton->setEnabled(owed > 0);
        const QString owedText =
            owed < 0 ? moneyText(-owed) + S(" ج.م لنا عنده", " EGP owed to the shop")
                     : moneyText(owed) + S(" ج.م مستحقة", " EGP owed");
        const QString purchasesText =
            purchases == 0
                ? S("لم يُستلم منه شراء بعد.", "Nothing has been received from them yet.")
                : (g_lang == Lang::Arabic
                       ? dawak::shared::arabicCount(purchases, "فاتورة شراء واحدة مستلمة",
                                                    "فاتورتا شراء مستلمتان", "فواتير شراء مستلمة",
                                                    "فاتورة شراء مستلمة")
                       : dawak::shared::englishCount(purchases, "purchase received",
                                                     "purchases received"));
        panelMeta->setText(owedText + QStringLiteral(" · ") + purchasesText);
        const int openingPiasters = supplier.value(QStringLiteral("opening_balance_piasters")).toInt();
        const int unpaidPiasters = supplier.value(QStringLiteral("unpaid_piasters")).toInt();
        const QString money = currencyWord();
        if (openingPiasters > 0 && unpaidPiasters > 0)
            panelOwed->setText(S("الرصيد الافتتاحي %1%3 + أوامر على الحساب %2%3",
                                 "Opening balance %1%3 + orders on account %2%3")
                                   .arg(moneyText(openingPiasters), moneyText(unpaidPiasters),
                                        money));
        else if (openingPiasters > 0)
            panelOwed->setText(S("الرصيد الافتتاحي %1%2، ولا أوامر على الحساب.",
                                 "Opening balance %1%2, and no order on account.")
                                   .arg(moneyText(openingPiasters), money));
        else if (unpaidPiasters > 0)
            panelOwed->setText(S("أوامر على الحساب %1%2، بلا رصيد افتتاحي.",
                                 "Orders on account %1%2, with no opening balance.")
                                   .arg(moneyText(unpaidPiasters), money));
        else if (owed < 0)
            // A paid order that was partly returned leaves the supplier owing
            // the shop. Saying "nothing owed" here would lose that money.
            panelOwed->setText(S("رصيد دائن لنا %1%2: مرتجع على أمر دُفع بالكامل، لا دين عليه.",
                                 "In credit to the shop %1%2: a return on an order that was "
                                 "paid in full, and nothing owed to them.")
                                   .arg(moneyText(-owed), currencyWord()));
        else
            panelOwed->setText(S("لا شيء مستحق: كل أمر مستلم دُفع عند وصوله.",
                                 "Nothing owed: every order received was paid when it arrived."));
        // An order with a line nobody has priced is outside the figure above,
        // and the page says so in words: a debt that is short because a price
        // is missing must not read as a debt that is settled.
        const int provisional = supplier.value(QStringLiteral("provisional_orders")).toInt();
        if (provisional > 0) {
            const QString apart =
                g_lang == Lang::Arabic
                    ? dawak::shared::arabicCount(provisional, "أمر واحد بلا سعر",
                                                 "أمران بلا سعر", "أوامر بلا سعر",
                                                 "أمرًا بلا سعر")
                    : dawak::shared::englishCount(provisional, "order", "orders");
            panelOwed->setText(
                panelOwed->text()
                + S(" وفيه %1 على أحد بنوده، خارج المستحق حتى يُسعَّر.",
                    " It also holds %1 with a line that has no price, left out of what is "
                    "owed until priced.")
                      .arg(apart));
        }
        name->setText(supplier.value(QStringLiteral("name")).toString());
        phone->setText(supplier.value(QStringLiteral("phone")).toString());
        address->setText(supplier.value(QStringLiteral("address")).toString());
        opening->setText(moneyText(supplier.value(QStringLiteral("opening_balance_piasters")).toInt()));
        notes->setText(supplier.value(QStringLiteral("notes")).toString());
        const bool credit = supplier.value(QStringLiteral("terms")).toString()
                            == QLatin1String("credit");
        creditButton->setChecked(credit);
        cashButton->setChecked(!credit);
        creditDays->setEnabled(credit);
        creditDays->setValue(credit ? qMax(1, supplier.value(QStringLiteral("credit_days")).toInt())
                                    : 0);
        panelNote->clear();
    };

    auto loadSupplier = [showSupplier, panel, dataDir](const QString &supplierId) {
        if (supplierId.isEmpty()) {
            showSupplier(QJsonObject());
            return;
        }
        QJsonObject extra;
        extra.insert(QStringLiteral("supplier_id"), supplierId);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("supplier_get"), extra, &reply, &error)) {
            panel->setVisible(true);
            showSupplier(reply.value(QStringLiteral("supplier")).toObject());
        }
    };

    auto find = [results, emptyList, unpricedNote, creditNote, dataDir](const QString &text) {
        results->setRowCount(0);
        bool anyUnpriced = false;
        bool anyCredit = false;
        QJsonObject extra;
        extra.insert(QStringLiteral("query"), text);
        extra.insert(QStringLiteral("limit"), 200);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("supplier_list"), extra, &reply, &error))
            return;
        for (const QJsonValue &value : reply.value(QStringLiteral("suppliers")).toArray()) {
            const QJsonObject supplier = value.toObject();
            const int row = results->rowCount();
            results->insertRow(row);
            auto *nameItem =
                new QTableWidgetItem(isolateRuns(supplier.value(QStringLiteral("name")).toString()));
            nameItem->setData(Qt::UserRole, supplier);
            results->setItem(row, 0, nameItem);
            auto *phoneItem = new QTableWidgetItem(
                supplier.value(QStringLiteral("phone")).toString().isEmpty()
                    ? QStringLiteral("—")
                    : ltrIsolate(supplier.value(QStringLiteral("phone")).toString()));
            phoneItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 1, phoneItem);
            auto *termsItem = new QTableWidgetItem(supplierTermsText(
                supplier.value(QStringLiteral("terms")).toString(),
                supplier.value(QStringLiteral("credit_days")).toInt()));
            termsItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 2, termsItem);
            const int owed = supplier.value(QStringLiteral("owed_piasters")).toInt();
            if (owed < 0)
                anyCredit = true;
            // A minus at the end of an Arabic figure reads as a dash after the
            // money: the credit is isolated so it stays "-3,600.00" whole.
            auto *owedItem = new QTableWidgetItem(
                owed == 0 ? QStringLiteral("—")
                          : (owed < 0 ? ltrIsolate(moneyText(owed)) : moneyText(owed)));
            if (owed < 0)
                owedItem->setForeground(QColor(QStringLiteral("#177245")));
            owedItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 3, owedItem);
            const int provisional =
                supplier.value(QStringLiteral("provisional_orders")).toInt();
            if (provisional > 0)
                anyUnpriced = true;
            auto *unpricedItem = new QTableWidgetItem(
                provisional == 0 ? QStringLiteral("—")
                                 : dawak::shared::groupedNumber(provisional));
            unpricedItem->setTextAlignment(Qt::AlignCenter);
            unpricedItem->setForeground(QColor(QStringLiteral("#8A6D00")));
            results->setItem(row, 4, unpricedItem);
        }
        emptyList->setVisible(results->rowCount() == 0);
        unpricedNote->setVisible(anyUnpriced);
        creditNote->setVisible(anyCredit);
    };

    QObject::connect(results, &QTableWidget::cellClicked, page, [loadSupplier, results](int row, int) {
        if (auto *item = results->item(row, 0))
            loadSupplier(item->data(Qt::UserRole)
                             .toJsonObject()
                             .value(QStringLiteral("supplier_id"))
                             .toString());
    });

    QObject::connect(payButton, &QPushButton::clicked, page,
                     [state, payAmount, payMethod, payButton, panelNote, loadSupplier, find,
                      search,
                      dataDir]() {
                         if (state->supplierId.isEmpty()) {
                             panelNote->setText(S("اختر موردًا أولًا.",
                                                  "Pick a supplier first."));
                             return;
                         }
                         int amount = 0;
                         if (!parseMoneyText(payAmount->text().trimmed(), &amount) || amount < 1) {
                             panelNote->setText(S("أدخل مبلغًا أكبر من صفر، مثل 250.00.",
                                                  "Enter an amount greater than zero, as in "
                                                  "250.00."));
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("supplier_id"), state->supplierId);
                         extra.insert(QStringLiteral("amount_piasters"), amount);
                         extra.insert(QStringLiteral("method"), payMethod->currentData().toString());
                         extra.insert(QStringLiteral("request_key"),
                                      requestKeyFor(QStringLiteral("supplier_payment_save"),
                                                    extra));
                         QJsonObject reply;
                         QString error;
                         payButton->setEnabled(false);
                         if (!serviceCall(dataDir, QStringLiteral("supplier_payment_save"), extra,
                                          &reply, &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("supplier_payment_save refused", reason + error);
                             if (reason.startsWith(QStringLiteral("supplier-payment-too-much")))
                                 panelNote->setText(
                                     S("المبلغ أكبر مما هو مستحق لهذا المورد.",
                                       "The amount is more than is owed to this supplier."));
                             else
                                 panelNote->setText(S("لم تُسجَّل الدفعة. جرّب مرة أخرى.",
                                                      "The payment was not recorded. Try again."));
                             loadSupplier(state->supplierId);
                             return;
                         }
                         forgetRequestKey(QStringLiteral("supplier_payment_save"));
                         const QJsonObject written =
                             reply.value(QStringLiteral("payment")).toObject();
                         // The page and the list are reloaded before the note
                         // speaks, so the balance and the sentence agree.
                         loadSupplier(state->supplierId);
                         find(search->text());
                         panelNote->setText(
                             S("سُجّلت دفعة %1 ج.م. المستحق الآن %2 ج.م.",
                               "Payment of %1 EGP recorded. Now owed: %2 EGP.")
                                 .arg(moneyText(amount),
                                      moneyText(written.value(QStringLiteral("owed_piasters"))
                                                    .toInt())));
                     });

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    QObject::connect(debounce, &QTimer::timeout, page, [find, search]() { find(search->text()); });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });

    QObject::connect(creditButton, &QRadioButton::toggled, creditDays,
                     [creditDays](bool on) {
                         creditDays->setEnabled(on);
                         // A supplier put on account for the first time needs a
                         // term to start from, and zero is not a term.
                         if (on && creditDays->value() == 0)
                             creditDays->setValue(30);
                     });

    QObject::connect(newButton, &QPushButton::clicked, page, [showSupplier, panel, name]() {
        panel->setVisible(true);
        showSupplier(QJsonObject());
        name->setFocus();
    });

    QObject::connect(saveButton, &QPushButton::clicked, page,
                     [state, name, phone, address, opening, notes, cashButton, creditDays,
                      panelNote, find, search, showSupplier, dataDir, saveButton]() {
                         if (name->text().trimmed().isEmpty()) {
                             panelNote->setText(S("اسم المورد مطلوب: بلا اسم لا يمكن البحث عنه.",
                                                  "A supplier name is required: without one they "
                                                  "cannot be found again."));
                             return;
                         }
                         int openingPiasters = 0;
                         if (!opening->text().trimmed().isEmpty()
                             && !piastersFromText(opening->text(), &openingPiasters)) {
                             panelNote->setText(S("الرصيد الافتتاحي مبلغ بالجنيه، ولا يكون سالبًا.",
                                                  "The opening balance is an amount in pounds, and "
                                                  "not negative."));
                             return;
                         }
                         QJsonObject extra;
                         if (!state->supplierId.isEmpty())
                             extra.insert(QStringLiteral("supplier_id"), state->supplierId);
                         extra.insert(QStringLiteral("name"), name->text().trimmed());
                         extra.insert(QStringLiteral("phone"), phone->text().trimmed());
                         extra.insert(QStringLiteral("address"), address->text().trimmed());
                         extra.insert(QStringLiteral("opening_balance_piasters"), openingPiasters);
                         extra.insert(QStringLiteral("notes"), notes->text().trimmed());
                         extra.insert(QStringLiteral("terms"),
                                      cashButton->isChecked() ? QStringLiteral("cash")
                                                              : QStringLiteral("credit"));
                         extra.insert(QStringLiteral("credit_days"),
                                      cashButton->isChecked() ? 0 : creditDays->value());
                         QJsonObject reply;
                         QString error;
                         saveButton->setEnabled(false);
                         const bool ok = serviceCall(dataDir, QStringLiteral("supplier_save"), extra,
                                                     &reply, &error)
                                         && reply.value(QStringLiteral("status")).toString()
                                                == QLatin1String("ok");
                         saveButton->setEnabled(true);
                         if (!ok) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("supplier_save refused", reason + error);
                             if (reason.startsWith(QStringLiteral("supplier-credit-days-required")))
                                 panelNote->setText(S("المورد الآجل يحتاج عدد أيام أجل أكبر من صفر.",
                                                      "A supplier on account needs a number of days "
                                                      "greater than zero."));
                             else
                                 panelNote->setText(S("لم يُحفظ المورد. جرّب مرة أخرى.",
                                                      "The supplier was not saved. Try again."));
                             return;
                         }
                         showSupplier(reply.value(QStringLiteral("supplier")).toObject());
                         find(search->text());
                     });

    showSupplier(QJsonObject());
    find(QString());
    return page;
}

// A purchase order: what the shop bought from a supplier, and the only way
// stock and cost enter the program. The order is a draft that moves nothing.
// Receiving it is the one act that writes a batch per line at that line's own
// price and adds the total to what the supplier is owed, so a draft stays
// editable and a received order does not - its lines are what he owes against.
QString purchaseStatusText(const QString &status)
{
    if (status == QLatin1String("received"))
        return S("مستلمة", "Received");
    if (status == QLatin1String("cancelled"))
        return S("ملغاة", "Cancelled");
    return S("مسودة", "Draft");
}

// One line of a purchase order as the form holds it before it is saved: the
// medicine, how many, the price of one, and the batch it arrived in. The price
// may be blank - a supplier sometimes sends a line with no price on it, and a
// zero would be a claim about cost that nobody made.
struct PurchaseLineDraft
{
    QString medicineId;
    QString name;
    int quantity = 1;
    QString costText;
    QString batch;
    QString expiry;
    bool hasCost = false;
    int costPiasters = 0;
};

// The order form. It is a dialog because writing an order is one piece of work
// with its own start and end, and the page behind it is the list of orders.
void showPurchaseForm(QWidget *parent, const QFont &heading, const QFont &body,
                      const QFont &small, const QString &dataDir,
                      const std::function<void(const QString &)> &onSaved)
{
    auto *dialog = new QDialog(parent);
    dialog->setModal(true);
    dialog->setFont(body);
    dialog->setStyleSheet(QStringLiteral("QDialog { background: %1; }").arg(kPaper.name()));
    dialog->resize(820, 640);
    // Inside the window it belongs to. Centred on the page instead, a 640-tall
    // form on a 768-tall screen hung its own title off the top edge.
    if (QWidget *frame = parent->window()) {
        const int x = qMax(0, frame->x() + (frame->width() - dialog->width()) / 2);
        const int y = qMax(0, frame->y() + (frame->height() - dialog->height()) / 2);
        dialog->move(x, y);
    }
    auto *outer = new QVBoxLayout;
    outer->setContentsMargins(18, 14, 18, 14);
    outer->setSpacing(8);
    dialog->setLayout(outer);
    outer->addWidget(makeLabel(S("أمر شراء جديد", "New purchase order"), heading, kInk));

    // The supplier first: an order without one is not a purchase, it is stock
    // that appeared from nowhere.
    auto *supplierRow = new QHBoxLayout;
    supplierRow->setSpacing(8);
    auto *supplierCombo = new QComboBox;
    supplierCombo->setFont(body);
    supplierCombo->setFixedHeight(dawak::metrics::ControlHeight);
    // The list box keeps the style's own frame and its own arrow, which is the
    // one mark in the window that says "a list opens here". Dressing it as a
    // white field drew that arrow as a pair of small up-and-down marks, and the
    // supplier read as a number spinner.
    supplierCombo->setStyleSheet(QString());
    supplierRow->addWidget(makeLabel(S("المورد", "Supplier"), small, kMuted), 0);
    supplierRow->addWidget(supplierCombo, 1);
    outer->addLayout(supplierRow);
    {
        QJsonObject extra;
        extra.insert(QStringLiteral("limit"), 500);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("supplier_list"), extra, &reply, &error)) {
            for (const QJsonValue &value : reply.value(QStringLiteral("suppliers")).toArray()) {
                const QJsonObject supplier = value.toObject();
                supplierCombo->addItem(supplier.value(QStringLiteral("name")).toString(),
                                       supplier.value(QStringLiteral("supplier_id")).toString());
            }
        }
    }
    if (supplierCombo->count() == 0) {
        outer->addWidget(makeLabel(
            S("لا يوجد مورد مسجّل: أضف المورد من صفحة الموردين أولًا.",
              "No supplier is recorded yet: add one on the Suppliers page first."),
            small, kMuted));
    }

    // Finding the medicine. Typing searches the catalogue; a double click or
    // Enter puts it on the order at a quantity of one, and the pharmacist
    // changes what needs changing.
    auto *findRow = new QHBoxLayout;
    findRow->setSpacing(8);
    auto *find = new QLineEdit;
    find->setFont(body);
    find->setPlaceholderText(S("ابحث عن دواء بالاسم أو الباركود", "Find a medicine by name or barcode"));
    find->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                       " padding: 8px;")
                            .arg(kRule.name()));
    findRow->addWidget(find, 1);
    outer->addLayout(findRow);
    alignFieldForLanguage(find);

    auto *hits = new QListWidget;
    hits->setFont(body);
    hits->setMaximumHeight(118);
    hits->setStyleSheet(QStringLiteral("QListWidget { background: #fff; border: 1px solid %1;"
                                       " border-radius: 4px; }").arg(kRule.name()));
    outer->addWidget(hits);

    QVector<PurchaseLineDraft> lines;

    auto *table = new QTableWidget(0, 6);
    table->setFont(body);
    table->setHorizontalHeaderLabels({S("الدواء", "Medicine"), S("الكمية", "Qty"),
                                      S("سعر الوحدة", "Unit cost"), S("التشغيلة", "Batch"),
                                      S("الصلاحية", "Expiry"), S("الإجمالي", "Total")});
    // The medicine is a name: its heading sits over the names.
    alignNameHeading(table, 0);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 6; ++column)
        table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    table->setColumnWidth(1, 70);
    table->setColumnWidth(2, 96);
    table->setColumnWidth(3, 100);
    table->setColumnWidth(4, 100);
    table->setColumnWidth(5, 96);
    table->horizontalHeader()->setMinimumSectionSize(40);
    table->horizontalHeader()->setFixedHeight(34);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(30);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                           | QAbstractItemView::AnyKeyPressed);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->setStyleSheet(tableCss());
    outer->addWidget(table, 1);

    auto *totalLabel = makeLabel(QString(), heading, kInk);
    outer->addWidget(totalLabel);

    auto *note = makeLabel(QString(), small, kMuted);
    outer->addWidget(note);

    // Every figure on the form is read off the lines, never carried along
    // beside them: the row total is the quantity times the price, and the order
    // total is the sum of the rows.
    auto rowTotal = [](const PurchaseLineDraft &line) {
        return line.hasCost ? line.quantity * line.costPiasters : 0;
    };
    auto refreshTotals = [&lines, table, totalLabel, rowTotal, note]() {
        int total = 0;
        bool anyNoCost = false;
        for (int row = 0; row < lines.size() && row < table->rowCount(); ++row) {
            if (!lines[row].hasCost)
                anyNoCost = true;
            const int lineTotal = rowTotal(lines[row]);
            total += lineTotal;
            if (auto *item = table->item(row, 5)) {
                item->setText(lines[row].hasCost ? moneyText(lineTotal) : QStringLiteral("—"));
                item->setTextAlignment(Qt::AlignCenter);
            }
        }
        QString text = moneyText(total) + currencyWord();
        if (anyNoCost)
            text += S(" · سطر بلا سعر مسجّل", " · a line with no cost recorded");
        totalLabel->setText(text);
        // An expiry that has already gone by is not refused - a wholesaler does
        // deliver short-dated stock - but the form says so before it is saved,
        // because the batch will be on the shelf and cannot be sold.
        const QDate today = QDate::currentDate();
        int pastLines = 0;
        for (const PurchaseLineDraft &line : lines) {
            const QDate expiry = QDate::fromString(line.expiry.trimmed(), Qt::ISODate);
            if (expiry.isValid() && expiry < today)
                ++pastLines;
        }
        if (pastLines > 0)
            note->setText(
                S("الصلاحية على %1 مضت قبل اليوم: سيُسجَّل الصنف في المخزون منتهيًا ولا يُباع.",
                  "%1 on this order is already past its date: the stock will be recorded as "
                  "expired and cannot be sold.")
                    .arg(g_lang == Lang::Arabic
                             ? dawak::shared::arabicCount(pastLines, "سطر واحد", "سطران",
                                                          "أسطر", "سطرًا")
                             : dawak::shared::englishCount(pastLines, "line", "lines")));
    };

    // A line is read back off its row before anything is added up or saved, so
    // what the form shows and what the service is told are the same thing.
    auto readRow = [table, &lines](int row) {
        if (row < 0 || row >= lines.size() || row >= table->rowCount())
            return;
        PurchaseLineDraft &line = lines[row];
        line.quantity = 0;
        if (auto *item = table->item(row, 1)) {
            bool ok = false;
            const int quantity = item->text().trimmed().toInt(&ok);
            line.quantity = ok ? quantity : 0;
        }
        line.costText.clear();
        line.hasCost = false;
        line.costPiasters = 0;
        if (auto *item = table->item(row, 2)) {
            line.costText = item->text().trimmed();
            if (!line.costText.isEmpty()) {
                int piasters = 0;
                if (piastersFromText(line.costText, &piasters)) {
                    line.hasCost = true;
                    line.costPiasters = piasters;
                }
            }
        }
        if (auto *item = table->item(row, 3))
            line.batch = item->text().trimmed();
        if (auto *item = table->item(row, 4))
            line.expiry = item->text().trimmed();
    };

    auto addLine = [table, &lines, hits, find, refreshTotals](const CatalogueRow &row) {
        for (int index = 0; index < lines.size(); ++index) {
            if (lines[index].medicineId != row.id)
                continue;
            // The same medicine twice on one order is usually one line typed
            // twice; the batch and the price can differ, so the quantity is
            // raised on the line that is already there only when both match.
            lines[index].quantity += 1;
            if (auto *item = table->item(index, 1))
                item->setText(QString::number(lines[index].quantity));
            refreshTotals();
            return;
        }
        PurchaseLineDraft line;
        line.medicineId = row.id;
        line.name = g_lang == Lang::Arabic ? row.name : (row.nameEn.isEmpty() ? row.name : row.nameEn);
        const int index = lines.size();
        lines.append(line);
        table->insertRow(index);
        auto *nameItem = new QTableWidgetItem(isolateRuns(line.name));
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        table->setItem(index, 0, nameItem);
        table->setItem(index, 1, new QTableWidgetItem(QStringLiteral("1")));
        table->setItem(index, 2, new QTableWidgetItem(QString()));
        table->setItem(index, 3, new QTableWidgetItem(QString()));
        table->setItem(index, 4, new QTableWidgetItem(QString()));
        auto *totalItem = new QTableWidgetItem(QStringLiteral("—"));
        totalItem->setFlags(totalItem->flags() & ~Qt::ItemIsEditable);
        totalItem->setTextAlignment(Qt::AlignCenter);
        table->setItem(index, 5, totalItem);
        for (int column : {1, 2, 3, 4})
            if (auto *item = table->item(index, column))
                item->setTextAlignment(Qt::AlignCenter);
        refreshTotals();
        Q_UNUSED(hits)
        Q_UNUSED(find)
    };

    // The list of matches is only there while there is something to match: an
    // empty white box under the search field is height the lines need.
    hits->setVisible(false);
    auto runFind = [hits, dataDir](const QString &text) {
        hits->clear();
        hits->setVisible(false);
        if (text.trimmed().isEmpty())
            return;
        QVector<CatalogueRow> found;
        int catalogueSize = 0;
        QString error;
        if (!searchCatalogue(dataDir, text, 8, &found, &catalogueSize, &error)) {
            logBehindTheCounter("catalogue_search failed", error);
            return;
        }
        for (const CatalogueRow &row : found) {
            auto *item = new QListWidgetItem(
                isolateRuns(g_lang == Lang::Arabic ? row.name
                                                   : (row.nameEn.isEmpty() ? row.name : row.nameEn)));
            item->setData(Qt::UserRole, row.id);
            item->setData(Qt::UserRole + 1, row.name);
            item->setData(Qt::UserRole + 2, row.nameEn);
            hits->addItem(item);
        }
        hits->setVisible(hits->count() > 0);
    };

    auto *findTimer = new QTimer(dialog);
    findTimer->setSingleShot(true);
    findTimer->setInterval(200);
    QObject::connect(find, &QLineEdit::textChanged, findTimer, [findTimer]() { findTimer->start(); });
    QObject::connect(findTimer, &QTimer::timeout, dialog, [runFind, find]() { runFind(find->text()); });

    auto pickHit = [hits, addLine, find]() {
        // Enter takes the first match: nothing is highlighted until he clicks
        // one, and a search he then presses Enter on means the top of the list.
        QListWidgetItem *item = hits->currentItem();
        if (!item && hits->count() > 0)
            item = hits->item(0);
        if (!item)
            return;
        CatalogueRow row;
        row.id = item->data(Qt::UserRole).toString();
        row.name = item->data(Qt::UserRole + 1).toString();
        row.nameEn = item->data(Qt::UserRole + 2).toString();
        addLine(row);
        hits->clear();
        hits->setVisible(false);
        find->clear();
        find->setFocus();
    };
    QObject::connect(hits, &QListWidget::itemClicked, dialog, [pickHit](QListWidgetItem *) { pickHit(); });
    QObject::connect(find, &QLineEdit::returnPressed, dialog, [pickHit]() { pickHit(); });
    QObject::connect(table, &QTableWidget::cellChanged, dialog,
                     [readRow, refreshTotals](int row, int column) {
                         if (column == 0 || column == 5)
                             return;
                         readRow(row);
                         refreshTotals();
                     });

    // What happened to the money is a fact of this order, so it is on the form
    // that writes the order and not a question asked later. Paid now takes the
    // total out of the till at the counter; on account leaves it with the
    // supplier and adds it to what the shop owes him. One column behind both,
    // so the list, the supplier page and Finance cannot disagree.
    auto *payRow = new QHBoxLayout;
    payRow->setSpacing(16);
    payRow->addWidget(makeLabel(S("المبلغ", "The money"), small, kMuted), 0);
    auto *paidNowButton = new QRadioButton(S("دُفع الآن", "Paid now"));
    auto *onAccountButton = new QRadioButton(S("على الحساب", "On account"));
    for (QRadioButton *radio : {paidNowButton, onAccountButton}) {
        radio->setFont(body);
        radio->setCursor(Qt::PointingHandCursor);
        radio->setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    }
    paidNowButton->setChecked(true);
    payRow->addWidget(paidNowButton, 0);
    payRow->addWidget(onAccountButton, 0);
    payRow->addStretch(1);
    outer->addLayout(payRow);
    auto *payNote = makeLabel(QString(), small, kMuted);
    payNote->setWordWrap(true);
    outer->addWidget(payNote);
    auto showPayNote = [payNote, paidNowButton]() {
        payNote->setText(paidNowButton->isChecked()
                             ? S("يخرج الإجمالي من الدرج الآن، ولا يبقى للمورد شيء على هذا الأمر.",
                                 "The total leaves the till now, and the supplier is owed "
                                 "nothing for this order.")
                             : S("لا يخرج شيء من الدرج: يُضاف الإجمالي إلى ما تدين به الصيدلية "
                                 "للمورد.",
                                 "Nothing leaves the till: the total is added to what the shop "
                                 "owes the supplier."));
    };
    QObject::connect(paidNowButton, &QRadioButton::toggled, dialog,
                     [showPayNote](bool) { showPayNote(); });
    showPayNote();

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(8);
    auto makeButton = [body](const QString &text, bool primary) {
        auto *button = new QPushButton(text);
        button->setFont(body);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(32);
        button->setStyleSheet(
            primary
                ? QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                                 " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                                 "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
                      .arg(kPrimary.name(), kOnPrimary.name())
                : QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %2;"
                                 " border-radius: 8px; padding: 0 18px; }"
                                 "QPushButton:hover { background: %3; }")
                      .arg(kInk.name(), kRule.name(), kPaper.name()));
        return button;
    };
    auto *cancelButton = makeButton(S("إلغاء", "Cancel"), false);
    auto *draftButton = makeButton(S("احفظ مسودة", "Save draft"), false);
    auto *receiveButton = makeButton(S("احفظ واستلم", "Save and receive"), true);
    // Enter in the search box puts the medicine on the order. Without this a
    // dialog's first button answers Enter as well, and the first button here
    // is Cancel: the order would close itself the moment he found a medicine.
    for (QPushButton *button : {cancelButton, draftButton, receiveButton})
        button->setAutoDefault(false);
    buttonRow->addWidget(cancelButton, 0);
    buttonRow->addStretch(1);
    buttonRow->addWidget(draftButton, 0);
    buttonRow->addWidget(receiveButton, 0);
    outer->addLayout(buttonRow);

    auto save = [dialog, supplierCombo, table, &lines, readRow, note, dataDir, onSaved,
                 draftButton, receiveButton, paidNowButton](bool receive) {
        if (supplierCombo->currentIndex() < 0) {
            note->setText(S("اختر المورد أولًا.", "Choose the supplier first."));
            return;
        }
        for (int row = 0; row < table->rowCount(); ++row)
            readRow(row);
        if (lines.isEmpty()) {
            note->setText(S("أمر الشراء بلا أسطر لا يطلب شيئًا: أضف دواءً واحدًا على الأقل.",
                            "An order with no lines asks for nothing: add at least one medicine."));
            return;
        }
        for (int row = 0; row < lines.size(); ++row) {
            if (lines[row].quantity <= 0) {
                note->setText(S("الكمية في كل سطر عدد أكبر من صفر.",
                                "Every line needs a quantity greater than zero."));
                return;
            }
            if (!lines[row].costText.isEmpty() && !lines[row].hasCost) {
                note->setText(S("سعر الوحدة مبلغ بالجنيه، ولا يكون سالبًا.",
                                "The unit cost is an amount in pounds, and not negative."));
                return;
            }
        }
        QJsonArray lineArray;
        for (const PurchaseLineDraft &line : lines) {
            QJsonObject entry;
            entry.insert(QStringLiteral("medicine_id"), line.medicineId);
            entry.insert(QStringLiteral("quantity"), line.quantity);
            if (line.hasCost)
                entry.insert(QStringLiteral("unit_cost_piasters"), line.costPiasters);
            entry.insert(QStringLiteral("batch"), line.batch);
            entry.insert(QStringLiteral("expiry"), line.expiry);
            lineArray.append(entry);
        }
        QJsonObject extra;
        extra.insert(QStringLiteral("supplier_id"), supplierCombo->currentData().toString());
        extra.insert(QStringLiteral("paid_now"), paidNowButton->isChecked());
        extra.insert(QStringLiteral("lines"), lineArray);
        QJsonObject reply;
        QString error;
        draftButton->setEnabled(false);
        receiveButton->setEnabled(false);
        const bool saved = serviceCall(dataDir, QStringLiteral("purchase_save"), extra, &reply, &error)
                           && reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
        if (!saved) {
            draftButton->setEnabled(true);
            receiveButton->setEnabled(true);
            const QString reason = reply.value(QStringLiteral("reason")).toString();
            logBehindTheCounter("purchase_save refused", reason + error);
            if (reason.startsWith(QStringLiteral("purchase-supplier-unknown")))
                note->setText(S("هذا المورد غير موجود.", "That supplier is not recorded."));
            else if (reason.startsWith(QStringLiteral("purchase-expiry-bad")))
                note->setText(S("الصلاحية تُكتب كسنة-شهر-يوم، مثل 2027-04-30.",
                                "An expiry is written year-month-day, as in 2027-04-30."));
            else if (reason.startsWith(QStringLiteral("purchase-medicine-unknown")))
                note->setText(S("دواء على الأمر غير موجود في الكتالوج.",
                                "A medicine on the order is not in the catalogue."));
            else
                note->setText(S("لم يُحفظ أمر الشراء. جرّب مرة أخرى.",
                                "The purchase order was not saved. Try again."));
            return;
        }
        const QJsonObject purchase = reply.value(QStringLiteral("purchase")).toObject();
        const QString purchaseId = purchase.value(QStringLiteral("purchase_id")).toString();
        if (!receive) {
            dialog->accept();
            onSaved(purchaseId);
            return;
        }
        QJsonObject receiveExtra;
        receiveExtra.insert(QStringLiteral("purchase_id"), purchaseId);
        QJsonObject receiveReply;
        QString receiveError;
        const bool received =
            serviceCall(dataDir, QStringLiteral("purchase_receive"), receiveExtra, &receiveReply,
                        &receiveError)
            && receiveReply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
        draftButton->setEnabled(true);
        receiveButton->setEnabled(true);
        if (!received) {
            const QString reason = receiveReply.value(QStringLiteral("reason")).toString();
            logBehindTheCounter("purchase_receive refused", reason + receiveError);
            // The order itself is saved, so the list behind the form shows it
            // as a draft: saying "not saved" here would be a lie about a
            // document that exists. And an order that was already received is
            // in stock already - telling the pharmacist to go and receive it
            // again would send him to double the shelf.
            if (reason.startsWith(QStringLiteral("purchase-already-received")))
                note->setText(S("هذا الأمر مستلم بالفعل، وأصنافه في المخزون.",
                                "This order is already received: its stock is on the shelf."));
            else
                note->setText(S("حُفظ الأمر كمسودة ولم يُستلم. راجع الأسطر ثم استلمه من القائمة.",
                                "The order was saved as a draft and not received. Check its "
                                "lines, then receive it from the list."));
            onSaved(purchaseId);
            return;
        }
        dialog->accept();
        onSaved(purchaseId);
    };
    QObject::connect(cancelButton, &QPushButton::clicked, dialog, [dialog]() { dialog->reject(); });
    QObject::connect(draftButton, &QPushButton::clicked, dialog, [save]() { save(false); });
    QObject::connect(receiveButton, &QPushButton::clicked, dialog, [save]() { save(true); });

    refreshTotals();
    find->setFocus();
    dialog->exec();
    dialog->deleteLater();
}

QWidget *buildPurchasing(const QFont &heading, const QFont &body, const QFont &small,
                         const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString purchaseId;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث برقم الأمر أو باسم المورد", "Search by order number or supplier"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    auto *newButton = new QPushButton(S("أمر شراء جديد", "New purchase order"));
    newButton->setFont(body);
    newButton->setCursor(Qt::PointingHandCursor);
    newButton->setFixedHeight(dawak::metrics::ControlHeight);
    newButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(newButton);
    layout->addLayout(searchRow);
    alignFieldForLanguage(search);

    auto *results = new QTableWidget(0, 6);
    results->setFont(body);
    // Whether the money moved is a column, not a footnote: a shop reading its
    // orders is asking which of them it still owes for.
    results->setHorizontalHeaderLabels({S("المورد", "Supplier"), S("التاريخ", "Date"),
                                        S("الأسطر", "Lines"), S("الإجمالي (ج.م)", "Total (EGP)"),
                                        S("الدفع", "Payment"), S("الحالة", "Status")});
    // The supplier is a name: its heading sits over the names, not in the middle
    // of a column stretched to fill the window.
    alignNameHeading(results, 0);
    results->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 6; ++column)
        results->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    results->setColumnWidth(1, 120);
    results->setColumnWidth(2, 80);
    results->setColumnWidth(3, 130);
    results->setColumnWidth(4, 120);
    results->setColumnWidth(5, 110);
    results->horizontalHeader()->setMinimumSectionSize(50);
    results->horizontalHeader()->setFixedHeight(34);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setAlternatingRowColors(true);
    results->setWordWrap(false);
    results->setStyleSheet(tableCss());

    auto *emptyList = makeLabel(
        S("لا يوجد أمر شراء بعد: البضاعة لا تدخل المخزون إلا من أمر شراء مستلم.",
          "No purchase order yet: stock only enters the shop from a received order."),
        small, kMuted);
    layout->addWidget(emptyList);
    layout->addWidget(results, 1);

    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 10, 14, 10);
    panelLayout->setSpacing(6);
    panel->setLayout(panelLayout);
    auto *panelTitle = makeLabel(QString(), heading, kInk);
    panelLayout->addWidget(panelTitle);
    auto *panelMeta = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelMeta);

    auto *lineTable = new QTableWidget(0, 5);
    lineTable->setFont(body);
    lineTable->setHorizontalHeaderLabels({S("الدواء", "Medicine"), S("الكمية", "Qty"),
                                          S("سعر الوحدة", "Unit cost"), S("التشغيلة", "Batch"),
                                          S("الصلاحية", "Expiry")});
    // The Medicine heading goes over the medicines, like every other list: it
    // was centred 152 pixels away from the names it headed in English.
    alignNameHeading(lineTable, 0);
    lineTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 5; ++column)
        lineTable->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    lineTable->setColumnWidth(1, 70);
    // Wide enough for "not recorded" in full: a cost that was never entered
    // must not be cut down to "not record...", which reads like a value.
    lineTable->setColumnWidth(2, 122);
    lineTable->setColumnWidth(3, 100);
    lineTable->setColumnWidth(4, 105);
    lineTable->horizontalHeader()->setMinimumSectionSize(40);
    lineTable->horizontalHeader()->setFixedHeight(30);
    lineTable->verticalHeader()->setVisible(false);
    lineTable->verticalHeader()->setDefaultSectionSize(26);
    lineTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lineTable->setShowGrid(false);
    lineTable->setAlternatingRowColors(true);
    lineTable->setWordWrap(false);
    lineTable->setStyleSheet(tableCss());
    lineTable->setMaximumHeight(170);
    panelLayout->addWidget(lineTable);

    auto *panelTotal = makeLabel(QString(), body, kInk);
    panelLayout->addWidget(panelTotal);
    // A batch that arrived already past its date is on the shelf and cannot be
    // sold. The order says so in a line of its own, in words, in both
    // languages: the red expiry alone could be read as a date to check later.
    auto *expiredNote = makeLabel(QString(), small, QColor(QStringLiteral("#B4232F")));
    expiredNote->setWordWrap(true);
    expiredNote->setVisible(false);
    panelLayout->addWidget(expiredNote);

    auto *actionRow = new QWidget;
    actionRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *actionLayout = new QHBoxLayout;
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    actionRow->setLayout(actionLayout);
    auto *receiveButton = new QPushButton(S("استلم الأمر وأدخل البضاعة", "Receive and put it in stock"));
    receiveButton->setFont(body);
    receiveButton->setCursor(Qt::PointingHandCursor);
    receiveButton->setMinimumHeight(32);
    receiveButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    actionLayout->addWidget(receiveButton, 0);
    actionLayout->addStretch(1);
    panelLayout->addWidget(actionRow);

    // Goods going back. A received order is the only thing that can be
    // returned against, so this row appears only on one, and it works on the
    // line picked in the table above it: the medicine is the line's, not
    // something to be typed again and mistyped.
    auto *returnRow = new QWidget;
    returnRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *returnLayout = new QHBoxLayout;
    returnLayout->setContentsMargins(0, 0, 0, 0);
    returnLayout->setSpacing(8);
    returnRow->setLayout(returnLayout);
    auto *returnField = formField(body, S("الكمية المرتجعة", "Quantity to return"));
    {
        const int needed = returnField->fontMetrics()
                               .horizontalAdvance(returnField->placeholderText())
                           + 30;
        returnField->setMinimumWidth(qMax(150, qMin(260, needed)));
        returnField->setMaximumWidth(qMax(150, qMin(260, needed)));
    }
    auto *returnButton =
        new QPushButton(S("أرجع السطر إلى المورد", "Return the line to the supplier"));
    returnButton->setFont(body);
    returnButton->setCursor(Qt::PointingHandCursor);
    returnButton->setMinimumHeight(32);
    returnButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; }"
                       "QPushButton:hover { background: %2; }").arg(kInk.name(), kPaper.name()));
    // How the shop got its money back. On the account is what a shop does most
    // days; cash is what it does when the salesman hands the notes over, and
    // the drawer has to know or the close reads short with nothing to explain
    // it.
    auto *returnMethod = new QComboBox;
    returnMethod->setFont(body);
    returnMethod->setMinimumHeight(32);
    returnMethod->setCursor(Qt::PointingHandCursor);
    returnMethod->addItem(S("على الحساب", "On the account"), QStringLiteral("account"));
    returnMethod->addItem(S("نقدًا", "Cash back"), QStringLiteral("cash"));
    returnMethod->addItem(S("تحويل بنكي", "Bank transfer back"), QStringLiteral("bank"));
    returnMethod->addItem(S("محفظة", "Wallet back"), QStringLiteral("wallet"));
    returnLayout->addWidget(returnField, 0);
    returnLayout->addWidget(returnMethod, 0);
    returnLayout->addWidget(returnButton, 0);
    returnLayout->addStretch(1);
    panelLayout->addWidget(returnRow);
    auto *returnNote = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(returnNote);
    auto *panelNote = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelNote);
    layout->addWidget(panel, 0);
    panel->setVisible(false);

    auto showPurchase = [state, panelTitle, panelMeta, panelTotal, panelNote, lineTable,
                         receiveButton, actionRow, returnRow, returnButton,
                         returnField, expiredNote](const QJsonObject &purchase) {
        state->purchaseId = purchase.value(QStringLiteral("purchase_id")).toString();
        const QString status = purchase.value(QStringLiteral("status")).toString();
        const bool received = status == QLatin1String("received");
        panelTitle->setText(purchase.value(QStringLiteral("supplier_name")).toString());
        // In Arabic the separator has to stay in the Arabic run, or the dot
        // that belongs after "received" jumps to the far right of the line and
        // the date reads as if it were bracketed by two dots.
        const QString metaDot = g_lang == Lang::Arabic
                                    ? QStringLiteral(" \u200F\u00B7\u200F ")
                                    : QStringLiteral(" \u00B7 ");
        QString meta = purchaseStatusText(status);
        // One date on the line: the day it was received if it has been, the day
        // it was written if not. Printing both put the same date on the line
        // twice whenever an order was received the day it was written.
        const QString createdAt = purchase.value(QStringLiteral("created_at")).toString();
        const QString receivedOn = purchase.value(QStringLiteral("received_at")).toString();
        const QString shownDate =
            received ? (receivedOn.isEmpty() ? createdAt : receivedOn) : createdAt;
        if (!shownDate.isEmpty())
            meta += metaDot + ltrIsolate(shownDate.left(10));
        // A received order that was left on account is a debt, and the panel
        // says so beside the status instead of leaving the shop to work it out
        // from the supplier's page.
        if (received) {
            meta += metaDot
                    + (purchase.value(QStringLiteral("paid_now")).toBool()
                           ? S("دُفع الآن", "Paid now")
                           : S("على الحساب، مستحق للمورد", "On account, owed to the supplier"));
        }
        const int units = purchase.value(QStringLiteral("unit_count")).toInt();
        if (units > 0)
            meta += metaDot
                    + (g_lang == Lang::Arabic
                           ? dawak::shared::arabicCount(units, "وحدة واحدة", "وحدتان", "وحدات",
                                                        "وحدة")
                           : dawak::shared::englishCount(units, "unit", "units"));
        panelMeta->setText(meta);

        lineTable->setRowCount(0);
        for (const QJsonValue &value : purchase.value(QStringLiteral("lines")).toArray()) {
            const QJsonObject line = value.toObject();
            const int row = lineTable->rowCount();
            lineTable->insertRow(row);
            const QString nameAr = line.value(QStringLiteral("name_ar")).toString();
            const QString nameEn = line.value(QStringLiteral("name_en")).toString();
            auto *nameItem = new QTableWidgetItem(isolateRuns(
                g_lang == Lang::Arabic ? nameAr : (nameEn.isEmpty() ? nameAr : nameEn)));
            // The line remembers which medicine it is, so a return can name it
            // without the program matching on a name.
            nameItem->setData(Qt::UserRole, line.value(QStringLiteral("medicine_id")).toString());
            lineTable->setItem(row, 0, nameItem);
            auto *quantityItem = new QTableWidgetItem(QString::number(
                line.value(QStringLiteral("quantity")).toInt()));
            quantityItem->setTextAlignment(Qt::AlignCenter);
            lineTable->setItem(row, 1, quantityItem);
            // A line with no price is not a free line: it is a line whose cost
            // nobody recorded, and the program says so rather than showing zero.
            const QJsonValue cost = line.value(QStringLiteral("unit_cost_piasters"));
            auto *costItem = new QTableWidgetItem(
                cost.isNull() || cost.isUndefined() ? S("غير مسجّل", "not recorded")
                                                    : moneyText(cost.toInt()));
            costItem->setTextAlignment(Qt::AlignCenter);
            lineTable->setItem(row, 2, costItem);
            auto *batchItem = new QTableWidgetItem(
                ltrIsolate(line.value(QStringLiteral("batch")).toString()));
            batchItem->setTextAlignment(Qt::AlignCenter);
            lineTable->setItem(row, 3, batchItem);
            auto *expiryItem = new QTableWidgetItem(
                ltrIsolate(line.value(QStringLiteral("expiry")).toString()));
            expiryItem->setTextAlignment(Qt::AlignCenter);
            if (line.value(QStringLiteral("expired_on_arrival")).toBool())
                expiryItem->setForeground(QColor(QStringLiteral("#B4232F")));
            lineTable->setItem(row, 4, expiryItem);
        }
        const int total = purchase.value(QStringLiteral("total_piasters")).toInt();
        // A line nobody has priced makes the total not a total: printing the
        // sum of the other lines as "the order total" reads as free goods.
        int unpricedLines = 0;
        for (const QJsonValue &value : purchase.value(QStringLiteral("lines")).toArray()) {
            if (value.toObject().value(QStringLiteral("unit_cost_piasters")).isNull())
                ++unpricedLines;
        }
        if (unpricedLines > 0 && total == 0)
            panelTotal->setText(
                S("إجمالي الأمر غير معروف: لا سعر على أي سطر بعد.",
                  "The order total is not known: no line on this order has a price yet."));
        else if (unpricedLines > 0)
            panelTotal->setText(
                S("إجمالي الأمر غير معروف: %1 بلا سعر، والمجموع %2%3 لما سُعِّر فقط.",
                  "The order total is not known: %1 without a price, and %2%3 is only the "
                  "lines that have one.")
                    .arg(g_lang == Lang::Arabic
                             ? dawak::shared::arabicCount(unpricedLines, "سطر واحد",
                                                          "سطران", "أسطر", "سطرًا")
                             : dawak::shared::englishCount(unpricedLines, "line", "lines"),
                         moneyText(total), currencyWord()));
        else
            panelTotal->setText(S("إجمالي الأمر ", "Order total ") + moneyText(total)
                                + currencyWord());
        const int expiredLines = purchase.value(QStringLiteral("expired_lines")).toInt();
        expiredNote->setVisible(expiredLines > 0);
        if (expiredLines > 0)
            expiredNote->setText(
                S("وصل هذا الأمر وفيه %1 انتهت صلاحيته قبل الاستلام: الصنف في المخزون ولا يُباع.",
                  "This order arrived with %1 already past its expiry: the stock is on the "
                  "shelf and cannot be sold.")
                    .arg(g_lang == Lang::Arabic
                             ? dawak::shared::arabicCount(expiredLines, "سطر واحد",
                                                          "سطران", "أسطر", "سطرًا")
                             : dawak::shared::englishCount(expiredLines, "line", "lines")));
        // Receiving is offered once. A received order keeps its lines on the
        // page and loses the button, because pressing it twice would add the
        // same stock twice.
        receiveButton->setVisible(!received);
        actionRow->setVisible(!received);
        returnRow->setVisible(received);
        returnButton->setEnabled(received);
        returnField->clear();
        panelNote->clear();
    };

    auto loadPurchase = [showPurchase, panel, dataDir](const QString &purchaseId) {
        if (purchaseId.isEmpty()) {
            panel->setVisible(false);
            return;
        }
        QJsonObject extra;
        extra.insert(QStringLiteral("purchase_id"), purchaseId);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("purchase_get"), extra, &reply, &error)) {
            panel->setVisible(true);
            showPurchase(reply.value(QStringLiteral("purchase")).toObject());
        }
    };

    QObject::connect(returnButton, &QPushButton::clicked, page,
                     [state, lineTable, returnField, returnMethod, returnNote, returnButton,
                      loadPurchase, dataDir]() {
                         const int row = lineTable->currentRow();
                         if (row < 0) {
                             returnNote->setText(S("اختر سطرًا من الأمر أولًا.",
                                                   "Pick a line on the order first."));
                             return;
                         }
                         const QString medicineId =
                             lineTable->item(row, 0)
                                 ? lineTable->item(row, 0)->data(Qt::UserRole).toString()
                                 : QString();
                         bool quantityOk = false;
                         const int quantity = returnField->text().trimmed().toInt(&quantityOk);
                         if (!quantityOk || quantity < 1) {
                             returnNote->setText(S("أدخل كمية أكبر من صفر.",
                                                   "Enter a quantity greater than zero."));
                             return;
                         }
                         QJsonObject entry;
                         entry.insert(QStringLiteral("medicine_id"), medicineId);
                         entry.insert(QStringLiteral("quantity"), quantity);
                         QJsonArray lines;
                         lines.append(entry);
                         QJsonObject extra;
                         extra.insert(QStringLiteral("purchase_id"), state->purchaseId);
                         extra.insert(QStringLiteral("lines"), lines);
                         extra.insert(QStringLiteral("refund_method"),
                                      returnMethod->currentData().toString());
                         QJsonObject reply;
                         QString error;
                         returnButton->setEnabled(false);
                         if (!serviceCall(dataDir, QStringLiteral("purchase_return_save"), extra,
                                          &reply, &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("purchase_return_save refused", reason + error);
                             if (reason.startsWith(
                                     QStringLiteral("return-refund-unknown-value")))
                                 returnNote->setText(
                                     S("قيمة هذا الإرجاع غير معروفة، فلا يمكن ردّها نقدًا. "
                                       "سجّله على الحساب.",
                                       "Nobody knows what this return is worth, so it cannot "
                                       "be paid back in cash. Record it on the account."));
                             else if (reason.startsWith(QStringLiteral("return-too-many")))
                                 returnNote->setText(
                                     S("لا يمكن إرجاع أكثر مما بقي من هذا الأمر.",
                                       "You cannot return more than is left on this order."));
                             else if (reason.startsWith(
                                          QStringLiteral("return-not-enough-stock")))
                                 returnNote->setText(
                                     S("الرف لم يعد يحمل هذا العدد من هذا الأمر: بعضه بيع.",
                                       "The shelf no longer holds that many from this order: "
                                       "some of it has been sold."));
                             else
                                 returnNote->setText(S("لم يُسجَّل الإرجاع. جرّب مرة أخرى.",
                                                       "The return was not recorded. Try again."));
                             returnButton->setEnabled(true);
                             return;
                         }
                         const QJsonObject doc =
                             reply.value(QStringLiteral("purchase_return")).toObject();
                         // The panel is reloaded before the note speaks, so the
                         // lines and the note cannot disagree about the shelf.
                         loadPurchase(state->purchaseId);
                         returnButton->setEnabled(true);
                         const QString refundMethod =
                             returnMethod->currentData().toString();
                         const QString value =
                             moneyText(doc.value(QStringLiteral("total_piasters")).toInt());
                         if (!doc.value(QStringLiteral("cost_recorded")).toBool())
                             returnNote->setText(
                                 S("سُجّل الإرجاع بلا قيمة: سعر هذه الدفعة غير مسجّل.",
                                   "Return recorded with no value: the cost of that batch is "
                                   "not recorded."));
                         else if (refundMethod == QLatin1String("cash"))
                             returnNote->setText(
                                 S("سُجّل الإرجاع، ودخل %1 ج.م إلى الدرج اليوم.",
                                   "Return recorded, and %1 EGP came into the drawer today.")
                                   .arg(value));
                         else if (refundMethod == QLatin1String("account"))
                             returnNote->setText(
                                 S("سُجّل الإرجاع. قيمته %1، ونُقصت من المستحق.",
                                   "Return recorded. Its value is %1, taken off what is owed.")
                                   .arg(value));
                         else
                             returnNote->setText(
                                 S("سُجّل الإرجاع. قيمته %1، رُدّت لا نقدًا فلا تدخل الدرج.",
                                   "Return recorded. Its value is %1, paid back without cash "
                                   "so it does not touch the drawer.")
                                   .arg(value));
                     });

    auto find = [results, emptyList, dataDir](const QString &text) {
        results->setRowCount(0);
        QJsonObject extra;
        extra.insert(QStringLiteral("query"), text);
        extra.insert(QStringLiteral("limit"), 200);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("purchase_list"), extra, &reply, &error)) {
            logBehindTheCounter("purchase_list failed", error);
            return;
        }
        const QJsonArray found = reply.value(QStringLiteral("purchases")).toArray();
        if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")
            || reply.contains(QStringLiteral("warning")))
            logBehindTheCounter("purchase_list warning",
                                reply.value(QStringLiteral("status")).toString() + QLatin1Char(' ')
                                    + reply.value(QStringLiteral("warning")).toString()
                                    + QStringLiteral(" rows=")
                                    + QString::number(found.size()));
        for (const QJsonValue &value : found) {
            const QJsonObject purchase = value.toObject();
            const int row = results->rowCount();
            results->insertRow(row);
            auto *supplierItem = new QTableWidgetItem(
                isolateRuns(purchase.value(QStringLiteral("supplier_name")).toString()));
            supplierItem->setData(Qt::UserRole, purchase);
            results->setItem(row, 0, supplierItem);
            const QString createdAt = purchase.value(QStringLiteral("created_at")).toString();
            auto *dateItem = new QTableWidgetItem(ltrIsolate(createdAt.left(10)));
            dateItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 1, dateItem);
            auto *linesItem = new QTableWidgetItem(QString::number(
                purchase.value(QStringLiteral("line_count")).toInt()));
            linesItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 2, linesItem);
            // An order with a line nobody has priced has no total: a zero here
            // reads as goods that came for free.
            const int unpriced = purchase.value(QStringLiteral("unpriced_lines")).toInt();
            auto *totalItem = new QTableWidgetItem(
                unpriced > 0 ? S("بلا سعر", "not priced")
                             : moneyText(purchase.value(QStringLiteral("total_piasters")).toInt()));
            if (unpriced > 0)
                totalItem->setForeground(QColor(QStringLiteral("#8A6D00")));
            totalItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 3, totalItem);
            auto *paidItem = new QTableWidgetItem(
                purchase.value(QStringLiteral("paid_now")).toBool()
                    ? S("دُفع الآن", "Paid now")
                    : S("على الحساب", "On account"));
            paidItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 4, paidItem);
            auto *statusItem =
                new QTableWidgetItem(purchaseStatusText(purchase.value(QStringLiteral("status"))
                                                            .toString()));
            statusItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 5, statusItem);
        }
        emptyList->setVisible(results->rowCount() == 0);
    };

    QObject::connect(results, &QTableWidget::cellClicked, page, [loadPurchase, results](int row, int) {
        if (auto *item = results->item(row, 0))
            loadPurchase(item->data(Qt::UserRole)
                             .toJsonObject()
                             .value(QStringLiteral("purchase_id"))
                             .toString());
    });

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    QObject::connect(debounce, &QTimer::timeout, page, [find, search]() { find(search->text()); });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });

    QObject::connect(newButton, &QPushButton::clicked, page,
                     [page, heading, body, small, dataDir, find, search, loadPurchase]() {
                         showPurchaseForm(page, heading, body, small, dataDir,
                                          [find, search, loadPurchase](const QString &purchaseId) {
                                              find(search->text());
                                              loadPurchase(purchaseId);
                                          });
                     });

    QObject::connect(receiveButton, &QPushButton::clicked, page,
                     [state, dataDir, panelNote, find, search, loadPurchase]() {
                         if (state->purchaseId.isEmpty())
                             return;
                         QJsonObject extra;
                         extra.insert(QStringLiteral("purchase_id"), state->purchaseId);
                         QJsonObject reply;
                         QString error;
                         const bool ok =
                             serviceCall(dataDir, QStringLiteral("purchase_receive"), extra, &reply,
                                         &error)
                             && reply.value(QStringLiteral("status")).toString()
                                    == QLatin1String("ok");
                         if (!ok) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("purchase_receive refused", reason + error);
                             panelNote->setText(
                                 S("لم يُستلم الأمر: البضاعة لم تدخل المخزون. راجع الأسطر.",
                                   "The order was not received: nothing went into stock. "
                                   "Check its lines."));
                             return;
                         }
                         find(search->text());
                         loadPurchase(state->purchaseId);
                     });

    find(QString());
    return page;
}

// The money page. Three figures a shopkeeper actually asks for - what came in
// today, what went out, and what is left of it - and the expenses that make up
// most of the money out. Every figure is read from the documents
// behind it when the page opens: sales posted at the till, the purchase orders
// that were received, and the expenses he typed in here.
QString expenseCategoryText(const QString &category)
{
    if (category == QLatin1String("rent"))
        return S("إيجار", "Rent");
    if (category == QLatin1String("wages"))
        return S("أجور", "Wages");
    if (category == QLatin1String("electricity"))
        return S("كهرباء", "Electricity");
    return S("أخرى", "Other");
}

QWidget *buildFinance(const QFont &heading, const QFont &body, const QFont &small,
                      const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString expenseId;
        QJsonObject summary;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(8);
    page->setLayout(layout);

    // The three cards: in, out, and the drawer. The figures sit in the same
    // card shape the Overview uses, so the same number reads the same way in
    // both places.
    auto *cards = new QHBoxLayout;
    cards->setSpacing(10);
    QLabel *inValue = nullptr;
    QLabel *inNote = nullptr;
    QLabel *outValue = nullptr;
    QLabel *outNote = nullptr;
    QLabel *cashValue = nullptr;
    QLabel *cashNote = nullptr;
    // White cards in the shape the Overview uses - a caption, the figure, a
    // note - because a page is a page of this program and not a different one
    // pasted on top. The colour is one small mark beside the caption: green for
    // money in, amber for money out, nothing on the drawer. The numbers carry
    // the weight; a block of colour behind them would shout every figure the
    // same way and the eye would have nothing to compare.
    auto moneyCard = [](const QString &label, const QColor &mark, QLabel **valueOut,
                        QLabel **noteOut, QLabel **captionOut) {
        auto *box = preview::card();
        auto *boxLayout = new QVBoxLayout;
        boxLayout->setContentsMargins(14, 10, 14, 10);
        boxLayout->setSpacing(2);
        box->setLayout(boxLayout);
        auto *head = new QHBoxLayout;
        head->setSpacing(6);
        head->setContentsMargins(0, 0, 0, 0);
        if (mark.isValid()) {
            auto *dot = preview::text(QStringLiteral("\u25CF"), preview::face(9), mark);
            head->addWidget(dot, 0);
        }
        auto *caption = preview::text(label, preview::face(12), preview::kMutedText);
        head->addWidget(caption, 0);
        if (captionOut)
            *captionOut = caption;
        head->addStretch(1);
        boxLayout->addLayout(head);
        auto *valueLabel = preview::text(
            QString(), preview::face(22, QFont::DemiBold, true), preview::kInkDeep,
            (g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
        boxLayout->addWidget(valueLabel, 0);
        auto *noteLabel = preview::text(QString(), preview::face(11), preview::kMutedText);
        noteLabel->setWordWrap(true);
        boxLayout->addWidget(noteLabel, 0);
        boxLayout->addStretch(1);
        *valueOut = valueLabel;
        *noteOut = noteLabel;
        return box;
    };
    QLabel *inCaption = nullptr;
    QLabel *outCaption = nullptr;
    QLabel *cashCaption = nullptr;
    cards->addWidget(moneyCard(S("دخل اليوم", "Money in today"), preview::kGreenText, &inValue,
                               &inNote, &inCaption), 1);
    cards->addWidget(moneyCard(S("خرج اليوم", "Money out today"), preview::kAmberText, &outValue,
                               &outNote, &outCaption), 1);
    // Not the drawer. The figure below is every sale the program holds less
    // every purchase and expense, and it cannot be the cash in the drawer: a
    // card sale never reaches the drawer, and a bill taken on account leaves it
    // untouched, and neither fact is recorded anywhere this figure could read.
    // The label says what the number is, and the note says what is counted in
    // it, so nobody hands a drawer count to a supplier against it.
    cards->addWidget(moneyCard(S("الداخل ناقص الخارج", "Money in less money out"), QColor(),
                               &cashValue, &cashNote, &cashCaption), 1);
    layout->addLayout(cards);

    auto *monthLine = makeLabel(QString(), small, kMuted);
    layout->addWidget(monthLine);

    // The close of the day. It sits above the expenses because it is the last
    // thing done in a working day, and because it needs the day's money in and
    // money out that the cards above already show: what should be in the drawer
    // is that figure carried forward, and the shop counts what is really there.
    auto *closePanel = new QWidget;
    styleBox(closePanel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                             .arg(kPanel.name(), kRule.name()));
    auto *closeLayout = new QVBoxLayout;
    closeLayout->setContentsMargins(14, 10, 14, 10);
    closeLayout->setSpacing(6);
    closePanel->setLayout(closeLayout);

    auto *closeHead = new QHBoxLayout;
    closeHead->setContentsMargins(0, 0, 0, 0);
    closeHead->setSpacing(8);
    closeHead->addWidget(makeLabel(S("إغلاق اليوم", "Closing the day"), body, kInk), 0);
    closeHead->addStretch(1);
    auto *closeDayLabel = makeLabel(QString(), small, kMuted);
    closeDayLabel->setLayoutDirection(Qt::LeftToRight);
    closeDayLabel->setText(QDate::currentDate().toString(Qt::ISODate));
    closeHead->addWidget(closeDayLabel, 0);
    closeLayout->addLayout(closeHead);

    auto *expectedLabel = makeLabel(QString(), body, kInk);
    expectedLabel->setWordWrap(true);
    closeLayout->addWidget(expectedLabel);
    auto *expectedNote = makeLabel(QString(), small, kMuted);
    expectedNote->setWordWrap(true);
    closeLayout->addWidget(expectedNote);

    // What the day took, split by how it was paid. The drawer is the cash half
    // and only the cash half, so the two figures sit side by side where the
    // count is typed: a cashier comparing the drawer with a single total that
    // included the cards would come up short by the card takings every night.
    auto *takingsLine = makeLabel(QString(), small, kInk);
    takingsLine->setWordWrap(true);
    closeLayout->addWidget(takingsLine);

    auto *countRow = new QWidget;
    countRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *countLayout = new QHBoxLayout;
    countLayout->setContentsMargins(0, 0, 0, 0);
    countLayout->setSpacing(10);
    countRow->setLayout(countLayout);
    auto *countedBox = new QWidget;
    countedBox->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *countedColumn = new QVBoxLayout;
    countedColumn->setContentsMargins(0, 0, 0, 0);
    countedColumn->setSpacing(2);
    countedBox->setLayout(countedColumn);
    countedColumn->addWidget(makeLabel(S("المعدود في الدرج (ج.م)", "Counted in the drawer (EGP)"),
                                       small, kMuted));
    auto *counted = formField(body, QStringLiteral("0.00"));
    counted->setMaximumWidth(160);
    countedColumn->addWidget(counted);
    countLayout->addWidget(countedBox, 0);
    auto *noteBox = new QWidget;
    noteBox->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *noteColumn = new QVBoxLayout;
    noteColumn->setContentsMargins(0, 0, 0, 0);
    noteColumn->setSpacing(2);
    noteBox->setLayout(noteColumn);
    noteColumn->addWidget(makeLabel(S("ملاحظات على اليوم", "A note about the day"), small, kMuted));
    auto *closeNoteField = formField(body, QString());
    noteColumn->addWidget(closeNoteField);
    countLayout->addWidget(noteBox, 1);
    auto *closeButton = new QPushButton(S("أغلق اليوم", "Close the day"));
    closeButton->setFont(body);
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setMinimumHeight(32);
    closeButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    // The button on a row of its own, the way Settings puts its Save: the
    // leading edge of the panel in both languages, not trailing behind the
    // fields where an Arabic reader looks last.
    auto *closeRow = new QWidget;
    closeRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *closeRowLayout = new QHBoxLayout;
    closeRowLayout->setContentsMargins(0, 0, 0, 0);
    closeRowLayout->setSpacing(8);
    closeRow->setLayout(closeRowLayout);
    closeRowLayout->addWidget(closeButton, 0);
    closeRowLayout->addStretch(1);
    closeLayout->addWidget(countRow);
    closeLayout->addWidget(closeRow);

    auto *closeLine = makeLabel(QString(), small, kMuted);
    closeLine->setWordWrap(true);
    closeLayout->addWidget(closeLine);
    auto *closeList = makeLabel(QString(), small, kMuted);
    closeList->setWordWrap(true);
    closeLayout->addWidget(closeList);
    layout->addWidget(closePanel, 0);

    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث في المصروفات بالملاحظات", "Search expenses by their note"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    auto *newButton = new QPushButton(S("مصروف جديد", "New expense"));
    newButton->setFont(body);
    newButton->setCursor(Qt::PointingHandCursor);
    newButton->setFixedHeight(dawak::metrics::ControlHeight);
    newButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(newButton);
    layout->addLayout(searchRow);
    alignFieldForLanguage(search);

    auto *results = new QTableWidget(0, 4);
    results->setFont(body);
    results->setHorizontalHeaderLabels({S("التاريخ", "Date"), S("النوع", "Kind"),
                                        S("المبلغ", "Amount"), S("ملاحظات", "Note")});
    results->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    for (int column = 0; column < 3; ++column)
        results->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    results->setColumnWidth(0, 120);
    results->setColumnWidth(1, 130);
    results->setColumnWidth(2, 130);
    results->horizontalHeader()->setMinimumSectionSize(60);
    results->horizontalHeader()->setFixedHeight(34);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setAlternatingRowColors(true);
    results->setWordWrap(false);
    results->setStyleSheet(tableCss());
    layout->addWidget(results, 1);

    auto *emptyList = makeLabel(
        S("لا توجد مصروفات مسجّلة: الإيجار والأجور والكهرباء تُكتب هنا، وكلها تُحسب في الخارج.",
          "No expenses recorded: rent, wages and electricity are written here, and each one is "
          "counted in money out."),
        small, kMuted);
    layout->addWidget(emptyList);

    // The form. It appears when he asks for it, with the day already at today,
    // because most expenses are entered the day they are paid.
    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 10, 14, 10);
    panelLayout->setSpacing(6);
    panel->setLayout(panelLayout);
    auto *panelTitle = makeLabel(S("مصروف جديد", "New expense"), body, kInk);
    panelLayout->addWidget(panelTitle);

    auto makeField = [body](const QString &placeholder) {
        return formField(body, placeholder);
    };
    auto *formGrid = new QGridLayout;
    formGrid->setHorizontalSpacing(10);
    formGrid->setVerticalSpacing(2);
    formGrid->setColumnStretch(0, 1);
    formGrid->setColumnStretch(1, 1);
    auto addLabelled = [formGrid, small](int row, int column, const QString &text, QWidget *field) {
        formGrid->addWidget(makeLabel(text, small, kMuted), row * 2, column);
        formGrid->addWidget(field, row * 2 + 1, column);
    };
    auto *day = makeField(QStringLiteral("2026-12-17"));
    auto *amount = makeField(QStringLiteral("0.00"));
    auto *note = makeField(QString());
    auto *category = new QComboBox;
    category->setFont(body);
    // The box takes the width its column gives it, at a fixed height, so the
    // arrow is drawn inside the field. In Arabic the column was narrower than
    // the box's own hint, and Qt drew the box - and its arrow - outside the
    // panel it belongs to, over the sidebar.
    category->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    category->setFixedHeight(dawak::metrics::ControlHeight - 4);
    category->setMinimumWidth(120);
    category->addItem(S("إيجار", "Rent"), QStringLiteral("rent"));
    category->addItem(S("أجور", "Wages"), QStringLiteral("wages"));
    category->addItem(S("كهرباء", "Electricity"), QStringLiteral("electricity"));
    category->addItem(S("أخرى", "Other"), QStringLiteral("other"));
    addLabelled(0, 0, S("اليوم", "Day"), day);
    addLabelled(0, 1, S("النوع", "Kind"), category);
    addLabelled(1, 0, S("المبلغ (ج.م)", "Amount (EGP)"), amount);
    addLabelled(1, 1, S("ملاحظات", "Note"), note);
    panelLayout->addLayout(formGrid);

    auto *formRow = new QWidget;
    formRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *formRowLayout = new QHBoxLayout;
    formRowLayout->setContentsMargins(0, 0, 0, 0);
    formRowLayout->setSpacing(8);
    formRow->setLayout(formRowLayout);
    auto *saveButton = new QPushButton(S("احفظ المصروف", "Save the expense"));
    saveButton->setFont(body);
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setMinimumHeight(32);
    saveButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    auto *deleteButton = new QPushButton(S("احذف المصروف", "Delete the expense"));
    deleteButton->setFont(body);
    deleteButton->setCursor(Qt::PointingHandCursor);
    deleteButton->setMinimumHeight(32);
    deleteButton->setStyleSheet(
        QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %2;"
                       " border-radius: 8px; padding: 0 18px; }"
                       "QPushButton:hover { background: %3; }")
            .arg(kInk.name(), kRule.name(), kPaper.name()));
    deleteButton->setVisible(false);
    formRowLayout->addWidget(saveButton, 0);
    formRowLayout->addWidget(deleteButton, 0);
    formRowLayout->addStretch(1);
    panelLayout->addWidget(formRow);
    auto *panelNote = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelNote);
    layout->addWidget(panel, 0);
    panel->setVisible(false);

    // The figures. Money in is the day's sales less voids and returns; money
    // out is received purchases plus expenses; the third card is the opening
    // cash plus everything since, and it says where it starts and what it
    // counts.
    auto showSummary = [state, inValue, inNote, outValue, outNote, cashValue, cashNote,
                        monthLine](const QJsonObject &summary) {
        state->summary = summary;
        const int in = summary.value(QStringLiteral("today_in_piasters")).toInt();
        const int out = summary.value(QStringLiteral("today_out_piasters")).toInt();
        const int sales = summary.value(QStringLiteral("today_sales_piasters")).toInt();
        const int purchases = summary.value(QStringLiteral("today_purchases_piasters")).toInt();
        const int expenses = summary.value(QStringLiteral("today_expenses_piasters")).toInt();
        inValue->setText(moneyText(in) + currencyWord());
        inNote->setText(S("مبيعات ", "sales ") + moneyText(sales) + currencyWord());
        outValue->setText(moneyText(out) + currencyWord());
        outNote->setText(S("مشتريات ", "purchases ") + moneyText(purchases) + S(" · مصروفات ", " · expenses ")
                         + moneyText(expenses));
        const int cash = summary.value(QStringLiteral("cash_box_piasters")).toInt();
        cashValue->setText(moneyText(cash) + currencyWord());
        const bool hasOpening = summary.value(QStringLiteral("has_opening_cash")).toBool();
        cashNote->setText(
            (hasOpening ? S("رصيد أول المدة ", "opening cash ")
                              + moneyText(summary.value(
                                    QStringLiteral("opening_cash_piasters")).toInt())
                        : S("من أول سجل هنا، بلا رصيد أول المدة",
                            "since the first record here, with no opening cash"))
            + S(" · مبيعات البطاقات والفواتير غير المدفوعة داخلة",
                " · card sales and unpaid bills included"));
        const int monthIn = summary.value(QStringLiteral("month_in_piasters")).toInt();
        const int monthOut = summary.value(QStringLiteral("month_out_piasters")).toInt();
        const int cost = summary.value(QStringLiteral("today_cost_piasters")).toInt();
        const int unpriced = summary.value(QStringLiteral("today_unpriced_units")).toInt();
        QString monthText = S("هذا الشهر: دخل ", "This month: in ") + moneyText(monthIn)
                            + S(" ج.م · خرج ", " EGP · out ") + moneyText(monthOut) + currencyWord()
                            + S(" · تكلفة مبيعات اليوم ", " · today's cost of goods ")
                            + moneyText(cost) + currencyWord();
        if (unpriced > 0)
            monthText += S(" · ", " · ")
                         + (g_lang == Lang::Arabic
                                ? dawak::shared::arabicCount(unpriced, "وحدة واحدة بلا تكلفة مسجّلة",
                                                             "وحدتان بلا تكلفة مسجّلة",
                                                             "وحدات بلا تكلفة مسجّلة",
                                                             "وحدة بلا تكلفة مسجّلة")
                                : dawak::shared::englishCount(unpriced,
                                                              "unit with cost not recorded",
                                                              "units with cost not recorded"));
        monthLine->setText(monthText);
    };

    auto loadSummary = [dataDir, showSummary]() {
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("finance_summary"), QJsonObject(), &reply, &error)) {
            logBehindTheCounter("finance_summary failed", error);
            return;
        }
        showSummary(reply.value(QStringLiteral("summary")).toObject());
    };

    auto showExpense = [state, panel, panelTitle, day, amount, note, category, deleteButton,
                        panelNote, dataDir](const QJsonObject &expense, bool editing) {
        panel->setVisible(true);
        deleteButton->setVisible(editing);
        panelNote->clear();
        if (!editing || expense.isEmpty()) {
            state->expenseId.clear();
            panelTitle->setText(S("مصروف جديد", "New expense"));
            day->setText(QDate::currentDate().toString(Qt::ISODate));
            amount->clear();
            note->clear();
            category->setCurrentIndex(0);
            amount->setFocus();
            return;
        }
        state->expenseId = expense.value(QStringLiteral("expense_id")).toString();
        panelTitle->setText(S("تعديل مصروف", "Edit an expense"));
        day->setText(expense.value(QStringLiteral("spent_day")).toString());
        amount->setText(moneyText(expense.value(QStringLiteral("amount_piasters")).toInt()));
        note->setText(expense.value(QStringLiteral("note")).toString());
        const QString stored = expense.value(QStringLiteral("category")).toString();
        for (int index = 0; index < category->count(); ++index) {
            if (category->itemData(index).toString() == stored)
                category->setCurrentIndex(index);
        }
        Q_UNUSED(dataDir)
    };

    auto find = [results, emptyList, dataDir](const QString &text) {
        results->setRowCount(0);
        QJsonObject extra;
        extra.insert(QStringLiteral("limit"), 200);
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("expense_list"), extra, &reply, &error)) {
            logBehindTheCounter("expense_list failed", error);
            return;
        }
        const QString needle = text.trimmed();
        for (const QJsonValue &value : reply.value(QStringLiteral("expenses")).toArray()) {
            const QJsonObject expense = value.toObject();
            const QString stored = expense.value(QStringLiteral("note")).toString();
            if (!needle.isEmpty() && !stored.contains(needle, Qt::CaseInsensitive))
                continue;
            const int row = results->rowCount();
            results->insertRow(row);
            auto *dayItem = new QTableWidgetItem(
                ltrIsolate(expense.value(QStringLiteral("spent_day")).toString()));
            dayItem->setData(Qt::UserRole, expense);
            dayItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 0, dayItem);
            auto *categoryItem = new QTableWidgetItem(
                expenseCategoryText(expense.value(QStringLiteral("category")).toString()));
            categoryItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 1, categoryItem);
            auto *amountItem = new QTableWidgetItem(
                moneyText(expense.value(QStringLiteral("amount_piasters")).toInt()));
            amountItem->setTextAlignment(Qt::AlignCenter);
            results->setItem(row, 2, amountItem);
            results->setItem(row, 3, new QTableWidgetItem(isolateRuns(stored)));
        }
        emptyList->setVisible(results->rowCount() == 0);
    };

    QObject::connect(results, &QTableWidget::cellClicked, page,
                     [showExpense, results](int row, int) {
                         if (auto *item = results->item(row, 0))
                             showExpense(item->data(Qt::UserRole).toJsonObject(), true);
                     });

    auto *debounce = new QTimer(page);
    debounce->setSingleShot(true);
    debounce->setInterval(180);
    QObject::connect(debounce, &QTimer::timeout, page, [find, search]() { find(search->text()); });
    QObject::connect(search, &QLineEdit::textChanged, debounce, [debounce]() { debounce->start(); });

    QObject::connect(newButton, &QPushButton::clicked, page, [showExpense]() {
        showExpense(QJsonObject(), false);
    });

    QObject::connect(saveButton, &QPushButton::clicked, page,
                     [state, day, amount, note, category, panelNote, dataDir, find, search,
                      loadSummary, showExpense]() {
                         int piasters = 0;
                         if (!piastersFromText(amount->text(), &piasters) || piasters <= 0) {
                             panelNote->setText(S("المبلغ مبلغ بالجنيه، وأكبر من صفر.",
                                                  "The amount is an amount in pounds, and greater "
                                                  "than zero."));
                             return;
                         }
                         QJsonObject extra;
                         if (!state->expenseId.isEmpty())
                             extra.insert(QStringLiteral("expense_id"), state->expenseId);
                         extra.insert(QStringLiteral("spent_day"), day->text().trimmed());
                         extra.insert(QStringLiteral("category"), category->currentData().toString());
                         extra.insert(QStringLiteral("amount_piasters"), piasters);
                         extra.insert(QStringLiteral("note"), note->text().trimmed());
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("expense_save"), extra, &reply, &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("expense_save refused", reason + error);
                             panelNote->setText(
                                 reason.startsWith(QStringLiteral("expense-bad-day"))
                                     ? S("اليوم يُكتب كسنة-شهر-يوم، مثل 2026-12-17.",
                                         "The day is written year-month-day, as in 2026-12-17.")
                                     : S("لم يُحفظ المصروف. راجع الأرقام.",
                                         "The expense was not saved. Check the figures."));
                             return;
                         }
                         showExpense(QJsonObject(), false);
                         find(search->text());
                         loadSummary();
                     });

    QObject::connect(deleteButton, &QPushButton::clicked, page,
                     [state, dataDir, panelNote, find, search, loadSummary, showExpense]() {
                         if (state->expenseId.isEmpty())
                             return;
                         QJsonObject extra;
                         extra.insert(QStringLiteral("expense_id"), state->expenseId);
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("expense_delete"), extra, &reply,
                                          &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             logBehindTheCounter("expense_delete refused", error);
                             panelNote->setText(S("لم يُحذف المصروف.",
                                                  "The expense was not deleted."));
                             return;
                         }
                         showExpense(QJsonObject(), false);
                         find(search->text());
                         loadSummary();
                     });

    // What the drawer should hold tonight, read from the service rather than
    // worked out here: the figure starts either from the cash the shop typed in
    // Settings or from what it counted at the close before this one, and the
    // program says which in words under the number.
    auto showClose = [expectedLabel, expectedNote, takingsLine, counted, closeButton, countRow,
                      closeLine, closeDayLabel, closeRow, inCaption, outCaption,
                      cashCaption](const QJsonObject &reply) {
        const QJsonObject previewFigures = reply.value(QStringLiteral("preview")).toObject();
        const QJsonObject closed = reply.value(QStringLiteral("closed")).toObject();
        const QString day = previewFigures.value(QStringLiteral("day")).toString();
        if (!day.isEmpty())
            closeDayLabel->setText(day);
        // The three figures at the top are today's, live. Once the day is
        // closed they are no longer the figures the shop signed off - a sale
        // voided the next morning moves them - and a page that does not say so
        // lets an open day be read as the closed one. The caption carries it,
        // so the number itself is untouched.
        const QString closedMark =
            closed.isEmpty() ? QString() : S(" · أُغلق اليوم", " · day closed");
        if (inCaption)
            inCaption->setText(S("دخل اليوم", "Money in today") + closedMark);
        if (outCaption)
            outCaption->setText(S("خرج اليوم", "Money out today") + closedMark);
        if (cashCaption)
            cashCaption->setText(S("الداخل ناقص الخارج", "Money in less money out") + closedMark);
        const int expected = previewFigures.value(QStringLiteral("expected_cash_piasters")).toInt();
        // A day that has been closed was closed on a figure. This one is worked
        // out now, with the rules the program has today, and the two can differ
        // when the way a figure is counted changes between versions. Saying
        // which is which is the difference between a shop reading a change and
        // a shop reading a theft.
        const int signedExpected =
            closed.value(QStringLiteral("expected_cash_piasters")).toInt();
        const bool recomputedDiffers = !closed.isEmpty() && signedExpected != expected;
        expectedLabel->setText((recomputedDiffers
                                    ? S("المتوقع في الدرج (محسوب الآن): ",
                                        "Expected in the drawer (recomputed now): ")
                                    : S("المتوقع في الدرج: ", "Expected in the drawer: "))
                               + moneyText(expected) + currencyWord());
        const QJsonObject figures = previewFigures.value(QStringLiteral("figures")).toObject();
        const int cashToday = figures.value(QStringLiteral("today_cash_piasters")).toInt()
                              - figures.value(QStringLiteral("today_cash_refunded_piasters")).toInt();
        const int cardToday = previewFigures.value(QStringLiteral("day_card_piasters")).toInt();
        takingsLine->setText(S("نقد اليوم: %1 ج.م    ·    بطاقة: %2 ج.م    (البطاقة ليست في الدرج)",
                               "Cash today: %1 EGP    ·    Card: %2 EGP    (the card money is not "
                               "in the drawer)")
                                 .arg(moneyText(cashToday), moneyText(cardToday)));
        const QString startsFrom =
            previewFigures.value(QStringLiteral("starts_from")).toString();
        const QJsonObject previous = previewFigures.value(QStringLiteral("previous")).toObject();
        if (startsFrom == QLatin1String("previous-close")) {
            expectedNote->setText(
                S("يبدأ من %1 ج.م، وهو ما عُدّ عند إغلاق يوم %2، ويضاف إليه دخل اليوم ويُخصم "
                  "منه خرجه.",
                  "It starts from %1 EGP, what was counted when %2 was closed, and this day's "
                  "money in is added and its money out taken away.")
                    .arg(moneyText(previous.value(QStringLiteral("counted_cash_piasters")).toInt()))
                    .arg(previous.value(QStringLiteral("day")).toString()));
        } else if (startsFrom == QLatin1String("opening-cash")) {
            expectedNote->setText(
                S("يبدأ من %1 ج.م، وهو النقد الذي كتبته في الإعدادات قبل أول بيع، ويُحسب عليه كل "
                  "ما جرى في البرنامج حتى اليوم.",
                  "It starts from %1 EGP, the cash you wrote in Settings before the first sale, "
                  "and everything the program has recorded up to today is counted on it.")
                    .arg(moneyText(previewFigures.value(QStringLiteral("opening_cash_piasters"))
                                       .toInt())));
        } else {
            expectedNote->setText(
                S("لم تكتب النقد الذي كان في الدرج قبل البرنامج، فالحساب يبدأ من أول بيع سجّله "
                  "البرنامج. اكتبه في الإعدادات ليكون الرقم كاملًا.",
                  "The cash that was in the drawer before the program is not written in "
                  "Settings, so the figure starts from the first sale the program recorded. "
                  "Write it there and the number is whole."));
        }
        if (!closed.isEmpty()) {
            const int countedBefore =
                closed.value(QStringLiteral("counted_cash_piasters")).toInt();
            const int difference = closed.value(QStringLiteral("difference_piasters")).toInt();
            // The day is closed: the count and the button are both gone, because
            // a day is closed once and a button left there invites a second
            // press that would only be refused.
            countRow->setVisible(false);
            closeRow->setVisible(false);
            closeLine->setStyleSheet(
                QStringLiteral("color: %1; background: transparent;").arg(kMuted.name()));
            // The close is a record: its own date, its own expected figure, its
            // own count and its own difference, quoted as they were signed off.
            QString closedText =
                S("أُغلق يوم %1 على المتوقع %2 ج.م، والمعدود %3 ج.م، والفرق %4 ج.م.",
                  "The day %1 was closed on an expected %2 EGP, counted %3 EGP, a difference "
                  "of %4 EGP.")
                    .arg(closed.value(QStringLiteral("day")).toString(),
                         moneyText(signedExpected), moneyText(countedBefore),
                         signedMoneyText(difference));
            if (recomputedDiffers) {
                // The gap has two causes and the screen does not know which one
                // it is looking at: something recorded on this day after the
                // close, or a change in how the drawer is counted. Naming only
                // the second one told a shop that had sold after the close that
                // its money had not moved.
                closedText += QStringLiteral(" ")
                              + S("الرقم أعلاه محسوب الآن: الفرق بين الرقمين إما حركة "
                                  "سُجلت على هذا اليوم بعد إغلاقه، وإما تغيّر في طريقة حساب "
                                  "الدرج.",
                                  "The figure above is worked out now: the gap between the two "
                                  "is either something recorded on this day after the close, or "
                                  "a change in how the drawer is counted.");
            }
            setLeadText(closeLine, closedText);
        } else {
            countRow->setVisible(true);
            closeRow->setVisible(true);
            closeLine->clear();
        }
    };

    auto loadClose = [dataDir, showClose, closeList, counted]() {
        Q_UNUSED(counted)
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("day_close_preview"), QJsonObject(), &reply,
                         &error)) {
            logBehindTheCounter("day_close_preview failed", error);
            return;
        }
        showClose(reply);
        QJsonObject listReply;
        if (!serviceCall(dataDir, QStringLiteral("day_close_list"), QJsonObject(), &listReply,
                         &error)) {
            logBehindTheCounter("day_close_list failed", error);
            return;
        }
        QStringList lines;
        for (const QJsonValue &value : listReply.value(QStringLiteral("closures")).toArray()) {
            const QJsonObject closure = value.toObject();
            lines << S("%1: المتوقع %2، المعدود %3، الفرق %4",
                       "%1: expected %2, counted %3, difference %4")
                         .arg(closure.value(QStringLiteral("day")).toString(),
                              moneyText(closure.value(QStringLiteral("expected_cash_piasters"))
                                            .toInt()),
                              moneyText(closure.value(QStringLiteral("counted_cash_piasters"))
                                            .toInt()),
                              signedMoneyText(closure.value(QStringLiteral("difference_piasters"))
                                                  .toInt()));
        }
        closeList->setText(lines.isEmpty()
                               ? S("لم يُغلق يوم بعد.", "No day has been closed yet.")
                               : lines.join(QStringLiteral("\n")));
    };

    QObject::connect(closeButton, &QPushButton::clicked, page,
                     [dataDir, counted, closeNoteField, closeLine, loadClose, loadSummary]() {
                         int piasters = 0;
                         if (counted->text().trimmed().isEmpty()) {
                             // An empty box is not a count of zero, and telling him
                             // the amount cannot be negative sends him looking for a
                             // minus sign that is not there.
                             closeLine->setStyleSheet(QStringLiteral(
                                 "color: #B4232F; background: transparent;"));
                             setLeadText(closeLine,
                                         S("اكتب المبلغ الموجود في الدرج فعلًا، ثم أغلق اليوم.",
                                           "Type what is actually in the drawer, then close the "
                                           "day."));
                             return;
                         }
                         if (!piastersFromText(counted->text(), &piasters) || piasters < 0) {
                             closeLine->setStyleSheet(QStringLiteral(
                                 "color: #B4232F; background: transparent;"));
                             setLeadText(closeLine,
                                         S("المعدود مبلغ بالجنيه، ولا يكون سالبًا.",
                                           "The counted amount is an amount in pounds, and not "
                                           "negative."));
                             return;
                         }
                         QJsonObject extra;
                         extra.insert(QStringLiteral("counted_cash_piasters"), piasters);
                         extra.insert(QStringLiteral("note"), closeNoteField->text().trimmed());
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("day_close_save"), extra,
                                          &reply, &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             QString said = S("لم يُغلق اليوم: ", "The day was not closed: ");
                             if (reason == QLatin1String("day-already-closed"))
                                 said += S("هذا اليوم مُغلق بالفعل.", "this day is already closed.");
                             else if (reason == QLatin1String("bad-counted-cash"))
                                 said += S("المبلغ غير مقبول.", "that amount is not accepted.");
                             else if (reason == QLatin1String("day-not-yet"))
                                 said += S("هذا اليوم لم يأتِ بعد.", "that day has not happened yet.");
                             else
                                 said += reason.isEmpty() ? error : reason;
                             closeLine->setStyleSheet(QStringLiteral(
                                 "color: #B4232F; background: transparent;"));
                             setLeadText(closeLine, said);
                             return;
                         }
                         closeNoteField->clear();
                         counted->clear();
                         loadClose();
                         loadSummary();
                     });

    showExpense(QJsonObject(), false);
    panel->setVisible(false);
    find(QString());
    loadSummary();
    loadClose();
    return page;
}

// ---- The reports page ----------------------------------------------------
//
// A report is a question about the shop's own records, answered in rows and
// printed on the same paper the slip uses. Every figure in it comes from the
// service's reports_bundle: the page adds a currency to a number and nothing
// else, so what is printed and what is on the screen cannot drift apart.
//
// A report that has nothing to show says so in a sentence rather than in a row
// of zeroes, and a figure the records cannot give - what an unpriced batch cost
// - is said in words, because a zero in that column reads as free stock.

struct ReportView
{
    QString key;
    QString title;
    QString window;
    QString headline;
    QStringList columns;
    QVector<QStringList> rows;
    QStringList notes;
    QString emptyText;
};

QString reportTitle(const QString &key)
{
    if (key == QLatin1String("sales_by_day"))
        return S("المبيعات باليوم", "Sales by day");
    if (key == QLatin1String("sales_by_week"))
        return S("المبيعات بالأسبوع", "Sales by week");
    if (key == QLatin1String("sales_by_month"))
        return S("المبيعات بالشهر", "Sales by month");
    if (key == QLatin1String("top_by_quantity"))
        return S("الأكثر بيعًا بالكمية", "Best sellers by quantity");
    if (key == QLatin1String("top_by_value"))
        return S("الأكثر بيعًا بالقيمة", "Best sellers by value");
    if (key == QLatin1String("sales_by_customer"))
        return S("المبيعات بالعميل", "Sales by customer");
    if (key == QLatin1String("stock_value"))
        return S("قيمة المخزون بالتكلفة", "Stock value at cost");
    if (key == QLatin1String("expiry"))
        return S("الصلاحية", "Expiry");
    if (key == QLatin1String("no_sale_90"))
        return S("بلا بيع 90 يومًا", "No sale in 90 days");
    if (key == QLatin1String("purchases_by_supplier"))
        return S("المشتريات من الموردين", "Purchases by supplier");
    return QString();
}

// A window said in words, so a printout found in a drawer in March still says
// which thirty days it covers.
QString reportWindow(const QJsonObject &section)
{
    const QString from = section.value(QStringLiteral("from")).toString();
    const QString to = section.value(QStringLiteral("to")).toString();
    if (from.isEmpty() || to.isEmpty())
        return QString();
    return S("من ", "From ") + ltrIsolate(from) + S(" إلى ", " to ") + ltrIsolate(to);
}

QString medicineName(const QJsonObject &row)
{
    const QString arabicName = row.value(QStringLiteral("name_ar")).toString();
    const QString englishName = row.value(QStringLiteral("name_en")).toString();
    if (g_lang == Lang::Arabic)
        return arabicName.isEmpty() ? englishName : arabicName;
    return englishName.isEmpty() ? arabicName : englishName;
}

ReportView reportView(const QString &key, const QJsonObject &bundle)
{
    ReportView view;
    view.key = key;
    view.title = reportTitle(key);
    auto money = [](int piasters) { return moneyText(piasters); };

    if (key == QLatin1String("sales_by_day") || key == QLatin1String("sales_by_week")
        || key == QLatin1String("sales_by_month")) {
        const QJsonObject section = bundle.value(key).toObject();
        view.window = reportWindow(section);
        if (key == QLatin1String("sales_by_day"))
            view.columns << S("اليوم", "Day");
        else if (key == QLatin1String("sales_by_week"))
            view.columns << S("الأسبوع من", "Week of");
        else
            view.columns << S("الشهر", "Month");
        view.columns << S("البيع", "Sales") << S("ملغي", "Voids") << S("مرتجع", "Returns")
                     << S("الصافي", "Net");
        const QJsonArray rows = section.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            view.rows.append({row.value(QStringLiteral("label")).toString(),
                              money(row.value(QStringLiteral("sales_piasters")).toInt()),
                              money(row.value(QStringLiteral("voids_piasters")).toInt()),
                              money(row.value(QStringLiteral("returns_piasters")).toInt()),
                              money(row.value(QStringLiteral("net_piasters")).toInt())});
        }
        view.notes << S("الصافي = البيع ناقص الملغي والمرتجع. الأيام التي لم يُبع فيها شيء ليست في القائمة.",
                        "Net is the sales less the voids and the returns. Days with no sale are "
                        "not listed.");
        if (key == QLatin1String("sales_by_week"))
            view.notes << S("الأسبوع الحالي لم ينتهِ بعد: فيه ما بيع حتى اليوم فقط.",
                            "The current week is not over: its row holds only what was sold up "
                            "to today.");
        if (key == QLatin1String("sales_by_month"))
            view.notes << S("الشهر الحالي لم ينتهِ بعد: فيه ما بيع حتى اليوم فقط.",
                            "The current month is not over: its row holds only what was sold up "
                            "to today.");
        view.notes << S("إجمالي الصافي: ", "Net over the whole window: ")
                          + money(section.value(QStringLiteral("net_piasters")).toInt())
                          + currencyWord();
        view.emptyText = S("لا توجد مبيعات في هذه الفترة.", "There are no sales in this window.");
        return view;
    }

    if (key == QLatin1String("top_by_quantity") || key == QLatin1String("top_by_value")) {
        const QJsonObject section = bundle.value(key).toObject();
        view.window = reportWindow(section);
        if (key == QLatin1String("top_by_quantity")) {
            view.columns << S("الدواء", "Medicine") << S("الكمية", "Units")
                         << S("القيمة", "Value");
        } else {
            view.columns << S("الدواء", "Medicine") << S("القيمة", "Value")
                         << S("الكمية", "Units");
        }
        const QJsonArray rows = section.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            const QString units = QString::number(row.value(QStringLiteral("quantity")).toInt());
            const QString worth = money(row.value(QStringLiteral("value_piasters")).toInt());
            if (key == QLatin1String("top_by_quantity"))
                view.rows.append({medicineName(row), units, worth});
            else
                view.rows.append({medicineName(row), worth, units});
        }
        view.notes << S("الكمية والقيمة بعد استبعاد الفواتير الملغاة والمرتجعات.",
                        "Units and value leave out voided sales and returned units.");
        view.emptyText = S("لا توجد مبيعات في هذه الفترة.",
                           "There are no sales in this window.");
        return view;
    }

    if (key == QLatin1String("sales_by_customer")) {
        const QJsonObject section = bundle.value(key).toObject();
        view.columns << S("العميل", "Customer") << S("الهاتف", "Phone") << S("الفواتير", "Sales")
                     << S("الإجمالي", "Total");
        const QJsonArray rows = section.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            QString name = row.value(QStringLiteral("name")).toString();
            if (name.isEmpty())
                name = S("بلا اسم", "No name");
            const QString phone = row.value(QStringLiteral("phone")).toString();
            view.rows.append({name, phone.isEmpty() ? S("—", "—") : phone,
                              QString::number(row.value(QStringLiteral("sale_count")).toInt()),
                              money(row.value(QStringLiteral("total_piasters")).toInt())});
        }
        const int walkInSales = section.value(QStringLiteral("walk_in_sales")).toInt();
        view.notes << S("من أول فاتورة في قاعدة البيانات، بلا الفواتير الملغاة.",
                        "From the first sale in the database, without the voided ones.");
        if (walkInSales > 0)
            view.notes << (g_lang == Lang::Arabic
                               ? dawak::shared::arabicCount(walkInSales, "فاتورة واحدة",
                                                            "فاتورتان", "فواتير", "فاتورة")
                               : dawak::shared::englishCount(walkInSales, "sale", "sales"))
                              + S(" بلا اسم عميل بإجمالي ", " with no customer name, totalling ")
                              + money(section.value(QStringLiteral("walk_in_piasters")).toInt())
                              + currencyWord();
        view.emptyText = S("لا توجد مبيعات بعد.", "There are no sales yet.");
        return view;
    }

    if (key == QLatin1String("stock_value")) {
        const QJsonObject section = bundle.value(QStringLiteral("stock_value")).toObject();
        const int units = section.value(QStringLiteral("units")).toInt();
        const int atCost = section.value(QStringLiteral("at_cost_piasters")).toInt();
        const int unpricedUnits = section.value(QStringLiteral("unpriced_units")).toInt();
        const int unpricedLots = section.value(QStringLiteral("unpriced_lots")).toInt();
        if (units > 0 && unpricedUnits < units)
            view.headline = S("القيمة بالتكلفة: ", "Value at cost: ") + money(atCost)
                            + currencyWord();
        view.columns << S("الوحدات على الرف", "Units on the shelf")
                     << S("قيمتها بالتكلفة", "Their value at cost");
        if (units > 0)
            view.rows.append({QString::number(units),
                              unpricedUnits < units ? money(atCost) : S("غير معروفة", "not known")});
        view.notes << S("القيمة بالتكلفة مجموع سعر كل دفعة مضروبًا في ما بقي منها.",
                        "The value at cost is each batch's own price times what is left of it.");
        if (unpricedUnits > 0 && unpricedUnits < units) {
            const int pricedUnits = units - unpricedUnits;
            view.notes << S("الرقم يخص ", "The figure covers the ")
                              + QString::number(pricedUnits)
                              + S(" وحدة وصلت بسعر، من ", " units that arrived with a price, out of ")
                              + QString::number(units) + S(" وحدة على الرف.", " units on the shelf.");
        }
        if (unpricedUnits > 0) {
            const QString unitsText =
                g_lang == Lang::Arabic
                    ? dawak::shared::arabicCount(unpricedUnits, "وحدة واحدة بلا تكلفة مسجّلة",
                                                 "وحدتان بلا تكلفة مسجّلة",
                                                 "وحدات بلا تكلفة مسجّلة", "وحدة بلا تكلفة مسجّلة")
                    : dawak::shared::englishCount(unpricedUnits, "unit with cost not recorded",
                                                  "units with cost not recorded");
            view.notes << unitsText + S(" في ", " in ") + QString::number(unpricedLots)
                              + S(" دفعة، لأنها وصلت بلا سعر: لا تُحسب صفرًا ولا تُحسب مجانًا.",
                                  " batches, because they arrived without a price: they are not "
                                  "counted as zero and not counted as free.");
        }
        if (units == 0) {
            view.notes << S("لا يوجد رصيد على الرف بعد. الرصيد يبدأ باستلام فاتورة شراء.",
                            "There is no stock on the shelf yet. Stock starts with a received "
                            "purchase.");
            view.emptyText = S("لا يوجد رصيد على الرف بعد.",
                               "There is no stock on the shelf yet.");
        }
        return view;
    }

    if (key == QLatin1String("expiry")) {
        const QJsonObject section = bundle.value(QStringLiteral("expiry")).toObject();
        view.columns << S("الصلاحية", "Expiry") << S("الأيام", "Days")
                     << S("الدواء", "Medicine") << S("الدفعة", "Batch") << S("الوحدات", "Units");
        const QJsonArray lots = section.value(QStringLiteral("lots")).toArray();
        for (const QJsonValue &value : lots) {
            const QJsonObject row = value.toObject();
            QString batch = row.value(QStringLiteral("batch")).toString();
            if (batch.isEmpty())
                batch = S("بلا رقم", "No batch");
            view.rows.append({row.value(QStringLiteral("expiry")).toString(),
                              QString::number(row.value(QStringLiteral("days_left")).toInt()),
                              medicineName(row), batch,
                              QString::number(row.value(QStringLiteral("quantity")).toInt())});
        }
        const QJsonArray buckets = section.value(QStringLiteral("buckets")).toArray();
        for (const QJsonValue &value : buckets) {
            const QJsonObject bucket = value.toObject();
            const int days = bucket.value(QStringLiteral("days")).toInt();
            const int units = bucket.value(QStringLiteral("units")).toInt();
            const int unpriced = bucket.value(QStringLiteral("unpriced_units")).toInt();
            QString line = S("خلال ", "Within ") + QString::number(days) + S(" يومًا: ", " days: ")
                           + QString::number(units) + S(" وحدة في ", " units in ")
                           + QString::number(bucket.value(QStringLiteral("lots")).toInt())
                           + S(" دفعة", " batches");
            if (units > 0)
                line += S("، بقيمة ", ", worth ")
                        + money(bucket.value(QStringLiteral("value_piasters")).toInt())
                        + currencyWord();
            if (unpriced > 0)
                line += S("، منها ", ", of which ") + QString::number(unpriced)
                        + S(" وحدة بلا تكلفة مسجّلة", " units with cost not recorded");
            view.notes << line;
        }
        const QJsonObject expired = section.value(QStringLiteral("expired")).toObject();
        if (expired.value(QStringLiteral("units")).toInt() > 0)
            view.notes << S("منتهي الصلاحية بالفعل: ", "Already past their date: ")
                              + QString::number(expired.value(QStringLiteral("units")).toInt())
                              + S(" وحدة في ", " units in ")
                              + QString::number(expired.value(QStringLiteral("lots")).toInt())
                              + S(" دفعة", " batches");
        view.notes << S("القائمة تعرض أقرب 40 دفعة تنتهي خلال 90 يومًا.",
                        "The list shows the 40 batches that expire soonest within 90 days.");
        view.emptyText = S("لا توجد دفعات تنتهي خلال 90 يومًا.",
                           "No batch expires within 90 days.");
        return view;
    }

    if (key == QLatin1String("no_sale_90")) {
        const QJsonObject section = bundle.value(key).toObject();
        view.window = reportWindow(section);
        view.columns << S("الدواء", "Medicine") << S("الوحدات على الرف", "Units on hand")
                     << S("آخر بيع", "Last sale");
        const QJsonArray rows = section.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            QString last = row.value(QStringLiteral("last_sale")).toString();
            if (last.isEmpty())
                last = S("لم يُبع قط", "never sold");
            view.rows.append({medicineName(row),
                              QString::number(row.value(QStringLiteral("units_on_hand")).toInt()),
                              last});
        }
        const int count = section.value(QStringLiteral("count")).toInt();
        if (count > view.rows.size())
            view.notes << S("و", "and ") + QString::number(count - view.rows.size())
                              + S(" دواء آخر في القائمة.", " more medicines on the list.");
        view.notes << S("الأدوية التي لها رصيد أو سبق بيعها ولم تُبع خلال 90 يومًا. أدوية الكتالوج "
                        "التي لم تُبع ولم يُستلم منها شيء ليست هنا.",
                        "Medicines with stock on hand or sold before, and no sale in 90 days. "
                        "Catalogue records never sold and never stocked are not listed.");
        view.emptyText = S("كل دواء له رصيد أو سبق بيعها تحرّك خلال 90 يومًا.",
                           "Every medicine with stock or a past sale has moved in the last 90 "
                           "days.");
        return view;
    }

    if (key == QLatin1String("purchases_by_supplier")) {
        const QJsonObject section = bundle.value(key).toObject();
        view.columns << S("المورد", "Supplier") << S("الفواتير", "Orders") << S("الإجمالي", "Total")
                     << S("آخر استلام", "Last received");
        const QJsonArray rows = section.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            QString name = row.value(QStringLiteral("name")).toString();
            if (name.isEmpty())
                name = S("مورد محذوف", "A removed supplier");
            QString last = row.value(QStringLiteral("last_received")).toString();
            if (last.size() >= 10)
                last = last.left(10);
            view.rows.append({name,
                              QString::number(row.value(QStringLiteral("order_count")).toInt()),
                              money(row.value(QStringLiteral("total_piasters")).toInt()),
                              last.isEmpty() ? S("—", "—") : last});
        }
        view.headline = S("إجمالي المشتريات: ", "Purchases in total: ")
                        + money(section.value(QStringLiteral("total_piasters")).toInt())
                        + currencyWord();
        const int drafts = section.value(QStringLiteral("draft_count")).toInt();
        if (drafts > 0)
            view.notes << (g_lang == Lang::Arabic
                               ? dawak::shared::arabicCount(drafts, "فاتورة واحدة ما زالت مسودة",
                                                            "فاتورتان ما زالتا مسودة",
                                                            "فواتير ما زالت مسودة",
                                                            "فاتورة ما زالت مسودة")
                               : dawak::shared::englishCount(drafts, "order is still a draft",
                                                             "orders are still drafts"))
                              + S("، ولا تُحسب هنا: لا تصير مالًا ولا مخزونًا قبل الاستلام.",
                                  ", and are not counted here: they become neither money nor "
                                  "stock before they are received.");
        view.notes << S("الفواتير المستلمة فقط، من أول فاتورة في قاعدة البيانات.",
                        "Received orders only, from the first purchase in the database.");
        view.emptyText = S("لم تُستلم أي فاتورة شراء بعد.",
                           "No purchase order has been received yet.");
        return view;
    }
    return view;
}

// The report on paper: the same rows the page shows, laid out for the till's
// own roll rather than for a sheet. The label column takes what the figures
// leave, and the figure columns are measured from their own contents, so a
// seven-figure day still fits on 58 mm.
int drawReport(QPainter &painter, int width, const ReportView &view, const QFont &baseFont)
{
    painter.setRenderHint(QPainter::Antialiasing, true);
    const bool arabic = (g_lang == Lang::Arabic);
    const QColor ink(QStringLiteral("#0B1F1C"));
    const QColor muted(QStringLiteral("#6B7280"));
    const QColor rule(QStringLiteral("#E9ECEC"));
    const QString latin = latinFamilyName();

    QFont titleFont = baseFont;
    titleFont.setPixelSize(22);
    titleFont.setBold(true);
    QFont headFont = baseFont;
    headFont.setPixelSize(14);
    QFont cellFont = baseFont;
    cellFont.setPixelSize(14);
    QFont smallFont = baseFont;
    smallFont.setPixelSize(11);
    QFont numberFont = cellFont;
    QFont numberSmall = smallFont;
    if (!latin.isEmpty()) {
        numberFont.setFamily(latin);
        numberSmall.setFamily(latin);
    }

    int y = 0;
    auto centred = [&](const QString &text, const QFont &font, const QColor &colour) {
        painter.setFont(font);
        const int lineHeight = lineBox(font) + 4;
        painter.setPen(colour);
        painter.drawText(QRect(0, y, width, lineHeight), Qt::AlignHCenter | Qt::AlignVCenter, text);
        y += lineHeight;
    };
    auto ruleLine = [&]() {
        painter.setPen(QPen(rule, 2));
        painter.drawLine(0, y, width, y);
        painter.setPen(ink);
        y += 8;
    };

    centred(g_shop.name, titleFont, ink);
    centred(view.title, headFont, ink);
    if (!view.window.isEmpty())
        centred(view.window, smallFont, muted);
    y += 2;
    ruleLine();
    if (!view.headline.isEmpty()) {
        QFont headline = baseFont;
        headline.setPixelSize(26);
        headline.setBold(true);
        centred(view.headline, headline, ink);
        y += 2;
    }

    // The figure columns, measured from what is actually drawn in them: the
    // widest of the caption and of every cell, plus a little air. The label
    // column takes what is left, so a name is elided only when the figures
    // really do need the room.
    const int columnCount = view.columns.size();
    QVector<int> widths(columnCount, 0);
    auto measure = [&](const QFont &labelFont, const QFont &figureFont) {
        for (int column = 1; column < columnCount; ++column) {
            QFontMetrics captionMetrics(labelFont);
            QFontMetrics figureMetrics(figureFont);
            int widest = captionMetrics.horizontalAdvance(view.columns.at(column));
            for (const QStringList &row : view.rows) {
                if (column < row.size())
                    widest = qMax(widest, figureMetrics.horizontalAdvance(row.at(column)));
            }
            widths[column] = widest + 12;
        }
    };
    measure(smallFont, numberFont);
    int figures = 0;
    for (int column = 1; column < columnCount; ++column)
        figures += widths.at(column);
    if (width - figures < 130) {
        // A report with five columns on 58 mm paper: the figures go down a size
        // rather than the names being cut to three letters.
        cellFont.setPixelSize(11);
        numberFont.setPixelSize(11);
        smallFont.setPixelSize(9);
        numberSmall.setPixelSize(9);
        measure(smallFont, numberFont);
        figures = 0;
        for (int column = 1; column < columnCount; ++column)
            figures += widths.at(column);
    }
    const int labelWidth = qMax(40, width - figures);

    // One row: the label on the reading edge, the figures each in its own
    // column. In English the columns run left to right from the label; in
    // Arabic they run right to left from it, so a column of figures sits under
    // its own caption on either side.
    auto tableRow = [&](const QStringList &cells, const QFont &labelFont, const QColor &labelColour,
                        const QFont &figureFont, const QColor &figureColour, int height) {
        // The name wraps on the paper rather than being cut, the way it does on
        // the slip: a report that reads "5-FLUOROURACIL-EBEWE 250MG..." is a
        // report the pharmacist cannot check against the box. It goes through
        // the same run isolation the slip uses, so a strength written in Latin
        // keeps its own order inside an Arabic name - without it "1 2 3" prints
        // as "3 2 1".
        const QString raw = cells.isEmpty() ? QString() : cells.first();
        bool latinOnly = !raw.isEmpty();
        for (const QChar ch : raw) {
            if (ch.unicode() >= 0x0590) {
                latinOnly = false;
                break;
            }
        }
        const int labelFlags = int(((arabic ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignAbsolute
                                    | Qt::AlignVCenter | Qt::TextWordWrap));
        const QString shown = latinOnly
                                  ? QFontMetrics(labelFont).elidedText(raw, Qt::ElideRight,
                                                                       width - figures - 6)
                                  : isolateRuns(raw);
        const int labelHeight =
            QFontMetrics(labelFont).boundingRect(QRect(0, 0, labelWidth - 6, 10000), labelFlags,
                                                 shown)
                .height();
        const int rowHeight = qMax(height, labelHeight + 4);

        painter.save();
        if (latinOnly)
            painter.setLayoutDirection(Qt::LeftToRight);
        painter.setFont(labelFont);
        painter.setPen(labelColour);
        painter.drawText(QRect(arabic ? width - labelWidth : 0, y, labelWidth - 6, rowHeight),
                         labelFlags, shown);
        painter.restore();

        painter.setFont(figureFont);
        painter.setPen(figureColour);
        int offset = 0;
        for (int column = 1; column < cells.size() && column < columnCount; ++column) {
            const int columnWidth = widths.at(column);
            const int left = arabic ? width - labelWidth - offset - columnWidth
                                    : labelWidth + offset;
            painter.drawText(QRect(left, y, columnWidth - 6, rowHeight),
                             Qt::AlignRight | Qt::AlignAbsolute | Qt::AlignVCenter,
                             ltrIsolate(cells.at(column)));
            offset += columnWidth;
        }
        y += rowHeight;
    };

    if (columnCount > 0) {
        tableRow(view.columns, smallFont, muted, numberSmall, muted, lineBox(smallFont) + 6);
        ruleLine();
        for (const QStringList &row : view.rows)
            tableRow(row, cellFont, ink, numberFont, ink, lineBox(cellFont) + 6);
        ruleLine();
    }

    for (const QString &note : view.notes) {
        painter.setFont(smallFont);
        painter.setPen(muted);
        const QFontMetrics metrics(smallFont);
        const QRect box = metrics.boundingRect(QRect(0, 0, width, 4000),
                                               Qt::TextWordWrap | Qt::AlignLeft, note);
        painter.drawText(QRect(0, y, width, box.height()), Qt::TextWordWrap | Qt::AlignLeft,
                         note);
        y += box.height() + 4;
    }
    if (view.rows.isEmpty() && !view.emptyText.isEmpty()) {
        painter.setFont(cellFont);
        painter.setPen(muted);
        painter.drawText(QRect(0, y, width, lineBox(cellFont) + 8),
                         Qt::AlignHCenter | Qt::AlignVCenter, view.emptyText);
        y += lineBox(cellFont) + 8;
    }
    y += 6;
    return y;
}

bool writeReportPdf(const QString &path, const ReportView &view, const QFont &baseFont,
                    QString *error)
{
    const int dpi = 300;
    const double widthMm = double(designPaperMm(g_receiptDesign));
    const double marginMm = 6.0;
    const int widthPx = int(widthMm / 25.4 * dpi);

    QImage probe(widthPx, 200, QImage::Format_ARGB32_Premultiplied);
    probe.fill(Qt::white);
    QPainter probePainter(&probe);
    const int contentHeight = drawReport(probePainter, widthPx, view, baseFont);
    probePainter.end();

    double heightMm = contentHeight / double(dpi) * 25.4 + 2 * marginMm + 4.0;
    heightMm = qMax(heightMm, 45.0);

    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QSizeF(widthMm, heightMm), QPageSize::Millimeter));
    writer.setResolution(dpi);
    writer.setPageMargins(QMarginsF(marginMm, marginMm, marginMm, marginMm), QPageLayout::Millimeter);
    QPainter painter(&writer);
    if (!painter.isActive()) {
        *error = QStringLiteral("the PDF could not be started");
        return false;
    }
    drawReport(painter, writer.width(), view, baseFont);
    painter.end();
    return true;
}

QWidget *buildReports(const QFont &heading, const QFont &body, const QFont &small,
                      const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    auto *page = new QWidget;
    auto *layout = new QHBoxLayout;
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    page->setLayout(layout);

    // The list of reports, on the reading side of the page.
    auto *listCard = new QWidget;
    styleBox(listCard, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 10px;")
                           .arg(kPanel.name(), kRule.name()));
    listCard->setFixedWidth(230);
    auto *listLayout = new QVBoxLayout;
    listLayout->setContentsMargins(8, 8, 8, 8);
    listLayout->setSpacing(2);
    listCard->setLayout(listLayout);
    layout->addWidget(listCard, 0);

    // The report itself.
    auto *sheet = new QWidget;
    styleBox(sheet, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 10px;")
                        .arg(kPanel.name(), kRule.name()));
    auto *sheetLayout = new QVBoxLayout;
    sheetLayout->setContentsMargins(14, 12, 14, 12);
    sheetLayout->setSpacing(6);
    sheet->setLayout(sheetLayout);
    layout->addWidget(sheet, 1);

    auto *titleLabel = new QLabel;
    titleLabel->setFont(heading);
    titleLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                  .arg(kInk.name()));
    sheetLayout->addWidget(titleLabel);
    auto *windowLabel = makeLabel(QString(), small, kMuted);
    sheetLayout->addWidget(windowLabel);
    auto *headlineLabel = new QLabel;
    QFont headlineFont = heading;
    headlineFont.setPixelSize(24);
    headlineLabel->setFont(headlineFont);
    headlineLabel->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                                     .arg(kInk.name()));
    sheetLayout->addWidget(headlineLabel);

    auto *table = new QTableWidget(0, 1);
    table->setFont(body);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(30);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->setStyleSheet(tableCss());
    sheetLayout->addWidget(table, 1);

    auto *notesLabel = makeLabel(QString(), small, kMuted);
    notesLabel->setWordWrap(true);
    sheetLayout->addWidget(notesLabel);

    auto *footer = new QHBoxLayout;
    footer->setSpacing(8);
    auto *printButton = new QPushButton(S("اطبع التقرير", "Print the report"));
    printButton->setFont(body);
    printButton->setCursor(Qt::PointingHandCursor);
    printButton->setMinimumHeight(32);
    printButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    footer->addWidget(printButton, 0);
    auto *statusLabel = makeLabel(QString(), small, kMuted);
    footer->addWidget(statusLabel, 1);
    sheetLayout->addLayout(footer);

    struct ReportsState
    {
        QJsonObject bundle;
        QString key;
        ReportView view;
        // Whether the last read of the reports worked. A page that failed to
        // read and draws zeros is a page that says the shop sold nothing today.
        bool loaded = false;
        QString failure;
        // When the figures on the page were read. A page that keeps showing a
        // read it could not refresh has to say how old it is, or an old figure
        // looks like a live one.
        QString readAt;
    };
    auto *state = new ReportsState;
    state->key = QStringLiteral("sales_by_day");

    auto load = [dataDir, state]() {
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("reports_bundle"), QJsonObject(), &reply, &error)) {
            logBehindTheCounter("reports_bundle failed", error);
            state->loaded = false;
            state->failure = error;
            return false;
        }
        if (reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            logBehindTheCounter("reports_bundle refused",
                                reply.value(QStringLiteral("reason")).toString());
            state->loaded = false;
            state->failure = serviceFailureText(
                reply.value(QStringLiteral("reason")).toString());
            return false;
        }
        state->bundle = reply.value(QStringLiteral("reports")).toObject();
        state->loaded = true;
        state->failure.clear();
        state->readAt = QTime::currentTime().toString(QStringLiteral("HH:mm"));
        return true;
    };

    auto render = [state, titleLabel, windowLabel, headlineLabel, table, notesLabel,
                   printButton, statusLabel, body, small]() {
        state->view = reportView(state->key, state->bundle);
        const ReportView &view = state->view;
        // A report that could not be read says so, in words, and prints nothing.
        // Zero rows and zero totals are what a shop with no sales looks like,
        // and the two must not be the same picture.
        if (!state->loaded) {
            titleLabel->setText(view.title);
            windowLabel->clear();
            headlineLabel->clear();
            headlineLabel->setVisible(false);
            table->clear();
            table->setRowCount(0);
            table->setColumnCount(0);
            table->setVisible(false);
            notesLabel->setText(S("تعذّرت قراءة التقارير: ", "The reports could not be read: ")
                                + (state->failure.isEmpty()
                                       ? S("البرنامج لم يجب.", "the program did not answer.")
                                       : state->failure));
            printButton->setEnabled(false);
            statusLabel->clear();
            return;
        }
        titleLabel->setText(view.title);
        windowLabel->setText(view.window);
        headlineLabel->setText(view.headline);
        headlineLabel->setVisible(!view.headline.isEmpty());
        table->clear();
        table->setRowCount(0);
        table->setColumnCount(view.columns.size());
        if (!view.columns.isEmpty()) {
            table->setHorizontalHeaderLabels(view.columns);
            // The first column's cells are words on the reading edge, so its
            // heading goes there too. Centred, it pointed at the middle of a
            // column of names, which is the same fault the lists had.
            alignNameHeading(table, 0);
            for (int column = 0; column < view.columns.size(); ++column)
                table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
        }
        table->setRowCount(view.rows.size());
        for (int row = 0; row < view.rows.size(); ++row) {
            const QStringList &cells = view.rows.at(row);
            for (int column = 0; column < cells.size(); ++column) {
                auto *item = new QTableWidgetItem(cells.at(column));
                item->setFont(body);
                if (column > 0)
                    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                table->setItem(row, column, item);
            }
        }
        table->setVisible(!view.columns.isEmpty());
        notesLabel->setText(view.notes.join(QStringLiteral("\n")));
        printButton->setEnabled(true);
        statusLabel->setText(state->readAt.isEmpty()
                                 ? QString()
                                 : S("قُرئت في %1", "read at %1").arg(state->readAt));
        Q_UNUSED(small)
    };

    // The ten reports, each a row in the list. The first is selected, because a
    // page that opens on nothing makes the pharmacist press something to find
    // out whether it works.
    const QStringList keys = {QStringLiteral("sales_by_day"), QStringLiteral("sales_by_week"),
                              QStringLiteral("sales_by_month"), QStringLiteral("top_by_quantity"),
                              QStringLiteral("top_by_value"), QStringLiteral("sales_by_customer"),
                              QStringLiteral("stock_value"), QStringLiteral("expiry"),
                              QStringLiteral("no_sale_90"),
                              QStringLiteral("purchases_by_supplier")};
    QVector<QPushButton *> buttons;
    for (const QString &key : keys) {
        auto *button = new QPushButton(reportTitle(key));
        button->setFont(body);
        button->setCursor(Qt::PointingHandCursor);
        button->setCheckable(true);
        button->setFlat(true);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setMinimumHeight(32);
        // The name sits on the reading edge, the way the sidebar's own rows do,
        // and the chosen report is the lime pill the sidebar uses for the page
        // it is on.
        button->setStyleSheet(
            QStringLiteral("QPushButton { color: %1; background: transparent; border: none;"
                           " border-radius: 8px; padding: 6px 10px; text-align: %2; }"
                           "QPushButton:hover { background: %3; }"
                           "QPushButton:checked { background: %4; color: %5; font-weight: bold; }")
                .arg(kMuted.name(),
                     g_lang == Lang::Arabic ? QStringLiteral("right") : QStringLiteral("left"),
                     kPaper.name(), kPrimary.name(), kOnPrimary.name()));
        listLayout->addWidget(button);
        buttons.append(button);
    }
    listLayout->addStretch(1);

    // The file the shop hands its accountant, at the foot of the list: every
    // movement in a period, one row each, in a spreadsheet Excel opens. The
    // report above it answers a question on the screen; this is what leaves the
    // shop, so it holds the movements themselves and not a summary of them.
    auto *exportRule = new QFrame;
    exportRule->setFrameShape(QFrame::HLine);
    exportRule->setStyleSheet(QStringLiteral("color: %1; background: %1;").arg(kRule.name()));
    exportRule->setFixedHeight(1);
    listLayout->addWidget(exportRule);
    listLayout->addWidget(makeLabel(S("تصدير للمحاسب", "For the accountant"), body, kInk));
    auto *exportNote = makeLabel(
        S("ملف واحد يفتح في إكسل: كل حركة في المدة، بتاريخها ومبلغها.",
          "One file that opens in Excel: every movement in the period, with its date and its "
          "money."),
        small, kMuted);
    exportNote->setWordWrap(true);
    listLayout->addWidget(exportNote);
    auto *exportFrom = formField(body, QStringLiteral("2026-12-01"));
    exportFrom->setText(QDate(QDate::currentDate().year(), QDate::currentDate().month(), 1)
                            .toString(Qt::ISODate));
    auto *exportTo = formField(body, QStringLiteral("2026-12-18"));
    exportTo->setText(QDate::currentDate().toString(Qt::ISODate));
    // The two dates side by side: the column is 230 pixels wide, and a pair of
    // stacked fields pushed the answer and the folder button off the bottom of a
    // 768-tall screen.
    auto *exportDates = new QWidget;
    exportDates->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *exportDatesLayout = new QHBoxLayout;
    exportDatesLayout->setContentsMargins(0, 0, 0, 0);
    exportDatesLayout->setSpacing(6);
    exportDates->setLayout(exportDatesLayout);
    auto dateColumn = [small](const QString &caption, QLineEdit *field) {
        auto *box = new QWidget;
        box->setStyleSheet(QStringLiteral("background: transparent;"));
        auto *column = new QVBoxLayout;
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(1);
        box->setLayout(column);
        column->addWidget(makeLabel(caption, small, kMuted));
        column->addWidget(field);
        return box;
    };
    exportDatesLayout->addWidget(dateColumn(S("من", "From"), exportFrom), 1);
    exportDatesLayout->addWidget(dateColumn(S("إلى", "To"), exportTo), 1);
    listLayout->addWidget(exportDates);
    auto *exportButton = new QPushButton(S("صدّر الملف", "Export the file"));
    exportButton->setFont(body);
    exportButton->setCursor(Qt::PointingHandCursor);
    exportButton->setMinimumHeight(32);
    exportButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 14px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    listLayout->addWidget(exportButton);
    auto *exportStatus = makeLabel(QString(), small, kMuted);
    exportStatus->setWordWrap(true);
    listLayout->addWidget(exportStatus);
    // Where the file went, and a way to open that folder: a shop that has to
    // hunt for its own export is a shop that stops exporting. The file lands in
    // the program's own folder, the way a backup does, and the button opens it
    // so it can be copied onto a flash drive or attached to a message.
    auto *exportFolderButton = new QPushButton(S("افتح مجلد الملفات", "Open the folder"));
    exportFolderButton->setFont(small);
    exportFolderButton->setCursor(Qt::PointingHandCursor);
    exportFolderButton->setMinimumHeight(26);
    exportFolderButton->setVisible(false);
    listLayout->addWidget(exportFolderButton);
    auto *exportPath = makeLabel(QString(), small, kMuted);
    exportPath->setLayoutDirection(Qt::LeftToRight);
    exportPath->setAlignment(Qt::AlignLeft);
    exportPath->setWordWrap(true);
    listLayout->addWidget(exportPath);
    QObject::connect(exportFolderButton, &QPushButton::clicked, page, [dataDir]() {
        QDesktopServices::openUrl(
            QUrl::fromLocalFile(QDir(dataDir).filePath(QStringLiteral("exports"))));
    });

    QObject::connect(exportButton, &QPushButton::clicked, page,
                     [dataDir, exportFrom, exportTo, exportStatus, exportPath, exportFolderButton,
                      page]() {
                         const QString from = exportFrom->text().trimmed();
                         const QString to = exportTo->text().trimmed();
                         // One press, and the file is in the program's own folder
                         // with the period in its name. No dialog to answer: a
                         // shop exporting its month should not have to find a
                         // folder first, and the button under the answer opens
                         // the folder it landed in.
                         const QString folder = QDir(dataDir).filePath(QStringLiteral("exports"));
                         QDir().mkpath(folder);
                         const QString path =
                             QDir(folder).filePath(QStringLiteral("dawak-%1-%2.csv").arg(from, to));
                         QJsonObject request;
                         request.insert(QStringLiteral("from"), from);
                         request.insert(QStringLiteral("to"), to);
                         request.insert(QStringLiteral("path"), path);
                         request.insert(QStringLiteral("lang"),
                                        g_lang == Lang::Arabic ? QStringLiteral("ar")
                                                               : QStringLiteral("en"));
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("accountant_export"), request,
                                          &reply, &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             QString said = S("لم يُكتب الملف: ", "The file was not written: ");
                             if (reason == QLatin1String("nothing-to-export"))
                                 said += S("لا حركة في هذه المدة.", "nothing moved in that period.");
                             else if (reason == QLatin1String("period-backwards"))
                                 said += S("تاريخ البداية بعد تاريخ النهاية.",
                                           "the start is after the end.");
                             else if (reason == QLatin1String("bad-period"))
                                 said += S("التاريخ يُكتب على شكل 2026-12-18.",
                                           "a date is written as 2026-12-18.");
                             else if (reason == QLatin1String("export-unwritable"))
                                 said += S("تعذّر الحفظ في هذا المكان.",
                                           "that place cannot be written to.");
                             else
                                 said += reason.isEmpty() ? error : reason;
                             exportStatus->setStyleSheet(QStringLiteral(
                                 "color: #B4232F; background: transparent;"));
                             setLeadText(exportStatus, said);
                             exportPath->clear();
                             return;
                         }
                         const int rows = reply.value(QStringLiteral("rows")).toInt();
                         exportStatus->setStyleSheet(QStringLiteral(
                             "color: %1; background: transparent;").arg(kMuted.name()));
                         setLeadText(exportStatus,
                                     S("حُفظ الملف: %1 حركة، دخل %2 ج.م، خرج %3 ج.م.",
                                       "The file is saved: %1 movements, %2 EGP in, %3 EGP out.")
                                         .arg(rows)
                                         .arg(moneyText(reply.value(QStringLiteral("in_piasters"))
                                                            .toInt()),
                                              moneyText(reply.value(QStringLiteral("out_piasters"))
                                                            .toInt())));
                         // The file's own name, not the whole path: the folder is
                         // one button away and the path is longer than the column.
                         exportPath->setText(
                             QFileInfo(reply.value(QStringLiteral("path")).toString()).fileName());
                         exportFolderButton->setVisible(true);
                     });

    for (int index = 0; index < buttons.size(); ++index) {
        QObject::connect(buttons.at(index), &QPushButton::clicked, page, [=]() {
            for (int other = 0; other < buttons.size(); ++other)
                buttons.at(other)->setChecked(other == index);
            state->key = keys.at(index);
            load();
            render();
        });
    }
    buttons.at(0)->setChecked(true);

    QObject::connect(printButton, &QPushButton::clicked, page,
                     [state, statusLabel, dataDir, printButton]() {
                         const QString directory = QDir(dataDir).filePath(QStringLiteral("reports"));
                         if (!QDir().mkpath(directory)) {
                             logBehindTheCounter("reports folder could not be made", directory);
                             statusLabel->setText(S("تعذّر تجهيز مجلد التقارير. تحقّق من مساحة القرص.",
                                                    "The reports folder could not be prepared. "
                                                    "Check the disk space."));
                             return;
                         }
                         const QString day = state->bundle.value(QStringLiteral("day")).toString();
                         const QString path = QDir(directory).filePath(
                             QStringLiteral("%1-%2.pdf").arg(state->key, day));
                         QString error;
                         if (!writeReportPdf(path, state->view, printButton->font(), &error)) {
                             logBehindTheCounter("report pdf failed",
                                                 path + QLatin1String(": ") + error);
                             statusLabel->setText(S("لم يُحفظ التقرير. جرّب مرة أخرى.",
                                                    "The report was not saved. Try again."));
                             return;
                         }
                         logBehindTheCounter("report pdf saved", path);
                         statusLabel->setText(S("حُفظ التقرير على ورق الإيصال.",
                                                "The report was saved on the receipt paper."));
                     });

    load();
    render();
    return page;
}

// ---- The delivery page ---------------------------------------------------
//
// The day's orders on top, the order itself underneath: who it is for, where it
// goes, what is in it, what the fare is, and who is carrying it. The five
// states are buttons rather than a dropdown, because the pharmacist presses one
// when it happens and the time is stamped by the program, not typed by him.
//
// The fare and the areas are his, from Settings. The page reads them and never
// invents one: a shop with no fare set gets an empty field, and a shop with no
// areas gets a box he can type in.

struct DeliveryLine
{
    QString medicineId;
    QString name;
    int price = 0;
    int quantity = 0;
};

QString deliveryStateText(const QString &status)
{
    if (status == QLatin1String("new"))
        return S("جديد", "New");
    if (status == QLatin1String("preparing"))
        return S("قيد التحضير", "Preparing");
    if (status == QLatin1String("out"))
        return S("مع المندوب", "Out");
    if (status == QLatin1String("delivered"))
        return S("تم التسليم", "Delivered");
    if (status == QLatin1String("returned"))
        return S("مرتجع", "Returned");
    return status;
}

QWidget *buildDelivery(const QFont &heading, const QFont &body, const QFont &small,
                       const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(handshake)
    struct State
    {
        QString orderId;
        QString status;
        QVector<DeliveryLine> lines;
    };
    auto state = QSharedPointer<State>::create();

    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(18, 8, 18, 8);
    layout->setSpacing(10);
    page->setLayout(layout);

    // The day, at a glance: how many orders, what they are worth and what the
    // fares come to. The three figures are the day's, not the filter's, so the
    // line does not move when he narrows the list.
    auto *summaryLine = makeLabel(QString(), small, kMuted);
    layout->addWidget(summaryLine);

    auto *search = new QLineEdit;
    search->setFont(body);
    search->setPlaceholderText(S("ابحث بالاسم أو الهاتف أو المنطقة",
                                 "Search by name, phone or area"));
    search->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1; border-radius: 4px;"
                                         " padding: 8px;")
                              .arg(kRule.name()));
    auto *stateFilter = new QComboBox;
    stateFilter->setFont(body);
    stateFilter->addItem(S("كل الطلبات", "Every order"), QString());
    stateFilter->addItem(S("جديد", "New"), QStringLiteral("new"));
    stateFilter->addItem(S("قيد التحضير", "Preparing"), QStringLiteral("preparing"));
    stateFilter->addItem(S("مع المندوب", "Out"), QStringLiteral("out"));
    stateFilter->addItem(S("تم التسليم", "Delivered"), QStringLiteral("delivered"));
    stateFilter->addItem(S("مرتجع", "Returned"), QStringLiteral("returned"));
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    searchRow->addWidget(search, 1);
    searchRow->addWidget(stateFilter, 0);
    auto *newButton = new QPushButton(S("طلب توصيل جديد", "New delivery order"));
    newButton->setFont(body);
    newButton->setCursor(Qt::PointingHandCursor);
    newButton->setFixedHeight(dawak::metrics::ControlHeight);
    newButton->setStyleSheet(
        QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                       " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                       "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
            .arg(kPrimary.name(), kOnPrimary.name()));
    searchRow->addWidget(newButton, 0);
    layout->addLayout(searchRow);
    alignFieldForLanguage(search);

    auto *results = new QTableWidget(0, 8);
    results->setFont(body);
    results->setHorizontalHeaderLabels({S("الرقم", "No."), S("الوقت", "Time"),
                                        S("العميل", "Customer"), S("المنطقة", "Area"),
                                        S("الهاتف", "Phone"), S("الإجمالي", "Total"),
                                        S("الحالة", "State"), S("المندوب", "Driver")});
    results->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    for (int column : {0, 1, 3, 4, 5, 6, 7})
        results->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Fixed);
    results->setColumnWidth(0, 60);
    results->setColumnWidth(1, 70);
    results->setColumnWidth(3, 110);
    results->setColumnWidth(4, 110);
    results->setColumnWidth(5, 90);
    // The state column carries "مسلَّم بلا فاتورة" / "Delivered, no sale" as
    // well as the short states, so its width comes from the widest text it can
    // hold in this language's own font - a number that fit "تم التسليم" cut the
    // longer one off at "مسلَّم بلا فات...".
    {
        const QFontMetrics metrics(results->font());
        const int widest = qMax(metrics.horizontalAdvance(S("مسلَّم بلا فاتورة", "Delivered, no sale")),
                                metrics.horizontalAdvance(S("تم التسليم", "Delivered")));
        results->setColumnWidth(6, widest + 26);
    }
    results->setColumnWidth(7, 90);
    results->horizontalHeader()->setMinimumSectionSize(50);
    results->horizontalHeader()->setFixedHeight(34);
    results->verticalHeader()->setVisible(false);
    results->verticalHeader()->setDefaultSectionSize(34);
    results->setSelectionBehavior(QAbstractItemView::SelectRows);
    results->setSelectionMode(QAbstractItemView::SingleSelection);
    results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    results->setShowGrid(false);
    results->setAlternatingRowColors(true);
    results->setWordWrap(false);
    results->setStyleSheet(tableCss());

    auto *emptyList = makeLabel(
        S("لا يوجد طلب توصيل اليوم: الطلب يُكتب هنا حين يتصل العميل، والمال يُحصَّل عند الباب.",
          "No delivery order today: an order is written here when the customer telephones, and "
          "the money is collected at the door."),
        small, kMuted);
    layout->addWidget(emptyList);
    // The list takes what it needs and no more: the order form sits under it,
    // and a list that filled the window would push the form off the bottom of
    // the page every time he opened one.
    results->setMaximumHeight(210);
    layout->addWidget(results, 0);

    // The order itself.
    auto *panel = new QWidget;
    styleBox(panel, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                        .arg(kPanel.name(), kRule.name()));
    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *panelLayout = new QVBoxLayout;
    panelLayout->setContentsMargins(14, 2, 14, 6);
    panelLayout->setSpacing(1);
    panel->setLayout(panelLayout);
    auto *panelTitle = makeLabel(QString(), heading, kInk);
    panelLayout->addWidget(panelTitle);
    auto *panelMeta = makeLabel(QString(), small, kMuted);
    panelLayout->addWidget(panelMeta);

    auto makeField = [body](const QString &placeholder) {
        return formField(body, placeholder);
    };
    auto *formGrid = new QGridLayout;
    formGrid->setHorizontalSpacing(10);
    formGrid->setVerticalSpacing(1);
    formGrid->setColumnStretch(0, 1);
    formGrid->setColumnStretch(1, 1);
    auto addLabelled = [formGrid, small](int row, int column, const QString &text, QWidget *field) {
        formGrid->addWidget(makeLabel(text, small, kMuted), row * 2, column);
        formGrid->addWidget(field, row * 2 + 1, column);
    };
    auto *name = makeField(S("اسم العميل", "The customer's name"));
    auto *phone = makeField(QStringLiteral("01xxxxxxxxx"));
    auto *address = makeField(S("الشارع والعمارة والدور", "Street, building, floor"));
    auto *area = new QComboBox;
    area->setFont(body);
    area->setEditable(true);
    area->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    area->setFixedHeight(dawak::metrics::ControlHeight - 4);
    area->setMinimumWidth(120);
    // The areas are his, from Settings: a comma between them is how he typed
    // them, and the box offers them back without forbidding a new one.
    {
        QStringList areas;
        for (const QString &part : g_shop.deliveryAreas.split(QRegularExpression(QStringLiteral("[,،]")))) {
            const QString trimmed = part.trimmed();
            if (!trimmed.isEmpty())
                areas << trimmed;
        }
        area->addItems(areas);
        area->setCurrentText(QString());
    }
    auto *fee = makeField(QStringLiteral("0.00"));
    if (g_shop.deliveryFeePiasters > 0)
        fee->setText(moneyText(g_shop.deliveryFeePiasters));
    auto *driver = makeField(S("اسم المندوب", "The driver's name"));
    auto *note = makeField(S("ملاحظة للمندوب", "A note for the driver"));
    addLabelled(0, 0, S("العميل", "Customer"), name);
    addLabelled(0, 1, S("الهاتف", "Phone"), phone);
    addLabelled(1, 0, S("العنوان", "Address"), address);
    addLabelled(1, 1, S("المنطقة", "Area"), area);
    addLabelled(2, 0, S("أجرة التوصيل (ج.م)", "Delivery fee (EGP)"), fee);
    addLabelled(2, 1, S("المندوب", "Driver"), driver);
    // The note is not part of the grid: the medicines are what he opens an
    // order for, so they sit right under the customer's details and the note
    // waits below them, where it is still reachable without pushing a line off
    // a 1024x768 screen.
    // The body of the order scrolls; the buttons that save it and move it do
    // not. A 768-tall screen and the taller Arabic fields together are more than
    // the page has, and the row he needs must not be the thing that goes under.
    auto *orderBody = new QWidget;
    orderBody->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *bodyLayout = new QVBoxLayout;
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(1);
    orderBody->setLayout(bodyLayout);
    bodyLayout->addLayout(formGrid);
    auto *bodyArea = new QScrollArea;
    bodyArea->setWidgetResizable(true);
    bodyArea->setFrameShape(QFrame::NoFrame);
    bodyArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bodyArea->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"
                                           "QScrollArea > QWidget > QWidget { background: transparent; }"));
    bodyArea->setWidget(orderBody);
    panelLayout->addWidget(bodyArea, 1);

    // The lines: a search, a quantity, and the list of what the customer asked
    // for. The price is the catalogue's, the way a sale line's is.
    auto *lineRow = new QHBoxLayout;
    lineRow->setSpacing(8);
    auto *medicineSearch = new QLineEdit;
    medicineSearch->setFont(body);
    medicineSearch->setPlaceholderText(S("ابحث عن دواء لإضافته", "Search a medicine to add"));
    medicineSearch->setStyleSheet(QStringLiteral("background: #fff; border: 1px solid %1;"
                                                 " border-radius: 4px; padding: 6px;")
                                      .arg(kRule.name()));
    lineRow->addWidget(medicineSearch, 1);
    auto *quantity = new QSpinBox;
    quantity->setFont(body);
    quantity->setRange(1, 99);
    quantity->setValue(1);
    quantity->setFixedWidth(70);
    lineRow->addWidget(quantity, 0);
    auto *addButton = new QPushButton(S("أضف", "Add"));
    addButton->setFont(body);
    addButton->setCursor(Qt::PointingHandCursor);
    addButton->setMinimumHeight(30);
    lineRow->addWidget(addButton, 0);
    auto *removeButton = new QPushButton(S("احذف السطر", "Remove the line"));
    removeButton->setFont(body);
    removeButton->setCursor(Qt::PointingHandCursor);
    removeButton->setMinimumHeight(30);
    lineRow->addWidget(removeButton, 0);
    bodyLayout->addLayout(lineRow);

    auto *lineTable = new QTableWidget(0, 3);
    lineTable->setFont(body);
    lineTable->setHorizontalHeaderLabels(
        {S("الدواء", "Medicine"), S("الكمية", "Qty"), S("الإجمالي", "Total")});
    // The medicine is a name: its heading sits over the names.
    alignNameHeading(lineTable, 0);
    lineTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    lineTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    lineTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    lineTable->setColumnWidth(1, 70);
    lineTable->setColumnWidth(2, 110);
    lineTable->verticalHeader()->setVisible(false);
    lineTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lineTable->setShowGrid(false);
    lineTable->setAlternatingRowColors(true);
    lineTable->setWordWrap(false);
    lineTable->setStyleSheet(tableCss());
    // The header and the lines take the height their own text asks for. One
    // number for both languages clipped the tail of an Arabic column name:
    // الإجمالي lost the bottom of its ي when the header was pinned to 22. The
    // glyph box of the text decides, so the Arabic header gets the room its
    // descender needs and the Latin one keeps the room it had.
    const auto glyphHeight = [](const QFontMetrics &metrics, const QString &text) {
        return qMax(metrics.height(), metrics.boundingRect(text).height());
    };
    int headHeight = 0;
    for (int column = 0; column < lineTable->columnCount(); ++column)
        if (auto *item = lineTable->horizontalHeaderItem(column))
            headHeight = qMax(headHeight, glyphHeight(lineTable->horizontalHeader()->fontMetrics(),
                                                     item->text()));
    lineTable->horizontalHeader()->setFixedHeight(qMax(24, headHeight + 8));
    lineTable->verticalHeader()->setDefaultSectionSize(qMax(22, headHeight + 6));
    lineTable->setFixedHeight(lineTable->horizontalHeader()->height()
                              + lineTable->verticalHeader()->defaultSectionSize());
    bodyLayout->addWidget(lineTable);

    auto *panelTotal = makeLabel(QString(), body, kInk);
    bodyLayout->addWidget(panelTotal);

    // The note for the driver, under the medicines it is about. Its label sits
    // beside the field rather than above it: stacked, the Arabic panel needed a
    // line it did not have and the fold cut the label in half on the first
    // screen. Beside it, the note is one row, and a fold that catches it cuts
    // the top of an empty box instead of a word.
    auto *noteRow = new QHBoxLayout;
    noteRow->setContentsMargins(0, 0, 0, 0);
    noteRow->setSpacing(8);
    auto *noteLabel = makeLabel(S("ملاحظة", "Note"), small, kMuted);
    noteLabel->setMinimumWidth(noteLabel->fontMetrics().horizontalAdvance(S("ملاحظة", "Note")) + 2);
    noteRow->addWidget(noteLabel, 0);
    noteRow->addWidget(note, 1);
    bodyLayout->addLayout(noteRow);

    auto *actionRow = new QWidget;
    actionRow->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *actionLayout = new QHBoxLayout;
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    actionRow->setLayout(actionLayout);
    auto makeAction = [body](const QString &text, bool primary) {
        auto *button = new QPushButton(text);
        button->setFont(body);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(32);
        if (primary)
            button->setStyleSheet(
                QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                               " border-radius: 8px; padding: 0 18px; font-weight: bold; }"
                               "QPushButton:hover { background: #CBE95F; border-color: #CBE95F; }")
                    .arg(kPrimary.name(), kOnPrimary.name()));
        else
            button->setStyleSheet(
                QStringLiteral("QPushButton { background: #fff; color: %1; border: 1px solid %2;"
                               " border-radius: 8px; padding: 0 16px; }"
                               "QPushButton:hover { background: %3; }")
                    .arg(kInk.name(), kRule.name(), kPaper.name()));
        return button;
    };
    auto *saveButton = makeAction(S("احفظ الطلب", "Save the order"), true);
    auto *preparingButton = makeAction(S("قيد التحضير", "Preparing"), false);
    auto *outButton = makeAction(S("خرج مع المندوب", "Out with the driver"), false);
    auto *deliveredButton = makeAction(S("تم التسليم", "Delivered"), false);
    auto *returnedButton = makeAction(S("مرتجع", "Returned"), false);
    actionLayout->addWidget(saveButton, 0);
    actionLayout->addWidget(preparingButton, 0);
    actionLayout->addWidget(outButton, 0);
    actionLayout->addWidget(deliveredButton, 0);
    actionLayout->addWidget(returnedButton, 0);
    actionLayout->addStretch(1);
    panelLayout->addWidget(actionRow);
    auto *panelNote = makeLabel(QString(), small, kMuted);
    panelNote->setWordWrap(true);
    // The line hides while it has nothing to say and appears with its text, so
    // the buttons above it do not jump and the panel does not spend a row on
    // silence. Its height comes from the font, never from a number: Arabic
    // letters reach lower than Latin ones, and a fixed 18 cut their tails off.
    panelNote->setMinimumHeight(panelNote->fontMetrics().height() + 4);
    panelNote->hide();
    panelLayout->addWidget(panelNote);
    layout->addWidget(panel, 1);
    panel->setVisible(false);
    // Whatever is left over goes under the form, not between the rows: a label
    // that stretches pushes the search box away from the list it searches. The
    // spacer carries no stretch of its own, so the open order takes the room
    // and the closed page still keeps its rows together at the top.
    auto *tail = new QWidget;
    tail->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
    tail->setStyleSheet(QStringLiteral("background: transparent;"));
    layout->addWidget(tail, 0);

    auto drawLines = [state, lineTable, panelTotal, fee, glyphHeight]() {
        lineTable->setRowCount(0);
        int total = 0;
        for (const DeliveryLine &line : state->lines) {
            const int row = lineTable->rowCount();
            lineTable->insertRow(row);
            lineTable->setItem(row, 0, new QTableWidgetItem(isolateRuns(line.name)));
            auto *quantityItem = new QTableWidgetItem(QString::number(line.quantity));
            quantityItem->setTextAlignment(Qt::AlignCenter);
            lineTable->setItem(row, 1, quantityItem);
            auto *totalItem = new QTableWidgetItem(moneyText(line.price * line.quantity));
            totalItem->setTextAlignment(Qt::AlignCenter);
            lineTable->setItem(row, 2, totalItem);
            total += line.price * line.quantity;
        }
        // What the customer hands over at the door: the medicines plus the fare.
        // The fare is kept apart in the record, but the man at the door needs one
        // number to collect, and the order says both.
        int farePiasters = 0;
        if (!fee->text().trimmed().isEmpty())
            piastersFromText(fee->text(), &farePiasters);
        QString line = S("الأدوية ", "Medicines ") + moneyText(total) + currencyWord();
        if (farePiasters > 0)
            line += S(" · يُحصَّل عند الباب ", " · to collect ") + moneyText(total + farePiasters)
                    + currencyWord();
        setLeadText(panelTotal, line);
        // The lines keep the height of the rows they hold, the way the day's
        // list does: a table left to expand takes the room the order form needs
        // and pushes Save off the bottom of the page.
        int lineHeight = 0;
        for (int row = 0; row < lineTable->rowCount(); ++row)
            for (int column = 0; column < lineTable->columnCount(); ++column)
                if (auto *item = lineTable->item(row, column))
                    lineHeight = qMax(lineHeight, glyphHeight(lineTable->fontMetrics(), item->text()));
        lineTable->verticalHeader()->setDefaultSectionSize(qMax(22, lineHeight + 6));
        lineTable->setFixedHeight(lineTable->horizontalHeader()->height()
                                  + lineTable->verticalHeader()->defaultSectionSize()
                                        * qBound(1, lineTable->rowCount(), 3));
    };

    auto showOrder = [state, panel, panelTitle, panelMeta, name, phone, address, area, fee, driver,
                      note, drawLines, saveButton, preparingButton, outButton, deliveredButton,
                      returnedButton, panelNote](const QJsonObject &order) {
        panel->setVisible(true);
        state->orderId = order.value(QStringLiteral("order_id")).toString();
        state->status = order.value(QStringLiteral("status")).toString();
        const bool saved = !state->orderId.isEmpty();
        setLeadText(panelTitle, saved
                                ? S("طلب رقم ", "Order ") + QString::number(
                                      order.value(QStringLiteral("number")).toInt())
                                : S("طلب توصيل جديد", "New delivery order"));
        QString meta = deliveryStateText(state->status);
        const QString createdAt = order.value(QStringLiteral("created_at")).toString();
        if (!createdAt.isEmpty()) {
            const QString dot = g_lang == Lang::Arabic ? QStringLiteral(" \u200F\u00B7\u200F ")
                                                       : QStringLiteral(" \u00B7 ");
            meta += dot + ltrIsolate(createdAt.mid(11, 5)) + dot + ltrIsolate(createdAt.left(10));
        }
        setLeadText(panelMeta, meta);
        name->setText(order.value(QStringLiteral("customer_name")).toString());
        phone->setText(order.value(QStringLiteral("phone")).toString());
        address->setText(order.value(QStringLiteral("address")).toString());
        area->setCurrentText(order.value(QStringLiteral("area")).toString());
        const int orderFee = order.value(QStringLiteral("fee_piasters")).toInt();
        fee->setText(orderFee > 0 ? moneyText(orderFee) : QString());
        driver->setText(order.value(QStringLiteral("driver")).toString());
        note->setText(order.value(QStringLiteral("note")).toString());
        state->lines.clear();
        for (const QJsonValue &value : order.value(QStringLiteral("lines")).toArray()) {
            const QJsonObject line = value.toObject();
            DeliveryLine entry;
            entry.medicineId = line.value(QStringLiteral("medicine_id")).toString();
            entry.name = line.value(QStringLiteral("name_ar")).toString();
            entry.price = line.value(QStringLiteral("unit_price_piasters")).toInt();
            entry.quantity = line.value(QStringLiteral("quantity")).toInt();
            state->lines.append(entry);
        }
        drawLines();
        // A saved order is not saved twice: the button says so, and the states
        // are the buttons that move it on.
        saveButton->setText(saved ? S("احفظ التعديل", "Save the changes")
                                  : S("احفظ الطلب", "Save the order"));
        const bool closed = state->status == QLatin1String("delivered")
                            || state->status == QLatin1String("returned");
        for (QPushButton *button : {preparingButton, outButton, deliveredButton, returnedButton})
            button->setVisible(saved && !closed);
        setNoteLine(panelNote, QString());
    };

    auto newOrder = [state, showOrder, fee, area]() {
        QJsonObject blank;
        state->lines.clear();
        showOrder(blank);
        if (fee->text().isEmpty() && g_shop.deliveryFeePiasters > 0)
            fee->setText(moneyText(g_shop.deliveryFeePiasters));
        if (area->currentText().isEmpty() && area->count() > 0)
            area->setCurrentIndex(0);
    };

    auto loadOrders = [results, emptyList, summaryLine, search, stateFilter, dataDir]() {
        QJsonObject extra;
        extra.insert(QStringLiteral("query"), search->text().trimmed());
        extra.insert(QStringLiteral("status"), stateFilter->currentData().toString());
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("delivery_list"), extra, &reply, &error)) {
            logBehindTheCounter("delivery_list failed", error);
            return;
        }
        const QJsonArray found = reply.value(QStringLiteral("orders")).toArray();
        results->setRowCount(0);
        for (const QJsonValue &value : found) {
            const QJsonObject order = value.toObject();
            const int row = results->rowCount();
            results->insertRow(row);
            results->setItem(row, 0, new QTableWidgetItem(
                                         QString::number(order.value(QStringLiteral("number")).toInt())));
            const QString createdAt = order.value(QStringLiteral("created_at")).toString();
            results->setItem(row, 1, new QTableWidgetItem(ltrIsolate(createdAt.mid(11, 5))));
            results->setItem(row, 2, new QTableWidgetItem(
                                         isolateRuns(order.value(QStringLiteral("customer_name")).toString())));
            results->setItem(row, 3, new QTableWidgetItem(
                                         isolateRuns(order.value(QStringLiteral("area")).toString())));
            results->setItem(row, 4, new QTableWidgetItem(
                                         ltrIsolate(order.value(QStringLiteral("phone")).toString())));
            results->setItem(row, 5, new QTableWidgetItem(
                                         moneyText(order.value(QStringLiteral("total_piasters")).toInt())));
            // An order that went out without its sale posting says so on its
            // own row, not only in the count above: the shop has to be able to
            // point at the order.
            const QString saleError = order.value(QStringLiteral("sale_error")).toString();
            // One fact in the cell, not a state and a note beside it: the
            // column is as wide as its text, and an appended marker was cut off
            // to "\u00B7 \u0628\u0640..." on the first row that had one.
            const QString stateText = deliveryStateText(order.value(QStringLiteral("status")).toString());
            auto *stateItem = new QTableWidgetItem(
                saleError.isEmpty()
                    ? stateText
                    : (order.value(QStringLiteral("status")).toString() == QLatin1String("delivered")
                           ? S("مسلَّم بلا فاتورة", "Delivered, no sale")
                           : stateText + QStringLiteral(" \u00B7 ") + S("بلا فاتورة", "no sale")));
            if (!saleError.isEmpty()) {
                stateItem->setForeground(kCardOrange);
                stateItem->setToolTip(saleError);
            }
            results->setItem(row, 6, stateItem);
            results->setItem(row, 7, new QTableWidgetItem(
                                         isolateRuns(order.value(QStringLiteral("driver")).toString())));
            auto *idItem = results->item(row, 0);
            idItem->setData(Qt::UserRole, order.value(QStringLiteral("order_id")).toString());
        }
        emptyList->setVisible(found.isEmpty());
        results->setVisible(!found.isEmpty());
        // The list is as tall as the rows it holds: a table given less than a row
        // cuts the row's own text in half. Five rows fit without a bar; a longer
        // day scrolls, and the extra height leaves the bar its own room.
        const int shown = qBound(1, found.size(), 5);
        const bool scrolls = found.size() > 5;
        results->setVerticalScrollBarPolicy(scrolls ? Qt::ScrollBarAsNeeded
                                                    : Qt::ScrollBarAlwaysOff);
        results->setHorizontalScrollBarPolicy(scrolls ? Qt::ScrollBarAsNeeded
                                                      : Qt::ScrollBarAlwaysOff);
        results->setFixedHeight(34 * (shown + 1) + (scrolls ? 18 : 0));
        const QJsonObject summary = reply.value(QStringLiteral("summary")).toObject();
        const int orders = summary.value(QStringLiteral("orders")).toInt();
        QString line;
        if (orders == 0) {
            line = S("لا يوجد طلب توصيل اليوم.", "No delivery order today.");
        } else {
            line = (g_lang == Lang::Arabic
                        ? dawak::shared::arabicCount(orders, "طلب واحد اليوم", "طلبان اليوم",
                                                     "طلبات اليوم", "طلبًا اليوم")
                        : dawak::shared::englishCount(orders, "order today", "orders today"))
                   + S(" بقيمة ", " worth ") + moneyText(summary.value(QStringLiteral("value_piasters")).toInt())
                   + S(" ج.م · أجرة التوصيل المحصّلة ", " EGP · fares collected ")
                   + moneyText(summary.value(QStringLiteral("fees_collected_piasters")).toInt())
                   + currencyWord();
            const QJsonObject byStatus = summary.value(QStringLiteral("by_status")).toObject();
            for (const char *key : {"new", "preparing", "out", "delivered", "returned"}) {
                const int count = byStatus.value(QLatin1String(key)).toObject()
                                      .value(QStringLiteral("orders")).toInt();
                if (count > 0)
                    line += QStringLiteral(" \u00B7 ") + deliveryStateText(QLatin1String(key))
                            + QStringLiteral(" ") + QString::number(count);
            }
            // The orders that went out and did not reach the till. The day's
            // takings are short by them, and a short figure with nothing beside
            // it reads as a cashier who took the difference, so it is said here
            // in the same line as the day's deliveries, with the money.
            const int unposted = summary.value(QStringLiteral("unposted_orders")).toInt();
            if (unposted > 0) {
                // Counted the way Arabic counts, not a numeral in front of a
                // singular: "طلب واحد بلا فاتورة", not "1 مسلَّمة".
                line += QStringLiteral(" \u00B7 ")
                        + (g_lang == Lang::Arabic
                               ? dawak::shared::arabicCount(unposted, "طلب واحد بلا فاتورة",
                                                            "طلبان بلا فاتورة",
                                                            "طلبات بلا فاتورة",
                                                            "طلبًا بلا فاتورة")
                               : dawak::shared::englishCount(unposted,
                                                             "delivered order with no sale",
                                                             "delivered orders with no sale"))
                        + S(" (بمبلغ ", " (worth ")
                        + moneyText(summary.value(QStringLiteral("unposted_piasters")).toInt())
                        + currencyWord() + QStringLiteral(")");
            }
        }
        setLeadText(summaryLine, line);
    };

    auto loadOrder = [showOrder, dataDir](const QString &orderId) {
        if (orderId.isEmpty())
            return;
        QJsonObject extra;
        extra.insert(QStringLiteral("order_id"), orderId);
        QJsonObject reply;
        QString error;
        if (serviceCall(dataDir, QStringLiteral("delivery_get"), extra, &reply, &error))
            showOrder(reply.value(QStringLiteral("order")).toObject());
        else
            logBehindTheCounter("delivery_get failed", error);
    };

    QObject::connect(search, &QLineEdit::textChanged, page, [loadOrders]() { loadOrders(); });
    QObject::connect(stateFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), page,
                     [loadOrders]() { loadOrders(); });
    QObject::connect(newButton, &QPushButton::clicked, page, [newOrder]() { newOrder(); });
    QObject::connect(results, &QTableWidget::cellClicked, page,
                     [results, loadOrder](int row, int) {
                         if (QTableWidgetItem *item = results->item(row, 0))
                             loadOrder(item->data(Qt::UserRole).toString());
                     });

    // Adding a medicine to the order: the search finds it, the quantity is his,
    // and the price comes from the catalogue so the customer is quoted the
    // shelf's price and not one typed twice.
    QObject::connect(addButton, &QPushButton::clicked, page,
                     [medicineSearch, quantity, state, drawLines, panelNote, dataDir]() {
                         const QString text = medicineSearch->text().trimmed();
                         if (text.isEmpty())
                             return;
                         QVector<CatalogueRow> rows;
                         int catalogueSize = 0;
                         QString error;
                         if (!searchCatalogue(dataDir, text, 8, &rows, &catalogueSize, &error)
                             || rows.isEmpty()) {
                             setNoteLine(panelNote, S("لم يُعثر على دواء بهذا الاسم.",
                                                  "No medicine was found by that name."));
                             return;
                         }
                         const CatalogueRow &found = rows.first();
                         DeliveryLine line;
                         line.medicineId = found.id;
                         line.name = found.name;
                         line.price = found.pricePiasters;
                         line.quantity = quantity->value();
                         state->lines.append(line);
                         medicineSearch->clear();
                         quantity->setValue(1);
                         setNoteLine(panelNote, QString());
                         drawLines();
                     });
    QObject::connect(removeButton, &QPushButton::clicked, page,
                     [lineTable, state, drawLines]() {
                         const int row = lineTable->currentRow();
                         if (row >= 0 && row < state->lines.size()) {
                             state->lines.remove(row);
                             drawLines();
                         }
                     });

    auto orderFields = [name, phone, address, area, fee, driver, note, state]() {
        QJsonObject fields;
        fields.insert(QStringLiteral("order_id"), state->orderId);
        fields.insert(QStringLiteral("customer_name"), name->text());
        fields.insert(QStringLiteral("phone"), phone->text());
        fields.insert(QStringLiteral("address"), address->text());
        fields.insert(QStringLiteral("area"), area->currentText());
        fields.insert(QStringLiteral("driver"), driver->text());
        fields.insert(QStringLiteral("note"), note->text());
        return fields;
    };

    QObject::connect(saveButton, &QPushButton::clicked, page,
                     [state, orderFields, fee, panelNote, drawLines, loadOrders, showOrder,
                      dataDir]() {
                         int feePiasters = 0;
                         if (!fee->text().trimmed().isEmpty()
                             && !piastersFromText(fee->text(), &feePiasters)) {
                             setNoteLine(panelNote, S("أجرة التوصيل مبلغ بالجنيه، ولا تكون سالبة.",
                                                  "The delivery fee is an amount in pounds, and "
                                                  "not negative."));
                             return;
                         }
                         if (state->lines.isEmpty()) {
                             setNoteLine(panelNote, S("الطلب بلا أدوية: أضف ما طلبه العميل أولًا.",
                                                  "The order has no medicines: add what the "
                                                  "customer asked for first."));
                             return;
                         }
                         QJsonObject fields = orderFields();
                         fields.insert(QStringLiteral("fee_piasters"), feePiasters);
                         QJsonArray lines;
                         for (const DeliveryLine &line : state->lines) {
                             QJsonObject entry;
                             entry.insert(QStringLiteral("medicine_id"), line.medicineId);
                             entry.insert(QStringLiteral("quantity"), line.quantity);
                             lines.append(entry);
                         }
                         fields.insert(QStringLiteral("lines"), lines);
                         QJsonObject reply;
                         QString error;
                         if (!serviceCall(dataDir, QStringLiteral("delivery_save"), fields, &reply,
                                          &error)
                             || reply.value(QStringLiteral("status")).toString()
                                    != QLatin1String("ok")) {
                             const QString reason = reply.value(QStringLiteral("reason")).toString();
                             logBehindTheCounter("delivery_save failed", reason.isEmpty() ? error : reason);
                             if (reason.startsWith(QLatin1String("delivery-sale-posted"))) {
                                 // The sale is already in the day. The order cannot
                                 // be rewritten under it; the way back is to move it
                                 // out of Delivered, which reverses the sale, then edit.
                                 setNoteLine(panelNote,
                                             S("فاتورة هذا الطلب مسجلة بالفعل، فلا يتغير الطلب "
                                               "تحتها. أرجعه من «تم التسليم» أولًا ثم عدّله.",
                                               "This order's sale is already posted, so the order "
                                               "cannot be changed under it. Move it back from "
                                               "Delivered first, then edit it."));
                                 return;
                             }
                             setNoteLine(panelNote, S("لم يُحفظ الطلب. راجع الاسم والهاتف والأدوية.",
                                                  "The order was not saved. Check the name, the "
                                                  "phone and the medicines."));
                             return;
                         }
                         // The order he just wrote is the one he is looking at: the
                         // panel takes its number, its state and its five buttons, so
                         // moving it on does not mean finding it again in the list.
                         showOrder(reply.value(QStringLiteral("order")).toObject());
                         setNoteLine(panelNote, S("حُفظ الطلب.", "The order was saved."));
                         Q_UNUSED(drawLines)
                         loadOrders();
                     });

    // The five states, as buttons. Each one asks the service to stamp the time,
    // and the order comes back with its own new time on it.
    auto moveTo = [state, driver, panelNote, loadOrders, showOrder, dataDir](const QString &status) {
        if (state->orderId.isEmpty()) {
            setNoteLine(panelNote, S("احفظ الطلب أولًا.", "Save the order first."));
            return;
        }
        QJsonObject request;
        request.insert(QStringLiteral("order_id"), state->orderId);
        request.insert(QStringLiteral("status"), status);
        request.insert(QStringLiteral("driver"), driver->text().trimmed());
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("delivery_status"), request, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            logBehindTheCounter("delivery_status failed",
                                reply.value(QStringLiteral("reason")).toString() + error);
            setNoteLine(panelNote, S("لم تتغيّر حالة الطلب.", "The order's state did not change."));
            return;
        }
        showOrder(reply.value(QStringLiteral("order")).toObject());
        loadOrders();
    };
    QObject::connect(preparingButton, &QPushButton::clicked, page,
                     [moveTo]() { moveTo(QStringLiteral("preparing")); });
    QObject::connect(outButton, &QPushButton::clicked, page,
                     [moveTo]() { moveTo(QStringLiteral("out")); });
    QObject::connect(deliveredButton, &QPushButton::clicked, page,
                     [moveTo]() { moveTo(QStringLiteral("delivered")); });
    QObject::connect(returnedButton, &QPushButton::clicked, page,
                     [moveTo]() { moveTo(QStringLiteral("returned")); });

    loadOrders();
    return page;
}

QString staffRoleName(const QString &role)
{
    if (role == QLatin1String("owner")) return S("المالك", "Owner");
    if (role == QLatin1String("pharmacist")) return S("صيدلي", "Pharmacist");
    return S("مساعد", "Assistant");
}

QString staffPageId(int section)
{
    static const char *keys[] = {"overview", "selling", "products", "stock", "purchasing",
                                 "suppliers", "customers", "finance", "reports", "employees",
                                 "delivery", "settings", "printing", "help"};
    static_assert(sizeof(keys) / sizeof(keys[0]) == kSectionCount, "Every page has a permission");
    return QString::fromLatin1(keys[section]);
}

QPushButton *staffButton(const QFont &body, const QString &title, bool primary = false)
{
    auto *button = new QPushButton(title);
    button->setFont(body);
    button->setCursor(Qt::PointingHandCursor);
    button->setMinimumHeight(qMax(32, button->fontMetrics().height() + 10));
    button->setStyleSheet(primary
        ? QStringLiteral("QPushButton { background: %1; color: %2; border: 1px solid %1;"
                         " border-radius: 8px; padding: 0 16px; font-weight: bold; }"
                         " QPushButton:hover { background: #CBE95F; }").arg(kPrimary.name(), kOnPrimary.name())
        : QStringLiteral("QPushButton { background: white; color: %1; border: 1px solid %2;"
                         " border-radius: 8px; padding: 0 14px; }"
                         " QPushButton:hover { background: %3; }").arg(kInk.name(), kRule.name(), kPaper.name()));
    return button;
}

QString staffPageLabel(int section)
{
    switch (section) {
    case 0: return S("نظرة عامة", "Overview");
    case 1: return S("البيع", "Selling");
    case 3: return S("المخزون", "Stock");
    default: return S(kSections[section].name, kSections[section].nameEn);
    }
}

QWidget *staffDialogScrim(QWidget *parent)
{
    auto *window = parent->window();
    auto *scrim = new QWidget(window);
    scrim->setGeometry(window->rect());
    scrim->setStyleSheet(QStringLiteral("background: rgba(15, 23, 42, 0.48);"));
    scrim->show();
    scrim->raise();
    return scrim;
}

void editStaffPermissions(QWidget *parent, const QFont &body, const QFont &small,
                          const QString &dataDir, const QJsonObject &permissions)
{
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("rolePermissionsDialog"));
    dialog.setStyleSheet(QStringLiteral("#rolePermissionsDialog { background: white; border: 1px solid %1; }").arg(kRule.name()));
    const QString title = S("صلاحيات الأدوار", "Role permissions");
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(470);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 14, 18, 14);
    auto titleFont = body;
    titleFont.setBold(true);
    layout->addWidget(makeLabel(title, titleFont, kInk));
    auto *note = makeLabel(S("للمالك كل الصلاحيات. إدارة الحسابات للمالك فقط.",
                             "The owner has full access. Only the owner can manage accounts."),
                           small, kMuted);
    layout->addWidget(note);
    auto *grid = new QGridLayout;
    layout->addLayout(grid);
    const QString pharmacist = QStringLiteral("pharmacist");
    const QString assistant = QStringLiteral("assistant");
    // The rows follow the sidebar's order, not the section numbering: a man
    // hunting for Finance looks where it sits in the sidebar, and the two lists
    // disagreed about where that is. Employees is left out because only the
    // owner manages accounts, so it has no row of its own.
    static const int kSidebarOrder[] = {0, 1, 2, 3, 6, 7, 8, 4, 5, 10, 9, 12, 13, 11};
    grid->addWidget(makeLabel(S("الصفحة", "Page"), body, kInk), 0, 0);
    grid->addWidget(makeLabel(staffRoleName(pharmacist), body, kInk), 0, 1);
    grid->addWidget(makeLabel(staffRoleName(assistant), body, kInk), 0, 2);
    // The page names take their own width and the ticks sit right beside them;
    // the leftover room goes to a last column, so the row reads as one line
    // instead of a name at one edge and its ticks at the other.
    grid->setColumnStretch(0, 0);
    grid->setColumnStretch(1, 0);
    grid->setColumnStretch(2, 0);
    grid->setColumnStretch(3, 1);
    grid->setColumnMinimumWidth(1, 84);
    grid->setColumnMinimumWidth(2, 84);
    const auto roles = permissions.value(QStringLiteral("roles")).toObject();
    QVector<QPair<QString, QCheckBox *>> checks[2];
    int row = 1;
    for (int position = 0; position < kSectionCount; ++position) {
        const int index = kSidebarOrder[position];
        const QString key = staffPageId(index);
        if (key == QLatin1String("employees") || key == QLatin1String("help")) continue;
        grid->addWidget(makeLabel(staffPageLabel(index), body, kInk), row, 0);
        for (int col = 0; col < 2; ++col) {
            auto *check = new QCheckBox;
            check->setChecked(roles.value(col == 0 ? pharmacist : assistant).toArray().contains(key));
            grid->addWidget(check, row, col + 1, Qt::AlignHCenter);
            checks[col].append(qMakePair(key, check));
        }
        ++row;
    }
    auto *actions = new QHBoxLayout;
    auto *save = staffButton(body, S("احفظ الصلاحيات", "Save permissions"), true);
    actions->addWidget(save);
    auto *cancel = staffButton(body, S("إلغاء", "Cancel"));
    actions->addWidget(cancel);
    actions->addStretch();
    layout->addLayout(actions);
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(save, &QPushButton::clicked, &dialog, [&]() {
        QJsonObject updated;
        for (int col = 0; col < 2; ++col) {
            QJsonArray pages;
            for (const auto &entry : checks[col])
                if (entry.second->isChecked()) pages.append(entry.first);
            updated.insert(col == 0 ? pharmacist : assistant, pages);
        }
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("staff_permissions_save"),
                         QJsonObject{{QStringLiteral("roles"), updated}}, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            note->setText(S("لم تُحفظ الصلاحيات.", "Permissions could not be saved."));
            return;
        }
        dialog.accept();
    });
    auto *scrim = staffDialogScrim(parent);
    // The dialog has to take the keyboard when it opens: with no window manager
    // behind it, typing would otherwise go to the page underneath.
    dialog.activateWindow();
    dialog.raise();
    dialog.exec();
    delete scrim;
}

QWidget *buildEmployees(const QFont &heading, const QFont &body, const QFont &small,
                        const QString &dataDir, const std::function<void()> &onFirstOwner)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(10);
    struct StaffView {
        QJsonArray staff;
        QJsonObject current;
        QJsonObject permissions;
        QString selected;
    };
    auto state = QSharedPointer<StaffView>::create();
    auto *actions = new QHBoxLayout;
    auto *search = formField(body, S("ابحث بالاسم أو بالهاتف", "Search by name or phone"));
    alignFieldForLanguage(search);
    auto *permissions = staffButton(body, S("صلاحيات الأدوار", "Role permissions"));
    auto *add = staffButton(body, S("حساب جديد", "New account"), true);
    const QString primaryStyle = add->styleSheet();
    const QString neutralStyle = permissions->styleSheet();
    actions->addWidget(search, 1);
    actions->addWidget(permissions);
    actions->addWidget(add);
    layout->addLayout(actions);

    auto *summary = makeLabel(QString(), small, kMuted);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *table = new QTableWidget(0, 4);
    table->setFont(body);
    table->setHorizontalHeaderLabels({S("الاسم", "Name"), S("الهاتف", "Phone"),
                                       S("الدور", "Role"), S("الحالة", "Status")});
    // The name heading sits over the names.
    alignNameHeading(table, 0);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setFixedHeight(34);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(34);
    table->setStyleSheet(tableCss());
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(table);

    auto *card = new QWidget;
    styleBox(card, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                       .arg(kPanel.name(), kRule.name()));
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(14, 12, 14, 12);
    cardLayout->setSpacing(8);
    auto *title = makeLabel(QString(), heading, kInk);
    cardLayout->addWidget(title);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    auto field = [&](int row, int col, const QString &label, QWidget *widget) {
        grid->addWidget(makeLabel(label, small, kMuted), row * 2, col);
        grid->addWidget(widget, row * 2 + 1, col);
    };
    auto *name = formField(body, QString());
    auto *phone = formField(body, QStringLiteral("01xxxxxxxxx"));
    auto *pin = formField(body, QString());
    pin->setEchoMode(QLineEdit::Password);
    pin->setMaxLength(8);
    auto *role = new QComboBox;
    role->setFont(body);
    for (const char *key : {"owner", "pharmacist", "assistant"}) {
        const QString id = QString::fromLatin1(key);
        role->addItem(staffRoleName(id), id);
    }
    role->setFixedHeight(name->height());
    field(0, 0, S("الاسم", "Name"), name);
    field(0, 1, S("الهاتف", "Phone"), phone);
    field(1, 0, S("الدور", "Role"), role);
    field(1, 1, S("رمز الدخول", "PIN"), pin);
    cardLayout->addLayout(grid);
    auto *active = new QCheckBox(S("الحساب نشط", "Account is active"));
    active->setFont(body);
    cardLayout->addWidget(active);
    auto *saveRow = new QHBoxLayout;
    auto *save = staffButton(body, S("احفظ الحساب", "Save account"), true);
    auto *close = staffButton(body, S("إغلاق", "Close"));
    saveRow->addWidget(save);
    saveRow->addWidget(close);
    saveRow->addStretch();
    cardLayout->addLayout(saveRow);
    auto *note = makeLabel(QString(), small, kMuted);
    note->setMinimumHeight(note->fontMetrics().height() + 4);
    note->setWordWrap(true);
    cardLayout->addWidget(note);
    layout->addWidget(card);
    card->hide();
    layout->addStretch();

    auto render = [=]() {
        table->setRowCount(0);
        const QString sought = search->text().trimmed();
        for (const auto &value : state->staff) {
            const auto account = value.toObject();
            const QString accountName = account.value(QStringLiteral("name")).toString();
            const QString accountPhone = account.value(QStringLiteral("phone")).toString();
            if (!sought.isEmpty() && !accountName.contains(sought, Qt::CaseInsensitive)
                && !accountPhone.contains(sought)) continue;
            const QString id = account.value(QStringLiteral("staff_id")).toString();
            const bool here = id == state->current.value(QStringLiteral("staff_id")).toString();
            const QString status = here ? S("مسجّل الدخول", "Signed in")
                : account.value(QStringLiteral("active")).toBool() ? S("نشط", "Active")
                                                                    : S("غير نشط", "Inactive");
            const QStringList cells{isolateRuns(accountName), accountPhone,
                                    staffRoleName(account.value(QStringLiteral("role")).toString()), status};
            const int row = table->rowCount();
            table->insertRow(row);
            for (int col = 0; col < cells.size(); ++col) {
                auto *item = new QTableWidgetItem(cells.at(col));
                item->setData(Qt::UserRole, id);
                // The name sits on the reading edge like every other name in the
                // program, and its heading is there with it; the figures are
                // centred. Centred too, the name was 59 pixels from its heading.
                if (col > 0)
                    item->setTextAlignment(Qt::AlignCenter);
                table->setItem(row, col, item);
            }
            if (id == state->selected) table->selectRow(row);
        }
        table->setFixedHeight(36 + 34 * qBound(1, table->rowCount(), 5));
        setLeadText(summary, state->staff.isEmpty()
            ? S("أضف حساب المالك أولًا. لا توجد حسابات موظفين بعد.",
                "Add the owner account first. There are no staff accounts yet.")
            : state->current.isEmpty() ? S("لم يسجّل أحد الدخول.", "No one is signed in.")
            : S("الحساب الحالي: ", "Signed in as: ")
                  + isolateRuns(state->current.value(QStringLiteral("name")).toString()));
    };
    auto refresh = [=]() {
        QJsonObject reply;
        QString error;
        if (!serviceCall(dataDir, QStringLiteral("staff_list"), {}, &reply, &error)
            || reply.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
            setLeadText(summary, S("تعذّر تحميل الحسابات.", "Accounts could not be loaded."));
            add->setEnabled(false);
            permissions->setEnabled(false);
            return;
        }
        state->staff = reply.value(QStringLiteral("staff")).toArray();
        state->current = reply.value(QStringLiteral("current")).toObject();
        state->permissions = reply.value(QStringLiteral("permissions")).toObject();
        permissions->setVisible(!state->current.isEmpty());
        render();
    };
    auto show = [=](const QJsonObject &account) {
        const bool first = state->staff.isEmpty();
        state->selected = account.value(QStringLiteral("staff_id")).toString();
        setLeadText(title, first ? S("حساب المالك", "Owner account") : account.isEmpty()
            ? S("حساب جديد", "New account")
            : isolateRuns(account.value(QStringLiteral("name")).toString()));
        name->setText(account.value(QStringLiteral("name")).toString());
        phone->setText(account.value(QStringLiteral("phone")).toString());
        const QString roleId = account.value(QStringLiteral("role")).toString(first ? QStringLiteral("owner")
                                                                                     : QStringLiteral("assistant"));
        role->setCurrentIndex(qMax(0, role->findData(roleId)));
        const bool own = !state->selected.isEmpty()
                         && state->selected == state->current.value(QStringLiteral("staff_id")).toString();
        role->setEnabled(!first && !own);
        active->setChecked(account.isEmpty() || account.value(QStringLiteral("active")).toBool());
        active->setEnabled(!first && !own);
        pin->clear();
        pin->setPlaceholderText(account.isEmpty() ? S("٤ إلى ٨ أرقام", "4 to 8 digits")
            : S("اتركه فارغًا للاحتفاظ بالرمز", "Leave blank to keep the PIN"));
        setNoteLine(note, QString());
        add->setStyleSheet(neutralStyle);
        card->show();
    };
    QObject::connect(search, &QLineEdit::textChanged, page, [=]() { render(); });
    QObject::connect(add, &QPushButton::clicked, page, [=]() { table->clearSelection(); show({}); name->setFocus(); });
    QObject::connect(table, &QTableWidget::cellClicked, page, [=](int row, int) {
        if (!table->item(row, 0)) return;
        const QString id = table->item(row, 0)->data(Qt::UserRole).toString();
        for (const auto &entry : state->staff)
            if (entry.toObject().value(QStringLiteral("staff_id")).toString() == id) { show(entry.toObject()); break; }
    });
    QObject::connect(permissions, &QPushButton::clicked, page, [=]() {
        editStaffPermissions(page, body, small, dataDir, state->permissions);
        refresh();
    });
    QObject::connect(close, &QPushButton::clicked, page, [=]() {
        pin->clear();
        card->hide();
        add->setStyleSheet(primaryStyle);
    });
    QObject::connect(save, &QPushButton::clicked, page, [=]() {
        const bool first = state->staff.isEmpty();
        QJsonObject fields{{QStringLiteral("staff_id"), state->selected},
                           {QStringLiteral("name"), name->text()}, {QStringLiteral("phone"), phone->text()},
                           {QStringLiteral("pin"), pin->text()}, {QStringLiteral("role"), role->currentData().toString()},
                           {QStringLiteral("active"), active->isChecked()}};
        QJsonObject reply;
        QString error;
        const bool okay = serviceCall(dataDir, QStringLiteral("staff_save"), fields, &reply, &error)
                          && reply.value(QStringLiteral("status")).toString() == QLatin1String("ok");
        if (okay) {
            if (first) { pin->clear(); card->hide(); onFirstOwner(); return; }
            show(reply.value(QStringLiteral("staff")).toObject());
            refresh();
            setNoteLine(note, S("حُفظ الحساب.", "Account saved."));
            return;
        }
        const QString reason = reply.value(QStringLiteral("reason")).toString();
        if (reason == QLatin1String("staff-name-required"))
            setNoteLine(note, S("اكتب الاسم.", "Enter a name."));
        else if (reason.startsWith(QLatin1String("staff-name-taken")))
            setNoteLine(note, S("هذا الاسم مسجّل بالفعل.", "This name is already in use."));
        else if (reason == QLatin1String("staff-pin-required") || reason == QLatin1String("staff-bad-pin"))
            setNoteLine(note, S("رمز الدخول من ٤ إلى ٨ أرقام.", "The PIN must be 4 to 8 digits."));
        else if (reason == QLatin1String("staff-last-owner"))
            setNoteLine(note, S("يجب أن يبقى حساب مالك نشط.", "At least one owner account must remain active."));
        else setNoteLine(note, S("لم يُحفظ الحساب.", "Account could not be saved."));
    });
    refresh();
    return page;
}


// Help and support, as a page rather than a box. What the shop needs when
// something goes wrong is the version, where its data is, where the log is, and
// a way to open that folder without hunting through Windows. The paths are
// whole: a shortened path a man cannot follow is decoration.
QWidget *buildHelp(const QFont &heading, const QFont &body, const QFont &small,
                   const QString &dataDir, const Handshake &handshake)
{
    Q_UNUSED(heading)
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 8, 18, 8);
    layout->setSpacing(8);

    const QString dataFolder = QFileInfo(dataDir).absoluteFilePath();
    const QString logFile = QDir(dataFolder).filePath(QStringLiteral("dawak_gui.log"));

    auto card = [&](const QString &title) {
        auto *box = new QWidget;
        styleBox(box, QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px;")
                           .arg(kPanel.name(), kRule.name()));
        auto *boxLayout = new QVBoxLayout(box);
        boxLayout->setContentsMargins(14, 10, 14, 10);
        boxLayout->setSpacing(4);
        boxLayout->addWidget(makeLabel(title, body, kInk));
        return qMakePair(box, boxLayout);
    };
    // A path is Latin text with a fixed order: it keeps its own direction and
    // sits beside its caption, on the right in Arabic and on the left in
    // English, so the eye reads "the log" and then the file it means.
    auto pathLabel = [small](const QString &value) {
        auto *label = new QLabel(value);
        label->setFont(small);
        label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(kInk.name()));
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setAlignment((g_lang == Lang::Arabic ? Qt::AlignRight : Qt::AlignLeft)
                            | Qt::AlignVCenter);
        return label;
    };
    auto openButton = [page, body](const QString &folder) {
        auto *open = staffButton(body, S("افتح المجلد", "Open the folder"));
        open->setMinimumHeight(28);
        QObject::connect(open, &QPushButton::clicked, page, [folder]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
        });
        return open;
    };

    auto first = card(S("البرنامج", "This program"));
    auto row = [&](const QString &caption, QWidget *value, QWidget *button) {
        auto *line = new QHBoxLayout;
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(8);
        line->addWidget(makeLabel(caption, small, kMuted), 0);
        line->addWidget(value, 1);
        if (button)
            line->addWidget(button, 0);
        first.second->addLayout(line);
    };
    // The version and the source it was built from, side by side: a file
    // published later carries another version in its own name, so the number
    // here is how he can tell which one he is running.
    row(S("الإصدار", "Version"),
        makeLabel(ltrIsolate(QString::fromStdString(dawak::domain::version_string()))
                      + QStringLiteral(" · ")
                      + ltrIsolate(QString::fromStdString(dawak::domain::source_revision())),
                  body, kInk),
        nullptr);
    row(S("مجلد البيانات", "Data folder"), pathLabel(dataFolder), nullptr);
    // A shop that answered "no" to the older folder is told where it still is,
    // so the answer can be changed by a person later instead of being lost.
    {
        const QString legacy = dawak::legacyDataFolder();
        if (!legacy.isEmpty()
            && QFileInfo(legacy).absoluteFilePath() != QFileInfo(dataFolder).absoluteFilePath()) {
            row(S("بيانات سابقة", "Earlier data"),
                makeLabel(S("في مجلد آخر لم يُفتح: ", "In another folder, not opened: ")
                              + ltrIsolate(QFileInfo(legacy).absoluteFilePath()),
                          small, kMuted),
                nullptr);
        }
    }
    row(S("ملف السجل", "The program's log"), pathLabel(logFile), nullptr);
    row(S("خدمة البيانات", "Data service"),
        makeLabel(handshake.ok ? S("متصلة", "connected") : S("غير متصلة", "not connected"),
                  body, handshake.ok ? kInk : QColor(QStringLiteral("#B4232F"))),
        nullptr);
    // One button, under the paths it belongs to, on the side the captions sit:
    // the log lives in that folder too, so one press reaches both files.
    auto *openLine = new QHBoxLayout;
    openLine->setContentsMargins(0, 4, 0, 0);
    openLine->setSpacing(8);
    auto *openFolder = openButton(dataFolder);
    openFolder->setText(S("افتح مجلد البيانات", "Open the data folder"));
    openLine->addWidget(openFolder, 0);
    openLine->addStretch(1);
    first.second->addLayout(openLine);
    layout->addWidget(first.first);

    // The one thing he will have to do himself if the program will not open:
    // open that folder and send the newest log file. It is worth saying in
    // those words, under the paths, where he will look for it.
    auto second = card(S("إذا لم يفتح البرنامج", "If the program will not start"));
    auto *steps = makeLabel(
        S("افتح المجلد أعلاه وأرسل أحدث ملف فيه إلى الدعم الفني. المجلد: ",
          "Open the folder above and send the newest file in it to whoever supports you. The folder: "),
        small, kMuted);
    steps->setWordWrap(true);
    second.second->addWidget(steps);
    second.second->addWidget(pathLabel(dataFolder));
    layout->addWidget(second.first);

    auto third = card(S("من أين تبدأ", "First steps"));
    const QStringList order{
        S("١. ابدأ ببيانات الصيدلية في الإعدادات.", "1. The shop's details, in Settings."),
        // Where the medicines actually come from: a file, imported on the
        // Products page. "Enter the medicines" sent a new shop looking for a
        // form to type twenty-five thousand rows into.
        S("٢. ثم استورد قائمة الأدوية من ملف: الأدوية، ثم استيراد قائمة الأدوية.",
          "2. Then import the medicine list from a file: Products, then Import the medicine list."),
        S("٣. ثم ابدأ البيع من شاشة البيع.", "3. Selling, from the selling screen.")};
    for (const QString &step : order)
        third.second->addWidget(makeLabel(step, small, kMuted));
    layout->addWidget(third.first);

    // The support line appears only when the shop has filled one in: the
    // program has no number of its own, and a made-up one would send a man to
    // a stranger.
    ShopDetails details;
    QString error;
    if (readShopDetails(dataDir, &details, &error) && !details.supportContact.isEmpty()) {
        auto fourth = card(S("لطلب المساعدة", "Asking for help"));
        auto *contact = makeLabel(details.supportContact, body, kInk);
        contact->setTextInteractionFlags(Qt::TextSelectableByMouse);
        setLeadText(contact, details.supportContact);
        fourth.second->addWidget(contact);
        layout->addWidget(fourth.first);
    }
    layout->addStretch(1);
    return page;
}

bool showStaffSignIn(QWidget *parent, const QFont &body, const QFont &small, const QString &dataDir)
{
    QJsonObject choices;
    QString error;
    if (!serviceCall(dataDir, QStringLiteral("staff_choices"), {}, &choices, &error))
        return false;
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("staffSignInDialog"));
    dialog.setStyleSheet(QStringLiteral("#staffSignInDialog { background: white; border: 1px solid %1; }").arg(kRule.name()));
    const QString title = S("تسجيل الدخول", "Staff sign-in");
    dialog.setWindowTitle(title);
    dialog.setMinimumWidth(340);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 14, 18, 14);
    auto titleFont = body;
    titleFont.setBold(true);
    layout->addWidget(makeLabel(title, titleFont, kInk));
    auto *accounts = new QComboBox;
    accounts->setFont(body);
    // Opens on nobody. The list is alphabetical, so a preselected first row would
    // put one person's name in the box for everyone else and turn a hurried PIN
    // into "check the account and PIN". A shop with a single account is the one
    // case where there is nothing to choose between, so it opens on that.
    accounts->addItem(S("اختر الحساب", "Choose account"), QString());
    for (const auto &value : choices.value(QStringLiteral("staff")).toArray()) {
        const auto user = value.toObject();
        accounts->addItem(user.value(QStringLiteral("name")).toString(), user.value(QStringLiteral("staff_id")));
    }
    if (accounts->count() == 2)
        accounts->setCurrentIndex(1);
    auto *pin = formField(body, S("رمز الدخول", "PIN"));
    pin->setEchoMode(QLineEdit::Password);
    pin->setMaxLength(8);
    // Picking the account is the first half of signing in, so the keyboard goes
    // straight to the PIN afterwards instead of staying on the list.
    QObject::connect(accounts, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog,
                     [pin](int) { pin->setFocus(); });
    accounts->setFixedHeight(pin->height());
    layout->addWidget(makeLabel(S("الحساب", "Account"), small, kMuted));
    layout->addWidget(accounts);
    layout->addWidget(pin);
    auto *note = makeLabel(QString(), small, kMuted);
    note->setMinimumHeight(note->fontMetrics().height() + 4);
    layout->addWidget(note);
    auto *enter = staffButton(body, S("دخول", "Sign in"), true);
    auto *cancel = staffButton(body, S("إلغاء", "Cancel"));
    auto *actions = new QHBoxLayout;
    actions->addWidget(enter);
    actions->addWidget(cancel);
    actions->addStretch();
    layout->addLayout(actions);
    enter->setDefault(true);
    pin->setFocus();
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(enter, &QPushButton::clicked, &dialog, [&]() {
        QJsonObject reply;
        QString failure;
        if (accounts->currentData().toString().isEmpty()) {
            note->setText(S("اختر الحساب أولًا.", "Choose the account first."));
            pin->clear();
            accounts->setFocus();
            return;
        }
        const QJsonObject fields{{QStringLiteral("staff_id"), accounts->currentData().toString()},
                                 {QStringLiteral("pin"), pin->text()}};
        if (serviceCall(dataDir, QStringLiteral("staff_sign_in"), fields, &reply, &failure)
            && reply.value(QStringLiteral("status")).toString() == QLatin1String("ok")) {
            pin->clear();
            dialog.accept();
            return;
        }
        pin->clear();
        note->setText(reply.value(QStringLiteral("reason")).toString() == QLatin1String("staff-pin-wait")
            ? S("محاولات كثيرة. انتظر ١٥ ثانية.", "Too many attempts. Wait 15 seconds.")
            : S("تعذّر الدخول. تحقق من الحساب والرمز.", "Couldn't sign in. Check the account and PIN."));
        pin->setFocus();
    });
    auto *scrim = staffDialogScrim(parent);
    dialog.activateWindow();
    dialog.raise();
    pin->setFocus();
    const bool signedIn = dialog.exec() == QDialog::Accepted;
    delete scrim;
    return signedIn;
}

QWidget *buildEmptyPage(const Section &section, const QFont &heading, const QFont &body)
{
    Q_UNUSED(heading)
    Q_UNUSED(body)
    using namespace preview;
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout;
    // The same inset the built pages carry, so the empty ones line up with them
    // instead of running their card into the window's edge.
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(0);
    page->setLayout(layout);
    // The header strip already names the page, so the page says only what is
    // missing and what it is waiting for, in one card on the canvas rather than
    // in a white field stretched to the window.
    auto *box = card();
    box->setMinimumHeight(170);
    box->setMaximumHeight(170);
    auto *boxLayout = new QVBoxLayout;
    boxLayout->setContentsMargins(24, 20, 24, 20);
    boxLayout->setSpacing(6);
    box->setLayout(boxLayout);
    boxLayout->addStretch(1);
    boxLayout->addWidget(text(S(section.emptyTitle, section.emptyTitleEn),
                              face(16, QFont::DemiBold, true), kInk, Qt::AlignCenter),
                         0);
    auto *bodyLabel = text(S(section.emptyBody, section.emptyBodyEn), face(12), kMutedText,
                           Qt::AlignCenter);
    bodyLabel->setWordWrap(true);
    boxLayout->addWidget(bodyLabel, 0);
    boxLayout->addStretch(1);
    layout->addStretch(1);
    layout->addWidget(box, 0);
    layout->addStretch(1);
    return page;
}

} // namespace

// How many lines each name in the catalogue really takes at the width the till
// gives it, in the faces it is drawn in. Not a count of the names that happen to
// be short: every active medicine, measured with the same font metrics the row
// uses. Run with --measure-names <tsv> --name-width <px> --lang ar|en.
int measureCatalogueNames(const QString &path, const QFont &leadFont, const QFont &secondFont,
                          int width)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning("cannot read %s", qPrintable(path));
        return 1;
    }
    QTextStream in(&file);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    in.setCodec("UTF-8");
#endif
    // A QLabel answers this the way the invoice's own label does. Measuring the
    // text with QFontMetrics instead counts a wrapped rect against the wrong line
    // height: an Arabic name set in the Latin face measured two lines when it
    // draws as one.
    auto linesAt = [width](const QString &text, const QFont &font, int maxLines) {
        QLabel label(isolateRuns(text));
        label.setFont(font);
        label.setWordWrap(true);
        label.setFixedWidth(width);
        // The height of one line is not the primary font's line spacing: an
        // Arabic name in an English window is drawn in the Arabic face, whose
        // line is taller. Measured against the spacing it came out as two lines
        // and every English row was built with room it did not need.
        const int height = label.heightForWidth(width);
        label.setFixedWidth(100000);
        const int oneLine = qMax(1, label.heightForWidth(100000));
        const int lines = qMax(1, qRound(double(height) / double(oneLine)));
        return qMin(lines, maxLines);
    };
    const bool english = g_lang != Lang::Arabic;
    int total = 0;
    int leadTwo = 0;
    int leadThree = 0;
    int secondTwo = 0;
    int secondThree = 0;
    int worstLines = 0;
    QString worstName;
    QString worstId;
    while (!in.atEnd()) {
        const QStringList parts = in.readLine().split(QLatin1Char('\t'));
        if (parts.size() < 2)
            continue;
        const QString nameAr = parts.at(0);
        const QString nameEn = parts.at(1);
        const QString id = parts.value(2);
        if (nameAr.trimmed().isEmpty() && nameEn.trimmed().isEmpty())
            continue;
        const MedicineNames names = medicineNames(nameAr, nameEn, false, english);
        ++total;
        const int lead = linesAt(names.lead, leadFont, 6);
        const int second =
            names.second.trimmed().isEmpty() ? 0 : linesAt(names.second, secondFont, 2);
        if (lead == 2) {
            ++leadTwo;
            if (qEnvironmentVariableIsSet("DAWAK_DEBUG_MEASURE"))
                qInfo("TWOLINE %s %s", qPrintable(id), qPrintable(names.lead));
        }
        if (lead >= 3)
            ++leadThree;
        if (second == 2)
            ++secondTwo;
        if (second >= 3)
            ++secondThree;
        const int all = lead + second;
        if (all > worstLines) {
            worstLines = all;
            worstName = names.lead + QLatin1String(" / ") + names.second;
            worstId = id;
        }
    }
    qInfo("names %d width %d lang %s", total, width, english ? "en" : "ar");
    qInfo("lead two-line %d  lead three-or-more %d", leadTwo, leadThree);
    qInfo("second two-line %d  second three-or-more %d", secondTwo, secondThree);
    qInfo("worst lines %d  id %s  %s", worstLines, qPrintable(worstId), qPrintable(worstName));
    return 0;
}

// The data process the window keeps alive. A shop opens one icon and never sees
// a black window it could close by mistake: the window starts the process when
// it is not answering, and stops it when the window closes.
QString dataProgramPath()
{
    QString path = QCoreApplication::applicationDirPath() + QStringLiteral("/dawak_data");
#ifdef Q_OS_WIN
    path += QStringLiteral(".exe");
#endif
    return path;
}

bool startDataProcess(const QString &dataDir, QProcess *process, QString *error)
{
    const QString program = dataProgramPath();
    if (!QFileInfo::exists(program)) {
        if (error)
            *error = QStringLiteral("no data program beside the window (%1)").arg(program);
        return false;
    }
    process->setProgram(program);
    process->setArguments({QStringLiteral("--serve"), QStringLiteral("--data-dir"), dataDir});
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start();
    if (!process->waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("the data program did not start (%1)").arg(process->errorString());
        return false;
    }
    return true;
}

// Waits for the data process to answer, so the window never opens on a page it
// cannot fill. The budget is what a shop will wait at the start of the day; past
// it the window opens and says on the screen that nothing is being saved.
bool waitForService(const QString &dataDir, int milliseconds)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < milliseconds) {
        if (handshakeWithService(dataDir).ok)
            return true;
        QThread::msleep(120);
    }
    return false;
}

// Qt's own words, corrected.
//
// The file dialog's buttons and column names are not this program's words: Qt
// draws them, and they come from Qt's own Arabic translation. That translation
// has lines nobody writes - "الاسم الملف:" for "File name:" - and a shop that
// has to read a dialog in broken Arabic is a shop that presses Cancel. This
// translator is installed after Qt's, so the strings it knows win and everything
// else falls through to Qt.
class QtWordsCorrected : public QTranslator
{
public:
    QString translate(const char *context, const char *sourceText, const char *disambiguation,
                      int n) const override
    {
        Q_UNUSED(context)
        Q_UNUSED(disambiguation)
        Q_UNUSED(n)
        const QString source = QString::fromUtf8(sourceText);
        static const QHash<QString, QString> words{
            {QStringLiteral("Save"), QStringLiteral("حفظ")},
            {QStringLiteral("&Save"), QStringLiteral("&حفظ")},
            {QStringLiteral("Cancel"), QStringLiteral("إلغاء")},
            {QStringLiteral("&Cancel"), QStringLiteral("&إلغاء")},
            {QStringLiteral("Open"), QStringLiteral("فتح")},
            {QStringLiteral("&Open"), QStringLiteral("&فتح")},
            {QStringLiteral("Look in:"), QStringLiteral("الموقع:")},
            {QStringLiteral("File name:"), QStringLiteral("اسم الملف:")},
            {QStringLiteral("Files of type:"), QStringLiteral("نوع الملف:")},
            {QStringLiteral("File &name:"), QStringLiteral("اسم ال&ملف:")},
            {QStringLiteral("Files of &type:"), QStringLiteral("&نوع الملف:")},
            {QStringLiteral("&Look in:"), QStringLiteral("ال&موقع:")},
            {QStringLiteral("Name"), QStringLiteral("الاسم")},
            {QStringLiteral("Size"), QStringLiteral("الحجم")},
            {QStringLiteral("Type"), QStringLiteral("النوع")},
            {QStringLiteral("Date Modified"), QStringLiteral("تاريخ التعديل")},
            {QStringLiteral("Back"), QStringLiteral("رجوع")},
            {QStringLiteral("Forward"), QStringLiteral("تقدّم")},
            {QStringLiteral("Parent Directory"), QStringLiteral("المجلد الأعلى")},
            {QStringLiteral("Create New Folder"), QStringLiteral("مجلد جديد")},
            {QStringLiteral("List View"), QStringLiteral("عرض قائمة")},
            {QStringLiteral("Detail View"), QStringLiteral("عرض تفصيلي")},
            {QStringLiteral("Computer"), QStringLiteral("جهاز الكمبيوتر")},
            {QStringLiteral("All Files (*)"), QStringLiteral("كل الملفات (*)")},
            {QStringLiteral("Remove"), QStringLiteral("إزالة")},
            {QStringLiteral("Rename"), QStringLiteral("إعادة تسمية")},
            {QStringLiteral("Delete"), QStringLiteral("حذف")},
            {QStringLiteral("OK"), QStringLiteral("حسنًا")},
            {QStringLiteral("&OK"), QStringLiteral("&حسنًا")},
            {QStringLiteral("Yes"), QStringLiteral("نعم")},
            {QStringLiteral("&Yes"), QStringLiteral("&نعم")},
            {QStringLiteral("No"), QStringLiteral("لا")},
            {QStringLiteral("&No"), QStringLiteral("&لا")},
        };
        const auto found = words.constFind(source);
        return found == words.constEnd() ? QString() : found.value();
    }
    bool isEmpty() const override { return false; }
};

// An older AppImage kept the shop's data in its own folder, and the installed
// program opens a different one. Opening the wrong one looks like a shop that
// lost its records, so this asks - once - and only ever opens the older folder
// when the shop says yes. The path is on the question, so the answer is about a
// place and not about a word.
bool askAboutLegacyFolder(const QString &legacy, const QString &chosen)
{
    QWidget window;
    window.setWindowTitle(S("بيانات صيدلية سابقة", "A shop's data from before"));
    window.setStyleSheet(QStringLiteral("background: #FFFFFF;"));
    window.setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    const QFont body = window.font();
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(28, 24, 28, 20);
    layout->setSpacing(12);

    auto *heading = new QLabel(S("وُجدت بيانات صيدلية في مجلد آخر",
                                 "A shop's data was found in another folder"));
    QFont headingFont = body;
    headingFont.setPointSizeF(body.pointSizeF() + 4);
    headingFont.setBold(true);
    heading->setFont(headingFont);
    heading->setStyleSheet(QStringLiteral("color: #0B1F1C; background: transparent;"));
    heading->setWordWrap(true);
    layout->addWidget(heading);

    auto *explain = new QLabel(
        S("نسخة البرنامج السابقة كانت تحفظ البيانات في المجلد التالي، وفيه صيدلية مسجّلة. "
          "هل تفتح تلك الصيدلية؟ إن قلت لا يبقى المجلد كما هو ولا يُحذف منه شيء، ويعمل "
          "البرنامج في مجلد جديد.",
          "An earlier copy of the program kept its data in the folder below, and there is a "
          "shop in it. Open that shop? If you say no, the folder is left exactly as it is and "
          "nothing is deleted from it, and the program works in a new folder."));
    explain->setFont(body);
    explain->setStyleSheet(QStringLiteral("color: #24352F; background: transparent;"));
    explain->setWordWrap(true);
    layout->addWidget(explain);

    auto *oldPath = new QLabel(ltrIsolate(QFileInfo(legacy).absoluteFilePath()));
    oldPath->setFont(body);
    oldPath->setStyleSheet(QStringLiteral("color: #0B1F1C; background: #F3F5F4;"
                                          " border: 1px solid #E1E7E5; border-radius: 8px;"
                                          " padding: 8px;"));
    oldPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    oldPath->setWordWrap(true);
    layout->addWidget(oldPath);

    auto *newPath = new QLabel(S("والمجلد الجديد الذي يعمل فيه البرنامج: ",
                                 "The new folder the program would use: ")
                               + ltrIsolate(QFileInfo(chosen).absoluteFilePath()));
    newPath->setFont(body);
    newPath->setStyleSheet(QStringLiteral("color: #6B7C77; background: transparent;"));
    newPath->setWordWrap(true);
    layout->addWidget(newPath);

    auto *buttons = new QHBoxLayout;
    auto *keepNew = new QPushButton(S("لا، ابدأ بمجلد جديد", "No, start with a new folder"));
    keepNew->setFont(body);
    keepNew->setStyleSheet(QStringLiteral(
        "QPushButton { background: #FFFFFF; color: #003032; border: 1px solid #E1E7E5;"
        " border-radius: 8px; padding: 0 16px; min-height: 34px; }"));
    auto *openOld = new QPushButton(S("نعم، افتح تلك الصيدلية", "Yes, open that shop"));
    openOld->setFont(body);
    openOld->setStyleSheet(QStringLiteral(
        "QPushButton { background: #D7F172; color: #003032; border: 1px solid #D7F172;"
        " border-radius: 8px; padding: 0 18px; min-height: 34px; font-weight: bold; }"));
    buttons->addWidget(keepNew, 0);
    buttons->addStretch(1);
    buttons->addWidget(openOld, 0);
    layout->addLayout(buttons);
    window.setLayout(layout);
    window.resize(640, window.sizeHint().height());
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect available = screen->availableGeometry();
        window.move(available.center() - QPoint(window.width() / 2, window.height() / 2));
    }
    bool openTheOldOne = false;
    QEventLoop wait;
    QObject::connect(openOld, &QPushButton::clicked, &window, [&]() {
        openTheOldOne = true;
        wait.quit();
    });
    QObject::connect(keepNew, &QPushButton::clicked, &window, [&]() { wait.quit(); });
    QObject::connect(&window, &QWidget::destroyed, &wait, &QEventLoop::quit);
    window.show();
    wait.exec();
    window.close();
    return openTheOldOne;
}

// Why the shop's data did not open, said on a screen.
//
// When the data service will not start, the window used to open on a page of
// dashes: the shop saw an empty program with no money in it and no way to tell
// a damaged database from a folder it is not allowed to write in. Those need
// different answers, and one of them - deleting the database - loses the day.
// So the reason the service left behind is put on the screen before anything
// else, with the folder's path on it and one button that opens that folder.
void showStartupFailure(const dawak::shared::ServiceFailure &failure, const QString &dataDir)
{
    QString title;
    QString what;
    QString todo;
    if (failure.code == QLatin1String("database-unreadable")) {
        title = S("ملف بيانات الصيدلية لم يُفتح", "The shop's data file did not open");
        what = S("ملف البيانات تالف، أو ليس ملف قاعدة بيانات. البرنامج لم يقرأ منه ولم يكتب "
                 "فيه شيئًا.",
                 "The data file is damaged, or is not a database at all. The program has not read "
                 "from it or written to it.");
        todo = S("لا تحذف الملف. أرسله كما هو إلى من يدعمك، ثم استعد أحدث نسخة احتياطية من "
                 "مجلد النسخ الاحتياطية في المجلد نفسه.",
                 "Do not delete the file. Send it as it is to whoever supports you, then restore "
                 "the newest backup from the backups folder inside the same folder.");
    } else if (failure.code == QLatin1String("folder-unwritable")) {
        title = S("مجلد البيانات لا يقبل الكتابة", "The data folder cannot be written to");
        what = S("البرنامج لا يستطيع الكتابة في مجلد بياناته، فلا يستطيع تسجيل بيع ولا قراءة "
                 "كتالوج.",
                 "The program cannot write in its data folder, so it cannot record a sale or read "
                 "the catalogue.");
        todo = S("تحقق من صلاحيات المجلد ومن المساحة الحرة على القرص، ثم افتح البرنامج من جديد.",
                 "Check the folder's permissions and the free space on the disk, then open the "
                 "program again.");
    } else if (failure.code == QLatin1String("wal-refused")) {
        title = S("القرص لا يسمح بالكتابة الآمنة", "The disk will not allow safe writing");
        what = S("القرص أو المجلد لا يسمح بالطريقة التي يحفظ بها البرنامج البيانات، وهي الطريقة "
                 "التي تحفظ البيع إذا انقطع التيار.",
                 "The disk or the folder will not allow the way this program saves its data, "
                 "which is the way that keeps a sale when the power goes off.");
        todo = S("انقل مجلد البيانات إلى قرص داخلي، أو اسأل من يدعمك عن نوع المجلد.",
                 "Move the data folder to a disk inside the machine, or ask whoever supports you "
                 "about the kind of folder it is.");
    } else {
        title = S("لم تُفتح بيانات الصيدلية", "The shop's data did not open");
        what = S("البرنامج لم يستطع فتح بياناته، والسبب غير معروف.",
                 "The program could not open its data, and the reason is not known.");
        todo = S("أعد تشغيل البرنامج، فإن تكرر الأمر أرسل هذا المجلد إلى من يدعمك.",
                 "Restart the program; if it keeps happening, send this folder to whoever "
                 "supports you.");
    }

    QWidget window;
    window.setWindowTitle(title);
    window.setStyleSheet(QStringLiteral("background: #FFFFFF;"));
    window.setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    const QFont body = window.font();
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(28, 24, 28, 20);
    layout->setSpacing(12);

    auto *heading = new QLabel(title);
    QFont headingFont = body;
    headingFont.setPointSizeF(body.pointSizeF() + 4);
    headingFont.setBold(true);
    heading->setFont(headingFont);
    heading->setStyleSheet(QStringLiteral("color: #0B1F1C; background: transparent;"));
    heading->setWordWrap(true);
    layout->addWidget(heading);

    for (const QString &line : {what, todo}) {
        auto *label = new QLabel(line);
        label->setFont(body);
        label->setStyleSheet(QStringLiteral("color: #24352F; background: transparent;"));
        label->setWordWrap(true);
        layout->addWidget(label);
    }

    // The folder, in the program's own isolate so a path inside an Arabic
    // sentence keeps its order.
    auto *where = new QLabel(ltrIsolate(QFileInfo(dataDir).absoluteFilePath()));
    where->setFont(body);
    where->setStyleSheet(QStringLiteral("color: #0B1F1C; background: #F3F5F4;"
                                        " border: 1px solid #E1E7E5; border-radius: 8px;"
                                        " padding: 8px;"));
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    where->setWordWrap(true);
    layout->addWidget(where);

    if (!failure.detail.isEmpty()) {
        // The system's own words, labelled as what they are. They are in
        // English because the system wrote them, and they are the one line
        // support will ask for - but a shop should not meet an unlabelled
        // English sentence in an Arabic window and wonder if it is the fault.
        auto *detail = new QLabel(S("تفاصيل للدعم: ", "For support: ")
                                  + ltrIsolate(failure.detail));
        detail->setFont(body);
        detail->setStyleSheet(QStringLiteral("color: #6B7C77; background: transparent;"));
        detail->setWordWrap(true);
        layout->addWidget(detail);
    }

    auto *buttons = new QHBoxLayout;
    auto *openFolder = new QPushButton(S("افتح مجلد البيانات", "Open the data folder"));
    openFolder->setFont(body);
    openFolder->setStyleSheet(QStringLiteral(
        "QPushButton { background: #FFFFFF; color: #003032; border: 1px solid #E1E7E5;"
        " border-radius: 8px; padding: 0 16px; min-height: 34px; }"));
    QObject::connect(openFolder, &QPushButton::clicked, [dataDir]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(dataDir));
    });
    auto *carryOn = new QPushButton(S("متابعة", "Continue"));
    carryOn->setFont(body);
    carryOn->setStyleSheet(QStringLiteral(
        "QPushButton { background: #D7F172; color: #003032; border: 1px solid #D7F172;"
        " border-radius: 8px; padding: 0 18px; min-height: 34px; font-weight: bold; }"));
    QObject::connect(carryOn, &QPushButton::clicked, &window, &QWidget::close);
    buttons->addWidget(openFolder, 0);
    buttons->addStretch(1);
    buttons->addWidget(carryOn, 0);
    layout->addLayout(buttons);
    window.setLayout(layout);
    window.resize(620, window.sizeHint().height());
    // In the middle of the screen: a window with no parent is placed where the
    // window manager decides, and a machine with none put it in the corner.
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect available = screen->availableGeometry();
        window.move(available.center() - QPoint(window.width() / 2, window.height() / 2));
    }
    window.show();
    // Modal to the program, not to the desktop: the window that follows is the
    // one the shop works in, and this one has said its piece.
    QEventLoop wait;
    QObject::connect(&window, &QWidget::destroyed, &wait, &QEventLoop::quit);
    QObject::connect(carryOn, &QPushButton::clicked, &wait, &QEventLoop::quit);
    wait.exec();
    window.close();
}

int main(int argc, char *argv[])
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("dawak_gui"));
    app.setApplicationVersion(QString::fromStdString(dawak::domain::version_string()));

    const QString langArg = argumentValue(argc, argv, QStringLiteral("--lang"), QStringLiteral("ar"));
    g_lang = (langArg == QLatin1String("en")) ? Lang::English : Lang::Arabic;
    app.setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    // Qt's own words - the Save and Cancel of a file dialog, the month names of
    // its calendar - are not the program's words and are not written here. They
    // come from Qt's Arabic translation when it is installed beside the program;
    // without it those few buttons stay in English, which is what the dialog did
    // before this line existed.
    if (g_lang == Lang::Arabic) {
        auto *qtTranslator = new QTranslator(&app);
        const QStringList places{QLibraryInfo::location(QLibraryInfo::TranslationsPath),
                                 QCoreApplication::applicationDirPath()
                                     + QStringLiteral("/translations"),
                                 QCoreApplication::applicationDirPath()};
        for (const QString &place : places) {
            if (qtTranslator->load(QStringLiteral("qt_ar"), place)) {
                app.installTranslator(qtTranslator);
                break;
            }
        }
        // Installed after Qt's own, so the lines corrected here are the ones the
        // dialog draws and the rest still comes from Qt.
        app.installTranslator(new QtWordsCorrected);
    }
    // A container's border and background are meant for the container, not for
    // every label inside it. Qt cascades a widget's stylesheet to its children,
    // so without this rule each label draws its own frame.
    // Every control's resting look is set once, here: a field is white with one
    // hairline and a soft corner, a button is white with the same hairline, and
    // the only filled colour in the program is the lime a main action takes.
    const QString comboArrowSide = (g_lang == Lang::Arabic) ? QStringLiteral("right")
                                                          : QStringLiteral("left");
    QString sheet = QStringLiteral(
        "QLabel { border: none; background: transparent; }"
        "QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateEdit, QPlainTextEdit, QTextEdit {"
        " background: #FFFFFF; border: 1px solid #E9ECEC; border-radius: 8px; padding: 5px 9px;"
        " color: #0B1F1C; selection-background-color: #D7F172; selection-color: #003032; }"
        "QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus,"
        " QDateEdit:focus, QPlainTextEdit:focus { border: 1px solid #003032; }"
        // A number box's two arrows keep Qt's own frame, which is the same hard
        // black corner the combo's cell had. They are given no frame of their
        // own and the field's hairline as a divider, so a number box reads as a
        // field with a stepper rather than as a box that broke.
        "QSpinBox::up-button, QSpinBox::down-button { border: none; background: transparent;"
        " width: 16px; }"
        "QPushButton { background: #FFFFFF; color: #0B1F1C; border: 1px solid #E9ECEC;"
        " border-radius: 8px; padding: 5px 14px; }"
        "QPushButton:hover { background: #F7F7F7; }"
        "QPushButton:pressed { background: #E1E7E5; }"
        "QPushButton:disabled { color: #9AA3AF; }"
        "QCheckBox, QRadioButton { color: #0B1F1C; }"
        "QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }"
        "QScrollBar::handle:vertical { background: #D5DADA; border-radius: 5px; min-height: 24px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar:horizontal { background: transparent; height: 10px; }"
        "QScrollBar::handle:horizontal { background: #D5DADA; border-radius: 5px; min-width: 24px; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }"
        "QToolTip { background: #003032; color: #FFFFFF; border: none; padding: 4px 8px; }");
    // The cell Qt draws for a combo's arrow keeps its own frame - two hard black
    // edges - whatever the field around it is styled to, and a black corner
    // against a hairline reads as a border that broke. The cell is given no
    // frame of its own, only the same hairline as the field on the side facing
    // the text, which in Arabic is the other side. Qt draws no arrow at all once
    // the cell is styled, so the chevron is the one picture in the program and
    // it comes from the assets folder beside the executable. If that file is
    // missing the cell is left alone, so a combo still opens, with the arrow Qt
    // draws itself.
    const QString assetDir = assetsDir();
    QString chevron = assetDir.isEmpty() ? QString()
                                         : assetDir + QStringLiteral("/chevron-down.png");
    chevron.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (!chevron.isEmpty() && QFileInfo::exists(chevron)) {
        sheet += QStringLiteral(
                     "QComboBox::drop-down { border: none; border-%1: 1px solid #E9ECEC;"
                     " width: 22px; }"
                     "QComboBox::down-arrow { image: url(%2); width: 12px; height: 8px; }")
                     .arg(comboArrowSide, chevron);
    }
    app.setStyleSheet(sheet);

    // Not the current directory: a program installed under Program Files is
    // started from anywhere, and the shop's database must not follow the
    // shortcut it was opened from.
    QString dataDir =
        argumentValue(argc, argv, QStringLiteral("--data-dir"), dawak::defaultDataFolder());
    // A folder named on the command line is the shop's own choice and is not
    // questioned. Without one, an older AppImage's folder may hold this shop,
    // and the program asks before opening anything.
    if (!argumentGiven(argc, argv, QStringLiteral("--data-dir"))) {
        QSettings answers(QStringLiteral("DAWAK"), QStringLiteral("dawak"));
        const QString asked = answers.value(QStringLiteral("data/legacy_folder")).toString();
        const QString said = answers.value(QStringLiteral("data/legacy_answer")).toString();
        dawak::LegacyFolderAnswer answer = dawak::LegacyFolderAnswer::NotAsked;
        if (asked == dawak::legacyDataFolder() && said == QLatin1String("open"))
            answer = dawak::LegacyFolderAnswer::OpenIt;
        else if (asked == dawak::legacyDataFolder() && said == QLatin1String("keep"))
            answer = dawak::LegacyFolderAnswer::KeepNew;
        const dawak::DataFolderDecision decision =
            dawak::decideDataFolder(dataDir, dawak::legacyDataFolder(), answer);
        if (decision.ask) {
            const bool openIt = askAboutLegacyFolder(decision.legacyFolder, decision.folder);
            answers.setValue(QStringLiteral("data/legacy_folder"), decision.legacyFolder);
            answers.setValue(QStringLiteral("data/legacy_answer"),
                             openIt ? QStringLiteral("open") : QStringLiteral("keep"));
            answers.sync();
            if (openIt)
                dataDir = decision.legacyFolder;
        } else {
            dataDir = decision.folder;
        }
    }
    g_logDir = QFileInfo(dataDir).absoluteFilePath();
    writeStartLine(QStringLiteral("dawak_gui"));
    // The page the program was asked to open, and the page it is showing now.
    // Both survive a restart for language or sign-in, so signing in from a locked
    // page lands on the page that was asked for rather than back on the Overview,
    // and switching language does not throw away the page he was reading.
    const QString sectionArg = argumentValue(argc, argv, QStringLiteral("--section"), QString());
    QString currentSection = sectionArg;
    // One icon. If nothing is answering on the data folder, the window starts
    // the data process itself and waits for it.
    QProcess dataProcess;
    bool startedDataHere = false;
    Handshake handshake = handshakeWithService(dataDir);
    if (!handshake.ok) {
        QString startError;
        startedDataHere = startDataProcess(dataDir, &dataProcess, &startError);
        if (startedDataHere && waitForService(dataDir, 8000)) {
            handshake = handshakeWithService(dataDir);
            appendLog(QStringLiteral("dawak_gui"), QStringLiteral("the window started the data service"));
        }
        else
            handshake.detail = startedDataHere
                                   ? QStringLiteral("unavailable (started, no answer)")
                                   : QStringLiteral("unavailable (%1)").arg(startError);
    }
    // The service would not start: say why, on a screen, with the folder on it.
    if (!handshake.ok) {
        const dawak::shared::ServiceFailure failure = dawak::shared::readServiceFailure(dataDir);
        if (failure.present)
            showStartupFailure(failure, dataDir);
    }
    QJsonObject staffContext;
    QString staffContextError;
    if (handshake.ok)
        serviceCall(dataDir, QStringLiteral("staff_current"), {}, &staffContext, &staffContextError);
    const QJsonObject currentStaff = staffContext.value(QStringLiteral("current")).toObject();
    const QJsonObject staffPermissions = staffContext.value(QStringLiteral("permissions")).toObject();
    const bool staffConfigured = staffPermissions.value(QStringLiteral("configured")).toBool();
    const bool requireStaffSignIn = staffPermissions.value(QStringLiteral("sign_in_required")).toBool();
    const QString currentRole = currentStaff.value(QStringLiteral("role")).toString();
    const bool isOwner = currentRole == QLatin1String("owner");
    const auto allowedPages = staffPermissions.value(QStringLiteral("roles")).toObject().value(currentRole).toArray();
    const auto mayOpen = [=](int index) {
        if (index < 0 || index >= kSectionCount) return false;
        if (!staffConfigured || isOwner) return true;
        const QString key = staffPageId(index);
        // Help is open to every role, signed in or not: the person whose screen
        // is broken is the one who needs it, and it shows nothing of the shop's
        // trade.
        if (key == QLatin1String("help")) return true;
        if (currentStaff.isEmpty()) return !requireStaffSignIn && key == QLatin1String("selling");
        return key != QLatin1String("employees") && allowedPages.contains(key);
    };
    bool relaunching = false;
    auto restartFor = [&dataDir, &relaunching](Lang language, const QString &section = QString()) {
        QStringList args{QStringLiteral("--data-dir"), dataDir, QStringLiteral("--lang"),
                         language == Lang::Arabic ? QStringLiteral("ar") : QStringLiteral("en")};
        if (!section.isEmpty()) args << QStringLiteral("--section") << section;
        if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args)) {
            // The button is named here, not left to Qt: Qt's own button text is
            // English unless a translation is loaded, so an Arabic window
            // showed "OK" on the one box that appears when the program breaks.
            QMessageBox failed(QMessageBox::Warning, S("تعذّر فتح البرنامج", "Couldn't restart DAWAK"),
                               S("أغلق البرنامج ثم افتحه من جديد.", "Close DAWAK and open it again."),
                               QMessageBox::NoButton, nullptr);
            failed.addButton(S("حسنًا", "OK"), QMessageBox::AcceptRole);
            failed.exec();
            return;
        }
        relaunching = true;
        QCoreApplication::quit();
    };
    if (!currentStaff.isEmpty()) {
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&dataDir, &relaunching]() {
            if (relaunching) return;
            QJsonObject reply;
            QString error;
            serviceCall(dataDir, QStringLiteral("staff_sign_out"), {}, &reply, &error);
        });
    }

    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app,
                     [&dataProcess, &startedDataHere, &dataDir]() {
                         if (!startedDataHere)
                             return;
                         QJsonObject reply;
                         QString error;
                         serviceCall(dataDir, QStringLiteral("shutdown"), {}, &reply, &error);
                         if (!dataProcess.waitForFinished(3000)) {
                             dataProcess.terminate();
                             dataProcess.waitForFinished(2000);
                         }
                     });

    qInfo("service handshake: %s", qPrintable(handshake.detail));
    appendLog(QStringLiteral("dawak_gui"), QStringLiteral("service handshake: ") + handshake.detail);

    // The shop's own details, read once before any page is built. A shop that
    // has filled none in, or a window opened before the service answered, gets
    // the slip this program printed before these fields existed.
    QString shopError;
    // The slip's design is not fatal to read either: a window that cannot read it
    // prints the same defaults the service would have answered with.
    QString designError;
    if (!readDocumentDesigns(dataDir, &designError))
        g_receiptDesign = QJsonObject();
    if (readShopDetails(dataDir, &g_shop, &shopError))
        appendLog(QStringLiteral("dawak_gui"),
                  QStringLiteral("shop details: %1 field(s) filled in")
                      .arg(g_shop.name.isEmpty() ? 0 : 1));
    else
        appendLog(QStringLiteral("dawak_gui"),
                  QStringLiteral("shop details: none read (%1)").arg(shopError));

    const BundledFonts bundled = loadBundledFonts();
    // --icon-sheet draws every section icon at the sizes the row uses, on the
    // band colour, so the set can be looked at as a set without opening a window.
    const QString sheetPath = argumentValue(argc, argv, QStringLiteral("--icon-sheet"), QString());
    g_leanTill = argumentValue(argc, argv, QStringLiteral("--lean-till"), QString()) != QString();
    g_designPreview =
        argumentValue(argc, argv, QStringLiteral("--design-preview"), QString()) != QString();
    if (!sheetPath.isEmpty()) {
        const int cell = 72;
        QPixmap sheet(cell * kSectionCount, cell * 2 + 24);
        sheet.fill(QColor(QStringLiteral("#003032")));
        QPainter painter(&sheet);
        painter.setRenderHint(QPainter::Antialiasing, true);
        for (int index = 0; index < kSectionCount; ++index) {
            const QPixmap big = drawSectionIcon(QString::fromLatin1(kSections[index].id),
                                                QColor(QStringLiteral("#FFFFFF")), 44);
            const QPixmap small = drawSectionIcon(QString::fromLatin1(kSections[index].id),
                                                  QColor(QStringLiteral("#BBD3CC")), 22);
            painter.drawPixmap(index * cell + (cell - 44) / 2, 8, big);
            painter.drawPixmap(index * cell + (cell - 22) / 2, cell, small);
        }
        painter.end();
        const bool saved = sheet.save(sheetPath, "PNG");
        qInfo("icon sheet %s saved=%d", qPrintable(sheetPath), saved ? 1 : 0);
        return saved ? 0 : 1;
    }

    g_arabicFamily = bundled.arabic;
    g_latinFamily = bundled.latin;
    g_poppins = bundled.poppins;
    g_poppinsMedium = bundled.poppinsMedium;
    g_poppinsSemiBold = bundled.poppinsSemiBold;
    QFont base = app.font();
    // Every screen in the shop's own faces: the Latin face first in an English
    // window and the Arabic face first in an Arabic one, with the other behind
    // it. A family list lets each character take the first face that has it, so
    // a line that mixes "1 2 3" with Arabic is set in both without a rule for
    // every label that might.
    // The design's face for the Latin side and Cairo for the Arabic side. An
    // English window sets Poppins first and keeps Cairo behind it, because a
    // medicine's Arabic name still has to draw there; an Arabic window sets
    // Cairo first and keeps Poppins behind it for a Latin name or a figure.
    QStringList baseFamilies;
    if (g_lang == Lang::Arabic) {
        if (!bundled.arabic.isEmpty())
            baseFamilies << bundled.arabic;
        if (!bundled.poppins.isEmpty())
            baseFamilies << bundled.poppins;
        if (!bundled.latin.isEmpty())
            baseFamilies << bundled.latin;
    } else {
        if (!bundled.poppins.isEmpty())
            baseFamilies << bundled.poppins;
        if (!bundled.arabic.isEmpty())
            baseFamilies << bundled.arabic;
        if (!bundled.latin.isEmpty())
            baseFamilies << bundled.latin;
    }
    if (!baseFamilies.isEmpty())
        base.setFamilies(baseFamilies);
    app.setFont(base);

    // --measure-names answers one question with numbers: how many catalogue names
    // reach a second line, and a third, at the width the till gives them.
    const QString measurePath =
        argumentValue(argc, argv, QStringLiteral("--measure-names"), QString());
    if (!measurePath.isEmpty()) {
        QFont leadFont = base;
        leadFont.setPixelSize(dawak::metrics::BodyPx);
        QFont secondFont = base;
        secondFont.setPixelSize(dawak::metrics::SmallPx);
        const int nameWidth = argumentValue(argc, argv, QStringLiteral("--name-width"),
                                            QStringLiteral("605"))
                                  .toInt();
        return measureCatalogueNames(measurePath, leadFont, secondFont, nameWidth);
    }

    // Headings are the body face, set larger and bold.
    // A heading is the design's SemiBold, which is its own file rather than
    // the Regular emboldened by the rasteriser: Poppins ships three weights and
    // the design uses all three.
    auto headingFace = [](QFont font, int pixelSize) {
        font.setPixelSize(pixelSize);
        font.setBold(true);
        if (g_lang == Lang::English && !g_poppinsSemiBold.isEmpty()) {
            QStringList families;
            families << g_poppinsSemiBold;
            if (!g_arabicFamily.isEmpty())
                families << g_arabicFamily;
            font.setFamilies(families);
        }
        return font;
    };
    // One set of type sizes for the whole program, from ui_metrics.h: a screen
    // that wants a bigger word asks for a heading, it does not invent a size.
    QFont brand = headingFace(base, dawak::metrics::BrandPx);
    QFont heading = headingFace(base, dawak::metrics::HeadingPx);
    QFont cardFont = headingFace(base, dawak::metrics::BrandPx);
    QFont body = base;
    body.setPixelSize(dawak::metrics::BodyPx);
    QFont small = base;
    small.setPixelSize(dawak::metrics::SmallPx);

    QWidget window;
    window.setWindowTitle(S("دواك - نظام إدارة الصيدلية", "DAWAK - Pharmacy management system"));
    window.setLayoutDirection(g_lang == Lang::Arabic ? Qt::RightToLeft : Qt::LeftToRight);
    // The canvas belongs to the window, not to every widget inside it: a rule on
    // QWidget paints the background of every plain container, which puts a grey
    // block behind anything that is not a card.
    window.setObjectName(QStringLiteral("shell"));
    window.setStyleSheet(QStringLiteral("QWidget#shell { background: %1; } QWidget { color: %2; }")
                             .arg(kPaper.name(), kInk.name()));
    window.setMinimumSize(1024, 700);
    window.resize(1024, 768);

    auto *root = new QVBoxLayout;
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    window.setLayout(root);

    using namespace preview;
    // --- the sidebar ---------------------------------------------------------
    //
    // The design Joa approved on 17 December: one dark column down the leading
    // edge, the shop's name at its head, the pages as icon and label rows, the
    // open page as a lime pill, Settings at the foot. It replaces the band, the
    // tabs and the ribbon, so a page is reached from one list instead of from a
    // strip of tiles that has to be read twice.
    auto *sidebar = new QWidget;
    sidebar->setFixedWidth(176);
    sidebar->setStyleSheet(QStringLiteral("background: %1;").arg(kBand.name()));
    auto *sideLayout = new QVBoxLayout;
    sideLayout->setContentsMargins(12, 18, 12, 14);
    sideLayout->setSpacing(2);
    sidebar->setLayout(sideLayout);

    auto *wordmarkRow = new QWidget;
    auto *wordmarkLayout = new QHBoxLayout;
    wordmarkLayout->setContentsMargins(8, 0, 0, 0);
    wordmarkLayout->setSpacing(6);
    wordmarkRow->setLayout(wordmarkLayout);
    auto *brandName = text(g_shop.name,
                           face(19, QFont::DemiBold, true), QColor(QStringLiteral("#FFFFFF")));
    // The shop's name is his to type, and the sidebar is 176 pixels wide. A
    // name that does not fit wraps onto a second line; it does not lose its
    // first letter to the edge, which is what "صيدلية تجريبية" was doing on
    // every page - the sidebar said "ميدلية تجريبية" while the header two
    // inches away said the whole name.
    brandName->setWordWrap(true);
    brandName->setMinimumWidth(0);
    // The name's own height comes from its glyph box, in whichever language it
    // is written. With the vertical policy left to the label, the row was given
    // less height than the letters needed and the overflow went upwards: the
    // top of the name was cut off by the window's edge while the dot beside it
    // sat whole.
    brandName->setMinimumHeight(brandName->fontMetrics().height() + 2);
    brandName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::MinimumExpanding);
    // The name takes every pixel the row has. The stretch that used to sit after
    // the dot was splitting the row with the label, so the name was given half
    // the sidebar and lost its last letter - in English only, because the same
    // glyphs are a few pixels wider there. The dot follows the text instead.
    wordmarkLayout->addWidget(brandName, 1);
    auto *limeDot = new QWidget;
    limeDot->setFixedSize(7, 7);
    limeDot->setStyleSheet(QStringLiteral("background: %1; border-radius: 3px;").arg(kPrimary.name()));
    wordmarkLayout->addWidget(limeDot, 0, Qt::AlignBottom);
    sideLayout->addWidget(wordmarkRow);
    sideLayout->addWidget(text(S("صيدلية", "Pharmacy"), face(11), QColor(QStringLiteral("#8FB3AA"))));
    sideLayout->addSpacing(16);

    const QColor navInk(QStringLiteral("#BBD3CC"));
    QVector<QToolButton *> navButtons(kSectionCount, nullptr);
    auto navRow = [&](int section, int icon, const char *ar, const char *en) {
        auto *button = new QToolButton;
        button->setText(S(ar, en));
        button->setFont(face(12, QFont::Medium, false, true));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setIconSize(QSize(18, 18));
        button->setIcon(QIcon(navIcon(icon, navInk)));
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(34);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setStyleSheet(QStringLiteral(
                                  "QToolButton { background: transparent; border: none;"
                                  " border-radius: 10px; padding: 0 10px; color: %1; }"
                                  "QToolButton:hover { background: rgba(255,255,255,0.08); }"
                                  "QToolButton:checked { background: %2; color: %3; }")
                                  .arg(navInk.name(), kPrimary.name(), kOnPrimary.name()));
        // The icon takes the row's ink with it: lime behind, so the mark is the
        // dark teal; on the dark column, the pale one.
        QObject::connect(button, &QToolButton::toggled, button, [button, icon](bool on) {
            button->setIcon(QIcon(navIcon(icon, on ? kAccent : QColor(QStringLiteral("#BBD3CC")))));
        });
        navButtons[section] = button;
        sideLayout->addWidget(button);
        return button;
    };
    navRow(0, 0, "نظرة عامة", "Overview");
    navRow(1, 1, "البيع", "Selling");
    navRow(2, 2, "الأدوية", "Products");
    navRow(3, 3, "المخزون", "Stock");
    navRow(6, 4, "العملاء", "Customers");
    navRow(7, 5, "المالية", "Finance");
    navRow(8, 6, "التقارير", "Reports");
    sideLayout->addSpacing(14);
    navRow(4, 10, "المشتريات", "Purchasing");
    navRow(5, 11, "الموردون", "Suppliers");
    navRow(10, 12, "التوصيل", "Delivery");
    navRow(9, 13, "الموظفون", "Employees");
    navRow(12, 14, "الطباعة", "Printing");
    sideLayout->addStretch(1);

    // Help sits under the pages and above Settings, and it is a page like the
    // rest: the version, where the data and the log are, and the first steps.
    navRow(13, 7, "المساعدة", "Help and support");
    navRow(11, 8, "الإعدادات", "Settings");

    // --- the header strip ----------------------------------------------------
    //
    // The page's own name and a grey line under it on the leading edge; the
    // search, the clock, the language and the shop on the trailing edge.
    auto *bodyColumn = new QWidget;
    auto *bodyLayout = new QVBoxLayout;
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);
    bodyColumn->setLayout(bodyLayout);

    auto *headerStrip = new QWidget;
    auto *headerLayout = new QHBoxLayout;
    headerLayout->setContentsMargins(22, 14, 22, 10);
    headerLayout->setSpacing(12);
    headerStrip->setLayout(headerLayout);
    bodyLayout->addWidget(headerStrip, 0);

    auto *titleBox = new QWidget;
    auto *titleLayout = new QVBoxLayout;
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(1);
    titleBox->setLayout(titleLayout);
    // Elided, not wrapped and not clipped: the header is one line in a strip
    // that has four other things in it, and a page title that pushes the strip
    // wider than the window is a strip that is cut off at the edge.
    auto *titleLabel = new ElidedLabel(QString(), face(18, QFont::DemiBold, true), kInk);
    auto *subtitleLabel = new ElidedLabel(QString(), face(12), kMuted);
    titleLayout->addWidget(titleLabel, 0);
    titleLayout->addWidget(subtitleLabel, 0);
    headerLayout->addWidget(titleBox, 0);
    headerLayout->addStretch(1);

    // There is no search in the top bar. The only search for medicines is the
    // till's own field, on the page where the medicines are sold: a second box
    // in the bar either said "search a medicine" on a page that had none, or
    // stood directly above the till's field saying the same thing twice.

    auto *clockLabel = text(QString(), face(12), kMuted);
    headerLayout->addWidget(clockLabel, 0);
    auto updateClock = [clockLabel]() {
        const QDateTime now = QDateTime::currentDateTime();
        QString datePart;
        if (g_lang == Lang::Arabic) {
            const QLocale arabic(QLocale::Arabic, QLocale::Egypt);
            datePart = arabic.dayName(now.date().dayOfWeek(), QLocale::ShortFormat)
                       + QStringLiteral("، ") + QString::number(now.date().day()) + QStringLiteral(" ")
                       + arabic.monthName(now.date().month(), QLocale::LongFormat)
                       + QStringLiteral(" ") + QString::number(now.date().year());
        } else {
            datePart = now.toString(QStringLiteral("ddd, dd MMM yyyy"));
        }
        clockLabel->setText(datePart + QStringLiteral("  ") + now.toString(QStringLiteral("HH:mm")));
    };
    updateClock();
    auto *clockTimer = new QTimer(&window);
    clockTimer->setInterval(20000);
    QObject::connect(clockTimer, &QTimer::timeout, &window, updateClock);
    clockTimer->start();

    auto *languageBox = new QWidget;
    auto *languageLayout = new QHBoxLayout;
    languageLayout->setContentsMargins(0, 0, 0, 0);
    languageLayout->setSpacing(0);
    languageBox->setLayout(languageLayout);
    auto makeLanguageButton = [&](const QString &label, bool active) {
        auto *button = new QPushButton(label);
        button->setFont(face(11, QFont::Medium, false, true));
        button->setFlat(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(28);
        button->setStyleSheet(active
                                  ? QStringLiteral("QPushButton { background: %1; color: #FFFFFF;"
                                                   " border: 1px solid %1; border-radius: 14px;"
                                                   " padding: 0 12px; }")
                                        .arg(kAccent.name())
                                  : QStringLiteral("QPushButton { background: #FFFFFF; color: %1;"
                                                   " border: 1px solid %2; border-radius: 14px;"
                                                   " padding: 0 12px; }")
                                        .arg(kMuted.name(), kRule.name()));
        return button;
    };
    auto *arabicButton = makeLanguageButton(QStringLiteral("عربي"), g_lang == Lang::Arabic);
    auto *englishButton = makeLanguageButton(QStringLiteral("English"), g_lang == Lang::English);
    auto switchLanguage = [restartFor, &currentSection](Lang target) {
        if (target != g_lang) restartFor(target, currentSection);
    };
    QObject::connect(arabicButton, &QPushButton::clicked, &window,
                     [switchLanguage]() { switchLanguage(Lang::Arabic); });
    QObject::connect(englishButton, &QPushButton::clicked, &window,
                     [switchLanguage]() { switchLanguage(Lang::English); });
    languageLayout->addWidget(arabicButton);
    languageLayout->addWidget(englishButton);
    headerLayout->addWidget(languageBox, 0);

    // Preserve the shop header before staff setup; after setup the same space
    // shows the account that is actually signed in.
    auto *userRow = new QWidget;
    auto *userLayout = new QHBoxLayout;
    userLayout->setContentsMargins(0, 0, 0, 0);
    userLayout->setSpacing(8);
    userRow->setLayout(userLayout);
    auto *avatar = new QWidget;
    avatar->setFixedSize(32, 32);
    avatar->setStyleSheet(QStringLiteral("background: %1; border-radius: 16px;").arg(kTealMid.name()));
    auto *avatarLayout = new QHBoxLayout;
    avatarLayout->setContentsMargins(0, 0, 0, 0);
    avatar->setLayout(avatarLayout);
    const QString shopInitial =
        g_shop.name.isEmpty() ? QStringLiteral("D") : g_shop.name.left(1).toUpper();
    avatarLayout->addWidget(text(shopInitial, face(12, QFont::Medium, false, true),
                                 QColor(QStringLiteral("#FFFFFF")), Qt::AlignCenter));
    userLayout->addWidget(avatar, 0);
    auto *userText = new QWidget;
    auto *userTextLayout = new QVBoxLayout;
    userTextLayout->setContentsMargins(0, 0, 0, 0);
    userTextLayout->setSpacing(0);
    userText->setLayout(userTextLayout);
    const auto openSignIn = [&window, &dataDir, body, small, restartFor, &currentSection](const QString &section = QString()) {
        if (showStaffSignIn(&window, body, small, dataDir))
            restartFor(g_lang, section.isEmpty() ? currentSection : section);
    };
    if (staffConfigured) {
        const QString account = currentStaff.value(QStringLiteral("name")).toString();
        auto *accountName = new ElidedLabel(isolateRuns(account), face(12, QFont::Medium, false, true), kInk);
        if (!account.isEmpty()) {
            accountName->setMinimumWidth(118);
            userTextLayout->addWidget(accountName);
        }
        auto *accountButton = new QToolButton;
        accountButton->setFont(face(11));
        accountButton->setCursor(Qt::PointingHandCursor);
        accountButton->setStyleSheet(QStringLiteral("QToolButton { color: %1; border: none; padding: 0px; }")
                                         .arg(kAccent.name()));
        accountButton->setText(account.isEmpty() ? S("دخول الموظفين", "Staff sign-in")
                                                : S("تسجيل الخروج", "Sign out"));
        userTextLayout->addWidget(accountButton);
        QObject::connect(accountButton, &QToolButton::clicked, &window, [=, &window]() {
            if (account.isEmpty()) {
                if (!requireStaffSignIn) {
                    QMessageBox confirm(QMessageBox::Question, S("تسجيل الدخول", "Staff sign-in"),
                        S("أي عمل لم تحفظه سيُفقد. هل تريد المتابعة؟", "Unsaved work will be lost. Continue?"),
                        QMessageBox::NoButton, &window);
                    auto *yes = confirm.addButton(S("متابعة", "Continue"), QMessageBox::AcceptRole);
                    confirm.addButton(S("إلغاء", "Cancel"), QMessageBox::RejectRole);
                    confirm.exec();
                    if (confirm.clickedButton() != yes) return;
                }
                openSignIn();
                return;
            }
            QMessageBox confirm(QMessageBox::Question, S("تسجيل الخروج", "Sign out"),
                S("أي عمل لم تحفظه سيُفقد. هل تريد الخروج؟", "Unsaved work will be lost. Sign out?"),
                QMessageBox::NoButton, &window);
            auto *yes = confirm.addButton(S("تسجيل الخروج", "Sign out"), QMessageBox::AcceptRole);
            confirm.addButton(S("إلغاء", "Cancel"), QMessageBox::RejectRole);
            confirm.exec();
            if (confirm.clickedButton() != yes) return;
            QJsonObject reply;
            QString error;
            if (serviceCall(dataDir, QStringLiteral("staff_sign_out"), {}, &reply, &error))
                restartFor(g_lang);
        });
    } else {
        userTextLayout->addWidget(text(g_shop.name,
                                       face(12, QFont::Medium, false, true), kInk));
        userTextLayout->addWidget(text(S("الفرع الرئيسي", "Main branch"), face(11), kMuted));
    }
    userLayout->addWidget(userText, 0);
    headerLayout->addWidget(userRow, 0);

    // --- the pages -----------------------------------------------------------
    // The stack takes the width the sidebar leaves it. Its tallest, widest page
    // does not get to widen the window: a page that does not fit is that page's
    // problem, and each one is built to fit the 848 pixels beside the sidebar.
    auto *stack = new QStackedWidget;
    stack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    // The canvas, painted by the page host so a page that draws no background
    // of its own sits on the design's grey instead of on the palette's default.
    stack->setStyleSheet(QStringLiteral("QStackedWidget { background: %1; }").arg(kPaper.name()));
    for (int index = 0; index < kSectionCount; ++index) {
        const Section &section = kSections[index];
        QWidget *page = nullptr;
        if (!mayOpen(index))
            page = new QWidget;
        else if (QString::fromLatin1(section.id) == QLatin1String("dashboard")) {
            // The dashboard can outgrow a short window: let it scroll rather
            // than squeezing the panels into each other.
            auto *area = new QScrollArea;
            area->setWidgetResizable(true);
            area->setFrameShape(QFrame::NoFrame);
            area->setStyleSheet(QStringLiteral(
                "QScrollArea { background: %1; border: none; }"
                "QScrollArea > QWidget > QWidget { background: %1; }").arg(kPaper.name()));
            QWidget *dashPage = buildDashboardPreview(dataDir, handshake);
            dashPage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            area->setWidget(dashPage);
            area->installEventFilter(new FitPageToViewport(area, dashPage));
            page = area;
        } else if (QString::fromLatin1(section.id) == QLatin1String("pos"))
            page = buildTill(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("inventory"))
            page = buildInventory(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("customers"))
            page = buildCustomers(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("documents"))
            page = buildDocumentDesigner(heading, body, small, dataDir);
        else if (QString::fromLatin1(section.id) == QLatin1String("settings")) {
            // The shop's details and the backup card together are taller than a
            // short window. The page scrolls, the way the dashboard does, rather
            // than squeezing one card's fields into the next card's row: a
            // squeezed page draws its checkbox on top of the field above it.
            auto *area = new QScrollArea;
            area->setWidgetResizable(true);
            area->setFrameShape(QFrame::NoFrame);
            area->setStyleSheet(QStringLiteral(
                "QScrollArea { background: %1; border: none; }"
                "QScrollArea > QWidget > QWidget { background: %1; }").arg(kPaper.name()));
            QWidget *settingsPage =
                buildSettings(heading, body, small, dataDir, brandName, isOwner, requireStaffSignIn);
            settingsPage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
            area->setWidget(settingsPage);
            area->installEventFilter(new FitPageToViewport(area, settingsPage));
            page = area;
        }
        else if (QString::fromLatin1(section.id) == QLatin1String("products"))
            page = buildProducts(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("suppliers"))
            page = buildSuppliers(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("purchasing"))
            page = buildPurchasing(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("finance"))
            page = buildFinance(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("reports"))
            page = buildReports(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("delivery"))
            page = buildDelivery(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("help"))
            page = buildHelp(heading, body, small, dataDir, handshake);
        else if (QString::fromLatin1(section.id) == QLatin1String("employees"))
            page = buildEmployees(heading, body, small, dataDir,
                                  [restartFor]() { restartFor(g_lang, QStringLiteral("employees")); });
        else
            page = buildEmptyPage(section, heading, body);
        stack->addWidget(page);
    }
    auto *locked = new QWidget;
    auto *lockedLayout = new QVBoxLayout(locked);
    lockedLayout->setContentsMargins(18, 14, 18, 14);
    lockedLayout->addStretch();
    lockedLayout->addWidget(makeLabel(currentStaff.isEmpty()
        ? S("سجّل الدخول للمتابعة", "Sign in to continue")
        : S("لا توجد صفحات متاحة لهذا الحساب", "No pages are available for this account"),
        heading, kInk), 0, Qt::AlignHCenter);
    if (currentStaff.isEmpty()) {
        auto *signIn = staffButton(body, S("تسجيل الدخول", "Staff sign-in"), true);
        lockedLayout->addWidget(signIn, 0, Qt::AlignHCenter);
        QObject::connect(signIn, &QPushButton::clicked, locked, [openSignIn]() { openSignIn(); });
    }
    lockedLayout->addStretch();
    const int lockedIndex = stack->addWidget(locked);
    // A strip that says the truth when the data process has stopped answering.
    // A program that looks fine while nothing is being saved is the worst thing
    // we could hand a shop, so the strip sits above every page until the service
    // answers again.
    auto *dataBanner = new QWidget;
    styleBox(dataBanner,
             QStringLiteral("background: #FDECEC; border: 1px solid #F0C4C4; border-radius: 6px;"));
    auto *bannerLayout = new QHBoxLayout;
    bannerLayout->setContentsMargins(16, 8, 16, 8);
    bannerLayout->setSpacing(12);
    auto *bannerLabel =
        makeLabel(QString(), face(12, QFont::DemiBold), QColor(QStringLiteral("#8A1F1F")));
    bannerLabel->setWordWrap(true);
    auto *bannerRetry = new QPushButton(S("أعد المحاولة", "Try again"));
    bannerRetry->setFont(face(12, QFont::DemiBold));
    bannerRetry->setCursor(Qt::PointingHandCursor);
    bannerLayout->addWidget(bannerLabel, 1);
    bannerLayout->addWidget(bannerRetry, 0);
    dataBanner->setLayout(bannerLayout);
    dataBanner->hide();
    bodyLayout->addWidget(dataBanner, 0);
    bodyLayout->addWidget(stack, 1);

    // The page's name and the grey line under it, in the running language. The
    // names are the sidebar's, so the row that was pressed and the title over
    // the page always say the same word.
    auto sectionTitle = [](int index) -> QString {
        switch (index) {
        case 0: return S("نظرة عامة", "Overview");
        case 1: return S("البيع", "Selling");
        case 2: return S("الأدوية", "Products");
        case 3: return S("المخزون", "Stock");
        case 4: return S("المشتريات", "Purchasing");
        case 5: return S("الموردون", "Suppliers");
        case 6: return S("العملاء", "Customers");
        case 7: return S("المالية", "Finance");
        case 8: return S("التقارير", "Reports");
        case 9: return S("الموظفون", "Employees");
        case 10: return S("التوصيل", "Delivery");
        case 11: return S("الإعدادات", "Settings");
        case 12: return S("الطباعة", "Printing");
        case 13: return S("المساعدة والدعم", "Help and support");
        default: return QString();
        }
    };
    auto sectionSubtitle = [](int index) -> QString {
        switch (index) {
        case 0: {
            const QDateTime now = QDateTime::currentDateTime();
            if (g_lang == Lang::Arabic) {
                const QLocale arabic(QLocale::Arabic, QLocale::Egypt);
                return S("اليوم في الصيدلية", "Today at the pharmacy") + QStringLiteral(" · ")
                       + arabic.dayName(now.date().dayOfWeek(), QLocale::LongFormat)
                       + QStringLiteral(" ") + QString::number(now.date().day()) + QStringLiteral(" ")
                       + arabic.monthName(now.date().month(), QLocale::LongFormat);
            }
            return S("اليوم في الصيدلية", "Today at the pharmacy") + QStringLiteral(" · ")
                   + QLocale(QLocale::English).toString(now.date(), QStringLiteral("dddd, d MMMM yyyy"));
        }
        case 1: return S("ابحث عن دواء ثم أضفه إلى الفاتورة",
                         "Search a medicine, then add it to the sale");
        case 2: return S("كتالوج الأدوية", "The medicine catalogue");
        case 3: return S("الرصيد والدفعات وتواريخ الصلاحية",
                         "Stock on hand, batches and expiry dates");
        case 4: return S("فواتير الشراء من الموردين", "Purchase invoices from suppliers");
        case 5: return S("سجل الموردين", "The supplier book");
        case 6: return S("سجل العملاء", "The customer book");
        case 7: return S("المال الداخل والخارج", "Money in and money out");
        case 8: return S("تقارير البيع والمخزون", "Sales and stock reports");
        case 9: return S("حسابات الموظفين", "Staff accounts");
        case 10: return S("طلبات التوصيل", "Delivery orders");
        case 11: return S("بيانات الصيدلية والطابعة والبرنامج",
                          "The shop, the printer and the program");
        case 12: return S("الإيصال والفاتورة", "The slip and the invoice");
        case 13: return S("بيانات البرنامج والمساعدة",
                          "The version, the files, and asking for help");
        default: return QString();
        }
    };
    auto openSection = [navButtons, stack, titleLabel, subtitleLabel, sectionTitle,
                        sectionSubtitle, mayOpen, &currentSection](int index) {
        if (!mayOpen(index)) return;
        stack->setCurrentIndex(index);
        currentSection = QString::fromLatin1(kSections[index].id);
        for (int i = 0; i < navButtons.size(); ++i) {
            if (navButtons[i])
                navButtons[i]->setChecked(i == index);
        }
        titleLabel->setFullText(sectionTitle(index));
        subtitleLabel->setFullText(sectionSubtitle(index));
    };
    for (int index = 0; index < kSectionCount; ++index) {
        if (navButtons[index]) {
            navButtons[index]->setVisible(mayOpen(index));
            QObject::connect(navButtons[index], &QToolButton::clicked, stack,
                             [openSection, index]() { openSection(index); });
        }
    }

    auto *shellRow = new QHBoxLayout;
    shellRow->setContentsMargins(0, 0, 0, 0);
    shellRow->setSpacing(0);
    shellRow->addWidget(sidebar, 0);
    shellRow->addWidget(bodyColumn, 1);
    root->addLayout(shellRow, 1);

    stack->setCurrentIndex(lockedIndex);
    if (staffConfigured) {
        titleLabel->setFullText(S("الموظفون", "Employees"));
        subtitleLabel->setFullText(QString());
    }
    for (int index = 0; index < kSectionCount; ++index)
        if (mayOpen(index)) { openSection(index); break; }
    if (!sectionArg.isEmpty()) {
        for (int index = 0; index < kSectionCount; ++index) {
            if (QString::fromLatin1(kSections[index].id) == sectionArg) {
                openSection(index);
                break;
            }
        }
    }

    // --search fills the till's search field at start, so a capture shows the
    // same result a pharmacist gets after typing.
    const QString searchArg = argumentValue(argc, argv, QStringLiteral("--search"), QString());
    if (!searchArg.isEmpty()) {
        if (auto *field = window.findChild<QLineEdit *>(QStringLiteral("medicineSearch")))
            field->setText(searchArg);
    }

    window.show();
    app.processEvents();

    // The window keeps its data process alive. Every few seconds it asks the
    // service whether it is still there; if it is not, it starts it again, and if
    // it cannot, the strip above the pages says so in plain words.
    // The strip's state is written to the log when it changes, and only then: a
    // shop that calls for help can say when the program stopped saving, and the
    // test that proves the strip works reads the same two lines.
    bool stripShown = false;
    auto watchData = [&dataDir, &dataProcess, &startedDataHere, dataBanner, bannerLabel,
                      &stripShown]() {
        if (handshakeWithService(dataDir).ok) {
            if (stripShown) {
                stripShown = false;
                preview::setServiceState(true);
                appendLog(QStringLiteral("dawak_gui"),
                          QStringLiteral("data service answered: the strip is hidden"));
            }
            dataBanner->hide();
            return;
        }
        if (!startedDataHere || dataProcess.state() != QProcess::Running) {
            QString startError;
            startedDataHere = startDataProcess(dataDir, &dataProcess, &startError);
            if (startedDataHere && waitForService(dataDir, 4000) && handshakeWithService(dataDir).ok) {
                if (stripShown) {
                    stripShown = false;
                    preview::setServiceState(true);
                    appendLog(QStringLiteral("dawak_gui"),
                              QStringLiteral("data service answered: the strip is hidden"));
                }
                dataBanner->hide();
                appendLog(QStringLiteral("dawak_gui"), QStringLiteral("data service started again"));
                return;
            }
        }
        bannerLabel->setText(S(
            "البيانات لا تُحفظ الآن: تعذّر الوصول إلى خدمة البيانات. أغلق البرنامج وافتحه من جديد، "
            "وإن تكرر ذلك أرسل ملف السجل إلى الدعم الفني.",
            "Your data is not being saved now: the data service cannot be reached. Close DAWAK and "
            "open it again, and if it keeps happening send the log file to whoever supports you."));
        if (!stripShown) {
            stripShown = true;
            preview::setServiceState(false);
            appendLog(QStringLiteral("dawak_gui"),
                      QStringLiteral("data service unreachable: the strip is shown"));
        }
        dataBanner->show();
    };
    auto *dataWatch = new QTimer(&app);
    dataWatch->setInterval(5000);
    QObject::connect(dataWatch, &QTimer::timeout, &app, watchData);
    QObject::connect(bannerRetry, &QPushButton::clicked, &app, watchData);
    dataWatch->start();
    if (!handshake.ok)
        watchData();


    const QString shotPath = argumentValue(argc, argv, QStringLiteral("--screenshot"), QString());
    if (!shotPath.isEmpty()) {
        QTimer::singleShot(500, &app, [&window, &shotPath]() {
            const QPixmap shot = window.grab();
            const bool saved = !shot.isNull() && shot.save(shotPath, "PNG");
            qInfo("screenshot %s saved=%d", qPrintable(shotPath), saved ? 1 : 0);
            QCoreApplication::exit(saved ? 0 : 1);
        });
        return app.exec();
    }
    return app.exec();
}
