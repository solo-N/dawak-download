#include "dawak/data_location.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace dawak {

QString defaultDataFolder()
{
    // 1. A database beside the program means this copy has been running from
    //    its own folder and the shop's data is there. Kept, and only if that
    //    folder can be written: an old database inside Program Files is read
    //    only, and a program that cannot write there would fail at the first
    //    sale rather than fall back.
    const QDir beside(QCoreApplication::applicationDirPath());
    if (QFileInfo::exists(beside.filePath(QStringLiteral("dawak.db")))
        && QFileInfo(beside.absolutePath()).isWritable())
        return beside.absolutePath();

    // 2. One per-user folder, named here rather than taken from the running
    //    program's name: the window and the service are two programs, and
    //    asking each for "its" application folder gave them dawak_gui and
    //    dawak_data - two databases in two places, which is the fault this
    //    change exists to remove. GenericDataLocation is per user and writable
    //    wherever the program was installed: ~/.local/share on Linux,
    //    %LOCALAPPDATA% on Windows.
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath();
    return QDir(base).filePath(QStringLiteral("DAWAK"));
}

QString legacyDataFolder()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath();
    const QString old = QDir(base).filePath(QStringLiteral("dawak"));
    if (QFileInfo::exists(QDir(old).filePath(QStringLiteral("dawak.db"))))
        return old;
    return QString();
}

DataFolderDecision decideDataFolder(const QString &chosen, const QString &legacy,
                                    LegacyFolderAnswer answer)
{
    DataFolderDecision decision;
    decision.folder = chosen;
    decision.legacyFolder = legacy;
    // Nothing to ask about: no older folder, or the folder the program chose
    // already holds a shop - a program with a database does not go looking for
    // another one.
    if (legacy.trimmed().isEmpty())
        return decision;
    if (QFileInfo::exists(QDir(chosen).filePath(QStringLiteral("dawak.db"))))
        return decision;
    if (answer == LegacyFolderAnswer::OpenIt)
        decision.folder = legacy;
    else if (answer == LegacyFolderAnswer::NotAsked)
        decision.ask = true;
    return decision;
}

} // namespace dawak
