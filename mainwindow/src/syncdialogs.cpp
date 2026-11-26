// SPDX-License-Identifier: GPL-3.0-or-later
#include "syncdialogs.h"
#include "anchors.h"
#include "config.h"
#include "copyparamsframe.h"
#include "dfmform.h"
#include "dirmodel.h"
#include "filesystem.h"

#include <QMenu>
#include <QApplication>
#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QTreeWidget>

template<class T>
T * FullSynchronizeDialog::c(const char * name) const
{
  return findChild<T *>(QString::fromLatin1(name));
}

FullSynchronizeDialog::FullSynchronizeDialog(const QString & localDir, const QString & remoteDir, bool haveSelection,
                                             QWidget * parent, bool canChecksum)
  : QDialog(parent)
{
  DfmForm::build(this, ":/forms/FullSynchronize.json");
  setFixedHeight(height());
  c<QLabel>("Image")->setPixmap(QIcon::fromTheme("media-playlist-repeat").pixmap(32, 32));
  c<QComboBox>("LocalDirectoryEdit")->setEditText(localDir);
  c<QComboBox>("RemoteDirectoryEdit")->setEditText(remoteDir);
  c<QWidget>("OtherLocalDirectoryBrowseButton")->hide();   // tylko dla synchronizacji lokalny-lokalny
  connect(c<QPushButton>("LocalDirectoryBrowseButton"), &QPushButton::clicked, this, [this] {
    const QString d = QFileDialog::getExistingDirectory(this, QString(), c<QComboBox>("LocalDirectoryEdit")->currentText());
    if (!d.isEmpty())
      c<QComboBox>("LocalDirectoryEdit")->setEditText(d);
  });
  c<QLabel>("CopyParamLabel")->setText(tr("Default transfer settings"));
  c<QLabel>("CopyParamLabel")->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  c<QWidget>("HelpButton")->setEnabled(false);
  FCanChecksum = canChecksum;
  setCopyParam(config().currentCopyParam(), 0);
  connect(c<QPushButton>("TransferSettingsButton"), &QPushButton::clicked, this, [this] {
    CopyParamCustomDialog d(this, FCopyParam, FCopyParamAttrs);
    if (d.exec() == QDialog::Accepted)
      setCopyParam(d.params(), FCopyParamAttrs);
  });

  // Ostatnie ustawienia (SynchronizeParams / SynchronizeMode w WinSCP.ini)
  const Configuration & cfg = config();
  const int mode = cfg.SynchronizeMode;
  c<QRadioButton>("SynchronizeRemoteButton")->setChecked(mode == SyncParams::Remote);
  c<QRadioButton>("SynchronizeLocalButton")->setChecked(mode == SyncParams::Local);
  c<QRadioButton>("SynchronizeBothButton")->setChecked(mode == SyncParams::Both);
  const int sp = cfg.SynchronizeParams;
  c<QRadioButton>("SynchronizeFilesButton")->setChecked(!(sp & 0x1000) && !(sp & 0x100));
  c<QRadioButton>("MirrorFilesButton")->setChecked(sp & 0x1000);
  c<QRadioButton>("SynchronizeTimestampsButton")->setChecked(sp & 0x100);
  c<QCheckBox>("SynchronizeDeleteCheck")->setChecked(sp & 0x01);
  c<QCheckBox>("SynchronizePreviewChangesCheck")->setChecked(sp & 0x40);
  c<QCheckBox>("SynchronizeExistingOnlyCheck")->setChecked(sp & 0x04);
  c<QCheckBox>("SynchronizeSelectedOnlyCheck")->setChecked(false);
  c<QCheckBox>("SynchronizeSelectedOnlyCheck")->setEnabled(haveSelection);
  c<QCheckBox>("SynchronizeByTimeCheck")->setChecked(!(sp & 0x200));
  c<QCheckBox>("SynchronizeBySizeCheck")->setChecked(sp & 0x400);
  c<QCheckBox>("SynchronizeCaseSensitiveCheck")->setChecked(sp & 0x2000);
  c<QCheckBox>("SynchronizeByChecksumCheck")->setChecked(sp & 0x4000);
  c<QCheckBox>("SaveSettingsCheck")->setChecked(true);

  for (QRadioButton * r : findChildren<QRadioButton *>())
    connect(r, &QRadioButton::toggled, this, &FullSynchronizeDialog::updateControls);
  for (const char * n : {"SynchronizeByTimeCheck", "SynchronizeBySizeCheck"})
    connect(c<QCheckBox>(n), &QCheckBox::toggled, this, &FullSynchronizeDialog::updateControls);
  updateControls();
}

