// DAWAK desktop - build-pipeline smoke test.
//
// This is a test program, not the application. Its job is to fail the build when
// the Windows toolchain or Arabic rendering is broken:
//
//   dawak_smoke.exe --selftest <output-dir> [--font <ttf>]
//
// Exit codes: 0 pass, 1 a check failed, 2 bad command line, 3 the output folder
// could not be created, 4 the log file could not be opened, 5 the font given on
// the command line does not exist.
//
// It exits 0 only when all of these hold:
//   - the bundled Arabic font loads and is the font actually resolved for the text,
//   - the Arabic line is shaped, proved by a pixel check on a dotless word,
//   - the Arabic label itself puts ink on the page,
//   - the window was rendered and saved as a PNG.
// selftest.log is written line by line, so a crash still leaves evidence behind.

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QMutex>
#include <QMutexLocker>
#include <QOperatingSystemVersion>
#include <QPalette>
#include <QPixmap>
#include <QRawFont>
#include <QRect>
#include <QSysInfo>
#include <QVBoxLayout>
#include <QWidget>
#include <QtGlobal>

#include <cstdio>
#include <vector>

namespace {

QMutex g_logMutex;
QFile g_logFile;
QString g_lastMessage;
bool g_logWriteFailed = false;
qint64 g_bytesWritten = 0;
QString g_firstWriteFailure;

// Written to the log file straight away, so a crash later still leaves the
// lines up to that point behind for the workflow to print. Qt can call the
// message handler from any thread, so every write goes through the mutex, and a
// short write is remembered with its details instead of being ignored.
void note(const QString &line)
{
    QMutexLocker locker(&g_logMutex);
    if (!g_logFile.isOpen())
        return;
    const QByteArray bytes = line.toUtf8() + '\n';
    qint64 total = 0;
    while (total < bytes.size()) {
        const qint64 written = g_logFile.write(bytes.constData() + total, bytes.size() - total);
        if (written <= 0) {
            g_logWriteFailed = true;
            if (g_firstWriteFailure.isEmpty()) {
                g_firstWriteFailure = QStringLiteral("wrote %1 of %2 bytes, then write() returned %3")
                                          .arg(total).arg(bytes.size()).arg(written);
            }
            break;
        }
        total += written;
    }
    g_bytesWritten += total;
    g_logFile.flush();
}

// Read under the same lock the writer uses, so the flag cannot be read torn.
bool logFailed()
{
    QMutexLocker locker(&g_logMutex);
    return g_logWriteFailed;
}

// What the file actually holds, against what was handed to it. This is the
// check that means something; write() alone can report a short count on a
// buffered device without anything being lost.
bool logSizeMatches()
{
    QMutexLocker locker(&g_logMutex);
    if (!g_logFile.isOpen())
        return false;
    g_logFile.flush();
    return g_logFile.size() == g_bytesWritten;
}

// Qt's own warnings ("could not load the Qt platform plugin", missing font
// directory) are exactly what we need to see when a runner build fails. Repeats
// are collapsed so one missing font directory does not fill the log.
void messageHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    {
        QMutexLocker locker(&g_logMutex);
        if (msg == g_lastMessage)
            return;
        g_lastMessage = msg;
    }
    note(QStringLiteral("qt[") + QString::number(static_cast<int>(type)) + QStringLiteral("]: ") + msg);
}

struct Options
{
    bool selfTest = false;
    QString outDir;
    QString fontPath;
    QString error;
    bool helpRequested = false;
};

void printUsage()
{
    std::fputs("usage: dawak_smoke [--selftest <output-dir>] [--font <path-to-ttf>] [--help]\n"
               "  --selftest <dir>  run the smoke test, writing selftest.log and\n"
               "                    selftest-screenshot.png into <dir>\n"
               "  --font <file>     the Arabic face to use; must exist\n",
               stderr);
}

// Parsed from raw argv, before QApplication exists, so the log file and the
// message handler are in place for anything Qt says while starting up.
Options parseArgs(int argc, char **argv)
{
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        const auto hasValue = [&]() {
            return i + 1 < argc && !QString::fromLocal8Bit(argv[i + 1]).startsWith(QLatin1String("--"));
        };
        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            opt.helpRequested = true;
            return opt;
        }
        if (arg == QLatin1String("--selftest")) {
            if (!hasValue()) {
                opt.error = QStringLiteral("--selftest needs an output directory");
                return opt;
            }
            opt.selfTest = true;
            opt.outDir = QString::fromLocal8Bit(argv[++i]);
        } else if (arg == QLatin1String("--font")) {
            if (!hasValue()) {
                opt.error = QStringLiteral("--font needs a path to a font file");
                return opt;
            }
            opt.fontPath = QString::fromLocal8Bit(argv[++i]);
        } else {
            opt.error = QStringLiteral("unknown argument: ") + arg;
            return opt;
        }
    }
    return opt;
}

