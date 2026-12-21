// Where the shop's data lives when nobody says otherwise.
//
// Both programs ask this one question, so they cannot answer it differently:
// the window starts the data service and hands it the folder it chose, and a
// service started on its own lands in the same place.
#pragma once

#include <QString>

namespace dawak {

// The folder holding dawak.db, the log, the token and the printed files.
//
// Order, and why:
//   1. A folder that already holds a database beside the program keeps it. That
//      is where every build so far has written, and moving a shop's data out
//      from under it without being asked is worse than any path.
//   2. Otherwise the per-user application folder. This is the case that was
//      broken: the fallback was the process's current directory, so a program
//      installed under Program Files, or started from a shortcut whose working
//      folder is anywhere, either could not write at all or wrote the shop's
//      database into whatever folder happened to be current.
QString defaultDataFolder();

// The folder an older AppImage wrote to, when it exists.
//
// The AppImage's launcher used to name the folder itself, in lower case
// (~/.local/share/dawak), while the installed program names it DAWAK. So a shop
// that used the AppImage has its data one folder away from the one the installed
// program opens, and opening the wrong one looks like a shop that lost its
// records. This returns that folder when it holds a database, and an empty
// string when it does not - the question is only ever asked when there is
// something to open.
QString legacyDataFolder();

// What the shop was asked, and what it said.
enum class LegacyFolderAnswer
{
    NotAsked,
    OpenIt,   // use the old folder's shop
    KeepNew,  // leave it alone; the program keeps the folder it chose
};

struct DataFolderDecision
{
    QString folder;       // where the program should look
    bool ask = false;     // whether the question has to be put to the shop
    QString legacyFolder; // the folder the question is about
};

// The folder to use, and whether the shop has to be asked first. Pure, so a
// test can run every answer without a screen: an older folder is only ever
// opened when the shop says yes, and a "no" is remembered rather than asked
// again on every start.
DataFolderDecision decideDataFolder(const QString &chosen, const QString &legacy,
                                    LegacyFolderAnswer answer);

} // namespace dawak
