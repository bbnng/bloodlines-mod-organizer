// Checks the Bloodlines rules without Mod Organizer: tests/vtmb/run.bat
#include "../../src/vtmb/vtmbfiles.h"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>

using namespace vtmb;

static int failed = 0, checks = 0;
static void check(bool ok, int line, const char* what)
{
  ++checks;
  if (!ok) {
    ++failed;
    std::printf("FAILED line %d: %s\n", line, what);
  }
}
#define CHECK(...) check((__VA_ARGS__), __LINE__, #__VA_ARGS__)
template <class A, class B> void eq(const A& a, const B& b, int line)
{
  ++checks;
  if (!(a == b)) {
    ++failed;
    std::printf("FAILED line %d:\n--- got\n%s\n--- wanted\n%s\n", line, QByteArray(a).constData(), QByteArray(b).constData());
  }
}
#define EQ(a, b) eq(QByteArray(a), QByteArray(b), __LINE__)

static QByteArray show(const std::vector<OrderEntry>& v)
{
  QStringList l;
  for (auto& e : v) l << (e.enabled ? "" : "-") + e.folder;
  return l.join(' ').toUtf8();
}

static void versions()
{
  CHECK(compareVersions("b0.5.48", "0.5.48") == 0);
  CHECK(compareVersions("0.8.10", "0.8.9") > 0);
  CHECK(compareVersions("1.0", "1") == 0);
  CHECK(compareVersions("", "0.1") < 0);
  CHECK(validVersion("b0.5.48") && validVersion("2") && !validVersion("1.") && !validVersion("x") && !validVersion(""));
}

static void manifest()
{
  auto m = parseManifest("\xEF\xBB\xBF; x\r\n[mod]\r\nname = Guard Talk\r\nversion=1.2\r\nrequires = blse_sample >= 1.0, other; third\r\nrequires_blse = b0.5.48\r\n[other]\nname = no\n");
  EQ(m.name.toUtf8(), "Guard Talk"); EQ(m.version.toUtf8(), "1.2");
  CHECK(m.requirements.size() == 3 && m.requirements[0].minVersion == "1.0" && m.requirements[1].folder == "other" && m.requirements[2].folder == "third");
  CHECK(m.error.isEmpty());
  CHECK(!parseManifest("[mod]\nversion = soon\n").error.isEmpty());
  CHECK(!parseManifest("[mod]\nrequires = a >= x.y\n").error.isEmpty());
}

static void loadOrder()
{
  const QByteArray file = "# header\r\n\r\na\r\n-gone # not installed\r\nb # mine\r\n# middle\r\n - c\r\na\r\nreal\r\n";
  auto o = LoadOrder::parse(file);
  EQ(show(o.entries()), "a -gone b -c real");
  // same order: only spacing of a changed line may differ
  auto p = o;
  p.apply({{"c", true}, {"b", false}, {"A", true}, {"new", true}});
  EQ(p.toBytes(), "# header\r\n\r\nc\r\n-gone # not installed\r\n-b # mine\r\n# middle\r\nA\r\na\r\nreal\r\nnew\r\n");
  // applying twice changes nothing
  auto q = LoadOrder::parse(p.toBytes());
  q.apply({{"c", true}, {"b", false}, {"A", true}, {"new", true}});
  EQ(q.toBytes(), p.toBytes());
  // nothing managed: byte for byte the same (except a missing last line break)
  auto r = LoadOrder::parse("# x\r\nfoo\r\n-bar\r\n"); r.apply({}); EQ(r.toBytes(), "# x\r\nfoo\r\n-bar\r\n");
  // a new file gets BLSE's header
  LoadOrder n; n.apply({{"x", true}}); CHECK(n.toBytes().startsWith("# BLSE mod folders") && n.toBytes().endsWith("\r\nx\r\n"));
  LoadOrder none; none.apply({}); CHECK(none.toBytes().isEmpty());
  QTemporaryDir d; const QString f = d.path() + "/Bin/loader/blse/mods/loadorder.txt";
  CHECK(p.write(f)); EQ(LoadOrder::read(f).toBytes(), p.toBytes());
}

