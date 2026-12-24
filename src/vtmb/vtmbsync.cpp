#include "vtmbsync.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <uibase/imodinterface.h>
#include <uibase/imodlist.h>
#include <uibase/imoinfo.h>
#include <uibase/log.h>

using namespace MOBase;

namespace vtmb
{

namespace
{
  // for each profile: BLSE folders switched off one by one, and the order file as this
  // program wrote it last (to notice changes made while it was closed)
  const QString FoldersOffFile = "blse_folders_off.txt";
  const QString LastOrderFile  = "blse_loadorder_last.txt";

  QStringList subfolders(const QString& dir)
  {
    return QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
  }

  // nothing but BLSE mod folders (and a readme) in the mod
  bool holdsOnlyBlseFolders(const QString& mod)
  {
    const auto only = [](const QString& dir, const QString& name) {
      const auto entries =
          QDir(dir).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
      return std::all_of(entries.begin(), entries.end(), [&](const QFileInfo& e) {
        return e.isDir() ? e.fileName().compare(name, Qt::CaseInsensitive) == 0
                         : e.fileName() == "meta.ini" || isDocumentation(e.fileName());
      });
    };
    return only(mod, "Bin") && only(mod + "/Bin", "loader") &&
           only(mod + "/Bin/loader", "blse") && only(mod + "/" + BlseDir, "mods");
  }

  QByteArray readFile(const QString& file)
  {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }

  bool writeFile(const QString& file, const QByteArray& bytes)
  {
    QSaveFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
  }

  bool copyFolder(const QString& from, const QString& to)
  {
    if (!QDir().mkpath(to)) {
      return false;
    }
    QDirIterator it(from, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    const QDir base(from);
    while (it.hasNext()) {
      it.next();
      const QString target = to + "/" + base.relativeFilePath(it.filePath());
      if (it.fileInfo().isDir()) {
        if (!QDir().mkpath(target)) {
          return false;
        }
      } else if (!QFile::copy(it.filePath(), target) ||
                 QFileInfo(target).size() != it.fileInfo().size()) {
        return false;
      }
    }
    return true;
  }
}  // namespace

Sync::Sync(IOrganizer* organizer, QObject* parent) : QObject(parent), m_organizer(organizer)
{
  m_write.setSingleShot(true);
  m_write.setInterval(100);
  connect(&m_write, &QTimer::timeout, this, [this] {
    writeOrder();
  });

  // editors and BLSE replace the file in steps: wait until it is quiet
  m_read.setSingleShot(true);
  m_read.setInterval(400);
  connect(&m_read, &QTimer::timeout, this, [this] {
    readOrder();
    watch();
  });
  connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_read, qOverload<>(&QTimer::start));
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_read,
          qOverload<>(&QTimer::start));
}

void Sync::setGameFolder(const QString& path)
{
  m_game = QDir::cleanPath(path);
}

QString Sync::orderFile() const
{
  return m_game + "/" + LoadOrderPath;
}

void Sync::watch()
{
  if (!m_started || m_game.isEmpty()) {
    return;
  }
  const QString file = orderFile(), dir = m_game + "/" + BlseModsDir;
  if (QFileInfo::exists(file) && !m_watcher.files().contains(file)) {
    m_watcher.addPath(file);
  }
  if (QFileInfo::exists(dir) && !m_watcher.directories().contains(dir)) {
    m_watcher.addPath(dir);
  }
}

void Sync::start()
{
  m_started = true;
  readOrder();
  writeOrder();
  watch();
}

void Sync::schedule()
{
  if (!m_busy) {
    m_write.start();
  }
}

std::vector<Sync::Mod> Sync::mods() const
{
  std::vector<Mod> out;
  auto* list = m_organizer->modList();
  for (const QString& name : list->allModsByProfilePriority()) {
    auto* mod = list->getMod(name);
    if (!mod || mod->isSeparator() || mod->isForeign() || mod->isBackup() ||
        mod->isOverwrite()) {
      continue;
    }
    Mod m;
    m.path     = mod->absolutePath();
    m.f.mod    = name;
    m.f.active = list->state(name).testFlag(IModList::STATE_ACTIVE);
    m.f.folders = subfolders(m.path + "/" + BlseModsDir);
    if (!m.f.folders.isEmpty()) {
      m.f.onlyBlse = holdsOnlyBlseFolders(m.path);
    }
    out.push_back(m);
  }
  return out;
}

std::vector<ModFolders> Sync::modFolders() const
{
  std::vector<ModFolders> v;
  for (auto& m : mods()) {
    v.push_back(m.f);
  }
  return v;
}

std::set<QString> Sync::foldersOff() const
{
  std::set<QString> off;
  for (const QString& line :
       QString::fromUtf8(readFile(m_organizer->profilePath() + "/" + FoldersOffFile))
           .split('\n')) {
    if (!line.trimmed().isEmpty()) {
      off.insert(line.trimmed().toLower());
    }
  }
  return off;
}

