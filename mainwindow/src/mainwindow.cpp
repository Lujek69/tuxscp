// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "msgdlg.h"
#include "authenticate.h"
#include "publickey.h"
#include "dirtree.h"
#include "extensiondialog.h"
#include "configtools.h"
#include "selectmask.h"
#include "infodialogs.h"
#include "localcopy.h"
#include "remotetransfer.h"
#include "customdialog.h"
#include "generateurl.h"
#include "passworddialogs.h"
#include "sessiondata.h"
#include <cstdio>
#include "bookmarkdialogs.h"
#include "bookmarks.h"
#include "findfiles.h"
#include "sessioncolor.h"
#include "copyparamsframe.h"
#include "customcommanddialogs.h"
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
#include <QCloseEvent>
#include <QEventLoop>
#include <QClipboard>
#include <QProcess>
#include <QDir>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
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
#include <QActionGroup>
#include <QJsonDocument>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QWidgetAction>
#include <QStorageInfo>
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
#include <QKeyEvent>
#include <QListWidget>
#include <QFontDatabase>
#include <QDBusInterface>
#include <QDBusConnection>
#include <QSystemTrayIcon>
#include <QTcpSocket>
#include <QProgressDialog>
#include <QDirIterator>
#include <QCheckBox>

// Pozycja menu z podmenu i akcją domyślną (właściwość "defaultAction"): zwolnienie przycisku myszy na niej
// wykonuje akcję i zamyka menu (TTBXSubmenuItem z DropdownCombo jak "Edytuj", "Pobierz..." w WinSCP)
class SubmenuDefaultFilter : public QObject
{
public:
  using QObject::QObject;
protected:
  bool eventFilter(QObject * o, QEvent * e) override
  {
    auto * menu = qobject_cast<QMenu *>(o);
    if (!menu || e->type() != QEvent::MouseButtonRelease)
      return false;
    QAction * a = menu->actionAt(static_cast<QMouseEvent *>(e)->position().toPoint());
    auto * target = a && a->menu() ? qobject_cast<QAction *>(a->property("defaultAction").value<QObject *>()) : nullptr;
    if (!target || !a->isEnabled())
      return false;
    for (QWidget * w = menu; w; w = qobject_cast<QMenu *>(w->parentWidget()))
      w->close();
    QTimer::singleShot(0, target, &QAction::trigger);
    return true;
  }
};

MainWindow::MainWindow(UiDef * ui, QWidget * parent) : QMainWindow(parent), FUi(ui)
{
  // Interfejs (TInterface): Commander – dwa panele; Explorer – jeden panel zdalny z drzewem (ScpExplorer)
  FExplorer = config().UiInterface == 1;
  // ClientWidth = 898, ClientHeight = 670
  resize(898, 670);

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
  FTabs->setTabsClosable(true);
  FTabs->setMovable(false);
  rebuildTabs();
  // Ostatnia karta "Nowa karta" otwiera okno logowania; pozostałe przełączają sesje
  // (NEW_LOCAL_TAB_HINT: kliknięcie – domyślny rodzaj karty, z Ctrl – drugi)
  connect(FTabs, &QTabBar::tabBarClicked, this, [this](int i) {
    if (i == FTabs->count() - 1)
    {
      const bool remote = config().DefaultToNewRemoteTab != bool(QApplication::keyboardModifiers() & Qt::ControlModifier);
      QTimer::singleShot(0, this, [this, remote] {
        rebuildTabs();
        if (remote)
          showLogin();
        else
          newLocalTab();
      });
    }
  });
  connect(FTabs, &QTabBar::currentChanged, this, [this](int i) {
    if (i >= 0 && i < FSessions.size() && FSessions[i] != FCurrent)
      switchToSession(FSessions[i]);
  });
  connect(FTabs, &QTabBar::tabCloseRequested, this, [this](int i) {
    if (i >= 0 && i < FSessions.size())
      closeSessionTab(FSessions[i]);
  });
  FTabs->setObjectName("SessionTabs");   // wygląd kart: arkusz WinLook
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
  connect(FLocal, &FilePanel::contextMenuRequested, this, &MainWindow::panelContextMenu);
  for (FilePanel * p : {FLocal, FRemote})
    connect(p->view()->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] { updateCustomCommandsToolbarState(); });
  connect(FRemote, &FilePanel::activated, this, &MainWindow::setActivePanel);
  connect(FRemote, &FilePanel::contextMenuRequested, this, &MainWindow::panelContextMenu);
  connect(FLocal, &FilePanel::pathChanged, this, &MainWindow::updateTitle);
  connect(FLocal, &FilePanel::pathChanged, this, &MainWindow::syncBrowse);
  connect(FLocal, &FilePanel::pathChanged, this, &MainWindow::transferPresetAutoSelect);
  connect(FLocal, &FilePanel::fileOpenRequested, this, &MainWindow::openFile);
  connect(FRemote, &FilePanel::fileOpenRequested, this, &MainWindow::openFile);
  for (FilePanel * p : {FLocal, FRemote})
  {
    connect(p, &FilePanel::filterRequested, this, &MainWindow::filterPanel);
    connect(p, &FilePanel::filesDropped, this,
            [this](FilePanel * target, int side, const QStringList & sources, const QString & dir, bool move) {
      transfer(target == FRemote, sources, dir, move && side != 2, true);   // z innego programu zawsze kopia
    });
  }
  FRemote->setDragDownloader([this](const QStringList & paths) { return downloadForDrag(paths); });
  connect(FRemote, &FilePanel::pathChanged, this, &MainWindow::updateTitle);
  connect(FRemote, &FilePanel::pathChanged, this, &MainWindow::syncBrowse);
  connect(FRemote, &FilePanel::pathChanged, this, &MainWindow::transferPresetAutoSelect);

  FQueuePanel = buildQueue(central);
  v->addWidget(FQueuePanel);
  setQueueVisible(config().QueueViewShow == 0);  // QueueView.Show
  connect(&config(), &Configuration::changed, this, &MainWindow::applyConfiguration);
  connect(&config(), &Configuration::changed, this, &MainWindow::updateTransferCombos);

  setCentralWidget(central);
  buildStatusBar();
  FRefreshTimer = new QTimer(this);
  connect(FRefreshTimer, &QTimer::timeout, this, [this] {
    if (FSftp && isActiveWindow() && !QApplication::activeModalWidget())
      FRemote->refresh();
  });
  connectActions();
  connectQueueActions();
  connectMiscActions();
  connectToolbarActions();
  updateCustomCommandShortcuts();
  applyConfiguration();
  updateBookmarkShortcuts();
  if (QAction * console = FUi->action("ConsoleAction"))
    console->setEnabled(false);

  // Tab przełącza panele jak w trybie Commander (w Explorerze jest jeden panel)
  FTabShortcut = new QShortcut(QKeySequence(Qt::Key_Tab), this);
  connect(FTabShortcut, &QShortcut::activated, this, [this] {
    (FActive == FLocal ? FRemote : FLocal)->view()->setFocus();
  });
  connectRuntimeMenus();
  applyInterfaceLayout();
  applyInterfaceShortcuts();
  // Pozostałości przeciągania z poprzednich uruchomień
  // Katalogi tymczasowe starszych wersji (edycja i przeciąganie w osobnych podkatalogach)
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/drag").removeRecursively();
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/edit").removeRecursively();
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/command").removeRecursively();
  QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/duplicate").removeRecursively();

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
      // Explorer: pole adresu (UnixPathComboBox) – wypełniane polem ścieżki panelu zdalnego po jego utworzeniu
      if (item.value("name").toString().endsWith("PathComboBox"))
      {
        FAddressHolder = new QWidget(p);
        auto * l = new QHBoxLayout(FAddressHolder);
        l->setContentsMargins(0, 0, 0, 0);
        FAddressHolder->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return FAddressHolder;
      }
      // TransferDropDown: presety ustawień transferu (CopyParamCurrent)
      auto * c = new QComboBox(p);
      c->setMinimumWidth(item.value("width").toInt(150));
      c->setToolTip(tr("Transfer Settings"));
      FTransferCombos << c;
      connect(c, &QComboBox::activated, this, [this, c] {
        // Wybór ręczny: gdy poprzedni nie był automatyczny, staje się "domyślnym" (powrót bez reguły)
        if (FCopyParamAutoSelected.isEmpty())
          FCopyParamDefault = c->currentData().toString();
        config().CopyParamCurrent = c->currentData().toString();
        config().save();
      });
      return c;
    });
    addToolBar(Qt::TopToolBarArea, tb);
  }
  // CustomCommandsToolbar (ToolbarsLayout "CustomCommands=0:TopDock:3+0"): w .dfm pusty, przyciski poleceń
  // własnych dodawane w kodzie (UpdateCustomCommandsToolbar); domyślnie ukryty
  addToolBarBreak(Qt::TopToolBarArea);
  FCustomCommandsBar = new QToolBar(tr("Custom Commands"), this);
  FCustomCommandsBar->setObjectName("CustomCommandsToolbar");
  FCustomCommandsBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
  FCustomCommandsBar->hide();
  addToolBar(Qt::TopToolBarArea, FCustomCommandsBar);
  connect(FCustomCommandsBar, &QToolBar::visibilityChanged, this, [this](bool visible) {
    if (visible)
      updateCustomCommandsToolbarState();
  });
  updateCustomCommandsToolbar();

  // BottomDock: wiersz poleceń (CommandLineToolbar, domyślnie ukryty), pod nim pasek klawiszy skrótu
  if (!FExplorer)   // Explorer nie ma wiersza poleceń (TCustomScpExplorerForm::GoToCommandLine)
  {
    buildCommandLine();
    addToolBarBreak(Qt::BottomToolBarArea);
  }
  for (const auto & v : FUi->dock("BottomDock"))
  {
    const QJsonObject def = v.toObject();
    if (def.value("name").toString() != "Toolbar2Toolbar")
      continue;
    QToolBar * tb = FUi->makeToolBar(def, this, nullptr);
    for (QToolButton * b : tb->findChildren<QToolButton *>())
      b->setToolButtonStyle(Qt::ToolButtonTextOnly);   // "F2 Zmień nazwę", "F4 Edytuj"… – tylko tekst
    addToolBar(Qt::BottomToolBarArea, tb);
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
    tb->setVisible(config().QueueViewToolBar);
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
  FQueueView->setProperty("winlist", true);
  // QueueFileListSplitter + QueueFileList: pliki zaznaczonej pozycji (przetworzone wyszarzone)
  auto * split = new QSplitter(Qt::Vertical, panel);
  split->setObjectName("QueueFileListSplitter");
  split->setChildrenCollapsible(false);
  split->setHandleWidth(3);
  split->addWidget(FQueueView);
  FQueueFileList = new QListWidget(split);
  FQueueFileList->setObjectName("QueueFileList");
  FQueueFileList->setFrameShape(QFrame::NoFrame);
  FQueueFileList->setFocusPolicy(Qt::NoFocus);
  FQueueFileList->setSelectionMode(QAbstractItemView::NoSelection);
  FQueueFileList->setProperty("winlist", true);
  split->addWidget(FQueueFileList);
  split->setStretchFactor(0, 1);
  split->setStretchFactor(1, 0);
  FQueueFileList->setVisible(config().QueueFileList);
  split->setSizes({200, config().QueueFileListHeight});
  connect(split, &QSplitter::splitterMoved, this, [this, split] {
    if (FQueueFileList->isVisible())
      config().QueueFileListHeight = split->sizes().value(1);
  });
  connect(FQueueView, &QTreeWidget::currentItemChanged, this, [this] { updateQueueFileList(); });
  v->addWidget(split, 1);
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

// ---------------------------------------------------------------------------
// Panel kolejki

int MainWindow::queueSelected() const
{
  const QTreeWidgetItem * row = FQueueView ? FQueueView->currentItem() : nullptr;
  return row ? row->data(0, Qt::UserRole).toInt() : 0;
}

void MainWindow::connectQueueActions()
{
  auto on = [this](const char * name, auto fn) {
    if (QAction * a = FUi->action(name))
      connect(a, &QAction::triggered, this, fn);
  };
  auto withItem = [this](auto fn) {
    return [this, fn] {
      if (const int id = queueSelected(); FQueue && id)
        fn(id);
    };
  };
  on("QueueItemExecuteAction", withItem([this](int id) { FQueue->execute(id); }));
  for (const char * a : {"QueueItemQueryAction", "QueueItemErrorAction", "QueueItemPromptAction"})
    on(a, withItem([this](int id) { FQueue->showUserAction(id); }));
  on("QueueItemPauseAction", withItem([this](int id) { FQueue->setPaused(id, true); }));
  on("QueueItemResumeAction", withItem([this](int id) { FQueue->setPaused(id, false); }));
  on("QueueItemDeleteAction", withItem([this](int id) { FQueue->cancel(id); }));
  on("QueueItemUpAction", withItem([this](int id) { FQueue->move(id, -1); }));
  on("QueueItemDownAction", withItem([this](int id) { FQueue->move(id, 1); }));
  on("QueuePauseAllAction", [this] { if (FQueue) FQueue->setPausedAll(true); });
  on("QueueResumeAllAction", [this] { if (FQueue) FQueue->setPausedAll(false); });
  on("QueueDeleteAllAction", [this] { if (FQueue) FQueue->cancelAll(); });
  on("QueueDeleteAllDoneAction", [this] { if (FQueue) FQueue->deleteAllDone(); });
  on("QueueEnableAction", [this] { if (FQueue) FQueue->setEnabled(!FQueue->isEnabled()); updateQueueActions(); });
  on("QueueGoToAction", [this] {
    if (!FQueuePanel->isVisible())
      setQueueVisible(true);
    FQueueView->setFocus();
  });
  on("QueuePreferencesAction", [this] { showPreferences("QueueSheet"); });
  on("QueueIdleOnceEmptyAction", [this] { setOnceEmpty(OnceIdle); });
  on("QueueDisconnectOnceEmptyAction2", [this] { setOnceEmpty(OnceDisconnect); });
  on("QueueSuspendOnceEmptyAction2", [this] { setOnceEmpty(OnceSuspend); });
  on("QueueShutDownOnceEmptyAction2", [this] { setOnceEmpty(OnceShutDown); });
  // CycleQueueOnceEmptyAction: następna akcja z listy
  on("QueueCycleOnceEmptyAction", [this] { setOnceEmpty((FOnceEmpty + 1) % 4); });
  on("QueueShowAction", [this] { setQueueShow(0); });
  on("QueueHideWhenEmptyAction", [this] { setQueueShow(1); });
  on("QueueHideAction", [this] { setQueueShow(2); });
  on("QueueToolbarAction", [this] {
    config().QueueViewToolBar = !config().QueueViewToolBar;
    for (QToolBar * tb : FQueuePanel->findChildren<QToolBar *>())
      tb->setVisible(config().QueueViewToolBar);
    updateQueueActions();
  });
  on("QueueResetLayoutColumnsAction", [this] {
    const int widths[] = {70, 170, 170, 80, 80, 80, 80};
    for (int i = 0; i < 7; ++i)
      FQueueView->header()->resizeSection(i, widths[i]);
  });
  for (const char * a : {"QueueIdleOnceEmptyAction", "QueueDisconnectOnceEmptyAction2", "QueueSuspendOnceEmptyAction2",
                         "QueueShutDownOnceEmptyAction2", "QueueShowAction", "QueueHideWhenEmptyAction", "QueueHideAction",
                         "QueueEnableAction", "QueueToolbarAction", "QueueCycleOnceEmptyAction", "QueueFileListAction"})
    if (QAction * act = FUi->action(a))
      act->setCheckable(true);
  // Pełna lista plików elementu kolejki – jeszcze nie
  if (QAction * a = FUi->action("QueueFileListAction"))
    a->setEnabled(false);
  FQueueView->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(FQueueView, &QWidget::customContextMenuRequested, this, &MainWindow::queueContextMenu);
  connect(FQueueView, &QTreeWidget::currentItemChanged, this, &MainWindow::updateQueueActions);
  // Podwójne kliknięcie: oczekujący – wykonaj teraz (QueueView3DblClick → DefaultQueueOperation)
  connect(FQueueView, &QTreeWidget::itemDoubleClicked, this, [this] {
    const QueueItem * i = FQueue ? FQueue->item(queueSelected()) : nullptr;
    if (i && i->UserAction)
      FQueue->showUserAction(i->Id);   // qoItemQuery/qoItemError/qoItemPrompt
    else if (i && i->St == QueueItem::Pending)
      FQueue->execute(i->Id);
  });
  updateQueueActions();
}

// TQueueController::AllowOperation + UPD w TNonVisualDataModule
void MainWindow::updateQueueActions()
{
  const QueueItem * i = FQueue ? FQueue->item(queueSelected()) : nullptr;
  auto set = [this](const char * name, bool enabled, int visible = -1, int checked = -1) {
    if (QAction * a = FUi->action(name))
    {
      a->setEnabled(enabled);
      if (visible >= 0) a->setVisible(visible);
      if (checked >= 0) a->setChecked(checked);
    }
  };
  const bool pending = i && i->St == QueueItem::Pending;
  const bool running = i && i->St == QueueItem::Running && !i->Paused;
  const bool paused = i && i->St == QueueItem::Running && i->Paused;
  bool prevPending = false;
  if (pending)
  {
    const auto & items = FQueue->items();
    for (int n = 1; n < items.size(); ++n)
      if (items[n].Id == i->Id)
        prevPending = items[n - 1].St == QueueItem::Pending;
  }
  bool lastItem = true;
  if (i)
    lastItem = FQueue->items().last().Id == i->Id;
  bool anyRunning = false, anyPaused = false;
  if (FQueue)
    for (const QueueItem & q : FQueue->items())
    {
      anyRunning = anyRunning || (q.St == QueueItem::Running && !q.Paused);
      anyPaused = anyPaused || (q.St == QueueItem::Running && q.Paused);
    }
  // Czekające pytanie/błąd/monit (QueueAutoPopup wyłączone): akcja widoczna tylko dla swojego rodzaju
  const int ua = i ? i->UserAction : 0;
  set("QueueItemQueryAction", ua == RemoteFileSystem::UserQuery, ua == RemoteFileSystem::UserQuery);
  set("QueueItemErrorAction", ua == RemoteFileSystem::UserError, ua == RemoteFileSystem::UserError);
  set("QueueItemPromptAction", ua == RemoteFileSystem::UserPrompt, ua == RemoteFileSystem::UserPrompt);
  set("QueueItemExecuteAction", pending, pending || (!running && !paused));
  set("QueueItemPauseAction", running, running);
  set("QueueItemResumeAction", paused, paused);
  set("QueueItemDeleteAction", i != nullptr);
  set("QueueItemUpAction", pending && prevPending);
  set("QueueItemDownAction", pending && !lastItem);
  set("QueuePauseAllAction", anyRunning);
  set("QueueResumeAllAction", anyPaused);
  set("QueueDeleteAllAction", FQueue && FQueue->hasActive());
  bool anyDone = false;
  if (FQueue)
    for (const QueueItem & q : FQueue->items())
      anyDone = anyDone || q.St == QueueItem::Done;
  set("QueueDeleteAllDoneAction", anyDone);
  set("QueueEnableAction", FQueue != nullptr, -1, FQueue && FQueue->isEnabled());
  set("QueueGoToAction", true);
  const bool session = FQueue != nullptr;
  set("QueueIdleOnceEmptyAction", session, -1, FOnceEmpty == OnceIdle);
  set("QueueDisconnectOnceEmptyAction2", session, -1, FOnceEmpty == OnceDisconnect);
  set("QueueSuspendOnceEmptyAction2", session, -1, FOnceEmpty == OnceSuspend);
  set("QueueShutDownOnceEmptyAction2", session, -1, FOnceEmpty == OnceShutDown);
  set("QueueCycleOnceEmptyAction", session, -1, FOnceEmpty != OnceIdle);
  // Ikona przycisku "Po opróżnieniu" = ikona bieżącej akcji
  static const char * const onceNames[] = {"QueueIdleOnceEmptyAction", "QueueDisconnectOnceEmptyAction2",
                                           "QueueSuspendOnceEmptyAction2", "QueueShutDownOnceEmptyAction2"};
  if (QAction * cycle = FUi->action("QueueCycleOnceEmptyAction"))
    if (QAction * cur = FUi->action(onceNames[FOnceEmpty]))
      cycle->setIcon(cur->icon());
  set("QueueShowAction", true, -1, config().QueueViewShow == 0);
  set("QueueHideWhenEmptyAction", true, -1, config().QueueViewShow == 1);
  set("QueueHideAction", true, -1, config().QueueViewShow == 2);
  set("QueueToolbarAction", FQueuePanel && FQueuePanel->isVisible(), -1, config().QueueViewToolBar);
}

// ---------------------------------------------------------------------------
// Polecenia menu (TNonVisualDataModule::ExplorerActionsExecute): schowek, karty, pomoc, ścieżki

void MainWindow::connectMiscActions()
{
  auto on = [this](const char * name, auto fn) {
    if (QAction * a = FUi->action(name))
      connect(a, &QAction::triggered, this, fn);
  };
  auto url = [](const char * u) { return [u] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(u))); }; };
  // Pomoc: dokumentacja i strony WinSCP (interfejs jest ten sam)
  on("TableOfContentsAction", url("https://winscp.net/eng/docs/start"));
  on("HomepageAction", url("https://winscp.net/"));
  on("ForumPageAction", url("https://winscp.net/forum/"));
  on("HistoryPageAction", url("https://winscp.net/eng/docs/history"));
  // Bez odpowiednika w porcie: darowizny, aktualizacje i porady WinSCP
  for (const char * a : {"DonatePageAction", "CheckForUpdatesAction", "TipsAction"})
    if (QAction * act = FUi->action(a))
      act->setVisible(false);

  // Schowek
  auto toClipboard = [](const QString & text) { QApplication::clipboard()->setText(text); };
  on("LocalPathToClipboardAction2", [this, toClipboard] { toClipboard(FLocal->model()->path()); });
  on("RemotePathToClipboardAction2", [this, toClipboard] { toClipboard(FRemote->model()->path()); });
  // FileListToClipboard: nazwy (Ctrl+Shift+C) albo pełne ścieżki (Ctrl+Alt+C), każda w osobnym wierszu
  on("FileListToClipboardAction", [this, toClipboard] { if (FActive) toClipboard(FActive->selectedNames().join('\n')); });
  on("FullFileListToClipboardAction", [this, toClipboard] { if (FActive) toClipboard(FActive->selectedPaths().join('\n')); });
  // Kopiuj do schowka: pliki jak przy przeciąganiu (zdalne pobierane dopiero przy wklejeniu w innym programie)
  on("CurrentCopyToClipboardAction2", [this] {
    if (!FActive)
      return;
    QModelIndexList rows;
    for (const QString & n : FActive->selectedNames())
      if (const int r = FActive->model()->rowOf(n); r >= 0)
        rows << FActive->model()->index(r, 0);
    if (QMimeData * mime = FActive->model()->mimeData(rows))
      QApplication::clipboard()->setMimeData(mime);
  });
  on("PasteAction3", [this] { pasteFromClipboard(); });
  on("CurrentOpenAction", [this] {
    if (!FActive) return;
    for (const DirEntry & e : FActive->selectedEntries())
      if (!e.IsDir)
      {
        const QString path = FileSystem::join(FActive->model()->path(), e.Name);
        if (FActive->fileSystem() && FActive->fileSystem()->isLocal())
          launchExternal("open", path);
        else
          editRemote(path, "open", false);
      }
  });
  on("CalculateDirectorySizesAction", [this] { if (FActive) FActive->calculateDirectorySizes(); });
  on("PuttyAction", [this] { openInTerminal(); });
  // Pliki > Blokowanie (TCustomScpExplorerForm::LockFiles): zaznaczone pliki panelu zdalnego
  for (const auto & [name, lock] : {std::pair{"LockAction", true}, std::pair{"UnlockAction", false}})
    on(name, [this, lock = lock] {
      if (!FSftp || !FSftp->sessionInfo().Locking || FActive != FRemote)
        return;
      const QStringList paths = FRemote->selectedPaths();
      if (paths.isEmpty())
        return;
      const int id = FSftp->lockFiles(paths, lock);
      auto * context = new QObject(this);
      connect(FSftp, &FileSystem::operationFinished, context, [this, context, id](int done, const QString & error) {
        if (done != id)
          return;
        context->deleteLater();
        if (!error.isEmpty())
          MessageDlg::operationError(this, error);
        FRemote->refresh();
      });
    });
  // Widok > Kolejka > Lista plików (QueueFileListAction)
  if (QAction * a = FUi->action("QueueFileListAction"))
  {
    a->setCheckable(true);
    a->setChecked(config().QueueFileList);
    connect(a, &QAction::triggered, this, [this](bool on) {
      config().QueueFileList = on;
      FQueueFileList->setVisible(on);
      updateQueueFileList();
    });
  }
  // Ścieżka z drugiego panelu (Local/RemoteOtherDirAction)
  on("LocalOtherDirAction", [this] {
    if (FRemote->fileSystem() && FRemote->fileSystem()->isLocal() && FLocal->model()->path() != FRemote->model()->path())
      FLocal->navigate(FRemote->model()->path());
  });
  on("RemoteOtherDirAction", [this] {
    if (FRemote->fileSystem() && FRemote->fileSystem()->isLocal() && FLocal->model()->path() != FRemote->model()->path())
      FRemote->navigate(FLocal->model()->path());
  });
  // Wiersz poleceń: Ctrl+Shift+M – przejście do wiersza (CommandLinePanelAction w menu bez skrótu,
  // żeby skróty się nie blokowały), Ctrl+Enter – nazwy zaznaczonych plików do wiersza
  on("GoToCommandLineAction", [this] { goToCommandLine(); });
  on("FileListToCommandLineAction", [this] { fileListToCommandLine(); });
  if (QAction * a = FUi->action("CommandLinePanelAction"))
    a->setShortcut(QKeySequence());
  // Drzewo katalogów (Local/RemoteTreeAction – skrót tylko w swoim panelu; GoToTreeAction – Explorer)
  for (const auto & [name, panel] : {std::pair<const char *, FilePanel *>{"LocalTreeAction", FLocal},
                                     std::pair<const char *, FilePanel *>{"RemoteTreeAction", FRemote}})
    if (QAction * a = FUi->action(name))
    {
      a->setCheckable(true);
      a->setChecked(panel->isTreeVisible());
      connect(a, &QAction::triggered, this, [panel](bool on) { panel->setTreeVisible(on); });
    }
  on("GoToTreeAction", [this] {
    if (FActive)
      FActive->focusTree();
  });
  // TCustomScpExplorerForm::PrivateKeyUpload: klucz z ustawień strony jako plik startowy
  on("PrivateKeyUploadAction", [this] {
    if (!FCurrent)
      return;
    QString fileName = FCurrent->Session.PublicKeyFile;
    PublicKey::upload(this, FCurrent->Fs, fileName);
  });
  // Karta lokalna: Kopiuj/Przenieś z lewego (LocalLocal*) i prawego (LocalOther*) panelu
  on("LocalLocalCopyAction", [this] { copyFiles(FLocal); });
  on("LocalLocalMoveAction", [this] { copyFiles(FLocal, true); });
  on("LocalLocalCopyFocusedAction", [this] { copyFiles(FLocal); });
  on("LocalLocalMoveFocusedAction", [this] { copyFiles(FLocal, true); });
  on("LocalOtherCopyAction", [this] { copyFiles(FRemote); });
  on("LocalOtherMoveAction", [this] { copyFiles(FRemote, true); });
  // Duplikuj / Przenieś na serwerze (Shift+F5 / Shift+F6, menu Zdalny i kontekstowe)
  on("RemoteCopyToAction", [this] { remoteTransferFiles(FRemote->selectedPaths(), false); });
  on("RemoteMoveToAction", [this] { remoteTransferFiles(FRemote->selectedPaths(), true); });
  on("RemoteCopyToFocusedAction", [this] { remoteTransferFiles(FRemote->selectedPaths(), false); });
  on("RemoteMoveToFocusedAction", [this] { remoteTransferFiles(FRemote->selectedPaths(), true); });
  // Wyczyść pamięć podręczną: port nie buforuje listingów – ponowne wczytanie katalogu zdalnego
  on("ClearCachesAction", [this] { if (FSftp) FRemote->refresh(); });
  // Pasek sortowania (Current*): aktywny panel
  const QList<QPair<const char *, DirModel::Column>> sorts = {
    {"CurrentSortByNameAction", DirModel::Name}, {"CurrentSortByExtAction", DirModel::Ext},
    {"CurrentSortByChangedAction2", DirModel::Changed}, {"CurrentSortBySizeAction", DirModel::Size},
    {"CurrentSortByTypeAction2", DirModel::Type}, {"CurrentSortByRightsAction", DirModel::Rights},
    {"CurrentSortByOwnerAction", DirModel::Owner}, {"CurrentSortByGroupAction", DirModel::Group}};
  for (const auto & [name, col] : sorts)
    on(name, [this, col = col] {
      // Prawa w panelu lokalnym = kolumna atrybutów
      if (FActive)
        FActive->sortBy(FActive == FLocal && col == DirModel::Rights ? DirModel::Attr : col);
    });
  on("CurrentSortAscendingAction", [this] { if (FActive) FActive->toggleSortOrder(); });
  on("SortColumnAscendingAction", [this] { if (FActive) FActive->setSortOrder(Qt::AscendingOrder); });
  on("SortColumnDescendingAction", [this] { if (FActive) FActive->setSortOrder(Qt::DescendingOrder); });
  // Dowiązania: Alt+F6 (CurrentAddEditLinkAction) edytuje dowiązanie pod kursorem, "Nowe > Dowiązanie" – zawsze nowe
  auto hardLinks = [this](FilePanel * p) { return p == FRemote && FSftp && FSftp->sessionInfo().HardLink; };
  on("CurrentAddEditLinkAction", [this, hardLinks] { if (FActive) FActive->addEditLink(false, hardLinks(FActive)); });
  on("NewLinkAction", [this, hardLinks] { if (FActive) FActive->addEditLink(true, hardLinks(FActive)); });
  on("LocalAddEditLinkAction", [this] { FLocal->addEditLink(false, false); });
  on("RemoteAddEditLinkAction", [this, hardLinks] { FRemote->addEditLink(false, hardLinks(FRemote)); });
  on("SaveWorkspaceAction", [this] { saveWorkspace(); });
  // Generuj adres URL/kod sesji; adresy zaznaczonych plików (panel zdalny)
  auto hostKey = [this] {
    const SessionInfo & i = FSftp ? FSftp->sessionInfo() : SessionInfo();
    return i.HostKeySha256.isEmpty() ? QString() : i.HostKeyAlgorithm + " SHA256:" + i.HostKeySha256;
  };
  on("SessionGenerateUrlAction2", [this, hostKey] {
    if (FCurrent)
      GenerateUrl::execute(this, FCurrent->Session, FRemote->model()->path(), {}, hostKey());
  });
  on("FileGenerateUrlAction2", [this, hostKey] {
    if (FCurrent)
      GenerateUrl::execute(this, FCurrent->Session, FRemote->model()->path(), FRemote->selectedPaths(), hostKey());
  });
  if (QAction * a = FUi->action("PuttyAction"))   // zamiast PuTTY – ssh w emulatorze terminala
  {
    a->setText(tr("Open in SSH &Client"));
    a->setToolTip(tr("Open session in SSH client in a terminal"));
    a->setStatusTip(a->toolTip());
  }
  if (QAction * a = FUi->action("SynchronizeBrowsingAction2"))
  {
    a->setCheckable(true);
    connect(a, &QAction::toggled, this, [this](bool on) {
      FSyncBrowsing = on;
      FLastPath[0] = FLocal->model()->path();
      FLastPath[1] = FRemote->model()->path();
    });
  }
  updateSessionActions();
  on("LocalChangePathAction2", [this] { FLocal->showPathMenu(); });
  on("RemoteChangePathAction2", [this] { FRemote->showPathMenu(); });
  on("LocalExploreDirectoryAction", [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(FLocal->model()->path())); });
  if (QAction * a = FUi->action("RemoteExploreDirectoryAction"))
    a->setVisible(false);   // tylko z powłoką Windows

  // Karty
  on("RenameTabAction", [this] {
    if (!FCurrent) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename Tab"), tr("&New name:"), QLineEdit::Normal,
                                               FCurrent->Data.sessionName(), &ok);
    if (ok && !name.trimmed().isEmpty())
    {
      FCurrent->Data.setOption("TabName", name.trimmed());   // tylko ta karta, nie strona
      FTabs->setTabText(int(FSessions.indexOf(FCurrent)), name.trimmed());
    }
  });
  on("SaveCurrentSessionAction2", [this] {
    if (!FCurrent) return;
    SessionData d = FCurrent->Session;
    d.RemoteDirectory = FRemote->model()->path();
    d.LocalDirectory = FLocal->model()->path();
    QStringList folders;
    for (const SessionData & s : SiteStore::load())
      if (s.Name.contains('/') && !folders.contains(s.Name.section('/', 0, -2)))
        folders << s.Name.section('/', 0, -2);
    folders.sort(Qt::CaseInsensitive);
    QString name = d.Name.isEmpty() ? d.defaultName() : d.Name;
    const bool notRecommended = !config().UseMasterPassword;
    bool savePassword = !notRecommended;
    if (!PasswordDialogs::saveSession(this, name, savePassword, d.hasPassword(), notRecommended, folders))
      return;
    if (savePassword && config().UseMasterPassword && config().masterPassword(true).isEmpty())
      return;
    d.Name = name;
    d.storePasswords(savePassword, savePassword && config().UseMasterPassword ? config().masterPassword(false) : QString());
    if (!SiteStore::saveSite(d))
      MessageDlg::operationError(this, tr("Cannot write to \"%1\".").arg(SiteStore::path()));
    else
      FCurrent->Data.Name = name;
  });
  if (QAction * a = FUi->action("DefaultToNewRemoteTabAction"))
  {
    a->setCheckable(true);
    a->setChecked(config().DefaultToNewRemoteTab);
    connect(a, &QAction::toggled, this, [](bool on) { config().DefaultToNewRemoteTab = on; config().save(); });
  }
}

