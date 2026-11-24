// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "bookmarkdialogs.h"
#include "findfiles.h"
#include "filepanel.h"
#include "filesystem.h"
#include "logindialog.h"
#include "remotefilesystem.h"
#include "copydialog.h"
#include "editor.h"
#include "xdgapps.h"
#include "syncdialogs.h"
#include "keepuptodate.h"
#include "config.h"
#include "preferences.h"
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
#include <QTextCursor>
#include <QPushButton>
#include <QTime>
#include <QTimer>
#include <QDesktopServices>
#include <QFileSystemWatcher>
#include <QInputDialog>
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
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>
#include <QPointer>
#include <QProgressDialog>
#include <QCheckBox>

MainWindow::MainWindow(UiDef * ui, QWidget * parent) : QMainWindow(parent), FUi(ui)
{
  setObjectName("ScpCommanderForm");
  // ClientWidth = 898, ClientHeight = 670
  resize(898, 670);
  setWindowIcon(QIcon::fromTheme("network-server"));

  buildMenu();
  buildToolbars();
  updateTransferCombos();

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
  setQueueVisible(config().QueueViewShow == 0);  // QueueView.Show
  connect(&config(), &Configuration::changed, this, &MainWindow::applyConfiguration);
  connect(&config(), &Configuration::changed, this, &MainWindow::updateTransferCombos);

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
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/edit").removeRecursively();

  // Edytor zewnętrzny: obserwuj kopie i odsyłaj po każdym zapisie
  FEditWatcher = new QFileSystemWatcher(this);
  auto * debounce = new QTimer(this);
  debounce->setSingleShot(true);
  debounce->setInterval(700);   // edytory zapisują w kilku krokach (plik tymczasowy + zmiana nazwy)
  auto check = [this] {
    for (auto it = FWatchedEdits.begin(); it != FWatchedEdits.end(); ++it)
    {
      const QFileInfo fi(it.key());
      if (!fi.exists())
        continue;
      if (!FEditWatcher->files().contains(it.key()))
        FEditWatcher->addPath(it.key());   // plik podmieniony przez edytor – obserwuj ponownie
      if (fi.lastModified() != FUploadedStamp.value(it.key()))
      {
        FUploadedStamp[it.key()] = fi.lastModified();
        uploadEdited(it.key(), it.value(), nullptr);
      }
    }
  };
  connect(debounce, &QTimer::timeout, this, check);
  connect(FEditWatcher, &QFileSystemWatcher::fileChanged, debounce, qOverload<>(&QTimer::start));
  connect(FEditWatcher, &QFileSystemWatcher::directoryChanged, debounce, qOverload<>(&QTimer::start));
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
    QToolBar * tb = FUi->makeToolBar(def, this, [this](const QJsonObject & item, QWidget * p) -> QWidget * {
      // TransferDropDown: presety ustawień transferu (CopyParamCurrent)
      auto * c = new QComboBox(p);
      c->setMinimumWidth(item.value("width").toInt(150));
      c->setToolTip(tr("Transfer Settings"));
      FTransferCombos << c;
      connect(c, &QComboBox::activated, this, [c] {
        config().CopyParamCurrent = c->currentData().toString();
        config().save();
      });
      return c;
    });
    addToolBar(Qt::TopToolBarArea, tb);
  }
}