void Sync::setFoldersOff(const std::set<QString>& off)
{
  const QString file = m_organizer->profilePath() + "/" + FoldersOffFile;
  if (off.empty()) {
    QFile::remove(file);
    return;
  }
  QByteArray bytes;
  for (const QString& f : off) {
    bytes += f.toUtf8() + "\r\n";
  }
  if (!writeFile(file, bytes)) {
    log::error("BLSE order: cannot write {}", file);
  }
}

QByteArray Sync::lastWritten() const
{
  return readFile(m_organizer->profilePath() + "/" + LastOrderFile);
}

void Sync::setLastWritten(const QByteArray& bytes)
{
  writeFile(m_organizer->profilePath() + "/" + LastOrderFile, bytes);
}

bool Sync::writeOrder()
{
  m_write.stop();
  if (m_game.isEmpty() || m_busy) {
    return false;
  }

  const auto entries = orderFromMods(modFolders(), foldersOff());
  const QByteArray before = readFile(orderFile());
  LoadOrder order         = LoadOrder::parse(before);
  order.apply(entries);
  const QByteArray after = order.toBytes();

  if (after != before && !(entries.empty() && before.isEmpty())) {
    QString error;
    if (!order.write(orderFile(), &error)) {
      log::error("BLSE order: cannot write {}: {}", orderFile(), error);
      return false;
    }
    log::debug("BLSE order: wrote {} folder(s) of the mod list to {}", entries.size(),
               orderFile());
  }
  setLastWritten(after);
  watch();
  emit changed();
  return true;
}

bool Sync::readOrder()
{
  if (m_game.isEmpty() || m_busy || !QFileInfo::exists(orderFile())) {
    return false;
  }
  const QByteArray bytes = readFile(orderFile());
  if (bytes == lastWritten()) {
    emit changed();
    return false;
  }
  const bool did = applyToMods(LoadOrder::parse(bytes));
  setLastWritten(bytes);
  if (did) {
    log::info("BLSE order: took over the changes made in loadorder.txt");
  }
  emit changed();
  return did;
}

bool Sync::setOrder(const std::vector<OrderEntry>& all)
{
  if (m_busy) {
    return false;
  }
  LoadOrder order = LoadOrder::read(orderFile());
  order.setEntries(all);
  if (!order.write(orderFile())) {
    log::error("BLSE order: cannot write {}", orderFile());
    return false;
  }
  applyToMods(order);
  // several folders of one mod always stand together: write what the mod list says now
  return writeOrder();
}

bool Sync::applyToMods(const LoadOrder& order)
{
  const auto now    = modFolders();
  const auto change = modsFromOrder(now, foldersOff(), order);

  m_busy = true;
  auto* list = m_organizer->modList();
  bool did   = false;

  if (change.foldersOff != foldersOff()) {
    setFoldersOff(change.foldersOff);
    did = true;
  }

  if (change.reorders) {
    // the mods with BLSE folders change places among themselves, all others stay
    QList<int> places;
    for (const QString& m : change.order) {
      places.push_back(list->priority(m));
    }
    std::sort(places.begin(), places.end());
    for (qsizetype i = 0; i < places.size(); ++i) {
      if (list->priority(change.order[i]) != places[i]) {
        list->setPriority(change.order[i], places[i]);
      }
    }
    did = true;
  }

  QStringList on, off;
  for (auto it = change.active.begin(); it != change.active.end(); ++it) {
    (it.value() ? on : off).push_back(it.key());
  }
  if (!on.isEmpty()) {
    list->setActive(on, true);
  }
  if (!off.isEmpty()) {
    list->setActive(off, false);
  }
  did |= !on.isEmpty() || !off.isEmpty();
  m_busy = false;

  if (did) {
    // conflicts and the saved mod list
    m_organizer->refresh(true);
  }
  return did;
}

void Sync::profileChanged()
{
  if (m_started) {
    writeOrder();
  }
}

QString Sync::installedBlse() const
{
  QString path = m_game + "/Bin/loader/blse.vtm";
  if (!QFileInfo::exists(path)) {
    path.clear();
  }
  for (auto& m : mods()) {
    const QString p = m.path + "/Bin/loader/blse.vtm";
    if (m.f.active && QFileInfo::exists(p)) {
      path = p;
    }
  }
  return path;
}

