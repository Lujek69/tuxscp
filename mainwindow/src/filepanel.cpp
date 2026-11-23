// SPDX-License-Identifier: GPL-3.0-or-later
#include "filepanel.h"
#include "filesystem.h"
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
#include <QMessageBox>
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
FilePanel::FilePanel(Side side, UiDef * ui, QWidget * parent)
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

void FilePanel::setFileSystem(FileSystem * fs, const QString & startPath)
{
  if (FFs)
    disconnect(FFs, nullptr, this, nullptr);
  FFs = fs;
  FBack.clear();
  FForward.clear();
  FModel->clear();
  FPending = {};
  if (!fs)
    return;
  connect(fs, &FileSystem::listed, this, &FilePanel::onListed);
  connect(fs, &FileSystem::failed, this, &FilePanel::onFailed);
  navigate(startPath.isEmpty() ? fs->homeDirectory() : startPath, false);
}

void FilePanel::navigate(const QString & path, bool addToHistory, const QString & focusName)
{
  if (!FFs || path.isEmpty())
    return;
  FPending.Path = path;
  FPending.AddToHistory = addToHistory;
  FPending.FocusName = focusName;
  FPending.Active = true;
  setCursor(Qt::BusyCursor);
  FFs->list(path);
}

void FilePanel::onListed(const QString & path, const QVector<DirEntry> & entries)
{
  if (!FPending.Active || path != FPending.Path)
    return;  // spóźniona odpowiedź na wcześniejsze żądanie
  const Pending req = FPending;
  FPending = {};
  unsetCursor();

  const QString old = FModel->path();
  FModel->setListing(path, entries);
  if (req.AddToHistory && !old.isEmpty() && old != path)
  {
    FBack.prepend(old);
    FForward.clear();
  }
  FPathLabel->setPath(path);
  updatePathCombo();

  const int row = req.FocusName.isEmpty() ? -1 : FModel->rowOf(req.FocusName);
  if (FModel->rowCount() > 0)
    FView->setCurrentIndex(FModel->index(qMax(0, row), 0));
  FView->clearSelection();

  if (auto * a = FUi->action(prefix() + "BackAction")) a->setEnabled(!FBack.isEmpty());
  if (auto * a = FUi->action(prefix() + "ForwardAction")) a->setEnabled(!FForward.isEmpty());
  updateStatus();
  emit pathChanged(this);
}

void FilePanel::onFailed(const QString & path, const QString & message)
{
  if (!FPending.Active || path != FPending.Path)
    return;
  FPending = {};
  unsetCursor();
  QMessageBox::critical(this, tr("Error"), message);
  // Pierwszy listing się nie udał – spróbuj katalogu domowego (jak WinSCP przy złym RemoteDirectory)
  if (FModel->path().isEmpty() && FFs && path != FFs->homeDirectory())
    navigate(FFs->homeDirectory(), false);
}

void FilePanel::refresh()
{
  const QModelIndex i = FView->currentIndex();
  navigate(FModel->path(), false, i.isValid() ? FModel->entry(i.row()).Name : QString());
}

QStringList FilePanel::selectedNames() const
{
  QStringList out;
  const auto rows = FView->selectionModel()->selectedRows();
  for (const QModelIndex & i : rows)
    if (!FModel->entry(i.row()).IsParent)
      out << FModel->entry(i.row()).Name;
  if (out.isEmpty() && FView->currentIndex().isValid())
  {
    const DirEntry & e = FModel->entry(FView->currentIndex().row());
    if (!e.IsParent)
      out << e.Name;
  }
  return out;
}

void FilePanel::updatePathCombo()
{
  if (!FPathCombo)
    return;
  // Lista jak w WinSCP: ścieżka i jej przodkowie
  const QSignalBlocker b(FPathCombo);
  FPathCombo->clear();
  QString p = FModel->path();
  QStringList chain;
  while (true)
  {
    chain.prepend(p);
    if (p == "/" || p.isEmpty())
      break;
    p = FileSystem::parentOf(p);
  }
  const QIcon folder = QIcon::fromTheme("folder");
  const QIcon root = QIcon::fromTheme(FFs && FFs->isLocal() ? "drive-harddisk" : "folder-remote", folder);
  for (int i = 0; i < chain.size(); ++i)
    FPathCombo->addItem(i == 0 ? root : folder, chain[i], chain[i]);
  FPathCombo->setCurrentIndex(FPathCombo->count() - 1);
  if (FPathCombo->isEditable())
    FPathCombo->setEditText(FModel->path());
}

void FilePanel::openCurrent()
{
  const QModelIndex i = FView->currentIndex();
  if (!i.isValid())
    return;
  const DirEntry & e = FModel->entry(i.row());
  if (!e.IsDir)
    return;
  if (e.IsParent)  // jak WinSCP: po wyjściu w górę zaznacz katalog, z którego wyszliśmy
  {
    const QString cur = FModel->path();
    navigate(FileSystem::parentOf(cur), true, cur.mid(cur.lastIndexOf('/') + 1));
  }
  else
    navigate(FileSystem::join(FModel->path(), e.Name));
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
    const QString cur = FModel->path();
    if (cur != "/" && !cur.isEmpty())
      navigate(FileSystem::parentOf(cur), true, cur.mid(cur.lastIndexOf('/') + 1));
  });
  on("RootDirAction", [this] { navigate("/"); });
  on("HomeDirAction", [this] { if (FFs) navigate(FFs->homeDirectory()); });
  on("RefreshAction", [this] { refresh(); });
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
