// SPDX-License-Identifier: GPL-3.0-or-later
#include "bookmarkdialogs.h"
#include "config.h"
#include "customcommand.h"
#include "customdialog.h"
#include "dfmform.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QFileDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("BookmarkDialogs", s); }

QListWidgetItem * findDir(QListWidget * l, const QString & d)
{
  for (int i = 0; i < l->count(); ++i)
    if (l->item(i)->data(Qt::UserRole).toString() == d)
      return l->item(i);
  return nullptr;
}

QString stripSlash(QString d)
{
  while (d.size() > 1 && d.endsWith('/'))
    d.chop(1);
  return d;
}

// "Dodać katalog '%s' do zakładek?" z polem "Dodaj do wspólnych zakładek" (DoOpenDirectoryDialog)
bool confirmAddBookmark(QWidget * parent, const QString & dir)
{
  QMessageBox box(QMessageBox::Question, QCoreApplication::applicationName(),
                  "<b>" + tr("Add directory '%1' to bookmarks?").arg(dir).toHtmlEscaped() + "</b>",
                  QMessageBox::Ok | QMessageBox::Cancel, parent);
  auto * shared = new QCheckBox(QString(tr("Add to &shared bookmarks")));
  shared->setChecked(config().UseSharedBookmarks);
  box.setCheckBox(shared);
  if (box.exec() != QMessageBox::Ok)
    return false;
  config().UseSharedBookmarks = shared->isChecked();
  return true;
}

// LoadDialogImage(Image, L"Open folder")
void setDialogImage(QWidget * dialog, const char * icon)
{
  if (auto * image = dialog->findChild<QLabel *>("Image"))
    image->setPixmap(QIcon::fromTheme(icon).pixmap(32, 32));
}

} // namespace

