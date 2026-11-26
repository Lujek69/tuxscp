// SPDX-License-Identifier: GPL-3.0-or-later
#include "filepanel.h"
#include "dirtree.h"
#include "msgdlg.h"
#include "filemasks.h"
#include <QApplication>
#include "filesystem.h"
#include "opdialogs.h"
#include "config.h"
#include "dfmform.h"
#include "uidef.h"
#include "winlook.h"

#include <QAction>
#include <QComboBox>
#include <QMenu>
#include <QDialog>
#include <QPushButton>
#include <QCheckBox>
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QCoreApplication>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QToolBar>
#include <QTimer>
#include <QSet>
#include <QMouseEvent>
#include <QListView>
#include <QStackedWidget>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
PathLabel::PathLabel(QWidget * parent) : QWidget(parent)
{
  setFixedHeight(21);
  setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

// TCustomPathLabel: ścieżka, która się nie mieści, jest skracana jak MinimizeName – katalog
// główny, "..." w miejscu środkowych katalogów i jak najwięcej końcowych; gdy i to za długie,
// "..." i obcięta ostatnia nazwa
QList<PathLabel::Token> PathLabel::layoutPath(const QString & path, int width) const
{
  const QFontMetrics fm = fontMetrics();
  QList<Token> all;
  if (path.startsWith('/'))
    all.append({QStringLiteral("/"), QStringLiteral("/")});
  QString acc;
  const QStringList parts = path.split('/', Qt::SkipEmptyParts);
  for (int i = 0; i < parts.size(); ++i)
  {
    acc += "/" + parts[i];
    const bool trailing = i + 1 < parts.size() || path.endsWith('/');
    all.append({parts[i] + (trailing ? "/" : ""), acc});
  }
  if (!path.startsWith('/') && !all.isEmpty())   // ścieżka bez "/" na początku (np. S3 bez kubełka)
    for (Token & t : all)
      t.Target = t.Target.mid(1);
  auto total = [&fm](const QList<Token> & l) {
    int w = 0;
    for (const Token & t : l) w += fm.horizontalAdvance(t.Text);
    return w;
  };
  QList<Token> out = all;
  if (total(out) > width && all.size() > 2)
  {
    // "/" + ".../" + ostatnie katalogi; "..." prowadzi do ostatniego ukrytego katalogu
    const int root = all.first().Text == "/" ? 1 : 0;
    for (int keep = int(all.size()) - root - 1; keep >= 1; --keep)
    {
      const int hidden = int(all.size()) - keep;
      out = all.mid(0, root);
      out.append({QStringLiteral(".../"), all[hidden - 1].Target});
      out.append(all.mid(hidden));
      if (total(out) <= width)
        break;
      if (keep == 1)
      {
        // Nawet ostatnia nazwa się nie mieści: ".../" i nazwa obcięta z prawej
        out = {Token{QStringLiteral(".../"), all[all.size() - 2].Target}};
        Token last = all.last();
        last.Text = fm.elidedText(last.Text, Qt::ElideRight, qMax(0, width - fm.horizontalAdvance(".../")));
        out.append(last);
      }
    }
  }
  int x = 0;
  for (Token & t : out)
  {
    t.X = x;
    t.Width = fm.horizontalAdvance(t.Text);
    x += t.Width;
  }
  return out;
}

int PathLabel::hotToken() const
{
  const int x = FMouseX - 5;
  if (!FHover || x < 0)
    return -1;
  for (int i = 0; i < FTokens.size(); ++i)
    if (x >= FTokens[i].X && x < FTokens[i].X + FTokens[i].Width)
      return i;
  return -1;
}

void PathLabel::paintEvent(QPaintEvent *)
{
  QPainter p(this);
  const WinLook::Colors & c = WinLook::colors();
  p.fillRect(rect(), FActive ? c.ActiveCaption : c.InactiveCaption);
  const QRect r = rect().adjusted(5, 0, -5, 0);
  // CalculateAutoHotTrackColor: tekst jaśniejszy (na ciemnym) albo ciemniejszy o co najmniej 80
  const QColor hotColor = c.CaptionText.lightness() > 128 ? QColor(0xaf, 0xaf, 0xaf) : QColor(0x50, 0x50, 0x50);
  // Maska dopisana do ścieżki ("*.*" tylko pod kursorem myszy, bez filtra),
  // na maskę przypada najwyżej 1/3 szerokości
  const QString mask = !FMask.isEmpty() ? FMask : (FHover && !FPath.isEmpty() ? QStringLiteral("*.*") : QString());
  QString path = FPath;
  if (!mask.isEmpty() && !path.endsWith('/'))
    path += '/';
  const QFontMetrics fm = fontMetrics();
  const int maskWidth = mask.isEmpty() ? 0 : fm.horizontalAdvance(mask);
  const int pathWidth = maskWidth > r.width() / 3 ? r.width() - r.width() / 3 : r.width() - maskWidth;
  FTokens = layoutPath(path, pathWidth);
  // Fragmenty do katalogu pod kursorem w kolorze śledzenia (HotTrack), reszta zwykłym
  const int hot = hotToken();
  int end = 0;
  for (int i = 0; i < FTokens.size(); ++i)
  {
    const Token & t = FTokens[i];
    p.setPen(i <= hot ? hotColor : c.CaptionText);
    p.drawText(QRect(r.left() + t.X, 0, t.Width + 1, height()), Qt::AlignVCenter | Qt::AlignLeft, t.Text);
    end = t.X + t.Width;
  }
  setToolTip(FTokens.size() && (FTokens.first().Text == ".../" || FTokens.size() > 1 && FTokens[1].Text == ".../")
               ? FPath + FMask : QString());
  FMaskRect = QRect();
  if (!mask.isEmpty())
  {
    const int x = r.left() + end;
    FMaskRect = QRect(x, 0, qMin(maskWidth, r.right() - x), height());
    // Maska wirtualna i maska pod kursorem w kolorze śledzenia
    p.setPen(FMask.isEmpty() || FMaskRect.contains(FMouseX, height() / 2) ? hotColor : c.CaptionText);
    p.drawText(FMaskRect, Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(mask, Qt::ElideRight, FMaskRect.width()));
  }
}

void PathLabel::mouseMoveEvent(QMouseEvent * e)
{
  const int x = int(e->position().x());
  if (x != FMouseX)
  {
    FMouseX = x;
    update();
  }
}

// TCustomPathLabel.Click: kliknięcie katalogu w ścieżce przechodzi do niego, kliknięcie maski –
// filtr; w obu przypadkach (i poza tekstem) fokus wraca na listę
void PathLabel::mousePressEvent(QMouseEvent * e)
{
  FMouseX = int(e->position().x());
  if (e->button() != Qt::LeftButton)
    return;
  const int hot = hotToken();
  emit clicked();
  if (FMaskRect.contains(e->position().toPoint()))
    emit maskClicked();
  else if (hot >= 0)
    emit pathClicked(FTokens[hot].Target);
}

// ---------------------------------------------------------------------------
// Dane przeciągania. Format wewnętrzny: {"pid", "side", "dir", "names"}.
// Panel lokalny daje też text/uri-list (pliki istnieją na dysku). Panel zdalny daje
// text/uri-list leniwie: dopiero gdy inny program poprosi o dane (po upuszczeniu),
// pliki są pobierane do katalogu tymczasowego – jak WinSCP bez rozszerzenia powłoki.
const char * FilePanel::MimeType = "application/x-tuxscp-files";

class RemoteDragMimeData : public QMimeData
{
public:
  RemoteDragMimeData(QStringList paths, std::function<QList<QUrl>(const QStringList &)> downloader)
    : FPaths(std::move(paths)), FDownloader(std::move(downloader)) {}

  QStringList formats() const override
  {
    QStringList f = QMimeData::formats();
    if (FDownloader)
      f << "text/uri-list";
    return f;
  }

protected:
  QVariant retrieveData(const QString & type, QMetaType t) const override
  {
    if (type == "text/uri-list" && FDownloader)
    {
      if (!FDone)
      {
        FDone = true;
        FUrls = FDownloader(FPaths);
      }
      // Odbiorca prosi albo o listę URL-i (QMimeData::urls), albo o surowy tekst (inne programy)
      if (t.id() == QMetaType::QVariantList || t.id() == QMetaType::QUrl)
      {
        QVariantList list;
        for (const QUrl & u : std::as_const(FUrls))
          list << QVariant(u);
        return list;
      }
      QByteArray list;
      for (const QUrl & u : std::as_const(FUrls))
        list += u.toEncoded() + "\r\n";
      return list;
    }
    return QMimeData::retrieveData(type, t);
  }

private:
  QStringList FPaths;
  std::function<QList<QUrl>(const QStringList &)> FDownloader;
  mutable bool FDone = false;
  mutable QList<QUrl> FUrls;
};

// ---------------------------------------------------------------------------
// Edycja nazwy w miejscu: jak w WinSCP/Eksploratorze zaznacza nazwę bez rozszerzenia
// Zaznaczanie w stylu Nortona/Explorera (ScpCommander.NortonLikeMode): przy "klawiatura" i "zawsze"
// strzałki przesuwają tylko kursor (zaznacza Insert, Shift+strzałki), przy "zawsze" także kliknięcie
// myszą bez Ctrl/Shift nie zmienia zaznaczenia
template<class Base>
class NortonView : public Base
{
public:
  using Base::Base;

protected:
  QItemSelectionModel::SelectionFlags selectionCommand(const QModelIndex & index, const QEvent * event) const override
  {
    const int mode = config().NortonLikeMode;   // 0 Explorer, 1 klawiatura, 2 zawsze
    if (event && mode >= 1 && event->type() == QEvent::KeyPress)
    {
      const auto * k = static_cast<const QKeyEvent *>(event);
      static const QSet<int> nav = {Qt::Key_Up, Qt::Key_Down, Qt::Key_Left, Qt::Key_Right, Qt::Key_PageUp,
                                    Qt::Key_PageDown, Qt::Key_Home, Qt::Key_End};
      if (nav.contains(k->key()) && !(k->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)))
        return QItemSelectionModel::NoUpdate;
    }
    if (event && mode == 2 &&
        (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove ||
         event->type() == QEvent::MouseButtonRelease))
    {
      const auto * m = static_cast<const QMouseEvent *>(event);
      if (!(m->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)))
        return QItemSelectionModel::NoUpdate;
    }
    return Base::selectionCommand(index, event);
  }
};

