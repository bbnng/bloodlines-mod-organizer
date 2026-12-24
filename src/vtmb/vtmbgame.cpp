#include "vtmbgame.h"

#include <QDirIterator>
#include <QFileIconProvider>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <uibase/executableinfo.h>
#include <uibase/game_features/igamefeatures.h>
#include <uibase/game_features/moddatachecker.h>
#include <uibase/game_features/moddatacontent.h>
#include <uibase/ifiletree.h>
#include <uibase/iinstallationmanager.h>
#include <uibase/iprofile.h>
#include <uibase/log.h>
#include <uibase/utility.h>

using namespace MOBase;

namespace vtmb
{

const QString Game::Name = "Vampire: The Masquerade - Bloodlines";

namespace
{
  const QString Author = "Bloodlines Mod Organizer";
  const VersionInfo CodeVersion(0, 1, 0, VersionInfo::RELEASE_ALPHA);

  // ---- features ------------------------------------------------------------------------

  Node nodeOf(const std::shared_ptr<const IFileTree>& tree, int depth)
  {
    Node n;
    n.name = tree->name();
    if (depth > 0) {
      for (const auto e : *tree) {
        if (e->isDir()) {
          n.dirs.push_back(nodeOf(e->astree(), depth - 1));
        } else {
          n.files.push_back(e->name());
        }
      }
    }
    return n;
  }

  // Does an installed mod have the game folder's layout?
  class DataChecker : public ModDataChecker
  {
  public:
    CheckReturn dataLooksValid(std::shared_ptr<const IFileTree> tree) const override
    {
      static const QStringList dirs = {"bin", "unofficial_patch", "vampire",
                                       "patch_extras", "sdkcontent", "sdkbinaries"};
      static const QStringList types = {"dll", "ini", "asi", "cfg", "exe", "conf", "fx"};
      bool good = false;
      for (const auto e : *tree) {
        const QString name = e->name().toLower();
        if (e->isDir()) {
          if (dirs.contains(name)) {
            good = true;
          } else if (const auto t = e->astree();
                     t->exists("gameinfo.txt") || t->exists("cl_dlls") ||
                     (t->exists("dlls") && t->exists("vdata"))) {
            good = true;  // a total conversion's own folder
          } else if (isAssetFolder(name) || name == "blse") {
            return CheckReturn::INVALID;  // belongs one or more folders deeper
          }
        } else if (types.contains(e->suffix().toLower())) {
          good = true;  // d3d9.dll and the like, next to Vampire.exe
        } else if (name.endsWith(".vtm") || name.endsWith(".py")) {
          return CheckReturn::INVALID;
        }
      }
      return good ? CheckReturn::VALID : CheckReturn::INVALID;
    }
  };

  class DataContent : public ModDataContent
  {
    enum Id
    {
      BlseMod = 1,
      Script,
      Plugin,
      Merge,
      Map,
      Vtm,
      PatchFiles,
      GameFiles,
      BinFiles
    };

  public:
    std::vector<Content> getAllContents() const override
    {
      const auto tr = [](const char* s) {
        return QObject::tr(s);
      };
      return {{BlseMod, tr("BLSE mod folder"), ":/MO/gui/content/modgroup"},
              {Script, tr("BLSE scripts (.py)"), ":/MO/gui/content/script"},
              {Plugin, tr("BLSE plugin (.dll)"), ":/MO/gui/content/skse"},
              {Merge, tr("Merged game files"), ":/MO/gui/content/inifile"},
              {Map, tr("Map changes"), ":/MO/gui/content/geometries"},
              {Vtm, tr("Loader plugin (.vtm)"), ":/MO/gui/content/plugin"},
              {PatchFiles, tr("Files for Unofficial_Patch"), ":/MO/gui/content/texture"},
              {GameFiles, tr("Files for Vampire"), ":/MO/gui/content/mesh"},
              {BinFiles, tr("Files next to the game's programs"),
               ":/MO/gui/content/interface"}};
    }

