// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "filepanel.h"
#include "filesystem.h"
#include "logindialog.h"
#include "sftpfilesystem.h"
#include "copydialog.h"
#include "transferqueue.h"
#include "uidef.h"
#include "winlook.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTime>
#include <QTimer>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QStandardPaths>
#include <QMenu>
#include <QMenuBar>
#include <QProgressBar>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

MainWindow::MainWindow(UiDef * ui, QWidget * parent) : QMainWindow(parent), FUi(ui)
{
  setObjectName("ScpCommanderForm");
  // ClientWidth = 898, ClientHeight = 670
  resize(898, 670);
  setWindowIcon(QIcon::fromTheme("network-server"));

  buildMenu();
  buildToolbars();

  auto * central = new QWidget(this);
  auto * v = new QVBoxLayout(central);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);

  // SessionsPageControl: karty sesji + "New Tab"
  FTabs = new QTabBar(central);
  FTabs->setDocumentMode(true);
  FTabs->setExpanding(false);
  FTabs->setDrawBase(true);
  FTabs->setIconSize(QSize(16, 16));
  FTabs->addTab(QIcon::fromTheme("computer"), tr("Local"));
  FTabs->addTab(QIcon::fromTheme("tab-new"), tr("New Tab"));
  connect(FTabs, &QTabBar::tabBarClicked, this, [this](int i) {
    if (i == 1)
      QTimer::singleShot(0, this, [this] { FTabs->setCurrentIndex(0); showLogin(); });
  });
  FTabs->setStyleSheet(
    "QTabBar { background: #f0f0f0; }"
    "QTabBar::tab { background: #f0f0f0; border: 1px solid transparent; border-bottom: 1px solid #d9d9d9;"
    "  padding: 3px 10px; margin-right: 1px; }"
    "QTabBar::tab:selected { background: white; border-color: #d9d9d9; border-bottom-color: white; }"
    "QTabBar::tab:hover:!selected { background: #e5f3ff; }");
  v->addWidget(FTabs);

  // LocalPanel | Splitter | RemotePanel (LocalPanelWidth = 0.5)
  FSplitter = new QSplitter(Qt::Horizontal, central);
  FSplitter->setHandleWidth(5);
  FSplitter->setChildrenCollapsible(false);
  FLocal = new FilePanel(FilePanel::Local, ui, FSplitter);
  FRemote = new FilePanel(FilePanel::Remote, ui, FSplitter);
  // Bez sesji oba panele są lokalne (tryb "local-local" z WinSCP 6)
  FLocalFs = new LocalFileSystem(this);
  FOtherLocalFs = new LocalFileSystem(this);
  FLocal->setFileSystem(FLocalFs, QDir::homePath());
  FRemote->setFileSystem(FOtherLocalFs, QDir::homePath());
  FSplitter->addWidget(FLocal);
  FSplitter->addWidget(FRemote);
  FSplitter->setStretchFactor(0, 1);
  FSplitter->setStretchFactor(1, 1);
  FSplitter->setSizes({449, 449});
  v->addWidget(FSplitter, 1);
  connect(FLocal, &FilePanel::activated, this, &MainWindow::setActivePanel);
  connect(FRemote, &FilePanel::activated, this, &MainWindow::setActivePanel);
  connect(FLocal, &FilePanel::pathChanged, this, &MainWindow::updateTitle);
  for (FilePanel * p : {FLocal, FRemote})
    connect(p, &FilePanel::filesDropped, this,
            [this](FilePanel * target, int side, const QStringList & sources, const QString & dir, bool move) {
      transfer(target == FRemote, sources, dir, move && side != 2);   // z innego programu zawsze kopia
    });
  FRemote->setDragDownloader([this](const QStringList & paths) { return downloadForDrag(paths); });
  connect(FRemote, &FilePanel::pathChanged, this, &MainWindow::updateTitle);

  FQueuePanel = buildQueue(central);
  v->addWidget(FQueuePanel);
  setQueueVisible(false);  // QueueView.Show = qvHideWhenEmpty

  setCentralWidget(central);
  buildStatusBar();
  connectActions();

  // Tab przełącza panele jak w trybie Commander
  auto * tab = new QShortcut(QKeySequence(Qt::Key_Tab), this);
  connect(tab, &QShortcut::activated, this, [this] {
    (FActive == FLocal ? FRemote : FLocal)->view()->setFocus();
  });

  setActivePanel(FLocal);
  FLocal->view()->setFocus();
  // Pozostałości przeciągania z poprzednich uruchomień
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/drag").removeRecursively();
}

