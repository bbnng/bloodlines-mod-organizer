#include "vtmbexeinstaller.h"
#include "vtmbfiles.h"
#include "vtmbgame.h"
#include "vtmbinstall.h"

#include "../modinfo.h"
#include "../modlist.h"
#include "../organizercore.h"
#include "../profile.h"
#include "../queryoverwritedialog.h"
#include "../settings.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLockFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <Windows.h>
#include <TlHelp32.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <shellapi.h>
#include <thread>
#include <uibase/filesystemutilities.h>
#include <uibase/log.h>
#include <uibase/scopeguard.h>
#include <uibase/utility.h>
#include <vector>

using namespace MOBase;

namespace vtmb
{

namespace
{
  const QString StagingRootName = QStringLiteral(".installer_staging");

  QString stagingRootFor(const QString& modsDir)
  {
    const QString parent = QFileInfo(QDir::cleanPath(modsDir)).absolutePath();
    return QDir::cleanPath(parent + "/" + StagingRootName);
  }

  struct FileToStage
  {
    QString key;
    QString rel;
    QString sourcePath;
    qint64 size = 0;
    bool stock  = false;
    bool staged = true;
  };

  // programs that were started out of this folder, for example the game by the last page
  // of its installer
  QStringList programsRunningIn(const QString& dir)
  {
    QStringList found;
    // its last two folders are enough and stay the same for a mapped drive or a link
    const QString part = QDir::toNativeSeparators(
        "/" + dir.section('/', -2) + "/");
    const HANDLE all     = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) {
      return found;
    }
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    for (BOOL ok = ::Process32FirstW(all, &e); ok; ok = ::Process32NextW(all, &e)) {
      const HANDLE p =
          ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
      if (p == nullptr) {
        continue;
      }
      wchar_t path[2048];
      DWORD size = 2048;
      if (::QueryFullProcessImageNameW(p, 0, path, &size)) {
        const QString file = QString::fromWCharArray(path, static_cast<int>(size));
        const QString name = file.section('\\', -1);
        if (file.contains(part, Qt::CaseInsensitive) && !found.contains(name)) {
          found.push_back(name);
        }
      }
      ::CloseHandle(p);
    }
    ::CloseHandle(all);
    return found;
  }

  bool hasGamePatchFolder(const QString& gameDir)
  {
    const auto all = QDir(gameDir + "/Unofficial_Patch")
                         .entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    return std::any_of(all.begin(), all.end(), [](const QString& f) {
      return !QStringList{"save", "screenshots", "cfg"}.contains(f, Qt::CaseInsensitive);
    });
  }

  void collectDirFiles(const QString& rootDir, const QString& relPrefix,
                       const QStringList& skipTopDirs, bool fastMode, bool gameFolder,
                       QMap<QString, FileToStage>& out)
  {
    const QDir root(rootDir);
    for (QDirIterator it(rootDir, QDir::Files | QDir::Hidden,
                         QDirIterator::Subdirectories);
         it.hasNext();) {
      const QString fullPath = it.next();
      const QString relRaw   = root.relativeFilePath(fullPath);
      if (relRaw.compare("meta.ini", Qt::CaseInsensitive) == 0) {
        continue;
      }
      if (!skipTopDirs.isEmpty()) {
        const QString first = relRaw.section('/', 0, 0);
        if (skipTopDirs.contains(first, Qt::CaseInsensitive)) {
          continue;
        }
      }
      const QString rel =
          relPrefix.isEmpty() ? relRaw : (relPrefix + "/" + relRaw);
      if (shouldSkipStagingBaseline(rel)) {
        continue;
      }
      const QString key = rel.toLower();
      out[key]          = {key,
                           rel,
                           fullPath,
                           it.fileInfo().size(),
                           gameFolder && isStockFile(rel),
                           !(fastMode && shouldSkipFastStaging(rel))};
    }
  }

