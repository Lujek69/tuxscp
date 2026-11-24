// SPDX-License-Identifier: GPL-3.0-or-later
#include "findfiles.h"
#include "config.h"
#include "dfmform.h"
#include "dirmodel.h"
#include "editmask.h"
#include "filemasks.h"
#include "remotefilesystem.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>

namespace {

enum { PathRole = Qt::UserRole, SizeRole, TimeRole, DirRole };

// Sortowanie: katalogi razem, rozmiar i czas liczbowo (FileView2Compare)
class ResultItem : public QTreeWidgetItem
{
public:
  using QTreeWidgetItem::QTreeWidgetItem;
  bool operator<(const QTreeWidgetItem & o) const override
  {
    const int col = treeWidget() ? treeWidget()->sortColumn() : 0;
    if (col == 2)
      return data(0, SizeRole).toLongLong() < o.data(0, SizeRole).toLongLong();
    if (col == 3)
      return data(0, TimeRole).toLongLong() < o.data(0, TimeRole).toLongLong();
    return QString::compare(text(col), o.text(col), Qt::CaseInsensitive) < 0;
  }
};

QString sizeText(qint64 size)
{
  switch (config().FormatSizeBytes)
  {
    case 0: return QLocale().toString(size);
    case 2: return DirModel::formatBytes(size);
    default: return DirModel::formatKilobytes(size);
  }
}

} // namespace

FileFindDialog::FileFindDialog(QWidget * parent, RemoteFileSystem * fs) : QDialog(parent)
{
  setAttribute(Qt::WA_DeleteOnClose, false);
  DfmForm::build(this, ":/forms/FileFind.json");
  setSizeGripEnabled(true);
  setWindowFlag(Qt::WindowMaximizeButtonHint, true);
  setWindowFlag(Qt::WindowMinimizeButtonHint, true);
  FView = findChild<QTreeWidget *>("FileView2");
  FView->setSelectionMode(QAbstractItemView::ExtendedSelection);
  FView->setSortingEnabled(true);
  FView->sortByColumn(-1, Qt::AscendingOrder);   // NoSort, dopóki użytkownik nie kliknie nagłówka
  FView->setContextMenuPolicy(Qt::CustomContextMenu);
  FView->header()->setSortIndicatorShown(true);

  // TStatusBar (SimplePanel)
  auto * bar = findChild<QWidget *>("StatusBar");
  auto * barLayout = new QHBoxLayout(bar);
  barLayout->setContentsMargins(4, 0, 4, 0);
  FStatus = new QLabel(bar);
  barLayout->addWidget(FStatus);

  // Animacja wyszukiwania (FFrameAnimation) – statyczna ikona
  if (auto * anim = findChild<QWidget *>("AnimationPaintBox"))
  {
    auto * l = new QLabel(anim);
    l->setPixmap(QIcon::fromTheme("system-search").pixmap(32, 32));
    l->resize(32, 32);
  }
  EditMask::installHint(findChild<QLabel *>("MaskHintText"), true);
  findChild<QWidget *>("HelpButton")->setEnabled(false);
  for (const char * n : {"MaskEdit", "RemoteDirectoryEdit"})
  {
    auto * c = findChild<QComboBox *>(n);
    c->setEditable(true);
    c->setInsertPolicy(QComboBox::NoInsert);
    connect(c, &QComboBox::editTextChanged, this, &FileFindDialog::updateControls);
  }
  if (auto * l = findChild<QLabel *>("MaskLabel")) l->setBuddy(findChild<QWidget *>("MaskEdit"));
  if (auto * l = findChild<QLabel *>("RemoteDirectoryLabel")) l->setBuddy(findChild<QWidget *>("RemoteDirectoryEdit"));

  auto action = [this](const QString & text, QKeySequence key, const char * button) {
    auto * a = new QAction(text, this);
    if (!key.isEmpty())
    {
      a->setShortcut(key);
      a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    }
    FView->addAction(a);
    if (button)
      if (auto * b = findChild<QPushButton *>(button))
      {
        if (b->text().isEmpty()) b->setText(text);
        connect(b, &QPushButton::clicked, a, &QAction::trigger);
        connect(a, &QAction::changed, b, [a, b] { b->setEnabled(a->isEnabled()); });
      }
    return a;
  };
  // Podpisy akcji z FileFind.dfm (ActionList)
  FFocusAction = action(tr("Fo&cus"), {}, "FocusButton");
  FEditAction = action(tr("&Edit"), QKeySequence(Qt::Key_F4), "EditButton");
  FDownloadAction = action(tr("Down&load..."), QKeySequence(Qt::Key_F5), "DownloadButton");
  FDeleteAction = action(tr("&Delete"), QKeySequence(Qt::Key_Delete), "DeleteButton");
  FSelectAllAction = action(tr("Select &All"), QKeySequence(Qt::CTRL | Qt::Key_A), nullptr);
  FCopyAction = action(tr("&Copy Results"), QKeySequence(Qt::CTRL | Qt::Key_C), "CopyButton");
  connect(FFocusAction, &QAction::triggered, this, &FileFindDialog::focusFile);
  connect(FEditAction, &QAction::triggered, this, [this] {
    if (OnEditFiles) OnEditFiles(selectedPaths(true));
  });
  connect(FDownloadAction, &QAction::triggered, this, [this] {
    if (OnDownloadFiles) OnDownloadFiles(selectedPaths());
  });
  connect(FDeleteAction, &QAction::triggered, this, &FileFindDialog::deleteFiles);
  connect(FSelectAllAction, &QAction::triggered, FView, &QTreeWidget::selectAll);
  connect(FCopyAction, &QAction::triggered, this, &FileFindDialog::copyResults);
  connect(FView, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint & pos) {
    QMenu m(this);
    m.addAction(FFocusAction);
    m.addSeparator();
    m.addAction(FEditAction);
    m.addAction(FDownloadAction);
    m.addAction(FDeleteAction);
    m.addSeparator();
    m.addAction(FSelectAllAction);
    m.addSeparator();
    m.addAction(FCopyAction);
    m.exec(FView->viewport()->mapToGlobal(pos));
  });
  connect(FView, &QTreeWidget::itemDoubleClicked, this, &FileFindDialog::focusFile);
  connect(FView, &QTreeWidget::itemSelectionChanged, this, &FileFindDialog::updateControls);
  connect(FView, &QTreeWidget::currentItemChanged, this, &FileFindDialog::updateControls);
  connect(findChild<QPushButton *>("StartStopButton"), &QPushButton::clicked, this, &FileFindDialog::startStop);
  connect(findChild<QPushButton *>("MaskButton"), &QPushButton::clicked, this, &FileFindDialog::editMask);
  init(fs, QString());
}

