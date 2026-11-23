// SPDX-License-Identifier: GPL-3.0-or-later
// Okno główne w układzie Commander (ScpCommander.dfm + CustomScpExplorer.dfm).
#pragma once

#include "sessiondata.h"

#include <QDateTime>
#include <QHash>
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
  void showPreferences(const QString & sheet = QString());
  void applyConfiguration();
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
  // Edycja (F4): lokalnie od razu, zdalnie przez kopię w ~/.cache/LinuxSCP/edit i odsyłanie po zapisie
  void editFiles(FilePanel * panel, bool external);
  void newFile(FilePanel * panel);
  void editRemote(const QString & remotePath, bool external, bool isNew);
  void uploadEdited(const QString & localFile, const QString & remoteDir, class EditorWindow * editor);
  bool runModal(int queueItemId);   // okno postępu do końca elementu kolejki; true = sukces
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
  int FEditCounter = 0;
  class QFileSystemWatcher * FEditWatcher = nullptr;
  QHash<QString, QString> FWatchedEdits;     // plik lokalny -> katalog zdalny (edytor zewnętrzny)
  QHash<QString, QDateTime> FUploadedStamp;  // ostatnio odesłana wersja
};