// Lista presetów na pasku narzędzi: "Domyślne" i presety bez znaku klawisza skrótu
void MainWindow::updateTransferCombos()
{
  for (QComboBox * c : std::as_const(FTransferCombos))
  {
    const QSignalBlocker b(c);
    c->clear();
    c->addItem(tr("Default"), QString());
    for (const CopyParamPreset & p : std::as_const(config().CopyParamList))
      c->addItem(QString(p.Name).remove('&'), p.Name);
    const int i = c->findData(config().CopyParamCurrent);
    c->setCurrentIndex(i < 0 ? 0 : i);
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
  on("PreferencesAction", [this] { showPreferences(); });
  on("FullSynchronizeAction2", [this] { synchronize(); });
  on("CompareDirectoriesAction2", [this] { compareDirectories(); });
  on("SynchronizeAction", [this] { keepUpToDate(); });
  on("NewTabAction", [this] { showLogin(); });
  on("NewRemoteTabAction", [this] { showLogin(); });
  on("SavedSessionsAction2", [this] { showLogin(); });
  on("DisconnectSessionAction", [this] { closeSession(); });
  on("CloseTabAction", [this] { closeSession(); });
  for (const char * a : {"LocalCopyAction", "LocalCopyNonQueueAction", "LocalCopyQueueAction"})
    on(a, [this] { copyFiles(FLocal); });
  for (const char * a : {"RemoteCopyAction", "RemoteCopyNonQueueAction", "RemoteCopyQueueAction"})
    on(a, [this] { copyFiles(FRemote); });
  // Edycja: F4 = edytor wbudowany (Editor = edInternal); podmenu "Edytuj" jak w WinSCP
  on("CurrentEditAction", [this] { editFiles(FActive); });
  on("CurrentEditInternalAction", [this] { editFiles(FActive); });
  on("CurrentEditWithAction", [this] { editWith(FActive); });
  on("EditorListCustomizeAction", [this] { showPreferences("EditorSheet"); });
  on("LocalEditAction2", [this] { editFiles(FLocal); });
  on("RemoteEditAction2", [this] { editFiles(FRemote); });
  on("NewFileAction", [this] { newFile(FActive); });
  on("LocalNewFileAction", [this] { newFile(FLocal); });
  on("RemoteNewFileAction", [this] { newFile(FRemote); });
  for (FilePanel * panel : {FLocal, FRemote})
  {
    QAction * edit = FUi->action(panel == FLocal ? "LocalEditAction2" : "RemoteEditAction2");
    auto * menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, this, [this, menu, panel] { fillEditMenu(menu, panel); });
    for (QToolButton * b : panel->findChildren<QToolButton *>())
      if (b->defaultAction() == edit)
      {
        b->setMenu(menu);
        b->setPopupMode(QToolButton::MenuButtonPopup);
      }
  }
  if (QMenu * filesEdit = FUi->runtimeMenu("CurrentEditAction"))
    connect(filesEdit, &QMenu::aboutToShow, this, [this, filesEdit] { fillEditMenu(filesEdit, nullptr); });

  on("LocalMoveAction", [this] { copyFiles(FLocal, true); });
  on("RemoteMoveAction", [this] { copyFiles(FRemote, true); });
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
  // Zakładki: Ctrl+O = "Otwórz katalog/zakładkę", Ctrl+B = "Dodaj ścieżkę do zakładek"
  on("LocalOpenDirAction", [this] { openDirectory(FLocal, false); });
  on("RemoteOpenDirAction", [this] { openDirectory(FRemote, false); });
  on("OpenDirAction", [this] { if (FActive) openDirectory(FActive, false); });
  on("LocalAddBookmarkAction2", [this] { openDirectory(FLocal, true); });
  on("RemoteAddBookmarkAction2", [this] { openDirectory(FRemote, true); });
  on("RemoteFindFilesAction2", [this] { findFiles(); });
  // Skróty trybu Commander – TNonVisualDataModule::CommanderShortcuts() z NonVisual.cpp.
  // Local*/Remote* mają kontekst swojego panelu, więc F5/F6 działają według aktywnego panelu.
  // Akcje Current* i ich odpowiedniki Local*/Remote* nie mogą mieć tego samego skrótu
  // (Qt uznałby go za niejednoznaczny), więc skrót dostaje tylko wersja Current*.
  auto keys = [this](const char * name, std::initializer_list<QKeySequence> k) {
    if (QAction * a = FUi->action(name)) a->setShortcuts(QList<QKeySequence>(k));
  };
  keys("CurrentRenameAction", {Qt::Key_F2});
  keys("CurrentCreateDirAction", {Qt::Key_F7});
  keys("NewDirAction", {});
  keys("CurrentDeleteAction", {Qt::Key_F8, Qt::Key_Delete});
  keys("CurrentPropertiesAction", {Qt::Key_F9});
  keys("CurrentEditAction", {Qt::Key_F4});
  keys("CurrentEditInternalAction", {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F4)});
  keys("CurrentAddEditLinkAction", {QKeySequence(Qt::ALT | Qt::Key_F6)});
  keys("NewFileAction", {QKeySequence(Qt::SHIFT | Qt::Key_F4)});
  keys("CloseApplicationAction2", {Qt::Key_F10});
  keys("NewTabAction", {QKeySequence(Qt::CTRL | Qt::Key_T)});
  for (const char * side : {"Local", "Remote"})
  {
    auto k = [&](const char * action, std::initializer_list<QKeySequence> seq) {
      keys(QByteArray(side).append(action).constData(), seq);
    };
    k("CopyAction", {Qt::Key_F5});
    k("MoveAction", {Qt::Key_F6});
    k("OpenDirAction", {QKeySequence(Qt::CTRL | Qt::Key_O)});
    k("AddBookmarkAction2", {QKeySequence(Qt::CTRL | Qt::Key_B)});
    k("RefreshAction", {QKeySequence(Qt::CTRL | Qt::Key_R)});
    k("HomeDirAction", {QKeySequence(Qt::CTRL | Qt::Key_H)});
  }
  keys("RemoteCopyToAction", {QKeySequence(Qt::SHIFT | Qt::Key_F5)});
  keys("RemoteMoveToAction", {QKeySequence(Qt::SHIFT | Qt::Key_F6)});
  keys("RemoteFindFilesAction2", {QKeySequence(Qt::ALT | Qt::Key_F7)});
  FUi->updateSubmenuShortcuts();
  auto * hidden = new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_H), this);
  connect(hidden, &QShortcut::activated, this, [] {
    config().ShowHiddenFiles = !config().ShowHiddenFiles;
    config().save();
  });

  // Akcje globalne (nie Local*/Remote*) dodajemy do okna, by działały ich skróty
  for (auto it = FUi->actions().begin(); it != FUi->actions().end(); ++it)
    if (!it.key().startsWith("Local") && !it.key().startsWith("Remote"))
      addAction(it.value());
}