// ---------------------------------------------------------------------------
// Interfejs Commander/Explorer (TCustomWinConfiguration::Interface). Zmiana w Preferencjach przebudowuje
// menu i paski okna od razu, jak WinSCP; sesje, karty i panele zostają.

// Panele: Explorer – tylko panel zdalny (drzewo po lewej, adres na pasku Address), panel lokalny ukryty
// (jego katalog jest celem pobierania, jak LastLocalTargetDirectory)
void MainWindow::applyInterfaceLayout()
{
  setObjectName(FExplorer ? "ScpExplorerForm" : "ScpCommanderForm");
  FLocal->setVisible(!FExplorer);
  FRemote->setExplorerLayout(FExplorer);
  if (FExplorer && FAddressHolder)
    FAddressHolder->layout()->addWidget(FRemote->makeCombo(QJsonObject{{"name", "UnixPathComboBox"}}, FAddressHolder));
  if (FTabShortcut)
    FTabShortcut->setEnabled(!FExplorer);
  FilePanel * start = FExplorer || FActive == FRemote ? FRemote : FLocal;
  setActivePanel(start);
  start->view()->setFocus();
}

// Ctrl+Alt+T: w Commanderze Local/RemoteTreeAction (w swoim panelu), w Explorerze "Przejdź do drzewa";
// wiersz poleceń jest tylko w Commanderze
void MainWindow::applyInterfaceShortcuts()
{
  auto set = [this](const char * name, bool keep) {
    QAction * a = FUi->action(name);
    if (!a)
      return;
    if (!a->property("defaultShortcut").isValid())
      a->setProperty("defaultShortcut", a->shortcut());
    a->setShortcut(keep ? a->property("defaultShortcut").value<QKeySequence>() : QKeySequence());
  };
  set("GoToTreeAction", FExplorer);
  set("RemoteTreeAction", !FExplorer);
  for (const char * name : {"GoToCommandLineAction", "FileListToCommandLineAction", "CommandLinePanelAction"})
    if (QAction * a = FUi->action(name))
      a->setEnabled(!FExplorer);
}

void MainWindow::applyInterface(bool explorer)
{
  if (explorer == FExplorer)
    return;
  saveToolbarsVisibility();
  FExplorer = explorer;
  FUi->selectLayout(explorer);
  // Stare paski okna (panelowe i kolejka zostają) – bez nazwy, żeby toolbarByName ich nie znalazło
  for (QToolBar * tb : findChildren<QToolBar *>(Qt::FindDirectChildrenOnly))
  {
    removeToolBar(tb);
    tb->setObjectName(QString());
    tb->hide();
    tb->deleteLater();
  }
  FTransferCombos.clear();
  FCustomCommandsBar = nullptr;
  FAddressHolder = nullptr;
  FCommandLineBar = nullptr;
  FCommandLinePrompt = nullptr;
  FCommandLineCombo = nullptr;
  for (QMenu * m : menuBar()->findChildren<QMenu *>(Qt::FindDirectChildrenOnly))
    m->deleteLater();
  menuBar()->clear();

  buildMenu();
  buildToolbars();
  updateTransferCombos();
  connectRuntimeMenus();
  connectBands();
  applyInterfaceLayout();
  applyInterfaceShortcuts();
  applyShortcutScheme();
  applyToolbarLook();
  updateSessionActions();
}

// TemporaryDirectoryCleanup (Setup.cpp): przy starcie katalogi "scp*" pozostawione przez wcześniejsze
// uruchomienia – z pytaniem (Tak / Nie / Otwórz, "Nie pytaj więcej") albo bez, wg Preferencji
void MainWindow::whenStartupReady(const std::function<void()> & action)
{
  if (FCleanupRunning)
    FPendingStartup << action;
  else
    action();
}

void MainWindow::cleanupTemporaryFolders()
{
  FCleanupRunning = true;
  // Po pytaniu (albo bez niego) – odłożone akcje startowe, po kolei, poza pętlą tego okna
  struct Finish
  {
    MainWindow * W;
    ~Finish()
    {
      W->FCleanupRunning = false;
      const QList<std::function<void()>> pending = W->FPendingStartup;
      W->FPendingStartup.clear();
      for (const auto & a : pending)
        QTimer::singleShot(0, W, a);
    }
  } finish{this};
  if (!config().TemporaryDirectoryCleanup)
    return;
  const QStringList folders = config().findTemporaryFolders();
  if (folders.isEmpty())
    return;
  bool remove = true;
  if (config().ConfirmTemporaryDirectoryCleanup)
  {
    QString text = tr("Do you want to delete past temporary folders?\n\nWinSCP has found %1 temporary folders, which it "
                      "has probably created in past. These folders may contain files previously edited or downloaded."
                      "\n\nYou may also open the folders to review their content and to delete them yourself.")
                     .arg(folders.size());
    text.replace("WinSCP", AppName);
    bool never = false;
    MessageDlg::Params p;
    p.MoreMessages = folders.join('\n');
    p.NeverAskAgainCheck = true;
    p.NeverAskAgain = &never;
    p.Aliases = {{MessageDlg::Retry, tr("&Open"), [folders] {
                    for (const QString & f : folders)
                      QDesktopServices::openUrl(QUrl::fromLocalFile(f));
                  }}};
    const unsigned a = MessageDlg::show(this, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" +
                                                text.section("\n\n", 1),
                                        MessageDlg::Confirmation, MessageDlg::Yes | MessageDlg::No | MessageDlg::Retry, p);
    if (never && a == MessageDlg::Yes)
    {
      config().ConfirmTemporaryDirectoryCleanup = false;
      config().save();
    }
    remove = a == MessageDlg::Yes;
  }
  if (!remove)
    return;
  bool ok = true;
  for (const QString & f : folders)
    ok = QDir(f).removeRecursively() && ok;
  if (!ok)
    MessageDlg::error(this, tr("Some of the temporary folders have not been deleted. If you have some files stored in "
                               "them still opened, close them and try again."));   // CLEANUP_TEMP_ERROR
}

// Podmenu wypełniane w czasie działania (UiDef::runtimeMenu) – po każdym zbudowaniu menu i pasków
void MainWindow::connectRuntimeMenus()
{
  if (QMenu * ws = FUi->runtimeMenu("WorkspacesAction"))
    connect(ws, &QMenu::aboutToShow, this, [this, ws] {
      ws->clear();
      const QStringList names = workspaceNames();
      for (const QString & n : names)
      {
        QAction * a = ws->addAction(QIcon::fromTheme("preferences-desktop"), n);
        a->setToolTip(tr("Open workspace"));
        connect(a, &QAction::triggered, this, [this, n] { openWorkspace(n); });
      }
      if (names.isEmpty())
        ws->addAction(tr("(empty)"))->setEnabled(false);
    });

  if (QMenu * opened = FUi->runtimeMenu("OpenedTabsAction"))
    connect(opened, &QMenu::aboutToShow, this, [this, opened] { fillOpenedTabsMenu(opened); });

  // Karty > Kolor: kolor bieżącej karty (ColorMenuAction, CreateSessionColorMenu)
  if (QMenu * color = FUi->runtimeMenu("ColorMenuAction2"))
    connect(color, &QMenu::aboutToShow, this, [this, color] {
      color->clear();
      if (!FCurrent) return;
      QMenu * m = SessionColor::createMenu(color, FCurrent->Data.optionInt("Color", 0), [this](int c) {
        if (!FCurrent) return;
        FCurrent->Data.setOption("Color", c ? QString::number(c) : QString());
        applySessionLook();
        rebuildTabs();
      });
      color->addActions(m->actions());
    });

  // "Edytuj ▸" na przyciskach pasków (paneli i – w Explorerze – okna)
  for (FilePanel * panel : {FLocal, FRemote})
  {
    QAction * edit = FUi->action(panel == FLocal ? "LocalEditAction2" : "RemoteEditAction2");
    QList<QToolButton *> buttons = panel->findChildren<QToolButton *>();
    for (QToolBar * tb : findChildren<QToolBar *>(Qt::FindDirectChildrenOnly))
      buttons += tb->findChildren<QToolButton *>();
    for (QToolButton * b : std::as_const(buttons))
      if (b->defaultAction() == edit && !b->menu())
      {
        auto * menu = new QMenu(b);
        connect(menu, &QMenu::aboutToShow, this, [this, menu, panel] { fillEditMenu(menu, panel); });
        b->setMenu(menu);
        b->setPopupMode(QToolButton::MenuButtonPopup);
      }
  }
  if (QMenu * filesEdit = FUi->runtimeMenu("CurrentEditAction"))
    connect(filesEdit, &QMenu::aboutToShow, this, [this, filesEdit] { fillEditMenu(filesEdit, nullptr); });

  for (const auto & [name, file] : {std::pair{"CustomCommandsFileAction", true}, std::pair{"CustomCommandsNonFileAction", false}})
    if (QMenu * m = FUi->runtimeMenu(name))
      connect(m, &QMenu::aboutToShow, this, [this, m, file = file] { fillCustomCommandsMenu(m, file); });
}

// UPD z TNonVisualDataModule: polecenia sesji tylko przy połączeniu; nieobsługiwane – wyszarzone
void MainWindow::updateSessionActions()
{  updateCommandLine();

  const bool session = FCurrent != nullptr && !FCurrent->Local;
  for (const char * a : {"CloseTabAction", "DuplicateTabAction", "RenameTabAction"})
    if (QAction * act = FUi->action(a))
      act->setEnabled(FCurrent != nullptr);
  for (const char * a : {"DisconnectSessionAction",
                         "ReconnectSessionAction", "SaveCurrentSessionAction2", "FileSystemInfoAction", "PuttyAction",
                         "SessionGenerateUrlAction2", "FileGenerateUrlAction2", "SaveWorkspaceAction",
                         "SynchronizeBrowsingAction2", "RemotePathToClipboardAction2", "SynchronizeAction"})
    if (QAction * act = FUi->action(a))
      act->setEnabled(session);
  // FullSynchronizeAction2: IsLocalBrowserMode() || HasTerminal
  if (QAction * act = FUi->action("FullSynchronizeAction2"))
    act->setEnabled(session || (FCurrent && FCurrent->Local));
  if (QMenu * color = FUi->runtimeMenu("ColorMenuAction2"))
    color->setEnabled(session);
  // Blokowanie (fcLocking): sesja WebDAV
  for (const char * a : {"LockAction", "UnlockAction"})
    if (QAction * act = FUi->action(a))
      act->setEnabled(session && FSftp && FSftp->sessionInfo().Locking);
  // OtherDirAction: tylko gdy oba panele są lokalne (IsLocalBrowserMode)
  {
    const bool localBrowser = FRemote->fileSystem() && FRemote->fileSystem()->isLocal();
    for (const char * a : {"LocalOtherDirAction", "RemoteOtherDirAction"})
      if (QAction * act = FUi->action(a))
        act->setEnabled(localBrowser);
  }
  // CanPrivateKeyUpload: tylko SFTP (katalog domowy i authorized_keys przez SFTP)
  if (QAction * act = FUi->action("PrivateKeyUploadAction"))
    act->setEnabled(session && (FProtocol == fsSFTP || FProtocol == fsSFTPonly));
  // CanChangePassword (fcChangePassword): w WinSCP tylko SSH i nie dla OpenSSH/ProFTPD, które żądania
  // zmiany hasła nie obsługują; libssh tego żądania nie wysyła – zmiana hasła działa przy wygasłym haśle
  if (QAction * act = FUi->action("ChangePasswordAction"))
  {
    act->setEnabled(false);
    const QString impl = session && FSftp ? FSftp->sessionInfo().SshImplementation : QString();
    act->setToolTip(impl.startsWith("OpenSSH", Qt::CaseInsensitive) || impl.contains("ProFTPD", Qt::CaseInsensitive) ||
                    !(FProtocol == fsSFTP || FProtocol == fsSFTPonly || FProtocol == fsSCPonly)
                      ? tr("The server does not support changing the password.")
                      : tr("An expired password is changed when logging in."));
  }
  if (!session && FSyncBrowsing)
  {
    FSyncBrowsing = false;
    if (QAction * a = FUi->action("SynchronizeBrowsingAction2"))
      a->setChecked(false);
  }
}

// TCustomScpExplorerForm::SynchronizeBrowsing: wejście do podkatalogu albo do nadrzędnego
// w jednym panelu powtarzane w drugim
void MainWindow::syncBrowse(FilePanel * from)
{
  const int side = from == FLocal ? 0 : 1;
  const QString previous = FLastPath[side];
  const QString now = from->model()->path();
  FLastPath[side] = now;
  if (!FSyncBrowsing || FSyncing || previous.isEmpty() || previous == now)
    return;
  FilePanel * other = from == FLocal ? FRemote : FLocal;
  const QString otherPath = other->model()->path();
  QString target;
  auto parentOf = [](const QString & p) {
    const int slash = int(p.lastIndexOf('/'));
    return slash <= 0 ? QStringLiteral("/") : p.left(slash);
  };
  if (parentOf(now) == previous)
    target = FileSystem::join(otherPath, now.mid(now.lastIndexOf('/') + 1));
  else if (parentOf(previous) == now)
    target = parentOf(otherPath);
  else
    return;   // inny skok – bez zmiany drugiego panelu
  FSyncing = true;
  other->navigate(target);
  FLastPath[other == FLocal ? 0 : 1] = target;
  QTimer::singleShot(0, this, [this] { FSyncing = false; });
}

// Przestrzenie robocze w WinSCP.ini: strony "Nazwa/0000", "Nazwa/0001"… z IsWorkspace=1;
// strona zapisana jako strona ma też Link (jej nazwa), katalogi z karty
QStringList MainWindow::workspaceNames()
{
  QStringList out;
  for (const SessionData & s : SiteStore::load())
    if (s.optionBool("IsWorkspace", false) && s.Name.contains('/'))
    {
      const QString ws = s.Name.section('/', 0, -2);
      if (!out.contains(ws))
        out << ws;
    }
  out.sort(Qt::CaseInsensitive);
  return out;
}

void MainWindow::saveWorkspace(const QString & presetName, bool savePasswordsPreset)
{
  if (FSessions.isEmpty())
    return;
  QString ws = presetName;
  bool savePasswords = savePasswordsPreset;
  if (ws.isEmpty())
  {
  CustomDialog d(this, tr("Save workspace as"));
  QComboBox * name = d.addCombo(tr("&Save workspace as:"));
  name->setEditable(true);
  name->addItems(workspaceNames());
  name->setEditText(tr("My Workspace"));   // NEW_WORKSPACE
  QCheckBox * passwords = d.addCheck(config().UseMasterPassword ? tr("Save &passwords (protected by master password)")
                                                                : tr("Save &passwords (not recommended)"));
  d.CanSubmit = [name] { return !name->currentText().trimmed().isEmpty(); };
  QObject::connect(name, &QComboBox::editTextChanged, &d, [&d] { d.change(); });
  if (d.run() != QDialog::Accepted)
    return;
  ws = name->currentText().trimmed();
  savePasswords = passwords->isChecked();
  }
  if (savePasswords && config().UseMasterPassword && config().masterPassword(true).isEmpty())
    return;
  // Zastąpienie istniejącej przestrzeni o tej nazwie
  for (const SessionData & s : SiteStore::load())
    if (s.Name.startsWith(ws + "/") && s.optionBool("IsWorkspace", false))
      SiteStore::removeSite(s.Name);
  if (FCurrent)
  {
    FCurrent->LocalPath = FLocal->model()->path();
    FCurrent->RemotePath = FRemote->model()->path();
  }
  int index = 0;
  for (SessionTab * t : std::as_const(FSessions))
  {
    if (t->Local)
      continue;   // przestrzeń robocza – tylko sesje zdalne
    SessionData d2 = t->Session;
    const QString siteName = t->Data.Name;
    d2.Name = ws + "/" + QString::number(index++, 16).toUpper().rightJustified(4, '0');
    d2.RemoteDirectory = t->RemotePath;
    d2.LocalDirectory = t->LocalPath;
    d2.setOption("IsWorkspace", "1");
    d2.setOption("NameOverride", t->Data.sessionName());
    if (!siteName.isEmpty())
      d2.setOption("Link", siteName);
    d2.storePasswords(savePasswords, savePasswords && config().UseMasterPassword ? config().masterPassword(false) : QString());
    if (!SiteStore::saveSite(d2))
    {
      MessageDlg::operationError(this, tr("Cannot write to \"%1\".").arg(SiteStore::path()));
      return;
    }
  }
}

void MainWindow::openWorkspace(const QString & ws)
{
  const QList<SessionData> sites = SiteStore::load();
  // WorkspaceConnectAll wyłączone (domyślnie, jak w WinSCP): łączy się pierwsza sesja, pozostałe karty
  // łączą się po przełączeniu na nie
  QList<SessionData> toOpen;
  for (const SessionData & s : sites)
  {
    if (!s.Name.startsWith(ws + "/") || !s.optionBool("IsWorkspace", false))
      continue;
    SessionData d = s;
    // Link: aktualne ustawienia zapisanej strony, katalogi z przestrzeni roboczej
    const QString link = s.option("Link");
    for (const SessionData & site : sites)
      if (!link.isEmpty() && site.Name == link && !site.optionBool("IsWorkspace", false))
      {
        d = site;
        d.RemoteDirectory = s.RemoteDirectory;
        d.LocalDirectory = s.LocalDirectory;
        break;
      }
    if (d.Name == s.Name)
      d.Name = s.option("NameOverride");   // karta z nazwą sesji, nie "0000"
    toOpen << d;
  }
  QList<SessionTab *> placeholders;
  for (const SessionData & d : std::as_const(toOpen))
  {
    auto * t = new SessionTab;
    t->Pending = true;
    t->Data = d;
    t->Session = d;
    t->Protocol = d.Protocol;
    t->RemotePath = d.RemoteDirectory;
    t->LocalPath = d.LocalDirectory;
    FSessions << t;
    placeholders << t;
  }
  rebuildTabs();
  for (int n = 0; n < placeholders.size(); ++n)
    if (n == 0 || config().WorkspaceConnectAll)
    {
      placeholders[n]->Connecting = true;
      openSession(placeholders[n]->Data, placeholders[n]);
    }
}

