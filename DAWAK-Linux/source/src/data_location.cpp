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

} // namespace dawak
