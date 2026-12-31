#ifndef VTMB_VTMBEXEINSTALLER_H
#define VTMB_VTMBEXEINSTALLER_H

#include <QString>

class OrganizerCore;
class QWidget;

namespace vtmb
{

// Remove leftover staging folders from an earlier interrupted .exe install.
void cleanupStaleInstallerStaging(const QString& modsDir);

// Runs a Windows .exe mod installer against an isolated temporary copy of the game
// folder, diffs the result, and imports only new/modified files into a MO2 mod.
// Returns the name of the installed mod (empty if cancelled / failed).
QString runExeInstaller(OrganizerCore& core, const QString& exePath, int priority,
                        QWidget* parent, const QString& initModName = {});

}  // namespace vtmb

#endif  // VTMB_VTMBEXEINSTALLER_H