    std::vector<int>
    getContentsFor(std::shared_ptr<const IFileTree> tree) const override
    {
      std::set<int> found;
      if (tree->findDirectory("Unofficial_Patch")) {
        found.insert(PatchFiles);
      }
      if (tree->findDirectory("Vampire")) {
        found.insert(GameFiles);
      }
      const auto binaries = [&](const std::shared_ptr<const IFileTree>& t) {
        for (const auto e : *t) {
          if (e->isFile() && e->hasSuffix({"dll", "exe", "asi"})) {
            found.insert(BinFiles);
          }
        }
      };
      binaries(tree);
      if (auto bin = tree->findDirectory("Bin")) {
        binaries(bin);
      }
      if (auto loader = tree->findDirectory(LoaderDir)) {
        for (const auto e : *loader) {
          if (e->isFile() && e->hasSuffix({"vtm", "asi"})) {
            found.insert(Vtm);
          }
        }
      }
      if (auto mods = tree->findDirectory(BlseModsDir)) {
        for (const auto e : *mods) {
          if (!e->isDir()) {
            continue;
          }
          found.insert(BlseMod);
          const auto m = e->astree();
          if (m->findDirectory("blse/scripts")) {
            found.insert(Script);
          }
          if (m->findDirectory("blse/plugins")) {
            found.insert(Plugin);
          }
          if (m->findDirectory("blse/merge")) {
            found.insert(Merge);
          }
          if (m->findDirectory("blse/maps")) {
            found.insert(Map);
          }
        }
      }
      return {found.begin(), found.end()};
    }
  };

  class Save : public ISaveGame
  {
  public:
    explicit Save(const QFileInfo& f) : m_file(f) {}

    QString getFilepath() const override { return m_file.absoluteFilePath(); }
    QDateTime getCreationTime() const override { return m_file.lastModified(); }
    QString getName() const override { return m_file.completeBaseName(); }
    QString getSaveGroupIdentifier() const override { return {}; }
    QStringList allFiles() const override
    {
      // the picture shown in the game's load menu lies beside the save
      QStringList files{getFilepath()};
      const QString base = m_file.absolutePath() + "/" + m_file.completeBaseName();
      for (const char* type : {".tga", ".bmp"}) {
        if (QFileInfo::exists(base + type)) {
          files.push_back(base + type);
        }
      }
      return files;
    }

  private:
    QFileInfo m_file;
  };

