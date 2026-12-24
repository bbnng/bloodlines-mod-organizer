#ifndef VTMB_VTMBTAB_H
#define VTMB_VTMBTAB_H

#include <QTreeWidget>
#include <QWidget>

class QLabel;
class QPushButton;

namespace vtmb
{

class Game;

class OrderTree : public QTreeWidget
{
  Q_OBJECT;

public:
  using QTreeWidget::QTreeWidget;

signals:
  void orderChanged();

protected:
  void dropEvent(QDropEvent* e) override;
};

// The "BLSE" tab: the mod folders in BLSE's load order and the loader's .vtm plugins.
class Tab : public QWidget
{
  Q_OBJECT;

public:
  Tab(Game* game, QWidget* parent);

  void refresh();

signals:
  void modActivated(const QString& mod);  // double click on a line

protected:
  void showEvent(QShowEvent* e) override;

private:
  void fillOrder();
  void fillLoader();
  void save();
  void openFile(const QString& pathInGameFolder);
  void adopt();

  Game* m_game;
  QLabel* m_status;
  OrderTree* m_order;
  QTreeWidget* m_loader;
  QPushButton* m_adopt;
  bool m_filling = false, m_stale = true;
};

}  // namespace vtmb

#endif  // VTMB_VTMBTAB_H
