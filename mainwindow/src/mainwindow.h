// SPDX-License-Identifier: GPL-3.0-or-later
// Okno główne w układzie Commander (ScpCommander.dfm + CustomScpExplorer.dfm).
#pragma once

#include "sessiondata.h"

#include <QDateTime>
#include <QUrl>
#include <QMainWindow>

class FilePanel;
class LocalFileSystem;
class SftpFileSystem;
class TransferQueue;
class QTimer;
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
  void showLogin();
  void openSession(const SessionData & data);
  void closeSession();
  void debugCopy(const QString & remoteName);   // dla zrzutów ekranu / testów

signals:
  void sessionOpened();

private:
  void buildMenu();
  void buildToolbars();
  QWidget * buildQueue(QWidget * parent);
  void buildStatusBar();
  void connectActions();
  void setActivePanel(FilePanel * panel);
  void updateTitle();
  void copyFiles(FilePanel * source, bool move = false);
  void transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move);
  QList<QUrl> downloadForDrag(const QStringList & remotePaths);
  void rebuildQueueView();
  void updateQueueRow(int id);

  UiDef * FUi;
  FilePanel * FLocal = nullptr;
  FilePanel * FRemote = nullptr;
  FilePanel * FActive = nullptr;
  QSplitter * FSplitter = nullptr;
  QTabBar * FTabs = nullptr;
  QWidget * FQueuePanel = nullptr;
  QTreeWidget * FQueueView = nullptr;
  LocalFileSystem * FLocalFs = nullptr;
  LocalFileSystem * FOtherLocalFs = nullptr;
  SftpFileSystem * FSftp = nullptr;
  TransferQueue * FQueue = nullptr;
  QLabel * FProtocolLabel = nullptr;
  QLabel * FLockLabel = nullptr;
  QLabel * FTimeLabel = nullptr;
  QTimer * FSessionTimer = nullptr;
  QDateTime FSessionStart;
};