  QString registryPath(const QString& key, const QString& value)
  {
    return QSettings(key, QSettings::Registry32Format).value(value).toString();
  }
}  // namespace

std::vector<QObject*> createPlugins()
{
  return {new Game, new Installer};
}

// ------------------------------------------------------------------------------- Game

bool Game::init(IOrganizer* organizer)
{
  m_organizer = organizer;
  m_sync      = new Sync(organizer, this);
  m_sync->setGameFolder(m_path);

  organizer->gameFeatures()->registerFeature(this, std::make_shared<DataChecker>(), 0, true);
  organizer->gameFeatures()->registerFeature(this, std::make_shared<DataContent>(), 0, true);

  auto* mods = organizer->modList();
  mods->onModStateChanged([this](auto&& changes) {
    modsSwitched(changes);
    m_sync->schedule();
  });
  mods->onModMoved([this](auto&&, int, int) {
    m_sync->schedule();
  });
  mods->onModInstalled([this](auto*) {
    m_sync->schedule();
  });
  mods->onModRemoved([this](auto&&) {
    m_sync->schedule();
  });
  organizer->onProfileChanged([this](IProfile*, IProfile*) {
    m_sync->profileChanged();
  });
  organizer->onAboutToRun([this](const QString&) {
    m_sync->writeOrder();
    return true;
  });
  organizer->onFinishedRun([this](const QString&, unsigned int) {
    afterRun();
  });
  organizer->onUserInterfaceInitialized([this](QMainWindow* window) {
    m_window = window;
    m_sync->start();
  });
  connect(m_sync, &Sync::changed, this, &Game::lookForProblems);
  return true;
}

QString Game::author() const
{
  return Author;
}

QString Game::description() const
{
  return tr("Support for Vampire: The Masquerade - Bloodlines, the Unofficial Patch and "
            "BLSE (Bloodlines Script Extender).");
}

VersionInfo Game::version() const
{
  return CodeVersion;
}

QList<PluginSetting> Game::settings() const
{
  return {};
}

void Game::detectGame()
{
  QStringList candidates;

  // Steam: each library folder is named in libraryfolders.vdf
  const QString steam =
      QSettings("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat)
          .value("SteamPath")
          .toString();
  if (!steam.isEmpty()) {
    QStringList libraries{steam};
    QFile vdf(steam + "/steamapps/libraryfolders.vdf");
    if (vdf.open(QIODevice::ReadOnly)) {
      static const QRegularExpression path("\"path\"\\s+\"([^\"]+)\"");
      for (auto it = path.globalMatch(QString::fromUtf8(vdf.readAll())); it.hasNext();) {
        libraries.push_back(it.next().captured(1).replace("\\\\", "/"));
      }
    }
    for (const QString& l : libraries) {
      candidates.push_back(l + "/steamapps/common/Vampire The Masquerade - Bloodlines");
    }
  }
  candidates.push_back(
      registryPath("HKEY_LOCAL_MACHINE\\SOFTWARE\\GOG.com\\Games\\1207659240", "path"));
  candidates.push_back(registryPath(
      "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
      "Steam App 2600",
      "InstallLocation"));

  for (const QString& c : candidates) {
    if (!c.isEmpty() && looksValid(QDir(c))) {
      setGamePath(c);
      return;
    }
  }
}

bool Game::looksValid(QDir const& dir) const
{
  return dir.exists("Vampire.exe") && dir.exists("Vampire");
}

bool Game::isInstalled() const
{
  return !m_path.isEmpty();
}

QIcon Game::gameIcon() const
{
  return QFileIconProvider().icon(QFileInfo(gameDirectory().filePath(binaryName())));
}

QDir Game::gameDirectory() const
{
  return QDir(m_path);
}

QDir Game::dataDirectory() const
{
  // the whole game folder: mods bring files for Bin, Unofficial_Patch and Vampire
  return gameDirectory();
}

void Game::setGamePath(const QString& path)
{
  m_path = QDir::cleanPath(path);
  if (m_sync) {
    m_sync->setGameFolder(m_path);
  }
}

QString Game::startArguments(const QFileInfo& binary, const QString& arguments) const
{
  if (!patchInstalled() || binary != QFileInfo(gameDirectory().filePath(binaryName()))) {
    return arguments;
  }
  return withGameFolder(arguments, "Unofficial_Patch");
}

bool Game::patchInstalled() const
{
  return QFileInfo(m_path + "/Unofficial_Patch").isDir();
}

QString Game::contentFolder() const
{
  return m_path + (patchInstalled() ? "/Unofficial_Patch" : "/Vampire");
}

QDir Game::documentsDirectory() const
{
  return QDir(contentFolder() + "/cfg");
}

QDir Game::savesDirectory() const
{
  return QDir(contentFolder() + "/save");
}

QStringList Game::iniFiles() const
{
  return {"config.cfg", "autoexec.cfg"};
}

void Game::initializeProfile(const QDir& directory, ProfileSettings settings) const
{
  if (!settings.testFlag(CONFIGURATION)) {
    return;
  }
  for (const QString& f : iniFiles()) {
    const QString target = directory.absoluteFilePath(f);
    if (QFileInfo::exists(target)) {
      continue;
    }
    const QString source = documentsDirectory().absoluteFilePath(f);
    if (!QFileInfo::exists(source) || !QFile::copy(source, target)) {
      (void)QFile(target).open(QIODevice::WriteOnly);  // the game accepts an empty one
    }
  }
}

QStringList Game::playerFolders() const
{
  QStringList dirs;
  for (const QString& d :
       gameDirectory().entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (d.compare("Vampire", Qt::CaseInsensitive) == 0 ||
        d.compare("Unofficial_Patch", Qt::CaseInsensitive) == 0 ||
        QFileInfo::exists(m_path + "/" + d + "/gameinfo.txt")) {
      dirs << d + "/save" << d + "/screenshots";
    }
  }
  return dirs;
}

MappingType Game::mappings() const
{
  MappingType m;

  // what the player makes belongs to the game: without this, new saves would go to the
  // overwrite folder, and the game started on its own would not know them
  for (const QString& dir : playerFolders()) {
    if (QDir().mkpath(m_path + "/" + dir)) {
      m.push_back({m_path + "/" + dir, m_path + "/" + dir, true, true});
    }
  }

  // settings of the profile instead of the game's
  const auto profile = m_organizer->profile();
  if (profile && profile->localSettingsEnabled()) {
    // A single file can only be linked into a folder the file system knows. When a mod
    // brings files for Unofficial_Patch but none for cfg, it does not: an empty folder helps.
    const QString cfg = profile->absolutePath() + "/cfg";
    if (QDir().mkpath(cfg)) {
      m.push_back({cfg, documentsDirectory().absolutePath(), true, false});
    }
    for (const QString& f : iniFiles()) {
      m.push_back({profile->absolutePath() + "/" + f, documentsDirectory().absoluteFilePath(f),
                   false, false});
    }
  }
  return m;
}

QList<ExecutableInfo> Game::executables() const
{
  QList<ExecutableInfo> list;
  const QFileInfo exe(gameDirectory().absoluteFilePath(binaryName()));
  const auto add = [&](const QString& title, const QString& folder) {
    // without -game the patch's own launcher menu would come up
    list.push_back(ExecutableInfo(title, exe)
                       .withArgument("-game")
                       .withArgument(folder)
                       .withWorkingDirectory(gameDirectory()));
  };
  if (patchInstalled()) {
    add("Bloodlines", "Unofficial_Patch");
  }
  // total conversions that are installed in the game folder
  for (const QString& d :
       gameDirectory().entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (d.compare("Unofficial_Patch", Qt::CaseInsensitive) &&
        d.compare("Vampire", Qt::CaseInsensitive) &&
        QFileInfo::exists(m_path + "/" + d + "/gameinfo.txt")) {
      add(d, d);
    }
  }
  add(patchInstalled() ? "Bloodlines without the patch" : "Bloodlines", "Vampire");
  return list;
}

QList<ExecutableForcedLoadSetting> Game::executableForcedLoads() const
{
  return {};
}

QString Game::gameVersion() const
{
  const QString patch = patchVersion();
  return patch.isEmpty() ? "1.2" : patch;
}

QString Game::patchVersion() const
{
  QFile info(m_path + "/Unofficial_Patch/gameinfo.txt");
  if (info.open(QIODevice::ReadOnly)) {
    static const QRegularExpression re("Unofficial Patch ([0-9]+(\\.[0-9]+)*)");
    const auto m = re.match(QString::fromLatin1(info.readAll()));
    if (m.hasMatch()) {
      return m.captured(1);
    }
  }
  return {};
}

std::vector<std::shared_ptr<const ISaveGame>> Game::listSaves(QDir folder) const
{
  std::vector<std::shared_ptr<const ISaveGame>> saves;
  for (const auto& f : folder.entryInfoList({"*.sav"}, QDir::Files, QDir::Time)) {
    saves.push_back(std::make_shared<Save>(f));
  }
  return saves;
}

QString Game::modsFolderBackup() const
{
  return m_organizer->basePath() + "/moved from the game folder/" +
         QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss");
}

// A save that holds a mod's new item cannot be loaded without that mod: the game crashes.
void Game::modsSwitched(const std::map<QString, IModList::ModStates>& mods)
{
  if (!m_window || !m_window->isVisible()) {
    return;
  }
  QStringList risky;
  for (const auto& [name, state] : mods) {
    const auto* mod = m_organizer->modList()->getMod(name);
    if (!mod || state.testFlag(IModList::STATE_ACTIVE)) {
      continue;
    }
    const QDir dir(mod->absolutePath() + "/" + BlseModsDir);
    for (const QString& f : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (QFileInfo::exists(dir.filePath(f) + "/blse/items.txt")) {
        risky.push_back(name);
        break;
      }
    }
  }
  if (risky.isEmpty()) {
    return;
  }

  // not in the middle of the mod list's own work
  QTimer::singleShot(0, this, [this, risky] {
    QMessageBox box(
        QMessageBox::Warning, tr("This mod adds items to the game"),
        tr("You switched off:\n\n%1\n\nA save in which one of its items exists crashes "
           "the game while the mod is off. Saves without them are not affected.")
            .arg(risky.join("\n")),
        QMessageBox::NoButton, m_window);
    box.setTextFormat(Qt::PlainText);
    auto* keep = box.addButton(tr("Leave it off"), QMessageBox::AcceptRole);
    auto* back = box.addButton(tr("Switch it on again"), QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.exec();
    if (box.clickedButton() == back) {
      m_organizer->modList()->setActive(risky, true);
    }
  });
}

// What the game wrote while it ran and had no place in a mod or the game folder.
void Game::afterRun()
{
  const QString over = m_organizer->overwritePath();
  const auto move    = [](const QString& from, const QString& to) {
    QDir().mkpath(QFileInfo(to).absolutePath());
    if (QFileInfo::exists(to) && !QFile::remove(to)) {
      return false;
    }
    return QFile::rename(from, to) || (QFile::copy(from, to) && QFile::remove(from));
  };

  // BLSE makes these again whenever it needs them
  QDir(over + "/" + BlseDir + "/cache").removeRecursively();

  // the order file belongs in the game folder, where BLSE and other tools look for it
  const QString shadow = over + "/" + LoadOrderPath;
  if (QFileInfo::exists(shadow)) {
    move(shadow, m_sync->orderFile());
  }

  // logs and crash reports: where every guide says they are
  for (const QString& dir : {QString(), "/" + LoaderDir, "/" + BlseDir}) {
    for (const auto& f : QDir(over + dir).entryInfoList(QDir::Files)) {
      const QString name = f.fileName().toLower();
      if (name.contains(".log") || name.startsWith("crash-")) {
        move(f.absoluteFilePath(), m_path + dir + "/" + f.fileName());
      }
    }
  }

  // saves and screenshots, if any came here all the same
  for (const QString& dir : playerFolders()) {
    for (const auto& f : QDir(over + "/" + dir).entryInfoList(QDir::Files)) {
      if (!move(f.absoluteFilePath(), m_path + "/" + dir + "/" + f.fileName())) {
        log::error("{} could not be moved to the game folder", f.absoluteFilePath());
      }
    }
  }

  // settings a mod wrote for the first time go to the mod they belong to
  const auto list = m_organizer->modList();
  for (const QString& name : list->allModsByProfilePriority()) {
    const auto* mod = list->getMod(name);
    if (!mod || !list->state(name).testFlag(IModList::STATE_ACTIVE)) {
      continue;
    }
    const auto take = [&](const QString& file) {
      if (QFileInfo::exists(over + "/" + file) &&
          !QFileInfo::exists(mod->absolutePath() + "/" + file)) {
        move(over + "/" + file, mod->absolutePath() + "/" + file);
      }
    };
    const QDir blse(mod->absolutePath() + "/" + BlseModsDir);
    for (const QString& f : blse.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      take(BlseModsDir + "/" + f + "/" + f + ".ini");
    }
    for (const auto& v :
         QDir(mod->absolutePath() + "/" + LoaderDir).entryInfoList({"*.vtm"}, QDir::Files)) {
      take(LoaderDir + "/" + v.completeBaseName() + ".ini");
      take(LoaderDir + "/" + v.completeBaseName() + ".mcm.json");
      if (v.fileName().compare("blse.vtm", Qt::CaseInsensitive) == 0) {
        take(BlseDir + "/blse.ini");
      }
    }
  }

  // The game throws output away into the device "nul"; here that makes an empty file.
  QStringList junk;
  for (QDirIterator it(over, {"*nul"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
    it.next();
    if (it.fileInfo().size() == 0) {
      junk.push_back(it.filePath());
    }
  }
  for (const QString& f : junk) {
    QFile::remove(f);
  }

  // folders that are empty now
  QStringList dirs;
  for (QDirIterator it(over, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
       it.hasNext();) {
    dirs.push_back(it.next());
  }
  std::sort(dirs.begin(), dirs.end(), [](const QString& a, const QString& b) {
    return a.size() > b.size();
  });
  for (const QString& d : dirs) {
    QDir().rmdir(d);  // fails when something is in it
  }

  m_sync->readOrder();
}

// ------------------------------------------------------------------------------- warnings

std::vector<unsigned int> Game::activeProblems() const
{
  std::scoped_lock lock(m_problemsMutex);
  return m_problems;
}

void Game::lookForProblems()
{
  std::vector<unsigned int> v;
  const auto rows = m_sync->rows();

  if (!patchInstalled() || !QFileInfo(m_path + "/" + LoaderDir).isDir()) {
    v.push_back(NoPatch);
  }
  if (m_sync->installedBlse().isEmpty() &&
      std::any_of(rows.begin(), rows.end(), [](auto& r) { return r.loads(); })) {
    v.push_back(NoBlse);
  }
  bool fatal = false, order = false, doubled = false;
  for (const auto& r : rows) {
    fatal |= !r.issue.text.isEmpty() && r.issue.fatal;
    order |= !r.issue.text.isEmpty() && !r.issue.fatal;
    doubled |= r.inGameFolder && !r.mod.isEmpty();
  }
  if (fatal) {
    v.push_back(Requirements);
  }
  if (order) {
    v.push_back(Order);
  }
  if (doubled) {
    v.push_back(Doubled);
  }

  {
    std::scoped_lock lock(m_problemsMutex);
    if (v == m_problems) {
      return;
    }
    m_problems = v;
  }
  invalidate();
}

QString Game::shortDescription(unsigned int key) const
{
  switch (key) {
  case NoPatch:
    return tr("The Unofficial Patch is missing");
  case NoBlse:
    return tr("BLSE is not installed or switched off");
  case Requirements:
    return tr("Some BLSE mods cannot load");
  case Order:
    return tr("Some BLSE mods load too early");
  case Doubled:
    return tr("Some BLSE mods are installed twice");
  }
  return {};
}

QString Game::fullDescription(unsigned int key) const
{
  const auto list = [this](auto&& wanted) {
    QString s = "<ul>";
    for (const auto& r : m_sync->rows()) {
      if (wanted(r)) {
        const QString name = r.manifest.name.isEmpty() ? r.folder : r.manifest.name;
        s += "<li><b>" + name.toHtmlEscaped() + "</b> " + r.issue.text.toHtmlEscaped() +
             "</li>";
      }
    }
    return s + "</ul>";
  };
  switch (key) {
  case NoPatch:
    return tr("The game loads .vtm plugins and BLSE only with the loader of the "
              "Unofficial Patch. Install the patch into the game folder first (not as a "
              "mod in this program), then restart this program.");
  case NoBlse:
    return tr("You have BLSE mods, but no active mod and not the game folder holds "
              "Bin/loader/blse.vtm. Install BLSE like any other mod and tick it.");
  case Requirements:
    return tr("BLSE leaves these mods out when the game starts:") + list([](auto& r) {
             return !r.issue.text.isEmpty() && r.issue.fatal;
           });
  case Order:
    return tr("These mods should load after a mod they need. \"Fix\" moves them there.") +
           list([](auto& r) {
             return !r.issue.text.isEmpty() && !r.issue.fatal;
           });
  case Doubled:
    return tr("These BLSE mods are in the game folder and in this program. While the mod "
              "is ticked, its files win; when it is not, the ones in the game folder load. "
              "Delete the ones in the game folder (Bin/loader/blse/mods).") +
           list([](auto& r) {
             return r.inGameFolder && !r.mod.isEmpty();
           });
  }
  return {};
}

bool Game::hasGuidedFix(unsigned int key) const
{
  return key == Order;
}

void Game::startGuidedFix(unsigned int key) const
{
  if (key != Order) {
    return;
  }
  std::vector<OrderEntry> order;
  const auto rows = m_sync->rows();
  for (const auto& r : rows) {
    order.push_back({r.folder, r.enabled});
  }
  // each pass can bring up the next one; mods that need each other would never end
  for (std::size_t pass = 0; pass < rows.size(); ++pass) {
    std::vector<InstalledFolder> loading;
    for (const auto& e : order) {
      for (const auto& r : rows) {
        if (r.folder == e.folder && r.loads()) {
          loading.push_back({r.folder, r.manifest});
        }
      }
    }
    const auto issues = checkRequirements(loading, {});
    const auto it     = std::find_if(issues.begin(), issues.end(), [](auto& i) {
      return !i.moveBehind.isEmpty();
    });
    if (it == issues.end()) {
      break;
    }
    const auto at = [&](const QString& f) {
      return std::find_if(order.begin(), order.end(), [&](auto& e) { return e.folder == f; });
    };
    const OrderEntry moved = *at(it->folder);
    order.erase(at(it->folder));
    order.insert(at(it->moveBehind) + 1, moved);
  }
  m_sync->setOrder(order);
}

// ------------------------------------------------------------------------------- Installer

bool Installer::init(IOrganizer* organizer)
{
  m_organizer = organizer;
  return true;
}

QString Installer::author() const
{
  return Author;
}

QString Installer::description() const
{
  return tr("Recognizes how a Bloodlines mod is packed and puts its files where they "
            "belong.");
}

VersionInfo Installer::version() const
{
  return CodeVersion;
}

bool Installer::isArchiveSupported(std::shared_ptr<const IFileTree> tree) const
{
  // an installer with choices knows better
  for (const auto e : *tree) {
    if (e->isDir() && (e->compare("fomod") == 0 || e->astree()->exists("fomod"))) {
      return false;
    }
  }
  return recognize(nodeOf(tree, 6)).shape != Shape::Unknown;
}

IPluginInstaller::EInstallResult Installer::install(GuessedValue<QString>& modName,
                                                    std::shared_ptr<IFileTree>& tree,
                                                    QString&, int&)
{
  const Layout layout = recognize(nodeOf(tree, 6));

  std::shared_ptr<IFileTree> from = tree;
  if (!layout.root.isEmpty()) {
    from = tree->findDirectory(layout.root.join("/"));
  }
  if (!from) {
    return RESULT_NOTATTEMPTED;
  }

  auto result         = tree->createOrphanTree();
  const auto moveInto = [&](const QString& folder, auto&& wanted) {
    auto to = folder.isEmpty() ? result : result->addDirectory(folder);
    std::vector<std::shared_ptr<FileTreeEntry>> entries(from->begin(), from->end());
    for (auto& e : entries) {
      if (wanted(e)) {
        e->moveTo(to);
      }
    }
  };
  const auto everything = [](auto&) {
    return true;
  };
  const auto files = [](auto& e) {
    return e->isFile();
  };
  // a mod wrapped in a folder of its own keeps that folder's name
  const QString folder = folderNameFrom(
      !layout.root.isEmpty() ? layout.root.last() : QString(modName));

  switch (layout.shape) {
  case Shape::GameFolder:
    if (layout.root.isEmpty()) {
      return RESULT_SUCCESS;
    }
    moveInto({}, everything);
    break;

  case Shape::BlseFolders:
    moveInto(BlseModsDir, [](auto& e) {
      return e->isDir();
    });
    break;

  case Shape::BlseContent:
    moveInto(BlseModsDir + "/" +
                 (layout.root.isEmpty() ? folder : layout.root.last()),
             everything);
    break;

  case Shape::Assets: {
    QMessageBox box(QMessageBox::Question, tr("Where do these files belong?"),
                    tr("\"%1\" holds game files (models, sounds, texts, ...), but does not "
                       "say for which folder.")
                        .arg(QString(modName)),
                    QMessageBox::NoButton, parentWidget());
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(
        tr("As a BLSE mod it can be sorted, switched and compared with other BLSE mods. "
           "Choose a folder of the game only if the mod's description names it, or if you "
           "play without BLSE."));
    auto* blse   = box.addButton(tr("BLSE mod"), QMessageBox::AcceptRole);
    auto* patch  = box.addButton(tr("Unofficial_Patch"), QMessageBox::ActionRole);
    auto* game   = box.addButton(tr("Vampire"), QMessageBox::ActionRole);
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(blse);
    box.exec();
    if (box.clickedButton() == cancel) {
      return RESULT_CANCELED;
    }
    moveInto(box.clickedButton() == patch  ? QString("Unofficial_Patch")
             : box.clickedButton() == game ? QString("Vampire")
                                           : BlseModsDir + "/" + folder,
             everything);
    break;
  }

  case Shape::LoaderFiles:
    moveInto(LoaderDir, everything);
    break;

  case Shape::Translation:
    moveInto(BlseDir + "/translations", [](auto& e) {
      return e->isFile() && !isDocumentation(e->name());
    });
    break;

  case Shape::Scripts:
    moveInto(BlseModsDir + "/" + folder + "/blse/scripts", files);
    break;

  case Shape::Plugins:
    // a plugin's settings lie at the top of the mod folder
    moveInto(BlseModsDir + "/" + folder + "/blse/plugins", [](auto& e) {
      return e->isFile() && e->hasSuffix(QString("dll"));
    });
    moveInto(BlseModsDir + "/" + folder, files);
    break;

  case Shape::Unknown:
    return RESULT_NOTATTEMPTED;
  }

  tree = result;
  return RESULT_SUCCESS;
}

}  // namespace vtmb