// "Otwórz w PuTTY": w Linuksie ssh w emulatorze terminala w bieżącym katalogu zdalnym
void MainWindow::openInTerminal()
{
  if (!FCurrent)
    return;
  const SessionData & d = FCurrent->Data;
  // PuttyPath (Preferencje > Aplikacje): własne polecenie terminala z wzorcami poleceń własnych
  // (!@ host, !U użytkownik, !# port, !K klucz, !/ katalog zdalny, !N nazwa sesji)
  if (!config().PuttyPath.trimmed().isEmpty())
  {
    const CustomCommandData data = CustomCommandData::fromSession(FCurrent->Session);
    const QString command = CustomCommand::fileCommand(config().PuttyPath, CustomCommand::Local, data,
                                                       FRemote->model()->path(), QString(), QString(),
                                                       FLocal->model()->path());
    if (!QProcess::startDetached("/bin/sh", {"-c", command}, QDir::homePath()))
      MessageDlg::operationError(this, tr("Cannot execute '%1'.").arg(command));
    return;
  }
  // OpenSessionInPutty: PuTTY (natywny na Linuksie) z parametrami sesji, gdy jest zainstalowany
  const bool sshProtocol = FProtocol == fsSFTP || FProtocol == fsSFTPonly || FProtocol == fsSCPonly;
  if (const QString putty = QStandardPaths::findExecutable("putty"); !putty.isEmpty() && sshProtocol)
  {
    const SessionData & full = FCurrent->Session;   // z odszyfrowanym hasłem
    QStringList args = {"-ssh", d.HostName};
    if (!d.UserName.isEmpty())
      args << "-l" << d.UserName;
    if (d.PortNumber != 22)
      args << "-P" << QString::number(d.PortNumber);
    if (!d.PublicKeyFile.isEmpty())
      args << "-i" << d.PublicKeyFile;
    const bool agent = d.optionBool("TryAgent", true);
    args << (agent ? "-agent" : "-noagent");
    if (agent)
      args << (d.optionBool("AgentFwd", false) ? "-A" : "-a");
    if (d.optionBool("Compression", false))
      args << "-C";
    if (d.optionInt("AddressFamily", 0) == 1)
      args << "-4";
    else if (d.optionInt("AddressFamily", 0) == 2)
      args << "-6";
    // PuttyPassword: hasło sesji (widoczne w liście procesów – dlatego domyślnie wyłączone, jak w WinSCP)
    if (config().PuttyPassword && !full.Password.isEmpty())
      args << "-pw" << full.Password;
    // Bieżący katalog zdalny: polecenie z pliku (-m) w terminalu (-t); plik usuwany po chwili
    const QString dir = FRemote->model()->path();
    QString script;
    if (!dir.isEmpty())
    {
      const QString tmp = config().uniqueTemporaryDir();
      script = tmp + "/putty-command";
      QFile f(script);
      if (!tmp.isEmpty() && f.open(QIODevice::WriteOnly))
      {
        f.write(QString("cd '%1' 2>/dev/null; exec \"$SHELL\" -l\n").arg(QString(dir).replace("'", "'\\''")).toUtf8());
        f.close();
        args << "-t" << "-m" << script;
        QTimer::singleShot(30000, this, [tmp] { QDir(tmp).removeRecursively(); });
      }
    }
    if (!QProcess::startDetached(putty, args))
      MessageDlg::operationError(this, tr("Cannot execute '%1'.").arg(putty));
    return;
  }
  QStringList ssh = {"ssh", "-p", QString::number(d.PortNumber)};
  if (!d.PublicKeyFile.isEmpty())
    ssh << "-i" << d.PublicKeyFile;
  ssh << (d.UserName.isEmpty() ? d.HostName : d.UserName + "@" + d.HostName);
  const QString dir = FRemote->model()->path();
  if (FProtocol == fsSFTP || FProtocol == fsSFTPonly || FProtocol == fsSCPonly)
    ssh << "-t" << QString("cd '%1' 2>/dev/null; exec \"$SHELL\" -l").arg(QString(dir).replace("'", "'\\''"));
  // Emulator terminala: $TERMINAL, xdg-terminal-exec, potem znane (z ich sposobem przekazania polecenia)
  QList<QPair<QString, QStringList>> terminals;
  if (!qEnvironmentVariable("TERMINAL").isEmpty())
    terminals << qMakePair(qEnvironmentVariable("TERMINAL"), QStringList{"-e"});
  terminals << qMakePair(QString("xdg-terminal-exec"), QStringList{}) << qMakePair(QString("ptyxis"), QStringList{"--"})
            << qMakePair(QString("kgx"), QStringList{"--"}) << qMakePair(QString("gnome-terminal"), QStringList{"--"})
            << qMakePair(QString("konsole"), QStringList{"-e"}) << qMakePair(QString("xfce4-terminal"), QStringList{"-x"})
            << qMakePair(QString("x-terminal-emulator"), QStringList{"-e"}) << qMakePair(QString("xterm"), QStringList{"-e"});
  for (const auto & [program, sep] : terminals)
    if (!QStandardPaths::findExecutable(program).isEmpty() && QProcess::startDetached(program, sep + ssh))
      return;
  MessageDlg::warning(this, tr("Cannot find a terminal emulator. Set the TERMINAL environment variable."));
}

// ---------------------------------------------------------------------------
// Paski narzędzi (TNonVisualDataModule: Commander*BandAction, StatusBarAction, SessionsTabsAction,
// LockToolbarsAction, SelectiveToolbarTextAction, ToolbarIconSize*Action)

namespace {
struct Band { const char * Action; const char * Toolbar; int Panel; };   // Panel: 0 okno, 1 lokalny, 2 zdalny
const Band Bands[] = {
  {"CommanderCommandsBandAction", "CommandsToolbar", 0}, {"CommanderPreferencesBandAction", "PreferencesToolbar", 0},
  {"CommanderTransferBandAction", "TransferToolbar", 0}, {"CommanderUpdatesBandAction", "UpdatesToolbar", 0},
  {"CommanderSessionBandAction2", "SessionToolbar2", 0}, {"CommanderSortBandAction", "SortToolbar", 0},
  {"ToolBar2Action", "Toolbar2Toolbar", 0}, {"CommandLinePanelAction", "CommandLineToolbar", 0},
  {"CommanderLocalHistoryBandAction2", "LocalHistoryToolbar", 1}, {"CommanderLocalNavigationBandAction2", "LocalNavigationToolbar", 1},
  {"CommanderLocalFileBandAction2", "LocalFileToolbar", 1}, {"CommanderLocalSelectionBandAction2", "LocalSelectionToolbar", 1},
  {"CommanderRemoteHistoryBandAction2", "RemoteHistoryToolbar", 2}, {"CommanderRemoteNavigationBandAction2", "RemoteNavigationToolbar", 2},
  {"CommanderRemoteFileBandAction2", "RemoteFileToolbar", 2}, {"CommanderRemoteSelectionBandAction2", "RemoteSelectionToolbar", 2},
  // Explorer (Explorer*BandAction)
  {"ExplorerAddressBandAction", "AddressToolbar", 0}, {"ExplorerToolbarBandAction", "ButtonsToolbar", 0},
  {"ExplorerSelectionBandAction", "SelectionToolbar", 0}, {"ExplorerSessionBandAction2", "SessionToolbar2", 0},
  {"ExplorerPreferencesBandAction", "PreferencesToolbar", 0}, {"ExplorerSortBandAction", "SortToolbar", 0},
  {"ExplorerUpdatesBandAction", "UpdatesToolbar", 0}, {"ExplorerTransferBandAction", "TransferToolbar", 0},
  {"CommanderCustomCommandsBandAction", "CustomCommandsToolbar", 0},
  {"ExplorerCustomCommandsBandAction", "CustomCommandsToolbar", 0},
};
}

QToolBar * MainWindow::toolbarByName(const QString & name) const
{
  for (QWidget * w : {static_cast<QWidget *>(const_cast<MainWindow *>(this)), static_cast<QWidget *>(FLocal),
                      static_cast<QWidget *>(FRemote)})
    if (auto * tb = w->findChild<QToolBar *>(name))
      return tb;
  return nullptr;
}

// Widoczność pasków (TuxSCPToolbars) – osobno dla Commandera i Explorera; paski, których w bieżącym
// interfejsie nie ma (albo panele ukryte w Explorerze), zachowują zapisany stan
void MainWindow::saveToolbarsVisibility()
{
  QString & setting = FExplorer ? config().ExplorerToolbarsVisibility : config().ToolbarsVisibility;
  QStringList items;
  QSet<QString> done;
  for (const Band & b : Bands)
    if (QToolBar * tb = toolbarByName(b.Toolbar); tb && !(FExplorer && b.Panel != 0) && !done.contains(b.Toolbar))
    {
      items << QString("%1=%2").arg(b.Toolbar).arg(tb->isVisibleTo(tb->parentWidget()) ? 1 : 0);
      done.insert(b.Toolbar);
    }
  for (const QString & item : setting.split(',', Qt::SkipEmptyParts))
    if (!done.contains(item.section('=', 0, 0)))
      items << item;
  setting = items.join(',');
}

// Przełączniki pasków (Commander*/Explorer*BandAction) i zapisana widoczność. Połączenia mają kontekst
// paska, więc znikają z paskiem okna przy przebudowie; paski paneli są podłączane tylko raz.
void MainWindow::connectBands()
{
  const QString & setting = FExplorer ? config().ExplorerToolbarsVisibility : config().ToolbarsVisibility;
  for (const QString & item : setting.split(',', Qt::SkipEmptyParts))
    if (QToolBar * tb = toolbarByName(item.section('=', 0, 0)))
    {
      const bool panelBar = tb->parentWidget() == FLocal || tb->parentWidget() == FRemote;
      if (!(FExplorer && panelBar))
        tb->setVisible(item.section('=', 1) == "1");
    }
  for (const Band & b : Bands)
  {
    QAction * a = FUi->action(b.Action);
    QToolBar * tb = toolbarByName(b.Toolbar);
    if (!a || !tb)
      continue;
    a->setCheckable(true);
    a->setChecked(tb->isVisibleTo(tb->parentWidget()));
    const QByteArray key = QByteArray("band_") + b.Action;   // ta sama nazwa paska w Commanderze i Explorerze
    if (tb->property(key.constData()).toBool())
      continue;
    tb->setProperty(key.constData(), true);
    connect(a, &QAction::triggered, tb, [this, tb](bool on) {
      tb->setVisible(on);
      saveToolbarsVisibility();
    });
    connect(tb, &QToolBar::visibilityChanged, a, [a, tb] { a->setChecked(tb->isVisibleTo(tb->parentWidget())); });
  }
}

void MainWindow::connectToolbarActions()
{
  connectBands();
  // Pasek menu (CommanderMenuBandAction/ExplorerMenuBandAction, w WinSCP pasek "MenuToolbar"):
  // widoczność zapisana jak pozostałe paski
  {
    QString & setting = FExplorer ? config().ExplorerToolbarsVisibility : config().ToolbarsVisibility;
    bool visible = true;
    for (const QString & item : setting.split(',', Qt::SkipEmptyParts))
      if (item.section('=', 0, 0) == "MenuToolbar")
        visible = item.section('=', 1) != "0";
    menuBar()->setVisible(visible);
    if (QAction * act = FUi->action(FExplorer ? "ExplorerMenuBandAction" : "CommanderMenuBandAction"))
    {
      act->setCheckable(true);
      act->setChecked(visible);
      if (!act->property("menuband").toBool())
      {
        act->setProperty("menuband", true);
        connect(act, &QAction::triggered, this, [this](bool on) {
          menuBar()->setVisible(on);
          QString & s = FExplorer ? config().ExplorerToolbarsVisibility : config().ToolbarsVisibility;
          QStringList items;
          for (const QString & item : s.split(',', Qt::SkipEmptyParts))
            if (item.section('=', 0, 0) != "MenuToolbar")
              items << item;
          items << QString("MenuToolbar=%1").arg(on ? 1 : 0);
          s = items.join(',');
        });
      }
    }
  }
  // Paski stanu i karty
  auto toggle = [this](const char * name, bool & setting, std::function<void(bool)> apply) {
    apply(setting);
    if (QAction * a = FUi->action(name))
    {
      a->setCheckable(true);
      a->setChecked(setting);
      connect(a, &QAction::toggled, this, [&setting, apply](bool on) {
        setting = on;
        apply(on);
      });
    }
  };
  toggle("StatusBarAction", config().StatusBar, [this](bool on) { statusBar()->setVisible(on); });
  toggle("LocalStatusBarAction2", config().LocalStatusBar, [this](bool on) { FLocal->setStatusBarVisible(on); });
  toggle("RemoteStatusBarAction2", config().RemoteStatusBar, [this](bool on) { FRemote->setStatusBarVisible(on); });
  toggle("SessionsTabsAction2", config().SessionsTabs, [this](bool on) { FTabs->setVisible(on); });
  toggle("LockToolbarsAction", config().LockToolbars, [this](bool) { applyToolbarLook(); });
  toggle("SelectiveToolbarTextAction", config().SelectiveToolbarText, [this](bool) { applyToolbarLook(); });
  // Rozmiar ikon pasków: normalne / duże / bardzo duże
  auto * sizes = new QActionGroup(this);
  const char * const sizeActions[] = {"ToolbarIconSizeNormalAction", "ToolbarIconSizeLargeAction", "ToolbarIconSizeVeryLargeAction"};
  for (int i = 0; i < 3; ++i)
    if (QAction * a = FUi->action(sizeActions[i]))
    {
      a->setCheckable(true);
      a->setChecked(config().LargerToolbar == i);
      sizes->addAction(a);
      connect(a, &QAction::triggered, this, [this, i] {
        config().LargerToolbar = i;
        applyToolbarLook();
      });
    }
  applyToolbarLook();
}

void MainWindow::applyToolbarLook()
{
  const int px = config().LargerToolbar == 2 ? 32 : config().LargerToolbar == 1 ? 24 : 16;
  QList<QToolBar *> bars = findChildren<QToolBar *>();
  for (QToolBar * tb : std::as_const(bars))
  {
    tb->setIconSize(QSize(px, px));
    // Pasek ścieżki i kolejki są stałe (TBX: ToolbarsLayout bez przesuwania)
    if (!FQueuePanel || !FQueuePanel->isAncestorOf(tb))
      tb->setMovable(!config().LockToolbars);
    for (QToolButton * b : tb->findChildren<QToolButton *>())
    {
      b->setIconSize(QSize(px, px));
      if (b->property("selectiveText").toBool())
        b->setToolButtonStyle(config().SelectiveToolbarText ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    }
  }
}

// Prawy przycisk na paskach okna: przyciski okna i panele (CommanderBarPopup)
QMenu * MainWindow::createPopupMenu()
{
  auto * menu = new QMenu(this);
  // "Menu" – inaczej ukrytego paska menu nie dałoby się przywrócić (w WinSCP tylko w Widok > Paski narzędzi)
  if (QAction * act = FUi->action(FExplorer ? "ExplorerMenuBandAction" : "CommanderMenuBandAction"))
    menu->addAction(act);
  if (FExplorer)   // ExplorerBarPopup
  {
    for (const char * a : {"ExplorerAddressBandAction", "ExplorerToolbarBandAction", "ExplorerSelectionBandAction",
                           "ExplorerSessionBandAction2", "ExplorerPreferencesBandAction", "ExplorerSortBandAction",
                           "ExplorerUpdatesBandAction", "ExplorerTransferBandAction", "ExplorerCustomCommandsBandAction"})
      if (QAction * act = FUi->action(a))
        menu->addAction(act);
  }
  else
  {
    for (const char * a : {"CommanderCommandsBandAction", "CommanderSessionBandAction2", "CommanderPreferencesBandAction",
                           "CommanderSortBandAction", "CommanderTransferBandAction", "CommanderUpdatesBandAction",
                           "CommanderCustomCommandsBandAction"})
      if (QAction * act = FUi->action(a))
        menu->addAction(act);
    menu->addSeparator();
    for (const auto & [title, panel] : {std::pair{tr("&Left Panel"), FLocal}, std::pair{tr("&Right Panel"), FRemote}})
      if (QMenu * sub = panel->createPopupMenu())
      {
        sub->setTitle(title);
        sub->setParent(menu, sub->windowFlags());
        menu->addMenu(sub);
      }
  }
  menu->addSeparator();
  for (const char * a : {"LockToolbarsAction", "SelectiveToolbarTextAction"})
    if (QAction * act = FUi->action(a))
      menu->addAction(act);
  if (QAction * normal = FUi->action("ToolbarIconSizeNormalAction"))
  {
    QMenu * sizes = menu->addMenu(FUi->action("ToolbarIconSizeAction") ? FUi->action("ToolbarIconSizeAction")->text()
                                                                         : tr("Toolbar Icons Size"));
    sizes->addAction(normal);
    for (const char * a : {"ToolbarIconSizeLargeAction", "ToolbarIconSizeVeryLargeAction"})
      if (QAction * act = FUi->action(a))
        sizes->addAction(act);
  }
  return menu;
}

// Karty > Otwarte karty: lista kart z zaznaczoną bieżącą
void MainWindow::fillOpenedTabsMenu(QMenu * menu)
{
  menu->clear();
  auto * group = new QActionGroup(menu);
  for (SessionTab * t : std::as_const(FSessions))
  {
    QAction * a = menu->addAction(FTabs->tabIcon(int(FSessions.indexOf(t))), FTabs->tabText(int(FSessions.indexOf(t))));
    a->setCheckable(true);
    a->setChecked(t == FCurrent);
    group->addAction(a);
    connect(a, &QAction::triggered, this, [this, t] { if (FSessions.contains(t)) switchToSession(t); });
  }
}

// Wklejanie plików: z panelu tego programu (format wewnętrzny) albo pliki lokalne (text/uri-list)
void MainWindow::pasteFromClipboard()
{
  if (!FActive)
    return;
  const QMimeData * mime = QApplication::clipboard()->mimeData();
  if (!mime)
    return;
  const QString target = FActive->model()->path();
  QStringList sources;
  bool fromRemote = false;
  if (mime->hasFormat(FilePanel::MimeType))
  {
    const QJsonObject o = QJsonDocument::fromJson(mime->data(FilePanel::MimeType)).object();
    fromRemote = o["side"].toInt() == FilePanel::Remote;
    for (const QJsonValue & n : o["names"].toArray())
      sources << FileSystem::join(o["dir"].toString(), n.toString());
  }
  else if (mime->hasUrls())
    for (const QUrl & u : mime->urls())
      if (u.isLocalFile())
        sources << u.toLocalFile();
  if (sources.isEmpty())
    return;
  const bool toRemote = FActive == FRemote && FSftp;
  if (fromRemote && toRemote)
  {
    remoteTransferFiles(sources, false);   // zdalne → zdalne: duplikowanie
    return;
  }
  transfer(toRemote, sources, target, false);
}

// TScpCommanderForm::UpdateControls przy IsLocalBrowserMode: przyciski Wyślij/Pobierz (i z usunięciem)
// dostają podpis i ikonę LocalLocalCopy/Move (lewy panel) i LocalOtherCopy/Move (prawy), kolejka ukryta
void MainWindow::applyLocalBrowserMode(bool on)
{
  static const QList<QPair<const char *, const char *>> swaps = {
    {"LocalCopyAction", "LocalLocalCopyAction"}, {"LocalMoveAction", "LocalLocalMoveAction"},
    {"RemoteCopyAction", "LocalOtherCopyAction"}, {"RemoteMoveAction", "LocalOtherMoveAction"},
    {"LocalCopyFocusedAction", "LocalLocalCopyFocusedAction"}, {"LocalMoveFocusedAction", "LocalLocalMoveFocusedAction"},
    {"RemoteCopyFocusedAction", "LocalOtherCopyAction"}, {"RemoteMoveFocusedAction", "LocalOtherMoveAction"}};
  for (const auto & [name, local] : swaps)
  {
    QAction * a = FUi->action(name);
    QAction * l = FUi->action(local);
    if (!a || !l)
      continue;
    if (!FRemoteModeLook.contains(name))
      FRemoteModeLook.insert(name, {a->text(), a->toolTip(), a->statusTip(), a->icon()});
    const ActionLook look = on ? ActionLook{l->text(), l->toolTip(), l->statusTip(), l->icon()} : FRemoteModeLook.value(name);
    a->setText(look.Text);
    a->setToolTip(look.ToolTip);
    a->setStatusTip(look.StatusTip);
    a->setIcon(look.Icon);
  }
  // Kopiowanie w tle / na pierwszym planie – tylko z sesją
  for (const char * n : {"LocalCopyNonQueueAction", "LocalCopyQueueAction", "RemoteCopyNonQueueAction",
                         "RemoteCopyQueueAction", "LocalCopyFocusedNonQueueAction", "LocalCopyFocusedQueueAction",
                         "RemoteCopyFocusedNonQueueAction", "RemoteCopyFocusedQueueAction"})
    if (QAction * a = FUi->action(n))
      a->setVisible(!on);
  for (const char * n : {"QueueToggleShowAction", "QueueShowAction", "QueueHideWhenEmptyAction", "QueueHideAction"})
    if (QAction * a = FUi->action(n))
      a->setEnabled(!on);
  if (on)
    setQueueVisible(false);
}

// TScpCommanderForm::LocalLocalCopy: okno CopyLocal (gdy ConfirmTransferring), kopia, odświeżenie paneli
void MainWindow::localLocalCopy(const QStringList & sources, const QString & targetDir, bool move, bool dragDrop)
{
  QString dir = targetDir, mask = QStringLiteral("*.*");
  if (confirmTransfer(dragDrop))
  {
    bool doNotShow = false;
    if (!LocalCopy::dialog(this, move, sources, dir, mask, doNotShow))
      return;
    if (doNotShow)   // HandleDoNotShowCopyDialogAgain
    {
      config().ConfirmTransferring = false;
      config().save();
    }
  }
  for (FilePanel * p : {FLocal, FRemote})
    if (sources.contains(FileSystem::join(p->model()->path(), sources.value(0).section('/', -1))))
      p->saveSelectedNames();
  LocalCopy::run(this, sources, dir, mask, move);
  FLocal->refresh();
  FRemote->refresh();
}

bool MainWindow::waitQueueItem(TransferQueue * queue, int id)
{
  bool ok = false;
  QMetaObject::Connection c = connect(queue, &TransferQueue::itemFinished, this,
                                      [&](int i, bool, const QString &, const QString & error, bool canceled, bool) {
    if (i == id) ok = error.isEmpty() && !canceled;
  });
  ProgressDialog progress(queue, id, this);
  if (queue->item(id))
    progress.exec();
  disconnect(c);
  return ok;
}

// TCustomScpExplorerForm::RemoteTransferFiles: na serwerze (cp/COPY/kopia obiektów, przeniesienie przez
// zmianę nazwy) albo przez lokalną kopię tymczasową (pobranie i wysłanie – także do innej sesji)
void MainWindow::remoteTransferFiles(const QStringList & sources, bool move)
{
  if (!FCurrent || FCurrent->Local || !FSftp || sources.isEmpty())
    return;
  QString dir = FRemote->model()->path();
  QString mask = sources.size() == 1 ? sources.first().section('/', -1) : QStringLiteral("*.*");
  const bool multi = sources.size() > 1;
  auto finish = [this](int opId) {
    auto * c = new QMetaObject::Connection;
    *c = connect(FSftp, &FileSystem::operationFinished, this, [this, opId, c](int id, const QString & error) {
      if (id != opId)
        return;
      disconnect(*c);
      delete c;
      if (!error.isEmpty())
        MessageDlg::operationError(this, error);
      FRemote->refresh();
    });
  };
  if (move)
  {
    if (!RemoteTransfer::moveDialog(this, multi, dir, mask))
      return;
    FRemote->saveSelectedNames();
    finish(FSftp->remoteTransfer(sources, dir, mask, true));
    return;
  }
  QStringList names, dirs;
  QList<SessionTab *> tabs;
  for (SessionTab * t : std::as_const(FSessions))
    if (!t->Local && t->Fs)
    {
      tabs << t;
      names << tabCaption(t);
      dirs << (t == FCurrent ? FRemote->model()->path() : t->RemotePath);
    }
  const int current = int(tabs.indexOf(FCurrent));
  const bool allowDirect = FSftp->sessionInfo().RemoteCopy;
  int session = current;
  bool direct = allowDirect;
  if (!RemoteTransfer::copyDialog(this, names, dirs, current, allowDirect, multi, session, dir, mask, direct))
    return;
  FRemote->saveSelectedNames();
  SessionTab * target = tabs.value(session, FCurrent);
  if (target == FCurrent && direct)
  {
    finish(FSftp->remoteTransfer(sources, dir, mask, false));
    return;
  }
  // Kopia tymczasowa: pobranie bieżącą kolejką, wysłanie kolejką sesji docelowej (TemporarilyDownloadFiles)
  const QString temp = config().uniqueTemporaryDir();
  CopyParam params = config().currentCopyParam();
  params.OperationMask.clear();
  if (waitQueueItem(FQueue, FQueue->add(false, sources, temp, false, true, &params)))
  {
    QStringList local;
    for (const QFileInfo & e : QDir(temp).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
      local << e.filePath();
    if (target != FCurrent)
      switchToSession(target);   // TTerminalManager::ActiveSession = Session
    params.OperationMask = mask;
    if (!local.isEmpty())
      waitQueueItem(target->Queue, target->Queue->add(true, local, dir, false, true, &params));
    FRemote->refresh();
  }
  QDir(temp).removeRecursively();
}

// QueuePopup z NonVisual.dfm
void MainWindow::queueContextMenu(const QPoint & pos)
{
  updateQueueActions();
  QMenu menu(this);
  auto add = [this, &menu](QMenu * m, const char * name) {
    if (QAction * a = FUi->action(name); a && a->isVisible())
      m->addAction(a);
  };
  for (const char * a : {"QueueItemQueryAction", "QueueItemErrorAction", "QueueItemPromptAction"})
    add(&menu, a);
  menu.addSeparator();
  for (const char * a : {"QueueItemExecuteAction", "QueueItemPauseAction", "QueueItemResumeAction", "QueueItemDeleteAction"})
    add(&menu, a);
  // QueuePopupSpeedComboBoxItem: limit prędkości elementu (KB/s)
  const QueueItem * item = FQueue ? FQueue->item(queueSelected()) : nullptr;
  if (item && item->St != QueueItem::Done && !item->Sync)
  {
    auto * w = new QWidget(&menu);
    auto * h = new QHBoxLayout(w);
    h->setContentsMargins(28, 2, 6, 2);
    h->addWidget(new QLabel(tr("Speed (KB/s):"), w));
    auto * combo = new QComboBox(w);
    combo->setEditable(true);
    combo->addItem(CopyParam::speedText(0));
    for (int kb : {1024, 512, 256, 128, 64, 32, 16, 8})
      combo->addItem(QString::number(kb));
    combo->setEditText(CopyParam::speedText(item->Params.CPSLimit));
    h->addWidget(combo, 1);
    auto apply = [this, combo, id = item->Id, &menu] {
      quint32 cps = 0;
      if (CopyParam::parseSpeed(combo->currentText(), cps) && FQueue)
        FQueue->setSpeed(id, cps);
      menu.close();
    };
    connect(combo, &QComboBox::activated, &menu, apply);
    connect(combo->lineEdit(), &QLineEdit::returnPressed, &menu, apply);
    auto * wa = new QWidgetAction(&menu);
    wa->setDefaultWidget(w);
    menu.addAction(wa);
  }
  menu.addSeparator();
  add(&menu, "QueueItemUpAction");
  add(&menu, "QueueItemDownAction");
  menu.addSeparator();
  add(&menu, "QueueEnableAction");
  QMenu * all = menu.addMenu(tr("&All"));
  all->setToolTip(tr("Mass queue management commands"));
  for (const char * a : {"QueuePauseAllAction", "QueueResumeAllAction", "QueueDeleteAllAction"})
    add(all, a);
  all->addSeparator();
  add(all, "QueueDeleteAllDoneAction");
  if (QAction * cycle = FUi->action("QueueCycleOnceEmptyAction"))
  {
    QMenu * once = menu.addMenu(cycle->icon(), cycle->text());
    for (const char * a : {"QueueIdleOnceEmptyAction", "QueueDisconnectOnceEmptyAction2", "QueueSuspendOnceEmptyAction2",
                           "QueueShutDownOnceEmptyAction2"})
      add(once, a);
  }
  QMenu * options = menu.addMenu(tr("&Options"));
  options->setToolTip(tr("Configure queue list"));
  for (const char * a : {"QueueShowAction", "QueueHideWhenEmptyAction", "QueueHideAction"})
    add(options, a);
  options->addSeparator();
  add(options, "QueueToolbarAction");
  add(options, "QueueFileListAction");
  options->addSeparator();
  add(options, "QueueResetLayoutColumnsAction");
  options->addSeparator();
  add(options, "QueuePreferencesAction");
  menu.exec(FQueueView->viewport()->mapToGlobal(pos));
}

void MainWindow::setOnceEmpty(int op)
{
  FOnceEmpty = op;
  updateQueueActions();
}

void MainWindow::setQueueShow(int show)
{
  config().QueueViewShow = show;
  config().save();
  setQueueVisible(show == 0 || (show == 1 && FQueue && !FQueue->isEmpty()));
  updateQueueActions();
}

// Terminal->CloseOnCompletion po opróżnieniu kolejki: rozłączenie (i pytanie o zamknięcie
// programu – EXIT_ON_COMPLETION / DISCONNECT_ON_COMPLETION), uśpienie albo wyłączenie komputera
void MainWindow::onQueueEmpty(SessionTab * tab)
{
  const int op = FOnceEmpty;
  setOnceEmpty(OnceIdle);   // ResetQueueOnceEmptyOperation
  if (op == OnceIdle)
    return;
  if (op == OnceShutDown)
  {
    FForceClose = true;
    close();
    QProcess::startDetached("systemctl", {"poweroff"});
    return;
  }
  closeSessionTab(tab);
  if (op == OnceSuspend)
    QProcess::startDetached("systemctl", {"suspend"});   // pytanie pojawi się po wybudzeniu
  const QString closed = tr("All background transfers were finished. Connection was closed.");
  const QString text = FSessions.isEmpty()
    ? tr("%1\n\nDo you want to close application?").arg(closed)
    : tr("%s\n\nDo you want to terminate %1 remaining session(s) and close the application?").arg(FSessions.size())
        .replace("%s", closed);
  // ConfirmExitOnCompletion: pytanie z "Nie pytaj więcej" (zaznaczone = tak i bez pytania następnym razem)
  bool yes = true;
  if (config().ConfirmExitOnCompletion)
  {
    bool never = false;
    MessageDlg::Params p;
    p.NeverAskAgainCheck = true;
    p.NeverAskAgain = &never;
    yes = MessageDlg::show(this, text, MessageDlg::Information, MessageDlg::Yes | MessageDlg::No, p) == MessageDlg::Yes;
    if (never && yes)
    {
      config().ConfirmExitOnCompletion = false;
      config().save();
    }
  }
  if (yes)
  {
    FForceClose = true;
    close();
  }
}

// Powiadomienie pulpitu (org.freedesktop.Notifications; zamiast dymka w zasobniku Windows), wg
// Preferencje > Środowisko > Powiadomienia; z ikoną zasobnika – jego dymek, gdy usługi nie ma
void MainWindow::notify(const QString & title, const QString & message)
{
  if (!config().BalloonNotifications)
    return;
  QDBusInterface notifications("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                               "org.freedesktop.Notifications", QDBusConnection::sessionBus());
  if (notifications.isValid())
  {
    notifications.asyncCall("Notify", AppName, 0u, QString("tuxscp"), title, message, QStringList(),
                            QVariantMap{{"desktop-entry", QString("tuxscp")}}, 5000);
    return;
  }
  if (FTray && FTray->isVisible())
    FTray->showMessage(title, message, QSystemTrayIcon::Information, 5000);
}

// MinimizeToTray: zminimalizowane okno znika do zasobnika (tylko gdy środowisko ma zasobnik)
void MainWindow::changeEvent(QEvent * e)
{
  QMainWindow::changeEvent(e);
  if (e->type() == QEvent::WindowStateChange && (windowState() & Qt::WindowMinimized) && config().MinimizeToTray &&
      QSystemTrayIcon::isSystemTrayAvailable())
  {
    if (!FTray)
    {
      FTray = new QSystemTrayIcon(windowIcon(), this);
      FTray->setToolTip(windowTitle());
      connect(FTray, &QSystemTrayIcon::activated, this, [this] {
        showNormal();
        activateWindow();
        FTray->hide();
      });
    }
    FTray->setToolTip(windowTitle());
    FTray->show();
    QTimer::singleShot(0, this, &QWidget::hide);
  }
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
  on("AboutAction", [this] { InfoDialogs::about(this); });
  on("FileSystemInfoAction", [this] {
    if (FSftp)
      InfoDialogs::fileSystemInfo(this, FSftp, FRemote->model()->path());
  });
  on("ReconnectSessionAction", [this] { if (FCurrent) reconnectTab(FCurrent); });
  on("PreferencesAction", [this] { showPreferences(); });
  on("FullSynchronizeAction2", [this] { synchronize(); });
  on("CompareDirectoriesAction2", [this] { compareDirectories(); });
  on("SynchronizeAction", [this] { keepUpToDate(); });
  on("NewTabAction", [this] { showLogin(); });
  on("NewRemoteTabAction", [this] { showLogin(); });
  on("SavedSessionsAction2", [this] { showLogin(); });
  on("DisconnectSessionAction", [this] { closeSession(); });
  on("CloseTabAction", [this] { closeSession(); });
  // Duplikat karty: ta sama strona w nowej karcie, w tym samym katalogu zdalnym
  on("NewLocalTabAction", [this] { newLocalTab(); });
  on("DuplicateTabAction", [this] {
    if (!FCurrent)
      return;
    if (FCurrent->Local)
    {
      newLocalTab(FLocal->model()->path(), FRemote->model()->path());
      return;
    }
    SessionData d = FCurrent->Data;
    d.RemoteDirectory = FRemote->model()->path();
    openSession(d);
  });
  // Ctrl+Tab / Ctrl+Shift+Tab: kolejna/poprzednia karta (TTerminalManager::CycleTerminals)
  for (const bool forward : {true, false})
  {
    auto * cycle = new QShortcut(QKeySequence(forward ? Qt::CTRL | Qt::Key_Tab : Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), this);
    connect(cycle, &QShortcut::activated, this, [this, forward] {
      if (FSessions.size() < 2 || !FCurrent)
        return;
      const int i = int(FSessions.indexOf(FCurrent));
      switchToSession(FSessions[(i + (forward ? 1 : -1) + FSessions.size()) % FSessions.size()]);
    });
  }
  on("LocalCopyAction", [this] { copyFiles(FLocal); });
  on("LocalCopyNonQueueAction", [this] { copyFiles(FLocal, false, 0); });
  on("LocalCopyQueueAction", [this] { copyFiles(FLocal, false, 1); });
  on("RemoteCopyAction", [this] { copyFiles(FRemote); });
  on("RemoteCopyNonQueueAction", [this] { copyFiles(FRemote, false, 0); });
  on("RemoteCopyQueueAction", [this] { copyFiles(FRemote, false, 1); });
  // Edycja: F4 = edytor wbudowany (Editor = edInternal); podmenu "Edytuj" jak w WinSCP
  on("CurrentEditAction", [this] { editFiles(FActive); });
  on("CurrentEditInternalAction", [this] { editFiles(FActive, QString()); });
  on("CurrentEditWithAction", [this] { editWith(FActive); });
  on("EditorListCustomizeAction", [this] { showPreferences("EditorSheet"); });
  on("FileColorsPreferencesAction", [this] { showPreferences("FileColorsSheet"); });
  // Menu Zaznacz (TNonVisualDataModule: SelectAction, UnselectAction, SelectAllAction, ...)
  on("SelectOneAction", [this] { if (FActive) FActive->selectCurrentItem(); });
  on("SelectAction", [this] { selectByMask(FActive, true); });
  on("UnselectAction", [this] { selectByMask(FActive, false); });
  on("SelectAllAction", [this] { if (FActive) FActive->selectAll(FilePanel::SelectAllItems); });
  on("InvertSelectionAction", [this] { if (FActive) FActive->selectAll(FilePanel::SelectInvert); });
  on("ClearSelectionAction", [this] { if (FActive) FActive->selectAll(FilePanel::SelectNone); });
  on("RestoreSelectionAction", [this] { if (FActive) FActive->restoreSelectedNames(); });
  on("SelectSameExtAction", [this] { if (FActive) FActive->selectSameExt(true); });
  on("UnselectSameExtAction", [this] { if (FActive) FActive->selectSameExt(false); });
  for (const char * a : {"LocalSelectAction2", "RemoteSelectAction2", "LocalUnselectAction2", "RemoteUnselectAction2"})
    on(a, [this, local = a[0] == 'L', select = !QByteArray(a).contains("Unselect")] { selectByMask(local ? FLocal : FRemote, select); });
  on("LocalSelectAllAction2", [this] { FLocal->selectAll(FilePanel::SelectAllItems); });
  on("RemoteSelectAllAction2", [this] { FRemote->selectAll(FilePanel::SelectAllItems); });
  on("LocalFilterAction", [this] { filterPanel(FLocal); });
  on("RemoteFilterAction", [this] { filterPanel(FRemote); });
  on("LocalEditAction2", [this] { editFiles(FLocal); });
  on("RemoteEditAction2", [this] { editFiles(FRemote); });
  on("NewFileAction", [this] { newFile(FActive); });
  on("LocalNewFileAction", [this] { newFile(FLocal); });
  on("RemoteNewFileAction", [this] { newFile(FRemote); });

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
  // Konsola (Ctrl+Shift+T) i polecenia własne: podmenu wypełniane przy otwarciu
  on("ConsoleAction", [this] { openConsole(); });
  on("CustomCommandsEnterAction", [this] { adHocCustomCommand(); });
  on("CustomCommandsEnterFocusedAction", [this] { adHocCustomCommand(); });
  on("CustomCommandsCustomizeAction", [this] { showPreferences("CustomCommandsSheet"); });
  for (const char * a : {"CustomCommandsLastAction", "CustomCommandsLastFocusedAction"})
    on(a, [this] {
      if (!FLastCustomCommand.Command.isEmpty() && customCommandState(FLastCustomCommand, 0) > 0)
        runCustomCommand(FLastCustomCommand);
    });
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
  // Zaznaczanie: VK_ADD/VK_SUBTRACT/VK_MULTIPLY tylko z klawiatury numerycznej
  keys("SelectOneAction", {Qt::Key_Insert});
  keys("SelectAction", {QKeySequence(Qt::KeypadModifier | Qt::Key_Plus)});
  keys("UnselectAction", {QKeySequence(Qt::KeypadModifier | Qt::Key_Minus)});
  keys("InvertSelectionAction", {QKeySequence(Qt::KeypadModifier | Qt::Key_Asterisk)});
  keys("SelectAllAction", {QKeySequence(Qt::CTRL | Qt::Key_A)});
  keys("ClearSelectionAction", {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L)});
  keys("RestoreSelectionAction", {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S)});
  keys("SelectSameExtAction", {QKeySequence(Qt::ALT | Qt::KeypadModifier | Qt::Key_Plus)});
  keys("UnselectSameExtAction", {QKeySequence(Qt::ALT | Qt::KeypadModifier | Qt::Key_Minus)});
  for (const char * a : {"LocalSelectAction2", "RemoteSelectAction2", "LocalUnselectAction2", "RemoteUnselectAction2",
                         "LocalSelectAllAction2", "RemoteSelectAllAction2"})
    keys(a, {});   // CloneShortcuts – tu tylko wersje Current*, by skróty nie były niejednoznaczne
  keys("LocalFilterAction", {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F)});
  keys("RemoteFilterAction", {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F)});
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
  applyShortcutScheme();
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