// TScpCommanderForm::OpenDirectory / AddBookmark: oba katalogi, bo profil lokalizacji
// może zmienić katalog także w drugim panelu
void MainWindow::openDirectory(FilePanel * panel, bool addBookmark)
{
  const bool remote = panel == FRemote;
  if (remote && !FSftp)
    return;
  QString local = FLocal->model()->path();
  QString remoteDir = FSftp ? FRemote->model()->path() : QString();
  SessionData session = FSftp ? FSftp->session() : SessionData();
  if (!BookmarkDialogs::openDirectory(this, session, remote, addBookmark, local, remoteDir))
    return;
  if (!local.isEmpty() && local != FLocal->model()->path())
    FLocal->navigate(local);
  if (FSftp && !remoteDir.isEmpty() && remoteDir != FRemote->model()->path())
    FRemote->navigate(remoteDir);
}

// TCustomScpExplorerForm::RemoteFindFiles / ShowFileFindDialog: jedno niemodalne okno,
// przy innej sesji wyniki są czyszczone
void MainWindow::findFiles()
{
  if (!FSftp)
    return;
  if (!FFindDialog)
  {
    FFindDialog = new FileFindDialog(this, FSftp);
    FFindDialog->OnFocusFile = [this](const QString & path) {
      setActivePanel(FRemote);
      FRemote->navigate(FileSystem::parentOf(path), true, path.mid(path.lastIndexOf('/') + 1));
      activateWindow();
      raise();
    };
    FFindDialog->OnDownloadFiles = [this](const QStringList & paths) {
      transfer(false, paths, FLocal->model()->path(), false);
    };
    FFindDialog->OnEditFiles = [this](const QStringList & paths) {
      for (const QString & p : paths)
        editRemote(p, QString(), false);
    };
  }
  FFindDialog->init(FSftp, FRemote->model()->path());
  FFindDialog->show();
  FFindDialog->raise();
  FFindDialog->activateWindow();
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
// Edycja (F4): bieżące ustawienia transferu bez maski, "tylko nowszych" i pomijania ukrytych –
// edytowany plik jest zawsze przesyłany (jak cpaNoIncludeMask/cpaNoNewerOnly w WinSCP)
CopyParam MainWindow::editCopyParam()
{
  CopyParam p = config().currentCopyParam();
  p.IncludeFileMask.clear();
  p.NewerOnly = false;
  p.ExcludeHiddenFiles = false;
  return p;
}

void MainWindow::openSession(const SessionData & data)
{
  if (data.HostName.isEmpty())
  {
    QMessageBox::warning(this, tr("Warning"), tr("Host name must be specified."));
    showLogin();
    return;
  }
  closeSession();

  // Hasła zapisane w stronie (zaszyfrowane jak w WinSCP); przy haśle głównym – pytanie o nie
  SessionData session = data;
  {
    const bool needMaster = session.needsMasterPassword();
    const QString master = needMaster ? config().masterPassword(true) : QString();
    if (needMaster && master.isEmpty())
    {
      showLogin();
      return;
    }
    QString error;
    if (!session.loadPasswords(master, error))
    {
      QMessageBox::critical(this, tr("Error"), error);
      showLogin();
      return;
    }
  }

  auto * fs = new RemoteFileSystem(this, this);
  // Dziennik sesji (Preferencje > Dziennik): wspólny dla głównego połączenia i kolejki
  const auto sessionLog = std::make_shared<SessionLog>(session);
  sessionLog->addStartupInfo(session);
  fs->setLog(sessionLog, QString());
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
  connect(fs, &RemoteFileSystem::progress, log, &QPlainTextEdit::appendPlainText);

  auto done = std::make_shared<bool>(false);  // abort / sukces / błąd – tylko jedno z nich
  connect(abort, &QPushButton::clicked, dlg, [=] {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
  });
  connect(fs, &RemoteFileSystem::opened, this, [=](const QString & home) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    FSftp = fs;
    connect(fs, &RemoteFileSystem::connectionLost, this, [this](const QString & msg) {
      QMessageBox::critical(this, tr("Error"), msg);
      closeSession();
    });
    FRemote->setFileSystem(fs, data.RemoteDirectory.isEmpty() ? home : data.RemoteDirectory);
    FQueue = new TransferQueue(this, session, this);   // z odszyfrowanymi hasłami
    FQueue->setLog(sessionLog, "[Background 1] ");
    FProtocol = data.Protocol;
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
    // Kłódka tylko przy połączeniu szyfrowanym (SSH, FTPS) – jak w pasku stanu WinSCP
    if (fs->isEncrypted())
    {
      FLockLabel->setPixmap(QIcon::fromTheme("dialog-password").pixmap(16, 16));
      FLockLabel->setToolTip(fs->protocolName().startsWith("S") ? tr("Encryption: SSH") : tr("Encryption: TLS"));
    }
    else
    {
      FLockLabel->clear();
      FLockLabel->setToolTip(tr("Not encrypted"));
    }
    FSessionStart = QDateTime::currentDateTime();
    FTimeLabel->setText("0:00:00");
    FSessionTimer->start();
    emit sessionOpened();
  });
  connect(fs, &RemoteFileSystem::openFailed, this, [=](const QString & msg) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
    QMessageBox::critical(this, tr("Error"), msg);
    showLogin();  // jak WinSCP: po nieudanym logowaniu wraca okno logowania
  });
  dlg->show();
  fs->open(session);
}

