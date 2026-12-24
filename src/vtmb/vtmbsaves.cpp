#include "vtmbsaves.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace vtmb
{

namespace
{
  // lies in the copy from the start of the game until everything is in order again
  const QString Marker = "the game is running.txt";

  QStringList files(const QString& dir)
  {
    QStringList l = QDir(dir).entryList(QDir::Files | QDir::Hidden, QDir::Name);
    l.removeAll(Marker);
    return l;
  }

  bool same(const QString& a, const QString& b)
  {
    const QFileInfo x(a), y(b);
    return x.exists() && y.exists() && x.size() == y.size() &&
           x.lastModified() == y.lastModified();
  }

  // under another name first: a full disk must not leave half a save
  bool put(const QString& from, const QString& to)
  {
    const QString temp = to + ".part";
    QFile::remove(temp);
    if (!QFile::copy(from, temp) || QFileInfo(temp).size() != QFileInfo(from).size()) {
      QFile::remove(temp);
      return false;
    }
    if (QFileInfo::exists(to) && !QFile::remove(to)) {
      QFile::remove(temp);
      return false;
    }
    return QFile::rename(temp, to);
  }

  QString freeName(const QString& dir, const QString& file, const QString& note)
  {
    const QFileInfo f(file);
    QString name = f.completeBaseName() + note + "." + f.suffix();
    for (int i = 2; QFileInfo::exists(dir + "/" + name); ++i) {
      name = f.completeBaseName() + note + " " + QString::number(i) + "." + f.suffix();
    }
    return name;
  }
}  // namespace

bool protectSaves(const QString& normal, const QString& copy)
{
  if (!QDir().mkpath(copy)) {
    return false;
  }
  recoverSaves(normal, copy);

  const QStringList now = files(normal);
  for (const QString& f : now) {
    if (!same(normal + "/" + f, copy + "/" + f) && !put(normal + "/" + f, copy + "/" + f)) {
      return false;
    }
  }
  for (const QString& f : files(copy)) {
    if (!now.contains(f, Qt::CaseInsensitive)) {
      QFile::remove(copy + "/" + f);  // the player deleted this save long ago
    }
  }
  QFile m(copy + "/" + Marker);
  return m.open(QIODevice::WriteOnly);
}

QStringList settleSaves(const QString& normal, const QString& copy, const QString& own)
{
  QStringList changed;
  if (!QFileInfo::exists(copy + "/" + Marker)) {
    return changed;
  }
  bool good = true;
  for (const QString& f : files(copy)) {
    const QString real = normal + "/" + f;
    if (same(real, copy + "/" + f)) {
      continue;
    }
    if (QFileInfo::exists(real)) {
      // made while playing this profile
      const QString to = QFileInfo::exists(own + "/" + f) ? freeName(own, f, " (2)") : f;
      if (!put(real, own + "/" + to)) {
        good = false;
        continue;
      }
    }
    good &= put(copy + "/" + f, real);
    changed.push_back(f);
  }
  if (good) {
    QFile::remove(copy + "/" + Marker);
  }
  return changed;
}

QStringList recoverSaves(const QString& normal, const QString& copy)
{
  QStringList kept;
  const QFileInfo marker(copy + "/" + Marker);
  if (!marker.exists()) {
    return kept;
  }
  bool good          = true;
  const QString note = " (before " + marker.lastModified().toString("yyyy-MM-dd") + ")";
  for (const QString& f : files(copy)) {
    const QString real = normal + "/" + f;
    if (same(real, copy + "/" + f)) {
      continue;
    }
    const QString to = QFileInfo::exists(real) ? freeName(normal, f, note) : f;
    good &= put(copy + "/" + f, normal + "/" + to);
    kept.push_back(to);
  }
  if (good) {
    QFile::remove(marker.absoluteFilePath());
  }
  return kept;
}

QStringList namesToHide(const QString& normal, const QString& own)
{
  const QStringList mine = files(own);
  QStringList hide;
  for (const QString& f : files(normal)) {
    if (!mine.contains(f, Qt::CaseInsensitive)) {
      hide.push_back(f);
    }
  }
  return hide;
}

int copySaves(const QString& from, const QString& to)
{
  int n = 0;
  if (QDir().mkpath(to)) {
    for (const QString& f : namesToHide(from, to)) {
      n += put(from + "/" + f, to + "/" + f);
    }
  }
  return n;
}

}  // namespace vtmb
