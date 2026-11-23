// SPDX-License-Identifier: GPL-3.0-or-later
#include "filepanel.h"
#include "uidef.h"
#include "winlook.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QToolBar>
#include <QTreeView>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
PathLabel::PathLabel(QWidget * parent) : QWidget(parent)
{
  setFixedHeight(21);
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void PathLabel::paintEvent(QPaintEvent *)
{
  QPainter p(this);
  p.fillRect(rect(), FActive ? WinLook::ActiveCaption : WinLook::InactiveCaption);
  p.setPen(Qt::black);
  const QRect r = rect().adjusted(5, 0, -5, 0);
  // TPathLabel skraca ścieżkę od środka, gdy się nie mieści
  p.drawText(r, Qt::AlignVCenter | Qt::AlignLeft,
             fontMetrics().elidedText(FPath, Qt::ElideMiddle, r.width()));
}

// ---------------------------------------------------------------------------
FilePanel::FilePanel(Side side, UiDef * ui, const QString & startPath, QWidget * parent)
  : QMainWindow(parent), FSide(side), FUi(ui)
{
  // QMainWindow zawsze dokłada Qt::Window – panel ma być zwykłym widgetem w splitterze
  setWindowFlags(Qt::Widget);
  setObjectName(side == Local ? "LocalPanel" : "RemotePanel");
  setContextMenuPolicy(Qt::NoContextMenu);
  FModel = new DirModel(side == Local ? DirModel::LocalStyle : DirModel::RemoteStyle, this);

  // LocalTopDock / RemoteTopDock – paski w rzędach wg ToolbarsLayout
  int row = -1;
  for (const auto & v : ui->dock(prefix() + "TopDock"))
  {
    const QJsonObject def = v.toObject();
    if (row != -1 && def.value("row").toInt() != row)
      addToolBarBreak(Qt::TopToolBarArea);
    row = def.value("row").toInt();
    QToolBar * tb = ui->makeToolBar(def, this, [this](const QJsonObject & item, QWidget * p) {
      return makeCombo(item, p);
    });
    tb->setMovable(true);
    tb->setFloatable(false);
    tb->setAllowedAreas(Qt::TopToolBarArea | Qt::BottomToolBarArea);
    addToolBar(Qt::TopToolBarArea, tb);
    if (row == 0)
      FFirstRow.append(tb);
    if (def.value("stretch").toBool())
      FStretchBar = tb;
  }

  auto * central = new QWidget(this);
  auto * v = new QVBoxLayout(central);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);

  FPathLabel = new PathLabel(central);
  v->addWidget(FPathLabel);
  connect(FPathLabel, &PathLabel::clicked, this, [this] { FView->setFocus(); });

  FView = new QTreeView(central);
  FView->setModel(FModel);
  FView->setRootIsDecorated(false);
  FView->setUniformRowHeights(true);
  FView->setItemsExpandable(false);
  FView->setSortingEnabled(true);
  FView->sortByColumn(0, Qt::AscendingOrder);
  FView->setSelectionMode(QAbstractItemView::ExtendedSelection);
  FView->setSelectionBehavior(QAbstractItemView::SelectRows);
  FView->setEditTriggers(QAbstractItemView::NoEditTriggers);
  FView->setAllColumnsShowFocus(true);
  FView->setIconSize(QSize(16, 16));
  FView->setFrameShape(QFrame::NoFrame);
  FView->header()->setStretchLastSection(false);
  FView->header()->setSectionsMovable(true);
  FView->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  FView->setStyleSheet(
    "QTreeView { selection-background-color: #cce8ff; selection-color: black; }"
    "QTreeView::item { height: 19px; }"
    "QTreeView::item:selected:!active { background: #d9d9d9; }"
    "QHeaderView::section { background: white; border: none; border-right: 1px solid #e5e5e5;"
    "  padding: 2px 5px; height: 21px; }"
    "QHeaderView::section:hover { background: #d9ebf9; }");
  FView->installEventFilter(this);
  v->addWidget(FView, 1);
  connect(FView, &QTreeView::activated, this, [this] { openCurrent(); });
  connect(FView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &FilePanel::updateStatus);

  // LocalStatusBar / RemoteStatusBar: wybór | ukryte | filtr
  auto * status = new QWidget(central);
  status->setFixedHeight(19);
  auto * h = new QHBoxLayout(status);
  h->setContentsMargins(4, 0, 4, 0);
  h->setSpacing(8);
  FStatusSelection = new QLabel(status);
  FStatusHidden = new QLabel(status);
  FStatusHidden->setToolTip(tr("Click to show hidden files"));
  FStatusHidden->setCursor(Qt::PointingHandCursor);
  FStatusHidden->installEventFilter(this);
  FStatusFilter = new QLabel(status);
  h->addWidget(FStatusSelection, 1);
  h->addWidget(FStatusHidden);
  h->addWidget(FStatusFilter);
  v->addWidget(status);

  setCentralWidget(central);
  connectActions();
  navigate(startPath, false);
  applyColumnWidths();
}

