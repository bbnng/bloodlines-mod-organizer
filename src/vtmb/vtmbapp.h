#ifndef VTMB_VTMBAPP_H
#define VTMB_VTMBAPP_H

// The program's own identity. It lives beside a normal Mod Organizer 2 on the same PC and
// must never share its settings, instances or logins, nor update itself to it.
//
// The version resource (version.rc) keeps the version of the Mod Organizer 2 source this is
// built on: plugins and the migration of old settings look at that one.
namespace vtmb
{
inline constexpr char AppName[]    = "Bloodlines Mod Organizer";
inline constexpr char AppVersion[] = "b0.2";
inline constexpr char AppExe[]     = "BloodlinesModOrganizer.exe";
inline constexpr char AppId[]      = "BloodlinesModOrganizer";
inline constexpr char AppUrl[]     = "https://github.com/bbnng/bloodlines-mod-organizer";
}  // namespace vtmb

#endif  // VTMB_VTMBAPP_H