void MainWindow::closeSession()
{
  if (!FSftp)
    return;
  FSessionTimer->stop();
  // HideFileFindDialog: okno wyszukiwania dotyczy tej sesji
  if (FFindDialog)
  {
    FFindDialog->init(nullptr, QString());
    FFindDialog->hide();
  }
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
  CopyDialog dlg(upload, move, names, targetDir, config().currentCopyParam(), FProtocol, this);
  if (dlg.exec() != QDialog::Accepted)
    return;
  const CopyParam params = dlg.params();
  const int id = FQueue->add(upload, sources, dlg.targetDirectory(), move, !config().ConfirmOverwriting, &params);
  if (dlg.background() && config().QueueViewShow != 2)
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
  // QueueView.Show: qvShow / qvHideWhenEmpty / qvHide
  setQueueVisible(config().QueueViewShow == 0 || (config().QueueViewShow == 1 && !FQueue->isEmpty()));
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
  else if (op == "edit" || op == "editsave")
  {
    editRemote(FileSystem::join(FRemote->model()->path(), name), QString(), false);
    if (op == "editsave")
      for (QWidget * w : QApplication::topLevelWidgets())
        if (auto * ed = qobject_cast<EditorWindow *>(w))
        {
          auto * edit = ed->findChild<QPlainTextEdit *>();
          edit->moveCursor(QTextCursor::End);
          edit->insertPlainText("dopisane w edytorze LinuxSCP ąę\n");
          for (QAction * a : ed->actions())
            if (a->text() == tr("&Save"))
              a->trigger();
          qWarning("zapisano, odsyłanie...");
        }
  }
  else if (op == "find")
  {
    // Test: Alt+F7 z maską "name" i start wyszukiwania w bieżącym katalogu
    findFiles();
    FFindDialog->findChild<QComboBox *>("MaskEdit")->setEditText(name);
    FFindDialog->findChild<QPushButton *>("StartStopButton")->click();
  }
  else if (op == "keepuptodate")
  {
    // Test: start obserwowania katalogu lokalnego "name" -> bieżący katalog zdalny
    auto * dlg = new KeepUpToDateDialog(FSftp, FQueue, name, FRemote->model()->path(), {}, this);
    connect(dlg, &KeepUpToDateDialog::remoteChanged, FRemote, &FilePanel::refresh);
    dlg->findChild<QCheckBox *>("SynchronizeDeleteCheck")->setChecked(true);
    dlg->open();
    dlg->start();
  }
  else if (op == "compare")
  {
    if (!name.isEmpty())
      FLocal->navigate(name);
    QTimer::singleShot(300, this, [this] { compareDirectories(); });
  }
  else if (op == "syncdialog")
  {
    FullSynchronizeDialog dlg(FLocal->model()->path(), FRemote->model()->path(), false, this);
    dlg.exec();
  }
  else if (op == "checklist")
  {
    // Lista kontrolna dla bieżących katalogów (bez okna Synchronize): name = katalog lokalny
    SyncParams params;
    params.Delete = true;
    const QString localDir = name, remoteDir = FRemote->model()->path();
    const int id = FSftp->synchronizeCollect(params, localDir, remoteDir);
    connect(FSftp, &RemoteFileSystem::syncCollected, this, [=, this](int i, const QVector<SyncItem> & items) {
      if (i != id) return;
      SynchronizeChecklistDialog dlg(items, params, localDir, remoteDir, this);
      dlg.exec();
    });
  }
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

bool MainWindow::runModal(int id)
{
  bool ok = false;
  QMetaObject::Connection c = connect(FQueue, &TransferQueue::itemFinished, this,
                                      [&](int i, bool, const QString &, const QString & error, bool canceled, bool) {
    if (i == id) ok = error.isEmpty() && !canceled;
  });
  ProgressDialog progress(FQueue, id, this);
  if (FQueue->item(id))
    progress.exec();
  disconnect(c);
  return ok;
}

void MainWindow::editFiles(FilePanel * panel, const QString & editor)
{
  if (!panel)
    return;
  for (const DirEntry & e : panel->selectedEntries())
  {
    if (e.IsDir)
      continue;   // jak WinSCP: edytuje się tylko pliki
    const QString path = FileSystem::join(panel->model()->path(), e.Name);
    if (panel->fileSystem() && panel->fileSystem()->isLocal())
    {
      if (editor.isEmpty())
        (new EditorWindow(path, path))->show();
      else
        launchExternal(editor, path);
    }
    else
      editRemote(path, editor, false);
  }
}

bool MainWindow::launchExternal(const QString & editor, const QString & file)
{
  bool ok = false;
  QString name = tr("Associated application").remove('&');
  if (editor == "open")
    ok = QDesktopServices::openUrl(QUrl::fromLocalFile(file));
  else
    for (const DesktopApp & app : XdgApps::textEditors())
      if (app.Id == editor)
      {
        name = app.Name;
        ok = XdgApps::launch(app, file);
      }
  if (!ok)
    QMessageBox::critical(this, tr("Error"), tr("Cannot launch editor '%1'.").arg(name));   // EDITOR_ERROR
  return ok;
}

// Podmenu "Edytuj": Edytuj (F4) | Wewnętrzny edytor | aplikacja skojarzona | edytory z systemu |
// Edytuj z… | Konfiguruj – układ jak TCustomScpExplorerForm::EditMenuItemPopup
void MainWindow::fillEditMenu(QMenu * menu, FilePanel * panel)
{
  menu->clear();
  auto target = [this, panel] { return panel ? panel : FActive; };
  QAction * edit = menu->addAction(FUi->action("CurrentEditAction")->icon(), FUi->action("CurrentEditAction")->text());
  edit->setShortcut(Qt::Key_F4);
  connect(edit, &QAction::triggered, this, [this, target] { editFiles(target()); });
  menu->addSeparator();
  QAction * internal = menu->addAction(FUi->action("CurrentEditInternalAction")->text());
  internal->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F4));
  connect(internal, &QAction::triggered, this, [this, target] { editFiles(target()); });
  connect(menu->addAction(tr("&Associated application")), &QAction::triggered, this,
          [this, target] { editFiles(target(), "open"); });
  const QList<DesktopApp> apps = XdgApps::textEditors();
  for (int i = 0; i < apps.size() && i < 6; ++i)
  {
    QAction * a = menu->addAction(apps[i].Icon, apps[i].Name);
    connect(a, &QAction::triggered, this, [this, target, id = apps[i].Id] { editFiles(target(), id); });
  }
  connect(menu->addAction(FUi->action("CurrentEditWithAction")->text()), &QAction::triggered, this,
          [this, target] { editWith(target()); });
  menu->addSeparator();
  QAction * configure = menu->addAction(FUi->action("EditorListCustomizeAction")->icon(),
                                        FUi->action("EditorListCustomizeAction")->text());
  if (configure->icon().isNull())
    configure->setIcon(QIcon::fromTheme("preferences-system"));
  connect(configure, &QAction::triggered, this, [this] { showPreferences("EditorSheet"); });
}

