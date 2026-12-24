#ifndef VTMB_VTMBSAVES_H
#define VTMB_VTMBSAVES_H

#include <QString>
#include <QStringList>

// Saves of a profile. While the game runs, the file system shows it the profile's folder in
// place of its own save folder. That can fail in a corner: a save deleted by one of the
// game's two processes and written again by the other one reaches the real file with that
// name. So the normal saves are copied before the game starts and compared when it ended.
// Nothing here ever deletes the only copy of a save.
namespace vtmb
{

// before the game: makes <copy> the same as <normal>
bool protectSaves(const QString& normal, const QString& copy);

// after the game: normal saves that changed go to the profile, the copy takes their place.
// Returns their names.
QStringList settleSaves(const QString& normal, const QString& copy, const QString& own);

// The program was gone before the game ended. Who changed a normal save since then is not
// known, so both stay: the older one under a new name. Returns the names.
QStringList recoverSaves(const QString& normal, const QString& copy);

// names of the normal saves the profile has none of
QStringList namesToHide(const QString& normal, const QString& own);

// copies the saves of <from> that <to> does not have, returns how many
int copySaves(const QString& from, const QString& to);

}  // namespace vtmb

#endif  // VTMB_VTMBSAVES_H
