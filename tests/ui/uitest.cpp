#include "uitest.h"
#include "crash.h"
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <uibase/iinstallationmanager.h>
#include <uibase/iprofile.h>
#include <uibase/iplugingame.h>
#include <uibase/iplugindiagnose.h>
#include <memory>
using namespace MOBase;

bool UiTest::init(IOrganizer* o)
{
  m_o       = o;
  m_zips    = qEnvironmentVariable("BMO_TEST_ZIPS");
  m_results = qEnvironmentVariable("BMO_TEST_RESULTS");
  if (m_results.isEmpty()) return true;
  catchCrashes((m_results + "/crash.txt").toStdWString().c_str());
  m_out.setFileName(m_results + "/result.txt");
  (void)m_out.open(QIODevice::WriteOnly);
  o->onUserInterfaceInitialized([this](QMainWindow* w) {
    m_window = w;
    answer("No", "0_nexus");  // never touch the Nexus links of this PC
    QTimer::singleShot(2500, this, &UiTest::run);
  });
  return true;
}
void UiTest::say(const QString& line) { m_out.write(line.toUtf8() + "\n"); m_out.flush(); }
void UiTest::check(bool ok, const QString& what) { ++m_checks; if (!ok) ++m_failed; say((ok ? "ok      " : "FAILED  ") + what); }
void UiTest::wait(int ms) { QEventLoop l; QTimer::singleShot(ms, &l, &QEventLoop::quit); l.exec(); }
bool UiTest::until(const std::function<bool()>& f, int ms) { QElapsedTimer t; t.start(); while (t.elapsed() < ms) { if (f()) return true; wait(50); } return f(); }
void UiTest::shot(QWidget* w, const QString& name) { w->grab().save(m_results + "/" + name + ".png"); }
QString UiTest::text(const QString& file) const { QFile f(file); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString("(no file)"); }
QStringList UiTest::order() const
{
  QStringList l;
  for (auto& s : text(m_game + "/Bin/loader/blse/mods/loadorder.txt").split('\n')) if (const auto t = s.section('#', 0, 0).trimmed(); !t.isEmpty()) l << t;
  return l;
}
void UiTest::answer(const QString& button, const QString& shotName)
{
  auto* t = new QTimer(this);
  auto tries = std::make_shared<int>(0);
  t->setInterval(150);
  connect(t, &QTimer::timeout, this, [=, this] {
    if (++*tries > 200) { say("note    no dialog came for \"" + button + "\""); t->deleteLater(); return; }
    auto* w = QApplication::activeModalWidget();
    if (!w || !w->isVisible()) return;
    for (auto* b : w->findChildren<QAbstractButton*>()) {
      if (b->isVisible() && QString(b->text()).remove('&').compare(button, Qt::CaseInsensitive) == 0) {
        if (!shotName.isEmpty()) shot(w, shotName);
        t->stop(); t->deleteLater();
        QTimer::singleShot(0, b, &QAbstractButton::click);
        return;
      }
    }
    if (*tries == 100) { QStringList l; for (auto* b : w->findChildren<QAbstractButton*>()) l << b->text(); say("note    a dialog without \"" + button + "\": " + w->windowTitle() + " [" + l.join("|") + "]"); shot(w, "unexpected_" + QString::number(m_checks)); }
  });
  t->start();
}
bool UiTest::install(const QString& zip, const QString& name)
{
  auto* mod = m_o->installMod(m_zips + "/" + zip, name);
  wait(300);
  return mod != nullptr;
}