class RenameDelegate : public QStyledItemDelegate
{
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  // FullRowSelect = false (domyślnie w WinSCP): zaznaczenie podświetla tylko kolumnę nazwy
  void paint(QPainter * painter, const QStyleOptionViewItem & option, const QModelIndex & index) const override
  {
    QStyleOptionViewItem opt(option);
    if (!config().FullRowSelect && index.column() > 0)
      opt.state &= ~QStyle::State_Selected;
    QStyledItemDelegate::paint(painter, opt, index);
  }
  void setEditorData(QWidget * editor, const QModelIndex & index) const override
  {
    QStyledItemDelegate::setEditorData(editor, index);
    if (auto * e = qobject_cast<QLineEdit *>(editor))
    {
      // Qt zaznacza cały tekst po otwarciu edytora – ustaw zaznaczenie po nim
      QTimer::singleShot(0, e, [e] {
        const QString n = e->text();
        const int dot = config().RenameWholeName ? -1 : int(n.lastIndexOf('.'));   // RenameWholeName
        e->setSelection(0, dot > 0 ? dot : int(n.size()));
      });
    }
  }
};

// Widoki ikon/listy: pozycja nie szersza niż siatka (długie nazwy skracane wielokropkiem)
class IconViewDelegate : public RenameDelegate
{
public:
  using RenameDelegate::RenameDelegate;
  int MaxWidth = 0;
  QSize sizeHint(const QStyleOptionViewItem & option, const QModelIndex & index) const override
  {
    QSize s = RenameDelegate::sizeHint(option, index);
    if (MaxWidth > 0 && s.width() > MaxWidth)
      s.setWidth(MaxWidth);
    return s;
  }
};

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
  for (const auto & v : ui->commanderDock(prefix() + "TopDock"))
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
  connect(FPathLabel, &PathLabel::maskClicked, this, [this] { emit filterRequested(this); });
  connect(FPathLabel, &PathLabel::pathClicked, this, [this](const QString & path) {
    if (path != FModel->path())
      navigate(path);
  });
  FPathLabel->setMouseTracking(true);

  FView = new NortonView<QTreeView>(central);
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
  FView->setProperty("filelist", true);   // kolory zaznaczenia i nagłówka: arkusz WinLook (motyw jasny/ciemny)
  FView->installEventFilter(this);
  FView->setItemDelegate(new RenameDelegate(FView));
  FView->setDragEnabled(true);
  FView->setAcceptDrops(true);
  FView->setDragDropMode(QAbstractItemView::DragDrop);
  FView->setDefaultDropAction(Qt::CopyAction);   // jak WinSCP: przeciąganie = kopiowanie, Shift = przeniesienie
  FView->viewport()->installEventFilter(this);
  FModel->setMimeFactory([this](const QStringList & names) { return createMimeData(names); });
  connect(FModel, &DirModel::renameRequested, this, [this](const QString & from, const QString & to) {
    if (FFs)
      runOperation(FFs->rename(FileSystem::join(FModel->path(), from), FileSystem::join(FModel->path(), to)), to);
  });
  // LocalDriveView/RemoteDriveView nad listą (Commander) albo po lewej (Explorer), PanelSplitter między nimi
  FTreeSplitter = new QSplitter(Qt::Vertical, central);
  FTreeSplitter->setObjectName(prefix() + "PanelSplitter");
  FTreeSplitter->setChildrenCollapsible(false);
  FTreeSplitter->setHandleWidth(3);
  FTree = new DirTree(FTreeSplitter);
  FTree->setObjectName(prefix() + "DriveView");
  FTree->hide();
  FTreeSplitter->addWidget(FTree);
  // Widoki listy (TDirViewStyle): Szczegóły – FView; Ikony, Małe ikony, Lista, Miniatury – FIconView na tym
  // samym modelu i modelu zaznaczenia (zaznaczenie, bieżący plik i sortowanie są wspólne)
  FViewStack = new QStackedWidget(FTreeSplitter);
  FViewStack->addWidget(FView);
  FIconView = new NortonView<QListView>(FViewStack);
  FIconView->setObjectName(prefix() + "DirViewIcons");
  FIconView->setModel(FModel);
  FIconView->setSelectionModel(FView->selectionModel());
  FIconView->setSelectionMode(QAbstractItemView::ExtendedSelection);
  FIconView->setEditTriggers(QAbstractItemView::NoEditTriggers);
  FIconView->setFrameShape(QFrame::NoFrame);
  FIconView->setProperty("filelist", true);
  FIconView->setItemDelegate(new IconViewDelegate(FIconView));
  FIconView->setMovement(QListView::Static);
  FIconView->setResizeMode(QListView::Adjust);
  FIconView->setTextElideMode(Qt::ElideMiddle);
  for (QAbstractItemView * v : {static_cast<QAbstractItemView *>(FView), static_cast<QAbstractItemView *>(FIconView)})
  {
    v->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(v, &QWidget::customContextMenuRequested, this, [this, v](const QPoint & pos) {
      // Z klawiatury (Menu, Shift+F10) – bieżący plik; myszą – plik pod kursorem
      QModelIndex i = v->indexAt(pos);
      const bool mouse = v->viewport()->rect().contains(pos) && QGuiApplication::mouseButtons() != Qt::NoButton;
      if (!mouse && !i.isValid())
        i = v->currentIndex();
      const bool onFile = i.isValid() && !FModel->entry(i.row()).IsParent;
      if (onFile && !v->selectionModel()->isSelected(i))
      {
        v->selectionModel()->clearSelection();
        v->selectionModel()->setCurrentIndex(FModel->index(i.row(), 0), QItemSelectionModel::NoUpdate);
      }
      emit activated(this);
      const QPoint at = i.isValid() && !v->visualRect(i).contains(pos) ? v->visualRect(i).center() : pos;
      emit contextMenuRequested(this, v->viewport()->mapToGlobal(at), onFile);
    });
  }
  FIconView->setDragEnabled(true);
  FIconView->setAcceptDrops(true);
  FIconView->setDragDropMode(QAbstractItemView::DragDrop);
  FIconView->setDefaultDropAction(Qt::CopyAction);
  FIconView->installEventFilter(this);
  FIconView->viewport()->installEventFilter(this);
  connect(FIconView, &QListView::activated, this, [this] { openCurrent(); });
  connect(FView->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex & i) {
    if (FIconView->isVisible() && i.isValid())
      FIconView->scrollTo(i);
  });
  FViewStack->addWidget(FIconView);
  FTreeSplitter->addWidget(FViewStack);
  FTreeSplitter->setStretchFactor(0, 0);
  FTreeSplitter->setStretchFactor(1, 1);
  FTreeSplitter->setToolTip(tr("Drag to resize directory tree. Double click to make size of directory trees equal."));
  connect(FTree, &DirTree::directoryActivated, this, [this](const QString & path) {
    if (path != FModel->path())
      navigate(path);
  });
  connect(FTreeSplitter, &QSplitter::splitterMoved, this, [this] { saveTreeSize(); });
  FTree->installEventFilter(this);
  v->addWidget(FTreeSplitter, 1);
  connect(FView, &QTreeView::activated, this, [this] { openCurrent(); });
  connect(FView->selectionModel(), &QItemSelectionModel::selectionChanged, this, &FilePanel::updateStatus);

  // LocalStatusBar / RemoteStatusBar: wybór | ukryte | filtr
  auto * status = new QWidget(central);
  FStatusBar = status;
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
  FStatusFilter->setCursor(Qt::PointingHandCursor);
  FStatusFilter->installEventFilter(this);
  v->addWidget(status);

  setCentralWidget(central);
  connectActions();
  applyColumnWidths();
  FModel->setShowHidden(config().ShowHiddenFiles);
}

