// Stands in for the 32-bit Vampire.exe: looks at the folders like the loader, writes the files the
// game, BLSE and its mods write, and leaves a second process behind like Memory Limit Expansion.
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <string>
static void put(const char* file, const char* text, const char* mode = "wb") { FILE* f = fopen(file, mode); if (f) { fputs(text, f); fclose(f); } }
static std::string get(const char* file) { std::string s; if (FILE* f = fopen(file, "rb")) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); } else s = "(no file)"; return s; }
// what the game finds in its save folder, sorted
static std::string saves()
{
  std::string s; WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA("Unofficial_Patch\\save\\*.sav", &d);
  if (h != INVALID_HANDLE_VALUE) { do s += std::string(d.cFileName) + "=" + get((std::string("Unofficial_Patch\\save\\") + d.cFileName).c_str()) + ";"; while (FindNextFileA(h, &d)); FindClose(h); }
  return s;
}
// what a search answers, for every kind of file there is
static void finds(FILE* out)
{
  const char* const S = "Unofficial_Patch\\save\\";
  put("Unofficial_Patch\\save\\made.sav", "12345"); put("Unofficial_Patch\\save\\removed.sav", "x"); DeleteFileA("Unofficial_Patch\\save\\removed.sav");
  CreateDirectoryA("Unofficial_Patch\\newdir", nullptr); put("Unofficial_Patch\\newdir\\in.txt", "123");
  for (const char* f : {"Vampire.exe", "vampire.EXE", "nothing.txt", "no_folder\\nothing.txt", "Vampire", "Vampire\\", "Unofficial_Patch", "Unofficial_Patch\\gameinfo.txt", "Unofficial_Patch\\nothing.txt",
                        "Unofficial_Patch\\save\\made.sav", "Unofficial_Patch\\save\\MADE.SAV", "Unofficial_Patch\\save\\removed.sav", "Unofficial_Patch\\save\\hidden.sav", "Unofficial_Patch\\newdir\\in.txt", "Unofficial_Patch\\newdir", "Unofficial_Patch\\newdir\\no.txt",
                        "Bin\\loader\\blse.vtm", "Bin\\loader\\nothing.vtm", "Bin\\loader\\blse\\mods\\skin_a", "Bin\\loader\\blse\\mods\\skin_a\\mod.ini", "Bin/loader/blse/mods/skin_a/./MOD.ini", "Bin\\loader\\blse\\mods\\skin_a\\..\\skin_a\\mod.ini", "Bin\\loader\\blse\\mods\\skin_a\\nothing.ini", "Bin\\loader\\blse\\mods\\skin_a\\no_folder\\nothing.ini",
                        "Bin\\loader\\blse\\mods\\skin_a\\mod.*", "Bin\\loader\\blse\\mods\\skin_a\\no*.x", "Unofficial_Patch\\save\\*.sav", "Unofficial_Patch\\save\\m?de.sav", "bad|name", "nul", "", "C:\\Windows\\nothing.txt", "C:\\Windows\\explorer.exe", "C:\\"}) {
    WIN32_FIND_DATAA d; memset(&d, 0, sizeof d); SetLastError(77); const HANDLE h = FindFirstFileA(f, &d); const DWORD e = GetLastError(); std::string all;
    if (h != INVALID_HANDLE_VALUE) { do all += std::string(" ") + d.cFileName + "/" + std::to_string(d.nFileSizeLow) + "/" + std::to_string(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY); while (FindNextFileA(h, &d)); all += " then " + std::to_string(GetLastError()); FindClose(h); }
    if (h != INVALID_HANDLE_VALUE) fprintf(out, "find %s:%s\n", f, all.c_str()); else fprintf(out, "find %s: error %lu\n", f, e);
  }
  (void)S; LARGE_INTEGER q, a, b; QueryPerformanceFrequency(&q); WIN32_FIND_DATAA d; char f[260]; int found = 0;
  auto bench = [&](const char* what, const char* format, int n) { QueryPerformanceCounter(&a); for (int i = 0; i < n; ++i) { sprintf(f, format, i); const HANDLE h = FindFirstFileA(f, &d); if (h != INVALID_HANDLE_VALUE) { ++found; FindClose(h); } } QueryPerformanceCounter(&b); fprintf(out, "speed %s: %.1f us\n", what, 1e6 * (b.QuadPart - a.QuadPart) / q.QuadPart / n); };
  bench("missing in a mod folder", "Bin\\loader\\blse\\mods\\skin_a\\sound%d.wav", 3000); bench("missing in a real folder", "Unofficial_Patch\\sound%d.wav", 3000); bench("missing folder", "Unofficial_Patch\\sound\\a%d.wav", 3000); bench("there, in a mod", "Bin\\loader\\blse\\mods\\skin_a\\mod.ini", 1000); bench("there, in the game", "Vampire.exe", 1000);
  char base[260]; GetCurrentDirectoryA(260, base); const std::string root = std::string(base) + "\\";
  auto attributes = [&](const char* what, const std::string& format, int n) { WIN32_FILE_ATTRIBUTE_DATA a2; QueryPerformanceCounter(&a); for (int i = 0; i < n; ++i) { sprintf(f, format.c_str(), i); GetFileAttributesExA(f, GetFileExInfoStandard, &a2); } QueryPerformanceCounter(&b); fprintf(out, "speed attributes, %s: %.1f us\n", what, 1e6 * (b.QuadPart - a.QuadPart) / q.QuadPart / n); };
  attributes("missing in a mod folder", root + "Bin\\loader\\blse\\mods\\skin_a\\sound%d.wav", 3000); attributes("missing in a real folder", root + "Unofficial_Patch\\sound%d.wav", 3000); attributes("missing folder", root + "Bin\\loader\\blse\\mods\\skin_a\\sound\\a%d.wav", 3000); attributes("there, in a mod", root + "Bin\\loader\\blse\\mods\\skin_a\\mod.ini", 3000);
}
int main(int argc, char** argv)
{
  const char* cmd = GetCommandLineA(); const bool second = strstr(cmd, "-second") != nullptr;
  FILE* out = fopen(second ? "Bin\\loader\\blse\\blse_server.log" : "Bin\\loader\\blse\\blse.log", "wb"); if (!out) return 3;
  char dir[MAX_PATH]; GetCurrentDirectoryA(MAX_PATH, dir);
  fprintf(out, "command %s\nfolder %s\n", cmd, dir);
  // the patch's Vampire.exe deletes these before every start
  fprintf(out, "cleaned");
  for (const char* f : {"loader.dll", "loader.ini", "dbghelp.dll", "dbghelp.ini", "steam.dll", "bin\\loader.dll", "bin\\loader.ini", "bin\\dbghelp.dll", "bin\\dbghelp.ini", "bin\\steam.dll", "a_basetexture.tth", "vampire.dat", "noseqence.txt"}) { const std::string full = std::string(dir) + "\\" + f; const bool there = GetFileAttributesA(full.c_str()) != INVALID_FILE_ATTRIBUTES; const int gone = remove(full.c_str()); if (there || gone == 0) fprintf(out, " %s", f); }
  fprintf(out, ".\n");
  WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA("Bin\\loader\\*.vtm", &d);
  if (h != INVALID_HANDLE_VALUE) { do fprintf(out, "vtm %s\n", d.cFileName); while (FindNextFileA(h, &d)); FindClose(h); }
  h = FindFirstFileA("Bin\\loader\\blse\\mods\\*", &d);
  if (h != INVALID_HANDLE_VALUE) { do if (d.cFileName[0] != '.') fprintf(out, "mod %s\n", d.cFileName); while (FindNextFileA(h, &d)); FindClose(h); }
  fprintf(out, "skin %s\n", get("Unofficial_Patch\\materials\\test\\skin.vmt").c_str());
  fprintf(out, "blse.vtm %d\n", (int)GetFileAttributesA("Bin\\loader\\blse.vtm") != -1);
  // a total conversion: what it brings, a save and settings of its own
  if (strstr(cmd, "-game TQM")) {
    fprintf(out, "conversion skin %s\nits settings %s\n", get("TQM\\materials\\test\\skin.vmt").c_str(), get("TQM\\cfg\\config.cfg").c_str());
    if (strstr(cmd, "-rewrite")) {
      put("TQM\\materials\\test\\skin.vmt", "rewritten");
      put("TQM\\materials\\test\\brand_new.vmt", "new_in_tqm");
    }
    if (strstr(cmd, "-newfile")) {
      put("TQM\\materials\\test\\in_mod.vmt", "created_in_mod");
    }
    put("TQM\\save\\quest.sav", "quest"); put("TQM\\cfg\\config.cfg", "volume \"0.3\"\r\n");
    fprintf(out, "end\n"); fclose(out); return 0;
  }
  // -saves: the first process overwrites quick.sav, saves and deletes gone.sav and leaves the
  // rest to the second, which writes gone.sav again and saves something new
  if (strstr(cmd, "-saves")) {
    put("Unofficial_Patch\\cfg\\config.cfg", "volume \"0.5\"\r\n");
    fprintf(out, "sees %s\nhidden.sav %s, attributes %d\n", saves().c_str(), get("Unofficial_Patch\\save\\hidden.sav").c_str(), (int)GetFileAttributesA("Unofficial_Patch\\save\\hidden.sav"));
    if (second) {
      Sleep(1500); put("Unofficial_Patch\\save\\gone.sav", "again"); put("Unofficial_Patch\\save\\world.sav", "world");
    } else {
      // a quick save: the last one gets another name, the new one takes its place
      put("Unofficial_Patch\\save\\quick.sav", "older"); fprintf(out, "aged %d\n", MoveFileExA("Unofficial_Patch\\save\\quick.sav", "Unofficial_Patch\\save\\quick1.sav", MOVEFILE_REPLACE_EXISTING));
      put("Unofficial_Patch\\save\\quick.sav", "quick of the profile");
      put("Unofficial_Patch\\save\\gone.sav", "first"); fprintf(out, "deleted %d\n", DeleteFileA("Unofficial_Patch\\save\\gone.sav"));
      put("Unofficial_Patch\\save\\part.tmp", "temp"); fprintf(out, "renamed %d\n", MoveFileExA("Unofficial_Patch\\save\\part.tmp", "Unofficial_Patch\\save\\auto.sav", MOVEFILE_REPLACE_EXISTING));
      STARTUPINFOA si = {sizeof si}; PROCESS_INFORMATION pi; char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
      std::string c = std::string("\"") + exe + "\" -second -saves"; CreateProcessA(exe, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
      Sleep(800);
    }
    fprintf(out, "after %s\nend\n", saves().c_str()); fclose(out); return 0;
  }
  // a font of a mod: Windows itself opens the file. Added four ways, removed the same ways (and then gone)
  { const char* a = "Bin\\loader\\blse\\mods\\giltui\\fonts\\Cinzel-400-normal.ttf"; const wchar_t* w = L"Bin\\loader\\blse\\mods\\giltui\\fonts\\Cinzel-400-normal.ttf"; wchar_t full[MAX_PATH]; GetFullPathNameW(w, MAX_PATH, full, nullptr);
    fprintf(out, "font added %d%d%d", AddFontResourceExW(full, FR_PRIVATE, nullptr), AddFontResourceExA(a, FR_PRIVATE, nullptr), AddFontResourceExW(L"no_font.ttf", FR_PRIVATE, nullptr));
    const int r1 = RemoveFontResourceExW(full, FR_PRIVATE, nullptr), r2 = RemoveFontResourceExA(a, FR_PRIVATE, nullptr), r3 = RemoveFontResourceExW(full, FR_PRIVATE, nullptr); fprintf(out, " removed %d%d%d\n", r1, r2, r3); }
  if (strstr(cmd, "-find")) { finds(out); fclose(out); return 0; }
  if (strstr(cmd, "-look")) { fclose(out); return 0; }
  if (second) { Sleep(2500); put("Unofficial_Patch\\save\\second.sav", "from the second process"); fprintf(out, "end\n"); fclose(out); return 0; }
  CreateDirectoryA("maps", nullptr); put("maps\\x.bspnul", "");
  CreateDirectoryA("Bin\\loader\\blse\\cache", nullptr); put("Bin\\loader\\blse\\cache\\merged.bin", "x");
  put("Bin\\loader\\blse\\mods\\needy\\needy.ini", "[needy]\r\nmade = by the game\r\n");
  put("Bin\\loader\\blse\\mods\\giltui\\giltui.ini", "changed_by_game = 1\r\n", "ab");
  put("Bin\\loader\\blse\\mods\\loadorder.txt", "brand_new\r\n", "ab");
  put("Unofficial_Patch\\cfg\\config.cfg", "volume \"0.5\"\r\n");
  put("Unofficial_Patch\\save\\first.sav", "from the game");
  STARTUPINFOA si = {sizeof si}; PROCESS_INFORMATION pi; char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, MAX_PATH);
  std::string c = std::string("\"") + exe + "\" -second"; fprintf(out, "second process %d\n", CreateProcessA(exe, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
  fclose(out); Sleep(800);
  return 0;  // first: the second one is still running
}
