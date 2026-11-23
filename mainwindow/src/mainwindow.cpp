// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "filepanel.h"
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
  FTabs->addTab(QIcon::fromTheme("network-server"), "localhost (demo)");
  FTabs->addTab(QIcon::fromTheme("tab-new"), tr("New Tab"));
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
  FLocal = new FilePanel(FilePanel::Local, ui, QDir::homePath(), FSplitter);
  FRemote = new FilePanel(FilePanel::Remote, ui, QDir::homePath(), FSplitter);
  FSplitter->addWidget(FLocal);
  FSplitter->addWidget(FRemote);
  FSplitter->setStretchFactor(0, 1);
  FSplitter->setStretchFactor(1, 1);
  FSplitter->setSizes({449, 449});
  v->addWidget(FSplitter, 1);
  connect(FLocal, &FilePanel::activated, this, &MainWindow::setActivePanel);
  connect(FRemote, &FilePanel::activated, this, &MainWindow::setActivePanel);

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
  addPanel("Demo", 70, tr("Protocol"));
  auto * lock = addPanel(QString(), 35, tr("Encryption"));
  lock->setPixmap(QIcon::fromTheme("dialog-password").pixmap(16, 16));
  addPanel("0:00:00", 80, tr("Session time"));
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
  const QString dir = QFileInfo(FActive->model()->path()).fileName();
  setWindowTitle(QString("%1 - localhost (demo) - %2").arg(dir.isEmpty() ? "/" : dir, AppName));
}
