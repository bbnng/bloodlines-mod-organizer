#pragma once
#include <uibase/iplugin.h>
#include <uibase/imoinfo.h>
#include <QFile>
#include <functional>

class UiTest : public QObject, public MOBase::IPlugin
{
  Q_OBJECT
  Q_INTERFACES(MOBase::IPlugin)
  Q_PLUGIN_METADATA(IID "org.bmo.uitest")
public:
  bool init(MOBase::IOrganizer* o) override;
  QString name() const override { return "UI test"; }
  QString author() const override { return "test"; }
  QString description() const override { return "test"; }
  MOBase::VersionInfo version() const override { return {1, 0, 0}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }

private:
  void run();
  void ownSaves();  // run.ps1 -Saves
  void installers();  // run.ps1 -Exe
  void check(bool ok, const QString& what);
  void say(const QString& line);
  void wait(int ms);
  bool until(const std::function<bool()>& f, int ms = 8000);
  void shot(QWidget* w, const QString& name);
  void answer(const QString& button, const QString& shotName = {});  // the next dialog
  bool install(const QString& zip, const QString& name = {});
  QStringList order() const;  // loadorder.txt without comments
  QString text(const QString& file) const;

  MOBase::IOrganizer* m_o = nullptr;
  QMainWindow* m_window   = nullptr;
  QFile m_out;
  QString m_game, m_zips, m_results;
  int m_failed = 0, m_checks = 0;
};