std::vector<OrderRow> Sync::rows() const
{
  const auto list = mods();
  std::vector<OrderRow> rows;
  std::set<QString> listed;

  const auto fill = [&](OrderRow& r) {
    const QString own = m_game + "/" + BlseModsDir + "/" + r.folder;
    r.inGameFolder    = QFileInfo(own).isDir();
    if (r.inGameFolder) {
      r.path = own;
    }
    for (auto& m : list) {
      if (m.f.folders.contains(r.folder, Qt::CaseInsensitive) &&
          (r.mod.isEmpty() || m.f.active || !r.modActive)) {
        r.mod       = m.f.mod;
        r.modActive = m.f.active;
        if (m.f.active || !r.inGameFolder) {
          r.path = m.path + "/" + BlseModsDir + "/" + r.folder;
        }
      }
    }
    if (!r.path.isEmpty()) {
      r.manifest = readManifest(r.path);
    }
  };

  for (const auto& e : LoadOrder::read(orderFile()).entries()) {
    OrderRow r;
    r.folder  = e.folder;
    r.enabled = e.enabled;
    fill(r);
    listed.insert(e.folder.toLower());
    rows.push_back(r);
  }
  for (const QString& f : subfolders(m_game + "/" + BlseModsDir)) {
    if (!listed.contains(f.toLower())) {
      OrderRow r;
      r.folder  = f;
      r.enabled = true;  // BLSE will add it at the end
      fill(r);
      rows.push_back(r);
    }
  }

  std::vector<InstalledFolder> loading;
  for (const auto& r : rows) {
    if (r.loads()) {
      loading.push_back({r.folder, r.manifest});
    }
  }
  const QString blse = installedBlse();
  for (const auto& issue :
       checkRequirements(loading, blse.isEmpty() ? QString() : blseVersion(blse))) {
    for (auto& r : rows) {
      if (r.folder == issue.folder && (r.issue.text.isEmpty() || issue.fatal)) {
        r.issue = issue;
      }
    }
  }
  return rows;
}

std::vector<LoaderRow> Sync::loaderPlugins() const
{
  // As the loader finds them: first all names the game folder has, then those that only
  // mods bring, both sorted by name. A mod's file can stand in for one of the game.
  QMap<QString, LoaderRow> own, added;
  const auto add = [&](const QString& root, const QString& mod) {
    for (const QString& f :
         QDir(root + "/" + LoaderDir).entryList({"*.vtm", "*.asi"}, QDir::Files)) {
      const QString key = f.toLower();
      (mod.isEmpty() || own.contains(key) ? own : added)[key] = {f, mod};
    }
  };
  add(m_game, {});
  for (auto& m : mods()) {
    if (m.f.active) {
      add(m.path, m.f.mod);
    }
  }
  std::vector<LoaderRow> rows(own.begin(), own.end());
  rows.insert(rows.end(), added.begin(), added.end());
  return rows;
}

QStringList Sync::foldersInGame() const
{
  return subfolders(m_game + "/" + BlseModsDir);
}

QStringList Sync::adopt(const QStringList& folders, const QString& backup,
                        QStringList& errors)
{
  QStringList made;
  for (const QString& f : folders) {
    const QString from = m_game + "/" + BlseModsDir + "/" + f;
    const auto m       = readManifest(from);

    QString name = m.name.isEmpty() ? f : m.name;
    static const QRegularExpression bad("[<>:\"/\\\\|?*]");
    name.replace(bad, "_");
    while (name.endsWith('.') || name.endsWith(' ')) {
      name.chop(1);
    }
    QString target = m_organizer->modsPath() + "/" + name;
    for (int i = 2; QFileInfo::exists(target); ++i) {
      target = m_organizer->modsPath() + "/" + name + " " + QString::number(i);
    }

    // copy, check, and only then take the original away
    if (!copyFolder(from, target + "/" + BlseModsDir + "/" + f)) {
      QDir(target).removeRecursively();
      errors.push_back(tr("%1: could not be copied, it stays where it is").arg(f));
      continue;
    }
    QFile meta(target + "/meta.ini");
    if (meta.open(QIODevice::WriteOnly)) {
      meta.write("[General]\r\n");
      if (!m.version.isEmpty()) {
        meta.write("version=" + m.version.toUtf8() + "\r\n");
      }
      meta.close();
    }

    const QString away = backup + "/" + BlseModsDir + "/" + f;
    QDir().mkpath(QFileInfo(away).absolutePath());
    if (!QDir().rename(from, away)) {
      // another drive, or a file is in use
      QDir(target).removeRecursively();
      errors.push_back(tr("%1: is in use or cannot be moved, it stays where it is").arg(f));
      continue;
    }
    made.push_back(QFileInfo(target).fileName());
  }

  if (!made.isEmpty()) {
    // The order file still says where the folders stand and which are on. Once the mod list
    // knows the new mods, it takes that over; until then nothing may write the file.
    m_busy = true;
    m_organizer->onNextRefresh(
        [this] {
          m_busy = false;
          QTimer::singleShot(0, this, [this] {
            applyToMods(LoadOrder::read(orderFile()));
            writeOrder();
          });
        },
        false);
    m_organizer->refresh(true);
  }
  return made;
}

}  // namespace vtmb
