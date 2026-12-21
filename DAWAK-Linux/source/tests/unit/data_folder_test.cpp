// Which folder the shop's data comes from, when an older AppImage left one.
//
// The AppImage's launcher used to name the folder itself in lower case, while
// the installed program names it DAWAK. A shop that used the AppImage and then
// installed the .deb would open an empty program and think its records were
// gone. The answer is a question, asked once, that only ever opens the older
// folder when the shop says yes.
#include "dawak/data_location.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QTemporaryDir>

#include <cstdio>

namespace {

int g_failures = 0;

void check(bool condition, const QString &what, const QString &detail = QString())
{
    if (condition) {
        std::printf("ok   %s\n", qPrintable(what));
    } else {
        std::printf("FAIL %s%s%s\n", what.toUtf8().constData(), detail.isEmpty() ? "" : " - ",
                    detail.toUtf8().constData());
        ++g_failures;
    }
}

void writeDatabase(const QString &folder)
{
    QDir().mkpath(folder);
    QFile file(QDir(folder).filePath(QStringLiteral("dawak.db")));
    if (file.open(QIODevice::WriteOnly))
        file.write("not a real database, only a file with the name");
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using dawak::DataFolderDecision;
    using dawak::LegacyFolderAnswer;
    using dawak::decideDataFolder;

    QTemporaryDir work;
    const QString chosen = QDir(work.path()).filePath(QStringLiteral("DAWAK"));
    const QString legacy = QDir(work.path()).filePath(QStringLiteral("dawak"));

    // --- no older folder: nothing to ask ------------------------------------
    {
        const DataFolderDecision decision =
            decideDataFolder(chosen, QString(), LegacyFolderAnswer::NotAsked);
        check(decision.folder == chosen && !decision.ask,
              "with no older folder the program uses the one it chose");
    }

    // --- an older folder that holds nothing: nothing to ask -----------------
    {
        QDir().mkpath(legacy);
        const DataFolderDecision decision =
            decideDataFolder(chosen, QString(), LegacyFolderAnswer::NotAsked);
        check(!decision.ask, "an empty older folder is not a shop and is not asked about");
    }

    // --- an older folder with a database, and the shop has not been asked ---
    {
        writeDatabase(legacy);
        const DataFolderDecision decision =
            decideDataFolder(chosen, legacy, LegacyFolderAnswer::NotAsked);
        check(decision.ask, "an older folder with a database in it raises the question");
        check(decision.legacyFolder == legacy, "and the question is about that folder",
              decision.legacyFolder);
        check(decision.folder == chosen,
              "the program does not open the older shop before it is told to");
    }

    // --- the shop said yes --------------------------------------------------
    {
        const DataFolderDecision decision =
            decideDataFolder(chosen, legacy, LegacyFolderAnswer::OpenIt);
        check(decision.folder == legacy && !decision.ask,
              "saying yes opens the older shop, and does not ask again");
    }

    // --- the shop said no ---------------------------------------------------
    {
        const DataFolderDecision decision =
            decideDataFolder(chosen, legacy, LegacyFolderAnswer::KeepNew);
        check(decision.folder == chosen && !decision.ask,
              "saying no keeps the program's own folder, and does not ask again");
        check(QFile::exists(QDir(legacy).filePath(QStringLiteral("dawak.db"))),
              "and the older folder is left exactly where it was");
    }

    // --- the program's own folder already holds a shop ----------------------
    {
        writeDatabase(chosen);
        const DataFolderDecision decision =
            decideDataFolder(chosen, legacy, LegacyFolderAnswer::NotAsked);
        check(decision.folder == chosen && !decision.ask,
              "a program that already has a shop does not go looking for another one");
    }

    std::printf("%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
