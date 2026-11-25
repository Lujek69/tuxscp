// SPDX-License-Identifier: GPL-3.0-or-later
#include "dirtree.h"

#include "config.h"
#include "filesystem.h"

#include <QCollator>
#include <QHeaderView>
#include <QKeyEvent>
#include <QStyle>
#include <QTimer>

namespace {
constexpr int PathRole = Qt::UserRole;
constexpr int PlaceholderRole = Qt::UserRole + 1;
constexpr int LoadedRole = Qt::UserRole + 2;
}

DirTree::DirTree(QWidget * parent) : QTreeWidget(parent)
{
  setObjectName("DriveView");
  setHeaderHidden(true);
  setColumnCount(1);
  setIndentation(19);   // Indent = 19
  setUniformRowHeights(true);
  setIconSize(QSize(16, 16));
  setFrameShape(QFrame::NoFrame);
  setSelectionMode(QAbstractItemView::SingleSelection);
  setExpandsOnDoubleClick(true);
  setProperty("filelist", true);   // kolory zaznaczenia jak lista plików (arkusz WinLook)
  header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  header()->setStretchLastSection(false);
  setMinimumHeight(30);   // Constraints.MinHeight = 30
  FActivateTimer = new QTimer(this);
  FActivateTimer->setSingleShot(true);
  FActivateTimer->setInterval(300);
  connect(FActivateTimer, &QTimer::timeout, this, [this] { activate(currentItem()); });
  connect(this, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem * item) {
    if (!item->data(0, LoadedRole).toBool())
      requestListing(itemPath(item));
  });
  connect(this, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem * item) {
    FActivateTimer->stop();
    activate(item);
  });
  connect(this, &QTreeWidget::currentItemChanged, this, [this] {
    if (!FUpdating && hasFocus())
      FActivateTimer->start();
  });
}

void DirTree::setFileSystem(FileSystem * fs)
{
  if (FFs)
    disconnect(FFs, nullptr, this, nullptr);
  FFs = fs;
  FRequested.clear();
  clear();
  FPath.clear();
  if (!fs)
    return;
  connect(fs, &FileSystem::listed, this, &DirTree::onListed);
  connect(fs, &FileSystem::failed, this, [this](const QString & path, const QString &) { onFailed(path); });
  connect(fs, &QObject::destroyed, this, [this] { FFs = nullptr; clear(); });
}

QString DirTree::itemPath(const QTreeWidgetItem * item)
{
  return item ? item->data(0, PathRole).toString() : QString();
}

QTreeWidgetItem * DirTree::addChild(QTreeWidgetItem * parent, const QString & name, const QString & path)
{
  static const QIcon folder = QIcon::fromTheme("folder");
  auto * item = new QTreeWidgetItem;
  item->setText(0, name);
  item->setIcon(0, folder.isNull() ? style()->standardIcon(QStyle::SP_DirIcon) : folder);
  item->setData(0, PathRole, path);
  // Przed odczytem katalogu nie wiadomo, czy ma podkatalogi – znak rozwijania jak w TDriveView
  auto * placeholder = new QTreeWidgetItem(item);
  placeholder->setData(0, PlaceholderRole, true);
  if (parent)
    parent->addChild(item);
  else
    addTopLevelItem(item);
  return item;
}

QTreeWidgetItem * DirTree::node(const QString & path, bool create)
{
  if (!path.startsWith('/'))
    return nullptr;
  QTreeWidgetItem * root = topLevelItemCount() ? topLevelItem(0) : nullptr;
  if (!root)
  {
    if (!create)
      return nullptr;
    root = addChild(nullptr, "/", "/");
  }
  QTreeWidgetItem * current = root;
  QString currentPath = "/";
  for (const QString & part : path.split('/', Qt::SkipEmptyParts))
  {
    const QString childPath = FileSystem::join(currentPath, part);
    QTreeWidgetItem * next = nullptr;
    for (int i = 0; i < current->childCount(); ++i)
      if (itemPath(current->child(i)) == childPath)
      {
        next = current->child(i);
        break;
      }
    if (!next)
    {
      if (!create)
        return nullptr;
      // Gałąź nieodczytana – katalog na drodze do bieżącego pojawia się od razu (uzupełni go odczyt)
      next = addChild(current, part, childPath);
    }
    current = next;
    currentPath = childPath;
  }
  return current;
}