void MainWindow::buildMenu()
{
  // MenuToolbar (MenuBar = True)
  for (const auto & v : FUi->menubar())
  {
    const QJsonObject item = v.toObject();
    if (item.value("type").toString() != "submenu")
      continue;
    QMenu * m = menuBar()->addMenu(UiDef::cleanCaption(item.value("caption").toString()));
    FUi->fillMenu(m, item.value("items").toArray());
  }
}

void MainWindow::buildToolbars()
{
  // TopDock wg ToolbarsLayout: rząd 1 = Commands, Preferences, Transfer, Updates
  int row = -1;
  for (const auto & v : FUi->dock("TopDock"))
  {
    const QJsonObject def = v.toObject();
    if (row != -1 && def.value("row").toInt() != row)
      addToolBarBreak();
    row = def.value("row").toInt();
    QToolBar * tb = FUi->makeToolBar(def, this, [](const QJsonObject & item, QWidget * p) -> QWidget * {
      // TransferDropDown: ustawienia transferu
      auto * c = new QComboBox(p);
      c->addItems({tr("Default"), tr("Text"), tr("Binary"), tr("Automatic")});
      c->setMinimumWidth(item.value("width").toInt(150));
      c->setToolTip(tr("Transfer Settings"));
      return c;
    });
    addToolBar(Qt::TopToolBarArea, tb);
  }
}

QWidget * MainWindow::buildQueue(QWidget * parent)
{
  // QueuePanel: QueueLabel + QueueDock + QueueView3
  auto * panel = new QWidget(parent);
  panel->setObjectName("QueuePanel");
  panel->setFixedHeight(140);
  auto * v = new QVBoxLayout(panel);
  v->setContentsMargins(0, 3, 0, 0);  // QueueSplitter
  v->setSpacing(0);

  auto * label = new PathLabel(panel);
  label->setPath(tr("Queue"));
  v->addWidget(label);

  for (const auto & d : FUi->dock("QueueDock"))
  {
    QToolBar * tb = FUi->makeToolBar(d.toObject(), panel, nullptr);
    tb->setMovable(false);
    v->addWidget(tb);
  }

  FQueueView = new QTreeWidget(panel);
  FQueueView->setRootIsDecorated(false);
  FQueueView->setFrameShape(QFrame::NoFrame);
  FQueueView->setHeaderLabels({tr("Operation"), tr("Source"), tr("Destination"), tr("Transferred"),
                               tr("Time"), tr("Speed"), tr("Progress")});
  const int widths[] = {70, 170, 170, 80, 80, 80, 80};
  for (int i = 0; i < 7; ++i)
    FQueueView->header()->resizeSection(i, widths[i]);
  FQueueView->setStyleSheet(
    "QHeaderView::section { background: white; border: none; border-right: 1px solid #e5e5e5;"
    "  padding: 2px 5px; height: 21px; }");
  v->addWidget(FQueueView, 1);
  return panel;
}

void MainWindow::fillDemoQueue()
{
  auto add = [this](const QString & op, const QString & src, const QString & dst, const QString & done,
                    const QString & time, const QString & speed, int progress) {
    auto * i = new QTreeWidgetItem(FQueueView, {op, src, dst, done, time, speed, QString()});
    i->setIcon(0, QIcon::fromTheme(op == tr("Upload") ? "document-send" : "emblem-downloads"));
    auto * bar = new QProgressBar;
    bar->setRange(0, 100);
    bar->setValue(progress);
    bar->setTextVisible(true);
    bar->setFixedHeight(15);
    FQueueView->setItemWidget(i, 6, bar);
  };
  add(tr("Upload"), QDir::homePath() + "/projekt.tar.gz", "/var/backups/", "48,2 MB", "0:00:12", "4,02 MB/s", 63);
  add(tr("Download"), "/var/log/syslog.1", QDir::homePath() + "/", "0 B", "", "", 0);
}

void MainWindow::setQueueVisible(bool visible)
{
  FQueuePanel->setVisible(visible);
  if (auto * a = FUi->action("QueueToggleShowAction"))
  {
    a->setCheckable(true);
    a->setChecked(visible);
  }
}