void FilePanel::applyColumnWidths()
{
  loadColumnLayout(layoutParams());
  // Nagłówek kończy budowanie sekcji (domyślne szerokości) dopiero w pętli zdarzeń – zapis dopiero
  // po ponownym wczytaniu układu, gdy sekcje już są
  FLayoutLoaded = false;
  QTimer::singleShot(0, this, [this] { loadColumnLayout(layoutParams()); });
}

// "0;1;0|150,1;70,1;…;@96|5;0;1;2;3;4": kolumna i kierunek sortowania, szerokość i widoczność
// każdej kolumny (w kolejności modelu), kolejność wyświetlania
QString & FilePanel::layoutParams() const
{
  if (FSide == Local)
    return config().LocalPanelDirViewParams;
  return FLocalBrowser ? config().OtherLocalPanelDirViewParams : config().RemotePanelDirViewParams;
}

void FilePanel::loadColumnLayout(const QString & params)
{
  FLoadingLayout = true;
  const QStringList parts = params.split('|');
  const QStringList sort = parts.value(0).split(';');
  const QStringList cols = parts.value(1).section('@', 0, 0).split(';', Qt::SkipEmptyParts);
  const QStringList order = parts.value(2).split(';', Qt::SkipEmptyParts);
  QHeaderView * h = FView->header();
  const auto columns = FModel->columns();
  for (int i = 0; i < columns.size(); ++i)
  {
    const QStringList wv = cols.value(i).split(',');
    bool ok = false;
    const int w = wv.value(0).toInt(&ok);
    const int width = ok && w > 0 ? w : DirModel::defaultWidth(modelStyle(), columns[i]);
    FColumnWidths[i] = width;
    h->resizeSection(i, width);
    h->setSectionHidden(i, wv.size() > 1 ? wv[1] == "0" : false);
  }
  h->setSectionHidden(0, false);   // nazwa zawsze widoczna
  // SetOrderStr: najpierw kolumny ukryte, potem widoczne – każda grupa w zapisanej kolejności,
  // brakujące na końcu grupy (ukryte z przodu, więc pokazanie kolumny nie stawia jej przed "Nazwą")
  QList<int> final;
  for (const bool visiblePhase : {false, true})
  {
    QList<int> seq;
    for (const QString & o : order)
    {
      bool ok = false;
      const int logical = o.toInt(&ok);
      if (ok && logical >= 0 && logical < columns.size() && !seq.contains(logical))
        seq << logical;
    }
    for (int i = 0; i < columns.size(); ++i)
      if (!seq.contains(i))
        seq << i;
    for (int logical : std::as_const(seq))
      if (h->isSectionHidden(logical) != visiblePhase && !final.contains(logical))
        final << logical;
  }
  for (int pos = 0; pos < final.size(); ++pos)
    h->moveSection(h->visualIndex(final[pos]), pos);
  const int sortCol = qBound(0, sort.value(0).toInt(), int(columns.size()) - 1);
  FView->sortByColumn(sortCol, sort.value(1, "1") == "0" ? Qt::DescendingOrder : Qt::AscendingOrder);
  FLoadingLayout = false;
  FLayoutLoaded = true;
  updateColumnActions();
}

void FilePanel::saveColumnLayout()
{
  // Nagłówek przed wczytaniem układu (start, zmiana stylu panelu) ma domyślne szerokości i kolejność –
  // zapis nadpisałby konfigurację
  if (FLoadingLayout || !FLayoutLoaded || FModelChanging > 0)
    return;
  QHeaderView * h = FView->header();
  QStringList cols, order;
  for (int i = 0; i < FModel->columnCount(); ++i)
  {
    if (h->sectionSize(i) > 0 && !h->isSectionHidden(i))
      FColumnWidths[i] = h->sectionSize(i);
    cols << QString("%1,%2").arg(FColumnWidths.value(i, 50)).arg(h->isSectionHidden(i) ? 0 : 1);
  }
  for (int pos = 0; pos < FModel->columnCount(); ++pos)
    order << QString::number(h->logicalIndex(pos));
  const QString params = QString("%1;%2;0|%3;@96|%4")
                           .arg(h->sortIndicatorSection()).arg(h->sortIndicatorOrder() == Qt::AscendingOrder ? 1 : 0)
                           .arg(cols.join(';'), order.join(';'));
  layoutParams() = params;
  updateColumnActions();
}

void FilePanel::sortBy(int column)
{
  const int idx = int(FModel->columns().indexOf(DirModel::Column(column)));
  if (idx < 0)
    return;
  QHeaderView * h = FView->header();
  const Qt::SortOrder order = h->sortIndicatorSection() == idx
    ? (h->sortIndicatorOrder() == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder) : Qt::AscendingOrder;
  FView->sortByColumn(idx, order);
}

void FilePanel::toggleSortOrder()
{
  QHeaderView * h = FView->header();
  setSortOrder(h->sortIndicatorOrder() == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder);
}

void FilePanel::setSortOrder(Qt::SortOrder order)
{
  FView->sortByColumn(FView->header()->sortIndicatorSection(), order);
}

void FilePanel::resetColumnLayout()
{
  loadColumnLayout(Configuration::defaultDirViewParams(modelStyle() == DirModel::LocalStyle));
  saveColumnLayout();
}

void FilePanel::setStatusBarVisible(bool visible)
{
  if (FStatusBar)
    FStatusBar->setVisible(visible);
}

// Prawy przycisk na paskach panelu: przyciski panelu (Commander*BandAction2) i pasek stanu
QMenu * FilePanel::createPopupMenu()
{
  auto * menu = new QMenu(this);
  for (const char * band : {"HistoryBandAction2", "NavigationBandAction2", "FileBandAction2", "SelectionBandAction2"})
    if (QAction * a = FUi->action(QString("Commander%1%2").arg(prefix(), band)))
      menu->addAction(a);
  menu->addSeparator();
  if (QAction * a = FUi->action(prefix() + "StatusBarAction2"))
    menu->addAction(a);
  return menu;
}

// Pokazana kolumna trafia na koniec, ukryta – na początek (chyba że kolumna po lewej już jest ukryta)
void FilePanel::setColumnVisible(int index, bool visible)
{
  QHeaderView * h = FView->header();
  if (index <= 0 || index >= FModel->columnCount() || h->isSectionHidden(index) == !visible)
    return;
  FLoadingLayout = true;
  if (visible)
  {
    h->moveSection(h->visualIndex(index), h->count() - 1);
    h->setSectionHidden(index, false);
    if (h->sectionSize(index) < 20)
      h->resizeSection(index, FColumnWidths.value(index, DirModel::defaultWidth(modelStyle(), FModel->columns()[index])));
  }
  else
  {
    h->setSectionHidden(index, true);
    const int pos = h->visualIndex(index);
    if (pos > 0 && !h->isSectionHidden(h->logicalIndex(pos - 1)))
      h->moveSection(pos, 0);
  }
  FLoadingLayout = false;
  saveColumnLayout();
}