void FilePanel::applyColumnWidths()
{
  const auto cols = FModel->columns();
  for (int i = 0; i < cols.size(); ++i)
    FView->header()->resizeSection(i, DirModel::defaultWidth(
      FSide == Local ? DirModel::LocalStyle : DirModel::RemoteStyle, cols[i]));
}

QWidget * FilePanel::makeCombo(const QJsonObject & item, QWidget * parent)
{
  const QString name = item.value("name").toString();
  if (!name.endsWith("PathComboBox"))
    return nullptr;
  FPathCombo = new QComboBox(parent);
  FPathCombo->setEditable(FSide == Remote);
  FPathCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  FPathCombo->setMinimumContentsLength(6);
  FPathCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  FPathCombo->setMinimumWidth(90);
  FPathCombo->setMaxVisibleItems(20);
  connect(FPathCombo, &QComboBox::activated, this, [this](int i) {
    navigate(FPathCombo->itemData(i).toString());
  });
  if (FPathCombo->lineEdit())
    connect(FPathCombo->lineEdit(), &QLineEdit::returnPressed, this, [this] {
      navigate(FPathCombo->currentText());
    });
  return FPathCombo;
}

void FilePanel::navigate(const QString & path, bool addToHistory)
{
  const QString old = FModel->path();
  if (!FModel->setPath(path))
    return;
  if (addToHistory && !old.isEmpty() && old != FModel->path())
  {
    FBack.prepend(old);
    FForward.clear();
  }
  FPathLabel->setPath(FModel->path());

  if (FPathCombo)
  {
    // Lista jak w WinSCP: ścieżka i jej przodkowie (lokalnie – ze "dyskami" /, ~)
    const QSignalBlocker b(FPathCombo);
    FPathCombo->clear();
    QString p = FModel->path();
    QStringList chain;
    while (true)
    {
      chain.prepend(p);
      if (p == "/" || p.isEmpty())
        break;
      p = QFileInfo(p).path();
    }
    const QIcon folder = QIcon::fromTheme("folder");
    for (int i = 0; i < chain.size(); ++i)
    {
      FPathCombo->addItem(i == 0 ? QIcon::fromTheme("drive-harddisk", folder) : folder, chain[i], chain[i]);
    }
    FPathCombo->setCurrentIndex(FPathCombo->count() - 1);
    if (FPathCombo->isEditable())
      FPathCombo->setEditText(FModel->path());
  }

  if (FModel->rowCount() > 0)
    FView->setCurrentIndex(FModel->index(0, 0));
  FView->clearSelection();

  if (auto * a = FUi->action(prefix() + "BackAction")) a->setEnabled(!FBack.isEmpty());
  if (auto * a = FUi->action(prefix() + "ForwardAction")) a->setEnabled(!FForward.isEmpty());
  updateStatus();
}

void FilePanel::openCurrent()
{
  const QModelIndex i = FView->currentIndex();
  if (!i.isValid())
    return;
  const DirEntry & e = FModel->entry(i.row());
  if (e.IsDir)
  {
    const QString prev = QFileInfo(FModel->path()).fileName();
    navigate(QDir(FModel->path()).absoluteFilePath(e.Name));
    if (e.IsParent)  // jak WinSCP: po wyjściu w górę zaznacz katalog, z którego wyszliśmy
      for (int r = 0; r < FModel->rowCount(); ++r)
        if (FModel->entry(r).Name == prev)
          FView->setCurrentIndex(FModel->index(r, 0));
  }
}