// ---------------------------------------------------------------------------
OpenDirectoryDialog::OpenDirectoryDialog(QWidget * parent, const QString & sessionKey, bool remote, bool addBookmark,
                                         const QString & directory)
  : QDialog(parent), FSessionKey(sessionKey), FRemote(remote)
{
  DfmForm::build(this, ":/forms/OpenDirectory.json");
  setDialogImage(this, "folder-open");
  setWindowTitle(addBookmark ? tr("Manage bookmarks") : tr("Open directory"));
  findChild<QWidget *>(remote ? "LocalDirectoryEdit" : "RemoteDirectoryEdit")->hide();
  findChild<QWidget *>("LocalDirectoryBrowseButton")->setVisible(!remote);
  findChild<QWidget *>("HelpButton")->setEnabled(false);
  connect(findChild<QPushButton *>("ShortCutSharedBookmarkButton"), &QPushButton::clicked, this, [this] {
    QListWidget * l = list(2);
    if (l->currentRow() < 0)
      return;
    const QString d = l->currentItem()->data(Qt::UserRole).toString();
    for (Bookmark & b : FShared)
      if (b.side(FRemote) == d)
      {
        if (BookmarkDialogs::editShortCut(this, b.ShortCut, FShared, b))
        {
          const int row = l->currentRow();
          fill(2);
          l->setCurrentRow(row);
        }
        break;
      }
  });
  edit()->setEditable(true);
  edit()->setEditText(directory);
  if (auto * label = findChild<QLabel *>("EditLabel"))
    label->setBuddy(edit());

  FSession = Bookmarks::load(sessionKey);
  FShared = Bookmarks::load(Bookmarks::sharedKey());
  fill(1);
  fill(2);
  auto * pages = findChild<QTabWidget *>("PageControl");
  pages->setCurrentWidget(findChild<QWidget *>(config().UseSharedBookmarks ? "SharedBookmarksSheet" : "SessionBookmarksSheet"));

  for (int tag : {1, 2})
  {
    const QString p = tag == 1 ? "Session" : "Shared";
    connect(list(tag), &QListWidget::currentRowChanged, this, [this, tag](int row) {
      if (row >= 0)
        edit()->setEditText(list(tag)->item(row)->data(Qt::UserRole).toString());
      updateControls();
    });
    connect(list(tag), &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    connect(findChild<QPushButton *>("Add" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { add(tag); });
    connect(findChild<QPushButton *>("Remove" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { remove(tag); });
    connect(findChild<QPushButton *>("Up" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { move(tag, -1); });
    connect(findChild<QPushButton *>("Down" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { move(tag, 1); });
  }
  connect(edit(), &QComboBox::editTextChanged, this, [this] { selectMatching(); updateControls(); });
  connect(findChild<QPushButton *>("LocalDirectoryBrowseButton"), &QPushButton::clicked, this, [this] {
    const QString d = QFileDialog::getExistingDirectory(this, QString(), this->directory());
    if (!d.isEmpty()) edit()->setEditText(d);
  });
  // ModalResult przycisków podpina DfmForm; przełącznik musi najpierw ustawić FSwitch
  disconnect(findChild<QPushButton *>("SwitchButton"), &QPushButton::clicked, this, nullptr);
  connect(findChild<QPushButton *>("SwitchButton"), &QPushButton::clicked, this, [this] {
    config().UseLocationProfiles = true;
    FSwitch = true;
    reject();
  });
  connect(this, &QDialog::finished, this, [this] {
    Bookmarks::save(FSessionKey, FSession);
    Bookmarks::save(Bookmarks::sharedKey(), FShared);
    config().UseSharedBookmarks = findChild<QTabWidget *>("PageControl")->currentWidget() == findChild<QWidget *>("SharedBookmarksSheet");
    config().save();
  });
  if (addBookmark)
    add(config().UseSharedBookmarks ? 2 : 1);
  selectMatching();
  updateControls();
}

QComboBox * OpenDirectoryDialog::edit() const
{
  return findChild<QComboBox *>(FRemote ? "RemoteDirectoryEdit" : "LocalDirectoryEdit");
}

QListWidget * OpenDirectoryDialog::list(int tag) const
{
  return findChild<QListWidget *>(tag == 1 ? "SessionBookmarksList" : "SharedBookmarksList");
}

QString OpenDirectoryDialog::directory() const
{
  return stripSlash(edit()->currentText().trimmed());
}

// LoadBookmarks: zakładki z katalogiem tej strony, bez powtórzeń
void OpenDirectoryDialog::fill(int tag)
{
  QListWidget * l = list(tag);
  const QSignalBlocker b(l);
  l->clear();
  for (const Bookmark & bm : std::as_const(bookmarks(tag)))
  {
    const QString d = bm.side(FRemote);
    if (d.isEmpty() || findDir(l, d))
      continue;
    // BookmarkText: "katalog (skrót)"
    auto * item = new QListWidgetItem(bm.ShortCut ? QString("%1 (%2)").arg(d, CustomCommand::shortCutText(bm.ShortCut)) : d, l);
    item->setData(Qt::UserRole, d);
  }
}

void OpenDirectoryDialog::add(int tag)
{
  const QString d = directory();
  QListWidget * l = list(tag);
  if (d.isEmpty() || findDir(l, d))
    return;
  Bookmark b;
  b.Name = d;
  (FRemote ? b.Remote : b.Local) = d;
  // Przed zaznaczoną zakładką (InsertBefore), inaczej na końcu
  QList<Bookmark> & list = bookmarks(tag);
  int at = int(list.size());
  if (l->currentRow() >= 0)
  {
    const QString before = l->currentItem()->data(Qt::UserRole).toString();
    for (int i = 0; i < list.size(); ++i)
      if (list[i].side(FRemote) == before) { at = i; break; }
  }
  list.insert(at, b);
  fill(tag);
  findChild<QTabWidget *>("PageControl")->setCurrentWidget(findChild<QWidget *>(tag == 1 ? "SessionBookmarksSheet" : "SharedBookmarksSheet"));
  selectMatching();
  updateControls();
}

void OpenDirectoryDialog::remove(int tag)
{
  QListWidget * l = list(tag);
  if (l->currentRow() < 0)
    return;
  const QString d = l->currentItem()->data(Qt::UserRole).toString();
  QList<Bookmark> & list = bookmarks(tag);
  for (int i = 0; i < list.size(); ++i)
    if (list[i].side(FRemote) == d)
    {
      // Zakładka z obiema stronami (profil lokalizacji) traci tylko tę stronę
      (FRemote ? list[i].Remote : list[i].Local).clear();
      if (list[i].Local.isEmpty() && list[i].Remote.isEmpty())
        list.removeAt(i);
      break;
    }
  const int row = l->currentRow();
  fill(tag);
  l->setCurrentRow(qMin(row, l->count() - 1));
  updateControls();
}

void OpenDirectoryDialog::move(int tag, int delta)
{
  QListWidget * l = list(tag);
  const int row = l->currentRow(), dest = row + delta;
  if (row < 0 || dest < 0 || dest >= l->count())
    return;
  QList<Bookmark> & list = bookmarks(tag);
  auto index = [&](int r) {
    const QString d = l->item(r)->data(Qt::UserRole).toString();
    for (int i = 0; i < list.size(); ++i)
      if (list[i].side(FRemote) == d) return i;
    return -1;
  };
  const int a = index(row), b = index(dest);
  if (a < 0 || b < 0)
    return;
  list.move(a, b);
  fill(tag);
  l->setCurrentRow(dest);
  updateControls();
}

void OpenDirectoryDialog::selectMatching()
{
  for (int tag : {1, 2})
  {
    QListWidget * l = list(tag);
    const QSignalBlocker b(l);
    l->setCurrentItem(findDir(l, directory()));
  }
}

void OpenDirectoryDialog::updateControls()
{
  findChild<QWidget *>("OKBtn")->setEnabled(!directory().isEmpty());
  for (int tag : {1, 2})
  {
    const QString p = tag == 1 ? "Session" : "Shared";
    QListWidget * l = list(tag);
    findChild<QWidget *>("Add" + p + "BookmarkButton")->setEnabled(!directory().isEmpty() &&
                                                                    !findDir(l, directory()));
    findChild<QWidget *>("Remove" + p + "BookmarkButton")->setEnabled(l->currentRow() >= 0);
    findChild<QWidget *>("Up" + p + "BookmarkButton")->setEnabled(l->currentRow() > 0);
    findChild<QWidget *>("Down" + p + "BookmarkButton")->setEnabled(l->currentRow() >= 0 && l->currentRow() < l->count() - 1);
  }
  findChild<QWidget *>("ShortCutSharedBookmarkButton")->setEnabled(list(2)->currentRow() >= 0);
}

// ---------------------------------------------------------------------------
LocationProfilesDialog::LocationProfilesDialog(QWidget * parent, const QString & sessionKey, bool remote, bool addBookmark,
                                               const QString & local, const QString & remoteDir)
  : QDialog(parent), FSessionKey(sessionKey), FRemote(remote)
{
  DfmForm::build(this, ":/forms/LocationProfiles.json");
  setDialogImage(this, "folder-open");
  findChild<QWidget *>("HelpButton")->setEnabled(false);
  connect(findChild<QPushButton *>("ShortCutSharedBookmarkButton"), &QPushButton::clicked, this, [this] {
    if (Bookmark * b = selectedBookmark(2))
      if (BookmarkDialogs::editShortCut(this, b->ShortCut, FShared, *b))
      {
        const Bookmark keep = *b;
        fill(2, &keep);
        updateControls();
      }
  });
  auto * localEdit = findChild<QComboBox *>("LocalDirectoryEdit");
  auto * remoteEdit = findChild<QComboBox *>("RemoteDirectoryEdit");
  localEdit->setEditable(true);
  remoteEdit->setEditable(true);
  localEdit->setEditText(local);
  remoteEdit->setEditText(remoteDir);
  findChild<QLabel *>("LocalDirectoryLabel")->setBuddy(localEdit);
  findChild<QLabel *>("RemoteDirectoryLabel")->setBuddy(remoteEdit);

  FSession = Bookmarks::load(sessionKey);
  FShared = Bookmarks::load(Bookmarks::sharedKey());
  fill(1);
  fill(2);
  findChild<QTabWidget *>("PageControl")->setCurrentWidget(
    findChild<QWidget *>(config().UseSharedBookmarks ? "SharedProfilesSheet" : "SessionProfilesSheet"));

  for (int tag : {1, 2})
  {
    const QString p = tag == 1 ? "Session" : "Shared";
    QTreeWidget * t = tree(tag);
    t->setHeaderHidden(true);
    connect(t, &QTreeWidget::currentItemChanged, this, [this, tag] { itemSelected(tag); });
    connect(t, &QTreeWidget::itemDoubleClicked, this, [this, tag](QTreeWidgetItem * item) {
      if (item && item->data(0, Qt::UserRole).toInt() >= 0) accept();
    });
    connect(findChild<QPushButton *>("Add" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { add(tag, false); });
    connect(findChild<QPushButton *>("Remove" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { remove(tag); });
    connect(findChild<QPushButton *>("Rename" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { rename(tag); });
    connect(findChild<QPushButton *>(p + "BookmarkMoveToButton"), &QPushButton::clicked, this, [this, tag] { moveTo(tag); });
    connect(findChild<QPushButton *>("Up" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { move(tag, -1); });
    connect(findChild<QPushButton *>("Down" + p + "BookmarkButton"), &QPushButton::clicked, this, [this, tag] { move(tag, 1); });
  }
  for (QComboBox * e : {localEdit, remoteEdit})
    connect(e, &QComboBox::editTextChanged, this, [this] { if (!FChanging) { findProfile(); updateControls(); } });
  connect(findChild<QPushButton *>("LocalDirectoryBrowseButton"), &QPushButton::clicked, this, [this, localEdit] {
    const QString d = QFileDialog::getExistingDirectory(this, QString(), localEdit->currentText());
    if (!d.isEmpty()) localEdit->setEditText(d);
  });
  connect(findChild<QTabWidget *>("PageControl"), &QTabWidget::currentChanged, this, &LocationProfilesDialog::updateControls);
  // ModalResult przycisków podpina DfmForm; przełącznik musi najpierw ustawić FSwitch
  disconnect(findChild<QPushButton *>("SwitchButton"), &QPushButton::clicked, this, nullptr);
  connect(findChild<QPushButton *>("SwitchButton"), &QPushButton::clicked, this, [this] {
    config().UseLocationProfiles = false;
    FSwitch = true;
    reject();
  });
  connect(this, &QDialog::finished, this, [this] {
    Bookmarks::save(FSessionKey, FSession);
    Bookmarks::save(Bookmarks::sharedKey(), FShared);
    config().UseSharedBookmarks = currentTag() == 2;
    config().save();
  });
  if (addBookmark)
    add(currentTag(), true);
  else
    findProfile();
  updateControls();
}

QTreeWidget * LocationProfilesDialog::tree(int tag) const
{
  return findChild<QTreeWidget *>(tag == 1 ? "SessionProfilesView" : "SharedProfilesView");
}

int LocationProfilesDialog::currentTag() const
{
  return findChild<QTabWidget *>("PageControl")->currentWidget() == findChild<QWidget *>("SharedProfilesSheet") ? 2 : 1;
}

QString LocationProfilesDialog::local() const { return stripSlash(findChild<QComboBox *>("LocalDirectoryEdit")->currentText().trimmed()); }
QString LocationProfilesDialog::remote() const { return stripSlash(findChild<QComboBox *>("RemoteDirectoryEdit")->currentText().trimmed()); }

Bookmark * LocationProfilesDialog::selectedBookmark(int tag)
{
  QTreeWidgetItem * i = tree(tag)->currentItem();
  const int index = i ? i->data(0, Qt::UserRole).toInt() : -1;
  return index >= 0 && index < bookmarks(tag).size() ? &bookmarks(tag)[index] : nullptr;
}

// Drzewo: foldery (dane -1) z zakładkami, potem zakładki bez folderu – w kolejności listy
void LocationProfilesDialog::fill(int tag, const Bookmark * select, const QString & selectFolder)
{
  QTreeWidget * t = tree(tag);
  const QSignalBlocker b(t);
  t->clear();
  const QList<Bookmark> & list = bookmarks(tag);
  QHash<QString, QTreeWidgetItem *> folders;
  QTreeWidgetItem * current = nullptr;
  for (int i = 0; i < list.size(); ++i)
  {
    const Bookmark & bm = list[i];
    QTreeWidgetItem * parent = nullptr;
    if (!bm.Node.isEmpty())
    {
      parent = folders.value(bm.Node);
      if (!parent)
      {
        parent = new QTreeWidgetItem(t, {bm.Node});
        parent->setData(0, Qt::UserRole, -1);
        parent->setIcon(0, QIcon::fromTheme("folder"));
        folders.insert(bm.Node, parent);
        if (bm.Node == selectFolder) current = parent;
      }
    }
    const QString text = bm.ShortCut ? QString("%1 (%2)").arg(bm.Name, CustomCommand::shortCutText(bm.ShortCut)) : bm.Name;
    auto * item = parent ? new QTreeWidgetItem(parent, {text}) : new QTreeWidgetItem(t, {text});
    item->setData(0, Qt::UserRole, i);
    item->setIcon(0, QIcon::fromTheme("bookmark-new", QIcon::fromTheme("emblem-favorite")));
    item->setToolTip(0, tr("Local: %1\nRemote: %2").arg(bm.Local, bm.Remote));   // BOOKMARK_INFO_TIP
    if (select && bm.Node == select->Node && bm.Name == select->Name) current = item;
  }
  t->expandAll();
  t->setCurrentItem(current);
}

void LocationProfilesDialog::itemSelected(int tag)
{
  if (const Bookmark * b = selectedBookmark(tag))
  {
    FChanging = true;
    findChild<QComboBox *>("LocalDirectoryEdit")->setEditText(b->Local);
    findChild<QComboBox *>("RemoteDirectoryEdit")->setEditText(b->Remote);
    FChanging = false;
  }
  updateControls();
}

// FindProfile: zaznacz profil z dokładnie tymi katalogami
void LocationProfilesDialog::findProfile()
{
  for (int tag : {1, 2})
  {
    const QList<Bookmark> & list = bookmarks(tag);
    const Bookmark * match = nullptr;
    for (const Bookmark & b : list)
      if (stripSlash(b.Local) == local() && stripSlash(b.Remote) == remote())
      {
        match = &b;
        break;
      }
    const QString keepFolder;
    fill(tag, match, keepFolder);
  }
}

// AddAsBookmark: nazwa (TBookmarkNameDialog), przy dodawaniu z Ctrl+B także "wspólne"
bool LocationProfilesDialog::add(int tag, bool initial)
{
  QString name = (!FRemote && !local().isEmpty()) || remote().isEmpty() ? local() : remote();
  QTreeWidgetItem * sel = initial ? nullptr : tree(tag)->currentItem();
  const Bookmark * selBookmark = initial ? nullptr : selectedBookmark(tag);
  const QString node = selBookmark ? selBookmark->Node : sel ? sel->text(0) : QString();
  CustomDialog d(this, tr("Add Location Profile"));
  QComboBox * nameCombo = d.addCombo(tr("Location Profile name:"));
  for (const Bookmark & b : std::as_const(bookmarks(tag)))
    if (b.Node == node) nameCombo->addItem(b.Name);
  nameCombo->setEditText(name);
  QCheckBox * shared = initial ? d.addCheck(tr("Add to &shared bookmarks")) : nullptr;
  if (shared) shared->setChecked(config().UseSharedBookmarks);
  d.Validate = [&] {
    bool numeric = false;
    nameCombo->currentText().toInt(&numeric);
    if (nameCombo->currentText().trimmed().isEmpty() || numeric)
    {
      QMessageBox::critical(&d, tr("Error"), tr("'%1' is not valid Location Profile name.").arg(nameCombo->currentText()));
      return false;
    }
    return true;
  };
  if (d.run() != QDialog::Accepted)
    return false;
  name = nameCombo->currentText().trimmed();
  if (shared)
  {
    tag = shared->isChecked() ? 2 : 1;
    config().UseSharedBookmarks = shared->isChecked();
    findChild<QTabWidget *>("PageControl")->setCurrentWidget(findChild<QWidget *>(tag == 2 ? "SharedProfilesSheet" : "SessionProfilesSheet"));
  }
  QList<Bookmark> & list = bookmarks(tag);
  for (Bookmark & b : list)
    if (b.Node == node && b.Name == name)
    {
      // Istniejąca nazwa: zaktualizuj katalogi
      b.Local = local();
      b.Remote = remote();
      fill(tag, &b);
      updateControls();
      return true;
    }
  Bookmark b{name, node, local(), remote(), 0};
  int at = int(list.size());
  if (selBookmark)
    at = int(selBookmark - list.constData());
  list.insert(at, b);
  fill(tag, &b);
  updateControls();
  return true;
}

void LocationProfilesDialog::remove(int tag)
{
  QTreeWidgetItem * i = tree(tag)->currentItem();
  if (!i)
    return;
  QList<Bookmark> & list = bookmarks(tag);
  if (const Bookmark * b = selectedBookmark(tag))
    list.removeAt(int(b - list.constData()));
  else
  {
    // Folder: z potwierdzeniem, razem z profilami (DELETE_BOOKMARK_FOLDER)
    if (QMessageBox::question(this, QCoreApplication::applicationName(), tr("Delete selected Location Profile folder?"),
                              QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok)
      return;
    const QString node = i->text(0);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Bookmark & b) { return b.Node == node; }), list.end());
  }
  fill(tag);
  updateControls();
}

void LocationProfilesDialog::rename(int tag)
{
  QTreeWidgetItem * i = tree(tag)->currentItem();
  if (!i)
    return;
  Bookmark * b = selectedBookmark(tag);
  CustomDialog d(this, b ? tr("Rename") : tr("Rename"));
  QLineEdit * e = d.addEdit(b ? tr("Location Profile name:") : tr("New folder name:"), false);
  e->setText(b ? b->Name : i->text(0));
  if (d.run() != QDialog::Accepted || e->text().trimmed().isEmpty())
    return;
  const QString name = e->text().trimmed();
  if (b)
  {
    b->Name = name;
    fill(tag, b);
  }
  else
  {
    const QString old = i->text(0);
    for (const Bookmark & x : std::as_const(bookmarks(tag)))
      if (x.Node == name && name != old)
      {
        QMessageBox::critical(this, tr("Error"), tr("Location Profile folder with name '%1' already exists.").arg(name));
        return;
      }
    for (Bookmark & x : bookmarks(tag))
      if (x.Node == old) x.Node = name;
    fill(tag, nullptr, name);
  }
  updateControls();
}

// TBookmarkFolderDialog: folder z listy albo nowy, pusty = bez folderu
void LocationProfilesDialog::moveTo(int tag)
{
  Bookmark * b = selectedBookmark(tag);
  if (!b)
    return;
  CustomDialog d(this, tr("Move Location Profile"));
  QComboBox * folder = d.addCombo(tr("New folder name:"));
  QStringList folders;
  for (const Bookmark & x : std::as_const(bookmarks(tag)))
    if (!x.Node.isEmpty() && !folders.contains(x.Node)) folders << x.Node;
  folder->addItems(folders);
  folder->setEditText(b->Node);
  if (d.run() != QDialog::Accepted)
    return;
  Bookmark moved = *b;
  moved.Node = folder->currentText().trimmed();
  QList<Bookmark> & list = bookmarks(tag);
  list.removeAt(int(b - list.constData()));
  list.append(moved);
  fill(tag, &moved);
  updateControls();
}

// W górę / w dół w obrębie tego samego folderu
void LocationProfilesDialog::move(int tag, int delta)
{
  Bookmark * b = selectedBookmark(tag);
  if (!b)
    return;
  QList<Bookmark> & list = bookmarks(tag);
  const int i = int(b - list.constData());
  int j = i + delta;
  while (j >= 0 && j < list.size() && list[j].Node != list[i].Node)
    j += delta;
  if (j < 0 || j >= list.size())
    return;
  const Bookmark keep = list[i];
  list.swapItemsAt(i, j);
  fill(tag, &keep);
  updateControls();
}

void LocationProfilesDialog::updateControls()
{
  findChild<QWidget *>("OKBtn")->setEnabled(!local().isEmpty() || !remote().isEmpty());
  for (int tag : {1, 2})
  {
    const QString p = tag == 1 ? "Session" : "Shared";
    QTreeWidgetItem * i = tree(tag)->currentItem();
    const Bookmark * b = selectedBookmark(tag);
    findChild<QWidget *>("Add" + p + "BookmarkButton")->setEnabled(!local().isEmpty() || !remote().isEmpty());
    findChild<QWidget *>("Remove" + p + "BookmarkButton")->setEnabled(i != nullptr);
    findChild<QWidget *>("Rename" + p + "BookmarkButton")->setEnabled(i != nullptr);
    findChild<QWidget *>(p + "BookmarkMoveToButton")->setEnabled(b != nullptr);
    if (tag == 2)
      findChild<QWidget *>("ShortCutSharedBookmarkButton")->setEnabled(b != nullptr);
    QTreeWidgetItem * parent = i ? (i->parent() ? i->parent() : tree(tag)->invisibleRootItem()) : nullptr;
    const int pos = parent ? parent->indexOfChild(i) : -1;
    findChild<QWidget *>("Up" + p + "BookmarkButton")->setEnabled(b && pos > 0 && parent->child(pos - 1)->data(0, Qt::UserRole).toInt() >= 0);
    findChild<QWidget *>("Down" + p + "BookmarkButton")->setEnabled(b && parent && pos < parent->childCount() - 1);
  }
}

// ---------------------------------------------------------------------------
bool BookmarkDialogs::openDirectory(QWidget * parent, const SessionData & session, bool remote, bool addBookmark,
                                    QString & local, QString & remoteDir)
{
  const QString key = Bookmarks::sessionKey(session);
  if (addBookmark && !confirmAddBookmark(parent, remote ? remoteDir : local))
    return false;
  // TScpCommanderForm::DoOpenDirectoryDialog: przełącznik między oknami ponawia otwarcie
  for (;;)
  {
    if (config().UseLocationProfiles)
    {
      LocationProfilesDialog d(parent, key, remote, addBookmark, local, remoteDir);
      if (d.exec() == QDialog::Accepted)
      {
        local = d.local();
        remoteDir = d.remote();
        return true;
      }
      if (!d.switchRequested())
        return false;
    }
    else
    {
      OpenDirectoryDialog d(parent, key, remote, addBookmark, remote ? remoteDir : local);
      if (d.exec() == QDialog::Accepted)
      {
        (remote ? remoteDir : local) = d.directory();
        return true;
      }
      if (!d.switchRequested())
        return false;
    }
    addBookmark = false;   // kolejne okno już tylko do przeglądania
  }
}

// ---------------------------------------------------------------------------
// TShortCutDialog: "Wybierz skrót klawiszowy" – wolne skróty (bez skrótów poleceń własnych
// i innych zakładek wspólnych)
bool BookmarkDialogs::editShortCut(QWidget * parent, int & shortCut, const QList<Bookmark> & shared, const Bookmark & self)
{
  QList<int> used;
  for (const CustomCommandType & c : std::as_const(config().CustomCommandList))
    if (c.ShortCut) used << c.ShortCut;
  for (const Bookmark & b : shared)
    if (b.ShortCut && !(b.Name == self.Name && b.Node == self.Node)) used << b.ShortCut;
  CustomDialog d(parent, tr("Select keyboard shortcut"));
  QComboBox * combo = d.addCombo(tr("&Keyboard shortcut:"));
  combo->setEditable(false);
  combo->addItem(tr("None"), 0);
  QList<int> keys;
  for (int k = '0'; k <= '9'; ++k) keys << (k | 0x4000);
  for (int k = 'A'; k <= 'Z'; ++k) keys << (k | 0x2000 | 0x4000 | 0x8000);
  if (shortCut && !keys.contains(shortCut)) keys << shortCut;
  for (int k : keys)
    if (!used.contains(k))
      combo->addItem(CustomCommand::shortCutText(k), k);
  combo->setCurrentIndex(qMax(0, combo->findData(shortCut)));
  if (d.run() != QDialog::Accepted)
    return false;
  shortCut = combo->currentData().toInt();
  return true;
}