void FileFindDialog::init(RemoteFileSystem * fs, const QString & directory)
{
  if (FFs != fs)
  {
    if (FFs)
      disconnect(FFs, nullptr, this, nullptr);
    FFs = fs;
    FSessionName = fs ? fs->session().sessionName() : QString();
    FView->clear();
    FState = Init;
    if (fs)
    {
      connect(fs, &RemoteFileSystem::findingIn, this, &FileFindDialog::onFindingIn);
      connect(fs, &RemoteFileSystem::filesFound, this, &FileFindDialog::onFound);
      connect(fs, &RemoteFileSystem::findFinished, this, &FileFindDialog::onFinished);
      connect(fs, &FileSystem::operationFinished, this, [this](int id, const QString & error) {
        if (id != FDeleteId)
          return;
        // FileDeleteFinished: usunięte pozycje znikają z wyników
        FDeleteId = 0;
        if (error.isEmpty())
          for (int i = FView->topLevelItemCount() - 1; i >= 0; --i)
            if (FDeleting.contains(FView->topLevelItem(i)->data(0, PathRole).toString()))
              delete FView->takeTopLevelItem(i);
        else
          QMessageBox::critical(this, tr("Error"), error);
        FDeleting.clear();
        updateControls();
      });
    }
    findChild<QWidget *>("MaskEdit")->setFocus();
  }
  findChild<QComboBox *>("MaskEdit")->setEditText(config().SelectMask);
  if (!directory.isEmpty())
  {
    QString d = directory;
    while (d.size() > 1 && d.endsWith('/')) d.chop(1);
    findChild<QComboBox *>("RemoteDirectoryEdit")->setEditText(d);
  }
  updateControls();
}

