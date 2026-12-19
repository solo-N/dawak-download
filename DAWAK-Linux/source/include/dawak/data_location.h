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

} // namespace dawak