void FullSynchronizeDialog::setCopyParam(const CopyParam & params, int attrs)
{
  FCopyParam = params;
  FCopyParamAttrs = attrs;
  const QString info = params.infoStr("; ", attrs);
  c<QLabel>("CopyParamLabel")->setText(info.isEmpty() ? tr("Default transfer settings") : info);
  c<QLabel>("CopyParamLabel")->setWordWrap(true);
}

void FullSynchronizeDialog::setLocalLocal()
{
  FLocalLocal = true;
  c<QLabel>("LocalDirectoryLabel")->setText(tr("Left dire&ctory:"));     // SYNCHRONIZE_LEFT_DIR
  c<QLabel>("RemoteDirectoryLabel")->setText(tr("Right director&y:"));   // SYNCHRONIZE_RIGHT_DIR
  c<QRadioButton>("SynchronizeRemoteButton")->setText(tr("&Right"));     // SYNCHRONIZE_RIGHT
  c<QRadioButton>("SynchronizeLocalButton")->setText(tr("&Left"));       // SYNCHRONIZE_LEFT
  auto * other = c<QPushButton>("OtherLocalDirectoryBrowseButton");
  other->show();
  connect(other, &QPushButton::clicked, this, [this] {
    const QString d = QFileDialog::getExistingDirectory(this, QString(), c<QComboBox>("RemoteDirectoryEdit")->currentText());
    if (!d.isEmpty())
      c<QComboBox>("RemoteDirectoryEdit")->setEditText(d);
  });
  // RemoteDirectoryEdit->Width = LocalDirectoryEdit->Width (obok przycisk "Przeglądaj")
  auto hostOf = [](QWidget * w) -> AnchorHost * {
    for (QObject * o : w->parentWidget()->children())
      if (auto * h = dynamic_cast<AnchorHost *>(o))
        return h;
    return nullptr;
  };
  QWidget * remoteEdit = c<QWidget>("RemoteDirectoryEdit");
  if (AnchorHost * h = hostOf(remoteEdit))
  {
    const QRect r = h->designRect(remoteEdit);
    h->setDesignRect(remoteEdit, QRect(r.x(), r.y(), h->designRect(c<QWidget>("LocalDirectoryEdit")).width(), r.height()));
  }
  // CopyParamGroup ukryta, okno niższe o różnicę (przyciski zakotwiczone do dołu idą za nim)
  QWidget * group = c<QWidget>("CopyParamGroup");
  const int cut = c<QWidget>("OkButton")->y() - group->y();
  group->hide();
  c<QWidget>("TransferSettingsButton")->hide();
  setFixedHeight(height() - cut);
  if (c<QRadioButton>("SynchronizeTimestampsButton")->isChecked())
    c<QRadioButton>("SynchronizeFilesButton")->setChecked(true);
  updateControls();
}

void SynchronizeChecklistDialog::setLocalLocal()
{
  FLocalLocal = true;
  FList->headerItem()->setText(1, tr("Left directory"));    // SYNCHRONIZE_CHECKLIST_LEFT_DIR
  FList->headerItem()->setText(5, tr("Right directory"));   // SYNCHRONIZE_CHECKLIST_RIGHT_DIR
}