bool familySupportsArabic(const QString &family)
{
    QFont probe(family);
    probe.setPixelSize(14);
    const QRawFont raw = QRawFont::fromFont(probe);
    if (!raw.isValid())
        return false;
    // د و ا ك - the letters used in the test string.
    return raw.supportsCharacter(0x062F) && raw.supportsCharacter(0x0648)
        && raw.supportsCharacter(0x0627) && raw.supportsCharacter(0x0643);
}

// Used only when no font was given on the command line: next to the exe, then
// one and two folders up, so the same binary works from the build tree, the
// installed folder and the repository root.
QString discoverFont()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {appDir + QStringLiteral("/assets/Cairo-Regular.ttf"),
                                    appDir + QStringLiteral("/../assets/Cairo-Regular.ttf"),
                                    appDir + QStringLiteral("/../../assets/Cairo-Regular.ttf")};
    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            return QFileInfo(path).absoluteFilePath();
    }
    return QString();
}

// Bounding box of the ink, in image pixels. Used to refuse a half-drawn word.
QRect inkBounds(const QImage &image)
{
    if (image.isNull() || image.width() == 0 || image.height() == 0)
        return QRect();
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    const QRgb background = rgb.pixel(0, 0);
    int minX = rgb.width();
    int minY = rgb.height();
    int maxX = -1;
    int maxY = -1;
    for (int y = 0; y < rgb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
            const QRgb p = line[x];
            if (qAbs(qRed(p) - qRed(background)) > 40 || qAbs(qGreen(p) - qGreen(background)) > 40
                || qAbs(qBlue(p) - qBlue(background)) > 40) {
                minX = qMin(minX, x);
                maxX = qMax(maxX, x);
                minY = qMin(minY, y);
                maxY = qMax(maxY, y);
            }
        }
    }
    if (maxX < 0)
        return QRect();
    return QRect(QPoint(minX, minY), QPoint(maxX, maxY));
}

// Number of separate ink shapes in the image: 8-connected regions of pixels
// that differ from the page colour. Used to tell joined Arabic (one shape) from
// letters drawn apart (one shape per letter).
int countInkShapes(const QImage &image)
{
    if (image.isNull() || image.width() == 0 || image.height() == 0)
        return 0;
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    const int w = rgb.width();
    const int h = rgb.height();
    const QRgb background = rgb.pixel(0, 0);
    std::vector<char> ink(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            ink[static_cast<size_t>(y) * w + x] =
                (qAbs(qRed(p) - qRed(background)) > 40 || qAbs(qGreen(p) - qGreen(background)) > 40
                 || qAbs(qBlue(p) - qBlue(background)) > 40) ? 1 : 0;
        }
    }
    std::vector<char> seen(static_cast<size_t>(w) * h, 0);
    std::vector<int> stack;
    int shapes = 0;
    for (int i = 0; i < w * h; ++i) {
        if (!ink[i] || seen[i])
            continue;
        ++shapes;
        stack.clear();
        stack.push_back(i);
        seen[i] = 1;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            const int cx = cur % w;
            const int cy = cur / w;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx;
                    const int ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    const int ni = ny * w + nx;
                    if (ink[ni] && !seen[ni]) {
                        seen[ni] = 1;
                        stack.push_back(ni);
                    }
                }
            }
        }
    }
    return shapes;
}

// Share of pixels that differ from the page colour. The page colour is the
// top-left pixel, not an assumed white: a window palette is grey, and comparing
// against white would count the whole background as ink.
double inkRatio(const QImage &image)
{
    if (image.isNull() || image.width() == 0 || image.height() == 0)
        return 0.0;
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    const QRgb background = rgb.pixel(0, 0);
    long long ink = 0;
    for (int y = 0; y < rgb.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = 0; x < rgb.width(); ++x) {
            const QRgb p = line[x];
            if (qAbs(qRed(p) - qRed(background)) > 24 || qAbs(qGreen(p) - qGreen(background)) > 24
                || qAbs(qBlue(p) - qBlue(background)) > 24)
                ++ink;
        }
    }
    return static_cast<double>(ink) / (static_cast<double>(rgb.width()) * rgb.height());
}

} // namespace