void MainWindow::buildStatusBar()
{
  // StatusBar: komunikat | protokół | szyfrowanie | czas sesji
  QStatusBar * sb = statusBar();
  sb->setSizeGripEnabled(true);
  sb->setStyleSheet("QStatusBar::item { border: none; border-left: 1px solid #d7d7d7; }");
  auto addPanel = [sb](const QString & text, int width, const QString & tip) {
    auto * l = new QLabel(text);
    l->setAlignment(Qt::AlignCenter);
    l->setFixedWidth(width);
    l->setToolTip(tip);
    sb->addPermanentWidget(l);
    return l;
  };
  FProtocolLabel = addPanel(QString(), 70, tr("Protocol"));
  FLockLabel = addPanel(QString(), 35, tr("Encryption"));
  FTimeLabel = addPanel(QString(), 80, tr("Session time"));
  FSessionTimer = new QTimer(this);
  FSessionTimer->setInterval(1000);
  connect(FSessionTimer, &QTimer::timeout, this, [this] {
    const qint64 s = FSessionStart.secsTo(QDateTime::currentDateTime());
    FTimeLabel->setText(QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0'))
                          .arg(s % 60, 2, 10, QChar('0')));
  });
}

void MainWindow::connectActions()
{
  auto on = [this](const char * name, auto fn) {
    if (QAction * a = FUi->action(name))
      connect(a, &QAction::triggered, this, fn);
  };
  on("CloseApplicationAction2", [this] { close(); });
  on("QueueToggleShowAction", [this] { setQueueVisible(!FQueuePanel->isVisible()); });
  on("QueueShowAction", [this] { setQueueVisible(true); });
  on("QueueHideAction", [this] { setQueueVisible(false); });
  on("AboutAction", [] {});
  on("NewTabAction", [this] { showLogin(); });
  on("NewRemoteTabAction", [this] { showLogin(); });
  on("SavedSessionsAction2", [this] { showLogin(); });
  on("DisconnectSessionAction", [this] { closeSession(); });
  on("CloseTabAction", [this] { closeSession(); });
  for (const char * a : {"LocalCopyAction", "LocalCopyNonQueueAction", "LocalCopyQueueAction"})
    on(a, [this] { copyFiles(FLocal); });
  for (const char * a : {"RemoteCopyAction", "RemoteCopyNonQueueAction", "RemoteCopyQueueAction"})
    on(a, [this] { copyFiles(FRemote); });
  on("LocalMoveAction", [this] { copyFiles(FLocal, true); });
  on("RemoteMoveAction", [this] { copyFiles(FRemote, true); });
  auto * f6 = new QShortcut(QKeySequence(Qt::Key_F6), this);
  connect(f6, &QShortcut::activated, this, [this] { copyFiles(FActive, true); });
  // Operacje: Local*/Remote* działają na swoim panelu, Current* na aktywnym
  struct Op { const char * local; const char * remote; const char * current; void (FilePanel::*fn)(); };
  const Op ops[] = {
    {"LocalDeleteAction2", "RemoteDeleteAction2", "CurrentDeleteAction", &FilePanel::deleteSelected},
    {"LocalRenameAction2", "RemoteRenameAction2", "CurrentRenameAction", &FilePanel::renameCurrent},
    {"LocalCreateDirAction3", "RemoteCreateDirAction3", "CurrentCreateDirAction", &FilePanel::createDirectory},
    {"LocalPropertiesAction2", "RemotePropertiesAction2", "CurrentPropertiesAction", &FilePanel::showProperties},
  };
  for (const Op & o : ops)
  {
    on(o.local, [this, fn = o.fn] { (FLocal->*fn)(); });
    on(o.remote, [this, fn = o.fn] { (FRemote->*fn)(); });
    on(o.current, [this, fn = o.fn] { if (FActive) (FActive->*fn)(); });
  }
  on("NewDirAction", [this] { if (FActive) FActive->createDirectory(); });
  // Skróty trybu Commander (TNonVisualDataModule::CommanderShortcuts) – na akcjach Current*,
  // żeby nie dublować ich z Local*/Remote* (dwa takie same skróty Qt uznałby za niejednoznaczne)
  auto keys = [this](const char * name, std::initializer_list<QKeySequence> k) {
    if (QAction * a = FUi->action(name)) a->setShortcuts(QList<QKeySequence>(k));
  };
  keys("CurrentRenameAction", {Qt::Key_F2});
  keys("CurrentCreateDirAction", {Qt::Key_F7});
  keys("CurrentDeleteAction", {Qt::Key_F8, Qt::Key_Delete});
  keys("CurrentPropertiesAction", {Qt::Key_F9});
  keys("CloseApplicationAction2", {Qt::Key_F10});
  keys("NewTabAction", {QKeySequence(Qt::CTRL | Qt::Key_T)});

  // Commander: F5 = kopiuj z aktywnego panelu do drugiego
  auto * f5 = new QShortcut(QKeySequence(Qt::Key_F5), this);
  connect(f5, &QShortcut::activated, this, [this] { copyFiles(FActive); });
  // Akcje globalne (nie Local*/Remote*) dodajemy do okna, by działały ich skróty
  for (auto it = FUi->actions().begin(); it != FUi->actions().end(); ++it)
    if (!it.key().startsWith("Local") && !it.key().startsWith("Remote"))
      addAction(it.value());
}

