// SPDX-License-Identifier: GPL-3.0-or-later
// Okno "Znajdź pliki" (TFileFindDialog, FileFind.dfm): niemodalne, wyszukiwanie zdalne
// w wątku roboczym (RemoteFileSystem::findFiles), wyniki dopisywane na bieżąco.
#pragma once

#include "backend.h"

#include <QDialog>
#include <QPointer>
#include <functional>

class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QAction;
class RemoteFileSystem;

class FileFindDialog : public QDialog
{
  Q_OBJECT
public:
  FileFindDialog(QWidget * parent, RemoteFileSystem * fs);
  // Init: nowa sesja czyści wyniki; katalog = bieżący katalog panelu zdalnego
  void init(RemoteFileSystem * fs, const QString & directory);

  std::function<void(const QString & path)> OnFocusFile;
  std::function<void(const QStringList & paths)> OnDownloadFiles;
  std::function<void(const QStringList & paths)> OnEditFiles;

protected:
  void closeEvent(QCloseEvent * e) override;
  void reject() override;

private:
  enum State { Init, Finding, Aborting, Aborted, Done };
  bool finding() const { return FState == Finding || FState == Aborting; }
  void startStop();
  void start();
  void stop();
  void onFindingIn(int id, const QString & dir);
  void onFound(int id, const QString & dir, const QVector<RemoteEntry> & entries);
  void onFinished(int id, const QString & error, bool canceled);
  void updateControls();
  QStringList selectedPaths(bool filesOnly = false) const;
  void focusFile();
  void deleteFiles();
  void copyResults();
  void editMask();

  QPointer<RemoteFileSystem> FFs;
  QString FSessionName;
  State FState = Init;
  int FId = 0;
  int FDeleteId = 0;
  QStringList FDeleting;
  QString FDirectory;
  QString FFindingIn;
  QString FFocusPath;
  bool FClosePending = false;
  QTreeWidget * FView;
  QLabel * FStatus;
  QAction * FFocusAction, * FDeleteAction, * FDownloadAction, * FEditAction, * FCopyAction, * FSelectAllAction;
};
