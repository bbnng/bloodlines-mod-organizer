// Stands in for an installer (.exe): takes /DIR="..." and copies the folder "<own name> files" there the way Inno Setup
// does: each file under another name first, then in place of the old one, with the time it had in the installer.
// "<own name>.txt" can hold: exit=<code>, stay (leaves a program running out of the new folder)
#include <Windows.h>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;
// what the program looks for to know the kind of installer
extern "C" __declspec(dllexport) const char kind[] = "Inno Setup Setup Data (5.5.7) (u)";
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
  wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
  std::wstring dir; bool stay = false;
  for (int i = 1; i < __argc; ++i) { const std::wstring a = __wargv[i]; if (a.rfind(L"/DIR=", 0) == 0) dir = a.substr(5); if (a == L"/stay") stay = true; }
  if (stay) { Sleep(4000); return 0; }
  const fs::path base = fs::path(self).replace_extension(), to = dir;
  { std::ofstream o(base.wstring() + L" started.txt"); o << (dir.empty() ? "no folder" : "folder") << ", Vampire.exe " << fs::exists(to / "Vampire.exe") << ", packs " << fs::exists(to / "Vampire/pack000.vpk") << ", old patch " << fs::exists(to / "Unofficial_Patch"); }
  if (dir.empty()) return 1;
  std::wifstream plan(base.wstring() + L".txt"); int code = 0; bool leave = false; std::wstring line;
  while (std::getline(plan, line)) { if (line.rfind(L"exit=", 0) == 0) code = std::stoi(line.substr(5)); if (line == L"stay") leave = true; }
  fs::remove_all(to / "Bin/loader");  // the patch empties this folder first
  const fs::path from = base.wstring() + L" files";
  for (auto& e : fs::recursive_directory_iterator(from)) {
    if (!e.is_regular_file()) continue;
    const fs::path f = to / fs::relative(e.path(), from), tmp = f.parent_path() / L"is-TEST.tmp";
    fs::create_directories(f.parent_path()); fs::copy_file(e.path(), tmp, fs::copy_options::overwrite_existing); fs::last_write_time(tmp, e.last_write_time());
    fs::remove(f); fs::rename(tmp, f);
  }
  if (leave) {
    fs::copy_file(self, to / "Vampire.exe", fs::copy_options::overwrite_existing);
    STARTUPINFOW s{sizeof s}; PROCESS_INFORMATION p{}; std::wstring cmd = L"\"" + (to / "Vampire.exe").wstring() + L"\" /stay";
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &s, &p)) { CloseHandle(p.hThread); CloseHandle(p.hProcess); }
  }
  return code;
}