void FilePanel::autoSizeColumns()
{
  for (int i = 0; i < FModel->columnCount(); ++i)
    if (!FView->header()->isSectionHidden(i))
      FView->resizeColumnToContents(i);
  saveColumnLayout();
}

// Nazwy akcji dla kolumn (Local*/Remote*SortBy*, ShowHide*Column*)
namespace {
struct ColumnActions { DirModel::Column Col; const char * Sort; const char * ShowHide; };
const ColumnActions LocalColumns[] = {
  {DirModel::Name, "LocalSortByNameAction2", "ShowHideLocalNameColumnAction2"},
  {DirModel::Ext, "LocalSortByExtAction2", nullptr},
  {DirModel::Size, "LocalSortBySizeAction2", "ShowHideLocalSizeColumnAction2"},
  {DirModel::Type, "LocalSortByTypeAction2", "ShowHideLocalTypeColumnAction2"},
  {DirModel::Changed, "LocalSortByChangedAction3", "ShowHideLocalChangedColumnAction3"},
  {DirModel::Attr, "LocalSortByAttrAction2", "ShowHideLocalAttrColumnAction2"},
};
const ColumnActions RemoteColumns[] = {
  {DirModel::Name, "RemoteSortByNameAction2", "ShowHideRemoteNameColumnAction2"},
  {DirModel::Ext, "RemoteSortByExtAction2", nullptr},
  {DirModel::Size, "RemoteSortBySizeAction2", "ShowHideRemoteSizeColumnAction2"},
  {DirModel::Type, "RemoteSortByTypeAction2", "ShowHideRemoteTypeColumnAction2"},
  {DirModel::Changed, "RemoteSortByChangedAction3", "ShowHideRemoteChangedColumnAction3"},
  {DirModel::Rights, "RemoteSortByRightsAction2", "ShowHideRemoteRightsColumnAction2"},
  {DirModel::Owner, "RemoteSortByOwnerAction2", "ShowHideRemoteOwnerColumnAction2"},
  {DirModel::Group, "RemoteSortByGroupAction2", "ShowHideRemoteGroupColumnAction2"},
  {DirModel::LinkTarget, nullptr, "ShowHideRemoteLinkTargetColumnAction2"},
};
}

// Zaznaczenie akcji: bieżąca kolumna sortowania, kierunek, widoczne kolumny
void FilePanel::updateColumnActions()
{
  QHeaderView * h = FView->header();
  const auto columns = FModel->columns();
  const DirModel::Column sorted = columns.value(h->sortIndicatorSection());
  for (const ColumnActions & c : (FSide == Local ? QList<ColumnActions>(std::begin(LocalColumns), std::end(LocalColumns))
                                                 : QList<ColumnActions>(std::begin(RemoteColumns), std::end(RemoteColumns))))
  {
    if (c.Sort)
      if (QAction * a = FUi->action(c.Sort))
      {
        a->setCheckable(true);
        a->setChecked(sorted == c.Col);
      }
    if (c.ShowHide)
      if (QAction * a = FUi->action(c.ShowHide))
      {
        a->setCheckable(true);
        const int idx = int(columns.indexOf(c.Col));
        a->setChecked(idx >= 0 && !h->isSectionHidden(idx));
        a->setEnabled(c.Col != DirModel::Name);
      }
  }
  if (QAction * a = FUi->action(prefix() + "SortAscendingAction2"))
  {
    a->setCheckable(true);
    a->setChecked(h->sortIndicatorOrder() == Qt::AscendingOrder);
  }
}

// Menu nagłówka listy: kolumny do pokazania/ukrycia (jak menu kolumn TCustomDirView)
void FilePanel::columnMenu(const QPoint & pos)
{
  QMenu menu(this);
  QHeaderView * h = FView->header();
  for (int i = 1; i < FModel->columnCount(); ++i)
  {
    QAction * a = menu.addAction(FModel->headerData(i, Qt::Horizontal, Qt::DisplayRole).toString());
    a->setCheckable(true);
    a->setChecked(!h->isSectionHidden(i));
    connect(a, &QAction::toggled, this, [this, i](bool on) { setColumnVisible(i, on); });
  }
  menu.addSeparator();
  connect(menu.addAction(tr("&Reset Columns Layout")), &QAction::triggered, this, &FilePanel::resetColumnLayout);
  menu.exec(h->mapToGlobal(pos));
}

QWidget * FilePanel::makeCombo(const QJsonObject & item, QWidget * parent)
{
  const QString name = item.value("name").toString();
  if (!name.endsWith("PathComboBox"))
    return nullptr;
  // Pole panelu i (w Explorerze) pole na pasku adresu okna – oba pokazują ścieżkę panelu
  auto * combo = new QComboBox(parent);
  combo->setEditable(FSide == Remote);
  combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  combo->setMinimumContentsLength(6);
  combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  combo->setMinimumWidth(90);
  combo->setMaxVisibleItems(20);
  connect(combo, &QComboBox::activated, this, [this, combo](int i) {
    navigate(combo->itemData(i).toString());
  });
  if (combo->lineEdit())
    connect(combo->lineEdit(), &QLineEdit::returnPressed, this, [this, combo] {
      // Ścieżka względna (np. sama nazwa przy skróconym adresie) – względem bieżącego katalogu
      const QString text = combo->currentText().trimmed();
      if (text.startsWith('/') || text.isEmpty())
        navigate(text.isEmpty() ? FModel->path() : text);
      else if (text == FModel->path().section('/', -1))
        navigate(FModel->path());
      else
        navigate(FileSystem::join(FModel->path(), text));
    });
  if (!FPathCombo)
    FPathCombo = combo;   // pole na pasku panelu (szerokość paska, lista ścieżek)
  FPathCombos.append(combo);
  if (!FModel->path().isEmpty())
    updatePathCombo();
  return combo;
}

void FilePanel::setFileSystem(FileSystem * fs, const QString & startPath, const QString & focusName)
{
  if (FFs)
    disconnect(FFs, nullptr, this, nullptr);
  FFs = fs;
  // Panel zdalny z lokalnym systemem plików (bez sesji, karta lokalna): kolumny i układ panelu lokalnego
  if (FSide == Remote && fs && fs->isLocal() != FLocalBrowser)
  {
    FLocalBrowser = fs->isLocal();
    FLayoutLoaded = false;   // nagłówek po zmianie kolumn modelu ma stan domyślny – bez zapisu do wczytania
    FLoadingLayout = true;
    FModel->setStyle(FLocalBrowser ? DirModel::LocalStyle : DirModel::RemoteStyle);
    FLoadingLayout = false;
    loadColumnLayout(layoutParams());
    FLayoutLoaded = false;
    QTimer::singleShot(0, this, [this] { loadColumnLayout(layoutParams()); });
  }
  FBack.clear();
  FForward.clear();
  FModel->clear();
  FPending = {};
  FTree->setFileSystem(fs);
  applyTreeLayout();
  if (!fs)
    return;
  connect(fs, &FileSystem::listed, this, &FilePanel::onListed);
  connect(fs, &FileSystem::thumbnailReady, this, [this](const QString & dir, const QString & name, const QImage & image) {
    if (dir == FModel->path())
      FModel->setThumbnail(name, image);
  });
  connect(fs, &FileSystem::failed, this, &FilePanel::onFailed);
  connect(fs, &FileSystem::operationFinished, this, &FilePanel::onOperationFinished);
  FOperations.clear();
  navigate(startPath.isEmpty() ? fs->homeDirectory() : startPath, false, focusName);
}

QString FilePanel::currentName() const
{
  const QModelIndex i = FView->currentIndex();
  return i.isValid() ? FModel->entry(i.row()).Name : QString();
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
  if (FTree->isVisible() || FTreeVisible)
    FTree->setPath(path);
  if (FModel->thumbnailMode())
    requestThumbnails();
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
  MessageDlg::operationError(this, message);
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
  // Lista jak w WinSCP: ścieżka i jej przodkowie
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
  FPathCombos.removeAll(nullptr);
  for (QComboBox * combo : std::as_const(FPathCombos))
  {
    const QSignalBlocker b(combo);
    combo->clear();
    for (int i = 0; i < chain.size(); ++i)
      combo->addItem(i == 0 ? root : folder, chain[i], chain[i]);
    combo->setCurrentIndex(combo->count() - 1);
    if (combo->isEditable())
    {
      // Pasek adresu Explorera bez ShowFullAddress: sama nazwa katalogu
      const bool shortAddress = combo != FPathCombo && !config().ShowFullAddress && FModel->path() != "/";
      combo->setEditText(shortAddress ? FModel->path().section('/', -1) : FModel->path());
    }
  }
}