// TFullSynchronizeDialog::UpdateControls – niedozwolone kombinacje (komentarze przy sp* w Terminal.h)
void FullSynchronizeDialog::updateControls()
{
  const bool both = c<QRadioButton>("SynchronizeBothButton")->isChecked();
  c<QRadioButton>("SynchronizeTimestampsButton")->setEnabled(!FLocalLocal);   // CanSynchronizeTimestamps
  const bool timestamps = c<QRadioButton>("SynchronizeTimestampsButton")->isChecked();
  c<QRadioButton>("MirrorFilesButton")->setEnabled(!both);
  if (both && c<QRadioButton>("MirrorFilesButton")->isChecked())
    c<QRadioButton>("SynchronizeFilesButton")->setChecked(true);
  c<QCheckBox>("SynchronizeDeleteCheck")->setEnabled(!both && !timestamps);
  c<QCheckBox>("SynchronizeExistingOnlyCheck")->setEnabled(!timestamps);
  // spNotByTime / spBySize nie łączą się z smBoth
  c<QCheckBox>("SynchronizeByTimeCheck")->setEnabled(!both && !timestamps);
  if (both || timestamps)
    c<QCheckBox>("SynchronizeByTimeCheck")->setChecked(true);
  c<QCheckBox>("SynchronizeBySizeCheck")->setEnabled(!both);
  if (both)
    c<QCheckBox>("SynchronizeBySizeCheck")->setChecked(false);
  // spByChecksum nie łączy się z smBoth ani spTimestamp (fsoDisableByChecksum bez powłoki)
  if (both || timestamps)
    c<QCheckBox>("SynchronizeByChecksumCheck")->setChecked(false);
  c<QCheckBox>("SynchronizeByChecksumCheck")->setEnabled(FCanChecksum && !both && !timestamps);
  // Przynajmniej jedno kryterium porównania
  if (!c<QCheckBox>("SynchronizeByTimeCheck")->isChecked() && !c<QCheckBox>("SynchronizeBySizeCheck")->isChecked())
    c<QCheckBox>("SynchronizeByTimeCheck")->setChecked(true);
}

SyncParams FullSynchronizeDialog::params() const
{
  SyncParams p;
  p.Mode = c<QRadioButton>("SynchronizeLocalButton")->isChecked() ? SyncParams::Local
         : c<QRadioButton>("SynchronizeBothButton")->isChecked() ? SyncParams::Both : SyncParams::Remote;
  p.Mirror = c<QRadioButton>("MirrorFilesButton")->isChecked();
  p.Timestamp = c<QRadioButton>("SynchronizeTimestampsButton")->isChecked();
  p.Delete = c<QCheckBox>("SynchronizeDeleteCheck")->isEnabled() && c<QCheckBox>("SynchronizeDeleteCheck")->isChecked();
  p.PreviewChanges = c<QCheckBox>("SynchronizePreviewChangesCheck")->isChecked();
  p.ExistingOnly = p.Timestamp || c<QCheckBox>("SynchronizeExistingOnlyCheck")->isChecked();
  p.ByTime = c<QCheckBox>("SynchronizeByTimeCheck")->isChecked();
  p.BySize = c<QCheckBox>("SynchronizeBySizeCheck")->isChecked();
  p.CaseSensitive = c<QCheckBox>("SynchronizeCaseSensitiveCheck")->isChecked();
  p.ByChecksum = c<QCheckBox>("SynchronizeByChecksumCheck")->isEnabled() && c<QCheckBox>("SynchronizeByChecksumCheck")->isChecked();
  return p;
}

QString FullSynchronizeDialog::localDirectory() const
{
  return QDir::cleanPath(c<QComboBox>("LocalDirectoryEdit")->currentText().trimmed());
}

QString FullSynchronizeDialog::remoteDirectory() const
{
  QString r = c<QComboBox>("RemoteDirectoryEdit")->currentText().trimmed();
  while (r.size() > 1 && r.endsWith('/'))
    r.chop(1);
  return r;
}

void FullSynchronizeDialog::accept()
{
  if (c<QCheckBox>("SaveSettingsCheck")->isChecked())
  {
    const SyncParams p = params();
    int sp = 0x02;   // spNoConfirmation
    if (p.Delete) sp |= 0x01;
    if (p.ExistingOnly && !p.Timestamp) sp |= 0x04;
    if (p.PreviewChanges) sp |= 0x40;
    if (p.Timestamp) sp |= 0x100;
    if (!p.ByTime) sp |= 0x200;
    if (p.BySize) sp |= 0x400;
    if (p.Mirror) sp |= 0x1000;
    if (p.CaseSensitive) sp |= 0x2000;
    if (p.ByChecksum) sp |= 0x4000;
    config().SynchronizeParams = sp;
    config().SynchronizeMode = p.Mode;
    config().save();
  }
  QDialog::accept();
}

