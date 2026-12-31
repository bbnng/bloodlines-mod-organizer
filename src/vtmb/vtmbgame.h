#ifndef VTMB_VTMBGAME_H
#define VTMB_VTMBGAME_H

#include "vtmbsync.h"
#include <mutex>
#include <uibase/iplugindiagnose.h>
#include <uibase/ipluginfilemapper.h>
#include <uibase/iplugingame.h>
#include <uibase/iplugininstallersimple.h>

namespace vtmb
{

// the plugins that are part of the program, new objects each time
std::vector<QObject*> createPlugins();

class Game : public MOBase::IPluginGame,
             public MOBase::IPluginDiagnose,
             public MOBase::IPluginFileMapper
{
  Q_OBJECT;
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginGame MOBase::IPluginDiagnose
                   MOBase::IPluginFileMapper);

public:
  static const QString Name;

  Sync* sync() const { return m_sync; }
  QString modsFolderBackup() const;  // where originals from the game folder go

  // IPlugin
  bool init(MOBase::IOrganizer* organizer) override;
  QString name() const override { return Name; }
  QString author() const override;
  QString description() const override;
  MOBase::VersionInfo version() const override;
  QList<MOBase::PluginSetting> settings() const override;

  // IPluginGame
  QString gameName() const override { return Name; }
  void detectGame() override;
  void initializeProfile(const QDir& directory, ProfileSettings settings) const override;
  std::vector<std::shared_ptr<const MOBase::ISaveGame>>
  listSaves(QDir folder) const override;
  bool isInstalled() const override;
  QIcon gameIcon() const override;
  QDir gameDirectory() const override;
  QDir dataDirectory() const override;
  void setGamePath(const QString& path) override;
  QDir documentsDirectory() const override;
  QDir savesDirectory() const override;
  QList<MOBase::ExecutableInfo> executables() const override;
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override;
  QString steamAPPId() const override { return "2600"; }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return "Vampire.exe"; }
  QString gameShortName() const override { return "vampirebloodlines"; }
  QString gameNexusName() const override { return "vampirebloodlines"; }
  QStringList validShortNames() const override { return {"vtmb"}; }
  QStringList iniFiles() const override;
  int nexusModOrganizerID() const override { return 0; }
  int nexusGameID() const override { return 437; }
  bool looksValid(QDir const& dir) const override;
  QString gameVersion() const override;

  // Vampire.exe always gets the folder to play, however it is started from here
  QString startArguments(const QFileInfo& binary, const QString& arguments) const;
  QStringList playerFolders() const;  // saves and screenshots, inside the game folder

  // Total conversions have a folder of their own beside Vampire, with a gameinfo.txt, and are
  // started with -game <folder>. They lie in the game folder or in a mod.
  struct Conversion
  {
    QString folder, title;
    bool operator==(const Conversion&) const = default;
  };
  std::vector<Conversion> conversions() const;  // the ones that can be played now
  QStringList conversionFolders() const;        // also those of mods that are off
  MOBase::ExecutableInfo executableFor(const QString& title, const QString& folder) const;
  void profileChosen(MOBase::IProfile* profile);
  bool patchInstalled() const;   // in the game folder or an active mod
  bool patchIsMod() const;       // only in a mod
  QString patchVersion() const;  // of the Unofficial Patch, empty without it
  QString getLauncherName() const override { return {}; }

  // Per-profile game folder redirects (e.g. a mod packed for Unofficial_Patch used in Comp_Mod).
  bool canRedirectMod(const QString& modName) const;
  QString modFolder(const QString& modName) const;  // empty: as packed
  QStringList modRedirectSources(const QString& modName) const;  // empty: all content folders
  QStringList modContentFolders(const QString& modName) const;   // cached packed content folders
  QString modGameFolderDisplay(const QString& modName) const;
  QString modGameFolderToolTip(const QString& modName) const;
  QStringList modEffectiveGameFolders(const QString& modName) const;
  QStringList allKnownGameFolders() const;
  bool isFolderAvailable(const QString& folder) const;
  QStringList foldersAvailableIn(const QStringList& activeModPaths) const;
  void setModFolder(const QStringList& modNames, const QString& folder);
  void setModFolderSources(const QString& modName, const QStringList& sources);
  void reloadRedirects();
  bool isGameRunning() const { return gameRunning(); }
  ModRedirectPlan redirectPlanFor(const QString& modName, const QString& modPath) const;
  ModRedirectPlan redirectPlanFor(const QString& modName, const QString& modPath,
                                  const FolderRedirects& redirects,
                                  const QStringList& available) const;
  void prepareForDirectoryRefresh(const QString& profilePath);

  // IPluginDiagnose
  std::vector<unsigned int> activeProblems() const override;
  QString shortDescription(unsigned int key) const override;
  QString fullDescription(unsigned int key) const override;
  bool hasGuidedFix(unsigned int key) const override;
  void startGuidedFix(unsigned int key) const override;

  // IPluginFileMapper
  MappingType mappings() const override;