void MainWindow::setActivePanel(FilePanel * panel)
{
  FActive = panel;
  FLocal->setActive(panel == FLocal);
  FRemote->setActive(panel == FRemote);
  updateTitle();
}

void MainWindow::updateTitle()
{
  // WinSCP: "<katalog> - <sesja> - WinSCP"
  if (!FActive)
    return;
  const QString path = FActive->model()->path();
  QString dir = path.mid(path.lastIndexOf('/') + 1);
  if (dir.isEmpty())
    dir = "/";
  setWindowTitle(FSftp ? QString("%1 - %2 - %3").arg(dir, FSftp->session().sessionName(), AppName)
                       : QString("%1 - %2").arg(dir, AppName));
}

void MainWindow::showLogin()
{
  LoginDialog dlg(this);
  if (dlg.exec() == QDialog::Accepted)
    openSession(dlg.session());
}

// Odpowiednik okna TAuthenticateForm: log postępu łączenia + przycisk Abort
void MainWindow::openSession(const SessionData & data)
{
  if (data.HostName.isEmpty())
  {
    QMessageBox::warning(this, tr("Warning"), tr("Host name must be specified."));
    showLogin();
    return;
  }
  if (data.Protocol != fsSFTP && data.Protocol != fsSFTPonly)
  {
    QMessageBox::information(this, AppName,
                             tr("This protocol is not supported yet. For now, only SFTP is available."));
    showLogin();
    return;
  }
  closeSession();

  auto * fs = new SftpFileSystem(this, this);
  auto * dlg = new QDialog(this);
  dlg->setWindowTitle(QString("%1 - %2").arg(data.sessionName(), AppName));
  dlg->setModal(true);
  auto * v = new QVBoxLayout(dlg);
  auto * log = new QPlainTextEdit(dlg);
  log->setReadOnly(true);
  log->setFixedSize(420, 150);
  v->addWidget(log);
  auto * abort = new QPushButton(tr("Abort"), dlg);
  auto * h = new QHBoxLayout;
  h->addStretch();
  h->addWidget(abort);
  v->addLayout(h);
  connect(fs, &SftpFileSystem::progress, log, &QPlainTextEdit::appendPlainText);

  auto done = std::make_shared<bool>(false);  // abort / sukces / błąd – tylko jedno z nich
  connect(abort, &QPushButton::clicked, dlg, [=] {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
  });
  connect(fs, &SftpFileSystem::opened, this, [=](const QString & home) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    FSftp = fs;
    connect(fs, &SftpFileSystem::connectionLost, this, [this](const QString & msg) {
      QMessageBox::critical(this, tr("Error"), msg);
      closeSession();
    });
    FRemote->setFileSystem(fs, data.RemoteDirectory.isEmpty() ? home : data.RemoteDirectory);
    FQueue = new TransferQueue(this, data, this);
    connect(FQueue, &TransferQueue::changed, this, &MainWindow::rebuildQueueView);
    connect(FQueue, &TransferQueue::itemProgress, this, &MainWindow::updateQueueRow);
    connect(FQueue, &TransferQueue::itemFinished, this,
            [this](int, bool upload, const QString & target, const QString & error, bool canceled, bool move) {
      FilePanel * targetPanel = upload ? FRemote : FLocal;
      if (targetPanel->model()->path() == target || target.startsWith(targetPanel->model()->path() + '/'))
        targetPanel->refresh();
      if (move)
        (upload ? FLocal : FRemote)->refresh();   // oryginały usunięte
      if (!error.isEmpty() && !canceled)
        QMessageBox::critical(this, tr("Error"), error);
    });
    if (!data.LocalDirectory.isEmpty())
      FLocal->navigate(data.LocalDirectory);
    FTabs->setTabText(0, data.sessionName());
    FTabs->setTabIcon(0, QIcon::fromTheme("network-server"));
    FProtocolLabel->setText(fs->protocolName());
    FLockLabel->setPixmap(QIcon::fromTheme("dialog-password").pixmap(16, 16));
    FLockLabel->setToolTip(tr("Encryption: SSH"));
    FSessionStart = QDateTime::currentDateTime();
    FTimeLabel->setText("0:00:00");
    FSessionTimer->start();
    emit sessionOpened();
  });
  connect(fs, &SftpFileSystem::openFailed, this, [=](const QString & msg) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
    QMessageBox::critical(this, tr("Error"), msg);
    showLogin();  // jak WinSCP: po nieudanym logowaniu wraca okno logowania
  });
  dlg->show();
  fs->open(data);
}

