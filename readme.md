# Bloodlines Mod Organizer

A mod manager for *Vampire: The Masquerade – Bloodlines* and the
[Bloodlines Script Extender (BLSE)](https://github.com/bbnng/bloodlines-script-extender). It is
[Mod Organizer 2](https://github.com/ModOrganizer2/modorganizer), made to fit this one game.

Your game folder stays clean: every mod lives in a folder of its own, and the game only sees the mods while it runs
from the program. Switch a mod off and it is gone, without a trace.

**[Download the newest version](https://github.com/bbnng/bloodlines-mod-organizer/releases/latest)**

## What is different from Mod Organizer 2

- **Mods go where this game needs them:** `Bin`, `Unofficial_Patch`, `Vampire` and the game's main folder. The original
  only fills one data folder.
- **The installer knows the mods of this game:** BLSE mod folders, `.vtm` plugins, loose game files, archives with
  several mods. Most mods install without a question.
- **One order for everything:** the mod list and BLSE's `loadorder.txt` follow each other. Change the order in one, and
  the other changes too. Your comments and switched-off lines in the file stay.
- **Conflicts** are also found between files in two different BLSE mod folders.
- **BLSE tab:** what BLSE loads and in which order, its logs, and a button that takes over the BLSE mods you already
  have in the game folder.
- **Warnings** for missing requirements, mods that load too early, mods installed twice, a missing BLSE or Unofficial
  Patch, and for switching off a mod whose items may be in your saves.
- **Your changes to a mod's settings** (`.ini`) survive an update of the mod.
- **Profiles** can have their own game settings, their own saves and their own **Overwrite** folder (Profiles window
  or right-click Overwrite). Your normal saves are never touched, and generated files from graphics mods or overhauls
  stay isolated to their profile.
- **Total conversions** with a game folder of their own, such as Clan Quest UPgraded, install like any other mod. Tick
  one and its game automatically appears in the list next to Run (and hides again when you switch it off or change to a
  profile without it, keeping any per-profile settings intact). Each profile remembers the executable you last picked.
- **`.exe` mod installers:** drag an `.exe` installer onto the mod list (or choose **Install mod...** / **All Mods →
  Install from .exe installer...**). The program runs the installer against a temporary copy of your game folder and
  imports only the new and changed files into a mod, leaving your real game folder clean.
- **One copy of a mod for every game:** right-click a mod and choose its game folder for the current profile. A skin
  packed for `Unofficial_Patch` can go to a total conversion in another profile. For mods with multiple overhaul
  folders, you can choose which folders from the mod to include. The **Game Folder** column, the search box and the
  filter sidebar let you sort and filter mods by where they go.
- **Starts the right game:** the Unofficial Patch, a total conversion or the game without the patch, whatever you choose
  next to Run.
- A faster [virtual file system](https://github.com/bbnng/usvfs) with working fonts, so that mods like
  [GiltUI](https://github.com/bbnng/gilt-ui) look right.
- Safer handling of downloads: an archive cannot write outside its own mod folder.

It lives next to a normal Mod Organizer 2 and shares no settings, instances or logins with it.

## Requirements

- Windows 10 or 11, 64-bit
- *Vampire: The Masquerade – Bloodlines* (Steam or GOG) with the **Unofficial Patch**
- **BLSE** for BLSE mods. You can install it in the program like any other mod.

## Installing

1. Download the zip from the [releases page](https://github.com/bbnng/bloodlines-mod-organizer/releases) and extract it
   to any folder **outside** the game folder.
2. Start `BloodlinesModOrganizer.exe` and choose your `Vampire.exe`.
3. Drag mod archives into the window, or use the button in the top left corner to install them.
4. If you already have BLSE mods in the game folder: open the **BLSE** tab and let the program take them over.
5. Press **Run**. Mods are only active when the game is started from here.

To update, extract the new version over the old one; your mods and profiles stay. To remove the program, delete its
folder. Mods and profiles are in the folder you chose when you created the instance.

## Good to know

- This is a beta. Back up your saves before you start.
- Maps load a few seconds slower than without the program.
- The program is not signed, so Windows may ask before the first start.
- Programs that change the game's files (map editors and the like) only see your mods when you start them from here.
- A mod is a program: only install mods from people you trust.

## Reporting a problem

Please use the [issues page](https://github.com/bbnng/bloodlines-mod-organizer/issues) here and attach the files from
the program's `logs` folder. Do not report problems of this program to the Mod Organizer 2 team.

## Building

`packaging\build.ps1` builds everything from nothing: Mod Organizer 2's other parts at fixed versions
(`packaging\sources.txt`), Qt, the libraries, the program and the zip. You need Visual Studio with "Desktop development
with C++", Git, 7-Zip and about 15 GB of space.

```
powershell -ExecutionPolicy Bypass -File packaging\build.ps1 -Root C:\bmo
```

GitHub Actions runs the same script, and every release comes from there. Our own code is in `src\vtmb`. Tests:

- `tests\vtmb`: the rules (load order, recognizing downloads, saves), a few seconds, no window
- `tests\ui`: operates the finished program with a made-up game, on a hidden desktop

To publish a version: change `AppVersion` in `src\vtmb\vtmbapp.h`, write `.github\release-notes\<version>.md`, let the
build pass and push a tag with the name of the version, for example `b0.2`. The release takes the zip of that build.

## Credits and licence

Almost everything here is the work of the **Mod Organizer 2** team: Tannin, who created it, LePresidente, Silarn, erasmux,
AL12, LostDragonist, AnyOldName3, isa, Holt59, Project579, przester, Qudix, RJ, Jonathan Feenstra and many others. The icon
is a red version of their logo. This project is not made or supported by them.

Free software under the [GNU General Public License 3.0](LICENSE), like Mod Organizer 2. Not affiliated with the makers or
owners of the game.