int main(int argc, char *argv[])
{
    const Options opt = parseArgs(argc, argv);
    if (opt.helpRequested) {
        printUsage();
        return 0;
    }
    if (!opt.error.isEmpty()) {
        std::fprintf(stderr, "dawak_smoke: %s\n", qPrintable(opt.error));
        printUsage();
        return 2;
    }

    if (opt.selfTest) {
        if (!QDir().mkpath(opt.outDir))
            return 3;
        g_logFile.setFileName(QDir(opt.outDir).filePath(QStringLiteral("selftest.log")));
        // Binary, not QIODevice::Text: text mode translates '\n' to '\r\n' on
        // Windows, and then write() no longer returns the number of bytes handed
        // to it, which makes the short-write check below meaningless.
        if (!g_logFile.open(QIODevice::WriteOnly))
            return 4;
        qInstallMessageHandler(messageHandler);
        note(QStringLiteral("DAWAK desktop smoke test, version ") + QStringLiteral(DAWAK_VERSION));
        note(QStringLiteral("time: ") + QDateTime::currentDateTime().toString(Qt::ISODate));
    }

    // Before QApplication, or Qt has already decided how to scale.
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Dawak Desktop smoke test"));
    app.setApplicationVersion(QStringLiteral(DAWAK_VERSION));
    // The shop reads Arabic. Set once here so every screen inherits it, instead
    // of each widget remembering to flip its own direction.
    app.setLayoutDirection(Qt::RightToLeft);

    note(QStringLiteral("qt built with: ") + QString::fromLatin1(QT_VERSION_STR)
         + QStringLiteral(" (locked baseline ") + QStringLiteral(DAWAK_QT_TAG) + QLatin1Char(')'));
    note(QStringLiteral("qt runtime: ") + QString::fromLatin1(qVersion()));
    note(QStringLiteral("platform plugin: ") + QGuiApplication::platformName());
    note(QStringLiteral("layout direction: ")
         + (app.layoutDirection() == Qt::RightToLeft ? QStringLiteral("right-to-left") : QStringLiteral("left-to-right")));
    note(QStringLiteral("os: ") + QSysInfo::prettyProductName() + QStringLiteral(" / ")
         + QSysInfo::currentCpuArchitecture());
    note(QStringLiteral("os version: ")
         + QString::number(QOperatingSystemVersion::current().majorVersion()) + QLatin1Char('.')
         + QString::number(QOperatingSystemVersion::current().minorVersion()) + QLatin1Char('.')
         + QString::number(QOperatingSystemVersion::current().microVersion()));

    // The Windows 7 install steps beyond the app folder: the Universal C Runtime
    // and the Visual C++ redistributable. If this line says NOT FOUND on a target
    // machine, the app will not start there even though the folder looks complete.
    {
        QStringList crt;
        const QString appDir = QCoreApplication::applicationDirPath();
        if (QFileInfo::exists(appDir + QStringLiteral("/vcruntime140.dll")))
            crt << QStringLiteral("beside the exe");
        const QString sysRoot = qEnvironmentVariable("SystemRoot");
        if (!sysRoot.isEmpty() && QFileInfo::exists(sysRoot + QStringLiteral("/System32/vcruntime140.dll")))
            crt << QStringLiteral("in System32");
        note(QStringLiteral("visual c++ runtime (vcruntime140.dll): ")
             + (crt.isEmpty() ? QStringLiteral("NOT FOUND - the target machine needs the VC++ 2015-2022 redistributable")
                              : crt.join(QStringLiteral(", "))));
    }

    // 1. The font we ship. No fallback: if this fails the test fails, because a
    //    machine font is exactly what we cannot rely on.
    QString bundledFamily;
    QString bundledPath;
    if (!opt.fontPath.isEmpty()) {
        // An explicit path is a promise about which file is used, so a missing
        // file fails instead of quietly finding another copy.
        if (!QFileInfo::exists(opt.fontPath)) {
            note(QStringLiteral("bundled font: the path given on the command line does not exist: ") + opt.fontPath);
            note(QStringLiteral("RESULT: FAIL - the font named with --font was not found"));
            return 5;
        }
        bundledPath = QFileInfo(opt.fontPath).absoluteFilePath();
    } else {
        bundledPath = discoverFont();
    }

    if (bundledPath.isEmpty()) {
        note(QStringLiteral("bundled font: NOT FOUND"));
    } else {
        const int id = QFontDatabase::addApplicationFont(bundledPath);
        const QStringList loaded = QFontDatabase::applicationFontFamilies(id);
        note(QStringLiteral("bundled font: ") + bundledPath);
        note(QStringLiteral("bundled font families: ")
             + (loaded.isEmpty() ? QStringLiteral("NONE - the file did not load") : loaded.join(QStringLiteral(", "))));
        if (!loaded.isEmpty())
            bundledFamily = loaded.first();
    }

    // 2. What the machine itself offers, for the record only.
    const QStringList families = QFontDatabase().families();
    QStringList arabicCapable;
    for (const QString &family : families) {
        if (familySupportsArabic(family))
            arabicCapable << family;
    }
    note(QStringLiteral("system font families: ") + QString::number(families.size()));
    note(QStringLiteral("system fonts with the Arabic letters: ")
         + (arabicCapable.isEmpty() ? QStringLiteral("NONE") : arabicCapable.join(QStringLiteral(", "))));

    // The Arabic the shop actually sees, plus a line with Western digits and a
    // mixed line, because digits and Latin text inside an Arabic line are the
    // part that goes wrong first.
    const QString arabicLine = QString::fromUtf8("دواك - اختبار الطباعة العربية");
    const QString mixedLine = QString::fromUtf8("فاتورة رقم INV-20261216-0001 - 125.50 ج.م");
    const QString englishLine = QStringLiteral("Qt window rendered on this machine");

    QFont arabicFont = app.font();
    if (!bundledFamily.isEmpty())
        arabicFont.setFamily(bundledFamily);
    arabicFont.setPixelSize(30);

    QWidget window;
    window.setWindowTitle(QString::fromUtf8("دواك - اختبار بناء ويندوز"));
    window.setLayout(new QVBoxLayout);
    window.layout()->setContentsMargins(24, 24, 24, 24);
    window.layout()->setSpacing(12);

    auto *titleLabel = new QLabel(arabicLine);
    titleLabel->setFont(arabicFont);
    titleLabel->setAlignment(Qt::AlignCenter);
    window.layout()->addWidget(titleLabel);

    auto *mixedLabel = new QLabel(mixedLine);
    QFont mixedFont = arabicFont;
    mixedFont.setPixelSize(20);
    mixedLabel->setFont(mixedFont);
    mixedLabel->setAlignment(Qt::AlignCenter);
    window.layout()->addWidget(mixedLabel);

    auto *englishLabel = new QLabel(englishLine);
    englishLabel->setAlignment(Qt::AlignCenter);
    window.layout()->addWidget(englishLabel);

    window.resize(720, 320);
    window.show();
    note(QStringLiteral("window device pixel ratio: ") + QString::number(window.devicePixelRatioF()));
    app.processEvents();

    if (!opt.selfTest)
        return app.exec();

    // 3. Which font was actually resolved. A registered family is not enough:
    //    Qt can substitute per glyph, so ask the resolved font what it is,
    //    whether it is exactly the face that was requested, and whether it
    //    covers every Arabic letter the fixture uses.
    const QFontInfo info(arabicFont);
    const QString resolvedFamily = info.family();
    const bool exactMatch = info.exactMatch();
    const bool resolvedIsBundled = !bundledFamily.isEmpty()
        && resolvedFamily.compare(bundledFamily, Qt::CaseInsensitive) == 0;
    const QRawFont resolvedRaw = QRawFont::fromFont(arabicFont);

    // Seven dotless Arabic letters, each of which joins on both sides. Shaped
    // they touch and form one ink shape; drawn apart there are seven.
    const QString joinedWord = QString::fromUtf8("حعصسلمه");

    QString fixtureLetters;
    for (const QChar c : arabicLine + joinedWord) {
        if (c.unicode() >= 0x0600 && c.unicode() <= 0x06FF && !fixtureLetters.contains(c))
            fixtureLetters.append(c);
    }
    QString missingLetters;
    for (const QChar c : fixtureLetters) {
        if (!resolvedRaw.isValid() || !resolvedRaw.supportsCharacter(c))
            missingLetters.append(c);
    }
    const bool coversFixture = resolvedRaw.isValid() && missingLetters.isEmpty();

    note(QStringLiteral("resolved font family: ") + resolvedFamily + QStringLiteral(" (exact match: ")
         + (exactMatch ? QStringLiteral("yes") : QStringLiteral("no")) + QLatin1Char(')'));
    note(QStringLiteral("arabic letters in the fixture: ") + QString::number(fixtureLetters.size())
         + QStringLiteral(", missing from the resolved font: ")
         + (missingLetters.isEmpty() ? QStringLiteral("none") : missingLetters));

    // 4. Shaping. The gate is the pixel check; the width comparison is printed
    //    as a diagnostic only and does not decide pass or fail.
    const QFontMetrics fm(arabicFont);
    const int joined = fm.horizontalAdvance(arabicLine);
    int isolated = 0;
    for (const QChar c : arabicLine)
        isolated += fm.horizontalAdvance(QString(c));
    note(QStringLiteral("diagnostic only, not a pass condition: whole line ") + QString::number(joined)
         + QStringLiteral(" px against ") + QString::number(isolated) + QStringLiteral(" px for the separate letters"));

    QFont wordFont = arabicFont;
    wordFont.setPixelSize(40);
    QLabel wordLabel(joinedWord);
    wordLabel.setFont(wordFont);
    wordLabel.adjustSize();
    QPixmap wordShot(wordLabel.size());
    wordShot.fill(Qt::white);
    wordLabel.render(&wordShot);
    const QImage wordImage = wordShot.toImage();
    const int shapes = countInkShapes(wordImage);
    const double wordInk = inkRatio(wordImage);
    const QRect inkBox = inkBounds(wordImage);
    // One shape, or two if the face separates one of the forms - but only on a
    // page with real ink and a wide ink box, so a half-drawn word cannot pass.
    const bool inkPlausible = wordInk > 0.01 && inkBox.width() > wordShot.width() * 3 / 10;
    const bool lettersJoined = shapes >= 1 && shapes <= 2 && inkPlausible;
    note(QStringLiteral("shaping (pixel check): ") + QString::number(shapes) + QStringLiteral(" separate ink shapes for ")
         + QString::number(joinedWord.size()) + QStringLiteral(" dotless letters that join on both sides; ink ")
         + QString::number(wordInk * 100.0, 'f', 2) + QStringLiteral("%, ink box ")
         + QString::number(inkBox.width()) + QStringLiteral("x") + QString::number(inkBox.height()));

    // 5. The Arabic label on its own, measured on the same pixmap that is saved.
    //    The English line must not be able to make this pass.
    const QColor page = window.palette().color(QPalette::Window);
    QPixmap arabicShot(titleLabel->size());
    arabicShot.fill(page);
    titleLabel->render(&arabicShot);
    const double arabicInk = inkRatio(arabicShot.toImage());
    note(QStringLiteral("arabic label size: ") + QString::number(arabicShot.width()) + QStringLiteral("x")
         + QString::number(arabicShot.height()));
    note(QStringLiteral("ink in the Arabic label: ") + QString::number(arabicInk * 100.0, 'f', 2)
         + QStringLiteral("% of its pixels"));

    // 6. The whole window, saved and measured from the same pixmap, so the file
    //    and the numbers cannot disagree.
    const QString png = QDir(opt.outDir).filePath(QStringLiteral("selftest-screenshot.png"));
    QPixmap windowShot(window.size());
    windowShot.fill(page);
    window.render(&windowShot);
    const bool saved = !windowShot.isNull() && windowShot.save(png, "PNG");
    const double windowInk = inkRatio(windowShot.toImage());
    note(QStringLiteral("screenshot: ") + png + QStringLiteral(" (")
         + QString::number(windowShot.width()) + QStringLiteral("x") + QString::number(windowShot.height())
         + QStringLiteral(", saved=") + (saved ? QStringLiteral("true") : QStringLiteral("false"))
         + QLatin1Char(')'));
    note(QStringLiteral("ink in the window: ") + QString::number(windowInk * 100.0, 'f', 2)
         + QStringLiteral("% of its pixels"));

    const bool fontOk = !bundledFamily.isEmpty() && resolvedIsBundled && exactMatch && coversFixture;
    const bool arabicDrawn = arabicInk > 0.005;
    const bool logOk = !logFailed() && logSizeMatches();
    note(QStringLiteral("check bundled font loaded, resolved and complete: ") + (fontOk ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    note(QStringLiteral("check arabic shaped (pixel): ") + (lettersJoined ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    note(QStringLiteral("check arabic drawn: ") + (arabicDrawn ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    note(QStringLiteral("check screenshot saved: ") + (saved ? QStringLiteral("PASS") : QStringLiteral("FAIL")));
    note(QStringLiteral("check log written: ")
         + (logOk ? QStringLiteral("PASS")
                  : QStringLiteral("FAIL - ") + (g_firstWriteFailure.isEmpty() ? QStringLiteral("the file does not match what was written")
                                                                              : g_firstWriteFailure)));

    const bool pass = fontOk && lettersJoined && arabicDrawn && saved && logOk;
    note(pass ? QStringLiteral("RESULT: PASS")
              : QStringLiteral("RESULT: FAIL - one of the checks above failed"));
    return pass ? 0 : 1;
}