void MainWindow::closeSession()
{
  if (!FSftp)
    return;
  FSessionTimer->stop();
  delete FQueue;
  FQueue = nullptr;
  rebuildQueueView();
  FRemote->setFileSystem(FOtherLocalFs, QDir::homePath());
  FSftp->deleteLater();
  FSftp = nullptr;
  FTabs->setTabText(0, tr("Local"));
  FTabs->setTabIcon(0, QIcon::fromTheme("computer"));
  FProtocolLabel->clear();
  FLockLabel->clear();
  FTimeLabel->clear();
  updateTitle();
}

// Upload / Download: okno Copy, potem kolejka (w tle) albo okno postępu (na pierwszym planie)
void MainWindow::copyFiles(FilePanel * source, bool move)
{
  if (!source)
    return;
  QStringList sources;
  for (const QString & n : source->selectedNames())
    sources << FileSystem::join(source->model()->path(), n);
  const bool upload = (source == FLocal);
  transfer(upload, sources, (upload ? FRemote : FLocal)->model()->path(), move);
}

// Wspólne dla F5/F6, przycisków i przeciągania: okno Copy, potem kolejka albo okno postępu
void MainWindow::transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move)
{
  if (sources.isEmpty())
    return;
  if (!FSftp || !FQueue)
  {
    QMessageBox::information(this, AppName, tr("Copying between two local panels is not supported yet. "
                                               "Connect to a server first."));
    return;
  }
  QStringList names;
  for (const QString & p : sources)
    names << p.mid(p.lastIndexOf('/') + 1);
  CopyDialog dlg(upload, move, names, targetDir, this);
  if (dlg.exec() != QDialog::Accepted)
    return;
  const int id = FQueue->add(upload, sources, dlg.targetDirectory(), move);
  if (dlg.background())
    setQueueVisible(true);
  else
  {
    ProgressDialog progress(FQueue, id, this);
    progress.exec();
  }
}

void MainWindow::rebuildQueueView()
{
  FQueueView->clear();
  if (!FQueue)
    return;
  for (const QueueItem & i : FQueue->items())
  {
    auto * row = new QTreeWidgetItem(FQueueView);
    row->setData(0, Qt::UserRole, i.Id);
    row->setIcon(0, QIcon::fromTheme(i.Upload ? "document-send" : "emblem-downloads"));
    auto * bar = new QProgressBar;
    bar->setRange(0, 100);
    bar->setFixedHeight(15);
    FQueueView->setItemWidget(row, 6, bar);
    updateQueueRow(i.Id);
  }
  // QueueView.Show = qvHideWhenEmpty
  if (FQueue->isEmpty())
    setQueueVisible(false);
}