// ---------------------------------------------------------------------------
SynchronizeChecklistDialog::SynchronizeChecklistDialog(const QVector<SyncItem> & items, const SyncParams & params,
                                                       const QString & localDir, const QString & remoteDir,
                                                       QWidget * parent)
  : QDialog(parent), FItems(items), FParams(params), FLocalDir(localDir), FRemoteDir(remoteDir)
{
  DfmForm::build(this, ":/forms/SynchronizeChecklist.json");
  setSizeGripEnabled(true);
  FList = findChild<QTreeWidget *>("ListView2");
  FList->setUniformRowHeights(true);
  FList->setSelectionMode(QAbstractItemView::ExtendedSelection);
  FList->setFrameShape(QFrame::NoFrame);
  FList->header()->resizeSection(0, 150);
  FList->setIconSize(QSize(16, 16));
  FList->setProperty("winlist", true);

  // StatusBar2: ogółem + po jednym panelu na rodzaj akcji
  if (QWidget * bar = findChild<QWidget *>("StatusBar2"))
  {
    auto * h = new QHBoxLayout(bar);
    h->setContentsMargins(2, 0, 2, 0);
    h->setSpacing(0);
    for (int i = 0; i <= SyncItem::DeleteLocal; ++i)
    {
      auto * icon = new QLabel(bar);
      icon->setPixmap(actionIcon(SyncItem::Action(i)).pixmap(16, 16));
      auto * l = new QLabel(bar);
      l->setMinimumWidth(60);
      l->setToolTip(i == 0 ? QString() : SyncItem::actionText(SyncItem::Action(i)));
      h->addWidget(icon);
      h->addWidget(l, 1);
      FStatus << l;
    }
  }

  auto button = [this](const char * name) { return findChild<QPushButton *>(QString::fromLatin1(name)); };
  connect(button("CheckButton"), &QPushButton::clicked, this, [this] { setChecked(false, true); });
  connect(button("UncheckButton"), &QPushButton::clicked, this, [this] { setChecked(false, false); });
  connect(button("CheckAllButton"), &QPushButton::clicked, this, [this] { setChecked(true, true); });
  connect(button("UncheckAllButton"), &QPushButton::clicked, this, [this] { setChecked(true, false); });
  connect(button("ReverseButton"), &QPushButton::clicked, this, &SynchronizeChecklistDialog::reverseSelected);
  button("HelpButton")->setEnabled(false);
  connect(button("MoveButton"), &QPushButton::clicked, this, &SynchronizeChecklistDialog::moveSelected);
  // Narzędzia (ToolsPopupMenu): Oblicz, Oblicz wszystkie, Znajdź kandydata do przeniesienia
  auto * tools = new QMenu(this);
  tools->setObjectName("ToolsPopupMenu");
  tools->addAction(tr("C&alculate"), this, [this] { calculateSize(false); })->setObjectName("CalculateSizeAction");
  tools->addAction(tr("Calc&ulate All"), this, [this] { calculateSize(true); })->setObjectName("CalculateSizeAllAction");
  tools->addSeparator();
  tools->addAction(tr("&Find Move Candidate"), this, &SynchronizeChecklistDialog::findMoveCandidate)
    ->setObjectName("FindMoveCandidateAction");
  button("ToolsMenuButton")->setMenu(tools);
  connect(tools, &QMenu::aboutToShow, this, &SynchronizeChecklistDialog::updateActions);
  connect(FList, &QTreeWidget::itemSelectionChanged, this, &SynchronizeChecklistDialog::updateActions);
  connect(FList, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem * row, int column) {
    if (FFilling || column != 0)
      return;
    const int i = row->data(0, Qt::UserRole).toInt();
    FItems[i].Checked = row->checkState(0) == Qt::Checked;
    updateStatus();
  });
  // Kliknięcie w kolumnę akcji odwraca kierunek (SYNCHRONIZE_CHECKLIST_REVERSE)
  connect(FList, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem * row, int column) {
    if (column != 4)
      return;
    const int i = row->data(0, Qt::UserRole).toInt();
    FItems[i].Act = SyncItem::reversed(FItems[i].Act, FItems[i].HasLocal, FItems[i].HasRemote);
    updateRow(i);
    updateStatus();
  });
  fill();
  updateActions();
}

void SynchronizeChecklistDialog::setHandlers(const Handlers & handlers)
{
  FHandlers = handlers;
  // Polecenia (CustomCommandsButton2): menu poleceń porównujących plik lokalny ze zdalnym
  auto * commands = new QMenu(this);
  for (const CustomCommandType & cc : std::as_const(FHandlers.Commands))
    commands->addAction(cc.Name, this, [this, cc] {
      QStringList local, remote;
      for (int i : selectedIndexes())
      {
        local << FItems[i].localPath();
        remote << FItems[i].remotePath();
      }
      if (FHandlers.RunCommand)
        FHandlers.RunCommand(cc, local, remote);
    });
  findChild<QPushButton *>("CustomCommandsButton2")->setMenu(commands);
  updateActions();
}

