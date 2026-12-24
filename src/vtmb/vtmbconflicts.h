#ifndef VTMB_VTMBCONFLICTS_H
#define VTMB_VTMBCONFLICTS_H

#include "../shared/fileregisterfwd.h"

namespace vtmb
{

// Which mods bring a game file, counting every place the game looks for it.
//
// Mod Organizer compares paths, so "blse/mods/a/models/x.mdl" and "blse/mods/b/models/x.mdl"
// are two files for it. For the game they are one, and one of them wins. This gives the
// conflict display the mods in the order the game sees them.
struct Providers
{
  MOShared::OriginID origin = MOShared::InvalidOriginID;  // the winner
  bool archive              = false;
  MOShared::AlternativesVector alternatives;  // the others, the weakest first

  // where a mod stands, the winner is the last; -1 when it does not bring the file
  int place(MOShared::OriginID id) const;
};

// `self`: the mod that is looked at. When it brings the file in several places, `file` is the
// one that counts for it.
Providers providers(const MOShared::DirectoryEntry& root, const MOShared::FileEntry& file,
                    MOShared::OriginID self);

}  // namespace vtmb

#endif  // VTMB_VTMBCONFLICTS_H
