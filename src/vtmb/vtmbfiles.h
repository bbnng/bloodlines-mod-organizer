#ifndef VTMB_VTMBFILES_H
#define VTMB_VTMBFILES_H

// What Bloodlines Mod Organizer knows about Vampire: The Masquerade - Bloodlines and
// BLSE (Bloodlines Script Extender) files. Qt Core only: no window, no Mod Organizer
// class, so tests/vtmb can check it on its own.
//
// The rules follow BLSE's source (src/mod_paths.cpp, src/plugin_info.cpp), which is the
// one that reads these files in the game.

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <optional>
#include <set>
#include <vector>

namespace vtmb
{

// paths inside the game folder
inline const QString LoaderDir     = QStringLiteral("Bin/loader");
inline const QString BlseDir       = QStringLiteral("Bin/loader/blse");
inline const QString BlseModsDir   = QStringLiteral("Bin/loader/blse/mods");
inline const QString LoadOrderPath = QStringLiteral("Bin/loader/blse/mods/loadorder.txt");

// folders inside the game's own content folder (Vampire, Unofficial_Patch) or a BLSE mod
bool isAssetFolder(const QString& name);

// ---- versions ("1.0", "b0.5.48", "v2.1") ----------------------------------------------
bool validVersion(const QString& s);
int compareVersions(const QString& a, const QString& b);  // -1, 0, 1

// ---- mod.ini ---------------------------------------------------------------------------
struct Requirement
{
  QString folder;
  QString minVersion;  // empty: any
};

struct ModManifest
{
  bool present = false;
  QString name, version, author, description, requiresBlse;
  std::vector<Requirement> requirements;
  QString error;  // BLSE switches a mod with a broken mod.ini off
};

ModManifest parseManifest(const QByteArray& text);
ModManifest readManifest(const QString& blseModFolder);

// ---- loadorder.txt ---------------------------------------------------------------------
struct OrderEntry
{
  QString folder;
  bool enabled = true;

  bool operator==(const OrderEntry&) const = default;
};

// The file as it is, line by line. Only the lines of the folders that are set change;
// comments, blank lines and the lines of mods that are not installed stay.
class LoadOrder
{
public:
  static LoadOrder parse(const QByteArray& text);
  static LoadOrder read(const QString& file);  // a missing file is an empty order

  // the folders in order; of a folder listed twice only the first counts, as in BLSE
  std::vector<OrderEntry> entries() const;
  bool contains(const QString& folder) const;

  // Puts `managed` in this order into the lines those folders have now; folders without a
  // line come last. All other lines keep their place.
  void apply(const std::vector<OrderEntry>& managed);

  // the whole order at once, unlisted lines keep their place (used by the BLSE tab)
  void setEntries(const std::vector<OrderEntry>& all) { apply(all); }

  // removes the line of a folder
  void remove(const QString& folder);

  QByteArray toBytes() const;
  bool write(const QString& file, QString* error = nullptr) const;  // atomic

private:
  struct Line
  {
    QString folder;  // empty for a comment, a blank line or a second line of a folder
    bool enabled = true;
    QString text;     // the whole line when `folder` is empty
    QString comment;  // " # ..." behind the folder's name
  };

  std::vector<Line> m_lines;
};

// ---- order between Mod Organizer mods and BLSE folders ----------------------------------
// One Mod Organizer mod can hold no, one or several BLSE folders.
struct ModFolders
{
  QString mod;          // Mod Organizer's name
  bool active = false;  // ticked in the mod list
  bool onlyBlse = true;  // holds nothing but BLSE folders
  QStringList folders;   // in Bin/loader/blse/mods, alphabetical
};

// The BLSE order that belongs to the mod list. `mods` has the lowest priority first;
// `foldersOff` are folders switched off one by one (lower case). When two mods hold the same
// folder, the active one with the highest priority decides its place.
std::vector<OrderEntry> orderFromMods(const std::vector<ModFolders>& mods,
                                      const std::set<QString>& foldersOff);

// What the mod list must look like to match a loadorder.txt somebody else changed.
struct ModListChange
{
  QStringList order;             // the mods with BLSE folders, lowest priority first
  QMap<QString, bool> active;    // only the mods that must change
  std::set<QString> foldersOff;  // lower case