signals:
  void conversionsChanged();

private:
  enum Problem : unsigned int
  {
    NoPatch = 1,
    NoBlse,
    Requirements,
    Order,
    Doubled
  };

  QString contentFolder() const;  // Unofficial_Patch when it is there, else Vampire
  bool patchInGameFolder() const;
  bool loaderInstalled() const;   // what loads .vtm files, in the game folder or a mod
  void lookForConversions(bool refreshOnRedirectChange = true);
  void removeModFromRedirects(const QString& modName);
  void refreshAll();
  void modsSwitched(const std::map<QString, MOBase::IModList::ModStates>& mods);
  void afterRun();
  void lookForProblems();

  // saves of a profile, one entry for each game folder with a save folder in it
  struct Saves
  {
    QString normal;  // the game's own folder
    QString copy;    // copy of it while the game runs
    QString own;     // the profile's folder
  };
  std::vector<Saves> saves(const QString& profileFolder) const;
  bool askForSaves(MOBase::IProfile* profile);  // once: begin with a copy or with none?
  bool prepareSaves();                          // before the game, false: do not start
  void settleSaves();                           // after the game
  bool gameRunning() const;

  MOBase::IOrganizer* m_organizer = nullptr;
  Sync* m_sync                    = nullptr;
  QMainWindow* m_window           = nullptr;
  QString m_path;
  std::vector<Saves> m_running;  // the game was started with these and is not settled yet

  // the program asks for the problems on another thread, where the mod list must not be
  // touched: they are looked for when something changed, and only handed out there
  mutable std::mutex m_problemsMutex;
  std::vector<unsigned int> m_problems;

  struct ModFolderSummary
  {
    QStringList contentFolders;
    bool hasBlse = false;
  };

  // the same: mods are looked through on other threads
  mutable std::mutex m_conversionsMutex;
  std::vector<Conversion> m_conversions;
  QStringList m_conversionFolders;
  QMap<QString, ModFolderSummary> m_modFolders;
  bool m_patch       = false;  // anywhere
  bool m_patchInMod  = false;
  bool m_loaderInMod = false;
  QString m_modPatchVersion;

  mutable std::mutex m_redirectsMutex;
  FolderRedirects m_redirects;
  QString m_redirectsProfile;
};

class Installer : public MOBase::IPluginInstallerSimple
{
  Q_OBJECT;
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginInstaller MOBase::IPluginInstallerSimple);

public:
  bool init(MOBase::IOrganizer* organizer) override;
  QString name() const override { return "Bloodlines Installer"; }
  QString author() const override;
  QString description() const override;
  MOBase::VersionInfo version() const override;
  QList<MOBase::PluginSetting> settings() const override;

  unsigned int priority() const override { return 200; }  // before the general ones
  bool isManualInstaller() const override { return false; }
  bool
  isArchiveSupported(std::shared_ptr<const MOBase::IFileTree> tree) const override;
  EInstallResult install(MOBase::GuessedValue<QString>& modName,
                         std::shared_ptr<MOBase::IFileTree>& tree, QString& version,
                         int& nexusID) override;

private:
  QStringList conversionFolders() const;
  MOBase::IOrganizer* m_organizer = nullptr;
};

}  // namespace vtmb

#endif  // VTMB_VTMBGAME_H