// Zestaw skrótów (TNonVisualDataModule::CommanderShortcuts / ExplorerShortcuts): w Commanderze
// ScpCommander.ExplorerKeyboardShortcuts zmienia Kopiuj (Ctrl+K), Odśwież (F5), Znajdź (F3), Ctrl+F4;
// interfejs Explorer ma własne skróty
void MainWindow::applyShortcutScheme()
{
  auto keys = [this](const char * name, std::initializer_list<QKeySequence> k) {
    if (QAction * a = FUi->action(name)) a->setShortcuts(QList<QKeySequence>(k));
  };
  using K = QKeySequence;
  const bool ex = !FExplorer && config().ExplorerKeyboardShortcuts;
  if (FExplorer)
  {
    keys("CurrentCreateDirAction", {K(Qt::CTRL | Qt::Key_D)});
    keys("CurrentEditAction", {K(Qt::CTRL | Qt::Key_E)});
    keys("CurrentAddEditLinkAction", {K(Qt::CTRL | Qt::ALT | Qt::Key_L)});
    keys("CurrentEditInternalAction", {});
    keys("CurrentDeleteAction", {K(Qt::Key_Delete)});
    keys("CurrentPropertiesAction", {K(Qt::ALT | Qt::Key_Return)});
    keys("RemoteCopyAction", {K(Qt::CTRL | Qt::Key_T)});
    keys("RemoteMoveAction", {K(Qt::CTRL | Qt::Key_M)});
    keys("RemoteMoveToAction", {K(Qt::CTRL | Qt::ALT | Qt::Key_M)});
    keys("RemoteRefreshAction", {K(Qt::Key_F5)});
    keys("RemoteFindFilesAction2", {K(Qt::Key_F3)});
    keys("RemotePathToClipboardAction2", {K(Qt::CTRL | Qt::SHIFT | Qt::Key_P)});
    keys("NewFileAction", {K(Qt::CTRL | Qt::SHIFT | Qt::Key_E)});
    keys("NewTabAction", {K(Qt::CTRL | Qt::Key_N)});
    keys("CloseApplicationAction2", {K(Qt::ALT | Qt::Key_F4)});
  }
  else
  {
    keys("CurrentCreateDirAction", {K(Qt::Key_F7)});
    keys("CurrentEditAction", {K(Qt::Key_F4)});
    keys("CurrentAddEditLinkAction", {K(Qt::ALT | Qt::Key_F6)});
    keys("CurrentEditInternalAction", {K(Qt::CTRL | Qt::ALT | Qt::Key_F4)});
    keys("CurrentDeleteAction", {K(Qt::Key_F8), K(Qt::Key_Delete)});
    keys("CurrentPropertiesAction", {K(Qt::Key_F9)});
    keys("RemoteCopyAction", {ex ? K(Qt::CTRL | Qt::Key_K) : K(Qt::Key_F5)});
    keys("LocalCopyAction", {ex ? K(Qt::CTRL | Qt::Key_K) : K(Qt::Key_F5)});
    keys("RemoteMoveAction", {K(Qt::Key_F6)});
    keys("RemoteMoveToAction", {K(Qt::SHIFT | Qt::Key_F6)});
    keys("RemoteRefreshAction", {ex ? K(Qt::Key_F5) : K(Qt::CTRL | Qt::Key_R)});
    keys("LocalRefreshAction", {ex ? K(Qt::Key_F5) : K(Qt::CTRL | Qt::Key_R)});
    keys("RemoteFindFilesAction2", {ex ? K(Qt::Key_F3) : K(Qt::ALT | Qt::Key_F7)});
    keys("NewFileAction", {K(Qt::SHIFT | Qt::Key_F4)});
    keys("NewTabAction", {K(Qt::CTRL | Qt::Key_T)});
    keys("CloseApplicationAction2", {K(Qt::Key_F10)});
  }
  // Ctrl+F4: sortowanie po rozszerzeniu, a przy skrótach Explorera – zamknięcie karty
  for (const char * a : {"CurrentSortByExtAction", "LocalSortByExtAction2", "RemoteSortByExtAction2"})
    keys(a, {(ex || FExplorer) ? K() : K(Qt::CTRL | Qt::Key_F4)});
  keys("CloseTabAction", (ex || FExplorer) ? std::initializer_list<K>{K(Qt::CTRL | Qt::SHIFT | Qt::Key_D), K(Qt::CTRL | Qt::Key_F4)}
                                           : std::initializer_list<K>{K(Qt::CTRL | Qt::SHIFT | Qt::Key_D)});
  FUi->updateSubmenuShortcuts();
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
  const bool ok = BookmarkDialogs::openDirectory(this, session, remote, addBookmark, local, remoteDir);
  updateBookmarkShortcuts();
  if (!ok)
    return;
  if (!local.isEmpty() && local != FLocal->model()->path())
    FLocal->navigate(local);
  if (FSftp && !remoteDir.isEmpty() && remoteDir != FRemote->model()->path())
    FRemote->navigate(remoteDir);
}

// ---------------------------------------------------------------------------
// TCustomScpExplorerForm::TransferPresetAutoSelect: pierwszy preset z pasującą regułą; bez
// pasującego – powrót do presetu wybranego wcześniej ręcznie ("domyślnego")
void MainWindow::transferPresetAutoSelect()
{
  if (!FSftp)
    return;
  const SessionData & d = FSftp->session();
  const QList<CopyParamPreset> & list = config().CopyParamList;
  int index = -1;
  for (int i = 0; i < list.size() && index < 0; ++i)
    if (list[i].ruleMatches(d.HostName, d.UserName, FRemote->model()->path(), FLocal->model()->path()))
      index = i;
  const QString previous = config().CopyParamCurrent;
  if (index < 0)
  {
    FCopyParamAutoSelected.clear();
    config().CopyParamCurrent = FCopyParamDefault;
  }
  else if (list[index].Name != FCopyParamAutoSelected)
  {
    FCopyParamAutoSelected = list[index].Name;
    config().CopyParamCurrent = list[index].Name;
  }
  if (config().CopyParamCurrent == previous)
    return;
  config().save();
  updateTransferCombos();
  // COPY_PARAM_AUTOSELECTED / COPY_PARAM_DEFAULT_CUSTOM / COPY_PARAM_DEFAULT_NORM
  const QString name = QString(config().CopyParamCurrent).remove('&');
  const QString message = index >= 0 ? tr("Transfer settings preset '%1' was automatically selected.").arg(name)
                          : config().CopyParamCurrent.isEmpty() ? tr("Returned back to default transfer settings.")
                                                                : tr("Returned back to transfer settings preset '%1'.").arg(name);
  if (!config().CopyParamAutoSelectNotice)
  {
    statusBar()->showMessage(message, 8000);   // WinSCP: notatka w rogu okna
    return;
  }
  QString info = config().currentCopyParam().infoStr("\n", copyParamAttrs(true, FProtocol));
  if (index >= 0)
    info += "\n \n" + tr("Autoselection rule:\n%1").arg(list[index].ruleInfo("\n"));
  bool never = false;
  MessageDlg::Params p;
  p.MoreMessages = info;
  p.Aliases = {{MessageDlg::Ignore, tr("&Configure...")}};
  p.NeverAskAgainCheck = true;
  p.NeverAskAgain = &never;
  const unsigned a = MessageDlg::show(this, MessageDlg::mainInstruction(message), MessageDlg::Information,
                                      MessageDlg::OK | MessageDlg::Ignore, p);
  if (never)
  {
    config().CopyParamAutoSelectNotice = false;
    config().save();
  }
  if (a == MessageDlg::Ignore)
    showPreferences("CopyParamListSheet");
}

// ---------------------------------------------------------------------------
// Konsola (TConsoleDialog): po zamknięciu panel zdalny przechodzi do katalogu z "cd" albo się odświeża
// EnsureCommandSessionFallback (PERFORM_ON_COMMAND_SESSION2): sesja SFTP nie wykonuje poleceń sama –
// polecenia idą osobnym kanałem powłoki SSH; pytanie raz na kartę, z "Nie pytaj więcej" (ConfirmCommandSession)
bool MainWindow::ensureCommandSession()
{
  if (!FCurrent || !(FProtocol == fsSFTP || FProtocol == fsSFTPonly) || FCurrent->CommandSessionConfirmed ||
      !config().ConfirmCommandSession)
    return true;
  const QString text = tr("Do you want to open a separate shell session?\n\nCurrent %1 session does not support command you "
                          "request. A separate shell session may be opened to process the command.\n \nNote: The server "
                          "must provide Unix-like shell and the shell must use same path syntax as current %2 session.")
                         .arg("SFTP", "SFTP");
  bool never = false;
  MessageDlg::Params p;
  p.NeverAskAgainCheck = true;
  p.NeverAskAgain = &never;
  const bool ok = MessageDlg::show(this, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" +
                                           text.section("\n\n", 1),
                                   MessageDlg::Confirmation, MessageDlg::OK | MessageDlg::Cancel, p) == MessageDlg::OK;
  if (ok)
  {
    FCurrent->CommandSessionConfirmed = true;
    if (never)
    {
      config().ConfirmCommandSession = false;
      config().save();
    }
  }
  return ok;
}

void MainWindow::openConsole(const QString & log, const QString & command)
{
  if (!FSftp || !FSftp->canExecute() || !ensureCommandSession())
    return;
  ConsoleDialog d(this, FSftp, FRemote->model()->path(), log, command);
  d.exec();
  if (!FSftp)
    return;
  if (d.directoryChanged())
    FRemote->navigate(d.directory());
  else
    FRemote->refresh();
}

// TCustomScpExplorerForm::CustomCommandState; listType: 0 = wszystkie (ad hoc, ostatnie, skróty),
// 1 = plikowe (Pliki > Polecenia własne), 2 = bez plików (Polecenia > Statyczne polecenia własne)
int MainWindow::customCommandState(const CustomCommandType & command, int listType) const
{
  const bool local = command.Params & ccLocal;
  const auto kind = local ? CustomCommand::Local : CustomCommand::Remote;
  const QString cmd = CustomCommand::interactive(command.Command, kind, {}, nullptr);
  const bool fileCommand = CustomCommand::isFileCommand(cmd, kind);
  const bool anySelected = FActive && !FActive->selectedNames().isEmpty();
  int result;
  if (!local)
  {
    const int allowed = FSftp && FSftp->canExecute() ? 1 : 0;
    if (!fileCommand)
      result = listType == 0 || listType == 2 ? allowed : -1;
    else if (listType == 0 || (listType == 1 && FActive == FRemote))
      result = FActive == FRemote && anySelected ? allowed : 0;
    else
      result = -1;
  }
  else
  {
    if (!fileCommand)
      result = listType == 0 || listType == 2 ? 1 : -1;
    else if (CustomCommand::hasLocalFileName(cmd))
      // Polecenie "diff": plik zaznaczony w obu panelach
      result = listType == 0 || listType == 1
                 ? (FSftp && !FLocal->selectedNames().isEmpty() && !FRemote->selectedNames().isEmpty() ? 1 : 0)
                 : -1;
    else if (listType == 0 || (listType == 1 && (FActive == FRemote || !(command.Params & ccRemoteFiles))))
      result = anySelected ? 1 : 0;
    else
      result = -1;
    if (result > 0 && CustomCommand::isSessionCommand(cmd, kind) && !FSftp)
      result = 0;
  }
  return result;
}

// TNonVisualDataModule::CreateCustomCommandsMenu
void MainWindow::fillCustomCommandsMenu(QMenu * menu, bool fileCommands)
{
  menu->clear();
  auto addList = [this](QMenu * m, int listType) {
    int n = 0;
    for (const CustomCommandType & c : std::as_const(config().CustomCommandList))
    {
      const int state = customCommandState(c, listType);
      if (state < 0)
        continue;
      QAction * a = m->addAction(c.Name);
      a->setEnabled(state > 0);
      a->setToolTip(tr("Execute custom command '%1' as '%2'").arg(QString(c.Name).remove('&'), c.Command));
      if (const int k = CustomCommand::toQtKey(c.ShortCut))
        a->setShortcut(QKeySequence(k));
      connect(a, &QAction::triggered, this, [this, c] { runCustomCommand(c); });
      ++n;
    }
    return n;
  };
  addList(menu, fileCommands ? 1 : 2);
  // Rozszerzenia po poleceniach własnych (CreateCustomCommandsMenu: ExtensionList)
  bool extensionSeparator = false;
  for (const Extension & e : std::as_const(config().ExtensionList))
  {
    const int state = customCommandState(e.Command, fileCommands ? 1 : 2);
    if (state < 0)
      continue;
    if (!extensionSeparator)
    {
      menu->addSeparator();
      extensionSeparator = true;
    }
    QAction * a = menu->addAction(e.Command.Name);
    a->setEnabled(state > 0);
    a->setToolTip(e.Description.isEmpty() ? e.Command.Command : e.Description);
    if (const int k = CustomCommand::toQtKey(e.Command.ShortCut))
      a->setShortcut(QKeySequence(k));
    connect(a, &QAction::triggered, this, [this, e] { runExtension(e); });
  }
  if (extensionSeparator)
    menu->addSeparator();
  menu->addAction(FUi->action("CustomCommandsEnterAction"));
  if (!FLastCustomCommand.Command.isEmpty())
  {
    // CustomCommandsLastUpdate: "&Ostatnie: <polecenie>" (najwyżej 20 znaków)
    QString title = FLastCustomCommand.Command;
    if (title.size() > 20)
      title = title.left(17) + "...";
    QAction * last = FUi->action("CustomCommandsLastAction");
    last->setText(tr("&Last: %1").arg(title.replace("&", "&&")));
    last->setToolTip(FLastCustomCommand.Command);
    last->setEnabled(customCommandState(FLastCustomCommand, 0) > 0);
    menu->addAction(last);
  }
  menu->addSeparator();
  // Podmenu z drugim rodzajem poleceń (dla plikowych także w menu Polecenia i odwrotnie)
  QMenu * sub = menu->addMenu(FUi->action(fileCommands ? "CustomCommandsNonFileAction" : "CustomCommandsFileAction")->text());
  sub->setEnabled(addList(sub, fileCommands ? 2 : 1) > 0);
  menu->addSeparator();
  menu->addAction(FUi->action("CustomCommandsCustomizeAction"));
}

// TNonVisualDataModule::UpdateCustomCommandsToolbar: wszystkie polecenia własne, ad hoc, ostatnie,
// "Dostosuj"; dostępność wg zaznaczenia (CustomCommandState, ccltAll)
void MainWindow::updateCustomCommandsToolbar()
{
  if (!FCustomCommandsBar)
    return;
  FCustomCommandsBar->clear();
  const QList<CustomCommandType> & list = config().CustomCommandList;
  for (int i = 0; i < list.size(); ++i)
  {
    const CustomCommandType c = list[i];
    QAction * a = FCustomCommandsBar->addAction(c.Name);
    a->setProperty("customCommand", i);
    a->setToolTip(tr("Execute custom command '%1' as '%2'").arg(QString(c.Name).remove('&'), c.Command));
    connect(a, &QAction::triggered, this, [this, c] { runCustomCommand(c); });
  }
  if (QAction * a = FUi->action("CustomCommandsEnterAction"))
    FCustomCommandsBar->addAction(a);
  if (QAction * a = FUi->action("CustomCommandsLastAction"); a && !FLastCustomCommand.Command.isEmpty())
    FCustomCommandsBar->addAction(a);   // "Ostatnie: …" dopiero po wykonaniu polecenia
  FCustomCommandsBar->addSeparator();
  const QList<Extension> & extensions = config().ExtensionList;
  for (int i = 0; i < extensions.size(); ++i)
  {
    const Extension e = extensions[i];
    QAction * a = FCustomCommandsBar->addAction(e.Command.Name);
    a->setProperty("extension", i);
    a->setToolTip(e.Description.isEmpty() ? e.Command.Command : e.Description);
    connect(a, &QAction::triggered, this, [this, e] { runExtension(e); });
  }
  if (!extensions.isEmpty())
    FCustomCommandsBar->addSeparator();
  if (QAction * a = FUi->action("CustomCommandsCustomizeAction"))
    FCustomCommandsBar->addAction(a);
  updateCustomCommandsToolbarState();
}