QList<int> SynchronizeChecklistDialog::selectedIndexes() const
{
  QList<int> r;
  for (QTreeWidgetItem * row : FList->selectedItems())
    r << row->data(0, Qt::UserRole).toInt();
  std::sort(r.begin(), r.end());
  return r;
}

// TSynchronizeChecklistDialog::UpdateControls – stan Przenieś/Polecenia/Narzędzia
static bool isTransferNew(SyncItem::Action a) { return a == SyncItem::UploadNew || a == SyncItem::DownloadNew; }
static SyncItem::Action oppositeMove(SyncItem::Action a)
{
  switch (a)
  {
    case SyncItem::UploadNew: return SyncItem::DeleteRemote;
    case SyncItem::DownloadNew: return SyncItem::DeleteLocal;
    case SyncItem::DeleteRemote: return SyncItem::UploadNew;
    case SyncItem::DeleteLocal: return SyncItem::DownloadNew;
    default: return SyncItem::None;
  }
}

void SynchronizeChecklistDialog::updateActions()
{
  const QList<int> sel = selectedIndexes();
  // Przenieś: dokładnie dwie przeciwne akcje (nowy po jednej stronie, zbędny po drugiej) tego samego rodzaju
  bool move = false;
  if (sel.size() == 2 && FHandlers.Move)
  {
    const SyncItem & a = FItems[sel[0]];
    const SyncItem & b = FItems[sel[1]];
    move = oppositeMove(a.Act) == b.Act && a.Act != SyncItem::None && a.IsDir == b.IsDir;
  }
  findChild<QPushButton *>("MoveButton")->setEnabled(move);
  // Polecenia: tylko pozycje obecne po obu stronach (aktualizacje)
  bool anyBoth = false, anyNonBoth = false;
  for (int i : sel)
    (FItems[i].Act == SyncItem::UploadUpdate || FItems[i].Act == SyncItem::DownloadUpdate ? anyBoth : anyNonBoth) = true;
  findChild<QPushButton *>("CustomCommandsButton2")->setEnabled(!FHandlers.Commands.isEmpty() && anyBoth && !anyNonBoth);
  bool anyDir = false, anyDirAll = false;
  for (int i : sel) anyDir |= FItems[i].IsDir;
  for (const SyncItem & it : std::as_const(FItems)) anyDirAll |= it.IsDir;
  if (auto * a = findChild<QAction *>("CalculateSizeAction")) a->setEnabled(anyDir && FHandlers.DirectorySize);
  if (auto * a = findChild<QAction *>("CalculateSizeAllAction")) a->setEnabled(anyDirAll && FHandlers.DirectorySize);
  if (auto * a = findChild<QAction *>("FindMoveCandidateAction"))
  {
    bool any = false;
    for (const SyncItem & it : std::as_const(FItems))
      any |= isTransferNew(it.Act) || it.Act == SyncItem::DeleteRemote || it.Act == SyncItem::DeleteLocal;
    a->setEnabled(any);
  }
}

// MoveActionExecute: przeniesienie pliku/katalogu po stronie, z której byłby usunięty, w miejsce nowego
void SynchronizeChecklistDialog::moveSelected()
{
  const QList<int> sel = selectedIndexes();
  if (sel.size() != 2 || !FHandlers.Move)
    return;
  int transfer = sel[0], del = sel[1];
  if (!isTransferNew(FItems[transfer].Act))
    std::swap(transfer, del);
  const SyncItem & t = FItems[transfer];
  const SyncItem & d = FItems[del];
  const bool remote = d.Act == SyncItem::DeleteRemote;
  const QString from = remote ? d.remotePath() : d.localPath();
  const QString to = remote ? (FLocalLocal ? QDir(t.RemoteDir).filePath(t.Name) : FileSystem::join(t.RemoteDir, t.Name))
                            : QDir(t.LocalDir).filePath(t.Name);
  if (!FHandlers.Move(remote, from, to))
    return;
  for (int i : {qMax(transfer, del), qMin(transfer, del)})
    FItems.removeAt(i);
  fill();
  updateActions();
}