void UiTest::run()
{
  // a dialog nobody expects must not hold the test up for ever
  QTimer::singleShot(qEnvironmentVariableIsSet("BMO_TEST_REAL") ? 400000 : 150000, this, [this] {
    if (auto* w = QApplication::activeModalWidget()) { shot(w, "stuck"); say("STUCK at " + w->windowTitle()); }
    say(QString("time is up: %1 checks, %2 failed").arg(m_checks).arg(m_failed)); m_out.close(); TerminateProcess(GetCurrentProcess(), 5);
  });
  m_game = m_o->managedGame()->gameDirectory().absolutePath();
  const QString mods = m_o->modsPath();
  auto* list = m_o->modList();
  auto exists = [&](const QString& f) { return QFileInfo::exists(f); };

  // a real game: only look, press Run, wait for the end
  if (qEnvironmentVariableIsSet("BMO_TEST_REAL")) {
    auto shown = [&](const char* tree) { QStringList l; if (auto* t = m_window->findChild<QTreeWidget*>(tree)) for (int i = 0; i < t->topLevelItemCount(); ++i) { QStringList c; for (int k = 0; k < t->columnCount(); ++k) c << t->topLevelItem(i)->text(k); l << "  " + c.join(" | "); } return l.join("\n"); };
    say("BLSE mods:\n" + shown("blseOrder") + "\nloader:\n" + shown("blseLoader"));
    shot(m_window, "real_1");
    auto* run = m_window->findChild<QAbstractButton*>("startButton");
    QTimer::singleShot(20000, this, [this] { shot(m_window, "real_2"); });
    if (m_o->profile()->localSavesEnabled()) answer(qEnvironmentVariable("BMO_TEST_SAVES_ANSWER", "Begin without saves"), "real_question");
    for (int i = 0; i < std::max(1, qEnvironmentVariableIntValue("BMO_TEST_RUNS")); ++i) {
      QElapsedTimer t; t.start(); run->click();
      until([&] { return run->isEnabled(); }, 115000); wait(2500);
      say("start " + QString::number(i + 1) + ": the program waited " + QString::number(t.elapsed() / 1000) + " s for the game");
    }
    for (QDirIterator it(m_o->overwritePath(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) say("in Overwrite: " + it.next());
    shot(m_window, "real_3"); say("done"); m_out.close(); g_quitWanted = true; m_window->close();
    QTimer::singleShot(8000, qApp, [] { TerminateProcess(GetCurrentProcess(), 6); });
    return;
  }

  // many starts in a row, or none at all: does every one arrive in the game?
  if (qEnvironmentVariableIsSet("BMO_TEST_STARTS")) {
    const int n = qEnvironmentVariableIntValue("BMO_TEST_STARTS"); const QString log = m_game + "/Bin/loader/blse/blse.log", made = m_o->overwritePath() + "/Bin/loader/blse/blse.log"; int bad = 0; qint64 slowest = 0; DWORD code = 0;
    for (int i = 0; i < n; ++i) {
      QFile::remove(log); QFile::remove(made); QElapsedTimer t; t.start();
      if (const HANDLE h = m_o->startApplication(m_game + "/Vampire.exe", {"-look"}); h != INVALID_HANDLE_VALUE) m_o->waitForApplication(h, false, &code); else say("        not started at all");
      if (!until([&] { return (text(log) + text(made)).contains("skin patch"); }, 700)) { ++bad; say(QString("        start %1 did not arrive, exit code 0x%2").arg(i).arg(code, 0, 16)); }
      slowest = std::max(slowest, t.elapsed());
    }
    if (n) check(bad == 0, QString("%1 starts, %2 did not arrive, the slowest took %3 ms").arg(n).arg(bad).arg(slowest)); else wait(1500);
    say(QString("%1 checks, %2 failed").arg(m_checks).arg(m_failed)); m_out.close(); g_quitWanted = true; m_window->close();
    QTimer::singleShot(8000, qApp, [] { TerminateProcess(GetCurrentProcess(), 6); });
    return;
  }

  if (qEnvironmentVariableIsSet("BMO_TEST_EXE")) {
    installers();
    say(QString("%1 checks, %2 failed").arg(m_checks).arg(m_failed)); m_out.close(); g_quitWanted = true; m_window->close();
    QTimer::singleShot(8000, qApp, [] { TerminateProcess(GetCurrentProcess(), 6); });
    return;
  }

  if (qEnvironmentVariableIsSet("BMO_TEST_SAVES")) {
    ownSaves();
    say(QString("%1 checks, %2 failed").arg(m_checks).arg(m_failed)); m_out.close(); g_quitWanted = true; m_window->close();
    QTimer::singleShot(8000, qApp, [] { TerminateProcess(GetCurrentProcess(), 6); });
    return;
  }

  say("game: " + m_o->managedGame()->gameName() + " in " + m_game + ", version " + m_o->managedGame()->gameVersion());
  auto* tabs = m_window->findChild<QTabWidget*>("tabWidget");
  QStringList names; for (int i = 0; i < tabs->count(); ++i) names << tabs->tabText(i);
  say("tabs: " + names.join(", "));
  check(names.value(0) == "BLSE" && !names.contains("Plugins"), "the BLSE tab replaces the Plugins tab");
  auto* tree = m_window->findChild<QTreeWidget*>("blseOrder");
  check(tree != nullptr, "the BLSE list is there");
  const QString first = text(m_game + "/Bin/loader/blse/mods/loadorder.txt");
  check(first == text(m_zips + "/loadorder_start.txt"), "starting changes nothing in loadorder.txt");
  shot(m_window, "1_start");
  const QString app = QCoreApplication::applicationDirPath();
  check(!exists(app + "/helper.exe:Zone.Identifier") && exists(app + "/plugins/stranger.dll:Zone.Identifier"), "Windows' mark for downloads is taken off the program's own files, and only off those");

  // ---- take over the mods in the game folder
  auto* adopt = [&]() -> QPushButton* { for (auto* b : m_window->findChildren<QPushButton*>()) if (b->text().startsWith("Take over")) return b; return nullptr; }();
  check(adopt && adopt->isVisible(), "offers to take over the mods in the game folder");
  answer("Take over", "2_take_over");
  if (adopt) adopt->click();
  until([&] { return list->state("Old Friend").testFlag(IModList::STATE_ACTIVE); });
  wait(700);
  check(list->state("Old Friend").testFlag(IModList::STATE_ACTIVE), "a mod that was on is on");
  check(list->allMods().contains("sleeper") && !list->state("sleeper").testFlag(IModList::STATE_ACTIVE), "a mod that was off is off");
  check(!exists(m_game + "/Bin/loader/blse/mods/old_friend"), "the original left the game folder");
  check(text(mods + "/Old Friend/Bin/loader/blse/mods/old_friend/old_friend.ini").contains("volume = 7"), "its settings came along");
  check(text(m_game + "/Bin/loader/blse/mods/loadorder.txt") == first, "loadorder.txt is still the same");

  // ---- install the real mods
  struct Z { const char* zip; const char* name; const char* file; };
  for (auto& z : {Z{"BLSE-0.8.4.zip", "BLSE", "Bin/loader/blse.vtm"}, Z{"EngineFixes-1.4.1.zip", "Engine Fixes", "Bin/loader/blse/mods/engine_fixes/mod.ini"},
                  Z{"MemoryLimitExpansion-1.3.zip", "Memory Limit Expansion", "Bin/shaderapiempty.dll"}, Z{"GiltUI-1.1.zip", "GiltUI", "Bin/loader/blse/mods/giltui/mod.ini"},
                  Z{"DeadWeight-0.8.7.zip", "Dead Weight", "Bin/loader/blse/mods/jolt_ragdolls/mod.ini"}, Z{"AuspexAudio-1.0.1.zip", "Auspex Audio", "Bin/loader/blse/mods/auspex_audio/mod.ini"},
                  Z{"Interactive_Lockpicking-1.1.zip", "Interactive Lockpicking", "Bin/loader/blse/mods/interactive_lockpicking/mod.ini"}}) {
    const bool ok = install(z.zip, z.name);
    check(ok && exists(mods + "/" + z.name + "/" + z.file), QString("installs %1 (%2)").arg(z.zip, z.file));
    if (auto* m = list->getMod(z.name)) say("        version " + m->version().displayString() + ", author " + m->author() + ", layout ok: " + (list->state(z.name).testFlag(IModList::STATE_VALID) ? "yes" : "NO"));
  }
  check(install("skin_a.zip", "Skin A") && install("skin_b.zip", "Skin B"), "installs two BLSE mods with the same game file");
  answer("Unofficial_Patch", "3_where");
  check(install("loose.zip", "Loose Files") && exists(mods + "/Loose Files/Unofficial_Patch/materials/test/skin.vmt"), "asks where loose game files belong");
  check(install("two_mods.zip", "Two Mods") && exists(mods + "/Two Mods/Bin/loader/blse/mods/pack_one/mod.ini") && exists(mods + "/Two Mods/Bin/loader/blse/mods/pack_two/mod.ini"), "installs a download with two BLSE mods");
  check(install("needy.zip", "Needy"), "installs a mod with requirements");

  // many installs in a row: finds what only goes wrong now and then
  for (int i = 0, n = qEnvironmentVariableIntValue("BMO_TEST_LOOP"); i < n; ++i) {
    const QString name = "Loop " + QString::number(i % 5);
    if (i >= 5) answer("Replace");
    if (!install(i % 2 ? "GiltUI-1.1.zip" : "EngineFixes-1.5.zip", name)) say("install failed");
    if (i % 3 == 0) list->setActive(name, true);
    say("loop " + QString::number(i));
    if (i == n - 1) { say("loop done"); waitForCrash(); g_quitWanted = true; TerminateProcess(GetCurrentProcess(), 0); }
  }

  const QStringList all = {"BLSE", "Engine Fixes", "Memory Limit Expansion", "GiltUI", "Dead Weight", "Auspex Audio", "Interactive Lockpicking", "Skin A", "Skin B", "Loose Files", "Two Mods", "Needy"};
  list->setActive(all, true);
  wait(1500);
  say("order: " + order().join(" "));
  check(order().join(" ").endsWith("engine_fixes giltui jolt_ragdolls auspex_audio interactive_lockpicking skin_a skin_b pack_one pack_two needy"), "ticking mods switches them on in loadorder.txt, in the order of the list");
  check(text(m_game + "/Bin/loader/blse/mods/loadorder.txt").startsWith("# my own notes"), "comments are still there");
  check(order().contains("-gone_mod"), "the line of a mod that is not installed is still there");

  // ---- conflicts
  auto* view = m_window->findChild<QAbstractItemView*>("modList");
  auto conflict = [&](const QString& mod) {
    auto* m = view->model();
    for (int r = 0; r < m->rowCount(); ++r) if (m->index(r, 0).data().toString() == mod) return m->index(r, 1).data(Qt::ToolTipRole).toString().remove(QRegularExpression("<[^>]*>")).simplified();
    return QString("(not in the list)");
  };
  for (auto* m : {"Skin A", "Skin B", "Loose Files", "GiltUI"}) say(QString("conflict %1: %2").arg(m, conflict(m)));
  check(conflict("Skin A").contains("Mixed") || conflict("Skin A").contains("Overwritten"), "Skin A shows its conflict");
  check(conflict("Skin B").contains("Overwrites"), "Skin B wins");
  shot(m_window, "4_mods");

  // ---- drag in the mod list
  list->setPriority("Skin B", list->priority("Skin A"));
  m_o->refresh();
  wait(1500);
  check(order().indexOf("skin_b") < order().indexOf("skin_a"), "moving a mod moves its line");
  check(conflict("Skin A").contains("Overwrites"), "now Skin A wins");

  // ---- somebody else changes the file (BLSE, Creation Kit, Notepad)
  {
    QString t = text(m_game + "/Bin/loader/blse/mods/loadorder.txt");
    t.replace("\r\ngiltui\r\n", "\r\n").replace("\r\npack_one\r\n", "\r\n-pack_one\r\n").replace("\r\nauspex_audio\r\n", "\r\n-auspex_audio\r\n").replace("\r\nengine_fixes\r\n", "\r\n-engine_fixes # testing\r\n");
    t += "giltui\r\n";
    QFile f(m_game + "/Bin/loader/blse/mods/loadorder.txt"); (void)f.open(QIODevice::WriteOnly); f.write(t.toUtf8()); f.close();
    until([&] { return !list->state("Auspex Audio").testFlag(IModList::STATE_ACTIVE); });
    wait(1500);
    check(!list->state("Auspex Audio").testFlag(IModList::STATE_ACTIVE), "'-auspex_audio' in the file unticks the mod");
    check(list->state("Engine Fixes").testFlag(IModList::STATE_ACTIVE), "'-engine_fixes' keeps the mod on, its .vtm is not BLSE's");
    check(list->state("Two Mods").testFlag(IModList::STATE_ACTIVE), "one of two folders off keeps the mod on");
    int highest = 0; for (auto& m : all) if (m != "GiltUI" && m != "Memory Limit Expansion" && m != "BLSE" && m != "Loose Files") highest = std::max(highest, list->priority(m));
    check(list->priority("GiltUI") > highest, "GiltUI moved behind the others in the mod list");
    check(text(m_game + "/Bin/loader/blse/mods/loadorder.txt") == t, "the file stays exactly as it was edited");
    if (text(m_game + "/Bin/loader/blse/mods/loadorder.txt") != t) say(text(m_game + "/Bin/loader/blse/mods/loadorder.txt") + "\n---\n" + t);
  }

  // ---- the BLSE tab
  auto row = [&](const QString& folder) -> QTreeWidgetItem* { for (int i = 0; i < tree->topLevelItemCount(); ++i) if (tree->topLevelItem(i)->data(0, Qt::UserRole).toString() == folder) return tree->topLevelItem(i); return nullptr; };
  check(row("needy") && row("needy")->text(3).contains("not_there"), "the tab names the missing requirement");
  if (row("engine_fixes")) row("engine_fixes")->setCheckState(0, Qt::Checked);
  wait(1200);
  check(order().contains("engine_fixes"), "ticking a folder in the tab writes the file");
  if (row("skin_a")) { auto* i = tree->takeTopLevelItem(tree->indexOfTopLevelItem(row("skin_a"))); tree->insertTopLevelItem(0, i); QMetaObject::invokeMethod(tree, "orderChanged"); }
  wait(1500);
  check(order().value(0) == "skin_a", "dragging in the tab writes the file");
  check(list->priority("Skin A") < list->priority("Old Friend"), "and moves the mod in the list");
  shot(m_window, "5_after");

  // ---- update mods: the player's settings stay
  QString ini;
  {
    // the game made this one, the download has none
    ini = mods + "/GiltUI/Bin/loader/blse/mods/giltui/giltui.ini";
    auto write = [](const QString& file, const QString& t) { QFile f(file); (void)f.open(QIODevice::WriteOnly); f.write(t.toUtf8()); };
    write(ini, "[giltui]\r\nscale = 1.25\r\n");
    answer("Replace", "6_replace");
    check(install("GiltUI-1.2.zip", "GiltUI"), "installs a new version over the old one");
    check(text(ini).contains("scale = 1.25"), "settings the game wrote are kept");
    check(text(mods + "/GiltUI/Bin/loader/blse/mods/giltui/mod.ini").contains("1.2"), "the new version is there");

    const QString ef = mods + "/Engine Fixes/Bin/loader/blse/mods/engine_fixes/engine_fixes.ini";
    QString t = text(ef);
    const auto m = QRegularExpression("(?m)^(\\w+)\\s*=\\s*1\\b").match(t);
    check(m.hasMatch(), "engine_fixes.ini has a switch: " + m.captured());
    const int keys = int(t.count('=')); t.replace(m.capturedEnd() - 1, 1, "0"); write(ef, t);
    answer("Replace");
    check(install("EngineFixes-1.5.zip", "Engine Fixes"), "installs Engine Fixes 1.5 over 1.4.1");
    const QString after = text(ef);
    check(QRegularExpression("(?m)^" + m.captured(1) + "\\s*=\\s*0\\b").match(after).hasMatch(), "the changed setting is kept");
    check(after.count('=') > keys, "the new version's settings are there");
    wait(800);
    for (auto* n : {"GiltUI", "Engine Fixes"}) if (auto* mod = list->getMod(n)) say(QString("        %1 version %2").arg(n, mod->version().displayString()));
  }

  // ---- run the (made-up) game with the Run button
  {
    const QString before = text(m_game + "/Bin/loader/blse/mods/loadorder.txt"), blse = m_game + "/Bin/loader/blse/";
    auto* run = m_window->findChild<QAbstractButton*>("startButton");
    { QFile f(mods + "/Needy/dbghelp.ini"); (void)f.open(QIODevice::WriteOnly); f.write("a mod's"); }
    QElapsedTimer t; t.start();
    QTimer::singleShot(1500, this, [this] { if (auto* w = QApplication::activeModalWidget()) shot(w, "7_running"); else shot(m_window, "7_running"); });
    run->click();
    until([&] { return exists(m_game + "/Unofficial_Patch/save/second.sav") && run->isEnabled(); }, 15000);
    const qint64 ms = t.elapsed(); wait(1500);
    const QString one = text(blse + "blse.log"), two = text(blse + "blse_server.log");
    say("the game took " + QString::number(ms) + " ms\n" + one + "----\n" + two + "----");
    check(one.contains("-game") && one.contains("Unofficial_Patch"), "the game starts with -game Unofficial_Patch");
    { QStringList lost; for (const QString f : {"Steam.dll", "dbghelp.dll", "vampire.dat", "a_basetexture.tth", "noseqence.txt", "Bin/dbghelp.dll"}) if (text(m_game + "/" + f) != "original " + QString(f).replace('/', '\\')) lost << f;
      check(lost.isEmpty(), "files the patch deletes at every start are still in the game folder; lost: " + lost.join(" "));
      check(text(mods + "/Needy/dbghelp.ini") == "a mod's" && one.contains("cleaned.") && two.contains("cleaned."), "nor from a mod, and neither process sees them"); QFile::remove(mods + "/Needy/dbghelp.ini"); }
    check(one.contains("blse.vtm 1") && one.contains("mod giltui") && one.contains("skin loose"), "the game sees the mods");
    check(one.contains("font added 110 removed 110") && two.contains("font added 110 removed 110"), "Windows loads a font of a mod, in both processes");
    check(two.contains("blse.vtm 1") && two.contains("mod giltui") && two.contains("end"), "so does its second process (Memory Limit Expansion)");
    const auto vtm = [](const QString& log) { QStringList l; for (auto& s : log.split('\n')) if (s.startsWith("vtm ")) l << s.mid(4).trimmed(); return l; };
    QStringList shown; if (auto* l = m_window->findChild<QTreeWidget*>("blseLoader")) for (int i = 0; i < l->topLevelItemCount(); ++i) shown << l->topLevelItem(i)->text(0);
    check(vtm(one) == shown && vtm(one) == vtm(two), "the loader finds the .vtm files in the order the tab shows: " + vtm(one).join(" "));
    check(ms > 2500, "waits for the second process");
    check(!exists(mods + "/../overwrite/Bin/loader/blse/cache"), "BLSE's cache is not left in Overwrite");
    check(text(mods + "/Needy/Bin/loader/blse/mods/needy/needy.ini").contains("by the game"), "a new settings file lands in its mod");
    check(text(ini).contains("changed_by_game = 1") && text(ini).contains("scale = 1.25"), "settings changed in the game stay in the mod");
    check(text(m_game + "/Unofficial_Patch/save/first.sav") == "from the game" && exists(m_game + "/Unofficial_Patch/save/second.sav"), "saves are in the real save folder");
    check(text(m_o->profilePath() + "/config.cfg").contains("0.5") && text(m_game + "/Unofficial_Patch/cfg/config.cfg").contains("\"1\""), "with own settings per profile, the game writes the profile's config.cfg and leaves the real one alone");
    check(text(blse + "mods/loadorder.txt") == before + "brand_new\r\n", "what BLSE adds to loadorder.txt stays");
    QStringList left; for (QDirIterator it(mods + "/../overwrite", QDir::Files, QDirIterator::Subdirectories); it.hasNext();) left << it.next().section("/overwrite/", 1);
    check(left.isEmpty(), "nothing is left in Overwrite " + left.join(" "));
    check(!exists(blse + "mods/giltui"), "no mod files in the real game folder");
    if (auto h = m_o->startApplication(m_game + "/Vampire.exe", {"-look"}); h != INVALID_HANDLE_VALUE) m_o->waitForApplication(h, true);
    wait(1000);
    check(text(blse + "blse.log").contains("-game Unofficial_Patch -look"), "Vampire.exe started directly gets -game Unofficial_Patch too");
    if (auto h = m_o->startApplication(m_game + "/Vampire.exe", {"-find"}); h != INVALID_HANDLE_VALUE) m_o->waitForApplication(h, true);
    wait(1000);
    const QString found = text(blse + "blse.log").mid(text(blse + "blse.log").indexOf("find ")); say(found);
    check(found.contains("save\\made.sav: made.sav/5/0 then 18\n") && found.contains("skin_a\\mod.ini: mod.ini/") && found.contains("skin_a\\nothing.ini: error 2\n") && found.contains("no_folder\\nothing.txt: error 3\n") && found.contains("removed.sav: error 2\n"), "searches find what is there and nothing else");
  }

  // ---- a total conversion, installed as a mod
  {
    auto* box = m_window->findChild<QComboBox*>("executablesListBox"); auto* run = m_window->findChild<QAbstractButton*>("startButton");
    auto programs = [&] { QStringList l; for (int i = 1; i < box->count(); ++i) l << box->itemText(i); return l.join(", "); };
    const QString before = programs(), chosen = box->currentText(), log = m_game + "/Bin/loader/blse/blse.log";
    check(install("conversion.zip", "Test Quest") && exists(mods + "/Test Quest/TQM/gameinfo.txt"), "installs a total conversion");
    wait(600); check(programs() == before, "its game is not in the list while the mod is off");
    list->setActive("Test Quest", true); wait(1200);
    check(programs() == before + ", Test Quest Mod" && box->currentText() == chosen, "switched on, it is, and the chosen program stays: " + programs());
    check(install("conversion_add.zip", "Test Quest Add") && exists(mods + "/Test Quest Add/TQM/materials/test/skin.vmt"), "an addition for it goes into its folder, without a question");
    list->setActive("Test Quest Add", true); wait(1200);
    auto play = [&] { QFile::remove(log); box->setCurrentIndex(box->findText("Test Quest Mod")); shot(m_window, "7_conversion"); run->click(); until([&] { return text(log).contains("end") && run->isEnabled(); }, 15000); wait(1200); return text(log); };
    const QString one = play(); say(one);
    check(one.contains("-game TQM") && !one.contains("Unofficial_Patch\n"), "Run starts it with its own folder");
    check(one.contains("conversion skin addition"), "the game sees its files and the addition's");
    check(text(m_game + "/TQM/save/quest.sav") == "quest", "its saves are in the game folder");
    check(text(m_o->profilePath() + "/settings of TQM/config.cfg").contains("0.3") && !exists(m_game + "/TQM/cfg"), "its settings are in the profile");
    check(play().contains("its settings volume \"0.3\""), "and are there the next time");
    check(!exists(m_o->overwritePath() + "/TQM"), "nothing of it is left in Overwrite");
    // its own Vampire.exe is started instead of the game's; what BLSE mods write goes to their mod
    {
      QFile::copy(m_game + "/Vampire.exe", mods + "/Test Quest/Vampire.exe");
      const QString overCache = m_o->overwritePath() + "/Bin/loader/blse/mods/needy/npc_cache.txt";
      QDir().mkpath(QFileInfo(overCache).absolutePath());
      QFile cf(overCache); (void)cf.open(QIODevice::WriteOnly); cf.write("cached"); cf.close();
      { QFile old(mods + "/Needy/Bin/loader/blse/mods/needy/npc_cache.txt"); (void)old.open(QIODevice::WriteOnly); old.write("old"); }
      m_o->refresh(true); wait(1000);
      const QString modExeOut = play();
      check(modExeOut.contains("-game TQM") && modExeOut.contains("end"), "runs the winning mod's Vampire.exe");
      check(text(m_o->basePath() + "/logs/mo_interface.log").contains("Vampire.exe comes from a mod: " + mods + "/Test Quest/Vampire.exe"), "and not the one in the game folder");
      QFile::remove(log);
      if (auto h = m_o->startApplication(m_game + "/Vampire.exe", {"-look"}, mods + "/Test Quest"); h != INVALID_HANDLE_VALUE) m_o->waitForApplication(h, true);
      until([&] { return text(log).contains("skin "); }, 5000); wait(800);
      check(text(log).contains("-look") && !text(log).contains("launch "), "also when it starts in a mod's folder: " + text(log).section('\n', 0, 1));
      check(!exists(overCache) && text(mods + "/Needy/Bin/loader/blse/mods/needy/npc_cache.txt") == "cached", "runtime files created inside a BLSE mod folder move from Overwrite into that mod");
      QFile::remove(mods + "/Test Quest/Vampire.exe");
    }
    box->setCurrentIndex(box->findText(chosen));
    list->setActive("Test Quest", false); wait(1200);
    check(programs() == before, "switched off, it leaves the list: " + programs());
  }

  auto* game = dynamic_cast<const IPluginDiagnose*>(m_o->managedGame());

  // ---- a clean game folder, the Unofficial Patch is a mod
  {
    auto* box = m_window->findChild<QComboBox*>("executablesListBox"); auto* run = m_window->findChild<QAbstractButton*>("startButton");
    const QString folder = m_game + "/Unofficial_Patch", away = m_game + "/../patch away", log = m_game + "/Bin/loader/blse/blse.log";
    auto missing = [&] { for (auto k : game->activeProblems()) if (game->shortDescription(k).contains("Patch is missing")) return true; return false; };
    auto patchEntries = [&] { int n = 0; for (int i = 1; i < box->count(); ++i) n += box->itemText(i) == "Bloodlines" || box->itemText(i) == "Unofficial Patch"; return n; };
    check(patchEntries() == 1, "the patch is in the list of programs once");
    check(!missing() && QDir().rename(folder, away), "the patch leaves the game folder");
    list->setActive("Loose Files", false); wait(1000); list->setActive("Loose Files", true); wait(1500);
    check(missing(), "a mod with files for the patch is not the patch");
    check(patchEntries() == 0, "it cannot be played without it");
    check(install("patch.zip", "The Patch"), "installs the patch as a mod"); list->setActive("The Patch", true); wait(1500);
    check(!missing() && m_o->managedGame()->gameVersion() == "12.5", "it is recognized: " + m_o->managedGame()->gameVersion());
    check(patchEntries() == 1, "and can be played");
    auto play = [&] { QFile::remove(log); const int i = std::max(box->findText("Bloodlines"), box->findText("Unofficial Patch")); if (i < 1) return QString("not in the list"); box->setCurrentIndex(i); run->click(); until([&] { return exists(folder + "/save/second.sav") && run->isEnabled(); }, 15000); wait(1200); return text(log); };
    const QString one = play();
    check(one.contains("-game Unofficial_Patch"), "Run starts it: " + one.section('\n', 0, 0));
    check(text(folder + "/save/first.sav") == "from the game" && !exists(m_o->overwritePath() + "/Unofficial_Patch/save") && !exists(m_o->overwritePath() + "/Unofficial_Patch/cfg"), "its saves are in the game folder, not in Overwrite");
    check(text(m_o->profilePath() + "/settings of Unofficial_Patch/config.cfg").contains("0.5"), "its settings are in the profile");
    list->setActive("The Patch", false); wait(1500);
    check(missing() && patchEntries() == 0, "switched off, it is missing again although its saves are there");
    QDir(folder).removeRecursively(); check(QDir().rename(away, folder), "the patch is back in the game folder"); m_o->refresh(true); wait(1500);
    list->setActive("Loose Files", false); wait(1000); list->setActive("Loose Files", true); wait(1500);
    check(!missing(), "and found there");
  }

  // ---- per-profile game folder redirects
  {
    auto* profileBox = m_window->findChild<QComboBox*>("profileBox");
    const QString log = m_game + "/Bin/loader/blse/blse.log";
    const QString defaultProfileName = m_o->profile()->name();
    const QString defaultProfileDir = m_o->profilePath();
    const QString profilesRoot = QFileInfo(QDir::cleanPath(defaultProfileDir)).absolutePath();
    const QString secondProfileName = "QuestProfile";
    const QString secondProfileDir = profilesRoot + "/" + secondProfileName;

    // enable Test Quest and copy current profile to a second profile
    list->setActive("Test Quest", true); wait(400);
    QDir().mkpath(secondProfileDir);
    for (const QFileInfo& fi : QDir(defaultProfileDir).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
      QFile::copy(fi.absoluteFilePath(), secondProfileDir + "/" + fi.fileName());
    }
    profileBox->addItem(secondProfileName);
    profileBox->setCurrentText(secondProfileName);
    until([&] { return m_o->profile()->name() == secondProfileName; }, 5000);
    wait(400);

    auto modRow = [&](const QString& modName) {
      auto* m = view->model();
      for (int r = 0; r < m->rowCount(); ++r) {
        if (m->index(r, 0).data(Qt::EditRole).toString() == modName) return r;
      }
      return -1;
    };
    auto modDisplay = [&](const QString& modName) {
      const int r = modRow(modName);
      return r >= 0 ? view->model()->index(r, 0).data(Qt::DisplayRole).toString() : QString();
    };
    auto modConflict = [&](const QString& modName) {
      const int r = modRow(modName);
      return r >= 0 ? view->model()->index(r, 1).data(Qt::ToolTipRole).toString().remove(QRegularExpression("<[^>]*>")).simplified() : QString();
    };
    auto openFolderMenu = [&](const QString& modName, const std::function<void(QMenu*)>& fn) {
      const int r = modRow(modName);
      if (r < 0) return;
      const QModelIndex idx = view->model()->index(r, 0);
      view->scrollTo(idx);
      view->setCurrentIndex(idx);
      view->selectionModel()->select(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      QTimer::singleShot(100, this, [fn] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
          QMenu* sub = nullptr;
          for (QAction* a : menu->actions()) {
            if (a->menu() && a->text().contains("Game folder for this profile")) { sub = a->menu(); break; }
          }
          fn(sub);
          menu->close();
        }
      });
      emit view->customContextMenuRequested(view->visualRect(idx).center());
      wait(300);
    };

    // a conversion itself cannot be redirected
    bool convHasMenu = true;
    openFolderMenu("Test Quest", [&](QMenu* sub) { convHasMenu = (sub != nullptr); });
    check(!convHasMenu, "a conversion mod offers no game folder redirect menu");

    // redirect Loose Files (packed for Unofficial_Patch) to TQM via the right-click menu
    bool hadMenu = false, asPackedChecked = false, clickedTqm = false;
    openFolderMenu("Loose Files", [&](QMenu* sub) {
      hadMenu = (sub != nullptr);
      if (!sub) return;
      for (QAction* a : sub->actions()) {
        if (a->text() == "As packed") asPackedChecked = a->isChecked();
        if (a->text() == "TQM") { clickedTqm = true; a->trigger(); }
      }
    });
    until([&] { return modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"); }, 4000);
    check(hadMenu && asPackedChecked && clickedTqm, "right-click menu redirects Loose Files to TQM");
    check(modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"),
          "mod list shows the redirect: " + modDisplay("Loose Files"));
    check(text(secondProfileDir + "/vtmb_folders.txt").contains("Loose Files=TQM"),
          "redirect is saved in the profile folder");
    check(!exists(defaultProfileDir + "/vtmb_folders.txt"),
          "the other profile has no redirect file");

    // put Loose Files above Test Quest Add (with BLSE skin mods off in this profile so TQM mods decide)
    list->setActive({"Skin A", "Skin B"}, false);
    list->setPriority("Loose Files", list->priority("Test Quest Add") + 1);
    m_o->refresh(true);
    until([&] { return QDir::fromNativeSeparators(m_o->resolvePath("TQM/materials/test/skin.vmt")).contains("/Loose Files/", Qt::CaseInsensitive); }, 4000);
    wait(300);
    check(modConflict("Loose Files") == "Overwrites loose files" && modConflict("Test Quest Add") == "Redundant",
          "conflicts match priority after redirect (Loose Files wins): " + modConflict("Loose Files") + " / " + modConflict("Test Quest Add"));
    const QString resolved = QDir::fromNativeSeparators(m_o->resolvePath("TQM/materials/test/skin.vmt"));
    check(resolved.compare(mods + "/Loose Files/Unofficial_Patch/materials/test/skin.vmt", Qt::CaseInsensitive) == 0,
          "resolvePath returns the mod's real file path: " + resolved);

    auto runTqm = [&](const QStringList& extra = {}, const QString& customOverwrite = {}) {
      QFile::remove(log);
      QStringList args = {"-game", "TQM"};
      args.append(extra);
      if (auto h = m_o->startApplication(m_game + "/Vampire.exe", args, "", "", customOverwrite); h != INVALID_HANDLE_VALUE) {
        m_o->waitForApplication(h, true);
      }
      until([&] { return text(log).contains("end"); }, 5000);
      wait(300);
      return text(log);
    };

    const QString out1 = runTqm();
    check(out1.contains("conversion skin loose") && out1.contains("skin patch"),
          "game sees redirected mod in TQM and NOT in Unofficial_Patch: " + out1.section('\n', 0, 8));

    // rewrite existing file + create new file: rewrite lands in mod's real folder, new file in Overwrite
    const QString realSkin = mods + "/Loose Files/Unofficial_Patch/materials/test/skin.vmt";
    const QString origSkin = text(realSkin);
    runTqm({"-rewrite"});
    check(text(realSkin) == "rewritten" && !exists(mods + "/Loose Files/TQM"),
          "rewritten file lands in the redirected mod's real folder");
    check(text(m_o->overwritePath() + "/TQM/materials/test/brand_new.vmt") == "new_in_tqm",
          "new file in redirected folder still goes to Overwrite");
    QFile::remove(m_o->overwritePath() + "/TQM/materials/test/brand_new.vmt");
    QDir().rmpath(m_o->overwritePath() + "/TQM/materials/test");
    { QFile rf(realSkin); (void)rf.open(QIODevice::WriteOnly); rf.write(origSkin.toUtf8()); }

    // create files in mod instead of overwrite with a redirected mod
    runTqm({"-newfile"}, "Loose Files");
    const QString inMod = mods + "/Loose Files/Unofficial_Patch/materials/test/in_mod.vmt";
    check(text(inMod) == "created_in_mod" && !exists(m_o->overwritePath() + "/TQM/materials/test/in_mod.vmt"),
          "create files in mod instead of overwrite writes new files into the redirected mod's real folder");
    QFile::remove(inMod);

    // flip priority: Test Quest Add now wins in both the game and the conflict display
    list->setPriority("Loose Files", list->priority("Test Quest Add"));
    m_o->refresh(true);
    until([&] { return QDir::fromNativeSeparators(m_o->resolvePath("TQM/materials/test/skin.vmt")).contains("/Test Quest Add/", Qt::CaseInsensitive); }, 4000);
    wait(300);
    check(modConflict("Test Quest Add") == "Overwrites loose files" && modConflict("Loose Files").contains("Overwritten"),
          "flipping priority flips conflict winner: " + modConflict("Test Quest Add") + " / " + modConflict("Loose Files"));
    const QString out2 = runTqm();
    check(out2.contains("conversion skin addition") && out2.contains("skin patch"),
          "and flips the winner in the game");

    // a choice made while the list is still being refreshed counts too
    auto choose = [&](const QString& folder) { openFolderMenu("Loose Files", [&](QMenu* sub) { if (sub) for (QAction* a : sub->actions()) if (a->text() == folder) a->trigger(); }); };
    const auto from = [&](const QString& file) { return QDir::fromNativeSeparators(m_o->resolvePath(file)).contains("/Loose Files/", Qt::CaseInsensitive); };
    list->setPriority("Loose Files", list->priority("Test Quest Add") + 1); wait(300);
    m_o->refresh(true); choose("As packed");
    check(until([&] { return from("Unofficial_Patch/materials/test/skin.vmt") && !from("TQM/materials/test/skin.vmt"); }, 5000) && !exists(secondProfileDir + "/vtmb_folders.txt"), "back to as packed, chosen during a refresh");
    m_o->refresh(true); choose("TQM");
    check(until([&] { return !from("Unofficial_Patch/materials/test/skin.vmt") && from("TQM/materials/test/skin.vmt"); }, 5000), "and redirected again");
    list->setPriority("Loose Files", list->priority("Test Quest Add")); wait(300);

    // switching profiles: Default keeps Loose Files in Unofficial_Patch, switching back restores TQM (same as restart)
    profileBox->setCurrentText(defaultProfileName);
    until([&] { return m_o->profile()->name() == defaultProfileName && modDisplay("Loose Files") == "Loose Files"; }, 5000);
    wait(300);
    check(modDisplay("Loose Files") == "Loose Files", "in the first profile Loose Files stays as packed");
    const QString outDefault = runTqm();
    check(outDefault.contains("skin loose") && outDefault.contains("conversion skin addition"),
          "first profile sees Loose Files in Unofficial_Patch and not TQM");

    profileBox->setCurrentText(secondProfileName);
    until([&] { return m_o->profile()->name() == secondProfileName && modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"); }, 5000);
    check(modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"),
          "redirect survives reloading the profile");

    // conversion switched off: choice kept, visible as (off), no stray folder in game
    list->setActive("Test Quest", false);
    until([&] { return modDisplay("Loose Files").contains("(off)"); }, 5000);
    wait(300);
    check(modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM (off)"),
          "switching conversion off marks the redirect as (off): " + modDisplay("Loose Files"));
    check(text(secondProfileDir + "/vtmb_folders.txt").contains("Loose Files=TQM"),
          "choice is kept when conversion is switched off");
    check(!QDir::fromNativeSeparators(m_o->resolvePath("Unofficial_Patch/materials/test/skin.vmt")).contains("/Loose Files/", Qt::CaseInsensitive) &&
          !QDir::fromNativeSeparators(m_o->resolvePath("TQM/materials/test/skin.vmt")).contains("/Loose Files/", Qt::CaseInsensitive),
          "with conversion off, redirected mod is loaded in neither folder");
    QDir(m_game + "/TQM").removeRecursively();
    QFile::remove(log);
    if (auto h = m_o->startApplication(m_game + "/Vampire.exe", {"-look"}); h != INVALID_HANDLE_VALUE) m_o->waitForApplication(h, true);
    until([&] { return text(log).contains("skin "); }, 5000); wait(300);
    check(!exists(m_game + "/TQM"), "running the game with conversion off creates no stray TQM folder");
    check(text(log).contains("skin patch"), "and does not load Loose Files into Unofficial_Patch");

    // switch conversion back on: redirect works again
    list->setActive("Test Quest", true);
    until([&] { return modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"); }, 5000);
    check(modDisplay("Loose Files") == QString::fromUtf8("Loose Files \xE2\x86\x92 TQM"),
          "re-enabling the conversion restores the redirect");

    // ---- Game Folder column, search box, multi-folder source selection, profile-specific Overwrite, per-profile executable
    if (auto* modTree = m_window->findChild<QTreeView*>("modList")) {
      int gfCol = -1;
      for (int c = 0; c < modTree->model()->columnCount(); ++c) {
        if (modTree->model()->headerData(c, Qt::Horizontal).toString() == "Game Folder") { gfCol = c; break; }
      }
      check(gfCol >= 0, "mod list has a Game Folder column");
      if (gfCol >= 0) {
        QString gfVal;
        for (int r = 0; r < modTree->model()->rowCount(); ++r) {
          if (modTree->model()->index(r, 0).data().toString().startsWith("Loose Files")) {
            gfVal = modTree->model()->index(r, gfCol).data().toString();
            break;
          }
        }
        check(gfVal == "TQM", "Game Folder column shows redirected target TQM: " + gfVal);
      }

      // Search box picks up game folder
      if (auto* filterBox = m_window->findChild<QLineEdit*>("modFilterEdit")) {
        filterBox->setText("TQM");
        wait(200);
        bool sawLoose = false;
        for (int r = 0; r < modTree->model()->rowCount(); ++r) {
          if (modTree->model()->index(r, 0).data().toString().startsWith("Loose Files")) sawLoose = true;
        }
        check(sawLoose, "search box matches mods by redirected Game Folder");
        if (gfCol >= 0) {
          filterBox->clear(); modTree->setColumnHidden(gfCol, true); filterBox->setText("TQM"); wait(200);
          // the name shows where a redirected mod goes, so that one is still found
          bool redirected = false, packed = false;
          for (int r = 0; r < modTree->model()->rowCount(); ++r) { const QString n = modTree->model()->index(r, 0).data().toString(); redirected |= n.startsWith("Loose Files"); packed |= n == "Test Quest"; }
          check(redirected && !packed, "with the column hidden the search box only looks at what the name shows: " + [&] { QStringList l; for (int r = 0; r < modTree->model()->rowCount(); ++r) l << modTree->model()->index(r, 0).data().toString(); return l.join(", "); }());
          modTree->setColumnHidden(gfCol, false);
        }
        filterBox->clear();
        wait(200);
      }

      // a filter for a game folder that goes away must not keep hiding every mod
      if (auto* filters = m_window->findChild<QTreeWidget*>("filters")) {
        const QString dir = mods + "/Short Visit";
        QDir().mkpath(dir + "/VAN"); { QFile f(dir + "/VAN/gameinfo.txt"); (void)f.open(QIODevice::WriteOnly); f.write("\"GameInfo\" { Game \"Short Visit\" }"); }
        const auto entry = [&]() -> QTreeWidgetItem* { for (int i = 0; i < filters->topLevelItemCount(); ++i) if (filters->topLevelItem(i)->text(1).contains("VAN")) return filters->topLevelItem(i); return nullptr; };
        m_o->refresh(true); until([&] { return entry() != nullptr; }, 5000);
        check(entry() != nullptr, "a new game folder is offered as a filter");
        const int all = modTree->model()->rowCount();
        if (auto* e = entry()) { filters->setCurrentItem(e); e->setSelected(true); QKeyEvent k(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier); QApplication::sendEvent(filters, &k); wait(200); }
        const int few = modTree->model()->rowCount();
        QDir(dir).removeRecursively(); m_o->refresh(true); until([&] { return entry() == nullptr; }, 5000); wait(500);
        check(few < all && entry() == nullptr && modTree->model()->rowCount() >= all - 1, QString("all mods are back when the folder of a filter is gone: %1, %2, %3").arg(all).arg(few).arg(modTree->model()->rowCount()));
      }

      // Multi-folder mod: Unofficial_Patch + TQM, redirect to Vampire using only Unofficial_Patch
      {
        const QString multiDir = mods + "/Multi Folder";
        QDir().mkpath(multiDir + "/Unofficial_Patch/materials/test");
        QDir().mkpath(multiDir + "/TQM/materials/test");
        { QFile f(multiDir + "/Unofficial_Patch/materials/test/multi_only.vmt"); (void)f.open(QIODevice::WriteOnly); f.write("from_up"); }
        { QFile f(multiDir + "/TQM/materials/test/multi_only.vmt"); (void)f.open(QIODevice::WriteOnly); f.write("from_tqm"); }
        m_o->refresh(true);
        until([&] { return list->allMods().contains("Multi Folder"); }, 4000);
        wait(500);
        list->setActive("Multi Folder", true);
        until([&] { return !m_o->resolvePath("Unofficial_Patch/materials/test/multi_only.vmt").isEmpty(); }, 5000);
        wait(300);

        openFolderMenu("Multi Folder", [&](QMenu* sub) {
          if (sub) for (QAction* a : sub->actions()) if (a->text() == "Vampire") a->trigger();
        });
        until([&] { return modDisplay("Multi Folder") == QString::fromUtf8("Multi Folder \xE2\x86\x92 Vampire"); }, 5000);
        wait(400);

        bool sawSrcMenu = false;
        openFolderMenu("Multi Folder", [&](QMenu* sub) {
          if (!sub) return;
          for (QAction* a : sub->actions()) {
            if (a->menu() && a->text() == "Folders from mod") {
              sawSrcMenu = true;
              for (QAction* sa : a->menu()->actions()) {
                if (sa->text() == "TQM") sa->trigger();
              }
            }
          }
        });
        check(sawSrcMenu, "multi-folder redirected mod offers 'Folders from mod' menu");
        until([&] { return QDir::fromNativeSeparators(m_o->resolvePath("Vampire/materials/test/multi_only.vmt")).contains("/Unofficial_Patch/", Qt::CaseInsensitive); }, 5000);
        check(QDir::fromNativeSeparators(m_o->resolvePath("Vampire/materials/test/multi_only.vmt"))
                  .endsWith("/Multi Folder/Unofficial_Patch/materials/test/multi_only.vmt", Qt::CaseInsensitive),
              "multi-folder redirect uses only selected source folder: " + m_o->resolvePath("Vampire/materials/test/multi_only.vmt"));
        check(m_o->resolvePath("TQM/materials/test/multi_only.vmt").isEmpty(),
              "unselected source folder is not leaked to its original top folder");
        list->setActive("Multi Folder", false);
        wait(300);
        QDir(multiDir).removeRecursively();
        m_o->refresh(true);
        wait(500);
      }
    }

    // Per-profile Overwrite: toggle via Overwrite context menu, verify isolation across profiles
    {
      const QString sharedOver = QDir::cleanPath(m_o->overwritePath());
      if (auto* modTree = m_window->findChild<QTreeView*>("modList")) {
        int overRow = -1;
        for (int r = 0; r < modTree->model()->rowCount(); ++r) {
          if (modTree->model()->index(r, 0).data().toString() == "Overwrite") { overRow = r; break; }
        }
        if (overRow >= 0) {
          const QModelIndex idx = modTree->model()->index(overRow, 0);
          modTree->selectionModel()->select(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
          QTimer::singleShot(150, this, [&] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
              for (QAction* a : menu->actions()) {
                if (a->text() == "Use profile-specific Overwrite") { a->trigger(); break; }
              }
              menu->close();
            }
          });
          QMetaObject::invokeMethod(modTree, "customContextMenuRequested", Q_ARG(QPoint, modTree->visualRect(idx).center()));
          wait(600);
        }
      }
      const QString profOver = QDir::cleanPath(m_o->overwritePath());
      check(profOver.compare(QDir::cleanPath(secondProfileDir + "/overwrite"), Qt::CaseInsensitive) == 0,
            "profile-specific Overwrite uses profile folder: " + profOver);
      {
        QDir().mkpath(profOver + "/Vampire");
        QFile f(profOver + "/Vampire/only_in_profile2.ini");
        (void)f.open(QIODevice::WriteOnly);
        f.write("profile2");
      }
      m_o->refresh(true);
      wait(300);
      check(!m_o->resolvePath("Vampire/only_in_profile2.ini").isEmpty(),
            "profile 2 sees files in its own Overwrite");

      // Remember selected executable per profile
      if (auto* exes = m_window->findChild<QComboBox*>("executablesListBox")) {
        const int tqmIdx = exes->findText("Test Quest Mod");
        if (tqmIdx > 0) exes->setCurrentIndex(tqmIdx);
        wait(200);
        check(exes->currentText() == "Test Quest Mod", "selected Test Quest Mod in second profile");
      }

      profileBox->setCurrentText(defaultProfileName);
      until([&] { return m_o->profile()->name() == defaultProfileName; }, 5000);
      wait(300);
      check(QDir::cleanPath(m_o->overwritePath()).compare(sharedOver, Qt::CaseInsensitive) == 0,
            "switching back to Default restores shared Overwrite");
      check(m_o->resolvePath("Vampire/only_in_profile2.ini").isEmpty(),
            "Default profile does NOT see profile 2's Overwrite files");

      profileBox->setCurrentText(secondProfileName);
      until([&] { return m_o->profile()->name() == secondProfileName; }, 5000);
      wait(300);
      if (auto* exes = m_window->findChild<QComboBox*>("executablesListBox")) {
        check(exes->currentText() == "Test Quest Mod",
              "switching back to profile 2 automatically restores its selected executable: " + exes->currentText());
      }
    }

    // Rename dialog offers dropdown with Nexus mod name and file name variants
    {
      const QString dupZip = m_results + "/SkinA_Optional-123-1-0.zip";
      QFile::remove(dupZip);
      QFile::copy(m_zips + "/skin_a.zip", dupZip);
      {
        QFile meta(dupZip + ".meta");
        (void)meta.open(QIODevice::WriteOnly);
        meta.write("[General]\r\nmodName=Skin A\r\nname=Skin A - Optional Dark\r\n");
      }
      QStringList dropdownItems;
      QTimer driver;
      driver.setInterval(120);
      bool clickedRename = false;
      connect(&driver, &QTimer::timeout, this, [&] {
        if (auto* w = QApplication::activeModalWidget()) {
          if (!clickedRename) {
            for (auto* b : w->findChildren<QAbstractButton*>()) {
              if (b->text() == "Rename") { clickedRename = true; b->click(); return; }
            }
          } else if (auto* combo = w->findChild<QComboBox*>()) {
            for (int i = 0; i < combo->count(); ++i) dropdownItems << combo->itemText(i);
            combo->setCurrentText("Skin A - Optional Dark");
            for (auto* b : w->findChildren<QAbstractButton*>()) {
              if (b->text().contains("OK")) { b->click(); return; }
            }
          }
        }
      });
      driver.start();
      m_o->installMod(dupZip);
      driver.stop();
      wait(400);
      check(dropdownItems.contains("Skin A") && dropdownItems.contains("Skin A - Optional Dark"),
            "Rename dropdown lists Nexus mod name and file name: " + dropdownItems.join(" | "));
      check(list->allMods().contains("Skin A - Optional Dark"),
            "Rename dropdown installs under chosen variant name");
      QDir(mods + "/Skin A - Optional Dark").removeRecursively();
      QFile::remove(dupZip);
      QFile::remove(dupZip + ".meta");
      m_o->refresh(true);
      wait(300);
    }

    // return to Default profile and clean up the test profile
    profileBox->setCurrentText(defaultProfileName);
    until([&] { return m_o->profile()->name() == defaultProfileName; }, 5000);

    // rename a profile and change it in the same window: the change goes to the renamed one
    {
      QTimer driver; driver.setInterval(150); int step = 0;
      connect(&driver, &QTimer::timeout, this, [&] {
        auto* w = QApplication::activeModalWidget(); if (!w || !w->isVisible()) return;
        auto* names = w->findChild<QListWidget*>("profilesList"); auto* own = w->findChild<QCheckBox*>("localOverwriteBox");
        if (step == 0 && names) { const auto l = names->findItems(secondProfileName, Qt::MatchExactly); if (l.isEmpty()) { step = 4; return; } names->setCurrentItem(l.front()); step = 1; if (auto* b = w->findChild<QAbstractButton*>("renameButton")) QTimer::singleShot(0, b, &QAbstractButton::click); }
        else if (step == 1 && !names) { if (auto* e = w->findChild<QLineEdit*>()) { step = 2; e->setText("Renamed"); if (auto* d = qobject_cast<QDialog*>(w)) QTimer::singleShot(0, d, &QDialog::accept); } }
        else if (step == 2 && own) { if (own->isChecked()) QTimer::singleShot(0, own, &QAbstractButton::click); else step = 3; }
        else if (step == 2) { for (auto* b : w->findChildren<QAbstractButton*>()) if (QString(b->text()).remove('&') == "No") { QTimer::singleShot(0, b, &QAbstractButton::click); break; } }
        else if (step == 3 && own) { step = 4; QTimer::singleShot(0, own, &QAbstractButton::click); }
        else if (step == 4) { if (auto* d = qobject_cast<QDialog*>(w)) d->reject(); }
      });
      driver.start(); if (auto* a = m_window->findChild<QAction*>("actionAdd_Profile")) a->trigger(); driver.stop(); wait(500);
      check(!exists(secondProfileDir) && text(profilesRoot + "/Renamed/settings.ini").contains("LocalOverwrite=true"), "a renamed profile keeps its settings, and nothing of the old name comes back");
      say("        " + QDir(profilesRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot).join(", "));
      QDir(profilesRoot + "/Renamed").removeRecursively();
    }
    list->setActive("Test Quest", false); wait(400);
    const int secondIdx = profileBox->findText(secondProfileName);
    if (secondIdx >= 0) profileBox->removeItem(secondIdx);
    QDir(secondProfileDir).removeRecursively();
  }

  // ---- warnings
  if (game) for (auto k : game->activeProblems()) say("warning: " + game->shortDescription(k) + " | " + QString(game->fullDescription(k)).remove(QRegularExpression("<[^>]*>")).simplified());

  // ---- a mod with new items goes off
  answer("Leave it off", "7_items");
  list->setActive("Two Mods", false);
  wait(1500);
  check(order().contains("-pack_one") && order().contains("-pack_two"), "switching a mod off writes '-' before all its folders");

  // ---- hostile downloads: paths that lead out of the mod, formatting in the name
  for (const QString kind : {"up", "backslash", "drive", "root", "name"}) {
    QTimer closer; closer.setInterval(200);
    connect(&closer, &QTimer::timeout, this, [&] { if (auto* w = QApplication::activeModalWidget()) { if (auto* d = qobject_cast<QMessageBox*>(w)) { shot(d, "8_hostile_" + kind); d->reject(); d->close(); } else if (auto* d2 = qobject_cast<QDialog*>(w); d2 && !w->inherits("QProgressDialog")) { shot(w, "8_hostile_" + kind); d2->reject(); } } });
    closer.start(); try { m_o->installMod(m_zips + "/hostile_" + kind + ".zip", "Hostile " + kind); } catch (const std::exception& e) { say("        refused: " + QString::fromLocal8Bit(e.what()).simplified().left(150)); } wait(500); closer.stop();
    QStringList out, bad; for (QDirIterator it(QFileInfo(m_game).absolutePath(), {"bmo_escaped*"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) out << it.next();
    for (const auto& f : QStringList{"C:/bmo_escaped.txt", QCoreApplication::applicationDirPath().left(3) + "bmo_escaped.txt"}) if (exists(f)) out << f;
    for (auto& f : out) if (!f.contains("/mods/Hostile ")) bad << f;
    say("        " + kind + ": " + (out.isEmpty() ? QString("nothing written") : out.join(" ")));
    check(bad.isEmpty(), "a download cannot write outside its own mod folder (" + kind + ") " + bad.join(" "));
    if (kind != "name" && kind != "root") check(!exists(mods + "/Hostile " + kind), "and nothing of it is installed");
  }

  // ---- every tab once, and the conflicts of one mod
  for (int i = 0; i < tabs->count(); ++i) { tabs->setCurrentIndex(i); wait(700); shot(m_window, "8_tab_" + tabs->tabText(i).toLower()); }
  tabs->setCurrentIndex(0);
  QTimer::singleShot(1500, this, [this] {
    if (auto* d = QApplication::activeModalWidget()) { for (auto* t : d->findChildren<QTabWidget*>()) for (int i = 0; i < t->count(); ++i) if (t->tabText(i).contains("Conflicts")) t->setCurrentIndex(i); wait(400); shot(d, "9_conflicts"); d->close(); }
    else say("note    the mod dialog did not open");
  });
  if (row("skin_a")) emit tree->itemDoubleClicked(row("skin_a"), 0);
  wait(2500);

  say(QString("%1 checks, %2 failed").arg(m_checks).arg(m_failed));
  m_out.close();
  g_quitWanted = true;
  m_window->close();
  QTimer::singleShot(8000, qApp, [] { TerminateProcess(GetCurrentProcess(), 6); });
}

// The profile has saves of its own (the new-instance window ticked it), there are normal ones.
void UiTest::ownSaves()
{
  const QString normal = m_game + "/Unofficial_Patch/save/", own = m_o->profilePath() + "/saves/", log = m_game + "/Bin/loader/blse/";
  auto names = [](const QString& d) { return QDir(d).entryList({"*.sav", "*.tga", "*.tmp"}, QDir::Files, QDir::Name).join(" "); };
  auto contents = [&](const QString& d) { QString s; for (auto& f : QDir(d).entryList(QDir::Files, QDir::Name)) s += f + "=" + text(d + f) + "@" + QFileInfo(d + f).lastModified().toString(Qt::ISODateWithMs) + "\n"; return s; };
  auto play = [&](const QString& arg) {
    for (auto* f : {"blse.log", "blse_server.log"}) QFile::remove(log + f);
    const HANDLE h = m_o->startApplication(m_game + "/Vampire.exe", {arg});
    if (h == INVALID_HANDLE_VALUE) { say("        the game did not start"); return false; }
    m_o->waitForApplication(h, true); until([&] { return text(log + "blse_server.log").contains("end"); }, 6000); wait(1200);
    say(text(log + "blse.log") + "----\n" + text(log + "blse_server.log") + "----"); return true;
  };
  auto shownSaves = [&] {
    auto* tabs = m_window->findChild<QTabWidget*>("tabWidget"); for (int i = 0; i < tabs->count(); ++i) if (tabs->tabText(i) == "Saves") tabs->setCurrentIndex(i);
    wait(900); QStringList l; if (auto* v = m_window->findChild<QTreeWidget*>("savegameList")) for (int i = 0; i < v->topLevelItemCount(); ++i) l << v->topLevelItem(i)->text(0);
    l.sort(); return l.join(" ");
  };
  const QString before = contents(normal);
  say("normal saves:\n" + before);

  answer("Cancel", "s1_question");
  check(!play("-saves") && !QFileInfo::exists(own + "quick.sav"), "Cancel in the question: the game does not start");
  answer("Begin without saves");
  check(play("-saves"), "the game starts");
  const QString one = text(log + "blse.log"), two = text(log + "blse_server.log");
  check(one.contains("sees \n"), "the game sees none of the normal saves");
  check(one.contains("hidden.sav (no file), attributes -1") && two.contains("hidden.sav (no file), attributes -1"), "it cannot open them by name either, in both processes");
  check(one.contains("deleted 1") && one.contains("renamed 1"), "deleting and renaming saves works");
  check(one.contains("quick.sav=quick of the profile"), "the game sees the save it made");
  check(one.contains("aged 1") && two.contains("quick.sav=quick of the profile;") && two.contains("quick1.sav=older;"), "so does its second process, with the quick save before it");
  check(contents(normal) == before, "the normal saves are exactly as before");
  // deleted by one process and written by the other: usvfs lets that through, the copy makes good for it
  QStringList back; for (auto& l : text(m_o->basePath() + "/logs/mo_interface.log").split('\n')) if (l.contains("put back")) back << l.section("normal save ", 1).section(' ', 0, 0);
  check(back == QStringList("gone.sav"), "only the one deleted in the game had to be put back: " + back.join(" "));
  check(text(m_o->profilePath() + "/config.cfg").contains("0.5") && text(m_game + "/Unofficial_Patch/cfg/config.cfg").contains("\"1\""), "own settings work without a mod for Unofficial_Patch");
  if (contents(normal) != before) say(contents(normal));
  check(names(own) == "auto.sav gone.sav quick.sav quick1.sav world.sav", "the profile has the new ones: " + names(own));
  check(text(own + "quick.sav") == "quick of the profile" && text(own + "gone.sav") == "again" && text(own + "world.sav") == "world", "with the right contents");
  const QString shown = shownSaves(); shot(m_window, "s2_tab");
  check(shown == "auto gone quick quick1 world", "the Saves tab shows them: " + shown);
  check(play("-saves") && text(log + "blse.log").contains("sees auto.sav=temp;gone.sav=again;quick.sav=quick of the profile;quick1.sav=older;world.sav=world;"), "the next time they are there again, without a question");
  check(contents(normal) == before, "and the normal saves are still the same");
  QStringList left; for (QDirIterator it(m_o->overwritePath(), QDir::Files, QDirIterator::Subdirectories); it.hasNext();) left << it.next();
  check(left.filter("save").isEmpty(), "no saves in Overwrite " + left.join(" "));
  { QStringList lost; for (const QString f : {"Steam.dll", "dbghelp.dll", "vampire.dat", "a_basetexture.tth", "noseqence.txt", "Bin/dbghelp.dll"}) if (!QFileInfo::exists(m_game + "/" + f)) lost << f; check(lost.isEmpty(), "without any mod, too, the patch cannot delete the game's files; lost: " + lost.join(" ")); }

  // the Profiles window: transfer, switch off, on again
  auto* action = m_window->findChild<QAction*>("actionAdd_Profile"); check(action != nullptr, "there is a Profiles button");
  auto box = [](QWidget* d) { return d->findChild<QCheckBox*>("localSavesBox"); };
  auto inProfiles = [&](const std::function<void(QWidget*)>& f) {
    QTimer::singleShot(1200, this, [=, this] { auto* d = QApplication::activeModalWidget(); if (d && box(d)) f(d); else say("note    no Profiles window"); if (d) QTimer::singleShot(0, d, &QWidget::close); });
    if (action) action->trigger(); wait(1200);
  };
  inProfiles([&](QWidget* d) {
    check(box(d)->isEnabled() && box(d)->isChecked(), "its box for own saves is on"); shot(d, "s3_profiles");
    QTimer::singleShot(900, this, [this] { if (auto* w = QApplication::activeModalWidget()) { shot(w, "s4_transfer"); w->close(); } });
    if (auto* b = d->findChild<QPushButton*>("transferButton")) b->click();
    answer("No", "s5_switch_off"); box(d)->setChecked(false);
  });
  check(!m_o->profile()->localSavesEnabled() && QFileInfo::exists(own + "quick.sav"), "switched off, the profile's saves are kept");
  check(shownSaves() == "gone hidden quick", "the Saves tab shows the normal ones");
  check(play("-look") && true, "the game starts with the normal saves");
  answer("Copy my saves");
  inProfiles([&](QWidget* d) { box(d)->setChecked(true); });
  check(m_o->profile()->localSavesEnabled() && text(own + "quick.sav") == "quick of the profile", "switched on again, they are back, without a question");
  for (auto* w : QApplication::topLevelWidgets()) if (w->isModal() && w->isVisible()) w->close();
  QDir(own).removeRecursively(); QDir().mkpath(own);
  inProfiles([&](QWidget* d) { answer("No"); box(d)->setChecked(false); });
  answer("Copy my saves", "s6_copy");
  inProfiles([&](QWidget* d) { box(d)->setChecked(true); });
  check(names(own) == "gone.sav hidden.sav quick.sav quick.tga", "with an empty folder it asks, and copies the normal saves: " + names(own));
  check(contents(normal) == before, "the normal saves are untouched after all this");
}

// .exe installers: tests/ui/game/installer.cpp stands in for the Unofficial Patch's
void UiTest::installers()
{
  const QString base = qEnvironmentVariable("BMO_TEST_EXE") + "/VTMBup121.rc1 80 2 2026-01-02T03-04Z AbCd1234", mods = m_o->modsPath(), staging = QFileInfo(mods).absolutePath() + "/.installer_staging";
  auto put = [](const QString& f, const QByteArray& t) { QFile o(f); (void)o.open(QIODevice::WriteOnly); o.write(t); };
  auto files = [](const QString& dir) { QStringList l; for (QDirIterator it(dir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); it.hasNext();) l << QDir(dir).relativeFilePath(it.next()); l.sort(); return l; };
  const auto gameFiles = [&] { QString s; for (auto& f : files(m_game)) s += f + "=" + text(m_game + "/" + f).left(60) + "|" + QFileInfo(m_game + "/" + f).lastModified().toString(Qt::ISODateWithMs) + "\n"; return s; };
  const QString before = gameFiles();

  // answers every window of one install; what they said ends up in "said"
  QStringList said, ticked, unticked; bool busySeen = false, replace = false;
  auto press = [](QWidget* w, const QString& text) { for (auto* b : w->findChildren<QAbstractButton*>()) if (b->isVisible() && QString(b->text()).remove('&').simplified() == text) { QTimer::singleShot(0, b, &QAbstractButton::click); return true; } return false; };
  auto* clicker = new QTimer(this); clicker->setInterval(200);
  connect(clicker, &QTimer::timeout, this, [&] {
    auto* w = QApplication::activeModalWidget(); if (!w || !w->isVisible()) return;
    QString all; for (auto* l : w->findChildren<QLabel*>()) all += l->text() + " ";
    if (w->windowTitle() == "Running Mod Installer") {
      if (!all.contains("Installer closed")) return;
      if (!said.contains("closed")) { said << "closed"; shot(w, "x2_running"); }
      press(w, "Finish Create Mod"); return;
    }
    if (replace && press(w, "Replace")) return;
    if (press(w, "Start Installer")) { for (auto* b : w->findChildren<QCheckBox*>()) { for (auto& t : ticked) if (b->text().contains(t)) b->setChecked(true); for (auto& t : unticked) if (b->text().contains(t)) b->setChecked(false); } said << "name " + w->findChild<QLineEdit*>()->text(); shot(w, "x1_setup"); return; }
    if (all.contains("still running")) busySeen = true;
    if (auto* m = qobject_cast<QMessageBox*>(w)) { said << m->windowTitle() + ": " + m->text(); shot(w, "x3_" + m->windowTitle().simplified().replace(' ', '_')); }
    if (!press(w, "OK")) press(w, "Cancel");
  });
  clicker->start();
  auto go = [&](const QString& name) { said.clear(); busySeen = false; QFile::remove(base + " started.txt"); auto* m = m_o->installMod(base + ".exe", name); wait(500); say("        " + said.join(" / ")); return m; };
  auto complete = [&](const QString& mod) {
    const QStringList l = files(mods + "/" + mod); say("        " + l.join(", "));
    return l == QStringList({"Bin/loader/loader.ini", "Unofficial_Patch/cfg/default.cfg", "Unofficial_Patch/gameinfo.txt", "Unofficial_Patch/materials/test/skin.vmt", "Unofficial_Patch/python/fileutil.py", "Unofficial_Patch/python/vamputil.py", "Vampire.exe", "Vampire/dlls/vampire.dll", "meta.ini"});
  };

  // one real installer, nothing else: the caller looks at the result
  if (const QString one = qEnvironmentVariable("BMO_TEST_EXE_ONE"); !one.isEmpty()) {
    QElapsedTimer t; t.start(); auto* m = m_o->installMod(one, {}); say("        " + said.join(" / "));
    check(m != nullptr, "installed in " + QString::number(t.elapsed() / 1000) + " s"); wait(2500);
    if (m) { m_o->modList()->setActive(m->name(), true); wait(4000); check(m_o->modList()->state(m->name()).testFlag(IModList::STATE_ACTIVE), "and switched on: " + m->name()); }
    clicker->stop(); shot(m_window, "x9_end"); return;
  }

  // run.ps1 -Exe: the profile was last used with this one, another profile with the first
  if (auto* exes = m_window->findChild<QComboBox*>("executablesListBox")) check(exes->currentText() == "Bloodlines without the patch" && m_o->profile()->absolutePath().size() > 0 && text(m_o->profile()->absolutePath() + "/settings.ini").contains("selected_executable=Bloodlines without the patch"), "the program starts with the game this profile was last used with: " + exes->currentText());

  auto* mod = go({});
  check(QFileInfo::exists(base + " started.txt"), "the installer opens: " + text(base + " started.txt"));
  check(mod && mod->name() == "Unofficial Patch 12.1" && complete(mod->name()), "the mod has the whole patch, also the files the game folder has already, but no copies of the original game's");
  if (mod) check(text(mods + "/" + mod->name() + "/meta.ini").contains("modid=80") && text(mods + "/" + mod->name() + "/meta.ini").contains("version=12.1"), "it knows its Nexus number and version");
  check(until([&] { return !QFileInfo::exists(staging); }), "the temporary folder is gone");

  ticked = {"Unofficial_Patch"};
  check(go("With Old Patch") && complete("With Old Patch"), "with the game's old patch in the temporary folder, too");
  check(text(base + " started.txt").contains("old patch 1"), "and it was there");
  ticked.clear();

  unticked = {"Fast"}; put(base + ".txt", "stay\n");
  check(go("Whole Game") && text(base + " started.txt").contains("packs 1"), "the whole game is copied when asked for");
  check(busySeen, "a program running out of the temporary folder is noticed");
  { const auto l = files(mods + "/Whole Game"); check(l.contains("Vampire.exe") && !l.contains("Vampire/pack000.vpk") && !l.contains("Vampire/pack102.vpk") && !l.contains("Vampire/sound/a.wav"), "none of the original game's files end up in the mod: " + l.join(" ")); }
  unticked.clear();

  // a newer patch over the old one
  QFile::remove(base + ".txt"); const QString info = base + " files/Unofficial_Patch/gameinfo.txt", infoBefore = text(info);
  put(info, "Hint \"Unofficial Patch 12.2: Bug Fixes and Restored Content.\"");
  put(base + ".exe.meta", "[General]\nmodID=80\nversion=2\n");
  replace = true; check(go("Unofficial Patch 12.1") && complete("Unofficial Patch 12.1"), "the mod can be replaced"); replace = false;
  { const QString meta = text(mods + "/Unofficial Patch 12.1/meta.ini"); check(meta.contains("version=12.2") && meta.contains("modid=80"), "and has the version of the new one: " + QString(meta).replace(QRegularExpression("[\\r\\n]+"), " ").left(200)); }
  put(info, infoBefore.toUtf8()); QFile::remove(base + ".exe.meta");

  put(base + ".txt", "exit=2\n");
  check(!go("Stopped") && !QFileInfo::exists(mods + "/Stopped"), "an installer that was cancelled makes no half mod");
  QFile::remove(base + ".txt");

  // a download, by double click
  said.clear(); QFile::remove(base + " started.txt");
  auto* downloads = m_window->findChild<QAbstractItemView*>("downloadView");
  if (downloads && downloads->model()->rowCount() > 0) { emit downloads->doubleClicked(downloads->model()->index(0, 0)); wait(1500); }
  say("        " + said.join(" / "));
  check(said.join(" ").contains("name Unofficial Patch 12.1"), "a downloaded installer starts with a double click");
  check(until([&] { return !QFileInfo::exists(staging); }), "the temporary folder is gone");
  if (gameFiles() != before) say(before + "---\n" + gameFiles());
  check(gameFiles() == before, "nothing in the game folder has changed");
  clicker->stop(); shot(m_window, "x9_end");
}
