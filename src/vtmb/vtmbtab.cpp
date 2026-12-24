#include "vtmbtab.h"
#include "vtmbgame.h"

#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <uibase/utility.h>

namespace vtmb
{

namespace
{
  enum Column
  {
    ColName,
    ColVersion,
    ColFrom,
    ColNote,
    ColCount
  };

  constexpr int FolderRole = Qt::UserRole, ModRole = Qt::UserRole + 1;
}  // namespace

void OrderTree::dropEvent(QDropEvent* e)
{
  QTreeWidget::dropEvent(e);
  if (e->isAccepted()) {
    // the tree removes the old line only after this function
    QTimer::singleShot(0, this, &OrderTree::orderChanged);
  }
}

Tab::Tab(Game* game, QWidget* parent) : QWidget(parent), m_game(game)
{
  setObjectName("blseTab");

  m_status   = new QLabel(this);
  auto* logs = new QPushButton(tr("Logs"), this);
  auto* menu = new QMenu(logs);
  for (const QString& f :
       {BlseDir + "/blse.log", BlseDir + "/blse_server.log",
        LoaderDir + "/memory_expansion.log", LoaderDir + "/memory_expansion_server.log",
        QString("Loader.log")}) {
    auto* a = menu->addAction(QFileInfo(f).fileName(), this, [this, f] {
      openFile(f);
    });
    connect(menu, &QMenu::aboutToShow, a, [this, a, f] {
      a->setEnabled(QFileInfo::exists(m_game->gameDirectory().filePath(f)));
    });
  }
  menu->addSeparator();
  menu->addAction(tr("Folder with crash reports"), this, [this] {
    openFile(BlseDir);
  });
  logs->setMenu(menu);

  auto* file = new QPushButton(tr("loadorder.txt"), this);
  file->setToolTip(tr("Opens BLSE's order file. Changes you save there show up here."));
  connect(file, &QPushButton::clicked, this, [this] {
    openFile(LoadOrderPath);
  });

  m_adopt = new QPushButton(this);
  connect(m_adopt, &QPushButton::clicked, this, &Tab::adopt);

  auto* top = new QHBoxLayout;
  top->addWidget(m_status, 1);
  top->addWidget(file);
  top->addWidget(logs);

  m_order = new OrderTree(this);
  m_order->setObjectName("blseOrder");
  m_order->setHeaderLabels({tr("BLSE mod"), tr("Version"), tr("From"), tr("Note")});
  m_order->setRootIsDecorated(false);
  m_order->setAlternatingRowColors(true);
  m_order->setUniformRowHeights(true);
  m_order->setSelectionMode(QAbstractItemView::ExtendedSelection);
  m_order->setDragDropMode(QAbstractItemView::InternalMove);
  m_order->setToolTip(
      tr("The order BLSE loads mod folders in. When two mods bring the same game file, the "
         "lower one wins. Drag a line to move it; the mod list on the left follows."));
  m_order->header()->setStretchLastSection(true);
  connect(m_order, &OrderTree::orderChanged, this, &Tab::save);
  connect(m_order, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem*, int column) {
    if (!m_filling && column == ColName) {
      // not while the tree is still working on the click
      QTimer::singleShot(0, this, &Tab::save);
    }
  });
  connect(m_order, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i, int) {
    const QString mod = i->data(ColName, ModRole).toString();
    if (!mod.isEmpty()) {
      emit modActivated(mod);
    }
  });

  m_loader = new QTreeWidget(this);
  m_loader->setObjectName("blseLoader");
  m_loader->setHeaderLabels({tr("Loader plugin (.vtm)"), tr("From")});
  m_loader->setRootIsDecorated(false);
  m_loader->setAlternatingRowColors(true);
  m_loader->setUniformRowHeights(true);
  m_loader->setSelectionMode(QAbstractItemView::NoSelection);
  m_loader->setToolTip(
      tr("In this order the loader of the Unofficial Patch finds these: first those of "
         "the game folder, then those of your mods, both from A to Z. Neither this list nor "
         "loadorder.txt can change that, and the files must keep their names."));
  m_loader->header()->setStretchLastSection(true);

  auto* split = new QSplitter(Qt::Vertical, this);
  split->addWidget(m_order);
  split->addWidget(m_loader);
  split->setStretchFactor(0, 3);
  split->setStretchFactor(1, 1);
  split->setChildrenCollapsible(false);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 0);
  layout->setSpacing(4);
  layout->addLayout(top);
  layout->addWidget(m_adopt);  // a line of its own, only while there is something to take over
  layout->addWidget(split, 1);

  connect(m_game->sync(), &Sync::changed, this, &Tab::refresh);
}

void Tab::showEvent(QShowEvent* e)
{
  QWidget::showEvent(e);
  if (m_stale) {
    refresh();
  }
}

void Tab::refresh()
{
  if (!isVisible()) {
    m_stale = true;
    return;
  }
  m_stale = false;

  const QString blse = m_game->sync()->installedBlse();
  const QString v    = blse.isEmpty() ? QString() : blseVersion(blse);
  const QString patch = m_game->patchVersion();
  m_status->setText(
      (blse.isEmpty() ? tr("BLSE is not installed") : tr("BLSE %1").arg(v).trimmed()) +
      QString::fromUtf8(" \xC2\xB7 ") +
      (patch.isEmpty() ? tr("no Unofficial Patch") : tr("Unofficial Patch %1").arg(patch)));
  fillOrder();
  fillLoader();
}

