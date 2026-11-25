// SPDX-License-Identifier: GPL-3.0-or-later
// Drzewo katalogów nad listą plików (TDriveView lokalnie, TUnixDriveView na serwerze). Gałęzie są
// czytane przy rozwinięciu przez ten sam FileSystem::list co panel, więc odczyty panelu od razu
// uzupełniają drzewo. Kliknięcie katalogu przechodzi do niego w panelu.
#pragma once

#include <QSet>
#include <QTreeWidget>

#include "dirmodel.h"

class FileSystem;
class QTimer;

class DirTree : public QTreeWidget
{
  Q_OBJECT
public:
  explicit DirTree(QWidget * parent = nullptr);

  void setFileSystem(FileSystem * fs);
  // Bieżący katalog panelu: węzły od korzenia do niego, zaznaczenie i rozwinięcie
  void setPath(const QString & path);
  void reload();   // po odświeżeniu panelu / zmianie ustawień (ukryte pliki)

signals:
  void directoryActivated(const QString & path);

protected:
  void keyPressEvent(QKeyEvent * e) override;

private:
  QTreeWidgetItem * node(const QString & path, bool create);
  QTreeWidgetItem * addChild(QTreeWidgetItem * parent, const QString & name, const QString & path);
  void requestListing(const QString & path);
  void onListed(const QString & path, const QVector<DirEntry> & entries);
  void onFailed(const QString & path);
  void activate(QTreeWidgetItem * item);
  static QString itemPath(const QTreeWidgetItem * item);

  FileSystem * FFs = nullptr;
  QString FPath;
  QSet<QString> FRequested;   // gałęzie w trakcie czytania (bez powtórnych żądań)
  QTimer * FActivateTimer;   // klawiatura: przejście po chwili bez ruchu (jak TDriveView)
  bool FUpdating = false;     // zaznaczanie z setPath – bez emitowania directoryActivated
};