void FileFindDialog::updateControls()
{
  const bool isFinding = finding();
  // FIND_FILE_TITLE / FIND_FILE_FINDING + TitleSeparator + nazwa sesji
  setWindowTitle((isFinding ? tr("Finding ...") : tr("Find")) + " - " + FSessionName);
  auto * startStop = findChild<QPushButton *>("StartStopButton");
  const QString dir = findChild<QComboBox *>("RemoteDirectoryEdit")->currentText();
  startStop->setText(isFinding ? tr("&Stop") : tr("&Start"));
  startStop->setEnabled(isFinding || (!dir.isEmpty() && FFs));
  findChild<QGroupBox *>("FilterGroup")->setEnabled(!isFinding);
  const int sel = int(FView->selectedItems().size());
  FFocusAction->setEnabled(FView->currentItem() != nullptr);
  const bool ops = !isFinding && sel > 0 && FDeleteId == 0;
  FDeleteAction->setEnabled(ops);
  FDownloadAction->setEnabled(ops);
  FEditAction->setEnabled(ops);
  FCopyAction->setEnabled(FView->topLevelItemCount() > 0);
  FSelectAllAction->setEnabled(sel < FView->topLevelItemCount());
  switch (FState)
  {
    case Init: FStatus->clear(); break;
    case Finding:
    case Aborting:
      FStatus->setText(FFindingIn.isEmpty() ? QString() : tr("Searching in %1").arg(FFindingIn));
      break;
    case Aborted: FStatus->setText(tr("Aborted.")); break;
    case Done: FStatus->setText(tr("Done.")); break;
  }
  // Domyślny przycisk: "Pokaż" przy fokusie na liście wyników, inaczej Start/Stop
  const bool focusDefault = FView->hasFocus() && FState != Init;
  findChild<QPushButton *>("FocusButton")->setDefault(focusDefault);
  startStop->setDefault(!focusDefault);
}

void FileFindDialog::startStop()
{
  if (finding())
    stop();
  else
  {
    FView->clear();
    start();
  }
}

void FileFindDialog::start()
{
  if (!FFs)
    return;
  auto * maskEdit = findChild<QComboBox *>("MaskEdit");
  QString error;
  if (!FileMasks(maskEdit->currentText()).isValid(&error))
  {
    QMessageBox::critical(this, tr("Error"), error);
    maskEdit->setFocus();
    return;
  }
  // SaveToHistory
  for (QComboBox * c : {maskEdit, findChild<QComboBox *>("RemoteDirectoryEdit")})
  {
    const QString t = c->currentText();
    const int i = c->findText(t);
    if (i >= 0) c->removeItem(i);
    c->insertItem(0, t);
    c->setEditText(t);
  }
  config().SelectMask = maskEdit->currentText();
  QString dir = findChild<QComboBox *>("RemoteDirectoryEdit")->currentText().trimmed();
  while (dir.size() > 1 && dir.endsWith('/')) dir.chop(1);
  FDirectory = dir == "/" ? QString() : dir;
  FState = Finding;
  FClosePending = false;
  FFindingIn.clear();
  if (findChild<QGroupBox *>("FilterGroup")->isAncestorOf(focusWidget()))
    FView->setFocus();
  FId = FFs->findFiles(dir, maskEdit->currentText());
  updateControls();
}

void FileFindDialog::stop()
{
  FState = Aborting;
  if (FFs)
    FFs->cancelTransfer(FId);
  updateControls();
}

void FileFindDialog::onFindingIn(int id, const QString & dir)
{
  if (id != FId || !finding())
    return;
  FFindingIn = dir;
  updateControls();
}

