#ifndef VTMB_VTMBINSTALL_H
#define VTMB_VTMBINSTALL_H

#include <QByteArray>
#include <QMap>
#include <QString>

class QSettings;

namespace vtmb
{

// The settings files (.ini) of a mod before another version is installed over it.
struct KeptSettings
{
  QMap<QString, QByteArray> edited;     // path inside the mod -> as they are now
  QMap<QString, QByteArray> installed;  // as the mod's download brought them, when known
};

KeptSettings keepSettings(const QString& modFolder);

// Called after the files of a download were put into `modFolder`: gives the player's settings
// back and takes version and author from mod.ini. `meta` is the mod's meta.ini.
void finishInstall(const QString& modFolder, const KeptSettings& kept, QSettings& meta);

}  // namespace vtmb

#endif  // VTMB_VTMBINSTALL_H