// "Edytuj z…": wybór dowolnego programu zarejestrowanego dla plików tekstowych
void MainWindow::editWith(FilePanel * panel)
{
  const QList<DesktopApp> apps = XdgApps::textEditors();
  QStringList names;
  for (const DesktopApp & a : apps)
    names << a.Name;
  if (names.isEmpty())
    return;
  bool ok = false;
  const QString choice = QInputDialog::getItem(this, tr("Editor"), FUi->action("CurrentEditWithAction")->text().remove('&'),
                                               names, 0, false, &ok);
  if (ok)
    editFiles(panel, apps[names.indexOf(choice)].Id);
}

// Shift+F4: NEW_FILE / EDIT_FILE_CAPTION / EDIT_FILE_PROMPT
void MainWindow::newFile(FilePanel * panel)
{
  if (!panel || !panel->fileSystem())
    return;
  bool ok = false;
  const QString name = QInputDialog::getText(this, tr("Edit file"), tr("&Enter file name:"), QLineEdit::Normal,
                                             tr("New file"), &ok).trimmed();
  if (!ok || name.isEmpty() || name.contains('/'))
    return;
  const QString path = FileSystem::join(panel->model()->path(), name);
  if (panel->fileSystem()->isLocal())
  {
    QFile f(path);
    if (!f.exists() && f.open(QIODevice::WriteOnly))
      f.close();
    panel->refresh();
    (new EditorWindow(path, path))->show();
  }
  else
    editRemote(path, QString(), panel->model()->rowOf(name) < 0);
}