// FileFound: nazwa (katalog z "/"), katalog względny ".", rozmiar, data
void FileFindDialog::onFound(int id, const QString & dir, const QVector<RemoteEntry> & entries)
{
  if (id != FId)
    return;
  QString rel = dir == "/" ? QString() : dir;
  rel = "." + rel.mid(FDirectory.size()) + "/";
  for (const RemoteEntry & e : entries)
  {
    auto * item = new ResultItem;
    const QString full = (dir == "/" ? QString() : dir) + '/' + e.Name;
    item->setText(0, e.IsDir ? e.Name + '/' : e.Name);
    item->setIcon(0, DirModel::iconForName(e.Name, e.IsDir, e.IsLink));
    item->setText(1, rel);
    item->setText(2, e.IsDir ? QString() : sizeText(e.Size));
    const QDateTime t = QDateTime::fromSecsSinceEpoch(e.MTime).toLocalTime();
    item->setText(3, e.MTimePrecision >= 2 ? QLocale().toString(t.date(), QLocale::ShortFormat)
                                           : QLocale().toString(t.date(), QLocale::ShortFormat) + " " +
                                               t.time().toString(e.MTimePrecision == 1 ? "HH:mm" : "HH:mm:ss"));
    item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
    item->setData(0, PathRole, full);
    item->setData(0, SizeRole, e.IsDir ? -1 : e.Size);
    item->setData(0, TimeRole, e.MTime);
    item->setData(0, DirRole, e.IsDir);
    FView->addTopLevelItem(item);
  }
  updateControls();
}

void FileFindDialog::onFinished(int id, const QString & error, bool canceled)
{
  if (id != FId)
    return;
  FFindingIn.clear();
  FState = canceled || FState == Aborting ? Aborted : Done;
  updateControls();
  if (!error.isEmpty())
    QMessageBox::critical(this, tr("Error"), error);
  if (!FFocusPath.isEmpty())
  {
    const QString p = FFocusPath;
    FFocusPath.clear();
    if (OnFocusFile) OnFocusFile(p);
  }
  if (FClosePending)
  {
    FClosePending = false;
    close();
  }
}

QStringList FileFindDialog::selectedPaths(bool filesOnly) const
{
  QStringList out;
  for (int i = 0; i < FView->topLevelItemCount(); ++i)
  {
    QTreeWidgetItem * item = FView->topLevelItem(i);
    if (item->isSelected() && !(filesOnly && item->data(0, DirRole).toBool()))
      out << item->data(0, PathRole).toString();
  }
  return out;
}

void FileFindDialog::focusFile()
{
  QTreeWidgetItem * item = FView->currentItem();
  if (!item)
    return;
  const QString path = item->data(0, PathRole).toString();
  if (finding())
  {
    FFocusPath = path;
    stop();
  }
  else if (OnFocusFile)
    OnFocusFile(path);
}

void FileFindDialog::deleteFiles()
{
  const QStringList paths = selectedPaths();
  if (paths.isEmpty() || !FFs)
    return;
  if (config().ConfirmDeleting)
  {
    const QString name = paths.first().mid(paths.first().lastIndexOf('/') + 1);
    const QString text = paths.size() == 1 ? tr("Are you sure you want to delete file '%1'?").arg(name)
                                           : tr("Are you sure you want to delete %1 selected files?").arg(paths.size());
    if (QMessageBox::question(this, tr("Confirm"), text, QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
      return;
  }
  FDeleting = paths;
  FDeleteId = FFs->remove(paths);
  updateControls();
}

void FileFindDialog::copyResults()
{
  QStringList lines;
  for (int i = 0; i < FView->topLevelItemCount(); ++i)
    lines << FView->topLevelItem(i)->data(0, PathRole).toString();
  QApplication::clipboard()->setText(lines.join('\n') + (lines.isEmpty() ? "" : "\n"));
}

void FileFindDialog::editMask()
{
  auto * edit = findChild<QComboBox *>("MaskEdit");
  QString mask = edit->currentText();
  if (EditMask::edit(this, mask))
    edit->setEditText(mask);
}

void FileFindDialog::closeEvent(QCloseEvent * e)
{
  // FormCloseQuery: najpierw zatrzymaj wyszukiwanie, zamknij po jego zakończeniu
  if (finding())
  {
    stop();
    FClosePending = true;
    e->ignore();
    return;
  }
  config().save();
  QDialog::closeEvent(e);
}

void FileFindDialog::reject()
{
  if (finding())
  {
    stop();
    FClosePending = true;
    return;
  }
  config().save();
  QDialog::reject();
}