void DirTree::requestListing(const QString & path)
{
  if (!FFs || FRequested.contains(path))
    return;
  FRequested.insert(path);
  FFs->list(path);
}

void DirTree::onListed(const QString & path, const QVector<DirEntry> & entries)
{
  FRequested.remove(path);
  QTreeWidgetItem * n = node(path, false);
  if (!n)
    return;
  QStringList names;
  for (const DirEntry & e : entries)
    if (e.IsDir && !e.IsParent && e.Name != "." && e.Name != ".." && (config().ShowHiddenFiles || !e.IsHidden))
      names << e.Name;
  QCollator collator;
  collator.setNumericMode(true);
  collator.setCaseSensitivity(Qt::CaseInsensitive);
  std::sort(names.begin(), names.end(), collator);

  // Istniejące gałęzie zostają (z rozwinięciem i podkatalogami), znikają tylko usunięte katalogi
  const QSignalBlocker block(this);
  const bool keepCurrent = currentItem() != nullptr;
  QHash<QString, QTreeWidgetItem *> existing;
  for (QTreeWidgetItem * c : n->takeChildren())
  {
    if (c->data(0, PlaceholderRole).toBool())
      delete c;
    else
      existing.insert(c->text(0), c);
  }
  for (const QString & name : std::as_const(names))
  {
    if (QTreeWidgetItem * c = existing.take(name))
      n->addChild(c);
    else
      addChild(n, name, FileSystem::join(path, name));
  }
  // Katalog na drodze do bieżącego, którego nie ma w odczycie (np. ukryty) – zostaje
  for (auto it = existing.begin(); it != existing.end(); ++it)
  {
    const QString p = itemPath(it.value());
    if (FPath == p || FPath.startsWith(p + '/'))
      n->addChild(it.value());
    else
      delete it.value();
  }
  n->setData(0, LoadedRole, true);
  // Przywrócenie zaznaczenia i rozwinięcia drogi do bieżącego katalogu
  if (keepCurrent || !FPath.isEmpty())
  {
    if (QTreeWidgetItem * cur = node(FPath, false))
    {
      FUpdating = true;
      setCurrentItem(cur);
      FUpdating = false;
    }
  }
}

void DirTree::onFailed(const QString & path)
{
  if (!FRequested.remove(path))
    return;
  if (QTreeWidgetItem * n = node(path, false))
  {
    for (QTreeWidgetItem * c : n->takeChildren())
    {
      if (c->data(0, PlaceholderRole).toBool())
        delete c;
      else
        n->addChild(c);
    }
    n->setData(0, LoadedRole, true);
  }
}

void DirTree::setPath(const QString & path)
{
  if (path.isEmpty() || !path.startsWith('/'))
    return;
  FPath = path;
  QTreeWidgetItem * n = node(path, true);
  // Rozwinięcie przodków; nieodczytane – odczyt (odczyt samego katalogu robi panel)
  FUpdating = true;
  for (QTreeWidgetItem * p = n->parent(); p; p = p->parent())
  {
    if (!p->isExpanded())
      p->setExpanded(true);
    if (!p->data(0, LoadedRole).toBool())
      requestListing(itemPath(p));
  }
  setCurrentItem(n);
  scrollToItem(n);
  FUpdating = false;
}

void DirTree::reload()
{
  const QString path = FPath;
  FRequested.clear();
  clear();
  FPath.clear();
  setPath(path);
  if (!path.isEmpty())
    requestListing(path);
}

void DirTree::activate(QTreeWidgetItem * item)
{
  const QString path = itemPath(item);
  if (!FUpdating && !path.isEmpty() && path != FPath)
    emit directoryActivated(path);
}

void DirTree::keyPressEvent(QKeyEvent * e)
{
  if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)
  {
    FActivateTimer->stop();
    activate(currentItem());
    return;
  }
  QTreeWidget::keyPressEvent(e);
}
