// SPDX-License-Identifier: GPL-3.0-or-later
#include "keepuptodate.h"
#include "dfmform.h"
#include "filesystem.h"
#include "remotefilesystem.h"
#include "transferqueue.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTime>
#include <QTimer>
#include <QTreeWidget>

template<class T>
T * KeepUpToDateDialog::c(const char * name) const
{
  return findChild<T *>(QString::fromLatin1(name));
}

KeepUpToDateDialog::KeepUpToDateDialog(RemoteFileSystem * fs, TransferQueue * queue, const QString & localDir,
                                       const QString & remoteDir, const QStringList & selected, QWidget * parent)
  : QDialog(parent), FFs(fs), FQueue(queue), FSelected(selected)
{
  DfmForm::build(this, ":/forms/Synchronize.json");
  setAttribute(Qt::WA_DeleteOnClose);
  c<QLabel>("Image")->setPixmap(QIcon::fromTheme("appointment-soon").pixmap(32, 32));
  c<QComboBox>("LocalDirectoryEdit")->setEditText(localDir);
  c<QComboBox>("RemoteDirectoryEdit")->setEditText(remoteDir);
  c<QLabel>("CopyParamLabel")->setText(tr("Default transfer settings"));
  c<QLabel>("CopyParamLabel")->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  c<QCheckBox>("SynchronizeRecursiveCheck")->setChecked(true);
  c<QCheckBox>("SynchronizeSynchronizeCheck")->setChecked(false);
  c<QCheckBox>("SynchronizeSelectedOnlyCheck")->setEnabled(!selected.isEmpty());
  for (const char * n : {"TransferSettingsButton", "HelpButton", "SaveSettingsCheck", "ContinueOnErrorCheck"})
  {
    c<QWidget>(n)->setEnabled(false);
    c<QWidget>(n)->setToolTip(tr("Not supported yet"));
  }
  connect(c<QPushButton>("LocalDirectoryBrowseButton"), &QPushButton::clicked, this, [this] {
    const QString d = QFileDialog::getExistingDirectory(this, QString(), c<QComboBox>("LocalDirectoryEdit")->currentText());
    if (!d.isEmpty())
      c<QComboBox>("LocalDirectoryEdit")->setEditText(d);
  });
  connect(c<QPushButton>("StartButton"), &QPushButton::clicked, this, &KeepUpToDateDialog::start);
  connect(c<QPushButton>("StopButton"), &QPushButton::clicked, this, &KeepUpToDateDialog::stop);
  connect(c<QPushButton>("CancelButton"), &QPushButton::clicked, this, &QDialog::reject);
  connect(c<QPushButton>("MinimizeButton"), &QPushButton::clicked, this, [this] {
    if (parentWidget()) parentWidget()->window()->showMinimized();
    showMinimized();
  });
  c<QPushButton>("StartButton")->setDefault(true);

  // LogView: czas | komunikat
  FLog = c<QTreeWidget>("LogView");
  FLog->setHeaderHidden(true);
  FLog->setColumnCount(2);
  FLog->header()->resizeSection(0, 70);
  FLog->header()->setStretchLastSection(true);

  FWatcher = new QFileSystemWatcher(this);
  FDelay = new QTimer(this);
  FDelay->setSingleShot(true);
  FDelay->setInterval(500);   // zbiera serię zmian (np. zapis edytora) w jedną synchronizację
  connect(FWatcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString & d) {
    FPending.insert(d);
    FDelay->start();
  });
  connect(FWatcher, &QFileSystemWatcher::fileChanged, this, [this](const QString & f) {
    FPending.insert(QFileInfo(f).path());
    FDelay->start();
  });
  connect(FDelay, &QTimer::timeout, this, &KeepUpToDateDialog::processPending);

  FBaseHeight = height() - c<QWidget>("LogPanel")->height();
  setSynchronizing(false);
}

KeepUpToDateDialog::~KeepUpToDateDialog()
{
  stop();
}