// CalculateSizeAction: rozmiar katalogów (nowych – do przesłania w całości)
void SynchronizeChecklistDialog::calculateSize(bool all)
{
  if (!FHandlers.DirectorySize)
    return;
  QList<int> rows;
  if (all)
    for (int i = 0; i < FItems.size(); ++i) rows << i;
  else
    rows = selectedIndexes();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  for (int i : std::as_const(rows))
  {
    SyncItem & it = FItems[i];
    if (!it.IsDir)
      continue;
    if (it.HasLocal)
    {
      const qint64 s = FHandlers.DirectorySize(false, it.localPath());
      if (s >= 0) it.LocalSize = s;
    }
    if (it.HasRemote)
    {
      const qint64 s = FHandlers.DirectorySize(true, it.remotePath());
      if (s >= 0) it.RemoteSize = s;
    }
    updateRow(i);
    FList->topLevelItem(i)->setText(2, it.HasLocal ? DirModel::formatBytes(it.LocalSize) : QString());
    FList->topLevelItem(i)->setText(6, it.HasRemote ? DirModel::formatBytes(it.RemoteSize) : QString());
  }
  QApplication::restoreOverrideCursor();
  updateStatus();
}

// FindMoveCandidateActionExecute: dla pozycji "nowy"/"zbędny" kolejna pozycja przeciwnego rodzaju
// o tym samym rozmiarze (pliki) albo nazwie (katalogi); obie zaznaczone, fokus na kandydacie
void SynchronizeChecklistDialog::findMoveCandidate()
{
  const int n = int(FItems.size());
  if (n == 0)
    return;
  QTreeWidgetItem * cur = FList->currentItem();
  const int start = cur ? cur->data(0, Qt::UserRole).toInt() : 0;
  // Od bieżącej pozycji: pierwsza, która ma kandydata
  for (int k = 0; k < n; ++k)
  {
    const int i = (start + k) % n;
    const SyncItem & a = FItems[i];
    const SyncItem::Action want = oppositeMove(a.Act);
    if (want == SyncItem::None)
      continue;
    const qint64 size = a.HasLocal ? a.LocalSize : a.RemoteSize;
    for (int m = 1; m < n; ++m)
    {
      const int j = (i + m) % n;
      const SyncItem & b = FItems[j];
      if (b.Act != want || b.IsDir != a.IsDir)
        continue;
      const bool match = a.IsDir ? a.Name.compare(b.Name, Qt::CaseInsensitive) == 0
                                 : size == (b.HasLocal ? b.LocalSize : b.RemoteSize);
      if (!match)
        continue;
      FList->clearSelection();
      FList->topLevelItem(i)->setSelected(true);
      FList->topLevelItem(j)->setSelected(true);
      FList->setCurrentItem(FList->topLevelItem(j), 0, QItemSelectionModel::NoUpdate);
      FList->scrollToItem(FList->topLevelItem(j));
      return;
    }
  }
  QApplication::beep();
}

QIcon SynchronizeChecklistDialog::actionIcon(SyncItem::Action a)
{
  switch (a)
  {
    case SyncItem::UploadNew: return QIcon::fromTheme("go-next");
    case SyncItem::UploadUpdate: return QIcon::fromTheme("go-last");
    case SyncItem::DownloadNew: return QIcon::fromTheme("go-previous");
    case SyncItem::DownloadUpdate: return QIcon::fromTheme("go-first");
    case SyncItem::DeleteRemote:
    case SyncItem::DeleteLocal: return QIcon::fromTheme("edit-delete");
    default: return QIcon::fromTheme("emblem-default");
  }
}

void SynchronizeChecklistDialog::fill()
{
  FFilling = true;
  FList->clear();
  for (int i = 0; i < FItems.size(); ++i)
  {
    auto * row = new QTreeWidgetItem(FList);
    row->setData(0, Qt::UserRole, i);
    row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
    row->setIcon(0, DirModel::iconForName(FItems[i].Name, FItems[i].IsDir, false));
    row->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    row->setTextAlignment(6, Qt::AlignRight | Qt::AlignVCenter);
    updateRow(i);
  }
  FFilling = false;
  updateStatus();
}

