// Saves of a profile: nothing may get lost, whatever the game does.
#include "../../src/vtmb/vtmbsaves.h"
#include <QDateTime>
#include <QDir>

static void saves()
{
  QTemporaryDir t;
  const QString n = t.path() + "/normal", c = t.path() + "/copy", o = t.path() + "/own";
  QDir().mkpath(n); QDir().mkpath(o);
  const auto put = [](const QString& f, const char* s, int daysAgo = 0) { QFile x(f); (void)x.open(QIODevice::WriteOnly); x.write(s); x.flush(); if (daysAgo) x.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo), QFileDevice::FileModificationTime); };
  const auto get = [](const QString& f) { QFile x(f); return x.open(QIODevice::ReadOnly) ? QString(x.readAll()) : QString("(none)"); };
  const auto list = [](const QString& d) { return QDir(d).entryList(QDir::Files, QDir::Name).join("|"); };
  const auto reset = [&] { for (auto& d : {n, c, o}) { QDir(d).removeRecursively(); } QDir().mkpath(n); QDir().mkpath(o); put(n + "/quick.sav", "old quick", 5); put(n + "/quick.tga", "picture", 5); put(n + "/a.sav", "a", 9); };

  // nothing happened
  reset(); const auto time = QFileInfo(n + "/a.sav").lastModified();
  CHECK(protectSaves(n, c) && get(c + "/quick.sav") == "old quick" && QFileInfo(c + "/a.sav").lastModified() == time);
  CHECK(settleSaves(n, c, o).isEmpty() && list(n) == "a.sav|quick.sav|quick.tga" && list(o).isEmpty());
  CHECK(settleSaves(n, c, o).isEmpty() && recoverSaves(n, c).isEmpty());
  CHECK(namesToHide(n, o).size() == 3);

  // the game got through to a normal save
  reset(); const auto time2 = QFileInfo(n + "/a.sav").lastModified(); protectSaves(n, c); put(n + "/quick.sav", "new quick"); QFile::remove(n + "/a.sav"); put(o + "/b.sav", "b");
  CHECK(settleSaves(n, c, o) == QStringList({"a.sav", "quick.sav"}));
  CHECK(get(n + "/quick.sav") == "old quick" && get(n + "/a.sav") == "a" && QFileInfo(n + "/a.sav").lastModified() == time2);
  CHECK(get(o + "/quick.sav") == "new quick" && list(o) == "b.sav|quick.sav");

  // same size, another time
  reset(); protectSaves(n, c); put(n + "/quick.sav", "NEW quick"); settleSaves(n, c, o);
  CHECK(get(n + "/quick.sav") == "old quick" && get(o + "/quick.sav") == "NEW quick");

  // the profile has one with this name as well: both stay
  reset(); put(o + "/quick.sav", "mine"); protectSaves(n, c); put(n + "/quick.sav", "new quick"); settleSaves(n, c, o);
  CHECK(get(o + "/quick.sav") == "mine" && get(o + "/quick (2).sav") == "new quick" && get(n + "/quick.sav") == "old quick");

  // the program was gone: both stay
  reset(); protectSaves(n, c); put(n + "/quick.sav", "newer"); QFile::remove(n + "/a.sav");
  const auto back = recoverSaves(n, c);
  CHECK(back.size() == 2 && get(n + "/quick.sav") == "newer" && get(n + "/a.sav") == "a" && get(n + "/" + back.last()) == "old quick" && back.last().startsWith("quick (before 20"));
  CHECK(recoverSaves(n, c).isEmpty());
  // and when the game starts again without a look at it first
  reset(); protectSaves(n, c); put(n + "/quick.sav", "newer"); protectSaves(n, c); settleSaves(n, c, o);
  CHECK(QDir(n).entryList({"quick*.sav"}).size() == 2 && get(n + "/quick.sav") == "newer" && list(o).isEmpty());

  // deleted by the player between two games: stays deleted
  reset(); protectSaves(n, c); settleSaves(n, c, o); QFile::remove(n + "/a.sav"); protectSaves(n, c); settleSaves(n, c, o);
  CHECK(!QFileInfo::exists(n + "/a.sav") && !QFileInfo::exists(c + "/a.sav"));

  // begin with a copy; what is there already stays
  reset(); put(o + "/QUICK.sav", "mine");
  CHECK(copySaves(n, o) == 2 && get(o + "/quick.sav") == "mine" && get(o + "/a.sav") == "a" && namesToHide(n, o).isEmpty());

  // a save that cannot be written now: the copy stays and the next look puts it back
  reset(); protectSaves(n, c); put(n + "/quick.sav", "new quick");
  { QFile lock(n + "/quick.sav"); (void)lock.open(QIODevice::ReadOnly); settleSaves(n, c, o); }
  recoverSaves(n, c);
  bool there = false; for (auto& f : QDir(n).entryList(QDir::Files)) there |= get(n + "/" + f) == "old quick";
  CHECK(there);
  // no place for the copy: says so
  reset(); put(c, "a file in the way"); CHECK(!protectSaves(n, c)); QFile::remove(c);
}