  bool reorders = false;
};

ModListChange modsFromOrder(const std::vector<ModFolders>& mods,
                            const std::set<QString>& foldersOff,
                            const LoadOrder& order);

// ---- requirements ------------------------------------------------------------------------
struct InstalledFolder
{
  QString folder;
  ModManifest manifest;
};

struct Issue
{
  QString folder;
  QString text;
  bool fatal = false;    // BLSE switches the mod off
  QString moveBehind;    // set when only the order is wrong: load `folder` after this one
};

// `loading` are the folders that load, in load order. An empty BLSE version is not checked.
std::vector<Issue> checkRequirements(const std::vector<InstalledFolder>& loading,
                                     const QString& blseVersion);

// the version inside blse.vtm, or empty
QString blseVersion(const QString& blseVtm);

// ---- one file for the game, several places -------------------------------------------------
// The game finds the same file in a BLSE mod folder, in Unofficial_Patch and in Vampire, in
// this order. Two mods conflict when they bring the same game file, wherever they put it.
struct GameFile
{
  QString key;    // "materials/hud/x.vmt" in lower case; empty: not a file the game looks up
  int layer = 0;  // higher wins: 0 Vampire, 1 Unofficial_Patch or a conversion, 2 BLSE
};

GameFile gameFile(const QString& pathInGameFolder,
                  const QStringList& conversions = {});

// ---- downloads --------------------------------------------------------------------------
enum class Shape
{
  Unknown,
  GameFolder,   // holds Bin, Unofficial_Patch, Vampire or a whole new game folder
  BlseFolders,  // one or more BLSE mod folders
  BlseContent,  // the inside of one BLSE mod folder
  Assets,       // models, materials, ... without a sign of BLSE
  LoaderFiles,  // .vtm with its settings: Bin/loader
  Translation,  // name_language.txt: Bin/loader/blse/translations
  Scripts,      // .py
  Plugins,      // .dll
  Conversion    // the inside of a total conversion's own game folder
};

// a download's folder, as far as it is needed to tell its shape
struct Node
{
  QString name;
  std::vector<Node> dirs;
  QStringList files;

  const Node* dir(const QString& name) const;
  bool hasFile(const QString& name) const;
};

struct Layout
{
  Shape shape = Shape::Unknown;
  QStringList root;         // the folder inside the download that holds the content
  QStringList blseFolders;  // for BlseFolders
};

// `conversions`: names of the total conversions' folders that are known already ("CQM"), an
// addition for one of them needs no gameinfo.txt
Layout recognize(const Node& download, const QStringList& conversions = {});

// readme, license and pictures at the top of a download
bool isDocumentation(const QString& fileName);

// Does this path of a downloaded archive stay inside the folder it is unpacked to? Not
// with "..", a drive, a stream or a start at the root.
bool staysInside(const QString& path);

// Start parameters of Vampire.exe with "-game <folder>" in front, unless they already name a
// folder or ask for the patch's own launcher menu.
QString withGameFolder(const QString& arguments, const QString& folder);

// the folder behind "-game" in start parameters, empty without one
QString chosenGameFolder(const QString& arguments);

// the game's name in a gameinfo.txt, fit for a menu; empty when there is none
QString gameTitle(const QByteArray& gameinfo);

// a safe BLSE folder name from a mod's name: "GiltUI 1.3" -> "giltui_1_3"
QString folderNameFrom(const QString& modName);

// ---- settings that survive an update --------------------------------------------------------
// `fresh`: the new version's file, `installed`: the file as the old version brought it (may be
// empty when unknown), `edited`: the player's. Values the player changed are kept, new settings
// and the author's new defaults come in.
QByteArray mergeSettings(const QByteArray& fresh, const QByteArray& installed,
                         const QByteArray& edited);

// settings files inside a mod: Bin/loader/*.ini, blse/*.ini, <mod>/<mod>.ini
bool isSettingsFile(const QString& pathInGameFolder);

// ---- per-profile game folder redirects --------------------------------------------------
inline const QString FolderRedirectsFile = QStringLiteral("vtmb_folders.txt");

struct FolderRedirect
{
  QString target;       // target game folder ("CQU"); empty = as packed
  QStringList sources;  // empty = all content folders of the mod