void MainWindow::updateCustomCommandsToolbarState()
{
  if (!FCustomCommandsBar || !FCustomCommandsBar->isVisible())
    return;
  const QList<CustomCommandType> & list = config().CustomCommandList;
  for (QAction * a : FCustomCommandsBar->actions())
  {
    const QVariant v = a->property("customCommand");
    if (v.isValid() && v.toInt() < list.size())
      a->setEnabled(customCommandState(list[v.toInt()], 0) > 0);
    const QVariant x = a->property("extension");
    if (x.isValid() && x.toInt() < config().ExtensionList.size())
      a->setEnabled(customCommandState(config().ExtensionList[x.toInt()].Command, 0) > 0);
  }
  if (QAction * last = FUi->action("CustomCommandsLastAction"))
  {
    last->setEnabled(!FLastCustomCommand.Command.isEmpty() && customCommandState(FLastCustomCommand, 0) > 0);
    if (!FLastCustomCommand.Command.isEmpty())
    {
      QString title = FLastCustomCommand.Command;
      if (title.size() > 20)
        title = title.left(17) + "...";
      last->setText(tr("&Last: %1").arg(title.replace("&", "&&")));
    }
  }
}

void MainWindow::adHocCustomCommand()
{
  const bool remoteAllowed = FSftp && FSftp->canExecute();
  CustomCommandType command;
  if (remoteAllowed || (FLastCustomCommand.Params & ccLocal))
    command = FLastCustomCommand;
  else
    command.Params |= ccLocal;
  command.Name = tr("Ad Hoc");   // CUSTOM_COMMAND_AD_HOC_NAME
  if (!CustomCommandDialogs::edit(this, CustomCommandDialogs::AdHoc, command, config().CustomCommandList,
                                  !remoteAllowed || FActive == FLocal))
    return;
  FLastCustomCommand = command;
  QTimer::singleShot(0, this, [this] { updateCustomCommandsToolbar(); });
  if (customCommandState(command, 0) <= 0)
  {
    // CUSTOM_COMMAND_IMPOSSIBLE2: pierwsze zdanie pogrubione
    const QString text = tr("Custom command '%1' cannot be executed right now. You may need to select files for the "
                            "command or open a session first.").arg(command.Command);
    const int dot = int(text.indexOf(". "));
    MessageDlg::operationError(this, "<b>" + text.left(dot + 1).toHtmlEscaped() + "</b> " +
                                               text.mid(dot + 2).toHtmlEscaped());
    return;
  }
  runCustomCommand(command);
}

// OpenBookmark(FCurrentSide, ...): katalog zakładki dla strony aktywnego panelu
void MainWindow::updateBookmarkShortcuts()
{
  qDeleteAll(FBookmarkShortcuts);
  FBookmarkShortcuts.clear();
  for (const Bookmark & b : Bookmarks::load(Bookmarks::sharedKey()))
    if (const int k = CustomCommand::toQtKey(b.ShortCut))
    {
      auto * a = new QAction(this);
      a->setShortcut(QKeySequence(k));
      connect(a, &QAction::triggered, this, [this, b] {
        FilePanel * panel = FActive ? FActive : FLocal;
        const bool remote = panel == FRemote;
        const QString dir = b.side(remote);
        if (dir.isEmpty() || (remote && !FSftp))
          return;
        panel->navigate(dir);
      });
      addAction(a);
      FBookmarkShortcuts << a;
    }
}

void MainWindow::updateCustomCommandShortcuts()
{
  qDeleteAll(FCustomCommandShortcuts);
  FCustomCommandShortcuts.clear();
  for (const CustomCommandType & c : std::as_const(config().CustomCommandList))
    if (const int k = CustomCommand::toQtKey(c.ShortCut))
    {
      auto * a = new QAction(this);
      a->setShortcut(QKeySequence(k));
      connect(a, &QAction::triggered, this, [this, c] {
        if (customCommandState(c, 0) > 0)
          runCustomCommand(c);
      });
      addAction(a);
      FCustomCommandShortcuts << a;
    }
  for (const Extension & e : std::as_const(config().ExtensionList))
    if (const int k = CustomCommand::toQtKey(e.Command.ShortCut))
    {
      auto * a = new QAction(this);
      a->setShortcut(QKeySequence(k));
      connect(a, &QAction::triggered, this, [this, e] {
        if (customCommandState(e.Command, 0) > 0)
          runExtension(e);
      });
      addAction(a);
      FCustomCommandShortcuts << a;
    }
}

// Rozszerzenie: opcje -run w oknie przed wykonaniem, potem polecenie z podstawionymi opcjami
// (GetCommandWithExpandedOptions) wykonane jak polecenie własne
void MainWindow::runExtension(const Extension & e)
{
  const QString site = FCurrent ? FCurrent->Data.sessionName() : QString();
  if (e.hasOptions(ExtensionOption::Run) && !ExtensionDialog::execute(this, e, ExtensionOption::Run, site))
    return;
  CustomCommandType c = e.Command;
  c.Command = Extensions::expandOptions(e, config().CustomCommandOptions, site);
  runCustomCommand(c);
}

// Polecenie zdalne w wątku połączenia; okno postępu z możliwością przerwania
bool MainWindow::runRemoteCommand(const RemoteCommandJob & job, QString & output)
{
  if (!ensureCommandSession())
    return false;
  QProgressDialog progress(tr("Executing custom command..."), tr("Cancel"), 0, 0, this);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(500);
  QEventLoop loop;
  QString error;
  const int id = FSftp->runCommand(job);
  auto c1 = connect(FSftp, &RemoteFileSystem::commandOutput, &loop, [&](int i, const QString &, const QString & out) {
    if (i == id) output += out;
  });
  auto c2 = connect(FSftp, &RemoteFileSystem::commandFinished, &loop, [&](int i, const QString &, const QString & e) {
    if (i == id) { error = e; loop.quit(); }
  });
  connect(&progress, &QProgressDialog::canceled, &loop, [&] { FSftp->cancelTransfer(id); });
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  progress.reset();
  if (!error.isEmpty())
  {
    MessageDlg::operationError(this, error);
    return false;
  }
  return true;
}

// ExecuteShellChecked / ExecuteProcessChecked: bez czekania, chyba że trzeba wyniku albo
// usunąć potem pliki tymczasowe
bool MainWindow::runLocalCommand(const QString & command, const QString & dir, bool wait, QString * output)
{
  if (!wait && !output)
  {
    if (!QProcess::startDetached("/bin/sh", {"-c", command}, dir))
    {
      MessageDlg::operationError(this, tr("Cannot execute '%1'.").arg(command));
      return false;
    }
    return true;
  }
  QProcess p;
  p.setWorkingDirectory(dir);
  p.setProcessChannelMode(QProcess::MergedChannels);
  QEventLoop loop;
  connect(&p, &QProcess::finished, &loop, &QEventLoop::quit);
  connect(&p, &QProcess::errorOccurred, &loop, &QEventLoop::quit);
  p.start("/bin/sh", {"-c", command});
  if (!p.waitForStarted())
  {
    MessageDlg::operationError(this, tr("Cannot execute '%1'.").arg(command));
    return false;
  }
  p.closeWriteChannel();
  if (p.state() != QProcess::NotRunning)
    loop.exec();
  if (output)
    *output += QString::fromUtf8(p.readAll());
  return true;
}

// TCustomScpExplorerForm::CustomCommand / RemoteCustomCommand / LocalCustomCommand
void MainWindow::runCustomCommand(const CustomCommandType & command)
{
  const bool local = command.Params & ccLocal;
  const auto kind = local ? CustomCommand::Local : CustomCommand::Remote;
  QString cmd;
  if (!CustomCommandDialogs::interactive(this, command, cmd))
    return;
  if (FActive)
    FActive->saveSelectedNames();
  const CustomCommandData data = FSftp ? CustomCommandData::fromSession(FSftp->session()) : CustomCommandData();
  const QString remotePath = FSftp ? FRemote->model()->path() : QString();
  const QString localPath = FLocal->model()->path();
  const bool capture = command.Params & (ccShowResults | ccCopyResults | ccShowResultsInMsgBox);
  QString output;

  if (!local)
  {
    if (!FSftp || !FSftp->canExecute())
      return;
    RemoteCommandJob job;
    job.Directory = remotePath;
    job.Command = cmd;
    job.Params = command.Params;
    job.FileCommand = CustomCommand::isFileCommand(cmd, kind);
    job.Data = data;
    if (job.FileCommand)
      for (const DirEntry & e : FRemote->selectedEntries())
      {
        job.Files << e.Name;
        job.IsDirectory << e.IsDir;
      }
    const bool ok = runRemoteCommand(job, output);
    FRemote->refresh();
    if (!ok)
      return;
    if (!output.isEmpty())
    {
      if (command.Params & ccCopyResults)
        QApplication::clipboard()->setText(output);
      if (command.Params & ccShowResults)
        openConsole(output);
      else if (command.Params & ccShowResultsInMsgBox)
        MessageDlg::information(this, output.trimmed());
    }
    return;
  }

  // Polecenie lokalne
  const bool fileList = CustomCommand::isFileListCommand(cmd, kind);
  auto expand = [&](const QString & file, const QString & list, const QString & localFile = QString()) {
    return CustomCommand::fileCommand(cmd, kind, data, remotePath, file, list, localPath, localFile);
  };
  bool ok = true;
  if (!CustomCommand::isFileCommand(cmd, kind))
    ok = runLocalCommand(expand(QString(), QString()), localPath, false, capture ? &output : nullptr);
  else
  {
    // Pliki: lokalne (pełne ścieżki), zdalne bez pobierania (ccRemoteFiles) albo pobrane do katalogu tymczasowego
    QStringList files;
    QString tempDir;
    const bool localFileName = CustomCommand::hasLocalFileName(cmd);
    FilePanel * side = localFileName ? FRemote : FActive;
    QList<DirEntry> entries = side->selectedEntries();
    if (!(command.Params & ccApplyToDirectories))
      entries.erase(std::remove_if(entries.begin(), entries.end(), [](const DirEntry & e) { return e.IsDir; }), entries.end());
    if (side == FLocal || (command.Params & ccRemoteFiles))
      for (const DirEntry & e : entries)
        files << FileSystem::join(side->model()->path(), e.Name);
    else if (FSftp && FQueue)
    {
      QStringList remoteFiles;
      for (const DirEntry & e : entries)
        remoteFiles << FileSystem::join(remotePath, e.Name);
      tempDir = config().uniqueTemporaryDir();   // TemporaryDirectoryForRemoteFiles(…, Simple = true)
      const CopyParam params = editCopyParam();
      if (!remoteFiles.isEmpty() && !runModal(FQueue->add(false, remoteFiles, tempDir, false, true, &params)))
      {
        QDir(tempDir).removeRecursively();
        return;
      }
      for (const DirEntry & e : entries)
        files << tempDir + "/" + e.Name;
    }
    const bool wait = !tempDir.isEmpty();
    if (localFileName)
    {
      // "!^!" = plik z panelu lokalnego, "!" = plik zdalny (pary albo jeden lokalny dla wszystkich)
      const QStringList locals = [&] {
        QStringList l;
        for (const QString & n : FLocal->selectedNames()) l << FileSystem::join(localPath, n);
        return l;
      }();
      if (locals.size() != 1 && locals.size() != files.size())
      {
        MessageDlg::operationError(this, tr("To use selected custom command only one file must be selected in one panel to execute the command "
                                 "with the file for each selected file in an opposite panel. Alternatively same number of files can "
                                 "be selected in both panels to execute the command for file pairs."));
        ok = false;
      }
      else
        for (int i = 0; i < files.size() && ok; ++i)
          ok = runLocalCommand(expand(files[i], QString(), locals.value(locals.size() == 1 ? 0 : i)), localPath, wait,
                               capture ? &output : nullptr);
    }
    else if (fileList)
    {
      QStringList quoted;
      for (const QString & f : files) quoted << "\"" + f + "\"";
      ok = runLocalCommand(expand(QString(), quoted.join(' ')), localPath, wait, capture ? &output : nullptr);
    }
    else
      for (const QString & f : files)
        if (!(ok = runLocalCommand(expand(f, QString()), localPath, wait, capture ? &output : nullptr)))
          break;
    if (!tempDir.isEmpty())
      QDir(tempDir).removeRecursively();
    if (side == FLocal)
      FLocal->refresh();
  }
  if (!ok || !capture)
    return;
  // Wynik jednowierszowy bez końcowego znaku nowej linii (jak CopyToClipboard)
  if (output.endsWith('\n') && output.indexOf('\n') == output.size() - 1)
    output.chop(1);
  if (command.Params & ccCopyResults)
    QApplication::clipboard()->setText(output);
  if ((command.Params & ccShowResultsInMsgBox) && !output.isEmpty())
    MessageDlg::information(this, output);
  // Polecenie lokalne z "Pokaż wyniki": w Windowsie wynik widać w oknie konsoli procesu, tu – okno wyników
  else if (local && (command.Params & ccShowResults) && !(command.Params & ccShowResultsInMsgBox))
    showCommandOutput(QString(command.Name).remove('&').remove("..."), output);
}