void FilePanel::openCurrent()
{
  const QModelIndex i = FView->currentIndex();
  if (!i.isValid())
    return;
  const DirEntry & e = FModel->entry(i.row());
  if (!e.IsDir)
  {
    emit fileOpenRequested(this, e.Name);   // akcja podwójnego kliknięcia (Preferencje > Panele)
    return;
  }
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
  // HomeDirectory: katalog domowy systemu plików albo (DefaultDirIsHome) katalog lokalny strony
  on("HomeDirAction", [this] {
    if (FFs)
      navigate(FHomeOverride.isEmpty() || !FFs->isLocal() ? FFs->homeDirectory() : FHomeOverride);
  });
  on("RefreshAction", [this] { refresh(); });
  // Sortowanie i kolumny (menu Lokalny/Zdalny > Sortuj, Pokaż kolumny)
  for (const ColumnActions & c : (FSide == Local ? QList<ColumnActions>(std::begin(LocalColumns), std::end(LocalColumns))
                                                 : QList<ColumnActions>(std::begin(RemoteColumns), std::end(RemoteColumns))))
  {
    if (c.Sort)
      if (QAction * a = FUi->action(c.Sort))
        connect(a, &QAction::triggered, this, [this, col = c.Col] { sortBy(col); updateColumnActions(); });
    if (c.ShowHide)
      if (QAction * a = FUi->action(c.ShowHide))
        connect(a, &QAction::triggered, this, [this, col = c.Col](bool on) {
          setColumnVisible(int(FModel->columns().indexOf(col)), on);
        });
  }
  on("SortAscendingAction2", [this] { toggleSortOrder(); });
  if (QAction * a = FUi->action(QString("ResetLayout%1ColumnsAction").arg(prefix())))
    connect(a, &QAction::triggered, this, &FilePanel::resetColumnLayout);
  if (QAction * a = FUi->action(QString("AutoSize%1ColumnsAction").arg(prefix())))
    connect(a, &QAction::triggered, this, &FilePanel::autoSizeColumns);
  QHeaderView * h = FView->header();
  // Sortowanie i reset modelu: nagłówek przechodzi przez stany pośrednie (sekcje widoczne, szerokość
  // domyślna) – bez zapisu, dopóki nie skończy (nagłówek jest podłączony wcześniej, więc kończy pierwszy)
  connect(FModel, &QAbstractItemModel::layoutAboutToBeChanged, this, [this] { ++FModelChanging; });
  connect(FModel, &QAbstractItemModel::layoutChanged, this, [this] { FModelChanging = qMax(0, FModelChanging - 1); });
  connect(FModel, &QAbstractItemModel::modelAboutToBeReset, this, [this] { ++FModelChanging; });
  connect(FModel, &QAbstractItemModel::modelReset, this, [this] { FModelChanging = qMax(0, FModelChanging - 1); });
  connect(h, &QHeaderView::sectionResized, this, [this] { saveColumnLayout(); });
  connect(h, &QHeaderView::sectionMoved, this, [this] { saveColumnLayout(); });
  connect(h, &QHeaderView::sortIndicatorChanged, this, [this] { saveColumnLayout(); });
  h->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(h, &QWidget::customContextMenuRequested, this, &FilePanel::columnMenu);
  on("SelectAllAction2", [this] { FView->selectAll(); });
  static const char * const styles[] = {"IconAction", "SmallIconAction", "ListAction", "ReportAction", "ThumbnailAction"};
  for (int i = 0; i < 5; ++i)
    on(styles[i], [this, i] { setViewStyle(i); });
  // CycleStyleAction (pasek Explorera): Ikony → Małe ikony → Lista → Szczegóły → Ikony
  on("CycleStyleAction", [this] { setViewStyle(FViewStyle >= ReportStyle ? IconStyle : FViewStyle + 1); });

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
  // FILE_INFO_FILTERED2 "%s filtered"
  FStatusFilter->setText(FModel->filteredCount() > 0 ? tr("%1 filtered").arg(l.toString(FModel->filteredCount())) : QString());
  FStatusFilter->setVisible(FModel->filteredCount() > 0);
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

void FilePanel::setSessionColor(const QColor & color)
{
  // Arkusz stylu aplikacji (WinLook) pomija paletę widoku – kolor przez arkusz tej listy
  // (tylko obszar listy – arkusz na całym widoku zmieniłby nagłówek i wysokość wierszy)
  FView->viewport()->setStyleSheet(color.isValid() ? QString("background: %1;").arg(color.name()) : QString());
  FIconView->viewport()->setStyleSheet(FView->viewport()->styleSheet());
  // GetWindowTextColor: tekst kontrastowy do koloru strony (np. jasne tło w ciemnym motywie)
  FModel->setTextColor(color.isValid() ? (color.lightness() > 128 ? QColor(Qt::black) : QColor(Qt::white)) : QColor());
}

void FilePanel::setActive(bool active)
{
  FActive = active;
  FPathLabel->setActive(active);
}

bool FilePanel::eventFilter(QObject * o, QEvent * e)
{
  if ((o == FView->viewport() || (FIconView && o == FIconView->viewport())) &&
      (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove || e->type() == QEvent::Drop))
    return handleDrag(e);
  if ((o == FView || o == FTree || o == FIconView) && e->type() == QEvent::FocusIn)
    emit activated(this);
  if ((o == FView || o == FIconView) && e->type() == QEvent::KeyPress)
  {
    auto * k = static_cast<QKeyEvent *>(e);
    if (incrementalSearch(k))
      return true;
    if (k->key() == Qt::Key_Backspace)
    {
      if (auto * a = FUi->action(prefix() + "ParentDirAction")) a->trigger();
      return true;
    }

  }
  if (o == FStatusFilter && e->type() == QEvent::MouseButtonPress)
    emit filterRequested(this);
  if (o == FStatusHidden && e->type() == QEvent::MouseButtonPress)
  {
    // Kliknięcie "N hidden" włącza ShowHiddenFiles (jak Ctrl+Alt+H w WinSCP) dla obu paneli
    config().ShowHiddenFiles = true;
    config().save();
  }
  return QMainWindow::eventFilter(o, e);
}

QList<DirEntry> FilePanel::selectedEntries() const
{
  QList<DirEntry> out;
  const QStringList names = selectedNames();
  for (const QString & n : names)
  {
    const int r = FModel->rowOf(n);
    if (r >= 0)
      out << FModel->entry(r);
  }
  return out;
}

// Po operacji: komunikat błędu (jeśli był) i odświeżenie z zaznaczeniem pliku
void FilePanel::runOperation(int id, const QString & focusName)
{
  FOperations.insert(id, focusName);
}

void FilePanel::onOperationFinished(int id, const QString & error)
{
  if (!FOperations.contains(id))
    return;
  const QString focus = FOperations.take(id);
  if (!error.isEmpty())
    MessageDlg::operationError(this, error);
  if (config().AutoReadDirectoryAfterOp || (FFs && FFs->isLocal()))
    navigate(FModel->path(), false, focus);
}

void FilePanel::deleteSelected()
{
  const QStringList names = selectedNames();
  if (!FFs || names.isEmpty())
    return;
  saveSelectedNames();
  // CONFIRM_DELETE_FILE(S) / CONFIRM_RECYCLE_FILE(S)
  QString text;
  if (FFs->usesTrash())
    text = names.size() == 1 ? tr("Are you sure you want to move file '%1' to recycle bin?").arg(names.first())
                             : tr("Are you sure you want to move %1 selected files to recycle bin?").arg(names.size());
  else
    text = names.size() == 1 ? tr("Are you sure you want to delete file '%1'?").arg(names.first())
                             : tr("Are you sure you want to delete %1 selected files?").arg(names.size());
  // ConfirmRecycling / ConfirmDeleting
  if (FFs->usesTrash() ? config().ConfirmRecycling : config().ConfirmDeleting)
  {
    if (!MessageDlg::confirm(this, text, MessageDlg::OK | MessageDlg::Cancel))
      return;
  }
  // Po usunięciu zaznacz następny element za ostatnim usuniętym
  QString focus;
  const int last = FModel->rowOf(names.last());
  for (int r = last + 1; r < FModel->rowCount() && focus.isEmpty(); ++r)
    if (!names.contains(FModel->entry(r).Name))
      focus = FModel->entry(r).Name;
  QStringList paths;
  for (const QString & n : names)
    paths << FileSystem::join(FModel->path(), n);
  runOperation(FFs->remove(paths), focus);
}

void FilePanel::renameCurrent()
{
  const QModelIndex i = FView->currentIndex();
  if (!i.isValid() || FModel->entry(i.row()).IsParent)
    return;
  activeView()->edit(FModel->index(i.row(), 0));
}

void FilePanel::createDirectory()
{
  if (!FFs)
    return;
  CreateDirectoryDialog dlg(!FFs->isLocal(), this);
  if (dlg.exec() != QDialog::Accepted)
    return;
  runOperation(FFs->createDirectory(FileSystem::join(FModel->path(), dlg.name()), dlg.mode()), dlg.name());
}

void FilePanel::addEditLink(bool add, bool allowHardLink)
{
  if (!FFs)
    return;
  QString fileName, pointTo;
  bool edit = false;
  const QModelIndex cur = FView->currentIndex();
  if (cur.isValid())
  {
    const DirEntry & e = FModel->entry(cur.row());
    edit = !add && e.IsLink;
    if (edit)
    {
      fileName = e.Name;
      pointTo = e.LinkTarget;
    }
    else if (!e.IsParent)
      pointTo = e.Name;
  }
  QDialog d(this);
  DfmForm::build(&d, ":/forms/Symlink.json");
  d.setWindowTitle(edit ? tr("Edit link/shortcut") : tr("Add link/shortcut"));
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  auto * nameEdit = d.findChild<QLineEdit *>("FileNameEdit");
  auto * pointEdit = d.findChild<QLineEdit *>("PointToEdit");
  auto * hard = d.findChild<QCheckBox *>("HardLinkCheck");
  auto * ok = d.findChild<QPushButton *>("OkButton");
  nameEdit->setText(fileName);
  nameEdit->setReadOnly(edit);
  if (edit)
    nameEdit->setBackgroundRole(QPalette::Window);   // clBtnFace
  pointEdit->setText(pointTo);
  hard->setEnabled(FSide == Remote && !edit && allowHardLink);
  auto update = [&] { ok->setEnabled(!nameEdit->text().isEmpty() && !pointEdit->text().isEmpty()); };
  connect(nameEdit, &QLineEdit::textChanged, &d, update);
  connect(pointEdit, &QLineEdit::textChanged, &d, update);
  update();
  (edit ? pointEdit : nameEdit)->setFocus();
  if (d.exec() != QDialog::Accepted)
    return;
  const QString link = FileSystem::join(FModel->path(), nameEdit->text());
  const QString target = pointEdit->text();
  const bool hardLink = hard->isEnabled() && hard->isChecked();
  const QString focus = nameEdit->text();
  if (!edit)
  {
    runOperation(FFs->createLink(link, target, hardLink), focus);
    return;
  }
  // Edycja: usunięcie starego dowiązania (bez rekurencji), potem nowe
  const int removeId = FFs->remove({link});
  auto * c = new QMetaObject::Connection;
  *c = connect(FFs, &FileSystem::operationFinished, this, [this, removeId, link, target, focus, c](int id, const QString & error) {
    if (id != removeId)
      return;
    disconnect(*c);
    delete c;
    if (!error.isEmpty())
    {
      MessageDlg::operationError(this, error);
      return;
    }
    runOperation(FFs->createLink(link, target, false), focus);
  });
}

void FilePanel::showProperties()
{
  const QList<DirEntry> entries = selectedEntries();
  if (!FFs || entries.isEmpty())
    return;
  PropertiesDialog dlg(FFs, FModel->path(), entries, this);
  if (dlg.exec() != QDialog::Accepted || !dlg.isChanged())
    return;
  saveSelectedNames();
  QStringList paths;
  for (const DirEntry & e : entries)
    paths << FileSystem::join(FModel->path(), e.Name);
  const QModelIndex cur = FView->currentIndex();
  runOperation(FFs->changeMode(paths, dlg.setBits(), dlg.clearBits(), dlg.recursive(), dlg.addXToDirectories(),
                               dlg.owner(), dlg.group()),
               cur.isValid() ? FModel->entry(cur.row()).Name : QString());
}

QMimeData * FilePanel::createMimeData(const QStringList & names)
{
  QStringList paths;
  for (const QString & n : names)
    paths << FileSystem::join(FModel->path(), n);
  const bool local = FFs && FFs->isLocal();
  QMimeData * mime = local ? new QMimeData : new RemoteDragMimeData(paths, FDragDownloader);
  QJsonObject o;
  o["pid"] = qint64(QCoreApplication::applicationPid());
  o["side"] = FSide == Local ? 0 : 1;
  o["dir"] = FModel->path();
  o["names"] = QJsonArray::fromStringList(names);
  mime->setData(MimeType, QJsonDocument(o).toJson(QJsonDocument::Compact));
  if (local)
  {
    QList<QUrl> urls;
    for (const QString & p : paths)
      urls << QUrl::fromLocalFile(p);
    mime->setUrls(urls);
  }
  return mime;
}

// Upuszczenie na katalog = do niego, na ".." = do nadrzędnego, gdzie indziej = bieżący katalog
QString FilePanel::dropTargetDir(const QPoint & pos) const
{
  const QModelIndex i = activeView()->indexAt(pos);
  if (i.isValid())
  {
    const DirEntry & e = FModel->entry(i.row());
    if (e.IsDir)
      return FileSystem::join(FModel->path(), e.Name);
  }
  return FModel->path();
}

bool FilePanel::handleDrag(QEvent * e)
{
  auto * de = static_cast<QDropEvent *>(e);
  const QMimeData * mime = de->mimeData();
  int side = -1;
  QString srcDir;
  QStringList names;
  if (mime->hasFormat(MimeType))
  {
    const QJsonObject o = QJsonDocument::fromJson(mime->data(MimeType)).object();
    if (o["pid"].toInteger() == QCoreApplication::applicationPid())
    {
      side = o["side"].toInt();
      srcDir = o["dir"].toString();
      for (const auto & n : o["names"].toArray())
        names << n.toString();
    }
  }
  QStringList sources;
  if (side >= 0)
    for (const QString & n : names)
      sources << FileSystem::join(srcDir, n);
  else if (mime->hasUrls() && FSide == Remote && FFs && !FFs->isLocal())
  {
    // Pliki z menedżera plików – tylko lokalne (file://), tylko na panel zdalny (upload)
    side = 2;
    for (const QUrl & u : mime->urls())
      if (u.isLocalFile())
        sources << QDir::cleanPath(u.toLocalFile());
  }

  const QString target = dropTargetDir(de->position().toPoint());
  const bool samePanel = side == int(FSide) && side != 2;
  // Do samego siebie / do własnego katalogu nie wolno (jak WinSCP)
  bool ok = !sources.isEmpty() && FFs;
  for (const QString & s : std::as_const(sources))
    if (s == target || (samePanel && FileSystem::parentOf(s) == target))
      ok = false;
  if (samePanel && target == FModel->path())
    ok = false;   // upuszczenie obok, w tym samym katalogu
  if (!ok)
  {
    de->ignore();
    return true;
  }

  // W tym samym panelu przeciąganie przenosi (zmiana nazwy/katalogu); między panelami kopiuje, Shift przenosi
  const bool move = samePanel || de->dropAction() == Qt::MoveAction ||
                    (de->modifiers() & Qt::ShiftModifier);
  if (e->type() != QEvent::Drop)
  {
    de->setDropAction(move ? Qt::MoveAction : Qt::CopyAction);
    de->accept();
    return true;
  }
  de->setDropAction(move ? Qt::MoveAction : Qt::CopyAction);
  de->accept();
  if (samePanel)
  {
    for (const QString & s : std::as_const(sources))
      runOperation(FFs->rename(s, FileSystem::join(target, s.mid(s.lastIndexOf('/') + 1))), QString());
    return true;
  }
  // Transfer (okno Copy) uruchamiamy po zakończeniu przeciągania, nie w trakcie obsługi upuszczenia
  QTimer::singleShot(0, this, [=, this] { emit filesDropped(this, side, sources, target, move); });
  return true;
}

// Po zmianie Preferences: ukryte pliki, formatowanie rozmiarów, sortowanie, zaznaczenie
void FilePanel::applyConfiguration()
{
  applyTreeLayout();   // TreeOnLeft
  updatePathCombo();   // ShowFullAddress
  // Własna czcionka paneli (PanelFontName, PanelFontSize)
  QFont font = QApplication::font();
  if (!config().PanelFontName.isEmpty())
  {
    font.setFamily(config().PanelFontName);
    if (config().PanelFontSize > 0)
      font.setPointSize(config().PanelFontSize);
  }
  FView->setFont(font);
  if (FIconView)
    FIconView->setFont(font);
  if (FModel->showHidden() != config().ShowHiddenFiles)
    FModel->setShowHidden(config().ShowHiddenFiles);
  else
    FModel->setShowHidden(config().ShowHiddenFiles);   // przebuduj (sortowanie/format)
  FView->viewport()->update();
  updateStatus();
}

QStringList FilePanel::explicitlySelectedNames() const
{
  QStringList out;
  for (const QModelIndex & i : FView->selectionModel()->selectedRows())
    if (!FModel->entry(i.row()).IsParent)
      out << FModel->entry(i.row()).Name;
  return out;
}

void FilePanel::selectNames(const QStringList & names)
{
  QItemSelection sel;
  for (const QString & n : names)
  {
    const int r = FModel->rowOf(n);
    if (r >= 0)
      sel.select(FModel->index(r, 0), FModel->index(r, FModel->columnCount() - 1));
  }
  FView->selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect);
  updateStatus();
}