void MainWindow::editRemote(const QString & remotePath, const QString & editor, bool isNew)
{
  if (!FQueue || !FSftp)
    return;
  // Jak WinSCP: osobny katalog tymczasowy dla każdego edytowanego pliku
  const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                      QString("/edit/%1-%2").arg(QCoreApplication::applicationPid()).arg(++FEditCounter);
  QDir().mkpath(dir);
  const QString name = remotePath.mid(remotePath.lastIndexOf('/') + 1);
  const QString remoteDir = FileSystem::parentOf(remotePath);
  const QString local = dir + "/" + name;
  if (isNew)
  {
    QFile f(local);
    if (f.open(QIODevice::WriteOnly))
      f.close();
  }
  else if (const CopyParam params = editCopyParam(); !runModal(FQueue->add(false, {remotePath}, dir, false, false, &params)))
    return;

  if (!editor.isEmpty())
  {
    FUploadedStamp[local] = QFileInfo(local).lastModified();
    FWatchedEdits.insert(local, remoteDir);
    FEditWatcher->addPath(local);
    FEditWatcher->addPath(dir);
    launchExternal(editor, local);
    return;
  }
  // INTERNAL_EDITOR_LARGE_FILE2
  const qint64 size = QFileInfo(local).size();
  if (config().EditorWarnLargeFile && size > qint64(config().EditorLargeFileSize) * 1024 &&
      QMessageBox::warning(this, tr("Warning"),
                           tr("<b>Try to open large file?</b><br><br>The file you are trying to open in an internal editor "
                              "is too large (%1). The internal editor is not designed for editing large files. Consider "
                              "using an external editor capable of editing large files.<br><br>You may try to open the "
                              "file anyway, but the editor may fail.").arg(DirModel::formatBytes(size)),
                           QMessageBox::Open | QMessageBox::Cancel) != QMessageBox::Open)
    return;
  auto * window = new EditorWindow(local, QString("%1 - %2").arg(remotePath, FSftp->session().sessionName()));
  connect(window, &EditorWindow::saved, this, [this, window, remoteDir](const QString & file) {
    uploadEdited(file, remoteDir, window);
  });
  window->show();
}