static void sync()
{
  // MLE: no BLSE folder. Engine Fixes: a folder and a .vtm. Pack: two folders.
  std::vector<ModFolders> mods = {{"MLE", true, false, {}}, {"Engine Fixes", true, false, {"engine_fixes"}},
                                  {"Pack", true, true, {"p1", "p2"}}, {"GiltUI", false, true, {"giltui"}}};
  std::set<QString> off;
  EQ(show(orderFromMods(mods, off)), "engine_fixes p1 p2 -giltui");

  auto change = [&](const char* text) { return modsFromOrder(mods, off, LoadOrder::parse(text)); };
  auto c = change("engine_fixes\np1\np2\n-giltui\n");
  CHECK(!c.reorders && c.active.isEmpty() && c.foldersOff.empty());

  c = change("giltui\np1\np2\nengine_fixes\n");
  CHECK(c.reorders && c.order == QStringList({"GiltUI", "Pack", "Engine Fixes"}));
  CHECK(c.active.size() == 1 && c.active["GiltUI"]);

  // the .vtm of Engine Fixes stays: only its folder goes off
  c = change("-engine_fixes\np1\np2\n-giltui\n");
  CHECK(c.active.isEmpty() && c.foldersOff == std::set<QString>{"engine_fixes"});
  EQ(show(orderFromMods(mods, c.foldersOff)), "-engine_fixes p1 p2 -giltui");

  // one of two folders off, then the other too: the whole mod goes off
  c = change("engine_fixes\n-p1\np2\n-giltui\n");
  CHECK(c.active.isEmpty() && c.foldersOff == std::set<QString>{"p1"});
  c = change("engine_fixes\n-p1\n-p2\n-giltui\n");
  CHECK(c.active.size() == 1 && !c.active["Pack"] && c.foldersOff.empty());

  // torn apart: the mod stands where its last folder is
  c = change("p1\nengine_fixes\ngiltui\np2\n");
  CHECK(c.order == QStringList({"Engine Fixes", "GiltUI", "Pack"}));
  // a folder without a line loads last
  c = change("p1\np2\ngiltui\n");
  CHECK(c.order == QStringList({"Pack", "GiltUI", "Engine Fixes"}));

  // round trip: whatever was imported is written back the same
  mods = {{"A", true, true, {"a"}}, {"B", true, false, {"b"}}, {"C", false, true, {"c"}}};
  auto file = LoadOrder::parse("# mine\r\nc\r\n-b\r\nmanual\r\na\r\n");
  c = modsFromOrder(mods, {}, file);
  std::vector<ModFolders> after;
  for (auto& name : c.order) for (auto m : mods) if (m.mod == name) { if (c.active.contains(name)) m.active = c.active[name]; after.push_back(m); }
  auto again = file; again.apply(orderFromMods(after, c.foldersOff));
  EQ(again.toBytes(), file.toBytes());

  // an update beside the old version: the active one decides
  mods = {{"X 1.0", false, true, {"x"}}, {"Y", true, true, {"y"}}, {"X 2.0", true, true, {"x"}}};
  EQ(show(orderFromMods(mods, {})), "y x");
  mods = {{"X 1.0", true, true, {"x"}}, {"Y", true, true, {"y"}}, {"X 2.0", false, true, {"x"}}};
  EQ(show(orderFromMods(mods, {})), "x y");
}

static void requirements()
{
  auto f = [](const char* name, const char* ini) { return InstalledFolder{name, parseManifest(QByteArray("[mod]\n") + ini)}; };
  auto i = checkRequirements({f("a", "requires = b\n"), f("b", "version = 1.0\n")}, "0.8.4");
  CHECK(i.size() == 1 && !i[0].fatal && i[0].moveBehind == "b");
  i = checkRequirements({f("a", "requires = b >= 2\n"), f("b", "version = 1.0\n"), f("c", "requires = a\n")}, "0.8.4");
  CHECK(i.size() == 2 && i[0].fatal && i[1].fatal);
  i = checkRequirements({f("a", "requires = none\n")}, ""); CHECK(i.size() == 1 && i[0].fatal);
  i = checkRequirements({f("a", "requires_blse = 0.9\n")}, "0.8.4"); CHECK(i.size() == 1);
  i = checkRequirements({f("a", "requires_blse = 0.9\n")}, ""); CHECK(i.empty());
  i = checkRequirements({f("b", "version=2\n"), f("a", "requires = B >= 2.0\nrequires_blse = b0.5.48\n")}, "0.8.4"); CHECK(i.empty());
}