void SynchronizeChecklistDialog::updateRow(int i)
{
  QTreeWidgetItem * row = FList->topLevelItem(i);
  const SyncItem & it = FItems[i];
  const bool filling = FFilling;
  FFilling = true;
  const QLocale l;
  auto relative = [](const QString & base, const QString & dir) {
    // Katalog względem katalogu synchronizacji (jak w WinSCP: ścieżki podkatalogów)
    return dir == base ? dir : dir;
  };
  auto when = [&l](qint64 t) {
    const QDateTime d = QDateTime::fromSecsSinceEpoch(t);
    return l.toString(d.date(), QLocale::ShortFormat) + " " + d.time().toString("HH:mm:ss");
  };
  row->setText(0, it.Name);
  row->setCheckState(0, it.Checked ? Qt::Checked : Qt::Unchecked);
  row->setText(1, it.HasLocal || it.isDownload() ? relative(FLocalDir, it.LocalDir) : QString());
  row->setText(2, it.HasLocal && !it.IsDir ? DirModel::formatBytes(it.LocalSize) : QString());
  row->setText(3, it.HasLocal ? when(it.LocalTime) : QString());
  row->setIcon(4, actionIcon(it.Act));
  row->setToolTip(4, SyncItem::actionText(it.Act) + "\n" + tr("Click to reverse"));
  row->setText(5, it.HasRemote || it.isUpload() ? relative(FRemoteDir, it.RemoteDir) : QString());
  row->setText(6, it.HasRemote && !it.IsDir ? DirModel::formatBytes(it.RemoteSize) : QString());
  row->setText(7, it.HasRemote ? when(it.RemoteTime) : QString());
  FFilling = filling;
}

// StatusBar2DrawPanel: SYNCHRONIZE_SELECTED_ACTIONS "%s of %s|N/A" (+ rozmiar)
void SynchronizeChecklistDialog::updateStatus()
{
  const int n = SyncItem::DeleteLocal + 1;
  QVector<int> total(n, 0), checked(n, 0);
  QVector<qint64> size(n, 0);
  for (const SyncItem & it : std::as_const(FItems))
  {
    for (int a : {0, int(it.Act)})
    {
      ++total[a];
      if (it.Checked)
      {
        ++checked[a];
        size[a] += it.transferSize();
      }
    }
  }
  const QLocale l;
  for (int a = 0; a < n && a < FStatus.size(); ++a)
  {
    bool possible = total[a] > 0 || a == 0;
    if (!possible)
      switch (a)
      {
        case SyncItem::UploadNew:
        case SyncItem::UploadUpdate:
          possible = (FParams.Mode != SyncParams::Local) && (a == SyncItem::UploadUpdate || !FParams.Timestamp);
          break;
        case SyncItem::DownloadNew:
        case SyncItem::DownloadUpdate:
          possible = (FParams.Mode != SyncParams::Remote) && (a == SyncItem::DownloadUpdate || !FParams.Timestamp);
          break;
        case SyncItem::DeleteRemote: possible = FParams.Mode == SyncParams::Remote && !FParams.Timestamp; break;
        case SyncItem::DeleteLocal: possible = FParams.Mode == SyncParams::Local && !FParams.Timestamp; break;
      }
    QString text = possible ? tr("%1 of %2").arg(l.toString(checked[a]), l.toString(total[a])) : tr("N/A");
    const bool sizeIrrelevant = a == SyncItem::DeleteRemote || a == SyncItem::DeleteLocal;
    if (possible && checked[a] > 0 && !sizeIrrelevant && (a == 0 || size[a] > 0))
      text += QString(" (%1)").arg(DirModel::formatBytes(size[a]));
    FStatus[a]->setText(text);
    FStatus[a]->setEnabled(possible);
  }
  if (QPushButton * ok = findChild<QPushButton *>("OkButton"))
    ok->setEnabled(checked[0] > 0);
}

void SynchronizeChecklistDialog::setChecked(bool all, bool on)
{
  FFilling = true;
  for (int r = 0; r < FList->topLevelItemCount(); ++r)
  {
    QTreeWidgetItem * row = FList->topLevelItem(r);
    if (!all && !row->isSelected())
      continue;
    FItems[row->data(0, Qt::UserRole).toInt()].Checked = on;
    row->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
  }
  FFilling = false;
  updateStatus();
}

void SynchronizeChecklistDialog::reverseSelected()
{
  for (QTreeWidgetItem * row : FList->selectedItems())
  {
    const int i = row->data(0, Qt::UserRole).toInt();
    FItems[i].Act = SyncItem::reversed(FItems[i].Act, FItems[i].HasLocal, FItems[i].HasRemote);
    FItems[i].Checked = true;
    updateRow(i);
  }
  updateStatus();
}