// TSynchronizeDialog::UpdateControls: Start/Zamknij <-> Stop/Minimalizuj, dziennik widoczny w trakcie
void KeepUpToDateDialog::setSynchronizing(bool on)
{
  FRunning = on;
  c<QWidget>("StartButton")->setVisible(!on);
  c<QWidget>("CancelButton")->setVisible(!on);
  c<QWidget>("StopButton")->setVisible(on);
  c<QWidget>("MinimizeButton")->setVisible(on);
  c<QWidget>("LogPanel")->setVisible(on);
  for (const char * n : {"DirectoriesGroup", "OptionsGroup"})
    c<QWidget>(n)->setEnabled(!on);
  setFixedHeight(FBaseHeight + (on ? c<QWidget>("LogPanel")->height() : 0));
  // Tytuł: SYNCHRONIZE_TITLE / SYNCHRONIZE_SYCHRONIZING
  setWindowTitle(on ? tr("Keeping remote directory up to date ...") : tr("Keep remote directory up to date"));
  (on ? c<QPushButton>("StopButton") : c<QPushButton>("StartButton"))->setFocus();
}

void KeepUpToDateDialog::log(Entry e, const QString & message)
{
  auto * item = new QTreeWidgetItem(FLog, {QTime::currentTime().toString("HH:mm:ss"), message});
  const char * icon = e == Upload ? "document-send" : e == Delete ? "edit-delete" : e == Error ? "dialog-error"
                    : e == Change ? "view-refresh" : "dialog-information";
  item->setIcon(1, QIcon::fromTheme(icon));
  while (FLog->topLevelItemCount() > 1000)   // MaxLogItems
    delete FLog->takeTopLevelItem(0);
  FLog->scrollToItem(item);
}

QString KeepUpToDateDialog::remoteFor(const QString & localDir) const
{
  const QString rel = QDir(FLocalRoot).relativeFilePath(localDir);
  return (rel == ".") ? FRemoteRoot : FileSystem::join(FRemoteRoot, rel);
}

// SYNCHRONIZE_SCAN / SYNCHRONIZE_START
void KeepUpToDateDialog::scan(const QString & dir)
{
  log(Info, tr("Scanning '%1' for subdirectories...").arg(dir));
  QStringList dirs{dir};
  if (FRecursive)
  {
    QDirIterator it(dir, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext())
      dirs << it.next();
  }
  FWatcher->addPaths(dirs);
  log(Info, tr("Watching for changes in %1 directories...").arg(FWatcher->directories().size()));
}

void KeepUpToDateDialog::start()
{
  if (!FFs || !FQueue)
    return;
  FLocalRoot = QDir::cleanPath(c<QComboBox>("LocalDirectoryEdit")->currentText().trimmed());
  FRemoteRoot = c<QComboBox>("RemoteDirectoryEdit")->currentText().trimmed();
  while (FRemoteRoot.size() > 1 && FRemoteRoot.endsWith('/'))
    FRemoteRoot.chop(1);
  if (!QFileInfo(FLocalRoot).isDir())
  {
    log(Error, tr("Error listing directory '%1'.").arg(FLocalRoot));
    return;
  }
  // Parametry jak w TSynchronizeController: tryb Zdalny, bez podglądu i bez potwierdzeń
  FParams = SyncParams();
  FParams.Mode = SyncParams::Remote;
  FParams.Delete = c<QCheckBox>("SynchronizeDeleteCheck")->isChecked();
  FParams.ExistingOnly = c<QCheckBox>("SynchronizeExistingOnlyCheck")->isChecked();
  FParams.PreviewChanges = false;
  FRecursive = c<QCheckBox>("SynchronizeRecursiveCheck")->isChecked();
  if (c<QCheckBox>("SynchronizeSelectedOnlyCheck")->isChecked())
    FParams.Selected = FSelected;
  FLog->clear();
  setSynchronizing(true);
  scan(FLocalRoot);
  if (c<QCheckBox>("SynchronizeSynchronizeCheck")->isChecked())   // "Synchronize on start": pełna synchronizacja
    FQueueDirs.append({FLocalRoot, FRecursive});
  executeNext();
}