// Odesłanie edytowanego pliku w tle, bez pytania o nadpisanie (jak WinSCP)
void MainWindow::uploadEdited(const QString & localFile, const QString & remoteDir, EditorWindow * editor)
{
  if (!FQueue)
  {
    QMessageBox::critical(editor ? static_cast<QWidget *>(editor) : this, tr("Error"),
                          tr("Cannot upload file '%1': the session was closed.").arg(QFileInfo(localFile).fileName()));
    return;
  }
  const CopyParam params = editCopyParam();
  const int id = FQueue->add(true, {localFile}, remoteDir, false, true, &params);
  QPointer<EditorWindow> ed(editor);
  if (ed)
    ed->setUploading(true);
  auto c = std::make_shared<QMetaObject::Connection>();
  *c = connect(FQueue, &TransferQueue::itemFinished, this,
               [=, this](int i, bool, const QString &, const QString & error, bool canceled, bool) {
    if (i != id) return;
    disconnect(*c);
    if (ed)
      ed->setUploading(false);
    if (!error.isEmpty() && !canceled)
      QMessageBox::critical(ed ? static_cast<QWidget *>(ed) : this, tr("Error"), error);
    else if (FRemote->model()->path() == remoteDir)
      FRemote->refresh();
  });
}

void MainWindow::showPreferences(const QString & sheet)
{
  PreferencesDialog dlg(this, sheet);
  if (dlg.exec() == QDialog::Accepted)
    applyConfiguration();
}

void MainWindow::applyConfiguration()
{
  FLocal->applyConfiguration();
  FRemote->applyConfiguration();
  setQueueVisible(config().QueueViewShow == 0 || (config().QueueViewShow == 1 && FQueue && !FQueue->isEmpty()));
}

