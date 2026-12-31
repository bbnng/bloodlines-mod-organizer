#include "vtmbgame.h"
#include "vtmbexeinstaller.h"
#include "vtmbsaves.h"

#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDirIterator>
#include <QFileIconProvider>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <Windows.h>
#include <TlHelp32.h>
#include <filesystem>
#include <uibase/executableinfo.h>
#include <uibase/game_features/igamefeatures.h>
#include <uibase/game_features/localsavegames.h>
#include <uibase/game_features/moddatachecker.h>
#include <uibase/game_features/moddatacontent.h>
#include <uibase/ifiletree.h>
#include <uibase/iinstallationmanager.h>
#include <uibase/imodinterface.h>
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
    explicit DataChecker(const Game* game) : m_game(game) {}
    CheckReturn dataLooksValid(std::shared_ptr<const IFileTree> tree) const override
    {
      static const QStringList dirs = {"bin", "unofficial_patch", "vampire",
                                       "patch_extras", "sdkcontent", "sdkbinaries"};
      static const QStringList types = {"dll", "ini", "asi", "cfg", "exe", "conf", "fx"};
      const QStringList conversions  = m_game->conversionFolders();
      bool good                      = false;
      for (const auto e : *tree) {
        const QString name = e->name().toLower();
        if (e->isDir()) {
          if (dirs.contains(name) || conversions.contains(name, Qt::CaseInsensitive)) {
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

  private:
    const Game* m_game;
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
    QString getSaveGroupIdentifier() const override { return QObject::tr("All saves"); }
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

  // Switches on Mod Organizer's options for saves of a profile. The folders themselves
  // come from Game::mappings(), which has to hide the normal saves as well.
  class OwnSaves : public LocalSavegames
  {
  public:
    explicit OwnSaves(Game* game) : m_game(game) {}
    MappingType mappings(const QDir&) const override { return {}; }
    bool prepareProfile(IProfile* profile) override
    {
      m_game->profileChosen(profile);
      return true;  // the list of saves has to be read again
    }

  private:
    Game* m_game;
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

  organizer->gameFeatures()->registerFeature(this, std::make_shared<DataChecker>(this), 0, true);
  organizer->gameFeatures()->registerFeature(this, std::make_shared<DataContent>(), 0, true);
  organizer->gameFeatures()->registerFeature(this, std::make_shared<OwnSaves>(this), 0, true);

  auto* mods = organizer->modList();
  mods->onModStateChanged([this](auto&& changes) {
    modsSwitched(changes);
    lookForConversions();
    m_sync->schedule();
  });
  mods->onModMoved([this](auto&&, int, int) {
    m_sync->schedule();
  });
  mods->onModInstalled([this](auto*) {
    lookForConversions(false);
    m_sync->schedule();
  });
  mods->onModRemoved([this](const QString& name) {
    removeModFromRedirects(name);
    lookForConversions();
    m_sync->schedule();
  });
  organizer->onProfileChanged([this](IProfile*, IProfile*) {
    reloadRedirects();
    lookForConversions(false);
    m_sync->profileChanged();
  });
  organizer->onAboutToRun([this](const QString&) {
    m_sync->writeOrder();
    lookForConversions(false);
    return prepareSaves();
  });
  organizer->onFinishedRun([this](const QString&, unsigned int) {
    afterRun();
  });
  organizer->onUserInterfaceInitialized([this](QMainWindow* window) {
    m_window = window;
    cleanupStaleInstallerStaging(m_organizer->modsPath());
    m_sync->start();
    reloadRedirects();
    lookForConversions(false);
    if (!gameRunning()) {
      // the program was gone before the game ended
      for (const auto& s : saves({})) {
        for (const QString& f : recoverSaves(s.normal, s.copy)) {
          log::warn("the save {} is back, it changed while Bloodlines Mod Organizer was closed",
                    s.normal + "/" + f);
        }
      }
    }
  });
  connect(m_sync, &Sync::changed, this, [this] {
    lookForConversions();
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

bool Game::patchInGameFolder() const
{
  // while the patch is a mod, the player's saves and settings make this folder too
  const auto all = QDir(m_path + "/Unofficial_Patch")
                       .entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
  return std::any_of(all.begin(), all.end(), [](const QString& f) {
    return !QStringList{"save", "screenshots", "cfg"}.contains(f, Qt::CaseInsensitive);
  });
}

bool Game::patchIsMod() const
{
  if (patchInGameFolder()) {
    return false;
  }
  std::scoped_lock lock(m_conversionsMutex);
  return m_patchInMod;
}

bool Game::patchInstalled() const
{
  return patchInGameFolder() || patchIsMod();
}

bool Game::loaderInstalled() const
{
  // logs and the load order make the folder too
  const QDir dir(m_path + "/" + LoaderDir);
  if (dir.exists() &&
      (patchInGameFolder() || !dir.entryList({"*.vtm"}, QDir::Files).isEmpty())) {
    return true;
  }
  std::scoped_lock lock(m_conversionsMutex);
  return m_loaderInMod;
}

QString Game::contentFolder() const
{
  return m_path + (patchInstalled() ? "/Unofficial_Patch" : "/Vampire");
}

QDir Game::documentsDirectory() const
{
  // a patch that is a mod has its settings apart, like a total conversion: mappings()
  return QDir(m_path + (patchInGameFolder() ? "/Unofficial_Patch/cfg" : "/Vampire/cfg"));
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

namespace
{
  // the ones in the game's folder or a mod's
  std::vector<Game::Conversion> conversionsIn(const QString& path)
  {
    std::vector<Game::Conversion> v;
    for (const QString& d :
         QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
      if (d.compare("Unofficial_Patch", Qt::CaseInsensitive) == 0 ||
          d.compare("Vampire", Qt::CaseInsensitive) == 0) {
        continue;
      }
      QFile info(path + "/" + d + "/gameinfo.txt");
      if (info.open(QIODevice::ReadOnly)) {
        const QString title = gameTitle(info.read(64 * 1024));
        v.push_back({d, title.isEmpty() ? d : title});
      }
    }
    return v;
  }

  QString readPatchVersion(const QString& rootPath)
  {
    QFile info(rootPath + "/Unofficial_Patch/gameinfo.txt");
    if (info.open(QIODevice::ReadOnly)) {
      static const QRegularExpression re("Unofficial Patch ([0-9]+(\\.[0-9]+)*)");
      const auto m = re.match(QString::fromLatin1(info.readAll()));
      if (m.hasMatch()) {
        return m.captured(1);
      }
    }
    return {};
  }
}  // namespace

std::vector<Game::Conversion> Game::conversions() const
{
  std::scoped_lock lock(m_conversionsMutex);
  return m_conversions;
}

QStringList Game::conversionFolders() const
{
  std::scoped_lock lock(m_conversionsMutex);
  return m_conversionFolders;
}

void Game::lookForConversions(bool refreshOnRedirectChange)
{
  std::vector<Conversion> now;
  QStringList folders;
  bool patchInMod = false, exeInMod = false, vtmInMod = false;
  QString modPatchVersion;
  const auto add = [&](const QString& path, bool active) {
    for (const auto& c : conversionsIn(path)) {
      if (!folders.contains(c.folder, Qt::CaseInsensitive)) {
        folders.push_back(c.folder);
      }
      if (active && std::none_of(now.begin(), now.end(), [&](const Conversion& o) {
            return o.folder.compare(c.folder, Qt::CaseInsensitive) == 0;
          })) {
        now.push_back(c);
      }
    }
  };
  add(m_path, true);
  const auto* list = m_organizer ? m_organizer->modList() : nullptr;
  if (list) {
    for (const QString& name : list->allModsByProfilePriority()) {
      const auto* mod = list->getMod(name);
      if (mod && !mod->isSeparator() && !mod->isForeign() && !mod->isBackup() &&
          !mod->isOverwrite()) {
        const bool active = list->state(name).testFlag(IModList::STATE_ACTIVE);
        const QString p   = mod->absolutePath();
        add(p, active);
        if (active) {
          // many mods have files for these folders, that does not make them the patch
          const bool exe = QFileInfo::exists(p + "/" + binaryName());
          if (QFileInfo::exists(p + "/Unofficial_Patch/gameinfo.txt") ||
              (exe && QFileInfo(p + "/Unofficial_Patch").isDir())) {
            patchInMod = true;
            if (const QString v = readPatchVersion(p); !v.isEmpty()) {
              modPatchVersion = v;  // the last one wins
            }
          }
          exeInMod |= exe;
          vtmInMod |= QFileInfo(p + "/" + LoaderDir).isDir();
        }
      }
    }
  }

  const bool loaderInMod = exeInMod && vtmInMod;
  const bool patch       = patchInMod || patchInGameFolder();

  // Cache each regular mod's packed content folders and BLSE presence so the mod list
  // column, sorting and filtering stay O(1) without disk scans.
  QMap<QString, ModFolderSummary> modFolders;
  if (list) {
    for (const QString& name : list->allModsByProfilePriority()) {
      const auto* mod = list->getMod(name);
      if (!mod || mod->isSeparator() || mod->isForeign() || mod->isBackup() ||
          mod->isOverwrite()) {
        continue;
      }
      const QString p = mod->absolutePath();
      ModFolderSummary s;
      const QStringList topDirs =
          QDir(p).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
      s.contentFolders = contentFolders(topDirs, folders);
      const QDir blseDir(p + "/" + BlseModsDir);
      s.hasBlse = blseDir.exists() &&
                  !blseDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
      modFolders[name] = std::move(s);
    }
  }

  std::vector<Conversion> oldConversions;
  bool oldPatch = false;
  {
    std::scoped_lock lock(m_conversionsMutex);
    m_modFolders       = std::move(modFolders);
    const bool changed = (now != m_conversions || folders != m_conversionFolders ||
                          patch != m_patch || patchInMod != m_patchInMod ||
                          loaderInMod != m_loaderInMod ||
                          modPatchVersion != m_modPatchVersion);
    oldConversions      = m_conversions;
    oldPatch            = m_patch;
    m_conversionFolders = folders;
    m_conversions       = now;
    m_patch           = patch;
    m_patchInMod      = patchInMod;
    m_loaderInMod     = loaderInMod;
    m_modPatchVersion = modPatchVersion;
    if (!changed) {
      return;
    }
  }
  emit conversionsChanged();

  if (refreshOnRedirectChange && m_organizer) {
    const auto available = [](const QString& f, bool hasPatch,
                              const std::vector<Conversion>& convs) {
      if (f.compare("Vampire", Qt::CaseInsensitive) == 0) {
        return true;
      }
      if (f.compare("Unofficial_Patch", Qt::CaseInsensitive) == 0) {
        return hasPatch;
      }
      return std::any_of(convs.begin(), convs.end(), [&](const Conversion& c) {
        return c.folder.compare(f, Qt::CaseInsensitive) == 0;
      });
    };
    bool affectsRedirect = false;
    {
      std::scoped_lock lock(m_redirectsMutex);
      for (const QString& target : m_redirects.all()) {
        if (available(target, oldPatch, oldConversions) != available(target, patch, now)) {
          affectsRedirect = true;
          break;
        }
      }
    }
    if (affectsRedirect) {
      QTimer::singleShot(0, this, [this] {
        refreshAll();
      });
    }
  }
}

bool Game::canRedirectMod(const QString& modName) const
{
  if (!m_organizer) {
    return false;
  }
  const auto* mod = m_organizer->modList()->getMod(modName);
  if (!mod || mod->isSeparator() || mod->isForeign() || mod->isBackup() ||
      mod->isOverwrite()) {
    return false;
  }
  return vtmb::canRedirectMod(mod->absolutePath(), conversionFolders());
}

QString Game::modFolder(const QString& modName) const
{
  std::scoped_lock lock(m_redirectsMutex);
  return m_redirects.target(modName);
}

QStringList Game::modRedirectSources(const QString& modName) const
{
  std::scoped_lock lock(m_redirectsMutex);
  return m_redirects.sources(modName);
}

QStringList Game::modContentFolders(const QString& modName) const
{
  {
    std::scoped_lock lock(m_conversionsMutex);
    const auto it = m_modFolders.find(modName);
    if (it != m_modFolders.end()) {
      return it->contentFolders;
    }
  }
  if (!m_organizer) {
    return {};
  }
  const auto* mod = m_organizer->modList()->getMod(modName);
  if (!mod || mod->isSeparator() || mod->isForeign() || mod->isBackup() ||
      mod->isOverwrite()) {
    return {};
  }
  const QStringList topDirs =
      QDir(mod->absolutePath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  return contentFolders(topDirs, conversionFolders());
}

QString Game::modGameFolderDisplay(const QString& modName) const
{
  const QString target = modFolder(modName);
  if (!target.isEmpty()) {
    return isFolderAvailable(target) ? target : tr("%1 (off)").arg(target);
  }
  ModFolderSummary summary;
  {
    std::scoped_lock lock(m_conversionsMutex);
    const auto it = m_modFolders.find(modName);
    if (it != m_modFolders.end()) {
      summary = *it;
    }
  }
  if (!summary.contentFolders.isEmpty()) {
    return summary.contentFolders.join(", ");
  }
  if (summary.hasBlse) {
    return QStringLiteral("BLSE");
  }
  return {};
}

QString Game::modGameFolderToolTip(const QString& modName) const
{
  FolderRedirect redir;
  {
    std::scoped_lock lock(m_redirectsMutex);
    redir = m_redirects.entry(modName);
  }
  const QStringList packed = modContentFolders(modName);
  if (!redir.target.isEmpty()) {
    QString tip =
        tr("Redirected to %1 for this profile.").arg(redir.target);
    if (!isFolderAvailable(redir.target)) {
      tip += "\n" + tr("'%1' is currently switched off, so these files are not loaded.")
                        .arg(redir.target);
    }
    if (packed.size() > 1) {
      if (redir.sources.isEmpty()) {
        tip += "\n" + tr("Using all folders from mod: %1").arg(packed.join(", "));
      } else {
        QStringList included, skipped;
        for (const QString& f : packed) {
          if (redir.sources.contains(f, Qt::CaseInsensitive)) {
            included.push_back(f);
          } else {
            skipped.push_back(f);
          }
        }
        if (!included.isEmpty()) {
          tip += "\n" + tr("Using: %1").arg(included.join(", "));
        }
        if (!skipped.isEmpty()) {
          tip += "\n" + tr("Skipped: %1").arg(skipped.join(", "));
        }
      }
    }
    return tip;
  }
  if (!packed.isEmpty()) {
    return tr("As packed: %1").arg(packed.join(", "));
  }
  std::scoped_lock lock(m_conversionsMutex);
  const auto it = m_modFolders.find(modName);
  if (it != m_modFolders.end() && it->hasBlse) {
    return tr("BLSE mod (Bin/loader/blse/mods)");
  }
  return {};
}

QStringList Game::modEffectiveGameFolders(const QString& modName) const
{
  const QString target = modFolder(modName);
  if (!target.isEmpty()) {
    return {target};
  }
  ModFolderSummary summary;
  {
    std::scoped_lock lock(m_conversionsMutex);
    const auto it = m_modFolders.find(modName);
    if (it != m_modFolders.end()) {
      summary = *it;
    }
  }
  if (!summary.contentFolders.isEmpty()) {
    return summary.contentFolders;
  }
  if (summary.hasBlse) {
    return {QStringLiteral("BLSE")};
  }
  return {};
}

QStringList Game::allKnownGameFolders() const
{
  QStringList out = {"Vampire", "Unofficial_Patch"};
  for (const QString& c : conversionFolders()) {
    if (!out.contains(c, Qt::CaseInsensitive)) {
      out.push_back(c);
    }
  }
  {
    std::scoped_lock lock(m_redirectsMutex);
    for (const QString& target : m_redirects.all()) {
      if (!target.isEmpty() && !out.contains(target, Qt::CaseInsensitive)) {
        out.push_back(target);
      }
    }
  }
  out.push_back(QStringLiteral("BLSE"));
  return out;
}

bool Game::isFolderAvailable(const QString& folder) const
{
  if (folder.isEmpty() || folder.compare("Vampire", Qt::CaseInsensitive) == 0) {
    return true;
  }
  if (folder.compare("Unofficial_Patch", Qt::CaseInsensitive) == 0) {
    return patchInstalled();
  }
  std::scoped_lock lock(m_conversionsMutex);
  return std::any_of(m_conversions.begin(), m_conversions.end(), [&](const Conversion& c) {
    return c.folder.compare(folder, Qt::CaseInsensitive) == 0;
  });
}

// `activeModPaths`: of any profile, not only the current one
QStringList Game::foldersAvailableIn(const QStringList& activeModPaths) const
{
  QStringList all{"Vampire"};
  bool patch = patchInGameFolder();
  for (const auto& c : conversionsIn(m_path)) {
    all.push_back(c.folder);
  }
  for (const QString& p : activeModPaths) {
    patch |= QFileInfo::exists(p + "/Unofficial_Patch/gameinfo.txt") ||
             (QFileInfo::exists(p + "/" + binaryName()) &&
              QFileInfo(p + "/Unofficial_Patch").isDir());
    for (const auto& c : conversionsIn(p)) {
      all.push_back(c.folder);
    }
  }
  if (patch) {
    all.push_back("Unofficial_Patch");
  }
  return all;
}

void Game::reloadRedirects()
{
  if (!m_organizer) {
    return;
  }
  const QString profilePath = m_organizer->profilePath();
  FolderRedirects loaded =
      profilePath.isEmpty()
          ? FolderRedirects()
          : FolderRedirects::read(profilePath + "/" + FolderRedirectsFile);
  std::scoped_lock lock(m_redirectsMutex);
  m_redirects        = std::move(loaded);
  m_redirectsProfile = profilePath;
}

void Game::prepareForDirectoryRefresh(const QString& profilePath)
{
  lookForConversions(false);
  FolderRedirects loaded =
      FolderRedirects::read(profilePath + "/" + FolderRedirectsFile);
  std::scoped_lock lock(m_redirectsMutex);
  m_redirects        = std::move(loaded);
  m_redirectsProfile = profilePath;
}

void Game::refreshAll()
{
  // a refresh that is already running does not know about the change: once more after it
  m_organizer->onNextRefresh(
      [this] {
        m_organizer->refresh(true);
      },
      true);
}

void Game::setModFolder(const QStringList& modNames, const QString& folder)
{
  if (!m_organizer || gameRunning()) {
    return;
  }
  const QString profilePath = m_organizer->profilePath();
  if (profilePath.isEmpty()) {
    return;
  }
  const QString clean = folder.trimmed();
  bool changed        = false;
  {
    std::scoped_lock lock(m_redirectsMutex);
    if (m_redirectsProfile != profilePath) {
      m_redirects        = FolderRedirects::read(profilePath + "/" + FolderRedirectsFile);
      m_redirectsProfile = profilePath;
    }
    for (const QString& modName : modNames) {
      if (m_redirects.target(modName) != clean) {
        // Switching target resets any custom source-folder subset
        m_redirects.set(modName, clean);
        changed = true;
      }
    }
    if (changed) {
      QString err;
      if (!m_redirects.write(profilePath + "/" + FolderRedirectsFile, &err)) {
        log::error("could not save folder redirects: {}", err);
      }
    }
  }
  if (changed) {
    refreshAll();
  }
}

void Game::setModFolderSources(const QString& modName, const QStringList& sources)
{
  if (!m_organizer || gameRunning() || modName.isEmpty()) {
    return;
  }
  const QString profilePath = m_organizer->profilePath();
  if (profilePath.isEmpty()) {
    return;
  }
  bool changed = false;
  {
    std::scoped_lock lock(m_redirectsMutex);
    if (m_redirectsProfile != profilePath) {
      m_redirects        = FolderRedirects::read(profilePath + "/" + FolderRedirectsFile);
      m_redirectsProfile = profilePath;
    }
    const FolderRedirect cur = m_redirects.entry(modName);
    if (cur.target.isEmpty()) {
      return;
    }
    if (cur.sources != sources) {
      m_redirects.set(modName, cur.target, sources);
      changed = true;
      QString err;
      if (!m_redirects.write(profilePath + "/" + FolderRedirectsFile, &err)) {
        log::error("could not save folder redirects: {}", err);
      }
    }
  }
  if (changed) {
    refreshAll();
  }
}

void Game::removeModFromRedirects(const QString& modName)
{
  if (!m_organizer || modName.isEmpty()) {
    return;
  }
  const QString profilePath = QDir::cleanPath(m_organizer->profilePath());
  if (!profilePath.isEmpty()) {
    const QDir profilesDir(QFileInfo(profilePath).absolutePath());
    for (const QString& sub :
         profilesDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
      const QString file = profilesDir.filePath(sub + "/" + FolderRedirectsFile);
      if (!QFileInfo::exists(file)) {
        continue;
      }
      FolderRedirects r = FolderRedirects::read(file);
      if (r.removeMod(modName)) {
        QString err;
        if (!r.write(file, &err)) {
          log::error("could not update {}: {}", file, err);
        }
      }
    }
  }
  reloadRedirects();
}

ModRedirectPlan Game::redirectPlanFor(const QString& modName, const QString& modPath) const
{
  FolderRedirect redir;
  {
    std::scoped_lock lock(m_redirectsMutex);
    redir = m_redirects.entry(modName);
  }
  if (redir.target.isEmpty()) {
    return {};
  }
  return planModRedirect(modPath, redir.target, conversionFolders(),
                         isFolderAvailable(redir.target), redir.sources);
}

ModRedirectPlan Game::redirectPlanFor(const QString& modName, const QString& modPath,
                                      const FolderRedirects& redirects,
                                      const QStringList& available) const
{
  const FolderRedirect redir = redirects.entry(modName);
  if (redir.target.isEmpty()) {
    return {};
  }
  return planModRedirect(modPath, redir.target, conversionFolders(),
                         available.contains(redir.target, Qt::CaseInsensitive),
                         redir.sources);
}

QStringList Game::playerFolders() const
{
  QStringList dirs;
  const auto add = [&](const QString& d) {
    dirs << d + "/save" << d + "/screenshots";
  };
  bool addedPatch = false;
  for (const QString& d :
       gameDirectory().entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if (d.compare("Vampire", Qt::CaseInsensitive) == 0) {
      add(d);
    } else if (d.compare("Unofficial_Patch", Qt::CaseInsensitive) == 0) {
      add(d);
      addedPatch = true;
    }
  }
  if (!addedPatch && patchInstalled()) {
    add("Unofficial_Patch");
  }
  for (const auto& c : conversions()) {
    add(c.folder);
  }
  return dirs;
}

MappingType Game::mappings() const
{
  MappingType m;

  // Nothing can be linked into a folder the file system does not know: it looks for the
  // rest of the path in the overwrite folder, not in the game. It knows Unofficial_Patch
  // only when an active mod has files for it, so an empty folder introduces it first.
  const QString empty = m_organizer->basePath() + "/empty";
  const auto introduce = [&](const QString& folder) {
    if (QDir().mkpath(empty)) {
      m.push_back({empty, folder, true, false});
    }
  };
  for (const QString& dir : playerFolders()) {
    if (dir.endsWith("/save")) {
      introduce(m_path + "/" + dir.section('/', 0, 0));
    }
  }

  // The patch's Vampire.exe deletes files of the original game from the real folder. Linked
  // to files that do not exist, they are not there for it, and nothing can be deleted.
  {
    QStringList roots = {m_path};
    if (const auto* list = m_organizer->modList()) {
      for (const QString& name : list->allModsByProfilePriority()) {
        const auto* mod = list->getMod(name);
        if (mod && list->state(name).testFlag(IModList::STATE_ACTIVE)) {
          roots.push_back(mod->absolutePath());
        }
      }
    }
    roots.push_back(m_organizer->overwritePath());
    QString exe;
    for (const QString& root : roots) {
      if (QFileInfo::exists(root + "/" + binaryName())) {
        exe = root + "/" + binaryName();  // the last one wins
      }
    }
    if (deletesGameFiles(exe) && QDir().mkpath(empty)) {
      introduce(m_path + "/Bin");
      for (const QString& f : filesPatchDeletes()) {
        if (std::any_of(roots.begin(), roots.end(), [&](const QString& root) {
              return QFileInfo::exists(root + "/" + f);
            })) {
          m.push_back({empty + "/hidden " + QFileInfo(f).fileName(), m_path + "/" + f,
                       false, false});
        }
      }
    }
  }

  // what the player makes belongs to the game: without this, new saves would go to the
  // overwrite folder, and the game started on its own would not know them
  const auto profile = m_organizer->profile();
  const bool ownSaves = profile && profile->localSavesEnabled();
  for (const QString& dir : playerFolders()) {
    if ((!ownSaves || !dir.endsWith("/save")) && QDir().mkpath(m_path + "/" + dir)) {
      m.push_back({m_path + "/" + dir, m_path + "/" + dir, true, true});
    }
  }

  // The profile's saves instead of the normal ones. A normal save is hidden by linking its
  // name to a file of the profile that does not exist (yet): the game does not see it, and
  // when it makes a save with this name, that one belongs to the profile.
  if (ownSaves) {
    for (const auto& s : saves(profile->absolutePath())) {
      if (QDir().mkpath(s.own) && QDir().mkpath(s.normal)) {
        m.push_back({s.own, s.normal, true, true});
        for (const QString& f : namesToHide(s.normal, s.own)) {
          m.push_back({s.own + "/" + f, s.normal + "/" + f, false, false});
        }
      }
    }
  }

  // settings of the profile instead of the game's
  if (profile && profile->localSettingsEnabled()) {
    introduce(documentsDirectory().absolutePath());
    for (const QString& f : iniFiles()) {
      m.push_back({profile->absolutePath() + "/" + f, documentsDirectory().absoluteFilePath(f),
                   false, false});
    }
  }

  // Settings of a total conversion, or of a patch that is a mod: the game makes the file
  // from their default.cfg when it runs for the first time.
  QStringList inMods;
  for (const auto& c : conversions()) {
    inMods.push_back(c.folder);
  }
  if (patchIsMod()) {
    inMods.push_back("Unofficial_Patch");
  }
  for (const QString& folder : inMods) {
    const QString normal = m_path + "/" + folder + "/cfg";
    const QString own    = profile && profile->localSettingsEnabled()
                               ? QString(profile->absolutePath() + "/settings of " + folder)
                               : normal;
    if (QDir().mkpath(own) && QDir().mkpath(normal)) {
      m.push_back({own + "/config.cfg", normal + "/config.cfg", false, false});
    }
  }
  return m;
}

ExecutableInfo Game::executableFor(const QString& title, const QString& folder) const
{
  // without -game the patch's own launcher menu would come up
  return ExecutableInfo(title, QFileInfo(gameDirectory().absoluteFilePath(binaryName())))
      .withArgument("-game")
      .withArgument(folder.contains(' ') ? "\"" + folder + "\"" : folder)
      .withWorkingDirectory(gameDirectory());
}

QList<ExecutableInfo> Game::executables() const
{
  // total conversions come and go with their mods: MainWindow::showConversions()
  QList<ExecutableInfo> list;
  if (patchInstalled()) {
    list.push_back(executableFor("Bloodlines", "Unofficial_Patch"));
  }
  list.push_back(executableFor(
      patchInstalled() ? "Bloodlines without the patch" : "Bloodlines", "Vampire"));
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
  {
    std::scoped_lock lock(m_conversionsMutex);
    if (!m_modPatchVersion.isEmpty()) {
      return m_modPatchVersion;
    }
  }
  return readPatchVersion(m_path);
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
std::vector<Game::Saves> Game::saves(const QString& profileFolder) const
{
  std::vector<Saves> all;
  for (const QString& dir : playerFolders()) {
    if (dir.endsWith("/save")) {
      const QString folder = dir.section('/', 0, 0);
      const QString normal = m_path + "/" + dir;
      const bool main      = QDir(normal) == savesDirectory();
      all.push_back({normal, m_organizer->basePath() + "/copy of the normal saves/" + folder,
                     profileFolder + "/saves" + (main ? QString() : "/" + folder)});
    }
  }
  return all;
}

void Game::profileChosen(IProfile* profile)
{
  // later when the program is still starting, the game's start asks as well
  if (profile && m_window && m_window->isVisible()) {
    askForSaves(profile);
  }
}

bool Game::askForSaves(IProfile* profile)
{
  QSettings settings(profile->absolutePath() + "/settings.ini", QSettings::IniFormat);
  const QString asked = "own_saves_begun";
  if (!profile->localSavesEnabled()) {
    settings.remove(asked);
    return true;
  }
  if (settings.value(asked).toBool()) {
    return true;
  }

  const QString own = profile->absolutePath() + "/saves";
  const int count   = int(listSaves(savesDirectory()).size());
  if (count > 0 && listSaves(QDir(own)).empty()) {
    QMessageBox box(QMessageBox::Question, tr("Saves of this profile"),
                    tr("The profile \"%1\" has its own saves, and there are none yet.\n\n"
                       "Do you want to begin with a copy of your %n normal save(s)?", "", count)
                        .arg(profile->name()),
                    QMessageBox::NoButton,
                    QApplication::activeModalWidget() ? QApplication::activeModalWidget()
                                                      : m_window);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(
        tr("Your normal saves stay as they are either way. You can also copy saves later: "
           "Profiles, \"Transfer Saves\"."));
    auto* copy  = box.addButton(tr("Copy my saves"), QMessageBox::AcceptRole);
    auto* empty = box.addButton(tr("Begin without saves"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(copy);
    box.exec();
    if (box.clickedButton() != copy && box.clickedButton() != empty) {
      return false;
    }
    if (box.clickedButton() == copy) {
      for (const auto& s : saves(profile->absolutePath())) {
        copySaves(s.normal, s.own);
        if (const auto missing = namesToHide(s.normal, s.own); !missing.isEmpty()) {
          QMessageBox::warning(m_window, tr("Saves of this profile"),
                               tr("%n save(s) could not be copied. Is the disk full?", "",
                                  int(missing.size())));
          return false;
        }
      }
    }
  }
  settings.setValue(asked, true);
  return true;
}

bool Game::prepareSaves()
{
  if (gameRunning()) {
    return true;  // a second program beside the game: nothing may change now
  }
  settleSaves();  // a start that failed

  const auto profile = m_organizer->profile();
  if (!profile || !profile->localSavesEnabled()) {
    return true;
  }
  if (!askForSaves(profile.get())) {
    return false;
  }
  for (const auto& s : saves(profile->absolutePath())) {
    if (!protectSaves(s.normal, s.copy)) {
      QMessageBox::warning(
          m_window, tr("The game was not started"),
          tr("This profile has its own saves. Before the game starts, your normal saves are "
             "copied so that nothing can happen to them. This did not work. Is the disk "
             "full?\n\n%1")
              .arg(QDir::toNativeSeparators(s.copy)));
      return false;
    }
    m_running.push_back(s);
  }
  return true;
}

void Game::settleSaves()
{
  if (m_running.empty()) {
    return;
  }
  if (gameRunning()) {
    // the player clicked "Unlock" and plays on
    QTimer::singleShot(3000, this, &Game::settleSaves);
    return;
  }
  for (const auto& s : m_running) {
    for (const QString& f : vtmb::settleSaves(s.normal, s.copy, s.own)) {
      log::info("the normal save {} changed in the game and was put back, the new one is in {}",
                f, s.own);
    }
  }
  m_running.clear();
}

bool Game::gameRunning() const
{
  const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (all == INVALID_HANDLE_VALUE) {
    return false;
  }
  bool found        = false;
  PROCESSENTRY32W p = {sizeof(p)};
  for (BOOL more = Process32FirstW(all, &p); more && !found; more = Process32NextW(all, &p)) {
    if (_wcsicmp(p.szExeFile, L"Vampire.exe") != 0) {
      continue;
    }
    found = true;  // when in doubt it is this one
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.th32ProcessID)) {
      wchar_t path[1024];
      DWORD size = 1024;
      if (QueryFullProcessImageNameW(h, 0, path, &size)) {
        std::error_code e;
        found = std::filesystem::equivalent(
                    path, gameDirectory().filePath(binaryName()).toStdWString(), e) ||
                e;
        if (!found && m_organizer) {
          // the one of a mod
          const QString running = QDir::cleanPath(QString::fromWCharArray(path, size));
          const auto under = [&](const QString& root) {
            const QString r = QDir::cleanPath(root);
            return !r.isEmpty() &&
                   running.startsWith(r + "/", Qt::CaseInsensitive);
          };
          found = under(m_organizer->modsPath()) || under(m_organizer->overwritePath());
        }
      }
      CloseHandle(h);
    }
  }
  CloseHandle(all);
  return found;
}

void Game::afterRun()
{
  const QString over = m_organizer->overwritePath();
  const auto move    = [](const QString& from, const QString& to) {
    QDir().mkpath(QFileInfo(to).absolutePath());
    // in one step: when it does not work, the old file is still there
    return MoveFileExW(QDir::toNativeSeparators(from).toStdWString().c_str(),
                       QDir::toNativeSeparators(to).toStdWString().c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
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
    QString to = m_path + "/" + dir;
    for (const auto& s : m_running) {
      if (s.normal == to) {
        to = s.own;
        break;
      }
    }
    for (const auto& f : QDir(over + "/" + dir).entryInfoList(QDir::Files)) {
      if (!move(f.absoluteFilePath(), to + "/" + f.fileName())) {
        log::error("{} could not be moved to {}", f.absoluteFilePath(), to);
      }
    }
  }
  settleSaves();

  // the folders mappings() made for conversions and a patch that are not in the game
  // folder themselves
  const bool running = gameRunning();
  if (!running) {
    QStringList modFolders;
    for (const auto& c : conversions()) {
      modFolders.push_back(c.folder);
    }
    if (patchIsMod()) {
      modFolders.push_back("Unofficial_Patch");
    }
    for (const QString& folder : modFolders) {
      if (QFileInfo::exists(m_path + "/" + folder + "/gameinfo.txt")) {
        continue;
      }
      for (const char* d : {"/save", "/screenshots", "/cfg", ""}) {
        QDir().rmdir(m_path + "/" + folder + d);  // fails when something is in it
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

  // What a BLSE mod or .vtm plugin wrote goes to the mod it belongs to, the strongest one:
  // in Overwrite it would be there for every profile. Not while the player plays on after
  // "Unlock", the game would no longer find the files.
  const auto list         = m_organizer->modList();
  const QStringList byPri = list->allModsByProfilePriority();
  std::set<QString> claimedBlse;
  std::set<QString> claimedVtm;
  for (auto it = byPri.rbegin(); !running && it != byPri.rend(); ++it) {
    const QString& name = *it;
    const auto* mod     = list->getMod(name);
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
      if (!claimedBlse.insert(f.toLower()).second) {
        continue;
      }
      const QString relPrefix  = BlseModsDir + "/" + f;
      const QString overModDir = over + "/" + relPrefix;
      if (QFileInfo(overModDir).isDir()) {
        QStringList made;
        for (QDirIterator fit(overModDir, QDir::Files | QDir::Hidden,
                              QDirIterator::Subdirectories);
             fit.hasNext();) {
          made.push_back(fit.next());
        }
        for (const QString& f2 : made) {
          const QString to = mod->absolutePath() + "/" + relPrefix + f2.mid(overModDir.size());
          if (!move(f2, to)) {
            log::warn("{} could not be moved to {}", f2, to);
          }
        }
      }
    }
    for (const auto& v :
         QDir(mod->absolutePath() + "/" + LoaderDir).entryInfoList({"*.vtm"}, QDir::Files)) {
      if (!claimedVtm.insert(v.fileName().toLower()).second) {
        continue;
      }
      take(LoaderDir + "/" + v.completeBaseName() + ".ini");
      take(LoaderDir + "/" + v.completeBaseName() + ".mcm.json");
      if (v.fileName().compare("blse.vtm", Qt::CaseInsensitive) == 0) {
        take(BlseDir + "/blse.ini");
      }
    }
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

  if (!patchInstalled() || !loaderInstalled()) {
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
              "Unofficial Patch. Install the patch into the game folder or as an active "
              "mod in this program.");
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
            "belong. Hold Shift while installing to open the Manual Installer instead.");
}

VersionInfo Installer::version() const
{
  return CodeVersion;
}

QList<PluginSetting> Installer::settings() const
{
  return {
      PluginSetting(
          "confirm_game_folders",
          tr("Ask before installing a download that already has the game's folders "
             "(Vampire, Unofficial_Patch, Bin, ...). The window has a button for the "
             "manual installer."),
          QVariant(false)),
      PluginSetting(
          "ask_for_name",
          tr("Ask for the mod name on every install, with a list of suggested names "
             "(Nexus mod name, file name, archive name) and a Manual button."),
          QVariant(false))};
}

QStringList Installer::conversionFolders() const
{
  const auto* game = dynamic_cast<const Game*>(m_organizer->managedGame());
  return game ? game->conversionFolders() : QStringList();
}

bool Installer::isArchiveSupported(std::shared_ptr<const IFileTree> tree) const
{
  // an installer with choices knows better
  for (const auto e : *tree) {
    if (e->isDir() && (e->compare("fomod") == 0 || e->astree()->exists("fomod"))) {
      return false;
    }
  }
  return recognize(nodeOf(tree, 6), conversionFolders()).shape != Shape::Unknown;
}

IPluginInstaller::EInstallResult Installer::install(GuessedValue<QString>& modName,
                                                    std::shared_ptr<IFileTree>& tree,
                                                    QString&, int&)
{
  if (QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)) {
    return RESULT_MANUALREQUESTED;
  }

  const QStringList conversions = conversionFolders();
  const Layout layout           = recognize(nodeOf(tree, 6), conversions);

  if (layout.shape != Shape::Unknown &&
      m_organizer->pluginSetting(name(), "ask_for_name").toBool()) {
    QDialog dlg(parentWidget());
    dlg.setWindowTitle(tr("Install Mod"));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    auto* v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(tr("Mod name:"), &dlg));
    auto* combo = new QComboBox(&dlg);
    combo->setEditable(true);
    combo->setMinimumWidth(420);
    QStringList items;
    const QString cur = QString(modName);
    for (const QString& variant : modName.variants()) {
      if (!variant.isEmpty() && !items.contains(variant)) {
        items.push_back(variant);
      }
    }
    if (!cur.isEmpty() && !items.contains(cur)) {
      items.prepend(cur);
    }
    combo->addItems(items);
    if (const int idx = combo->findText(cur); idx >= 0) {
      combo->setCurrentIndex(idx);
    } else {
      combo->setEditText(cur);
    }
    if (combo->completer()) {
      combo->completer()->setCaseSensitivity(Qt::CaseSensitive);
    }
    if (combo->lineEdit()) {
      combo->lineEdit()->selectAll();
    }
    v->addWidget(combo);

    auto* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    auto* manualBtn = buttons->addButton(tr("Manual..."), QDialogButtonBox::ActionRole);
    bool manual     = false;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(manualBtn, &QPushButton::clicked, &dlg, [&] {
      manual = true;
      dlg.reject();
    });
    v->addWidget(buttons);

    if (dlg.exec() == QDialog::Accepted) {
      const QString chosen = combo->currentText().trimmed();
      if (!chosen.isEmpty()) {
        modName.update(chosen, GUESS_USER);
      }
    } else if (manual) {
      const QString chosen = combo->currentText().trimmed();
      if (!chosen.isEmpty()) {
        modName.update(chosen, GUESS_USER);
      }
      return RESULT_MANUALREQUESTED;
    } else {
      return RESULT_CANCELED;
    }
  }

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
    if (m_organizer->pluginSetting(name(), "confirm_game_folders").toBool()) {
      return RESULT_NOTATTEMPTED;
    }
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

  case Shape::Conversion:
    // it is started with -game <folder>; a folder in the download already has the right name
    moveInto(layout.root.isEmpty() ? folder : layout.root.last(), everything);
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
    std::map<QAbstractButton*, QString> others;
    for (const QString& c : conversions) {
      others[box.addButton(QString(c).replace('&', "&&"), QMessageBox::ActionRole)] = c;
    }
    auto* manual = box.addButton(tr("Manual..."), QMessageBox::ActionRole);
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(blse);
    box.exec();
    if (box.clickedButton() == cancel) {
      return RESULT_CANCELED;
    }
    if (box.clickedButton() == manual) {
      return RESULT_MANUALREQUESTED;
    }
    const auto other = others.find(box.clickedButton());
    moveInto(other != others.end()         ? other->second
             : box.clickedButton() == patch ? QString("Unofficial_Patch")
             : box.clickedButton() == game  ? QString("Vampire")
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
