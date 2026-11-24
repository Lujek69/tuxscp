// SPDX-License-Identifier: GPL-3.0-or-later
#include "syncdialogs.h"
#include "config.h"
#include "dfmform.h"
#include "dirmodel.h"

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
  c<QWidget>("TransferSettingsButton")->setEnabled(false);
  c<QWidget>("HelpButton")->setEnabled(false);
  FCanChecksum = canChecksum;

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

// TFullSynchronizeDialog::UpdateControls – niedozwolone kombinacje (komentarze przy sp* w Terminal.h)
void FullSynchronizeDialog::updateControls()
{
  const bool both = c<QRadioButton>("SynchronizeBothButton")->isChecked();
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
  FList->setStyleSheet("QHeaderView::section { background: white; border: none; border-right: 1px solid #e5e5e5;"
                       "  padding: 2px 5px; height: 21px; }");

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
  for (const char * n : {"HelpButton", "CustomCommandsButton2", "ToolsMenuButton", "MoveButton"})
    if (QPushButton * b = button(n))
    {
      b->setEnabled(false);
      b->setToolTip(tr("Not supported yet"));
    }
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