  bool moveFileInto(const QString& from, const QString& to)
  {
    QDir().mkpath(QFileInfo(to).absolutePath());
    return MoveFileExW(QDir::toNativeSeparators(from).toStdWString().c_str(),
                       QDir::toNativeSeparators(to).toStdWString().c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
  }

  void removeDirAsync(const QString& stagingRoot, const QString& stagingDir)
  {
    const QString trash =
        stagingRoot + "/.trash_" +
        QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    QString target = stagingDir;
    if (QDir().rename(stagingDir, trash)) {
      target = trash;
    }
    std::thread([stagingRoot, target] {
      QDir(target).removeRecursively();
      QDir().rmdir(stagingRoot);
    }).detach();
  }

  QString generateBackupName(const QString& dir)
  {
    QString backup = dir + "_backup";
    if (QDir(backup).exists()) {
      int idx = 1;
      while (QDir(backup + QString::number(idx)).exists()) {
        ++idx;
      }
      backup += QString::number(idx);
    }
    return backup;
  }
}  // namespace

void cleanupStaleInstallerStaging(const QString& modsDir)
{
  if (modsDir.isEmpty()) {
    return;
  }
  const QString root = stagingRootFor(modsDir);
  if (!QDir(root).exists()) {
    return;
  }
  // gigabytes can be left after a crash: the window does not wait for them
  std::thread([root] {
    for (const QString& entry :
         QDir(root).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot)) {
      const QString sub = root + "/" + entry;
      {
        // still used by another copy of the program? A crashed one does not hold its lock.
        QLockFile lock(sub + "/.active");
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) {
          continue;
        }
      }
      QDir(sub).removeRecursively();
    }
    QDir().rmdir(root);
  }).detach();
}