void FilePanel::connectActions()
{
  auto on = [this](const QString & name, auto fn) {
    if (QAction * a = FUi->action(prefix() + name))
    {
      a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
      addAction(a);  // skróty Local*/Remote* działają tylko w swoim panelu
      connect(a, &QAction::triggered, this, fn);
    }
  };
  on("BackAction", [this] {
    if (FBack.isEmpty()) return;
    FForward.prepend(FModel->path());
    navigate(FBack.takeFirst(), false);
  });
  on("ForwardAction", [this] {
    if (FForward.isEmpty()) return;
    FBack.prepend(FModel->path());
    navigate(FForward.takeFirst(), false);
  });
  on("ParentDirAction", [this] {
    QDir d(FModel->path());
    if (d.cdUp()) navigate(d.absolutePath());
  });
  on("RootDirAction", [this] { navigate("/"); });
  on("HomeDirAction", [this] { navigate(QDir::homePath()); });
  on("RefreshAction", [this] { FModel->refresh(); updateStatus(); });
  on("SelectAllAction2", [this] { FView->selectAll(); });

  // Pozostałe akcje tego panelu też rejestrujemy jako lokalne dla panelu
  for (auto it = FUi->actions().begin(); it != FUi->actions().end(); ++it)
    if (it.key().startsWith(prefix()) && !actions().contains(it.value()))
    {
      it.value()->setShortcutContext(Qt::WidgetWithChildrenShortcut);
      addAction(it.value());
    }
}

void FilePanel::updateStatus()
{
  qint64 total = 0, selected = 0;
  int files = 0, selFiles = 0;
  for (int r = 0; r < FModel->rowCount(); ++r)
  {
    const DirEntry & e = FModel->entry(r);
    if (e.IsParent) continue;
    ++files;
    total += e.Size;
  }
  for (const QModelIndex & i : FView->selectionModel()->selectedRows())
  {
    const DirEntry & e = FModel->entry(i.row());
    if (e.IsParent) continue;
    ++selFiles;
    selected += e.Size;
  }
  const QLocale l;
  // FILE_INFO_FORMAT "%s of %s in %s of %s"
  FStatusSelection->setText(tr("%1 of %2 in %3 of %4")
    .arg(DirModel::formatBytes(selected), DirModel::formatBytes(total), l.toString(selFiles), l.toString(files)));
  // FILE_INFO_HIDDEN2 "%s hidden"
  FStatusHidden->setText(FModel->hiddenCount() > 0 ? tr("%1 hidden").arg(l.toString(FModel->hiddenCount())) : QString());
  FStatusHidden->setVisible(FModel->hiddenCount() > 0);
}

// TTBXToolbar.Stretch = True: pasek ścieżki zajmuje wolne miejsce w swoim rzędzie
void FilePanel::resizeEvent(QResizeEvent * e)
{
  QMainWindow::resizeEvent(e);
  if (!FStretchBar || !FPathCombo)
    return;
  int others = 0;
  for (QToolBar * tb : std::as_const(FFirstRow))
    if (tb != FStretchBar && tb->isVisible())
      others += tb->sizeHint().width();
  const int barWithoutCombo = FStretchBar->sizeHint().width() - FPathCombo->width();
  const int w = width() - others - barWithoutCombo - 4;
  FPathCombo->setFixedWidth(qMax(90, w));
}

void FilePanel::setActive(bool active)
{
  FActive = active;
  FPathLabel->setActive(active);
}

bool FilePanel::eventFilter(QObject * o, QEvent * e)
{
  if (o == FView && e->type() == QEvent::FocusIn)
    emit activated(this);
  if (o == FView && e->type() == QEvent::KeyPress)
  {
    auto * k = static_cast<QKeyEvent *>(e);
    if (k->key() == Qt::Key_Backspace)
    {
      if (auto * a = FUi->action(prefix() + "ParentDirAction")) a->trigger();
      return true;
    }
  }
  if (o == FStatusHidden && e->type() == QEvent::MouseButtonPress)
  {
    FModel->setShowHidden(true);
    updateStatus();
  }
  return QMainWindow::eventFilter(o, e);
}