void MainWindow::synchronize()
{
  if (!FSftp || !FQueue)
  {
    QMessageBox::information(this, AppName, tr("Copying between two local panels is not supported yet. "
                                               "Connect to a server first."));
    return;
  }
  QStringList selected = FLocal->explicitlySelectedNames() + FRemote->explicitlySelectedNames();
  selected.removeDuplicates();
  FullSynchronizeDialog dlg(FLocal->model()->path(), FRemote->model()->path(), !selected.isEmpty(), this);
  if (dlg.exec() != QDialog::Accepted)
    return;
  SyncParams params = dlg.params();
  if (dlg.findChild<QCheckBox *>("SynchronizeSelectedOnlyCheck")->isChecked())
    params.Selected = selected;
  const QString localDir = dlg.localDirectory();
  const QString remoteDir = dlg.remoteDirectory();

  // Porównanie katalogów (przez połączenie główne) z możliwością przerwania
  QProgressDialog wait(tr("Comparing directories..."), tr("Cancel"), 0, 0, this);
  wait.setWindowTitle(tr("Synchronize"));
  wait.setWindowModality(Qt::WindowModal);
  wait.setMinimumDuration(300);
  QVector<SyncItem> items;
  QString error;
  bool canceled = false, done = false;
  const int id = FSftp->synchronizeCollect(params, localDir, remoteDir);
  auto c = connect(FSftp, &RemoteFileSystem::syncCollected, this,
                   [&](int i, const QVector<SyncItem> & it, const QString & e, bool cancel) {
    if (i != id) return;
    items = it;
    error = e;
    canceled = cancel;
    done = true;
    wait.reset();
  });
  connect(&wait, &QProgressDialog::canceled, this, [&] { FSftp->cancelTransfer(id); });
  while (!done)
    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
  disconnect(c);
  if (canceled)
    return;
  if (!error.isEmpty())
  {
    QMessageBox::critical(this, tr("Error"), error);
    return;
  }
  bool any = false;
  for (const SyncItem & it : std::as_const(items))
    any |= it.Checked;
  if (items.isEmpty() || (!params.PreviewChanges && !any))
  {
    QMessageBox::information(this, AppName, tr("No differences found."));   // COMPARE_NO_DIFFERENCES
    return;
  }
  if (params.PreviewChanges)
  {
    SynchronizeChecklistDialog checklist(items, params, localDir, remoteDir, this);
    if (checklist.exec() != QDialog::Accepted)
      return;
    items = checklist.items();
  }
  const int qid = FQueue->addSynchronization(items, params.Timestamp, localDir, remoteDir);
  ProgressDialog progress(FQueue, qid, this);
  if (FQueue->item(qid))
    progress.exec();
  FLocal->refresh();
  FRemote->refresh();
}

// TCustomScpExplorerForm::CompareDirectories: zaznacza w obu panelach pliki, których nie ma
// po drugiej stronie albo są nowsze (CompareByTime) lub mają inny rozmiar (CompareBySize)
void MainWindow::compareDirectories()
{
  auto collect = [](DirModel * m) {
    QHash<QString, const DirEntry *> map;
    for (int r = 0; r < m->rowCount(); ++r)
      if (!m->entry(r).IsParent)
        map.insert(m->entry(r).Name, &m->entry(r));
    return map;
  };
  const auto local = collect(FLocal->model());
  const auto remote = collect(FRemote->model());
  auto differs = [](const DirEntry * a, const DirEntry * b) {
    if (!b) return true;
    if (a->IsDir || b->IsDir) return a->IsDir != b->IsDir;
    if (config().CompareByTime && a->Modified.toSecsSinceEpoch() > b->Modified.toSecsSinceEpoch()) return true;
    if (config().CompareBySize && a->Size != b->Size) return true;
    return false;
  };
  QStringList selLocal, selRemote;
  for (auto it = local.begin(); it != local.end(); ++it)
    if (differs(it.value(), remote.value(it.key())))
      selLocal << it.key();
  for (auto it = remote.begin(); it != remote.end(); ++it)
    if (differs(it.value(), local.value(it.key())))
      selRemote << it.key();
  FLocal->selectNames(selLocal);
  FRemote->selectNames(selRemote);
  if (selLocal.isEmpty() && selRemote.isEmpty())
    QMessageBox::information(this, AppName, tr("No differences found."));
}

void MainWindow::keepUpToDate()
{
  if (!FSftp || !FQueue)
  {
    QMessageBox::information(this, AppName, tr("Copying between two local panels is not supported yet. "
                                               "Connect to a server first."));
    return;
  }
  auto * dlg = new KeepUpToDateDialog(FSftp, FQueue, FLocal->model()->path(), FRemote->model()->path(),
                                      FLocal->explicitlySelectedNames(), this);
  connect(dlg, &KeepUpToDateDialog::remoteChanged, FRemote, &FilePanel::refresh);
  dlg->open();
}
