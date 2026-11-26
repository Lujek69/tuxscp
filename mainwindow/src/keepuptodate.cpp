// SPDX-License-Identifier: GPL-3.0-or-later
#include "keepuptodate.h"
#include "dfmform.h"
#include "sessiondata.h"
#include "msgdlg.h"
#include "copyparamsframe.h"
#include "config.h"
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
  // Ostatnie ustawienia (SynchronizeParams/SynchronizeOptions, wspólne z TSynchronizeDialog)
  const int sp = config().SynchronizeParams, so = config().SynchronizeOptions;
  c<QCheckBox>("SynchronizeDeleteCheck")->setChecked(sp & 0x01);
  c<QCheckBox>("SynchronizeExistingOnlyCheck")->setChecked(sp & 0x04);
  c<QCheckBox>("SynchronizeSelectedOnlyCheck")->setChecked(!selected.isEmpty() && (sp & 0x08));
  c<QCheckBox>("SynchronizeSelectedOnlyCheck")->setEnabled(!selected.isEmpty());
  c<QCheckBox>("SynchronizeRecursiveCheck")->setChecked(so & 0x01);
  auto * first = c<QCheckBox>("SynchronizeSynchronizeCheck");   // szare = zapytaj przy starcie
  first->setTristate(true);
  first->setCheckState((so & 0x04) ? Qt::PartiallyChecked : (so & 0x02) ? Qt::Checked : Qt::Unchecked);
  c<QCheckBox>("ContinueOnErrorCheck")->setChecked(so & 0x08);
  c<QCheckBox>("SaveSettingsCheck")->setChecked(false);
  c<QWidget>("HelpButton")->setEnabled(false);
  // Ustawienia transferu: bieżący preset, zmiana w oknie TCopyParamCustomDialog
  FCopyParam = config().currentCopyParam();
  FCopyParamAttrs = fs ? copyParamAttrs(true, fs->session().Protocol) : 0;
  updateCopyParamLabel();
  auto openCopyParams = [this] {
    CopyParamCustomDialog d(this, FCopyParam, FCopyParamAttrs);
    if (d.exec() == QDialog::Accepted)
    {
      FCopyParam = d.params();
      updateCopyParamLabel();
    }
  };
  connect(c<QPushButton>("TransferSettingsButton"), &QPushButton::clicked, this, openCopyParams);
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

void KeepUpToDateDialog::updateCopyParamLabel()
{
  const QString info = FCopyParam.infoStr("; ", FCopyParamAttrs);
  c<QLabel>("CopyParamLabel")->setText(info.isEmpty() ? tr("Default transfer settings") : info);
  c<QLabel>("CopyParamLabel")->setWordWrap(true);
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
  // "Synchronizuj przy starcie" w stanie szarym: pytanie SYNCHRONISE_BEFORE_KEEPUPTODATE2
  auto * first = c<QCheckBox>("SynchronizeSynchronizeCheck");
  bool synchronizeFirst = first->checkState() == Qt::Checked;
  if (first->checkState() == Qt::PartiallyChecked)
  {
    bool never = false;
    MessageDlg::Params mp;
    mp.NeverAskAgainCheck = true;
    mp.NeverAskAgain = &never;
    // SYNCHRONISE_BEFORE_KEEPUPTODATE2: pierwsze zdanie jako nagłówek
    const QString text = tr("Do you want to perform full synchronisation of the remote directory first?\n \nFunction 'Keep "
                            "remote directory up to date' works correctly only, if the remote directory is synchronised "
                            "with the local one before it starts.\n").trimmed();
    const unsigned a = MessageDlg::show(this, MessageDlg::mainInstruction(text.section('\n', 0, 0)) + "\n" + text.section('\n', 1),
                                        MessageDlg::Confirmation, MessageDlg::Yes | MessageDlg::No | MessageDlg::Cancel, mp);
    if (a == MessageDlg::Cancel)
      return;
    synchronizeFirst = a == MessageDlg::Yes;
    if (never)
      first->setCheckState(Qt::Checked);
  }
  // "Użyj tych samych opcji następnym razem" (SynchronizeParams/SynchronizeOptions)
  const bool deleteFiles = c<QCheckBox>("SynchronizeDeleteCheck")->isChecked();
  const bool existingOnly = c<QCheckBox>("SynchronizeExistingOnlyCheck")->isChecked();
  const bool selectedOnly = c<QCheckBox>("SynchronizeSelectedOnlyCheck")->isChecked();
  FContinueOnError = c<QCheckBox>("ContinueOnErrorCheck")->isChecked();
  Configuration & cfg = config();
  if (c<QCheckBox>("SaveSettingsCheck")->isChecked())
  {
    cfg.SynchronizeParams = (cfg.SynchronizeParams & ~(0x01 | 0x04 | 0x08)) | (deleteFiles ? 0x01 : 0) |
                            (existingOnly ? 0x04 : 0) | (selectedOnly ? 0x08 : 0);
    cfg.SynchronizeOptions = (c<QCheckBox>("SynchronizeRecursiveCheck")->isChecked() ? 0x01 : 0) |
                             (first->checkState() == Qt::Checked ? 0x02 : 0) |
                             (first->checkState() == Qt::PartiallyChecked ? 0x04 : 0) | (FContinueOnError ? 0x08 : 0);
    cfg.save();
  }
  else if ((cfg.SynchronizeOptions & 0x04) && first->checkState() == Qt::Checked)
  {
    cfg.SynchronizeOptions = (cfg.SynchronizeOptions & ~0x04) | 0x02;   // "Nie pytaj więcej"
    cfg.save();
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
  if (synchronizeFirst)   // "Synchronize on start": pełna synchronizacja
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

// Błąd synchronizacji: z "Kontynuuj mimo błędów" tylko w dzienniku (FeedSynchronizeError),
// bez – komunikat i zatrzymanie obserwacji
void KeepUpToDateDialog::failed(const QString & error)
{
  log(Error, error.section('\n', 0, 0));
  if (FContinueOnError)
  {
    executeNext();
    return;
  }
  stop();
  MessageDlg::operationError(this, error);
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
      FBusy = false;
      failed(error);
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
    const int qid = FQueue->addSynchronization(todo, false, localDir, remoteDir, &FCopyParam);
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
      emit remoteChanged();
      FBusy = false;
      if (!err.isEmpty() && !canceled)
        failed(err);
      else
        executeNext();
    });
  });
}