static void files()
{
  EQ(gameFile("Bin\\loader\\blse\\mods\\GiltUI\\Materials\\HUD\\x.vmt").key.toUtf8(), "materials/hud/x.vmt");
  CHECK(gameFile("Bin/loader/blse/mods/g/materials/x.vmt").layer == 2 && gameFile("Unofficial_Patch/materials/x.vmt").layer == 1 && gameFile("Vampire/materials/x.vmt").layer == 0);
  EQ(gameFile("Bin/loader/blse/mods/g/blse/plugins/Foo.dll").key.toUtf8(), "plugin:foo.dll");
  for (auto p : {"Bin/loader/blse/mods/g/mod.ini", "Bin/loader/blse/mods/g/blse/scripts/a.py", "Bin/loader/blse/mods/g/blse/merge/vdata/x.txt", "Bin/loader/blse.vtm",
                 "Vampire/readme.txt", "Unofficial_Patch/save/a.sav", "Unofficial_Patch/cfg/config.cfg", "Bin/loader/blse/mods/loadorder.txt", "d3d9.dll"})
    CHECK(gameFile(p).key.isEmpty());
  CHECK(isSettingsFile("Bin/loader/memory_expansion.ini") && isSettingsFile("Bin/loader/blse/mods/giltui/GiltUI.ini") && isSettingsFile("Bin\\loader\\blse\\blse.ini"));
  CHECK(!isSettingsFile("Bin/loader/blse/mods/giltui/mod.ini") && !isSettingsFile("Vampire/cfg/a.ini"));
}

static Node dir(const char* name, std::vector<Node> dirs = {}, QStringList files = {}) { return {name, dirs, files}; }
static void downloads()
{
  auto shape = [](const Node& n) { return recognize(n).shape; };
  CHECK(shape(dir("", {dir("Bin")}, {"README.md", "LICENSE"})) == Shape::GameFolder);
  auto l = recognize(dir("", {dir("Mod 1.0", {dir("Bin")}, {"readme.txt"})}, {"readme.txt"}));
  CHECK(l.shape == Shape::GameFolder && l.root == QStringList("Mod 1.0"));
  l = recognize(dir("", {dir("interactive_lockpicking", {dir("blse"), dir("models")}, {"mod.ini"})}));
  CHECK(l.shape == Shape::BlseFolders && l.blseFolders == QStringList("interactive_lockpicking") && l.root.isEmpty());
  l = recognize(dir("", {dir("one", {}, {"mod.ini"}), dir("two", {dir("blse")})}, {"readme.txt"}));
  CHECK(l.shape == Shape::BlseFolders && l.blseFolders.size() == 2);
  CHECK(shape(dir("", {dir("blse"), dir("materials")}, {"mod.ini"})) == Shape::BlseContent);
  CHECK(shape(dir("", {dir("models"), dir("materials")}, {"readme.txt"})) == Shape::Assets);
  l = recognize(dir("", {dir("My Skins", {dir("models")})})); CHECK(l.shape == Shape::Assets && l.root == QStringList("My Skins"));
  CHECK(shape(dir("", {}, {"weapon_wheel.vtm", "weapon_wheel.ini", "readme.txt"})) == Shape::LoaderFiles);
  CHECK(shape(dir("", {}, {"giltui_german.txt"})) == Shape::Translation);
  CHECK(shape(dir("", {}, {"readme_english.txt"})) == Shape::Unknown);
  CHECK(shape(dir("", {}, {"a.py", "readme.txt"})) == Shape::Scripts);
  CHECK(shape(dir("", {}, {"a.dll", "a.ini"})) == Shape::Plugins);
  // Clan Quest UPgraded: two folders beside Vampire, without .dll files of their own
  l = recognize(dir("", {dir("CQU", {dir("dlg"), dir("maps")}, {"gameinfo.txt"}), dir("CELite_CQU", {dir("vdata")}, {"gameinfo.txt"})})); CHECK(l.shape == Shape::GameFolder && l.root.isEmpty());
  l = recognize(dir("", {dir("CQU 9", {dir("CQU", {dir("dlg")}, {"gameinfo.txt"})}, {"readme.txt"})})); CHECK(l.shape == Shape::GameFolder && l.root == QStringList("CQU 9"));
  CHECK(shape(dir("", {dir("dlg"), dir("maps")}, {"gameinfo.txt"})) == Shape::Conversion);
  // an addition for it has no gameinfo.txt
  CHECK(shape(dir("", {dir("CQU", {dir("materials")})})) == Shape::Assets);
  l = recognize(dir("", {dir("cqu", {dir("materials")})}), {"CQU"}); CHECK(l.shape == Shape::GameFolder && l.root.isEmpty());
  CHECK(shape(dir("", {dir("CQM", {dir("cl_dlls"), dir("dlls"), dir("vdata")}, {"gameinfo.txt"})})) == Shape::GameFolder);
  l = recognize(dir("", {dir("CQM", {dir("cl_dlls"), dir("dlls"), dir("vdata")}, {"gameinfo.txt"})})); CHECK(l.shape == Shape::GameFolder && l.root.isEmpty());
  CHECK(shape(dir("", {dir("Docs")}, {"x.txt"})) == Shape::Unknown);
  EQ(folderNameFrom("GiltUI 1.3 (hotfix)").toUtf8(), "giltui_1_3_hotfix"); EQ(folderNameFrom("***").toUtf8(), "mod");
}

