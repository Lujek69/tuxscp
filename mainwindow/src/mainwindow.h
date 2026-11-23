// SPDX-License-Identifier: GPL-3.0-or-later
// Okno główne w układzie Commander (ScpCommander.dfm + CustomScpExplorer.dfm).
#pragma once

#include <QMainWindow>

class FilePanel;
class QLabel;
class QSplitter;
class QTabBar;
class QTreeWidget;
class UiDef;

inline const char * AppName = "LinuxSCP";  // nazwa robocza – nie "WinSCP" (znak towarowy)

class MainWindow : public QMainWindow
{
  Q_OBJECT
public:
  explicit MainWindow(UiDef * ui, QWidget * parent = nullptr);

  void setQueueVisible(bool visible);
  void fillDemoQueue();

private:
  void buildMenu();
  void buildToolbars();
  QWidget * buildQueue(QWidget * parent);
  void buildStatusBar();
  void connectActions();
  void setActivePanel(FilePanel * panel);
  void updateTitle();

  UiDef * FUi;
  FilePanel * FLocal = nullptr;
  FilePanel * FRemote = nullptr;
  FilePanel * FActive = nullptr;
  QSplitter * FSplitter = nullptr;
  QTabBar * FTabs = nullptr;
  QWidget * FQueuePanel = nullptr;
  QTreeWidget * FQueueView = nullptr;
};