// ---------------------------------------------------------------------------
// Zaznaczanie

void FilePanel::selectAll(SelectMode mode)
{
  QItemSelection sel;
  for (int r = 0; r < FModel->rowCount(); ++r)
    if (!FModel->entry(r).IsParent)
      sel.select(FModel->index(r, 0), FModel->index(r, FModel->columnCount() - 1));
  auto * sm = FView->selectionModel();
  switch (mode)
  {
    case SelectAllItems: sm->select(sel, QItemSelectionModel::ClearAndSelect); break;
    case SelectNone: sm->clearSelection(); break;
    case SelectInvert: sm->select(sel, QItemSelectionModel::Toggle); break;
  }
  FView->setFocus();
  updateStatus();
}

// TDirViewInt/TUnixDirView::ItemMatchesFilter: maska bez dopasowań niejawnych; z "Zastosuj do katalogów"
// katalog sprawdzany także jak plik
void FilePanel::selectFiles(const QString & masks, bool directories, bool select)
{
  const FileMasks m(masks);
  QItemSelection sel;
  for (int r = 0; r < FModel->rowCount(); ++r)
  {
    const DirEntry & e = FModel->entry(r);
    if (e.IsParent)
      continue;
    const qint64 mtime = e.Modified.isValid() ? e.Modified.toSecsSinceEpoch() : 0;
    const qint64 size = e.IsDir ? 0 : e.Size;
    bool implicit = false;
    bool match = masks.isEmpty() || (m.matchesName(e.Name, e.IsDir, size, mtime, implicit) && !implicit);
    if (!match && e.IsDir && directories)
      match = m.matchesName(e.Name, false, size, mtime, implicit) && !implicit;
    if (match)
      sel.select(FModel->index(r, 0), FModel->index(r, FModel->columnCount() - 1));
  }
  FView->selectionModel()->select(sel, select ? QItemSelectionModel::Select : QItemSelectionModel::Deselect);
  FView->setFocus();
  updateStatus();
}