static void settings()
{
  const QByteArray old = "[UI]\r\nscale = 1.0\r\nhud = 1\r\nold = 5\r\n", mine = "[UI]\r\nscale = 1.5\r\nhud = 1\r\nold = 6\r\n",
                   next = "; new\r\n[UI]\r\nscale = 1.0\r\nhud = 0\r\nglow = 1\r\n[X]\r\nscale=9\r\n";
  EQ(mergeSettings(next, old, mine), "; new\r\n[UI]\r\nscale = 1.5\r\nhud = 0\r\nglow = 1\r\n[X]\r\nscale=9\r\n");
  // unknown original: everything the player has is kept
  EQ(mergeSettings(next, {}, mine), "; new\r\n[UI]\r\nscale = 1.5\r\nhud = 1\r\nglow = 1\r\n[X]\r\nscale=9\r\n");
  EQ(mergeSettings(next, old, old), next); EQ(mergeSettings(next, old, {}), next); EQ(mergeSettings({}, old, mine), mine);
}

static void start()
{
  const QString f = "Unofficial_Patch";
  EQ(withGameFolder("", f).toUtf8(), "-game Unofficial_Patch"); EQ(withGameFolder("-window +map x", f).toUtf8(), "-game Unofficial_Patch -window +map x");
  EQ(withGameFolder("-novid -game Vampire", f).toUtf8(), "-novid -game Vampire"); EQ(withGameFolder("-GAME \"My Mod\"", f).toUtf8(), "-GAME \"My Mod\"");
  EQ(withGameFolder("-launcher", f).toUtf8(), "-launcher"); EQ(withGameFolder("-gamepad", f).toUtf8(), "-game Unofficial_Patch -gamepad"); EQ(withGameFolder("-window", "").toUtf8(), "-window");
}

static void conversions()
{
  EQ(chosenGameFolder("-novid -game CQU -window").toUtf8(), "CQU"); EQ(chosenGameFolder("-GAME \"My Mod\" +map x").toUtf8(), "My Mod");
  EQ(chosenGameFolder("-window").toUtf8(), ""); EQ(chosenGameFolder("-gamepad x").toUtf8(), "");
  EQ(gameTitle("\"GameInfo\"\r\n{\r\n    Game    \"Clan Quest UPgraded\"\r\n    Title   \"Clan Quest UPgraded 9\"\r\n  SearchPaths {\r\n Game    |gameinfo_path|.\r\n Game CQU }}").toUtf8(), "Clan Quest UPgraded");
  EQ(gameTitle("GameInfo {\n\"game\"\t\"Vampire: The / Mod\"\n}").toUtf8(), "Vampire The Mod"); EQ(gameTitle("Game |gameinfo_path|.").toUtf8(), ""); EQ(gameTitle("").toUtf8(), "");
  const auto cg = gameFile("Comp_Mod/materials/hud/x.vmt", {"Comp_Mod"});
  CHECK(cg.key == "materials/hud/x.vmt" && cg.layer == 1);
  CHECK(gameFile("Comp_Mod/save/a.sav", {"Comp_Mod"}).key.isEmpty());
}