void KeepUpToDateDialog::stop()
{
  if (!FRunning)
    return;
  if (!FWatcher->directories().isEmpty())
    FWatcher->removePaths(FWatcher->directories());
  FPending.clear();
  FQueueDirs.clear();
  FDelay->stop();
  setSynchronizing(false);
}

void KeepUpToDateDialog::reject()
{
  stop();
  QDialog::reject();
}

// Zmiany zebrane w czasie opóźnienia: SYNCHRONIZE_CHANGE i synchronizacja tylko tego katalogu
void KeepUpToDateDialog::processPending()
{
  QStringList dirs(FPending.begin(), FPending.end());
  FPending.clear();
  dirs.sort();
  for (const QString & d : std::as_const(dirs))
  {
    if (!QFileInfo(d).isDir())
      continue;   // katalog usunięty – zmianę wykryje katalog nadrzędny
    log(Change, tr("Change in '%1' detected.").arg(d));
    bool queued = false;
    for (const auto & q : std::as_const(FQueueDirs))
      queued |= (q.first == d);
    if (!queued)
      FQueueDirs.append({d, false});
    // Nowe podkatalogi też obserwujemy
    if (FRecursive)
    {
      QDirIterator it(d, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
      QStringList add;
      while (it.hasNext())
      {
        const QString sub = it.next();
        if (!FWatcher->directories().contains(sub))
          add << sub;
      }
      if (!add.isEmpty())
        FWatcher->addPaths(add);
    }
  }
  executeNext();
}

void KeepUpToDateDialog::executeNext()
{
  if (FBusy || FQueueDirs.isEmpty() || !FRunning)
    return;
  const auto [dir, recursive] = FQueueDirs.takeFirst();
  synchronizeDirectory(dir, recursive);
}

void KeepUpToDateDialog::synchronizeDirectory(const QString & localDir, bool recursive)
{
  if (!FFs || !FQueue)
    return;
  FBusy = true;
  SyncParams p = FParams;
  p.NoRecurse = !recursive;
  p.SubDirs = FRecursive;   // nowe katalogi wysyłane w całości tylko przy "Update subdirectories"
  if (localDir != FLocalRoot)
    p.Selected.clear();     // "Selected files only" dotyczy tylko katalogu głównego
  const QString remoteDir = remoteFor(localDir);
  const int id = FFs->synchronizeCollect(p, localDir, remoteDir);
  auto c = std::make_shared<QMetaObject::Connection>();
  *c = connect(FFs, &RemoteFileSystem::syncCollected, this,
               [=, this](int i, const QVector<SyncItem> & items, const QString & error, bool) {
    if (i != id) return;
    disconnect(*c);
    if (!error.isEmpty())
    {
      log(Error, error.section('\n', 0, 0));
      FBusy = false;
      executeNext();
      return;
    }
    QVector<SyncItem> todo;
    for (const SyncItem & it : items)
      if (it.Checked)
        todo << it;
    if (todo.isEmpty() || !FQueue)
    {
      FBusy = false;
      executeNext();
      return;
    }
    const int qid = FQueue->addSynchronization(todo, false, localDir, remoteDir);
    auto c2 = std::make_shared<QMetaObject::Connection>();
    *c2 = connect(FQueue, &TransferQueue::itemFinished, this,
                  [=, this](int qi, bool, const QString &, const QString & err, bool canceled, bool) {
      if (qi != qid) return;
      disconnect(*c2);
      // SYNCHRONIZE_UPLOADED / SYNCHRONIZE_DELETED (TSynchronizeController::LogOperation)
      for (const SyncItem & it : todo)
      {
        if (it.isUpload())
          log(Upload, tr("File '%1' uploaded.").arg(it.localPath()));
        else if (it.Act == SyncItem::DeleteRemote)
          log(Delete, tr("File '%1' deleted.").arg(it.remotePath()));
      }
      if (!err.isEmpty() && !canceled)
        log(Error, err.section('\n', 0, 0));
      emit remoteChanged();
      FBusy = false;
      executeNext();
    });
  });
}