// TCustomScpExplorerForm::SelectSameExt: pliki z rozszerzeniem pliku pod kursorem
void FilePanel::selectSameExt(bool select)
{
  const QModelIndex cur = FView->currentIndex();
  if (!cur.isValid() || FModel->entry(cur.row()).IsParent)
    return;
  const QString name = FModel->entry(cur.row()).Name;
  const int dot = int(name.lastIndexOf('.'));
  const QString ext = dot >= 0 ? name.mid(dot) : QStringLiteral(".");
  selectFiles("*" + ext, false, select);
}

void FilePanel::selectCurrentItem()
{
  const QModelIndex cur = FView->currentIndex();
  if (!cur.isValid())
    return;
  if (!FModel->entry(cur.row()).IsParent)
    FView->selectionModel()->select(cur, QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
  if (cur.row() + 1 < FModel->rowCount())
    FView->selectionModel()->setCurrentIndex(FModel->index(cur.row() + 1, 0), QItemSelectionModel::NoUpdate);
  updateStatus();
}

void FilePanel::saveSelectedNames()
{
  FSavedNames = explicitlySelectedNames();
}

void FilePanel::restoreSelectedNames()
{
  QItemSelection sel;
  for (int r = 0; r < FModel->rowCount(); ++r)
    if (FSavedNames.contains(FModel->entry(r).Name))
      sel.select(FModel->index(r, 0), FModel->index(r, FModel->columnCount() - 1));
  FView->selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect);
  FView->setFocus();
  updateStatus();
}

void FilePanel::setFilterMask(const QString & mask)
{
  const QString current = FView->currentIndex().isValid() ? FModel->entry(FView->currentIndex().row()).Name : QString();
  const QStringList selected = explicitlySelectedNames();
  FModel->setMask(mask);
  FPathLabel->setMask(mask);
  const int r = FModel->rowOf(current);
  if (FModel->rowCount() > 0)
    FView->selectionModel()->setCurrentIndex(FModel->index(r >= 0 ? r : 0, 0), QItemSelectionModel::NoUpdate);
  selectNames(selected);   // ukryte filtrem przestają być zaznaczone
}

// TCustomDirView: rozmiary zaznaczonych katalogów (każdy osobno), wpisane do kolumny Rozmiar
void FilePanel::calculateDirectorySizes()
{
  if (!FFs)
    return;
  QStringList dirs;
  for (const DirEntry & e : selectedEntries())
    if (e.IsDir && !e.IsParent)
      dirs << e.Name;
  const QString base = FModel->path();
  for (const QString & name : dirs)
  {
    const int id = FFs->calculateSize({FileSystem::join(base, name)});
    auto * c = new QMetaObject::Connection;
    *c = connect(FFs, &FileSystem::sizeCalculated, this, [this, id, name, base, c](int i, qint64 bytes, int, int) {
      if (i != id)
        return;
      disconnect(*c);
      delete c;
      if (FModel->path() == base)
      {
        FModel->setEntrySize(name, bytes);
        updateStatus();
      }
    });
  }
}

void FilePanel::showPathMenu()
{
  // Widoczne pole ścieżki: na pasku panelu albo (Explorer) na pasku adresu
  QComboBox * combo = FPathCombo;
  for (QComboBox * c : std::as_const(FPathCombos))
    if (c && c->isVisible())
      combo = c;
  if (combo)
  {
    combo->setFocus();
    combo->showPopup();
  }
}

QStringList FilePanel::selectedPaths() const
{
  QStringList out;
  for (const QString & n : selectedNames())
    out << FileSystem::join(FModel->path(), n);
  return out;
}

QString FilePanel::filterMask() const
{
  return FModel->mask();
}

// Drzewo katalogów: ustawienia panelu (Commander\LocalPanel|RemotePanel|OtherLocalPanel) albo Explorera
Configuration::PanelTree & FilePanel::treeConfig() const
{
  if (FSide == Local)
    return config().LocalPanelTree;
  return FLocalBrowser ? config().OtherLocalPanelTree : config().RemotePanelTree;
}

void FilePanel::setExplorerLayout(bool explorer)
{
  FExplorer = explorer;
  FPathLabel->setVisible(!explorer);   // Explorer: ścieżka na pasku adresu
  // Paski panelu (RemoteTopDock) – w Explorerze ich nie ma; po powrocie poprzednia widoczność
  for (QToolBar * tb : findChildren<QToolBar *>(Qt::FindDirectChildrenOnly))
    if (explorer)
    {
      if (!tb->property("visibleBeforeExplorer").isValid())
        tb->setProperty("visibleBeforeExplorer", tb->isVisibleTo(this));
      tb->hide();
    }
    else if (tb->property("visibleBeforeExplorer").isValid())
    {
      tb->setVisible(tb->property("visibleBeforeExplorer").toBool());
      tb->setProperty("visibleBeforeExplorer", QVariant());
    }
  applyTreeLayout();
}