static void inside()
{
  for (const char* p : {"Bin/loader/x.vtm", "a..b/c", "...x/y", "x", "Bin\\x.dll", "readme v1.0.txt", "."}) CHECK(staysInside(p));
  for (const char* p : {"../x", "a/../../x", "a\\..\\x", "C:/x", "c:x", "/x", "\\\\srv\\x", "a/.. /x", "a/...", "x.dll:stream"}) CHECK(!staysInside(p));
}

static void redirects()
{
  // parse, lookup, set, clear, rename, remove, round-trip, empty removes file
  auto r = FolderRedirects::parse("#1 Skins=TQM\r\n\r\nSkin A=Comp_Mod\r\nA=B Mod = CQU\r\n");
  EQ(r.target("Skin A").toUtf8(), "Comp_Mod"); EQ(r.target("#1 Skins").toUtf8(), "TQM");
  EQ(r.target("skin a").toUtf8(), "Comp_Mod");
  EQ(r.target("A=B Mod").toUtf8(), "CQU");
  EQ(r.target("Missing").toUtf8(), "");

  r.set("skin a", "Vampire");
  EQ(r.target("Skin A").toUtf8(), "Vampire");
  CHECK(r.renameMod("Skin A", "Better Skin"));
  CHECK(r.target("Skin A").isEmpty() && r.target("Better Skin") == "Vampire");
  CHECK(!r.renameMod("No Such Mod", "Other"));
  CHECK(r.removeMod("#1 Skins") && r.removeMod("A=B Mod") && !r.removeMod("A=B Mod"));

  QTemporaryDir d;
  const QString f = d.path() + "/" + FolderRedirectsFile;
  CHECK(r.write(f) && QFileInfo::exists(f));
  EQ(FolderRedirects::read(f).toBytes(), r.toBytes());
  r.set("Better Skin", "");
  CHECK(r.empty() && r.write(f) && !QFileInfo::exists(f));

  // content folder selection and deterministic merge order
  CHECK(contentFolders({"Bin", "Unofficial_Patch", "Vampire", "TQM", "Comp_Mod", "Docs"}, {"TQM", "Comp_Mod"}) ==
        QStringList({"Vampire", "Unofficial_Patch", "Comp_Mod", "TQM"}));
  CHECK(contentFolders({"Bin", "Docs"}, {"TQM"}).isEmpty());

  // eligibility and plans on real folders
  auto mk = [&](const QString& rel) {
    QDir().mkpath(QFileInfo(d.path() + "/" + rel).absolutePath());
    QFile out(d.path() + "/" + rel);
    (void)out.open(QIODevice::WriteOnly);
    out.write("x");
  };
  mk("skin/Unofficial_Patch/materials/a.vmt");
  mk("hybrid/Bin/loader/blse/mods/foo/mod.ini");
  mk("hybrid/Vampire/materials/a.vmt");
  mk("hybrid/Unofficial_Patch/materials/a.vmt");
  mk("blse_only/Bin/loader/blse/mods/bar/mod.ini");
  mk("patch_mod/Unofficial_Patch/gameinfo.txt");
  mk("patch_exe/Vampire.exe");
  mk("patch_exe/Unofficial_Patch/materials/a.vmt");
  mk("conv_mod/TQM/gameinfo.txt");

  CHECK(!isGameFolderProvider(d.path() + "/skin") && canRedirectMod(d.path() + "/skin", {"TQM"}));
  QStringList hybridFolders;
  CHECK(canRedirectMod(d.path() + "/hybrid", {"TQM"}, &hybridFolders) &&
        hybridFolders == QStringList({"Vampire", "Unofficial_Patch"}));
  CHECK(!canRedirectMod(d.path() + "/blse_only", {"TQM"}));
  CHECK(isGameFolderProvider(d.path() + "/patch_mod") && !canRedirectMod(d.path() + "/patch_mod", {"TQM"}));
  CHECK(isGameFolderProvider(d.path() + "/patch_exe") && !canRedirectMod(d.path() + "/patch_exe", {"TQM"}));
  CHECK(isGameFolderProvider(d.path() + "/conv_mod") && !canRedirectMod(d.path() + "/conv_mod", {"TQM"}));

  auto p = planModRedirect(d.path() + "/skin", "", {"TQM"}, true);
  CHECK(!p.redirected);
  p = planModRedirect(d.path() + "/skin", "TQM", {"TQM"}, true);
  CHECK(p.redirected && p.targetAvailable && p.targetFolder == "TQM" && p.contentFolders == QStringList({"Unofficial_Patch"}));
  p = planModRedirect(d.path() + "/skin", "TQM", {"TQM"}, false);
  CHECK(p.redirected && !p.targetAvailable && p.targetFolder == "TQM");
  p = planModRedirect(d.path() + "/conv_mod", "Unofficial_Patch", {"TQM"}, true);
  CHECK(!p.redirected);

  // multi-folder mods: source selection and matching-target precedence
  mk("multi_overhaul/Unofficial_Patch/vdata/a.txt");
  mk("multi_overhaul/TQM/vdata/a.txt");
  auto r2 = FolderRedirects::parse("Multi=Comp_Mod|Unofficial_Patch\r\nBoth=Comp_Mod|Vampire|Unofficial_Patch\r\n");
  EQ(r2.target("Multi").toUtf8(), "Comp_Mod");
  CHECK(r2.sources("Multi") == QStringList({"Unofficial_Patch"}));
  CHECK(r2.sources("Both") == QStringList({"Vampire", "Unofficial_Patch"}));
  CHECK(r2.renameMod("Multi", "Multi2") && r2.sources("Multi2") == QStringList({"Unofficial_Patch"}));
  EQ(FolderRedirects::parse(r2.toBytes()).toBytes(), r2.toBytes());

  p = planModRedirect(d.path() + "/multi_overhaul", "Comp_Mod", {"TQM", "Comp_Mod"}, true, {"Unofficial_Patch"});
  CHECK(p.redirected && p.allContentFolders == QStringList({"Unofficial_Patch", "TQM"}) &&
        p.contentFolders == QStringList({"Unofficial_Patch"}));
  // redirecting to Unofficial_Patch gives Unofficial_Patch highest precedence (last) even when all folders are merged
  p = planModRedirect(d.path() + "/multi_overhaul", "Unofficial_Patch", {"TQM"}, true);
  CHECK(p.redirected && p.contentFolders == QStringList({"TQM", "Unofficial_Patch"}));
  // unknown chosen source falls back to all folders rather than emptying the mod
  p = planModRedirect(d.path() + "/multi_overhaul", "Comp_Mod", {"TQM", "Comp_Mod"}, true, {"NoSuchFolder"});
  CHECK(p.redirected && p.contentFolders == QStringList({"Unofficial_Patch", "TQM"}));
}