QString runExeInstaller(OrganizerCore& core, const QString& exePath, int priority,
                        QWidget* parent, const QString& initModName)
{
  auto* game = const_cast<Game*>(dynamic_cast<const Game*>(core.managedGame()));
  if (!game) {
    return {};
  }
  if (!parent) {
    parent = qApp->activeWindow();
  }
  if (game->isGameRunning()) {
    QMessageBox::warning(parent, QObject::tr("Game is running"),
                         QObject::tr("Close the game before running a mod installer."));
    return {};
  }

  const QFileInfo exeInfo(exePath);
  if (!exeInfo.isFile()) {
    QMessageBox::warning(parent, QObject::tr("Installer not found"),
                         QObject::tr("The file \"%1\" could not be found.")
                             .arg(QDir::toNativeSeparators(exePath)));
    return {};
  }

  const QString gameDirPath = game->gameDirectory().absolutePath();
  const bool gameHasPatch   = hasGamePatchFolder(gameDirPath);

  // ---- Step 1: Setup dialog ----------------------------------------------------------
  QString modName = initModName.trimmed().isEmpty()
                        ? suggestModNameFromExe(exeInfo.fileName())
                        : initModName.trimmed();
  bool fastMode          = true;
  bool includeGamePatch  = false;
  bool includeActiveMods = false;

  {
    QDialog setup(parent);
    setup.setWindowTitle(QObject::tr("Install Mod from .exe Installer"));
    setup.setWindowFlags(setup.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setup.setMinimumWidth(500);

    auto* layout = new QVBoxLayout(&setup);
    auto* intro  = new QLabel(
        QObject::tr("<b>%1</b><br><br>"
                     "Bloodlines Mod Organizer will run this installer against a "
                     "temporary copy of your game folder, then import only the new "
                     "and changed files into a mod. Your real game folder stays untouched.")
            .arg(exeInfo.fileName().toHtmlEscaped()),
        &setup);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    layout->addWidget(new QLabel(QObject::tr("Mod name:"), &setup));
    auto* nameEdit = new QLineEdit(modName, &setup);
    nameEdit->selectAll();
    layout->addWidget(nameEdit);

    auto* fastBox = new QCheckBox(
        QObject::tr("Fast: leave out the game's maps, sounds and packs"), &setup);
    fastBox->setChecked(true);
    fastBox->setToolTip(QObject::tr(
        "Right for the Unofficial Patch and most installers: they only add files.\n"
        "Untick it for an installer that reads or changes the game's own maps, sounds or "
        "packs. All of the game is copied then, which takes longer."));
    layout->addWidget(fastBox);

    auto* fastHint = new QLabel(
        QObject::tr("<small>Untick this if the installer says that game files are "
                    "missing.</small>"),
        &setup);
    fastHint->setWordWrap(true);
    fastHint->setContentsMargins(20, 0, 0, 4);
    layout->addWidget(fastHint);

    QCheckBox* gamePatchBox = nullptr;
    if (gameHasPatch) {
      gamePatchBox = new QCheckBox(
          QObject::tr("Include game folder's existing Unofficial_Patch"), &setup);
      gamePatchBox->setChecked(false);
      gamePatchBox->setToolTip(QObject::tr(
          "Your game folder already contains an Unofficial_Patch folder (for example from "
          "GOG).\n"
          "Leave this off to install the Unofficial Patch itself. Tick it for an installer "
          "that needs the patch and looks for it."));
      layout->addWidget(gamePatchBox);
    }

    auto* modsBox = new QCheckBox(
        QObject::tr("Include active mods from the current profile in the temporary folder"),
        &setup);
    modsBox->setChecked(false);
    modsBox->setToolTip(QObject::tr(
        "Leave unchecked for standalone overhauls or the Unofficial Patch.\n"
        "Check this only if the installer requires Unofficial Patch or another active "
        "mod to already be installed."));
    layout->addWidget(modsBox);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &setup);
    auto* startBtn =
        buttons->addButton(QObject::tr("Start Installer"), QDialogButtonBox::AcceptRole);
    startBtn->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &setup, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &setup, &QDialog::reject);
    layout->addWidget(buttons);

    for (;;) {
      if (setup.exec() != QDialog::Accepted) {
        return {};
      }
      QString candidate = nameEdit->text().trimmed();
      if (fixDirectoryName(candidate) && !candidate.isEmpty()) {
        modName           = candidate;
        fastMode          = fastBox->isChecked();
        includeGamePatch  = gamePatchBox ? gamePatchBox->isChecked() : false;
        includeActiveMods = modsBox->isChecked();
        break;
      }
      QMessageBox::warning(&setup, QObject::tr("Invalid name"),
                           QObject::tr("Please enter a valid mod name."));
      nameEdit->setFocus();
      nameEdit->selectAll();
    }
  }

  // ---- Step 2: Collect baseline & check disk space -----------------------------------
  const QString modsDir     = core.settings().paths().mods();
  const QString stagingRoot = stagingRootFor(modsDir);
  const QString stagingDir =
      stagingRoot + "/" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");

  if (!QDir().mkpath(stagingDir)) {
    QMessageBox::critical(
        parent, QObject::tr("Could not create temporary folder"),
        QObject::tr("Failed to create:\n%1").arg(QDir::toNativeSeparators(stagingDir)));
    return {};
  }
  // another copy of the program must not take this folder for a forgotten one
  QLockFile activeMarker(stagingDir + "/.active");
  activeMarker.setStaleLockTime(0);
  (void)activeMarker.tryLock(0);

  ON_BLOCK_EXIT([&] {
    activeMarker.unlock();
    removeDirAsync(stagingRoot, stagingDir);
  });

  QMap<QString, FileToStage> filesToStage;
  QStringList gameSkipDirs;
  if (gameHasPatch && !includeGamePatch) {
    gameSkipDirs.push_back(QStringLiteral("Unofficial_Patch"));
  }
  QApplication::setOverrideCursor(Qt::WaitCursor);
  collectDirFiles(gameDirPath, {}, gameSkipDirs, fastMode, true, filesToStage);

  if (includeActiveMods && core.currentProfile() != nullptr) {
    const QString profilePath = core.currentProfile()->absolutePath();
    const FolderRedirects redirects =
        FolderRedirects::read(profilePath + "/" + FolderRedirectsFile);
    const auto activeMods = core.currentProfile()->getActiveMods();
    QStringList activePaths;
    for (const auto& m : activeMods) {
      if (std::get<0>(m).compare("overwrite", Qt::CaseInsensitive) == 0) {
        continue;
      }
      const unsigned int idx = ModInfo::getIndex(std::get<0>(m));
      if (idx != UINT_MAX) {
        if (auto info = ModInfo::getByIndex(idx); info && info->isRegular()) {
          activePaths.push_back(std::get<1>(m));
        }
      }
    }
    const QStringList avail = game->foldersAvailableIn(activePaths);

    for (const auto& m : activeMods) {
      const QString& mName = std::get<0>(m);
      const QString& mPath = std::get<1>(m);
      if (mName.compare("overwrite", Qt::CaseInsensitive) == 0) {
        continue;
      }
      const unsigned int idx = ModInfo::getIndex(mName);
      if (idx == UINT_MAX) {
        continue;
      }
      auto info = ModInfo::getByIndex(idx);
      if (!info || !info->isRegular()) {
        continue;
      }
      const ModRedirectPlan plan =
          redirects.empty()
              ? ModRedirectPlan{}
              : game->redirectPlanFor(mName, mPath, redirects, avail);
      if (plan.redirected) {
        const QStringList& toSkip = plan.allContentFolders.isEmpty()
                                        ? plan.contentFolders
                                        : plan.allContentFolders;
        collectDirFiles(mPath, {}, toSkip, false, false, filesToStage);
        if (plan.targetAvailable) {
          for (const QString& src : plan.contentFolders) {
            collectDirFiles(mPath + "/" + src, plan.targetFolder, {}, false, false,
                            filesToStage);
          }
        }
      } else {
        collectDirFiles(mPath, {}, {}, false, false, filesToStage);
      }
    }
  }

  std::vector<FileToStage> items;
  items.reserve(static_cast<std::size_t>(filesToStage.size()));
  qint64 totalBytes = 0;
  QMap<QString, StagingEntry> baseline;
  for (auto it = filesToStage.constBegin(); it != filesToStage.constEnd(); ++it) {
    if (!it->staged) {
      baseline[it->key] = {it->size, 0, it->sourcePath, 0, false, it->stock};
      continue;
    }
    items.push_back(*it);
    totalBytes += it->size;
  }
  QApplication::restoreOverrideCursor();
  // Largest files first across worker threads to avoid long-tail stragglers
  std::sort(items.begin(), items.end(), [](const FileToStage& a, const FileToStage& b) {
    return a.size > b.size;
  });

  const QStorageInfo storage(stagingDir);
  constexpr qint64 kMargin = 256LL * 1024 * 1024;
  if (storage.isValid() && storage.bytesAvailable() > 0 &&
      storage.bytesAvailable() < totalBytes + kMargin) {
    const qint64 needMB  = (totalBytes + kMargin) / (1024 * 1024);
    const qint64 availMB = storage.bytesAvailable() / (1024 * 1024);
    QMessageBox::warning(
        parent, QObject::tr("Not enough disk space"),
        QObject::tr("Preparing the temporary copy of the game folder needs about %1 MB, "
                    "but only %2 MB are free on %3.")
            .arg(needMB)
            .arg(availMB)
            .arg(storage.rootPath()));
    return {};
  }

  // ---- Step 3: Copy baseline into staging folder (parallel Win32 CopyFileW) ----------
  if (!items.empty()) {
    // Pre-create all unique directories once instead of per-file mkpath
    QSet<QString> dirs;
    for (const auto& item : items) {
      dirs.insert(QFileInfo(stagingDir + "/" + item.rel).absolutePath());
    }
    for (const QString& d : dirs) {
      QDir().mkpath(d);
    }

    std::vector<StagingEntry> results(items.size());
    std::atomic<std::size_t> nextIdx{0};
    std::atomic<std::size_t> filesDone{0};
    std::atomic<qint64> bytesDone{0};
    std::atomic<bool> cancelled{false};
    std::atomic<int> activeWorkers{0};
    std::mutex errMutex;
    QString failedRel;

    const unsigned int hw = std::thread::hardware_concurrency();
    const std::size_t workerCount =
        std::min(items.size(),
                 static_cast<std::size_t>(std::clamp(hw ? hw : 8u, 4u, 12u)));
    activeWorkers.store(static_cast<int>(workerCount));

    std::vector<std::thread> pool;
    pool.reserve(workerCount);
    for (std::size_t t = 0; t < workerCount; ++t) {
      pool.emplace_back([&] {
        for (;;) {
          if (cancelled.load(std::memory_order_relaxed)) {
            break;
          }
          const std::size_t i = nextIdx.fetch_add(1, std::memory_order_relaxed);
          if (i >= items.size()) {
            break;
          }
          const auto& item        = items[i];
          const QString dst       = stagingDir + "/" + item.rel;
          const std::wstring wSrc = QDir::toNativeSeparators(item.sourcePath).toStdWString();
          const std::wstring wDst = QDir::toNativeSeparators(dst).toStdWString();
          if (!::CopyFileW(wSrc.c_str(), wDst.c_str(), FALSE)) {
            log::error("exe installer staging: CopyFileW failed for {} -> {} (err {})",
                       item.sourcePath, dst, ::GetLastError());
            {
              std::scoped_lock lk(errMutex);
              if (failedRel.isEmpty()) {
                failedRel = item.rel;
              }
            }
            cancelled.store(true, std::memory_order_relaxed);
            break;
          }
          // a read-only file could neither be replaced nor be cleaned up
          ::SetFileAttributesW(wDst.c_str(), FILE_ATTRIBUTE_NORMAL);
          const QFileInfo fi(dst);
          results[i] = {fi.size(),     fi.lastModified().toMSecsSinceEpoch(),
                        item.sourcePath, fileIdOf(dst),
                        true,          item.stock};
          bytesDone.fetch_add(item.size, std::memory_order_relaxed);
          filesDone.fetch_add(1, std::memory_order_relaxed);
        }
        activeWorkers.fetch_sub(1, std::memory_order_release);
      });
    }

    const qint64 totalMB = std::max<qint64>(1, (totalBytes + (1024 * 1024 - 1)) / (1024 * 1024));
    QProgressDialog progress(
        QObject::tr("Preparing temporary game folder for installer..."),
        QObject::tr("Cancel"), 0, 1000, parent);
    progress.setWindowTitle(QObject::tr("Install Mod from .exe Installer"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(250);
    progress.setAutoReset(false);
    progress.setAutoClose(false);

    QEventLoop loop;
    QObject::connect(&progress, &QProgressDialog::canceled, &loop, [&] {
      cancelled.store(true, std::memory_order_relaxed);
    });
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
      const qint64 copied = bytesDone.load(std::memory_order_relaxed);
      const int permille  = totalBytes > 0
                                ? static_cast<int>(std::min<qint64>(
                                      1000, (copied * 1000) / totalBytes))
                                : static_cast<int>((filesDone.load() * 1000) / items.size());
      progress.setValue(permille);
      if (totalMB >= 10) {
        progress.setLabelText(
            QObject::tr("Preparing temporary game folder... (%1 / %2 MB)")
                .arg(copied / (1024 * 1024))
                .arg(totalMB));
      }
      if (activeWorkers.load(std::memory_order_acquire) == 0) {
        tick.stop();
        loop.quit();
      }
    });
    tick.start();
    if (activeWorkers.load(std::memory_order_acquire) > 0) {
      loop.exec();
    }
    tick.stop();

    for (auto& th : pool) {
      if (th.joinable()) {
        th.join();
      }
    }
    // closing the window counts as "cancelled" for Qt: everything is copied, so it is not
    progress.disconnect();
    progress.close();

    if (!failedRel.isEmpty()) {
      QMessageBox::critical(
          parent, QObject::tr("Staging failed"),
          QObject::tr("Could not copy \"%1\" into the temporary folder.")
              .arg(failedRel));
      return {};
    }
    if (filesDone.load() != items.size()) {
      log::info("exe installer: cancelled while copying");
      return {};
    }

    for (std::size_t i = 0; i < items.size(); ++i) {
      baseline[items[i].key] = std::move(results[i]);
    }
  }

  // ---- Step 4: Launch installer and wait for completion ------------------------------
  const QString nativeStage = QDir::toNativeSeparators(stagingDir);
  if (auto* cb = QApplication::clipboard()) {
    cb->setText(nativeStage);
  }
  const QString installerArgs = detectExeInstallerArgs(exePath, nativeStage);

  const std::wstring wExe  = QDir::toNativeSeparators(exePath).toStdWString();
  const std::wstring wDir  = QDir::toNativeSeparators(exeInfo.absolutePath()).toStdWString();
  const std::wstring wArgs = installerArgs.toStdWString();

  SHELLEXECUTEINFOW sei{};
  sei.cbSize       = sizeof(sei);
  sei.fMask        = SEE_MASK_NOCLOSEPROCESS;
  sei.hwnd         = parent ? reinterpret_cast<HWND>(parent->winId()) : nullptr;
  sei.lpVerb       = nullptr;
  const ShortcutGuard shortcuts(
      {QStandardPaths::writableLocation(QStandardPaths::DesktopLocation),
       QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)});
  ON_BLOCK_EXIT([&] {
    if (const int n = shortcuts.restore(QFileInfo(stagingDir).fileName()); n > 0) {
      log::info("exe installer: removed {} shortcut(s) into the temporary folder", n);
    }
  });
  // the installer's window has to come to the front, not behind this one
  ::AllowSetForegroundWindow(ASFW_ANY);
  log::info("exe installer: starting {} {}", exePath, installerArgs);
  sei.lpFile       = wExe.c_str();
  sei.lpParameters = wArgs.empty() ? nullptr : wArgs.c_str();
  sei.lpDirectory  = wDir.c_str();
  sei.nShow        = SW_SHOWNORMAL;

  if (!::ShellExecuteExW(&sei)) {
    const DWORD err = ::GetLastError();
    log::warn("exe installer: could not be started, error {}", err);
    if (err != ERROR_CANCELLED) {
      QMessageBox::warning(
          parent, QObject::tr("Could not start installer"),
          QObject::tr("Windows could not start \"%1\": %2")
              .arg(exeInfo.fileName(),
                   QString::fromStdWString(formatSystemMessage(err))));
    }
    return {};
  }

  HANDLE hProc = sei.hProcess;
  ON_BLOCK_EXIT([&] {
    if (hProc != nullptr) {
      ::CloseHandle(hProc);
    }
  });

  StagingDiff diff;
  {
    QDialog waitDlg(parent);
    waitDlg.setWindowTitle(QObject::tr("Running Mod Installer"));
    waitDlg.setWindowFlags(waitDlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    waitDlg.setMinimumWidth(520);

    auto* layout = new QVBoxLayout(&waitDlg);
    const QString msg =
        installerArgs.isEmpty()
            ? QObject::tr("Point the installer at this temporary game folder "
                          "(already copied to your clipboard). Your real game folder "
                          "will not be modified:")
            : QObject::tr("The installer was started with this temporary game folder "
                          "pre-filled (and copied to your clipboard). Verify it uses "
                          "this path rather than your real game folder:");
    auto* msgLabel = new QLabel(msg, &waitDlg);
    msgLabel->setWordWrap(true);
    layout->addWidget(msgLabel);

    auto* pathRow  = new QHBoxLayout();
    auto* pathEdit = new QLineEdit(nativeStage, &waitDlg);
    pathEdit->setReadOnly(true);
    auto* copyBtn = new QPushButton(QObject::tr("Copy Path"), &waitDlg);
    auto* openBtn = new QPushButton(QObject::tr("Open Folder"), &waitDlg);
    pathRow->addWidget(pathEdit, 1);
    pathRow->addWidget(copyBtn);
    pathRow->addWidget(openBtn);
    layout->addLayout(pathRow);

    QObject::connect(copyBtn, &QPushButton::clicked, &waitDlg, [nativeStage] {
      if (auto* cb = QApplication::clipboard()) {
        cb->setText(nativeStage);
      }
    });
    QObject::connect(openBtn, &QPushButton::clicked, &waitDlg, [stagingDir] {
      QDesktopServices::openUrl(QUrl::fromLocalFile(stagingDir));
    });

    auto* statusLabel = new QLabel(
        QObject::tr("The installer is running, it can take a moment to open. Click "
                    "\"Finish & Create Mod\" here when it is done.<br><br>If its last page "
                    "offers to start the game, untick that."),
        &waitDlg);
    statusLabel->setWordWrap(true);
    layout->addWidget(statusLabel);

    auto* buttons   = new QDialogButtonBox(QDialogButtonBox::Cancel, &waitDlg);
    auto* finishBtn = buttons->addButton(QObject::tr("Finish && Create Mod"),
                                         QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);

    bool procFinished = (hProc == nullptr);
    QTimer poll(&waitDlg);
    poll.setInterval(500);
    QObject::connect(&poll, &QTimer::timeout, &waitDlg, [&] {
      if (!procFinished && hProc != nullptr &&
          ::WaitForSingleObject(hProc, 0) == WAIT_OBJECT_0) {
        procFinished = true;
        statusLabel->setText(QObject::tr(
            "Installer closed. Click \"Finish & Create Mod\" to import the new and "
            "changed files into \"%1\".")
                                 .arg(modName.toHtmlEscaped()));
        finishBtn->setDefault(true);
        finishBtn->setFocus();
      }
    });
    poll.start();

    QObject::connect(buttons, &QDialogButtonBox::rejected, &waitDlg, &QDialog::reject);
    QObject::connect(finishBtn, &QPushButton::clicked, &waitDlg, [&] {
      // Inno Setup and NSIS: anything but 0 means cancelled or failed
      DWORD code = 0;
      if (!installerArgs.isEmpty() && hProc != nullptr &&
          ::GetExitCodeProcess(hProc, &code) && code != STILL_ACTIVE && code != 0) {
        log::warn("exe installer: ended with code {}", code);
        QMessageBox::warning(
            &waitDlg, QObject::tr("Not installed"),
            QObject::tr("The installer was cancelled or could not finish, so no mod is "
                        "created.\n\nIf it said that game files are missing, try again "
                        "with \"Fast\" unticked."));
        waitDlg.reject();
        return;
      }
      if (const QStringList running = programsRunningIn(stagingDir); !running.isEmpty()) {
        QMessageBox::warning(
            &waitDlg, QObject::tr("Close the program first"),
            QObject::tr("%1 is still running from the temporary folder. Close it, then "
                        "click \"Finish & Create Mod\" again.")
                .arg(running.join(", ")));
        return;
      }
      if (!procFinished && hProc != nullptr &&
          ::WaitForSingleObject(hProc, 0) != WAIT_OBJECT_0) {
        if (QMessageBox::question(
                &waitDlg, QObject::tr("Installer still running"),
                QObject::tr("The installer appears to still be running.\n\n"
                            "Capture the installed files now anyway?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) !=
            QMessageBox::Yes) {
          return;
        }
      }
      QApplication::setOverrideCursor(Qt::WaitCursor);
      StagingDiff found = diffStagingDirectory(stagingDir, baseline);
      found.added.removeAll(QStringLiteral(".active"));
      found.modified.removeAll(QStringLiteral(".active"));
      QApplication::restoreOverrideCursor();

      if (found.empty()) {
        QMessageBox::warning(
            &waitDlg, QObject::tr("No installed files found"),
            QObject::tr("No new or changed files were found in the temporary folder.\n\n"
                        "Make sure you selected the temporary folder shown above as the "
                        "destination inside the installer (use \"Copy Path\" if needed), "
                        "or wait until extraction finishes."));
        return;
      }
      diff = std::move(found);
      waitDlg.accept();
    });

    if (waitDlg.exec() != QDialog::Accepted) {
      return {};
    }
  }

  // ---- Step 5: Handle existing mod name (Merge / Replace / Rename) -------------------
  QString targetDir = QDir::fromNativeSeparators(modsDir + "/" + modName);
  KeptSettings kept;
  bool mergedOrReplaced = false;
  bool replaced         = false;
  QByteArray preservedMeta;

  while (QDir(targetDir).exists()) {
    Settings& settings(Settings::instance());
    QueryOverwriteDialog overwriteDialog(parent, settings.keepBackupOnInstall()
                                                     ? QueryOverwriteDialog::BACKUP_YES
                                                     : QueryOverwriteDialog::BACKUP_NO);
    if (!overwriteDialog.exec()) {
      return {};
    }
    settings.setKeepBackupOnInstall(overwriteDialog.backup());
    if (overwriteDialog.backup()) {
      const QString backupDir = generateBackupName(targetDir);
      if (!copyDir(targetDir, backupDir, false)) {
        QMessageBox::critical(parent, QObject::tr("Backup failed"),
                              QObject::tr("Failed to create backup of existing mod."));
        return {};
      }
    }
    if (overwriteDialog.action() == QueryOverwriteDialog::ACT_RENAME) {
      bool ok = false;
      QString renamed =
          QInputDialog::getText(parent, QObject::tr("Mod Name"), QObject::tr("Name:"),
                                QLineEdit::Normal, modName, &ok);
      if (ok && fixDirectoryName(renamed) && !renamed.isEmpty()) {
        modName   = renamed;
        targetDir = QDir::fromNativeSeparators(modsDir + "/" + modName);
      }
    } else if (overwriteDialog.action() == QueryOverwriteDialog::ACT_REPLACE) {
      QFile metaF(targetDir + "/meta.ini");
      if (metaF.open(QIODevice::ReadOnly)) {
        preservedMeta = metaF.readAll();
        metaF.close();
      }
      kept             = keepSettings(targetDir);
      mergedOrReplaced = true;
      replaced         = true;
      shellDelete(QStringList(targetDir));
      if (!QDir().mkpath(targetDir)) {
        Sleep(100);
        QDir().mkpath(targetDir);
      }
      if (!preservedMeta.isEmpty()) {
        QFile outMeta(targetDir + "/meta.ini");
        if (outMeta.open(QIODevice::WriteOnly)) {
          outMeta.write(preservedMeta);
          outMeta.close();
        }
      }
      break;
    } else if (overwriteDialog.action() == QueryOverwriteDialog::ACT_MERGE) {
      kept             = keepSettings(targetDir);
      mergedOrReplaced = true;
      break;
    } else {
      return {};
    }
  }

  if (!QDir().mkpath(targetDir)) {
    QMessageBox::critical(
        parent, QObject::tr("Could not create mod folder"),
        QObject::tr("Failed to create:\n%1").arg(QDir::toNativeSeparators(targetDir)));
    return {};
  }

  // ---- Step 6: Move captured files into the mod folder -------------------------------
  QApplication::setOverrideCursor(Qt::WaitCursor);
  QStringList allCaptured = diff.added;
  allCaptured.append(diff.modified);
  QSet<QString> targetDirs;
  for (const QString& rel : allCaptured) {
    if (staysInside(rel)) {
      targetDirs.insert(QFileInfo(targetDir + "/" + rel).absolutePath());
    }
  }
  for (const QString& d : targetDirs) {
    QDir().mkpath(d);
  }
  int failedMoves = 0;
  for (const QString& rel : allCaptured) {
    if (!staysInside(rel)) {
      log::error("exe installer: refusing path outside mod: {}", rel);
      continue;
    }
    if (!moveFileInto(stagingDir + "/" + rel, targetDir + "/" + rel)) {
      log::error("exe installer: failed to move {} into {}", rel, targetDir);
      ++failedMoves;
    }
  }

  {
    QSettings meta(targetDir + "/meta.ini", QSettings::IniFormat);
    if (!meta.contains("gameName")) {
      meta.setValue("gameName", game->gameShortName());
    }
    // what Nexus said about the download, if it came from there
    const QString downloadInfo = exeInfo.absoluteFilePath() + ".meta";
    const bool known           = QFileInfo::exists(downloadInfo);
    const QSettings download(downloadInfo, QSettings::IniFormat);
    int modId = known ? download.value("modID").toInt() : 0;
    if (modId == 0) {
      modId = parseExeDownload(exeInfo.fileName()).modId;
    }
    if (modId != 0 || !meta.contains("modid")) {
      meta.setValue("modid", modId);
    }
    meta.setValue("installationFile", exeInfo.absoluteFilePath());

    // the version of the mod that was here before says nothing about this one
    const QString before = meta.value("version").toString();
    meta.setValue("version", "");
    finishInstall(targetDir, kept, meta);
    if (meta.value("version").toString().isEmpty()) {
      const QString v = known ? download.value("version").toString() : QString();
      meta.setValue("version", v.isEmpty() && !replaced ? before : v);
    }
  }

  QApplication::restoreOverrideCursor();
  log::info("exe installer: {} has {} new and {} changed files", modName,
            diff.added.size(), diff.modified.size());

  // ---- Step 7: Refresh MO2 & notify --------------------------------------------------
  QObject::connect(
      &core, &OrganizerCore::directoryStructureReady, &core,
      [&core, modName] {
        const unsigned int idx = ModInfo::getIndex(modName);
        if (idx != UINT_MAX) {
          if (auto info = ModInfo::getByIndex(idx)) {
            core.modList()->notifyModInstalled(info.get());
          }
        }
      },
      Qt::SingleShotConnection);

  core.refresh();

  const unsigned int idx = ModInfo::getIndex(modName);
  if (idx != UINT_MAX && priority != -1 && !mergedOrReplaced) {
    core.modList()->changeModPriority(idx, priority);
  }

  QString summary =
      QObject::tr("Installed \"%1\" (%2 new file(s), %3 modified file(s)).\n\n"
                  "Your real game folder was not modified.")
          .arg(modName)
          .arg(diff.added.size())
          .arg(diff.modified.size());
  if (failedMoves > 0) {
    summary += "\n\n" +
               QObject::tr("Warning: %1 file(s) could not be moved (see log).")
                   .arg(failedMoves);
  }
  QMessageBox::information(parent, QObject::tr("Mod Installed"), summary);
  return modName;
}

}  // namespace vtmb
