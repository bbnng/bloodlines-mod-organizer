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
int main(int argc, char** argv)
{
  const char* cmd = GetCommandLineA(); const bool second = strstr(cmd, "-second") != nullptr;
  FILE* out = fopen(second ? "Bin\\loader\\blse\\blse_server.log" : "Bin\\loader\\blse\\blse.log", "wb"); if (!out) return 3;
  char dir[MAX_PATH]; GetCurrentDirectoryA(MAX_PATH, dir);
  fprintf(out, "command %s\nfolder %s\n", cmd, dir);
  WIN32_FIND_DATAA d; HANDLE h = FindFirstFileA("Bin\\loader\\*.vtm", &d);
  if (h != INVALID_HANDLE_VALUE) { do fprintf(out, "vtm %s\n", d.cFileName); while (FindNextFileA(h, &d)); FindClose(h); }
  h = FindFirstFileA("Bin\\loader\\blse\\mods\\*", &d);
  if (h != INVALID_HANDLE_VALUE) { do if (d.cFileName[0] != '.') fprintf(out, "mod %s\n", d.cFileName); while (FindNextFileA(h, &d)); FindClose(h); }
  fprintf(out, "skin %s\n", get("Unofficial_Patch\\materials\\test\\skin.vmt").c_str());
  fprintf(out, "blse.vtm %d\n", (int)GetFileAttributesA("Bin\\loader\\blse.vtm") != -1);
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