static void staging()
{
  EQ(suggestModNameFromExe("Open_Elysium_1.2_Setup.exe").toUtf8(), "Open Elysium 1.2");
  EQ(suggestModNameFromExe("VTMBup115.exe").toUtf8(), "Unofficial Patch 11.5");
  EQ(suggestModNameFromExe("VTMBup98.exe").toUtf8(), "Unofficial Patch 9.8");
  EQ(suggestModNameFromExe("VTMBup121.rc1 80 2 2026-01-02T03-04Z AbCd1234.exe").toUtf8(), "Unofficial Patch 12.1");
  EQ(suggestModNameFromExe("Some Quest 2 1234 1.0.3 2026-01-02T03-04Z AbCd1234.exe").toUtf8(), "Some Quest 2");
  CHECK(parseExeDownload("VTMBup121.rc1 80 2 2026-01-02T03-04Z AbCd1234.exe").modId == 80 && parseExeDownload("setup 12.exe").modId == 0);
  EQ(suggestModNameFromExe("setup.exe").toUtf8(), "setup");
  EQ(suggestModNameFromExe("CQM_4.1-Installer.exe").toUtf8(), "CQM 4.1");

  CHECK(shouldSkipStagingBaseline("Unofficial_Patch/save/a.sav"));
  CHECK(shouldSkipStagingBaseline("Vampire/screenshots/shot.bmp"));
  CHECK(shouldSkipStagingBaseline("Bin/loader/blse/blse.log"));
  CHECK(shouldSkipStagingBaseline("crash-123.dmp"));
  CHECK(!shouldSkipStagingBaseline("Vampire/pack000.vpk"));
  CHECK(!shouldSkipStagingBaseline("Vampire.exe"));

  CHECK(shouldSkipFastStaging("Vampire/pack000.vpk"));
  CHECK(shouldSkipFastStaging("Vampire/maps/sm_hub_1.bsp"));
  CHECK(shouldSkipFastStaging("Vampire/sound/area/a.mp3"));
  CHECK(shouldSkipFastStaging("Vampire/media/intro.bik"));
  CHECK(shouldSkipFastStaging("Docs/readme.txt"));
  CHECK(!shouldSkipFastStaging("Vampire.exe"));
  CHECK(!shouldSkipFastStaging("Bin/engine.dll"));
  CHECK(!shouldSkipFastStaging("Vampire/dlls/vampire.dll"));
  CHECK(!shouldSkipFastStaging("Vampire/cl_dlls/client.dll"));
  CHECK(!shouldSkipFastStaging("Vampire/python/vamputil.py"));
  CHECK(!shouldSkipFastStaging("Vampire/gameinfo.txt"));

  CHECK(shouldSkipCapturedFile("unins000.exe") && shouldSkipCapturedFile("unins000.dat") &&
        shouldSkipCapturedFile("uninstall.exe"));
  CHECK(!shouldSkipCapturedFile("CQU/unins000.exe") && !shouldSkipCapturedFile("Vampire.exe"));

  QTemporaryDir d;
  auto write = [](const QString& p, const QByteArray& data) {
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    (void)f.open(QIODevice::WriteOnly);
    f.write(data);
  };
  write(d.path() + "/inno.exe", "MZ...Inno Setup Setup Data (6.0.0)...");
  write(d.path() + "/nsis.exe", "MZ...Nullsoft.NSIS.exehead...");
  write(d.path() + "/plain.exe", "MZ...plain custom installer...");
  EQ(detectExeInstallerArgs(d.path() + "/inno.exe", "C:\\stage").toUtf8(), "/DIR=\"C:\\stage\"");
  EQ(detectExeInstallerArgs(d.path() + "/nsis.exe", "C:\\stage").toUtf8(), "/D=C:\\stage");
  EQ(detectExeInstallerArgs(d.path() + "/plain.exe", "C:\\stage").toUtf8(), "");

  // baseline vs staged diff: untouched, timestamp-bumped identical, modified, added, unins skipped
  const QString game = d.path() + "/game", stage = d.path() + "/stage";
  write(game + "/Vampire.exe", "OLD_EXE");
  write(game + "/Vampire/pack000.vpk", "SAME_VPK");
  write(game + "/Bin/engine.dll", "SAME_DLL");

  QMap<QString, StagingEntry> base;
  for (const QString& rel : {"Vampire.exe", "Vampire/pack000.vpk", "Bin/engine.dll"}) {
    QDir().mkpath(QFileInfo(stage + "/" + rel).absolutePath());
    QFile::copy(game + "/" + rel, stage + "/" + rel);
    const QFileInfo fi(stage + "/" + rel);
    base[rel.toLower()] = {fi.size(), fi.lastModified().toMSecsSinceEpoch(), game + "/" + rel};
  }
  // bump mtime on engine.dll with identical bytes -> must still be skipped
  base["bin/engine.dll"].mtimeMs -= 5000;
  // overwrite Vampire.exe with new bytes -> must be captured as modified
  write(stage + "/Vampire.exe", "PATCHED_EXE_LONGER");
  // add new files + uninstaller junk
  write(stage + "/Open_Elysium/gameinfo.txt", "\"GameInfo\" { game \"Open Elysium\" }");
  write(stage + "/unins000.exe", "JUNK");

  const StagingDiff diff = diffStagingDirectory(stage, base);
  CHECK(diff.added == QStringList({"Open_Elysium/gameinfo.txt"}));
  CHECK(diff.modified == QStringList({"Vampire.exe"}));

  write(d.path() + "/patched.exe", "MZ vampire.dat noseqence.txt"); write(d.path() + "/original.exe", "MZ Steam.dll");
  CHECK(deletesGameFiles(d.path() + "/patched.exe") && !deletesGameFiles(d.path() + "/original.exe") && !deletesGameFiles(d.path() + "/none.exe") && filesPatchDeletes().contains("Bin/steam.dll") && filesPatchDeletes().size() == 13);

  // a file written again without a change: needed when it is not the original game's
  CHECK(isStockFile("Vampire.exe") && isStockFile("vampire/dlls/x.dll") && isStockFile("Bin\\a.dll") && !isStockFile("Unofficial_Patch/python/vamputil.py") && !isStockFile("Patch_Extras/a.txt"));
  {
    const QString g = d.path() + "/g2", s = d.path() + "/s2"; QMap<QString, StagingEntry> b;
    for (const QString& rel : {"Vampire/pack102.vpk", "Vampire/maps/a.ain", "Unofficial_Patch/python/a.py", "Unofficial_Patch/python/untouched.py"}) {
      write(g + "/" + rel, "same"); QDir().mkpath(QFileInfo(s + "/" + rel).absolutePath());
      const bool staged = !rel.endsWith(".ain"); QFile::copy(g + "/" + rel, s + "/" + rel);
      const QFileInfo fi(s + "/" + rel); b[rel.toLower()] = {fi.size(), fi.lastModified().toMSecsSinceEpoch(), g + "/" + rel, staged ? fileIdOf(s + "/" + rel) : 0, staged, isStockFile(rel)};
    }
    // as Inno Setup does it: a new file with the old time and the old contents
    for (const QString& rel : {"Vampire/pack102.vpk", "Unofficial_Patch/python/a.py"}) {
      const QString f = s + "/" + rel; const auto t = QFileInfo(f).lastModified();
      write(f + ".tmp", "same"); { QFile o(f + ".tmp"); (void)o.open(QIODevice::ReadWrite); o.setFileTime(t, QFileDevice::FileModificationTime); }
      QFile::remove(f); QFile::rename(f + ".tmp", f);
    }
    const auto r = diffStagingDirectory(s, b);
    CHECK(r.added.isEmpty() && r.modified == QStringList({"Unofficial_Patch/python/a.py"}));
  }
  {
    const QString l = d.path() + "/links"; auto wide = [](const QString& t) { return QByteArray("L") + QByteArray(reinterpret_cast<const char*>(t.utf16()), t.size() * 2); };
    write(l + "/Bloodlines.lnk", wide("C:\\Games\\Vampire.exe")); write(l + "/other.lnk", "other");
    const ShortcutGuard guard({l, d.path() + "/not there"});
    write(l + "/Bloodlines.lnk", wide("C:\\x\\20261231-1\\Vampire.exe")); write(l + "/new.lnk", "C:\\x\\20261231-1\\Vampire.exe"); write(l + "/own.lnk", "made by the player");
    CHECK(guard.restore("20261231-1") == 2);
    CHECK(QDir(l).entryList(QDir::Files | QDir::System) == QStringList({"Bloodlines.lnk", "other.lnk", "own.lnk"}));
    QFile f(l + "/Bloodlines.lnk"); (void)f.open(QIODevice::ReadOnly); EQ(f.readAll(), wide("C:\\Games\\Vampire.exe"));
  }
}

static void real(const QString& vtm)
{
  if (QFileInfo::exists(vtm)) std::printf("blse.vtm version: \"%s\"\n", qPrintable(blseVersion(vtm)));
}

#include "vtmbsaves_test.h"

int main(int argc, char** argv)
{
  versions(); manifest(); loadOrder(); sync(); requirements(); files(); downloads(); settings(); start(); conversions(); inside(); redirects(); staging(); saves();
  if (argc > 1) real(QString::fromLocal8Bit(argv[1]));
  std::printf("%d checks, %d failed\n", checks, failed);
  return failed != 0;
}