void MainWindow::showCommandOutput(const QString & title, const QString & output)
{
  QDialog d(this);
  d.setWindowTitle(title);
  d.resize(620, 380);
  auto * v = new QVBoxLayout(&d);
  auto * text = new QPlainTextEdit(output, &d);
  text->setReadOnly(true);
  text->setLineWrapMode(QPlainTextEdit::NoWrap);
  text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  v->addWidget(text);
  auto * h = new QHBoxLayout;
  h->addStretch(1);
  auto * copyButton = new QPushButton(tr("&Copy"), &d);
  auto * closeButton = new QPushButton(tr("Close"), &d);
  for (QPushButton * b : {copyButton, closeButton})
  {
    b->setMinimumWidth(80);
    h->addWidget(b);
  }
  closeButton->setDefault(true);
  connect(copyButton, &QPushButton::clicked, &d, [output] { QApplication::clipboard()->setText(output); });
  connect(closeButton, &QPushButton::clicked, &d, &QDialog::accept);
  v->addLayout(h);
  d.exec();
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

// TCustomScpExplorerForm::SelectByMask: okno maski z ostatnią maską i "Zastosuj do katalogów"
void MainWindow::selectByMask(FilePanel * panel, bool select)
{
  if (!panel)
    return;
  QString mask = config().SelectMask;
  bool dirs = config().SelectDirectories;
  if (!SelectMask::execute(this, select ? SelectMask::Select : SelectMask::Deselect, mask, &dirs))
    return;
  config().SelectMask = mask;
  config().SelectDirectories = dirs;
  panel->selectFiles(mask, dirs, select);
}

// TCustomScpExplorerForm::Filter: filtr panelu; maska "*.*", "*" albo pusta wyłącza filtr (NormalizeMask)
void MainWindow::filterPanel(FilePanel * panel)
{
  if (!panel)
    return;
  QString mask = panel->filterMask();
  if (!SelectMask::execute(this, SelectMask::Filter, mask))
    return;
  mask = mask.trimmed();
  if (mask == "*.*" || mask == "*")
    mask.clear();
  panel->setFilterMask(mask);
  // Filtr... zaznaczony, gdy panel ma maskę (UPDEX1 SIDE##FilterAction)
  if (QAction * a = FUi->action(panel == FLocal ? "LocalFilterAction" : "RemoteFilterAction"))
  {
    a->setCheckable(true);
    a->setChecked(!mask.isEmpty());
  }
}

// TCustomScpExplorerForm::FormCloseQuery: CLOSE_SESSION / CLOSE_SESSIONS (ConfirmClosingSession)
void MainWindow::closeEvent(QCloseEvent * e)
{
  QList<SessionTab *> remote;
  for (SessionTab * t : std::as_const(FSessions))
    if (!t->Local)
      remote << t;
  if (!remote.isEmpty() && config().ConfirmClosingSession && !FForceClose)
  {
    const QString text = remote.size() == 1
                           ? tr("Terminate session '%1' and close application?").arg(remote.first()->Data.sessionName())
                           : tr("Terminate all sessions and close application?");
    bool never = false;
    MessageDlg::Params p;
    p.NeverAskAgainCheck = true;   // NEVER_ASK_AGAIN
    p.NeverAskAgain = &never;
    if (MessageDlg::show(this, text, MessageDlg::Confirmation, MessageDlg::OK | MessageDlg::Cancel, p) != MessageDlg::OK)
    {
      e->ignore();
      return;
    }
    if (never)
    {
      config().ConfirmClosingSession = false;
      config().save();
    }
  }
  // AutoSaveWorkspace: otwarte sesje zapisane jako przestrzeń robocza (z hasłami wg ustawienia)
  if (config().AutoSaveWorkspace && !config().AutoWorkspace.isEmpty() &&
      std::any_of(FSessions.cbegin(), FSessions.cend(), [](const SessionTab * t) { return !t->Local; }))
    saveWorkspace(config().AutoWorkspace, config().AutoSaveWorkspacePasswords);
  config().save();   // układ kolumn paneli i inne ustawienia zmieniane w oknie
  // Katalogi tymczasowe tej sesji programu (edytowane i przeciągnięte pliki)
  for (const QString & dir : std::as_const(FTemporaryRoots))
    QDir(dir).removeRecursively();
  QMainWindow::closeEvent(e);
}

// Podwójne kliknięcie / Enter na pliku (DoubleClickAction): otwórz, kopiuj albo edytuj
void MainWindow::openFile(FilePanel * panel, const QString & name)
{
  const QString path = FileSystem::join(panel->model()->path(), name);
  switch (config().DoubleClickAction)
  {
    case 0:   // dcaOpen: aplikacja skojarzona (zdalny – kopia tymczasowa jak przy edycji)
      if (panel->fileSystem() && panel->fileSystem()->isLocal())
        launchExternal("open", path);
      else
        editRemote(path, "open", false);
      break;
    case 1:   // dcaCopy: do drugiego panelu; z potwierdzeniem okno kopiowania
    {
      if (!FSftp)
        return;
      const bool upload = panel == FLocal;
      const QString target = (upload ? FRemote : FLocal)->model()->path();
      if (config().CopyOnDoubleClickConfirmation)
        transfer(upload, {path}, target, false);
      else
      {
        const CopyParam params = config().currentCopyParam();
        const int id = FQueue->add(upload, {path}, target, false, !config().ConfirmOverwriting, &params);
        ProgressDialog progress(FQueue, id, this);
        progress.exec();
      }
      break;
    }
    default:  // dcaEdit
      editFiles(panel);
  }
}

void MainWindow::setActivePanel(FilePanel * panel)
{
  FActive = panel;
  FLocal->setActive(panel == FLocal);
  FRemote->setActive(panel == FRemote);
  updateTitle();
  updateCommandLine();
  updateCustomCommandsToolbarState();
}

// ---------------------------------------------------------------------------
// Wiersz poleceń (TScpCommanderForm: CommandLineToolbar z CommandLinePromptLabel i CommandLineCombo).
// Panel zdalny – polecenie w konsoli (OpenConsole), panel lokalny – w powłoce w katalogu panelu.

void MainWindow::buildCommandLine()
{
  FCommandLineBar = new QToolBar(tr("Command Line"), this);
  FCommandLineBar->setObjectName("CommandLineToolbar");
  FCommandLineBar->setAllowedAreas(Qt::BottomToolBarArea | Qt::TopToolBarArea);
  FCommandLinePrompt = new QLabel(FCommandLineBar);
  FCommandLinePrompt->setObjectName("CommandLinePromptLabel");
  FCommandLinePrompt->setContentsMargins(4, 0, 4, 0);
  FCommandLineBar->addWidget(FCommandLinePrompt);
  FCommandLineCombo = new QComboBox(FCommandLineBar);
  FCommandLineCombo->setObjectName("CommandLineCombo");
  FCommandLineCombo->setEditable(true);
  FCommandLineCombo->setInsertPolicy(QComboBox::NoInsert);
  FCommandLineCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  FCommandLineCombo->setMaxVisibleItems(15);
  FCommandLineCombo->lineEdit()->installEventFilter(this);
  FCommandLineBar->addWidget(FCommandLineCombo);
  FCommandLineBar->hide();
  addToolBar(Qt::BottomToolBarArea, FCommandLineBar);
  connect(FCommandLineBar, &QToolBar::visibilityChanged, this, [this](bool visible) {
    if (visible)
      updateCommandLine();
  });
  updateCommandLine();
}

bool MainWindow::commandLineLocal() const
{
  // IsSideLocalBrowser(FCurrentSide): aktywny panel z lokalnym systemem plików
  return !FActive || !FActive->fileSystem() || FActive->fileSystem()->isLocal();
}

void MainWindow::updateCommandLine()
{
  if (!FCommandLinePrompt)
    return;
  const bool local = commandLineLocal();
  FCommandLinePrompt->setText(tr("Command") + (local ? " >" : " $"));   // COMMAND_LINE_LABEL
  const bool enabled = local || (FSftp && FSftp->canExecute());
  FCommandLineCombo->setEnabled(enabled);
  FCommandLinePrompt->setEnabled(enabled);
  // CommandLinePopulate: historia poleceń zdalnych albo lokalnych
  const QString text = FCommandLineCombo->currentText();
  const QSignalBlocker b(FCommandLineCombo);
  FCommandLineCombo->clear();
  FCommandLineCombo->addItems(config().History.value(local ? "LocalCommands" : "Commands"));
  FCommandLineCombo->setEditText(text);
}

void MainWindow::goToCommandLine()
{
  if (!FCommandLineBar)
    return;
  if (QAction * a = FUi->action("CommandLinePanelAction"); a && !FCommandLineBar->isVisible())
    a->trigger();
  FCommandLineBar->show();
  if (FCommandLineCombo->isEnabled())
  {
    FCommandLineCombo->setFocus();
    FCommandLineCombo->lineEdit()->end(false);
  }
}

// TScpCommanderForm::ExecuteCommandLine
bool MainWindow::executeCommandLine()
{
  if (!FCommandLineCombo)
    return false;
  const QString command = FCommandLineCombo->currentText();
  if (command.trimmed().isEmpty() || !FActive)
    return false;
  const bool local = commandLineLocal();
  if (!local && !(FSftp && FSftp->canExecute()))
    return false;
  config().addToHistory(local ? "LocalCommands" : "Commands", command);
  FCommandLineCombo->setEditText(QString());
  updateCommandLine();
  if (!local)
    openConsole(QString(), command);
  else
  {
    // ExecuteShellChecked: polecenie powłoki w katalogu panelu, bez czekania na zakończenie
    const QString dir = FActive->model()->path();
    if (!QProcess::startDetached("/bin/sh", {"-c", command}, dir))
      MessageDlg::operationError(this, tr("Cannot execute '%1'.").arg(command));
    else
      QTimer::singleShot(1000, FActive, [p = QPointer<FilePanel>(FActive)] { if (p) p->refresh(); });
  }
  return true;
}

// CommandLineComboEditWndProc: Enter – wykonaj, Esc – wyczyść, Tab – wróć do panelu
bool MainWindow::eventFilter(QObject * o, QEvent * e)
{
  if (FCommandLineCombo && o == FCommandLineCombo->lineEdit() && e->type() == QEvent::KeyPress)
  {
    auto * k = static_cast<QKeyEvent *>(e);
    auto exitToolbar = [this] {
      if (FActive)
        FActive->view()->setFocus();
    };
    switch (k->key())
    {
      case Qt::Key_Escape:
        FCommandLineCombo->setEditText(QString());
        exitToolbar();
        return true;
      case Qt::Key_Tab:
        exitToolbar();
        return true;
      case Qt::Key_Return:
      case Qt::Key_Enter:
        if (k->modifiers() & Qt::ControlModifier)
          break;
        if (executeCommandLine())
          exitToolbar();
        return true;
      default:
        break;
    }
  }
  return QMainWindow::eventFilter(o, e);
}

// PanelExport(peFileList, pedCommandLine): nazwy (ze spacjami w cudzysłowach) dopisane do wiersza poleceń
void MainWindow::fileListToCommandLine()
{
  if (!FCommandLineBar)
    return;
  if (!FActive)
    return;
  QString buf;
  for (QString name : FActive->selectedNames())
  {
    if (name.contains(' '))
      name = QString("\"%1\"").arg(name);
    buf += name + ' ';
  }
  if (buf.isEmpty())
    return;
  if (!FCommandLineBar->isVisible())
  {
    if (QAction * a = FUi->action("CommandLinePanelAction"))
      a->trigger();
    FCommandLineBar->show();
  }
  FCommandLineCombo->setEditText(FCommandLineCombo->currentText() + buf);
}

void MainWindow::updateTitle()
{
  if (FCurrent && FCurrent->Local && FTabs)
  {
    const int i = int(FSessions.indexOf(FCurrent));
    if (i >= 0 && i < FTabs->count())
      FTabs->setTabText(i, tabCaption(FCurrent));
  }
  // WinSCP: "<katalog> - <sesja> - WinSCP"
  if (!FActive)
    return;
  const QString path = FActive->model()->path();
  QString dir = path.mid(path.lastIndexOf('/') + 1);
  if (dir.isEmpty())
    dir = "/";
  if (config().PathInCaption == 1)   // picFull
    dir = path;
  QStringList parts;
  if (config().PathInCaption != 2)   // picNone
    parts << dir;
  if (FSftp)
    parts << FSftp->session().sessionName();
  parts << AppName;
  setWindowTitle(parts.join(" - "));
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
CopyParam MainWindow::editCopyParam(bool text)
{
  CopyParam p = config().currentCopyParam();
  if (text)
    p.Mode = tmAscii;   // ExternalEditorText
  p.IncludeFileMask.clear();
  p.NewerOnly = false;
  p.ExcludeHiddenFiles = false;
  return p;
}

void MainWindow::openSession(const SessionData & data)
{
  openSession(data, nullptr);
}

// placeholder: karta przestrzeni roboczej bez połączenia – po połączeniu zastąpiona nową kartą
void MainWindow::openSession(const SessionData & data, SessionTab * placeholder)
{
  auto failed = [this, placeholder] {
    if (placeholder && FSessions.contains(placeholder))
    {
      placeholder->Connecting = false;
      rebuildTabs();
      return true;   // karta zostaje, bez okna logowania
    }
    return false;
  };
  if (data.HostName.isEmpty())
  {
    MessageDlg::warning(this, tr("Host name must be specified."));
    if (!failed())
      showLogin();
    return;
  }

  // Hasła zapisane w stronie (zaszyfrowane jak w WinSCP); przy haśle głównym – pytanie o nie
  SessionData session = data;
  {
    const bool needMaster = session.needsMasterPassword();
    const QString master = needMaster ? config().masterPassword(true) : QString();
    if (needMaster && master.isEmpty())
    {
      if (!failed())
        showLogin();
      return;
    }
    QString error;
    if (!session.loadPasswords(master, error))
    {
      MessageDlg::operationError(this, error);
      if (!failed())
        showLogin();
      return;
    }
  }

  auto * fs = new RemoteFileSystem(this, this);
  // Dziennik sesji (Preferencje > Dziennik): wspólny dla głównego połączenia i kolejki
  const auto sessionLog = std::make_shared<SessionLog>(session);
  sessionLog->addStartupInfo(session);
  fs->setLog(sessionLog, QString());
  // Okno łączenia (TAuthenticateForm): dziennik postępu, pytania o hasło i baner w tym samym oknie
  auto * dlg = new AuthenticateDialog(this, QString("%1 - %2").arg(data.sessionName(), AppName));
  connect(fs, &RemoteFileSystem::progress, dlg, &AuthenticateDialog::addLog);
  auto remembered = std::make_shared<QString>();   // "Zapamiętaj hasło dla tej sesji" – dla kolejki i wznawiania
  {
    QPointer<AuthenticateDialog> pd(dlg);
    RemoteFileSystem::Prompter prompter;
    prompter.Password = [this, pd, remembered](const QString & title, const QString & prompt, bool echo) {
      if (!pd)
        return QString();
      bool remember = false;
      const bool isPassword = !echo && title == tr("Password");
      const QString answer = pd->prompt(title, prompt, echo, isPassword, &remember);
      if (remember)
        *remembered = answer;
      return answer;
    };
    prompter.Banner = [pd](const QString & banner, bool & never) { return pd && pd->banner(banner, never); };
    fs->setPrompter(prompter);
  }

  auto done = std::make_shared<bool>(false);  // przerwanie / sukces / błąd – tylko jedno z nich
  connect(dlg, &AuthenticateDialog::aborted, this, [=] {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
    failed();
  });
  connect(fs, &RemoteFileSystem::opened, this, [=, this](const QString & home) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->setPrompter({});   // dalsze pytania (np. przy ponownym połączeniu) w zwykłych oknach
    SessionData tabSession = session;
    if (!remembered->isNull() && tabSession.Password.isEmpty())
      tabSession.Password = *remembered;
    // Nowa karta (TTerminalManager::NewSession) – bieżąca sesja zostaje otwarta w swojej karcie
    auto * tab = new SessionTab;
    tab->Fs = fs;
    tab->Data = data;
    tab->Session = tabSession;
    tab->Protocol = data.Protocol;
    tab->Start = QDateTime::currentDateTime();
    tab->RemotePath = data.RemoteDirectory.isEmpty() ? home : data.RemoteDirectory;
    tab->LocalPath = data.LocalDirectory.isEmpty() ? FLocal->model()->path() : data.LocalDirectory;
    tab->Queue = new TransferQueue(this, tabSession, this);   // z odszyfrowanymi hasłami
    tab->Queue->setEnabled(config().EnableQueueByDefault);   // Preferencje > W tle
    tab->Queue->setLog(sessionLog, "[Background 1] ");
    connect(fs, &RemoteFileSystem::connectionLost, this, [this, tab](const QString & msg) { onConnectionLost(tab, msg); });
    // Pytanie transferu w tle czeka (QueueAutoPopup wyłączone): BALLOON_QUEUE_USER_ACTION, gdy kolejki
    // nie widać albo to inna karta
    connect(tab->Queue, &TransferQueue::userActionPending, this, [this, tab](int) {
      if (FCurrent == tab)
        updateQueueActions();
      if (FCurrent != tab || !FQueuePanel->isVisible() || !isActiveWindow())
      {
        const QString text = tr("Background transfer requires your attention.");
        statusBar()->showMessage(text, 10000);
        notify(AppName, text);
      }
    });
    connect(tab->Queue, &TransferQueue::changed, this, [this, tab] {
      if (FCurrent == tab) rebuildQueueView();
      // Kolejka opróżniona: akcja "Po opróżnieniu" (TCustomScpExplorerForm::QueueChanged)
      const bool active = tab->Queue->hasActive();
      if (active)
        tab->Queue->setProperty("wasActive", true);
      else if (tab->Queue->property("wasActive").toBool())
      {
        tab->Queue->setProperty("wasActive", false);
        if (!isActiveWindow())
          notify(AppName, tr("Transfer queue is empty."));   // BALLOON_QUEUE_EMPTY
        if (FCurrent == tab && FOnceEmpty != OnceIdle)
          QTimer::singleShot(0, this, [this, tab] { if (FSessions.contains(tab)) onQueueEmpty(tab); });
      }
    });
    connect(tab->Queue, &TransferQueue::itemProgress, this, [this, tab](int id) {
      if (FCurrent == tab) updateQueueRow(id);
    });
    connect(tab->Queue, &TransferQueue::itemFinished, this,
            [this, tab](int, bool upload, const QString & target, const QString & error, bool canceled, bool move) {
      if (FCurrent == tab)
      {
        FilePanel * targetPanel = upload ? FRemote : FLocal;
        if (targetPanel->model()->path() == target || target.startsWith(targetPanel->model()->path() + '/'))
          targetPanel->refresh();
        if (move)
          (upload ? FLocal : FRemote)->refresh();   // oryginały usunięte
      }
      // FlashTaskbar: zwrócenie uwagi, gdy okno jest w tle
      if (config().FlashTaskbar && !isActiveWindow())
        QApplication::alert(this);
      // BalloonNotifications (PopupTrayBalloon): powiadomienie pulpitu, gdy okno jest w tle
      if (!isActiveWindow() && !canceled)
        notify(error.isEmpty() ? tr("Operation was completed") : tr("Error"),
               error.isEmpty() ? QFileInfo(target).fileName() : error.section("\n\n", 0, 0));
      if (!error.isEmpty() && !canceled)
        MessageDlg::operationError(this, error);
    });
    if (placeholder && FSessions.contains(placeholder))
    {
      // Karta przestrzeni roboczej: nowa karta w miejscu zaślepki
      FSessions[FSessions.indexOf(placeholder)] = tab;
      if (FCurrent == placeholder)
        FCurrent = nullptr;
      delete placeholder;
    }
    else
      FSessions << tab;
    switchToSession(tab);
    emit sessionOpened();
    // AutoOpenInPutty: nowa sesja od razu także w terminalu (SSH)
    if (config().AutoOpenInPutty && (tab->Protocol == fsSFTP || tab->Protocol == fsSFTPonly || tab->Protocol == fsSCPonly))
      openInTerminal();
  });
  connect(fs, &RemoteFileSystem::openFailed, this, [=](const QString & msg) {
    if (*done) return;
    *done = true;
    dlg->deleteLater();
    fs->deleteLater();
    QString error = msg;
    // TSecureShell::TryFtp: SFTP na standardowym porcie odrzucone, a serwer słucha na porcie FTP – podpowiedź
    if (config().TryFtpWhenSshFails && (session.Protocol == fsSFTP || session.Protocol == fsSFTPonly) &&
        session.PortNumber == 22 && !session.optionBool("Tunnel", false) && session.optionInt("ProxyMethod", 0) == 0)
    {
      // Tylko gdy SSH nie odpowiada (FNoConnectionResponse), nie np. przy złym haśle
      QTcpSocket ssh;
      ssh.connectToHost(session.HostName, 22);
      const bool sshAnswers = ssh.waitForConnected(2000);
      ssh.abort();
      QTcpSocket knock;
      if (!sshAnswers)
        knock.connectToHost(session.HostName, 21);
      if (!sshAnswers && knock.waitForConnected(2000))
        error = tr("The server rejected SFTP connection, but it listens for FTP connections.\n\nDid you want to use FTP "
                   "protocol instead of SFTP? Prefer using encryption.") + "\n\n" + msg;
      knock.abort();
    }
    MessageDlg::operationError(this, error);
    if (!failed())
      showLogin();  // jak WinSCP: po nieudanym logowaniu wraca okno logowania
  });
  dlg->show();
  fs->open(session);
}

void MainWindow::closeSession()
{
  if (FCurrent)
    closeSessionTab(FCurrent);
}

// Karty: sesje, a na końcu "Nowa karta"; bez sesji – karta "Lokalny" (tryb lokalny WinSCP 6)
void MainWindow::rebuildTabs()
{
  const QSignalBlocker b(FTabs);
  while (FTabs->count() > 0)
    FTabs->removeTab(0);
  for (SessionTab * t : std::as_const(FSessions))
  {
    const int color = t->Data.optionInt("Color", 0);
    const int i = FTabs->addTab(color ? SessionColor::icon(color)
                                      : QIcon::fromTheme(t->Local ? "computer" : "network-server"), tabCaption(t));
    FTabs->setTabToolTip(i, t->Local ? tabCaption(t) : t->Data.sessionName());
    if (t->Pending)   // jeszcze bez połączenia – szary podpis
      FTabs->setTabTextColor(i, FTabs->palette().color(QPalette::Disabled, QPalette::WindowText));
  }
  if (FSessions.isEmpty())
  {
    FTabs->addTab(QIcon::fromTheme("computer"), tr("Local"));
    FTabs->setTabButton(0, QTabBar::RightSide, nullptr);
  }
  const int newTab = FTabs->addTab(QIcon::fromTheme("tab-new"), tr("New Tab"));
  FTabs->setTabButton(newTab, QTabBar::RightSide, nullptr);
  FTabs->setTabButton(newTab, QTabBar::LeftSide, nullptr);
  FTabs->setCurrentIndex(FCurrent ? int(FSessions.indexOf(FCurrent)) : 0);
}

// TCustomScpExplorerForm::SessionChanged: panele, kolejka, pasek stanu i tytuł dla wybranej karty
void MainWindow::switchToSession(SessionTab * s)
{
  // Karta przestrzeni roboczej bez połączenia: łączenie (po sukcesie karta zostaje zastąpiona i wybrana)
  if (s && s->Pending)
  {
    if (!s->Connecting)
    {
      s->Connecting = true;
      openSession(s->Data, s);
    }
    if (!FCurrent || !FSessions.contains(FCurrent))
      switchToSession(nullptr);
    rebuildTabs();
    return;
  }
  if (FCurrent && FCurrent != s && FSessions.contains(FCurrent))
  {
    FCurrent->LocalPath = FLocal->model()->path();
    FCurrent->RemotePath = FRemote->model()->path();
    // PreservePanelState: pliki pod kursorem obu paneli wracają po przełączeniu na kartę
    FCurrent->PanelFocusLocal = FLocal->currentName();
    FCurrent->PanelFocusRemote = FRemote->currentName();
  }
  FCurrent = s;
  const bool preserve = config().PreservePanelState && s;
  const QString focusLocal = preserve ? s->PanelFocusLocal : QString();
  const QString focusRemote = preserve ? s->PanelFocusRemote : QString();
  if (FFindDialog)
    FFindDialog->hide();   // okno wyszukiwania dotyczy jednej sesji
  FLocal->setHomeOverride(QString());
  if (s && s->Local)
  {
    FSftp = nullptr;
    FQueue = nullptr;
    FRemote->setFileSystem(FOtherLocalFs, s->RemotePath.isEmpty() ? QDir::homePath() : s->RemotePath, focusRemote);
    if (!s->LocalPath.isEmpty() && s->LocalPath != FLocal->model()->path())
      FLocal->navigate(s->LocalPath, false, focusLocal);
  }
  else if (s)
  {
    FSftp = s->Fs;
    FQueue = s->Queue;
    FProtocol = s->Protocol;
    FSessionStart = s->Start;
    FRemote->setFileSystem(s->Fs, s->RemotePath, focusRemote);
    if (!config().PreserveLocalDirectory && !s->LocalPath.isEmpty() && s->LocalPath != FLocal->model()->path())
      FLocal->navigate(s->LocalPath, false, focusLocal);
    // DefaultDirIsHome: "Katalog domowy" panelu lokalnego = katalog lokalny strony
    FLocal->setHomeOverride(config().DefaultDirIsHome ? s->Data.LocalDirectory : QString());
  }
  else
  {
    FSftp = nullptr;
    FQueue = nullptr;
    FRemote->setFileSystem(FOtherLocalFs, QDir::homePath());
  }
  applySessionLook();
  rebuildTabs();
  rebuildQueueView();
  updateSessionActions();
  applyLocalBrowserMode(!FSftp);
  if (FQueue)
    setQueueVisible(config().QueueViewShow == 0 || (config().QueueViewShow == 1 && !FQueue->isEmpty()));
  transferPresetAutoSelect();
  updateTitle();
}

void MainWindow::applySessionLook()
{
  const int color = FCurrent ? FCurrent->Data.optionInt("Color", 0) : 0;
  FLocal->setSessionColor(SessionColor::toQColor(color));
  FRemote->setSessionColor(SessionColor::toQColor(color));
  if (QAction * console = FUi->action("ConsoleAction"))
    console->setEnabled(FSftp && FSftp->canExecute());
  if (!FSftp)
  {
    FSessionTimer->stop();
    FProtocolLabel->clear();
    FLockLabel->clear();
    FTimeLabel->clear();
    return;
  }
  FProtocolLabel->setText(FSftp->protocolName());
  // Kłódka tylko przy połączeniu szyfrowanym (SSH, FTPS) – jak w pasku stanu WinSCP
  if (FSftp->isEncrypted())
  {
    FLockLabel->setPixmap(QIcon::fromTheme("dialog-password").pixmap(16, 16));
    FLockLabel->setToolTip(FSftp->protocolName().startsWith("S") ? tr("Encryption: SSH") : tr("Encryption: TLS"));
  }
  else
  {
    FLockLabel->clear();
    FLockLabel->setToolTip(tr("Not encrypted"));
  }
  FSessionTimer->start();
  const qint64 secs = FSessionStart.secsTo(QDateTime::currentDateTime());
  FTimeLabel->setText(QString("%1:%2:%3").arg(secs / 3600).arg(secs / 60 % 60, 2, 10, QChar('0')).arg(secs % 60, 2, 10, QChar('0')));
}

// Zerwane połączenie bezczynnej sesji (TTerminalManager: SessionReopenAutoIdle): okno z odliczaniem
// "Wznów połączenie (9 s)"; nieaktywna karta wznawia się bez pytania przy SessionReopenAutoInactive
void MainWindow::onConnectionLost(SessionTab * s, const QString & message)
{
  if (!FSessions.contains(s))
    return;
  const bool current = s == FCurrent;
  if (!current && config().SessionReopenAutoInactive)
  {
    QTimer::singleShot(qMax(1000, 2 * config().SessionReopenAutoIdle), this, [this, s] {
      if (FSessions.contains(s)) reconnectTab(s);
    });
    return;
  }
  // SessionSilentDisconnect: bez komunikatu – wznowienie (gdy włączone) albo zamknięcie karty
  if (config().SessionSilentDisconnect)
  {
    if (config().SessionReopenAutoIdleOn)
      QTimer::singleShot(config().SessionReopenAutoIdle, this, [this, s] { if (FSessions.contains(s)) reconnectTab(s); });
    else
      closeSessionTab(s);
    return;
  }
  if (!current)
    switchToSession(s);
  // Utracone połączenie: Połącz ponownie (z odliczaniem przy automatycznym wznawianiu) / Anuluj
  MessageDlg::Params p;
  p.Aliases = {{MessageDlg::Retry, tr("&Reconnect")}};
  const int split = int(message.indexOf("\n\n"));
  if (split > 0)
    p.MoreMessages = message.mid(split + 2);
  if (config().SessionReopenAutoIdleOn && config().SessionReopenAutoIdle >= 1000)
  {
    p.Timeout = config().SessionReopenAutoIdle / 1000;
    p.TimeoutAnswer = MessageDlg::Retry;
  }
  const unsigned a = MessageDlg::show(this, split > 0 ? message.left(split) : message, MessageDlg::Error,
                                      MessageDlg::Retry | MessageDlg::Cancel, p);
  if (!FSessions.contains(s))
    return;
  if (a == MessageDlg::Retry)
    reconnectTab(s);
  else
    closeSessionTab(s);
}

// Nowe połączenie tej samej strony w tej samej karcie; panele zostają w swoich katalogach
void MainWindow::reconnectTab(SessionTab * s)
{
  auto * fs = new RemoteFileSystem(this, this);
  const auto log = std::make_shared<SessionLog>(s->Session);
  log->addStartupInfo(s->Session);
  fs->setLog(log, QString());
  if (s == FCurrent)
  {
    s->RemotePath = FRemote->model()->path();
    s->LocalPath = FLocal->model()->path();
  }
  statusBar()->showMessage(tr("Connecting to host..."));
  connect(fs, &RemoteFileSystem::opened, this, [this, s, fs](const QString &) {
    statusBar()->clearMessage();
    if (!FSessions.contains(s))
    {
      fs->deleteLater();
      return;
    }
    RemoteFileSystem * old = s->Fs;
    s->Fs = fs;
    s->Start = QDateTime::currentDateTime();
    connect(fs, &RemoteFileSystem::connectionLost, this, [this, s](const QString & msg) { onConnectionLost(s, msg); });
    disconnect(old, nullptr, this, nullptr);
    if (s == FCurrent)
    {
      FCurrent = nullptr;   // bez zapisywania katalogów starego połączenia
      switchToSession(s);
    }
    old->deleteLater();
  });
  connect(fs, &RemoteFileSystem::openFailed, this, [this, s, fs](const QString & msg) {
    statusBar()->clearMessage();
    fs->deleteLater();
    onConnectionLost(s, msg);   // ponownie okno z odliczaniem
  });
  fs->open(s->Session);
}

// Zamknięcie karty: kolejka i połączenie tej sesji; bieżąca przechodzi na sąsiednią kartę
void MainWindow::closeSessionTab(SessionTab * s)
{
  const int index = int(FSessions.indexOf(s));
  if (index < 0)
    return;
  FSessions.removeAt(index);
  if (FCurrent == s)
  {
    if (FFindDialog)
    {
      FFindDialog->init(nullptr, QString());
      FFindDialog->hide();
    }
    FCurrent = nullptr;
    FSftp = nullptr;
    FQueue = nullptr;
    switchToSession(FSessions.isEmpty() ? nullptr : FSessions.value(qMin(index, int(FSessions.size()) - 1)));
    if (FSessions.isEmpty())
      QTimer::singleShot(0, this, [this] {
        // Ostatnia sesja zamknięta: okno logowania (ShowLoginWhenNoSession) albo koniec programu
        if (!FSessions.isEmpty())
          return;
        if (!config().KeepOpenWhenNoSession)
          close();
        else if (config().ShowLoginWhenNoSession)
          showLogin();
      });
  }
  else
    rebuildTabs();
  delete s->Queue;
  if (s->Fs)
  {
    disconnect(s->Fs, nullptr, this, nullptr);
    s->Fs->deleteLater();
  }
  delete s;
}

// Karta lokalna (NewLocalTabAction): dwa panele lokalne, tytuł z nazw katalogów
// (GetLocalBrowserSessionTitle: "lewy - prawy")
void MainWindow::newLocalTab(const QString & leftPath, const QString & rightPath)
{
  auto * tab = new SessionTab;
  tab->Local = true;
  tab->LocalPath = leftPath.isEmpty() ? FLocal->model()->path() : leftPath;
  tab->RemotePath = !rightPath.isEmpty() ? rightPath
                    : (FRemote->fileSystem() && FRemote->fileSystem()->isLocal()) ? FRemote->model()->path()
                                                                                  : QDir::homePath();
  tab->Start = QDateTime::currentDateTime();
  FSessions << tab;
  switchToSession(tab);
}

QString MainWindow::tabCaption(SessionTab * t) const
{
  if (!t->Data.option("TabName").isEmpty())
    return t->Data.option("TabName");
  if (!t->Local)
    return t->Data.sessionName();
  const QString left = t == FCurrent ? FLocal->model()->path() : t->LocalPath;
  const QString right = t == FCurrent ? FRemote->model()->path() : t->RemotePath;
  auto shortName = [](const QString & p) {
    const QString n = p.section('/', -1);
    return n.isEmpty() ? QStringLiteral("/") : n;
  };
  return shortName(left) + " - " + shortName(right);
}

// Upload / Download: okno Copy, potem kolejka (w tle) albo okno postępu (na pierwszym planie)
void MainWindow::copyFiles(FilePanel * source, bool move, int queueMode)
{
  if (!source)
    return;
  QStringList sources;
  for (const QString & n : source->selectedNames())
    sources << FileSystem::join(source->model()->path(), n);
  source->saveSelectedNames();
  const bool upload = (source == FLocal);
  transfer(upload, sources, (upload ? FRemote : FLocal)->model()->path(), move, false, queueMode);
}

// Wspólne dla F5/F6, przycisków i przeciągania: okno Copy, potem kolejka albo okno postępu
// Okno Kopiuj: ConfirmTransferring; przy przeciąganiu DDTransferConfirmation (tak / nie / jak ConfirmTransferring)
bool MainWindow::confirmTransfer(bool dragDrop)
{
  if (dragDrop && config().DDTransferConfirmation != 2)
    return config().DDTransferConfirmation == 0;
  return config().ConfirmTransferring;
}

void MainWindow::transfer(bool upload, const QStringList & sources, const QString & targetDir, bool move, bool dragDrop,
                          int queueMode)
{
  if (sources.isEmpty())
    return;
  // Oba panele lokalne (bez sesji albo karta lokalna): kopiowanie lokalne
  if (FRemote->fileSystem() && FRemote->fileSystem()->isLocal())
  {
    localLocalCopy(sources, targetDir, move, dragDrop);
    return;
  }
  if (!FSftp || !FQueue)
    return;
  QStringList names;
  for (const QString & p : sources)
    names << p.mid(p.lastIndexOf('/') + 1);
  // Bez okna Kopiuj (ConfirmTransferring wyłączone): bieżące ustawienia i "domyślnie w tle"
  CopyParam params = config().currentCopyParam();
  QString target = targetDir;
  bool background = queueMode < 0 ? config().QueueByDefault : queueMode == 1;
  if (confirmTransfer(dragDrop))
  {
    CopyDialog dlg(upload, move, names, targetDir, params, FProtocol, this);
    if (queueMode >= 0)
      dlg.setBackground(queueMode == 1);
    if (dlg.exec() != QDialog::Accepted)
      return;
    params = dlg.params();
    target = dlg.targetDirectory();
    background = dlg.background();
  }
  const int id = FQueue->add(upload, sources, target, move, !config().ConfirmOverwriting, &params,
                             background && config().QueueViewShow != 2);
  if (background && config().QueueViewShow != 2)
    setQueueVisible(true);
  else
  {
    ProgressDialog progress(FQueue, id, this);
    progress.exec();
  }
}


void MainWindow::rebuildQueueView()
{
  const int current = queueSelected();
  FQueueView->clear();
  if (!FQueue)
  {
    updateQueueActions();
    return;
  }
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
    if (i.Id == current)
      FQueueView->setCurrentItem(row);
  }
  updateQueueActions();
  updateQueueFileList();
  // QueueView.Show: qvShow / qvHideWhenEmpty / qvHide
  setQueueVisible(config().QueueViewShow == 0 || (config().QueueViewShow == 1 && !FQueue->isEmpty()));
}

// TCustomScpExplorerForm::UpdateQueueFileList: pliki (źródła) zaznaczonej pozycji kolejki; przetworzone
// (przed plikiem w toku, wszystkie w zakończonej pozycji) szarym kolorem (qfsProcessed)
void MainWindow::updateQueueFileList()
{
  if (!FQueueFileList || !FQueueFileList->isVisible())
    return;
  const QueueItem * i = FQueue ? FQueue->item(queueSelected()) : nullptr;
  QStringList files;
  if (i)
  {
    if (i->Sync)
      for (const SyncItem & si : i->SyncItems)
        files << FileSystem::join(si.HasLocal ? si.LocalDir : si.RemoteDir, si.Name);
    else
      files = i->Sources;
  }
  // Pozycja pliku w toku wśród źródeł (plik w toku może leżeć w katalogu źródłowym)
  int current = files.size();
  if (i && i->St != QueueItem::Done)
  {
    current = 0;
    const QString file = i->Progress.File;
    for (int k = 0; k < files.size(); ++k)
      if (!file.isEmpty() && (file == files[k] || file.startsWith(files[k] + '/')))
        current = k;
  }
  if (FQueueFileList->count() != files.size())
  {
    FQueueFileList->clear();
    FQueueFileList->addItems(files);
  }
  for (int k = 0; k < FQueueFileList->count(); ++k)
  {
    QListWidgetItem * item = FQueueFileList->item(k);
    item->setText(files[k]);
    item->setForeground(k < current ? QBrush(WinLook::colors().GrayText) : QBrush());
  }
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
    if (id == queueSelected())
      updateQueueFileList();
    row->setText(0, i->operationName());
    row->setText(1, p.File.isEmpty() ? i->Sources.join(", ") : p.File);
    row->setText(2, i->Target);
    if (i->UserAction)   // QUEUE_QUERY / QUEUE_ERROR / QUEUE_PROMPT
      row->setText(3, i->UserAction == RemoteFileSystem::UserError ? tr("Error")
                      : i->UserAction == RemoteFileSystem::UserPrompt ? tr("Prompt") : tr("Query"));
    else
    switch (i->St)
    {
      case QueueItem::Pending: row->setText(3, tr("Waiting...")); break;
      case QueueItem::Connecting: row->setText(3, tr("Connecting...")); break;
      case QueueItem::Done: row->setText(3, tr("Completed")); break;   // QUEUE_DONE
      case QueueItem::Running:
        row->setText(3, i->Paused ? tr("Suspended") : DirModel::formatBytes(p.Done));   // QUEUE_PAUSED
        break;
      default: row->setText(3, DirModel::formatBytes(p.Done)); break;
    }
    const qint64 s = (i->ElapsedMs >= 0 ? i->ElapsedMs : i->Timer.isValid() ? i->Timer.elapsed() : 0) / 1000;
    row->setText(4, i->Timer.isValid() ? QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0'))
                                           .arg(s % 60, 2, 10, QChar('0')) : QString());
    row->setText(5, i->St == QueueItem::Running && i->speed() > 0 ? DirModel::formatBytes(i->speed()) + "/s" : QString());
    if (auto * bar = qobject_cast<QProgressBar *>(FQueueView->itemWidget(row, 6)))
      bar->setValue(i->St == QueueItem::Done ? 100 : p.Total > 0 ? int(p.Done * 100 / p.Total) : 0);
  }
}

