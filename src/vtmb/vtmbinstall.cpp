#include "vtmbinstall.h"
#include "vtmbfiles.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <Windows.h>
#include <uibase/log.h>
#include <vector>

using namespace MOBase;

namespace vtmb
{

namespace
{
  const QString Group = "BloodlinesSettings";  // in meta.ini

  QByteArray read(const QString& file)
  {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }

  bool write(const QString& file, const QByteArray& bytes)
  {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
  }

  QString key(const QString& path)
  {
    return path.toLower().replace('/', '|');
  }

  QMap<QString, QByteArray> settingsIn(const QString& mod)
  {
    QMap<QString, QByteArray> files;
    const QDir base(mod);
    for (QDirIterator it(mod + "/" + LoaderDir, {"*.ini"}, QDir::Files,
                         QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString path = base.relativeFilePath(it.next());
      if (isSettingsFile(path)) {
        files[path] = read(it.filePath());
      }
    }
    return files;
  }

  // "1.3" from a program file, empty when it does not say
  QString programVersion(const QString& file)
  {
    const std::wstring f = QDir::toNativeSeparators(file).toStdWString();
    std::vector<char> data(::GetFileVersionInfoSizeW(f.c_str(), nullptr));
    VS_FIXEDFILEINFO* v = nullptr;
    UINT size           = 0;
    if (data.empty() ||
        !::GetFileVersionInfoW(f.c_str(), 0, static_cast<DWORD>(data.size()), data.data()) ||
        !::VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&v), &size) || !v) {
      return {};
    }
    QStringList s = {QString::number(HIWORD(v->dwFileVersionMS)),
                     QString::number(LOWORD(v->dwFileVersionMS)),
                     QString::number(HIWORD(v->dwFileVersionLS)),
                     QString::number(LOWORD(v->dwFileVersionLS))};
    while (s.size() > 2 && s.last() == "0") {
      s.removeLast();
    }
    return s.join('.') == "0.0" ? QString() : s.join('.');
  }

  // is what these settings are for still part of the mod?
  bool hasOwner(const QString& mod, const QString& path)
  {
    const QFileInfo f(mod + "/" + path);
    if (path.startsWith(BlseModsDir, Qt::CaseInsensitive)) {
      return QFileInfo(f.absolutePath()).isDir();
    }
    if (f.fileName().compare("blse.ini", Qt::CaseInsensitive) == 0) {
      return QFileInfo::exists(mod + "/Bin/loader/blse.vtm");
    }
    return QFileInfo::exists(f.absolutePath() + "/" + f.completeBaseName() + ".vtm");
  }
}  // namespace

KeptSettings keepSettings(const QString& mod)
{
  KeptSettings k;
  k.edited = settingsIn(mod);
  QSettings meta(mod + "/meta.ini", QSettings::IniFormat);
  meta.beginGroup(Group);
  for (auto it = k.edited.begin(); it != k.edited.end(); ++it) {
    const QByteArray v = meta.value(key(it.key())).toByteArray();
    if (!v.isEmpty()) {
      k.installed[it.key()] = qUncompress(QByteArray::fromBase64(v));
    }
  }
  return k;
}

void finishInstall(const QString& mod, const KeptSettings& kept, QSettings& meta)
{
  const auto fresh = settingsIn(mod);

  // remember what the download brought, to know later what the player changed
  meta.beginGroup(Group);
  for (auto it = fresh.begin(); it != fresh.end(); ++it) {
    if (!kept.edited.contains(it.key()) || kept.edited[it.key()] != it.value()) {
      meta.setValue(key(it.key()), qCompress(it.value(), 9).toBase64());
    }
  }
  meta.endGroup();

  for (auto it = kept.edited.begin(); it != kept.edited.end(); ++it) {
    const QByteArray installed = kept.installed.value(it.key());
    QByteArray result;
    if (fresh.contains(it.key())) {
      result = mergeSettings(fresh[it.key()], installed, it.value());
      if (result == fresh[it.key()]) {
        continue;
      }
    } else if (installed.isEmpty() && hasOwner(mod, it.key())) {
      result = it.value();  // the mod wrote this file itself while the game ran
    } else {
      continue;
    }
    if (write(mod + "/" + it.key(), result)) {
      log::info("kept your settings in {}", it.key());
    } else {
      log::error("your settings in {} could not be kept", it.key());
    }
  }

  // version and author, unless the download came with them ("d2026.1.2" is only its date)
  const QString version = meta.value("version").toString();
  const bool noVersion  = version.isEmpty() || version.startsWith('d');
  const QDir mods(mod + "/" + BlseModsDir);
  const auto folders = mods.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  const QString blse = mod + "/Bin/loader/blse.vtm";
  if (QFileInfo::exists(blse)) {
    if (noVersion && !blseVersion(blse).isEmpty()) {
      meta.setValue("version", blseVersion(blse));
    }
  } else if (folders.isEmpty()) {
    // a .vtm has its version in the file
    const auto vtm =
        QDir(mod + "/" + LoaderDir).entryInfoList({"*.vtm"}, QDir::Files);
    if (noVersion && vtm.size() == 1) {
      const QString v = programVersion(vtm.front().absoluteFilePath());
      if (!v.isEmpty()) {
        meta.setValue("version", v);
      }
    }
  } else if (folders.size() == 1) {
    const auto m = readManifest(mods.filePath(folders.front()));
    if (noVersion && !m.version.isEmpty()) {
      meta.setValue("version", m.version);
    }
    if (meta.value("author").toString().isEmpty() && !m.author.isEmpty()) {
      meta.setValue("author", m.author);
    }
  }

  // Unofficial Patch version from Unofficial_Patch/gameinfo.txt. A total conversion can
  // bring that folder too: the patch's version is not its own then.
  const auto isConversion = [&mod] {
    for (const QString& d : QDir(mod).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (d.compare("Unofficial_Patch", Qt::CaseInsensitive) != 0 &&
          d.compare("Vampire", Qt::CaseInsensitive) != 0 &&
          QFileInfo::exists(mod + "/" + d + "/gameinfo.txt")) {
        return true;
      }
    }
    return false;
  };
  if (noVersion && meta.value("version").toString().isEmpty() && !isConversion()) {
    QFile info(mod + "/Unofficial_Patch/gameinfo.txt");
    if (info.open(QIODevice::ReadOnly)) {
      static const QRegularExpression re("Unofficial Patch ([0-9]+(\\.[0-9]+)*)");
      const auto m = re.match(QString::fromLatin1(info.readAll()));
      if (m.hasMatch()) {
        meta.setValue("version", m.captured(1));
      }
    }
  }

  // no version known: say nothing instead of a date that looks like one
  if (meta.value("version").toString().startsWith('d')) {
    meta.setValue("version", "");
  }
}

}  // namespace vtmb
