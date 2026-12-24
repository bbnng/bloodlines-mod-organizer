#ifndef VTMB_VTMBSYNC_H
#define VTMB_VTMBSYNC_H

#include "vtmbfiles.h"
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>

namespace MOBase
{
class IOrganizer;
class IProfile;
}  // namespace MOBase

namespace vtmb
{

// one line of the BLSE tab
struct OrderRow
{
  QString folder;
  bool enabled = false;
  QString mod;             // Mod Organizer's mod, empty when none holds the folder
  bool modActive = false;  // that mod is ticked
  bool inGameFolder = false;
  QString path;  // the folder that counts, empty when it is not installed
  ModManifest manifest;
  Issue issue;  // text is empty when all is well

  bool loads() const
  {
    return enabled && !path.isEmpty() && (inGameFolder || modActive);
  }
};

// a .vtm plugin the patch's loader loads
struct LoaderRow
{
  QString file;
  QString mod;  // empty: in the game folder
};

// Keeps the mod list and BLSE's loadorder.txt in the game folder the same, in both
// directions. The file belongs to BLSE: it, the Bloodlines Creation Kit and the player may
// change it at any time.
class Sync : public QObject
{
  Q_OBJECT;

public:
  Sync(MOBase::IOrganizer* organizer, QObject* parent = nullptr);

  void setGameFolder(const QString& path);
  QString orderFile() const;

  void start();              // the window is there: read the file, then watch it
  void schedule();           // the mod list changed: write the file in a moment
  bool writeOrder();         // mod list -> file, now
  bool readOrder();          // file -> mod list, now; false if there was nothing to do
  void profileChanged();     // the new profile's own order counts
  bool setOrder(const std::vector<OrderEntry>& all);  // from the BLSE tab

  std::vector<OrderRow> rows() const;
  std::vector<LoaderRow> loaderPlugins() const;
  QString installedBlse() const;  // path of the blse.vtm that loads, or empty

  // BLSE folders that lie in the game folder and are not in a mod of ours
  QStringList foldersInGame() const;
  // Moves them into mods of their own. The originals go to `backup`. Returns the new mods.
  QStringList adopt(const QStringList& folders, const QString& backup, QStringList& errors);

signals:
  void changed();

private:
  struct Mod
  {
    ModFolders f;
    QString path;
  };

  std::vector<Mod> mods() const;
  std::vector<ModFolders> modFolders() const;
  bool applyToMods(const LoadOrder& order);
  std::set<QString> foldersOff() const;
  void setFoldersOff(const std::set<QString>& off);
  QByteArray lastWritten() const;
  void setLastWritten(const QByteArray& bytes);
  void watch();

  MOBase::IOrganizer* m_organizer;
  QString m_game;
  QFileSystemWatcher m_watcher;
  QTimer m_write, m_read;
  bool m_busy = false, m_started = false;
};

}  // namespace vtmb

#endif  // VTMB_VTMBSYNC_H