// "nazwa" albo "operacja:nazwa" (copy, properties, mkdir, rename, delete) – dla zrzutów i testów
void MainWindow::debugMark(const QString & spec)
{
  setActivePanel(FLocal);
  FLocal->view()->setFocus();
  for (const QString & op : spec.split(';', Qt::SkipEmptyParts))
  {
    const QString cmd = op.section(':', 0, 0), arg = op.section(':', 1);
    if (cmd == "select" || cmd == "unselect") FLocal->selectFiles(arg, false, cmd == "select");
    else if (cmd == "selectdirs") FLocal->selectFiles(arg, true, true);
    else if (cmd == "all") FLocal->selectAll(FilePanel::SelectAllItems);
    else if (cmd == "invert") FLocal->selectAll(FilePanel::SelectInvert);
    else if (cmd == "clear") FLocal->selectAll(FilePanel::SelectNone);
    else if (cmd == "save") FLocal->saveSelectedNames();
    else if (cmd == "restore") FLocal->restoreSelectedNames();
    else if (cmd == "focus")
    {
      FilePanel * p = FActive ? FActive : FLocal;
      p->view()->setCurrentIndex(p->model()->index(p->model()->rowOf(arg), 0));
    }
    else if (cmd == "sameext") FLocal->selectSameExt(true);
    else if (cmd == "insert") FLocal->selectCurrentItem();
    else if (cmd == "filter") FLocal->setFilterMask(arg);
    else if (cmd == "remote") { setActivePanel(FRemote); FRemote->view()->setFocus(); }
    else if (cmd == "cmdline") { goToCommandLine(); FCommandLineCombo->setEditText(arg); }
    else if (cmd == "cmdexec") executeCommandLine();
    else if (cmd == "tree") (FActive ? FActive : FLocal)->setTreeVisible(arg != "0");
    else if (cmd == "ui") applyInterface(arg == "1");
    else if (cmd == "key")   // klawisz w widoku aktywnego panelu (np. key:Down)
    {
      FilePanel * p = FActive ? FActive : FLocal;
      const int key = QKeySequence::fromString(arg)[0].toCombined();
      QKeyEvent press(QEvent::KeyPress, key & ~Qt::KeyboardModifierMask, Qt::KeyboardModifiers(key & Qt::KeyboardModifierMask));
      QCoreApplication::sendEvent(p->activeView(), &press);
    }
    else if (cmd == "sel")
    {
      FilePanel * p = FActive ? FActive : FLocal;
      std::fprintf(stderr, "sel: current=%s selected=%s\n", qPrintable(p->currentName()),
                   qPrintable(p->explicitlySelectedNames().join(",")));
    }
    else if (cmd == "ext")   // rozszerzenie o nazwie zawierającej arg na zaznaczonych plikach
    {
      for (const Extension & e : std::as_const(config().ExtensionList))
        if (QString(e.Command.Name).remove('&').contains(arg, Qt::CaseInsensitive))
        {
          runExtension(e);
          break;
        }
    }
    else if (cmd == "view") (FActive ? FActive : FLocal)->setViewStyle(arg.toInt());
    else if (cmd == "go") (FActive ? FActive : FLocal)->navigate(arg);
    else if (cmd == "menus")   // każde podmenu "otwarte" (aboutToShow) – liczba pozycji na stderr
    {
      std::function<void(QMenu *, int)> walk = [&walk](QMenu * m, int depth) {
        emit m->aboutToShow();
        std::fprintf(stderr, "%*s%s: %d\n", depth * 2, "", qPrintable(m->title().remove('&')), int(m->actions().size()));
        for (QAction * a : m->actions())
          if (a->menu() && depth < 3)
            walk(a->menu(), depth + 1);
      };
      for (QAction * a : menuBar()->actions())
        if (a->menu())
          walk(a->menu(), 0);
    }
    else if (cmd == "bands")
    {
      for (const Band & b : Bands)
        if (QAction * a = FUi->action(b.Action); a && toolbarByName(b.Toolbar))
          std::fprintf(stderr, "band %s=%d visible=%d\n", b.Action, a->isChecked(),
                       toolbarByName(b.Toolbar)->isVisibleTo(toolbarByName(b.Toolbar)->parentWidget()));
      QStringList live;
      for (QToolBar * tb : findChildren<QToolBar *>(Qt::FindDirectChildrenOnly))
        if (!tb->objectName().isEmpty())
          live << tb->objectName();
      std::fprintf(stderr, "live toolbars: %s\n", qPrintable(live.join(',')));
      std::fprintf(stderr, "menus=%d toolbars=%d address=%d cmdline=%d local=%d\n", int(menuBar()->actions().size()),
                   int(findChildren<QToolBar *>(Qt::FindDirectChildrenOnly).size()), FAddressHolder != nullptr,
                   FCommandLineBar != nullptr, FLocal->isVisible());
    }
    else if (cmd == "treeclick")   // kliknięcie gałęzi drzewa bieżącego panelu (nazwa katalogu)
    {
      DirTree * t = (FActive ? FActive : FLocal)->tree();
      const auto found = t->findItems(arg, Qt::MatchExactly | Qt::MatchRecursive);
      if (!found.isEmpty())
        emit t->itemClicked(found.first(), 0);
    }
    else if (cmd == "action")   // akcja okna (menu Zaznacz) z jej skrótem
    {
      if (QAction * act = FUi->action(arg.toLatin1()))
      {
        std::fprintf(stderr, "%s [%s]\n", qPrintable(arg), qPrintable(act->shortcut().toString()));
        act->trigger();
      }
    }
    else if (cmd == "pathhover" || cmd == "pathclick")   // mysz nad paskiem ścieżki (x w pikselach)
    {
      if (auto * label = FLocal->findChild<PathLabel *>())
      {
        const QPointF pos(arg.toInt(), label->height() / 2);
        QEnterEvent enter(pos, label->mapTo(this, pos), label->mapToGlobal(pos));
        QCoreApplication::sendEvent(label, &enter);
        QMouseEvent move(QEvent::MouseMove, pos, label->mapToGlobal(pos), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(label, &move);
        if (cmd == "pathclick")
        {
          QMouseEvent press(QEvent::MouseButtonPress, pos, label->mapToGlobal(pos), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
          QCoreApplication::sendEvent(label, &press);
        }
      }
    }
    else if (cmd == "syncbrowse")
    {
      FSyncBrowsing = true;
      FLastPath[0] = FLocal->model()->path();
      FLastPath[1] = FRemote->model()->path();
    }
    else if (cmd == "cd") FLocal->navigate(arg.isEmpty() ? QString() : FileSystem::join(FLocal->model()->path(), arg));
    else if (cmd == "cdup")
      FLocal->navigate(FLocal->model()->path().section('/', 0, -2).isEmpty() ? "/" : FLocal->model()->path().section('/', 0, -2));
    else if (cmd == "wsopen") openWorkspace(arg);
    else if (cmd == "link") FLocal->addEditLink(false, false);
    else if (cmd == "rcd") FRemote->navigate(arg);
    else if (cmd == "wait") { QEventLoop l; QTimer::singleShot(arg.toInt(), &l, &QEventLoop::quit); l.exec(); }
    else if (cmd == "dialog") selectByMask(FLocal, true);
    else if (cmd == "filterdialog") filterPanel(FLocal);
    else if (cmd == "minimize") showMinimized();
    else if (cmd == "tray")   // stan ikony zasobnika (MinimizeToTray)
      std::fprintf(stderr, "zasobnik: dostępny=%d ikona=%d okno=%d\n", int(QSystemTrayIcon::isSystemTrayAvailable()),
                   int(FTray && FTray->isVisible()), int(isVisible()));
    else if (cmd == "trayclick" && FTray) emit FTray->activated(QSystemTrayIcon::Trigger);
    else if (cmd == "notify") notify(AppName, arg);
    else if (cmd == "restart") ConfigTools::restartApplication();
    else if (cmd == "localtab") newLocalTab(arg.section(',', 0, 0), arg.section(',', 1));   // localtab:lewy,prawy
    else if (cmd == "autoaccept")   // zatwierdzanie (OK) kolejnych okien modalnych – testy
    {
      auto * t = new QTimer(this);
      const bool move = arg == "move" || arg == "cmd";
      const bool runCmd = arg == "cmd";   // autoaccept:cmd – na liście kontrolnej pierwsze polecenie z "Polecenia"   // autoaccept:move – na liście kontrolnej "Znajdź kandydata" + "Przenieś"
      connect(t, &QTimer::timeout, this, [pending = bool(move), runCmd]() mutable {
        if (auto * d = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
        {
          if (pending && d->objectName() == "SynchronizeChecklistDialog")
          {
            pending = false;
            if (runCmd)
            {
              auto * list = d->findChild<QTreeWidget *>("ListView2");
              list->selectAll();
              auto * b = d->findChild<QPushButton *>("CustomCommandsButton2");
              std::fprintf(stderr, "Polecenia: %s\n", b->isEnabled() && b->menu() ? "dostępne" : "niedostępne");
              if (b->isEnabled() && b->menu() && !b->menu()->actions().isEmpty())
                b->menu()->actions().first()->trigger();
              return;
            }
            if (auto * a = d->findChild<QAction *>("FindMoveCandidateAction"))
              a->trigger();
            if (auto * b = d->findChild<QPushButton *>("MoveButton"))
            {
              std::fprintf(stderr, "Przenieś: %s\n", b->isEnabled() ? "dostępne" : "niedostępne");
              b->click();
            }
            return;
          }
          std::fprintf(stderr, "zatwierdzono: %s\n", qPrintable(d->windowTitle()));
          d->accept();
        }
      });
      t->start(400);
    }
    else if (cmd == "ctxmenu")   // ctxmenu:plik (pusty = wolne miejsce) – menu kontekstowe aktywnego panelu, zrzut do TUXSCP_POPUP_SHOT
    {
      FilePanel * panel = FActive ? FActive : FRemote;
      const int row = panel->model()->rowOf(arg);
      QAbstractItemView * v = panel->view();
      if (row >= 0)
      {
        v->selectionModel()->clearSelection();
        v->setCurrentIndex(panel->model()->index(row, 0));
      }
      const QPoint at = row >= 0 ? v->visualRect(panel->model()->index(row, 0)).center() : QPoint(60, v->viewport()->height() - 20);
      QTimer::singleShot(400, [] {
        if (QWidget * m = QApplication::activePopupWidget())
        {
          if (qEnvironmentVariableIsSet("TUXSCP_POPUP_SHOT"))
            m->grab().save(qEnvironmentVariable("TUXSCP_POPUP_SHOT"));
          for (QAction * a : m->actions())
            std::fprintf(stderr, "menu: %s%s\n", qPrintable(a->isSeparator() ? QString("----") : a->text()),
                         a->menu() ? " >" : a->isEnabled() ? "" : " (wyłączone)");
          // TUXSCP_CTX_CLICK=podpis: kliknięcie pozycji (także z podmenu – akcja domyślna)
          const QString click = qEnvironmentVariable("TUXSCP_CTX_CLICK");
          auto * menu = qobject_cast<QMenu *>(m);
          for (QAction * a : m->actions())
            if (menu && !click.isEmpty() && QString(a->text()).remove('&') == click)
            {
              const QPoint c = menu->actionGeometry(a).center();
              QMouseEvent press(QEvent::MouseButtonPress, c, m->mapToGlobal(c), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
              QMouseEvent release(QEvent::MouseButtonRelease, c, m->mapToGlobal(c), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
              QApplication::sendEvent(m, &press);
              QApplication::sendEvent(m, &release);
              std::fprintf(stderr, "kliknięto: %s\n", qPrintable(click));
              return;
            }
          m->close();
        }
      });
      QTimer::singleShot(0, this, [this, panel, v, at, row] { panelContextMenu(panel, v->viewport()->mapToGlobal(at), row >= 0); });
    }
    else if (cmd == "tabs")   // karty: podpis, [aktywna], (bez połączenia)
    {
      QStringList out;
      for (SessionTab * t : std::as_const(FSessions))
        out << tabCaption(t) + (t == FCurrent ? " [aktywna]" : "") + (t->Pending ? " (bez połączenia)" : "") +
               (t->Connecting ? " (łączenie)" : "");
      std::fprintf(stderr, "karty: %s\n", qPrintable(out.join(" | ")));
    }
    else if (cmd == "tab")   // tab:N – przełączenie na kartę
      FTabs->setCurrentIndex(arg.toInt());
    else if (cmd == "columns")   // układ kolumn paneli: parametry i nagłówek (kolejność, szerokości)
    {
      for (FilePanel * p : {FLocal, FRemote})
      {
        QHeaderView * h = p->view()->header();
        QStringList vis;
        for (int pos = 0; pos < h->count(); ++pos)
        {
          const int l = h->logicalIndex(pos);
          vis << QString("%1%2:%3").arg(h->isSectionHidden(l) ? "-" : "")
                   .arg(p->model()->headerData(l, Qt::Horizontal, Qt::DisplayRole).toString()).arg(h->sectionSize(l));
        }
        std::fprintf(stderr, "%s: %s\n", p == FLocal ? "lokalny" : "zdalny", qPrintable(vis.join(" ")));
      }
      std::fprintf(stderr, "params L=%s\nparams R=%s\nparams O=%s\n", qPrintable(config().LocalPanelDirViewParams),
                   qPrintable(config().RemotePanelDirViewParams), qPrintable(config().OtherLocalPanelDirViewParams));
    }
    else if (cmd == "queuestate")   // stan pozycji kolejki i akcji pytań (testy QueueAutoPopup)
    {
      for (int r = 0; r < FQueueView->topLevelItemCount(); ++r)
      {
        const QueueItem * qi = FQueue ? FQueue->item(FQueueView->topLevelItem(r)->data(0, Qt::UserRole).toInt()) : nullptr;
        std::fprintf(stderr, "kolejka: %s | %s | pomocnicze: %d | pliki %d/%d\n",
                     qPrintable(FQueueView->topLevelItem(r)->text(1).section('/', -1)),
                     qPrintable(FQueueView->topLevelItem(r)->text(3)), qi ? int(qi->Helpers.size()) : -1,
                     qi ? qi->Progress.FilesDone : -1, qi ? qi->Progress.FilesTotal : -1);
      }
      if (FQueueView->topLevelItemCount() > 0)
        FQueueView->setCurrentItem(FQueueView->topLevelItem(0));
      for (const char * a : {"QueueItemQueryAction", "QueueItemErrorAction", "QueueItemPromptAction"})
        if (QAction * act = FUi->action(a))
          std::fprintf(stderr, "%s: %s\n", a, act->isEnabled() ? "dostępna" : "-");
    }
    else if (cmd == "props") QTimer::singleShot(0, FRemote, &FilePanel::showProperties);   // okno Właściwości (modalne)
    else if (cmd == "chown")   // chown:plik,właściciel,grupa[,r] – jak OK we Właściwościach
    {
      const QStringList a = arg.split(',');
      FSftp->changeMode({FileSystem::join(FRemote->model()->path(), a.value(0))}, 0, 0, a.value(3) == "r", false,
                        a.value(1), a.value(2));
    }
  }
  std::fprintf(stderr, "katalog: %s\n", qPrintable(FLocal->model()->path()));
  std::fprintf(stderr, "układ: %s\n", qPrintable(config().LocalPanelDirViewParams));
  QTimer::singleShot(400, this, [this] {
    std::fprintf(stderr, "po chwili: lewy %s | prawy %s\n", qPrintable(FLocal->model()->path()), qPrintable(FRemote->model()->path()));
  });
  std::fprintf(stderr, "zaznaczone: %s\n", qPrintable(FLocal->explicitlySelectedNames().join(",")));
  QStringList shown;
  for (int r = 0; r < FLocal->model()->rowCount(); ++r) shown << FLocal->model()->entry(r).Name;
  std::fprintf(stderr, "widoczne: %s\n", qPrintable(shown.join(",")));
}

void MainWindow::debugCopy(const QString & spec)
{
  if (spec.startsWith("mark:"))   // operacje debugMark po otwarciu sesji (np. wiersz poleceń na panelu zdalnym)
  {
    debugMark(spec.mid(5));
    return;
  }
  const QString op = spec.contains(':') ? spec.section(':', 0, 0) : QString("copy");
  const QString name = spec.contains(':') ? spec.section(':', 1) : spec;
  const int row = FRemote->model()->rowOf(name);
  if (row >= 0)
    FRemote->view()->setCurrentIndex(FRemote->model()->index(row, 0));
  FRemote->view()->setFocus();
  setActivePanel(FRemote);
  if (op == "genurl" || op == "genscript")
  {
    QTimer::singleShot(600, this, [this, op] {
      if (op == "genscript")
        QTimer::singleShot(300, [] {
          QWidget * d = QApplication::activeModalWidget();
          auto * t = d ? d->findChild<QTabWidget *>("OptionsPageControl") : nullptr;
          if (t)
            t->setCurrentIndex(1);
        });
      if (QAction * a = FUi->action("SessionGenerateUrlAction2"))
        a->trigger();
    });
    return;
  }
  if (op == "dupl" || op == "movr")
  {
    QTimer::singleShot(600, this, [this, op] {
      remoteTransferFiles({FileSystem::join(FRemote->model()->path(), "dane")}, op == "movr");
    });
    return;
  }
  if (op == "localtab" || op == "localtabback")
  {
    SessionTab * remote = FCurrent;
    newLocalTab(QString(), name);
    if (op == "localtabback")
      QTimer::singleShot(500, this, [this, remote] { switchToSession(remote); });
    return;
  }
  if (op == "wssave")
  {
    saveWorkspace(name);
    return;
  }
  if (op == "fsinfo")
  {
    QTimer::singleShot(600, this, [this] { InfoDialogs::fileSystemInfo(this, FSftp, FRemote->model()->path()); });
    return;
  }
  if (op == "queue" || op == "queuepause" || op == "queuemenu")
  {
    // Panel kolejki z prawdziwym transferem: plik lokalny "name" wysyłany z limitem 64 KB/s,
    // queuepause – wstrzymany po 1 s, queuemenu – menu kontekstowe (zrzut do TUXSCP_POPUP_SHOT)
    CopyParam slow = config().currentCopyParam();
    slow.CPSLimit = 64 * 1024;
    setQueueShow(0);
    const int id = FQueue->add(true, {name}, FRemote->model()->path(), false, true, &slow);
    FQueue->add(true, {name}, FRemote->model()->path(), false, true, &slow);
    QTimer::singleShot(1000, this, [this, op, id] {
      for (int r = 0; r < FQueueView->topLevelItemCount(); ++r)
        if (FQueueView->topLevelItem(r)->data(0, Qt::UserRole).toInt() == id)
          FQueueView->setCurrentItem(FQueueView->topLevelItem(r));
      if (op == "queuepause")
        FQueue->setPaused(id, true);
      if (op == "queuemenu")
      {
        QTimer::singleShot(300, [] {
          if (QWidget * p = QApplication::activePopupWidget())
          {
            p->grab().save(qEnvironmentVariable("TUXSCP_POPUP_SHOT"));
            p->close();
          }
        });
        queueContextMenu(QPoint(40, 10));
      }
    });
  }
  else if (op == "copy") copyFiles(FRemote);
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
          edit->insertPlainText("dopisane w edytorze TuxSCP ąę\n");
          for (QAction * a : ed->actions())
            if (a->text() == tr("&Save"))
              a->trigger();
          qWarning("zapisano, odsyłanie...");
        }
  }
  else if (op == "closeall")
  {
    // Test kart: zamknięcie wszystkich sesji – powrót do karty "Lokalny"
    while (FCurrent)
      closeSession();
  }
  else if (op == "duplicate")
  {
    // Test kart: druga sesja (Duplikuj kartę) w katalogu "name", potem powrót do pierwszej
    FRemote->navigate(name.isEmpty() ? FRemote->model()->path() : name);
    QTimer::singleShot(500, this, [this] {
      FUi->action("DuplicateTabAction")->trigger();
      QTimer::singleShot(2500, this, [this] {
        if (FSessions.size() > 1)
          FRemote->navigate("/home/test");   // druga karta w innym katalogu
      });
      QTimer::singleShot(3500, this, [this] {
        if (FSessions.size() > 1) switchToSession(FSessions.first());
      });
      // Kontrola w dzienniku: katalogi obu kart po przełączaniu
      QTimer::singleShot(4500, this, [this] {
        qWarning("karta 1: %s", qPrintable(FRemote->model()->path()));
        if (FSessions.size() > 1) switchToSession(FSessions.last());
      });
      QTimer::singleShot(5500, this, [this] {
        qWarning("karta 2: %s, kart sesji: %d", qPrintable(FRemote->model()->path()), int(FSessions.size()));
        if (FSessions.size() > 1) switchToSession(FSessions.first());
      });
    });
  }
  else if (op == "console")
    openConsole(QString(), name);
  else if (op.startsWith("custom"))
  {
    // Test: polecenie własne o nazwie "custom=Nazwa" na zaznaczonym pliku
    for (const CustomCommandType & c : std::as_const(config().CustomCommandList))
      if (QString(c.Name).remove('&') == spec.section(':', 0, 0).section('=', 1))
        runCustomCommand(c);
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
    FullSynchronizeDialog dlg(FLocal->model()->path(), FRemote->model()->path(), false, this,
                              FProtocol == fsSFTP || FProtocol == fsSFTPonly || FProtocol == fsSCPonly);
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
// (~/.cache/TuxSCP/drag/…) i oddaj ścieżki lokalne. Odpowiednik trybu WinSCP bez rozszerzenia powłoki.
QList<QUrl> MainWindow::downloadForDrag(const QStringList & remotePaths)
{
  QList<QUrl> urls;
  if (!FQueue)
    return urls;
  const QString base = config().expandedTemporaryDirectory();
  const QString dir = config().uniqueTemporaryDir();
  if (dir.isEmpty())
    return urls;
  FTemporaryRoots << dir;   // usuwany przy zamknięciu (menedżer plików kopiuje go od razu)
  // DoWarnLackOfTempSpace: za mało miejsca na pliki (z zapasem DDWarnLackOfTempSpaceRatio)
  if (config().DDWarnLackOfTempSpace)
  {
    qint64 required = 0;
    for (const QString & p : remotePaths)
    {
      const int row = FRemote->model()->rowOf(p.mid(p.lastIndexOf('/') + 1));
      if (row >= 0 && !FRemote->model()->entry(row).IsDir)
        required += FRemote->model()->entry(row).Size;
    }
    const qint64 free = QStorageInfo(dir).bytesAvailable();
    if (free >= 0 && free < qint64(required * config().DDWarnLackOfTempSpaceRatio))
    {
      const QString text = tr("Too little space on temporary drive!\n\nWhen dragging files from remote directory, files are "
                              "downloaded first to temporary directory '%1'. There are %2 free on the drive. Total size of "
                              "dragged files is %3.\n\nNote: Temporary directory can be changed from Preferences window.\n\n"
                              "Do you still want to download files?")
                             .arg(base, DirModel::formatBytes(free), DirModel::formatBytes(required));
      bool never = false;
      MessageDlg::Params p;
      p.NeverAskAgainCheck = true;
      p.NeverAskAgain = &never;
      const bool yes = MessageDlg::show(this, MessageDlg::mainInstruction(text.section("\n\n", 0, 0)) + "\n\n" +
                                                text.section("\n\n", 1),
                                        MessageDlg::Warning, MessageDlg::Yes | MessageDlg::No, p) == MessageDlg::Yes;
      if (yes && never)
      {
        config().DDWarnLackOfTempSpace = false;
        config().save();
      }
      if (!yes)
      {
        QDir(dir).removeRecursively();
        return urls;
      }
    }
  }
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
    // F4: pierwszy edytor z listy, którego maska pasuje do nazwy (TWinConfiguration::FindEditor)
    QString use = editor;
    bool text = false;
    if (editor == "auto")
    {
      const EditorPreference & pref = config().editorFor(e.Name);
      use = pref.Editor == EditorPreference::Open ? QStringLiteral("open")
            : pref.Editor == EditorPreference::External ? "cmd:" + pref.ExternalEditor : QString();
      text = pref.Editor == EditorPreference::External && pref.ExternalEditorText;
    }
    else if (editor.startsWith("cmd:"))
      for (const EditorPreference & pref : std::as_const(config().EditorList))
        if (pref.Editor == EditorPreference::External && "cmd:" + pref.ExternalEditor == editor)
          text = pref.ExternalEditorText;
    if (panel->fileSystem() && panel->fileSystem()->isLocal())
    {
      if (use.isEmpty())
        (new EditorWindow(path, path))->show();
      else
        launchExternal(use, path);
    }
    else
      editRemote(path, use, false, text);
  }
}

bool MainWindow::launchExternal(const QString & editor, const QString & file)
{
  bool ok = false;
  QString name = tr("Associated application").remove('&');
  if (editor == "open")
    ok = QDesktopServices::openUrl(QUrl::fromLocalFile(file));
  else if (editor.startsWith("cmd:"))
  {
    // Edytor zewnętrzny: "!.!" zastępowane nazwą pliku, inaczej nazwa dopisana na końcu
    QString cmd = editor.mid(4);
    QStringList args = QProcess::splitCommand(cmd.contains("!.!") ? cmd : cmd + " \"!.!\"");
    for (QString & a : args)
      a.replace("!.!", file);
    name = args.value(0);
    ok = !args.isEmpty() && QProcess::startDetached(args.takeFirst(), args);
  }
  else
    for (const DesktopApp & app : XdgApps::textEditors())
      if (app.Id == editor)
      {
        name = app.Name;
        ok = XdgApps::launch(app, file);
      }
  if (!ok)
    MessageDlg::operationError(this, tr("Cannot launch editor '%1'.").arg(name));   // EDITOR_ERROR
  return ok;
}

// Podmenu "Edytuj": Edytuj (F4) | Wewnętrzny edytor | aplikacja skojarzona | edytory z systemu |
// Edytuj z… | Konfiguruj – układ jak TCustomScpExplorerForm::EditMenuItemPopup
// Menu kontekstowe panelu (NonVisual.dfm): RemoteFilePopup/LocalFilePopup na pliku,
// RemoteDirViewPopup/LocalDirViewPopup na pustym miejscu. Akcje "…Focused…" wykonują swój
// odpowiednik (operacja na zaznaczonych albo bieżącym pliku); pozycje z podmenu (Edytuj, Pobierz…)
// po kliknięciu wykonują akcję domyślną, jak w WinSCP.
void MainWindow::panelContextMenu(FilePanel * panel, const QPoint & globalPos, bool onFile)
{
  setActivePanel(panel);
  QMenu menu(this);
  const bool remote = panel == FRemote && panel->fileSystem() && !panel->fileSystem()->isLocal();
  const bool localBrowser = FRemote->fileSystem() && FRemote->fileSystem()->isLocal();
  // Pozycja z podpisem/ikoną akcji `look` (np. …Focused…), wykonująca akcję `run`
  auto item = [this](QMenu * m, const char * look, const char * run = nullptr) -> QAction * {
    QAction * shown = FUi->action(look);
    QAction * target = FUi->action(run ? run : look);
    if (!shown || !target)
      return nullptr;
    QAction * a = m->addAction(shown->icon(), shown->text());
    a->setShortcut(target->shortcut());
    a->setEnabled(target->isEnabled());
    connect(a, &QAction::triggered, target, &QAction::trigger);
    return a;
  };
  // Podmenu z akcją domyślną (TTBXSubmenuItem z Action): kliknięcie pozycji wykonuje akcję
  auto submenu = [this, &menu](QMenu * m, const char * look, const char * run) -> QMenu * {
    QAction * shown = FUi->action(look);
    QAction * target = FUi->action(run);
    auto * sub = new QMenu(shown ? shown->text() : QString(), m);
    if (shown)
      sub->setIcon(shown->icon());
    QAction * a = m->addMenu(sub);
    if (target)
    {
      a->setShortcut(target->shortcut());
      a->setEnabled(target->isEnabled());
      a->setProperty("defaultAction", QVariant::fromValue(static_cast<QObject *>(target)));
    }
    Q_UNUSED(menu);
    return sub;
  };
  auto plainSub = [](QMenu * m, const QString & title) { return m->addMenu(title); };

  if (onFile)
  {
    const QList<DirEntry> sel = panel->selectedEntries();
    if (remote && sel.size() == 1 && sel.first().IsLink)
      item(&menu, "CurrentAddEditLinkContextAction", "CurrentAddEditLinkAction");
    if (QAction * open = item(&menu, "CurrentOpenAction"))
      if (sel.size() == 1 && sel.first().IsDir)
      {
        QFont f = open->font();
        f.setBold(true);
        open->setFont(f);
      }
    QMenu * edit = submenu(&menu, "CurrentEditFocusedAction", "CurrentEditAction");
    edit->menuAction()->setShortcut(QKeySequence());   // w WinSCP bez skrótu przy "Edytuj"
    connect(edit, &QMenu::aboutToShow, this, [this, edit, panel] { fillEditMenu(edit, panel); });
    if (!(sel.size() == 1 && sel.first().IsDir))
    {
      QFont f = edit->menuAction()->font();
      f.setBold(true);
      edit->menuAction()->setFont(f);
    }
    if (remote)
    {
      QMenu * copy = submenu(&menu, "RemoteCopyFocusedAction", "RemoteCopyAction");
      item(copy, "RemoteCopyFocusedNonQueueAction", "RemoteCopyNonQueueAction");
      item(copy, "RemoteCopyFocusedQueueAction", "RemoteCopyQueueAction");
      copy->addSeparator();
      item(copy, "RemoteMoveFocusedAction", "RemoteMoveAction");
      item(&menu, "RemoteCopyToFocusedAction", "RemoteCopyToAction");
      item(&menu, "RemoteMoveToFocusedAction", "RemoteMoveToAction");
    }
    else if (localBrowser)
    {
      item(&menu, "LocalLocalCopyFocusedAction");
      item(&menu, "LocalLocalMoveFocusedAction");
    }
    else
    {
      QMenu * copy = submenu(&menu, "LocalCopyFocusedAction", "LocalCopyAction");
      item(copy, "LocalCopyFocusedNonQueueAction", "LocalCopyNonQueueAction");
      item(copy, "LocalCopyFocusedQueueAction", "LocalCopyQueueAction");
      copy->addSeparator();
      item(copy, "LocalMoveFocusedAction", "LocalMoveAction");
    }
    item(&menu, "CurrentDeleteFocusedAction", "CurrentDeleteAction");
    item(&menu, "CurrentRenameAction");
    menu.addSeparator();
    item(&menu, "CurrentCopyToClipboardFocusedAction2", "CurrentCopyToClipboardAction2");
    menu.addSeparator();
    QMenu * commands = submenu(&menu, "CustomCommandsFileAction", "CustomCommandsFileAction");
    commands->menuAction()->setProperty("defaultAction", QVariant());
    connect(commands, &QMenu::aboutToShow, this, [this, commands] { fillCustomCommandsMenu(commands, true); });
    QMenu * names = plainSub(&menu, tr("&File Names"));
    item(names, "FileListToCommandLineAction");
    item(names, "FileListToClipboardAction");
    item(names, "FullFileListToClipboardAction");
    if (remote)
      item(names, "FileGenerateUrlAction2");
    menu.addSeparator();
    item(&menu, "CurrentPropertiesFocusedAction", "CurrentPropertiesAction");
  }
  else
  {
    const char * side = panel == FLocal || !remote ? "Local" : "Remote";
    auto act = [side](const char * name) { return QByteArray(side) + name; };
    QMenu * go = plainSub(&menu, tr("&Go To"));
    item(go, act("OpenDirAction"));
    item(go, act("ExploreDirectoryAction"));
    go->addSeparator();
    item(go, act("ParentDirAction"));
    item(go, act("RootDirAction"));
    item(go, act("HomeDirAction"));
    go->addSeparator();
    item(go, act("BackAction"));
    item(go, act("ForwardAction"));
    item(&menu, act("RefreshAction"));
    if (remote)
    {
      item(&menu, act("AddBookmarkAction2"));
      item(&menu, act("FilterAction"));
    }
    else
    {
      item(&menu, act("FilterAction"));
      item(&menu, act("AddBookmarkAction2"));
    }
    item(&menu, act("PathToClipboardAction2"));
    menu.addSeparator();
    QMenu * create = plainSub(&menu, tr("&New"));
    item(create, "NewFileAction");
    item(create, "NewDirAction");
    if (remote)
      item(create, "NewLinkAction");
    item(&menu, "PasteAction3");
    if (remote)
    {
      QMenu * commands = submenu(&menu, "CustomCommandsNonFileAction", "CustomCommandsNonFileAction");
      commands->menuAction()->setProperty("defaultAction", QVariant());
      connect(commands, &QMenu::aboutToShow, this, [this, commands] { fillCustomCommandsMenu(commands, false); });
    }
  }
  // Kliknięcie pozycji z podmenu – akcja domyślna (np. "Pobierz..." = F5)
  auto * clicks = new SubmenuDefaultFilter(&menu);
  for (QMenu * m : menu.findChildren<QMenu *>())
    m->installEventFilter(clicks);
  menu.installEventFilter(clicks);
  menu.exec(globalPos);
}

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
  connect(internal, &QAction::triggered, this, [this, target] { editFiles(target(), QString()); });
  connect(menu->addAction(tr("&Associated application")), &QAction::triggered, this,
          [this, target] { editFiles(target(), "open"); });
  // Edytory zewnętrzne z listy Preferencje > Edytory (EditorMenu: unikalne nazwy)
  QStringList seen;
  for (const EditorPreference & e : std::as_const(config().EditorList))
    if (e.Editor == EditorPreference::External && !seen.contains(e.ExternalEditor))
    {
      seen << e.ExternalEditor;
      connect(menu->addAction(e.name()), &QAction::triggered, this,
              [this, target, cmd = e.ExternalEditor] { editFiles(target(), "cmd:" + cmd); });
    }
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

void MainWindow::editRemote(const QString & remotePath, const QString & editor, bool isNew, bool text)
{
  if (!FQueue || !FSftp)
    return;
  // TemporaryDirectoryForRemoteFiles: osobny katalog "scpXXXXX" dla każdego edytowanego pliku (albo stała
  // ścieżka), z nazwą sesji i ścieżką zdalną wg Preferencji > Miejsce zapisu
  const QString name = remotePath.mid(remotePath.lastIndexOf('/') + 1);
  const QString remoteDir = FileSystem::parentOf(remotePath);
  QString root;
  const QString dir = config().temporaryDirectoryForRemoteFiles(remoteDir, FCurrent ? FCurrent->Data.sessionName() : QString(),
                                                                false, &root);
  if (dir.isEmpty())
  {
    MessageDlg::operationError(this, tr("Cannot create temporary directory '%1'. You may change root directory to store temporary files in "
                                        "Preferences.").arg(config().expandedTemporaryDirectory()));
    return;
  }
  if (!root.isEmpty())
    FTemporaryRoots << root;
  const QString local = dir + "/" + name;
  FEditQueues.insert(local, FQueue);
  FEditFs.insert(local, FSftp);
  FEditSourceTime.remove(local);
  if (config().EditorCheckNotModified && !isNew)
    FEditSourceTime.insert(local, remoteModification(FSftp, remoteDir, name));   // pusty = bez sprawdzania
  if (text)
    FEditTextMode.insert(local);
  if (isNew)
  {
    QFile f(local);
    if (f.open(QIODevice::WriteOnly))
      f.close();
  }
  else if (const CopyParam params = editCopyParam(text); !runModal(FQueue->add(false, {remotePath}, dir, false, false, &params)))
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
      MessageDlg::show(this, tr("<b>Try to open large file?</b><br><br>The file you are trying to open in an internal editor "
                              "is too large (%1). The internal editor is not designed for editing large files. Consider "
                              "using an external editor capable of editing large files.<br><br>You may try to open the "
                              "file anyway, but the editor may fail.").arg(DirModel::formatBytes(size))
                             .replace("<b>", "**").replace("</b>", "**").replace("<br>", "\n"),
                       MessageDlg::Warning, MessageDlg::OK | MessageDlg::Cancel,
                       MessageDlg::Params{QString(), {{MessageDlg::OK, tr("&Open")}}}) != MessageDlg::OK)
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
  // Odsyłanie przez kolejkę sesji, z której plik był otwarty (karta mogła się zmienić)
  TransferQueue * queue = FEditQueues.contains(localFile) ? FEditQueues.value(localFile).data() : FQueue;
  if (!queue)
  {
    MessageDlg::operationError(editor ? static_cast<QWidget *>(editor) : this, tr("Cannot upload file '%1': the session was closed.").arg(QFileInfo(localFile).fileName()));
    return;
  }
  // EditorCheckNotModified (EDIT_CHANGED_EXTERNALLY): plik na serwerze zmieniony od otwarcia – pytanie
  if (const QDateTime source = FEditSourceTime.value(localFile); source.isValid())
  {
    const QString name = QFileInfo(localFile).fileName();
    const QDateTime now = remoteModification(FEditFs.value(localFile), remoteDir, name);
    if (now.isValid() && now != source)
    {
      if (!MessageDlg::confirm(editor ? static_cast<QWidget *>(editor) : this,
                               tr("The remote file has been changed while you were editing it. Do you want to "
                                  "overwrite it anyway?"), MessageDlg::Yes | MessageDlg::No))
        return;
    }
  }
  const CopyParam params = editCopyParam(FEditTextMode.contains(localFile));
  const int id = queue->add(true, {localFile}, remoteDir, false, true, &params);
  QPointer<EditorWindow> ed(editor);
  if (ed)
    ed->setUploading(true);
  auto c = std::make_shared<QMetaObject::Connection>();
  *c = connect(queue, &TransferQueue::itemFinished, this,
               [=, this](int i, bool, const QString &, const QString & error, bool canceled, bool) {
    if (i != id) return;
    disconnect(*c);
    if (ed)
      ed->setUploading(false);
    if (!error.isEmpty() && !canceled)
      MessageDlg::operationError(ed ? static_cast<QWidget *>(ed) : this, error);
    else
    {
      // Nasz zapis zmienia czas na serwerze – nowy punkt odniesienia dla kolejnego zapisu
      if (FEditSourceTime.contains(localFile))
        FEditSourceTime.insert(localFile, remoteModification(FEditFs.value(localFile), remoteDir,
                                                             QFileInfo(localFile).fileName()));
      if (queue == FQueue && FRemote->model()->path() == remoteDir)
        FRemote->refresh();
    }
  });
}

// Czas modyfikacji pliku na serwerze: odczyt katalogu przez połączenie sesji (najwyżej 15 s)
QDateTime MainWindow::remoteModification(RemoteFileSystem * fs, const QString & dir, const QString & name)
{
  if (!fs)
    return {};
  QDateTime result;
  QEventLoop loop;
  auto c1 = connect(fs, &FileSystem::listed, &loop, [&](const QString & path, const QVector<DirEntry> & entries) {
    if (path != dir)
      return;
    for (const DirEntry & e : entries)
      if (e.Name == name)
        result = e.Modified;
    loop.quit();
  });
  auto c2 = connect(fs, &FileSystem::failed, &loop, [&](const QString & path, const QString &) {
    if (path == dir)
      loop.quit();
  });
  QTimer::singleShot(15000, &loop, &QEventLoop::quit);
  fs->list(dir);
  loop.exec();
  disconnect(c1);
  disconnect(c2);
  return result;
}

void MainWindow::showPreferences(const QString & sheet)
{
  PreferencesDialog dlg(this, sheet);
  if (dlg.exec() != QDialog::Accepted)
    return;
  if (dlg.restartRequired())   // inny plik INI (Miejsce zapisu)
  {
    ConfigTools::restartApplication();
    return;
  }
  applyConfiguration();
}

void MainWindow::applyConfiguration()
{
  updateCustomCommandsToolbar();
  applyShortcutScheme();   // ExplorerKeyboardShortcuts
  // Preferencje > Interfejs: przebudowa po zamknięciu okna (poza obsługą kliknięcia w menu/pasku)
  if ((config().UiInterface == 1) != FExplorer)
    QTimer::singleShot(0, this, [this] { applyInterface(config().UiInterface == 1); });

  // Commander: zamienione panele (lokalny po prawej) – SwappedPanels
  if (!FExplorer && (FSplitter->indexOf(FLocal) == 0) == config().SwappedPanels)
  {
    const QList<int> sizes = FSplitter->sizes();
    FSplitter->insertWidget(0, config().SwappedPanels ? static_cast<QWidget *>(FRemote) : static_cast<QWidget *>(FLocal));
    FSplitter->setSizes({sizes.value(1), sizes.value(0)});
  }
  FTabs->setElideMode(config().SessionTabCaptionTruncation ? Qt::ElideRight : Qt::ElideNone);
  // Odświeżanie panelu zdalnego co N sekund (RefreshRemotePanel)
  if (config().RefreshRemotePanel && config().RefreshRemotePanelInterval > 0)
    FRefreshTimer->start(config().RefreshRemotePanelInterval * 1000);
  else
    FRefreshTimer->stop();
  updateTitle();
  updateCustomCommandShortcuts();
  FLocal->applyConfiguration();
  FRemote->applyConfiguration();
  setQueueVisible(config().QueueViewShow == 0 || (config().QueueViewShow == 1 && FQueue && !FQueue->isEmpty()));
}

void MainWindow::synchronize()
{
  if (FCurrent && FCurrent->Local)
  {
    synchronizeLocalLocal();
    return;
  }
  if (!FSftp || !FQueue)
    return;
  QStringList selected = FLocal->explicitlySelectedNames() + FRemote->explicitlySelectedNames();
  selected.removeDuplicates();
  FullSynchronizeDialog dlg(FLocal->model()->path(), FRemote->model()->path(), !selected.isEmpty(), this,
                            FProtocol == fsSFTP || FProtocol == fsSFTPonly || FProtocol == fsSCPonly);
  dlg.setCopyParam(config().currentCopyParam(), copyParamAttrs(true, FProtocol));
  if (dlg.exec() != QDialog::Accepted)
    return;
  const CopyParam copyParam = dlg.copyParam();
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
  QElapsedTimer total;   // Start (synchronizacja) i CollectElapsed (porównanie) – podsumowanie
  total.start();
  qint64 collectMs = 0;
  const int id = FSftp->synchronizeCollect(params, localDir, remoteDir);
  auto c = connect(FSftp, &RemoteFileSystem::syncCollected, this,
                   [&](int i, const QVector<SyncItem> & it, const QString & e, bool cancel) {
    if (i != id) return;
    items = it;
    error = e;
    canceled = cancel;
    done = true;
    collectMs = total.elapsed();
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
    MessageDlg::operationError(this, error);
    return;
  }
  bool any = false;
  for (const SyncItem & it : std::as_const(items))
    any |= it.Checked;
  if (items.isEmpty() || (!params.PreviewChanges && !any))
  {
    MessageDlg::information(this, tr("No differences found."));   // COMPARE_NO_DIFFERENCES
    return;
  }
  if (params.PreviewChanges)
  {
    SynchronizeChecklistDialog checklist(items, params, localDir, remoteDir, this);
    checklist.setHandlers(checklistHandlers(false));
    if (checklist.exec() != QDialog::Accepted)
      return;
    items = checklist.items();
  }
  const int qid = FQueue->addSynchronization(items, params.Timestamp, localDir, remoteDir, &copyParam);
  ProgressDialog progress(FQueue, qid, this);
  if (FQueue->item(qid))
    progress.exec();
  FLocal->refresh();
  FRemote->refresh();

  // SynchronizeSummary: przesłane i usunięte pliki, czas porównania i synchronizacji, "Nie pokazuj więcej"
  if (config().SynchronizeSummary)
  {
    qint64 up = 0, down = 0, upBytes = 0, downBytes = 0, delLocal = 0, delRemote = 0;
    for (const SyncItem & it : std::as_const(items))
    {
      if (!it.Checked || it.IsDir)
        continue;
      switch (it.Act)
      {
        case SyncItem::UploadNew: case SyncItem::UploadUpdate: ++up; upBytes += it.LocalSize; break;
        case SyncItem::DownloadNew: case SyncItem::DownloadUpdate: ++down; downBytes += it.RemoteSize; break;
        case SyncItem::DeleteLocal: ++delLocal; break;
        case SyncItem::DeleteRemote: ++delRemote; break;
        default: break;
      }
    }
    const QStringList parts =
      tr("Files uploaded: %1 (%2)|Files downloaded: %3 (%4)|Local files deleted: %5|Remote files deleted: %6|"
         "Comparison time: %7|Synchronization time: %8").split('|');
    auto span = [](qint64 ms) {
      const qint64 s = ms / 1000;
      return QString("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
    };
    const QLocale l;
    QString message = MessageDlg::mainInstruction(tr("Synchronization was completed.")) + "\n";
    if (!params.Timestamp)
    {
      message += "\n";
      if (up > 0)
        message += parts.value(0).arg(l.toString(up), DirModel::formatBytes(upBytes)) + "\n";
      if (down > 0)
        message += parts.value(1).arg(l.toString(down), DirModel::formatBytes(downBytes)) + "\n";
      if (delLocal > 0)
        message += parts.value(2).arg(l.toString(delLocal)) + "\n";
      if (delRemote > 0)
        message += parts.value(3).arg(l.toString(delRemote)) + "\n";
    }
    message += "\n" + parts.value(4).arg(span(collectMs)) + "\n" + parts.value(5).arg(span(total.elapsed()));
    bool never = false;
    MessageDlg::Params p;
    p.NeverAskAgainCheck = true;
    p.NeverAskAgain = &never;
    MessageDlg::show(this, message, MessageDlg::Information, MessageDlg::OK, p);
    if (never)
    {
      config().SynchronizeSummary = false;
      config().save();
    }
  }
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
    MessageDlg::information(this, tr("No differences found."));
}

// Czekanie na operację na plikach (operationFinished) z pętlą zdarzeń
bool MainWindow::waitFileOperation(FileSystem * fs, int id, QString * error)
{
  QString e;
  bool done = false;
  auto c = connect(fs, &FileSystem::operationFinished, this, [&](int i, const QString & err) {
    if (i == id) { e = err; done = true; }
  });
  while (!done)
    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
  disconnect(c);
  if (error)
    *error = e;
  return e.isEmpty();
}

// Lista kontrolna synchronizacji: przeniesienie (SynchronizeMove), rozmiar katalogów i polecenia
// własne porównujące pliki (lokalne z "!^!", plik zdalny pobierany do katalogu tymczasowego)
SynchronizeChecklistDialog::Handlers MainWindow::checklistHandlers(bool localLocal)
{
  SynchronizeChecklistDialog::Handlers h;
  auto localSize = [](const QString & dir) {
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
      it.next();
      total += it.fileInfo().size();
    }
    return total;
  };
  if (localLocal)
  {
    h.Move = [this](bool, const QString & from, const QString & to) {
      if (QFile::rename(from, to))
        return true;
      MessageDlg::operationError(this, tr("Error moving file '%1' to '%2'.").arg(from, to));
      return false;
    };
    h.DirectorySize = [localSize](bool, const QString & dir) { return localSize(dir); };
    return h;
  }
  h.Move = [this](bool remote, const QString & from, const QString & to) {
    if (!remote)
    {
      if (QFile::rename(from, to))
        return true;
      MessageDlg::operationError(this, tr("Error moving file '%1' to '%2'.").arg(from, to));
      return false;
    }
    QString error;
    if (FSftp && waitFileOperation(FSftp, FSftp->rename(from, to), &error))
      return true;
    if (!error.isEmpty())
      MessageDlg::operationError(this, error);
    return false;
  };
  h.DirectorySize = [this, localSize](bool remote, const QString & dir) -> qint64 {
    if (!remote)
      return localSize(dir);
    if (!FSftp)
      return -1;
    qint64 bytes = -1;
    bool done = false;
    const int id = FSftp->calculateSize({dir});
    auto c = connect(FSftp, &FileSystem::sizeCalculated, this, [&](int i, qint64 b, int, int) {
      if (i == id) { bytes = b; done = true; }
    });
    while (!done)
      QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    disconnect(c);
    return bytes;
  };
  for (const CustomCommandType & cc : std::as_const(config().CustomCommandList))
    if ((cc.Params & ccLocal) && CustomCommand::hasLocalFileName(cc.Command))
      h.Commands << cc;
  h.RunCommand = [this](const CustomCommandType & command, const QStringList & local, const QStringList & remote) {
    QString cmd;
    if (!FSftp || !FQueue || !CustomCommandDialogs::interactive(this, command, cmd))
      return;
    const QString tempDir = config().uniqueTemporaryDir();
    const CopyParam params = editCopyParam();
    if (!runModal(FQueue->add(false, remote, tempDir, false, true, &params)))
    {
      QDir(tempDir).removeRecursively();
      return;
    }
    const CustomCommandData data = CustomCommandData::fromSession(FSftp->session());
    QString output;
    const bool capture = command.Params & (ccShowResults | ccCopyResults | ccShowResultsInMsgBox);
    for (int i = 0; i < local.size(); ++i)
    {
      const QString remoteCopy = tempDir + "/" + remote[i].section('/', -1);
      const QString line = CustomCommand::fileCommand(cmd, CustomCommand::Local, data, QFileInfo(remote[i]).path(),
                                                      remoteCopy, QString(), QFileInfo(local[i]).path(), local[i]);
      if (!runLocalCommand(line, QFileInfo(local[i]).path(), true, capture ? &output : nullptr))
        break;
    }
    QDir(tempDir).removeRecursively();
    if (!output.isEmpty())
      showCommandOutput(command.Name, output);
  };
  return h;
}

// DoFullSynchronizeDirectories z fsoLocalLocal: dwa katalogi lokalne, porównanie (bez sumy kontrolnej
// i znaczników czasu), lista kontrolna, potem kopiowanie/usuwanie na dysku
void MainWindow::synchronizeLocalLocal()
{
  QStringList selected = FLocal->explicitlySelectedNames() + FRemote->explicitlySelectedNames();
  selected.removeDuplicates();
  FullSynchronizeDialog dlg(FLocal->model()->path(), FRemote->model()->path(), !selected.isEmpty(), this, false);
  dlg.setLocalLocal();
  if (dlg.exec() != QDialog::Accepted)
    return;
  SyncParams params = dlg.params();
  if (dlg.findChild<QCheckBox *>("SynchronizeSelectedOnlyCheck")->isChecked())
    params.Selected = selected;
  const QString left = dlg.localDirectory();
  const QString right = QDir::cleanPath(dlg.remoteDirectory());
  QVector<SyncItem> items;
  QString error;
  {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = collectSynchronization(params, left, right, &listLocalDirectory, &listLocalDirectory,
                                           [] { return false; }, items, error);
    QApplication::restoreOverrideCursor();
    if (!ok)
    {
      MessageDlg::operationError(this, error);
      return;
    }
  }
  bool any = false;
  for (const SyncItem & it : std::as_const(items))
    any |= it.Checked;
  if (items.isEmpty() || (!params.PreviewChanges && !any))
  {
    MessageDlg::information(this, tr("No differences found."));
    return;
  }
  if (params.PreviewChanges)
  {
    SynchronizeChecklistDialog checklist(items, params, left, right, this);
    checklist.setLocalLocal();
    checklist.setHandlers(checklistHandlers(true));
    if (checklist.exec() != QDialog::Accepted)
      return;
    items = checklist.items();
  }
  // Wykonanie: "wysłanie" = lewy -> prawy, "pobranie" = prawy -> lewy (z czasem modyfikacji źródła)
  QVector<SyncItem> todo;
  for (const SyncItem & it : std::as_const(items))
    if (it.Checked)
      todo << it;
  QProgressDialog progress(tr("Synchronizing"), tr("Cancel"), 0, int(todo.size()), this);
  progress.setWindowTitle(tr("Synchronize"));
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(300);
  std::function<bool(const QString &, const QString &)> copy = [&](const QString & src, const QString & dst) -> bool {
    const QFileInfo fi(src);
    if (fi.isDir() && !fi.isSymLink())
    {
      if (!QDir().mkpath(dst))
        return false;
      for (const QFileInfo & c : QDir(src).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
        if (!copy(c.filePath(), QDir(dst).filePath(c.fileName())))
          return false;
      return true;
    }
    if (QFileInfo::exists(dst) || QFileInfo(dst).isSymLink())
      QFile::remove(dst);
    if (!QFile::copy(src, dst))
      return false;
    QFile f(dst);
    if (f.open(QIODevice::ReadWrite))
      f.setFileTime(fi.lastModified(), QFileDevice::FileModificationTime);
    return true;
  };
  QString failed;
  int n = 0;
  for (const SyncItem & it : std::as_const(todo))
  {
    if (progress.wasCanceled())
      break;
    progress.setLabelText(it.Name);
    progress.setValue(n++);
    bool ok = true;
    switch (it.Act)
    {
      case SyncItem::UploadNew: case SyncItem::UploadUpdate:
        ok = copy(it.localPath(), it.remotePath()); break;
      case SyncItem::DownloadNew: case SyncItem::DownloadUpdate:
        ok = copy(it.remotePath(), it.localPath()); break;
      case SyncItem::DeleteRemote: case SyncItem::DeleteLocal:
      {
        const QString p = it.Act == SyncItem::DeleteRemote ? it.remotePath() : it.localPath();
        ok = QFileInfo(p).isDir() && !QFileInfo(p).isSymLink() ? QDir(p).removeRecursively() : QFile::remove(p);
        break;
      }
      default: break;
    }
    if (!ok && failed.isEmpty())
    {
      const bool toRight = it.isUpload();
      failed = it.isUpload() || it.isDownload()
                 ? tr("Error copying file '%1' to '%2'.").arg(toRight ? it.localPath() : it.remotePath(),
                                                             toRight ? it.remotePath() : it.localPath())
                 : tr("Error deleting file '%1'.").arg(it.Act == SyncItem::DeleteRemote ? it.remotePath() : it.localPath());
    }
  }
  progress.setValue(int(todo.size()));
  FLocal->refresh();
  FRemote->refresh();
  if (!failed.isEmpty())
    MessageDlg::operationError(this, failed);
  else if (config().SynchronizeSummary)
    MessageDlg::information(this, MessageDlg::mainInstruction(tr("Synchronization was completed.")));
}

void MainWindow::keepUpToDate()
{
  if (!FSftp || !FQueue)   // SynchronizeAction: HasTerminal (wyłączona przy dwóch panelach lokalnych)
    return;
  auto * dlg = new KeepUpToDateDialog(FSftp, FQueue, FLocal->model()->path(), FRemote->model()->path(),
                                      FLocal->explicitlySelectedNames(), this);
  connect(dlg, &KeepUpToDateDialog::remoteChanged, FRemote, &FilePanel::refresh);
  dlg->open();
}