void FilePanel::applyTreeLayout()
{
  const bool visible = FExplorer ? config().ExplorerDriveView : treeConfig().DriveView;
  // Explorer i Commander z TreeOnLeft: drzewo po lewej (szerokość), Commander: nad listą (wysokość)
  const bool left = FExplorer || config().TreeOnLeft;
  FTreeVisible = visible;
  FTreeSplitter->setOrientation(left ? Qt::Horizontal : Qt::Vertical);
  FTreeSplitter->setHandleWidth(left ? 4 : 3);
  FTree->setVisible(visible);
  if (visible)
  {
    const int size = FExplorer ? config().ExplorerDriveViewWidth : left ? treeConfig().DriveViewWidth : treeConfig().DriveViewHeight;
    const int total = left ? FTreeSplitter->width() : FTreeSplitter->height();
    FTreeSplitter->setSizes({size, qMax(total - size, 100)});
    if (!FModel->path().isEmpty())
      FTree->setPath(FModel->path());
  }
  if (QAction * a = FUi->action(FSide == Local ? "LocalTreeAction" : "RemoteTreeAction"))
  {
    const QSignalBlocker b(a);
    a->setChecked(visible);
  }
  applyViewStyle();   // widok listy z ustawień panelu albo Explorera
}

bool FilePanel::isTreeVisible() const
{
  return FTreeVisible;
}

void FilePanel::setTreeVisible(bool visible)
{
  if (FExplorer)
    config().ExplorerDriveView = visible;
  else
    treeConfig().DriveView = visible;
  applyTreeLayout();
}

void FilePanel::focusTree()
{
  if (!FTreeVisible)
    setTreeVisible(true);
  FTree->setFocus();
}

void FilePanel::saveTreeSize()
{
  if (!FTreeVisible)
    return;
  const int size = FTreeSplitter->sizes().value(0);
  if (size <= 0)
    return;
  if (FExplorer)
    config().ExplorerDriveViewWidth = size;
  else if (config().TreeOnLeft)
    treeConfig().DriveViewWidth = size;
  else
    treeConfig().DriveViewHeight = size;
}

// ---------------------------------------------------------------------------
// Widok listy (Local/Remote Icon|SmallIcon|List|Report|ThumbnailAction, TCustomDirView::DirViewStyle)

QAbstractItemView * FilePanel::activeView() const
{
  return FViewStyle == ReportStyle ? static_cast<QAbstractItemView *>(FView) : static_cast<QAbstractItemView *>(FIconView);
}

int & FilePanel::viewStyleSetting() const
{
  if (FExplorer)
    return config().ExplorerViewStyle;
  return treeConfig().ViewStyle;
}

void FilePanel::setViewStyle(int style)
{
  style = qBound(0, style, int(ThumbnailStyle));
  viewStyleSetting() = style;
  applyViewStyle();
}

void FilePanel::applyViewStyle()
{
  const int style = qBound(0, viewStyleSetting(), int(ThumbnailStyle));
  const bool hadFocus = FView->hasFocus() || FIconView->hasFocus();
  FViewStyle = style;
  const bool report = style == ReportStyle;
  FViewStack->setCurrentWidget(report ? static_cast<QWidget *>(FView) : static_cast<QWidget *>(FIconView));
  // Wywołania FView->setFocus() (panel, okno główne) trafiają do widocznego widoku
  FView->setFocusProxy(report ? nullptr : FIconView);
  switch (style)
  {
    case IconStyle:        // duże ikony w siatce
      FIconView->setViewMode(QListView::IconMode);
      FIconView->setFlow(QListView::LeftToRight);
      FIconView->setIconSize(QSize(32, 32));
      FIconView->setGridSize(QSize(100, 72));
      FIconView->setWordWrap(true);
      break;
    case SmallIconStyle:   // małe ikony wierszami
      FIconView->setViewMode(QListView::ListMode);
      FIconView->setFlow(QListView::LeftToRight);
      FIconView->setWrapping(true);
      FIconView->setIconSize(QSize(16, 16));
      FIconView->setGridSize(QSize(170, 22));
      FIconView->setWordWrap(false);
      break;
    case ListStyle:        // lista w kolumnach
      FIconView->setViewMode(QListView::ListMode);
      FIconView->setFlow(QListView::TopToBottom);
      FIconView->setWrapping(true);
      FIconView->setIconSize(QSize(16, 16));
      FIconView->setGridSize(QSize(190, 20));
      FIconView->setWordWrap(false);
      break;
    case ThumbnailStyle:   // miniatury 128 px (ThumbnailSize)
      FIconView->setViewMode(QListView::IconMode);
      FIconView->setFlow(QListView::LeftToRight);
      FIconView->setIconSize(QSize(ThumbnailSize, ThumbnailSize));
      FIconView->setGridSize(QSize(ThumbnailSize + 28, ThumbnailSize + 40));
      FIconView->setWordWrap(true);
      break;
    default:
      break;
  }
  if (!report)
  {
    if (auto * d = dynamic_cast<IconViewDelegate *>(FIconView->itemDelegate()))
      d->MaxWidth = FIconView->viewMode() == QListView::ListMode ? FIconView->gridSize().width() - 4 : 0;
    FIconView->setSpacing(style == IconStyle || style == ThumbnailStyle ? 4 : 0);
    FIconView->doItemsLayout();
    if (FView->currentIndex().isValid())
      FIconView->scrollTo(FView->currentIndex());
  }
  FModel->setThumbnailMode(style == ThumbnailStyle);
  if (style == ThumbnailStyle)
    requestThumbnails();
  else if (FFs)
    FFs->cancelThumbnails();
  if (hadFocus)
    activeView()->setFocus();
  static const char * const names[] = {"IconAction", "SmallIconAction", "ListAction", "ReportAction", "ThumbnailAction"};
  for (int i = 0; i < 5; ++i)
    if (QAction * a = FUi->action(prefix() + names[i]))
    {
      const QSignalBlocker b(a);
      a->setCheckable(true);
      a->setChecked(i == style);
    }
}

// Miniatury plików graficznych bieżącego katalogu (zdalnie – do RemoteThumbnailSizeLimit)
void FilePanel::requestThumbnails()
{
  if (!FFs || FModel->path().isEmpty())
    return;
  QStringList names;
  for (int row = 0; row < FModel->rowCount(); ++row)
  {
    const DirEntry & e = FModel->entry(row);
    if (!e.IsDir && !e.IsParent && FileSystem::isThumbnailCandidate(e.Name) &&
        (FFs->isLocal() || e.Size <= qint64(50) * 1024 * 1024))
      names << e.Name;
  }
  FFs->requestThumbnails(FModel->path(), names, ThumbnailSize);
}

// PanelSearch (TCustomDirView – wyszukiwanie przyrostowe): -1 wyłączone, 0 początek nazwy (Qt),
// 1 dowolna część nazwy, 2 dowolna kolumna; znaki wpisane w krótkim odstępie tworzą jeden tekst
bool FilePanel::incrementalSearch(QKeyEvent * k)
{
  const QString text = k->text();
  if (text.isEmpty() || !text[0].isPrint() || (k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
    return false;
  const int mode = config().PanelSearch;
  if (mode == -1)
    return text != " ";   // bez wyszukiwania (spacja zostaje dla zaznaczania)
  if (mode == 0)
    return false;          // QAbstractItemView::keyboardSearch – początek nazwy
  if (!FSearchClock.isValid() || FSearchClock.elapsed() > QApplication::keyboardInputInterval())
    FSearchText.clear();
  if (FSearchText.isEmpty() && text == " ")
    return false;
  FSearchClock.restart();
  FSearchText += text;
  const int rows = FModel->rowCount();
  const int start = qMax(0, FView->currentIndex().row());
  for (int n = 0; n < rows; ++n)
  {
    const int row = (start + n) % rows;
    bool match = false;
    if (mode == 1)
      match = FModel->entry(row).Name.contains(FSearchText, Qt::CaseInsensitive);
    else
      for (int col = 0; col < FModel->columnCount() && !match; ++col)
        match = FModel->index(row, col).data().toString().contains(FSearchText, Qt::CaseInsensitive);
    if (match)
    {
      const QModelIndex i = FModel->index(row, 0);
      // Styl Nortona: tylko kursor; styl Explorera: kursor i zaznaczenie
      FView->selectionModel()->setCurrentIndex(i, config().NortonLikeMode >= 1
                                                    ? QItemSelectionModel::NoUpdate
                                                    : QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      activeView()->scrollTo(i);
      break;
    }
  }
  return true;
}
