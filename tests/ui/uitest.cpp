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
#include <QLabel>
#include <QMainWindow>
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
    QElapsedTimer t; t.start();
    QTimer::singleShot(1500, this, [this] { if (auto* w = QApplication::activeModalWidget()) shot(w, "7_running"); else shot(m_window, "7_running"); });
    run->click();
    until([&] { return exists(m_game + "/Unofficial_Patch/save/second.sav") && run->isEnabled(); }, 15000);
    const qint64 ms = t.elapsed(); wait(1500);
    const QString one = text(blse + "blse.log"), two = text(blse + "blse_server.log");
    say("the game took " + QString::number(ms) + " ms\n" + one + "----\n" + two + "----");
    check(one.contains("-game") && one.contains("Unofficial_Patch"), "the game starts with -game Unofficial_Patch");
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