void MainWindow::updateQueueRow(int id)
{
  const QueueItem * i = FQueue ? FQueue->item(id) : nullptr;
  if (!i)
    return;
  for (int r = 0; r < FQueueView->topLevelItemCount(); ++r)
  {
    QTreeWidgetItem * row = FQueueView->topLevelItem(r);
    if (row->data(0, Qt::UserRole).toInt() != id)
      continue;
    const TransferProgress & p = i->Progress;
    row->setText(0, i->operationName());
    row->setText(1, p.File.isEmpty() ? i->Sources.join(", ") : p.File);
    row->setText(2, i->Target);
    switch (i->St)
    {
      case QueueItem::Pending: row->setText(3, tr("Waiting...")); break;
      case QueueItem::Connecting: row->setText(3, tr("Connecting...")); break;
      default: row->setText(3, DirModel::formatBytes(p.Done)); break;
    }
    const qint64 s = i->Timer.isValid() ? i->Timer.elapsed() / 1000 : 0;
    row->setText(4, i->Timer.isValid() ? QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0'))
                                           .arg(s % 60, 2, 10, QChar('0')) : QString());
    row->setText(5, i->speed() > 0 ? DirModel::formatBytes(i->speed()) + "/s" : QString());
    if (auto * bar = qobject_cast<QProgressBar *>(FQueueView->itemWidget(row, 6)))
      bar->setValue(p.Total > 0 ? int(p.Done * 100 / p.Total) : 0);
  }
}

// "nazwa" albo "operacja:nazwa" (copy, properties, mkdir, rename, delete) – dla zrzutów i testów
void MainWindow::debugCopy(const QString & spec)
{
  const QString op = spec.contains(':') ? spec.section(':', 0, 0) : QString("copy");
  const QString name = spec.contains(':') ? spec.section(':', 1) : spec;
  const int row = FRemote->model()->rowOf(name);
  if (row >= 0)
    FRemote->view()->setCurrentIndex(FRemote->model()->index(row, 0));
  FRemote->view()->setFocus();
  if (op == "copy") copyFiles(FRemote);
  else if (op == "properties") FRemote->showProperties();
  else if (op == "mkdir") FRemote->createDirectory();
  else if (op == "rename") FRemote->renameCurrent();
  else if (op == "delete") FRemote->deleteSelected();
  else if (op == "dragout" || op == "drop")
  {
    // Symulacja przeciągania wiersza z panelu zdalnego
    const QModelIndex idx = FRemote->model()->index(row, 0);
    QMimeData * mime = FRemote->model()->mimeData({idx});
    if (!mime) { qWarning("brak danych przeciągania"); return; }
    if (op == "dragout")
    {
      // Tak prosi o dane menedżer plików po upuszczeniu
      const QByteArray uris = mime->data("text/uri-list");
      qWarning("text/uri-list: %s", uris.trimmed().constData());
      for (const QUrl & u : mime->urls())
        qWarning("plik lokalny: %s, rozmiar %lld", qPrintable(u.toLocalFile()), QFileInfo(u.toLocalFile()).size());
      delete mime;
    }
    else
    {
      // Upuszczenie na panel lokalny (pod wierszem "..", czyli do bieżącego katalogu)
      QWidget * vp = FLocal->view()->viewport();
      const QPoint pos(vp->width() / 2, vp->height() - 5);
      QDragEnterEvent enter(pos, Qt::CopyAction | Qt::MoveAction, mime, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(vp, &enter);
      qWarning("DragEnter zaakceptowany: %d", int(enter.isAccepted()));
      QDropEvent drop(QPointF(pos), Qt::CopyAction | Qt::MoveAction, mime, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(vp, &drop);
      qWarning("Drop zaakceptowany: %d", int(drop.isAccepted()));
    }
  }
}

// Przeciąganie z panelu zdalnego do innego programu: pobierz do katalogu tymczasowego
// (~/.cache/LinuxSCP/drag/…) i oddaj ścieżki lokalne. Odpowiednik trybu WinSCP bez rozszerzenia powłoki.
QList<QUrl> MainWindow::downloadForDrag(const QStringList & remotePaths)
{
  QList<QUrl> urls;
  if (!FQueue)
    return urls;
  const QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/drag";
  const QString dir = base + "/" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
  if (!QDir().mkpath(dir))
    return urls;
  const int id = FQueue->add(false, remotePaths, dir);
  bool ok = false;
  QMetaObject::Connection c = connect(FQueue, &TransferQueue::itemFinished, this,
                                      [&](int i, bool, const QString &, const QString & error, bool canceled, bool) {
    if (i == id) ok = error.isEmpty() && !canceled;
  });
  ProgressDialog progress(FQueue, id, this);
  if (FQueue->item(id))   // mogło się już skończyć
    progress.exec();
  disconnect(c);
  if (ok)
    for (const QString & p : remotePaths)
      urls << QUrl::fromLocalFile(dir + "/" + p.mid(p.lastIndexOf('/') + 1));
  return urls;
}