void Tab::fillOrder()
{
  const int scroll = m_order->verticalScrollBar()->value();
  m_filling        = true;
  m_order->clear();

  int inGame = 0;
  for (const auto& r : m_game->sync()->rows()) {
    auto* i = new QTreeWidgetItem(m_order);
    i->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsDragEnabled |
                Qt::ItemIsUserCheckable);
    i->setText(ColName, r.manifest.name.isEmpty() ? r.folder : r.manifest.name);
    i->setText(ColVersion, r.manifest.version);
    i->setData(ColName, FolderRole, r.folder);
    i->setData(ColName, ModRole, r.mod);
    i->setCheckState(ColName, r.enabled ? Qt::Checked : Qt::Unchecked);

    QString tip = "<b>" + i->text(ColName).toHtmlEscaped() + "</b>";
    if (!r.manifest.author.isEmpty()) {
      tip += tr(" by %1").arg(r.manifest.author.toHtmlEscaped());
    }
    if (!r.manifest.description.isEmpty()) {
      tip += "<br>" + r.manifest.description.toHtmlEscaped();
    }
    tip += "<br>" + tr("Folder: %1").arg(r.folder.toHtmlEscaped());
    for (const auto& q : r.manifest.requirements) {
      tip += "<br>" + tr("Needs: %1").arg(
                          (q.folder + (q.minVersion.isEmpty() ? "" : " " + q.minVersion))
                              .toHtmlEscaped());
    }
    if (!r.manifest.requiresBlse.isEmpty()) {
      tip += "<br>" + tr("Needs: BLSE %1").arg(r.manifest.requiresBlse.toHtmlEscaped());
    }
    i->setToolTip(ColName, tip);

    if (r.path.isEmpty()) {
      i->setText(ColNote, tr("not installed"));
      i->setToolTip(ColNote, tr("BLSE keeps its place in case the mod comes back."));
    } else if (!r.mod.isEmpty()) {
      i->setText(ColFrom, r.mod);
      if (r.inGameFolder) {
        i->setText(ColNote, tr("also in the game folder"));
      }
    } else {
      i->setText(ColFrom, tr("game folder"));
      ++inGame;
    }
    if (!r.issue.text.isEmpty()) {
      i->setText(ColNote, r.issue.text);
      i->setToolTip(ColNote, "<p>" + r.issue.text.toHtmlEscaped() + "</p>");
      i->setIcon(ColNote, QIcon(r.issue.fatal ? ":/MO/gui/problem" : ":/MO/gui/warning"));
    }
    if (!r.loads()) {
      for (int c = 0; c < ColCount; ++c) {
        i->setForeground(c, palette().brush(QPalette::Disabled, QPalette::Text));
      }
    }
  }
  for (int c = 0; c < ColNote; ++c) {
    m_order->resizeColumnToContents(c);
  }
  m_order->verticalScrollBar()->setValue(scroll);
  m_filling = false;

  m_adopt->setVisible(inGame > 0);
  m_adopt->setText(tr("Take over %n mod(s) from the game folder", "", inGame));
  m_adopt->setToolTip(tr("Makes each BLSE mod in the game folder a mod of its own in the "
                         "list on the left."));
}

void Tab::fillLoader()
{
  m_loader->clear();
  for (const auto& r : m_game->sync()->loaderPlugins()) {
    new QTreeWidgetItem(m_loader, {r.file, r.mod.isEmpty() ? tr("game folder") : r.mod});
  }
  m_loader->resizeColumnToContents(0);
}

void Tab::save()
{
  std::vector<OrderEntry> order;
  for (int i = 0; i < m_order->topLevelItemCount(); ++i) {
    const auto* item = m_order->topLevelItem(i);
    order.push_back({item->data(ColName, FolderRole).toString(),
                     item->checkState(ColName) == Qt::Checked});
  }
  m_game->sync()->setOrder(order);
}

void Tab::openFile(const QString& pathInGameFolder)
{
  const QString path = m_game->gameDirectory().filePath(pathInGameFolder);
  if (!QFileInfo::exists(path)) {
    QMessageBox::information(this, tr("Not there yet"),
                             tr("%1 does not exist yet. The game or BLSE makes it.")
                                 .arg(QDir::toNativeSeparators(path)));
  } else if (QFileInfo(path).isDir()) {
    MOBase::shell::Explore(path);
  } else {
    MOBase::shell::Open(path);
  }
}

void Tab::adopt()
{
  QStringList folders, names;
  for (const auto& r : m_game->sync()->rows()) {
    if (r.inGameFolder && r.mod.isEmpty()) {
      folders.push_back(r.folder);
      names.push_back(r.manifest.name.isEmpty() ? r.folder : r.manifest.name);
    }
  }
  if (folders.isEmpty()) {
    return;
  }

  const QString backup = m_game->modsFolderBackup();
  QMessageBox box(QMessageBox::Question, tr("Take over mods"),
                  tr("Make these mods from the game folder part of the mod list?\n\n%1")
                      .arg(names.join("\n")),
                  QMessageBox::NoButton, this);
  box.setTextFormat(Qt::PlainText);
  box.setInformativeText(
      tr("Each one is copied into a mod of its own, with its settings, and keeps its place "
         "in the order. The originals are moved out of the game folder to:\n%1\n\nFrom then "
         "on, start the game from here: started on its own, it does not see these mods.")
          .arg(QDir::toNativeSeparators(backup)));
  auto* yes = box.addButton(tr("Take over"), QMessageBox::AcceptRole);
  box.addButton(QMessageBox::Cancel);
  box.exec();
  if (box.clickedButton() != yes) {
    return;
  }

  QStringList errors;
  m_game->sync()->adopt(folders, backup, errors);
  if (!errors.isEmpty()) {
    QMessageBox failed(QMessageBox::Warning, tr("Take over mods"), errors.join("\n"),
                       QMessageBox::Ok, this);
    failed.setTextFormat(Qt::PlainText);
    failed.exec();
  }
}

}  // namespace vtmb