  bool operator==(const FolderRedirect&) const = default;
};

// Which game folder a mod's content files go to in one profile. Stored in the profile's
// folder, one "mod=folder" (or "mod=folder|src1|src2") line per redirected mod. Missing
// or empty means "as packed".
class FolderRedirects
{
public:
  static FolderRedirects parse(const QByteArray& bytes);
  static FolderRedirects read(const QString& file);

  QString target(const QString& mod) const;       // empty: as packed
  QStringList sources(const QString& mod) const;  // empty: all content folders
  FolderRedirect entry(const QString& mod) const;
  void set(const QString& mod, const QString& folder, const QStringList& sources = {});
  bool renameMod(const QString& oldName, const QString& newName);
  bool removeMod(const QString& mod);
  bool empty() const { return m_entries.isEmpty(); }
  QMap<QString, QString> all() const;

  QByteArray toBytes() const;
  bool write(const QString& file, QString* error = nullptr) const;  // removes file when empty

private:
  QMap<QString, FolderRedirect> m_entries;  // mod name -> redirect
};

// Content folders inside a mod, in merge order (lowest to highest precedence):
// Vampire, then Unofficial_Patch, then conversion folders alphabetically.
QStringList contentFolders(const QStringList& topDirs,
                           const QStringList& conversionFolders);

// True when a mod provides a game folder of its own (the Unofficial Patch or a total
// conversion) and therefore must not be redirected.
bool isGameFolderProvider(const QString& modPath);

// True when a mod has at least one content folder and is not a patch or conversion itself.
bool canRedirectMod(const QString& modPath, const QStringList& conversionFolders,
                    QStringList* outContentFolders = nullptr);

struct ModRedirectPlan
{
  bool redirected      = false;
  bool targetAvailable = true;
  QString targetFolder;
  QStringList allContentFolders;  // all content folders in the mod (skipped at top level)
  QStringList contentFolders;     // selected folders to mount into targetFolder (merge order)
};

ModRedirectPlan planModRedirect(const QString& modPath, const QString& chosenTarget,
                                const QStringList& conversionFolders,
                                bool targetAvailable,
                                const QStringList& chosenSources = {});

// ---- .exe installer staging & diff ------------------------------------------------------
struct StagingEntry
{
  qint64 size    = 0;
  qint64 mtimeMs = 0;
  QString sourcePath;
  quint64 fileId = 0;      // of the copy: installers put a new file in place of the old one
  bool staged    = true;   // false: left out of the temporary folder to save time
  bool stock     = true;   // the original game's: always there, never needed in a mod
};

struct StagingDiff
{
  QStringList added;
  QStringList modified;

  bool empty() const { return added.isEmpty() && modified.isEmpty(); }
  qsizetype total() const { return added.size() + modified.size(); }
};

// "VTMBup121.rc1 80 2 2026-01-02T03-04Z AbCd1234.exe": the names Nexus gives downloads
struct ExeDownload
{
  QString name;
  int modId = 0;
};
ExeDownload parseExeDownload(const QString& exeFileName);
QString suggestModNameFromExe(const QString& exeFileName);

// Does this file belong to the original game, which every mod can rely on?
bool isStockFile(const QString& relPath);

// The Unofficial Patch's Vampire.exe deletes these from the game folder before every start,
// among them files of the original game.
QStringList filesPatchDeletes();
bool deletesGameFiles(const QString& exe);
quint64 fileIdOf(const QString& file);

// Installers put shortcuts on the desktop that lead into the temporary folder. This
// remembers what was there before and puts it back.
class ShortcutGuard
{
public:
  explicit ShortcutGuard(const QStringList& folders);
  // removes the shortcuts that contain "target", returns how many
  int restore(const QString& target) const;

private:
  QStringList m_folders;
  QMap<QString, QByteArray> m_before;
};
QString detectExeInstallerArgs(const QString& exePath, const QString& stagingNativeDir);
bool shouldSkipStagingBaseline(const QString& relPath);
bool shouldSkipFastStaging(const QString& relPath);
bool shouldSkipCapturedFile(const QString& relPath);
// What an installer left in the temporary folder, compared with what was put there. Files
// it wrote again without a change count too, unless the original game has them anyway:
// without them the mod would only work beside whatever the game folder had that day.
StagingDiff diffStagingDirectory(const QString& stagingDir,
                                 const QMap<QString, StagingEntry>& baseline);

}  // namespace vtmb

#endif  // VTMB_VTMBFILES_H
