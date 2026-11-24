// SPDX-License-Identifier: GPL-3.0-or-later
// "Otwórz katalog/zakładkę" (TOpenDirectoryDialog, OpenDirectory.dfm) i "Profile lokalizacji"
// (TLocationProfilesDialog, LocationProfiles.dfm). Przycisk przełączania zmienia
// UseLocationProfiles i okno otwiera się w drugiej postaci (TScpCommanderForm::DoOpenDirectoryDialog).
#pragma once

#include "bookmarks.h"

#include <QDialog>

class QListWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QComboBox;

namespace BookmarkDialogs
{
  // addBookmark: tryb "Dodaj ścieżkę do zakładek" (Ctrl+B). remote: strona aktywnego panelu.
  // local/remote: bieżące katalogi paneli, po OK – wybrane. false = anulowano.
  bool openDirectory(QWidget * parent, const SessionData & session, bool remote, bool addBookmark,
                     QString & local, QString & remoteDir);
  // Skrót klawiszowy zakładki wspólnej (TShortCutDialog); true = zmieniony
  bool editShortCut(QWidget * parent, int & shortCut, const QList<Bookmark> & shared, const Bookmark & self);
}

class OpenDirectoryDialog : public QDialog
{
  Q_OBJECT
public:
  OpenDirectoryDialog(QWidget * parent, const QString & sessionKey, bool remote, bool addBookmark,
                      const QString & directory);
  QString directory() const;
  bool switchRequested() const { return FSwitch; }

private:
  QListWidget * list(int tag) const;
  QList<Bookmark> & bookmarks(int tag) { return tag == 1 ? FSession : FShared; }
  void fill(int tag);
  void add(int tag);
  void remove(int tag);
  void move(int tag, int delta);
  void selectMatching();
  void updateControls();
  QComboBox * edit() const;

  QString FSessionKey;
  bool FRemote;
  QList<Bookmark> FSession, FShared;
  bool FSwitch = false;
};

class LocationProfilesDialog : public QDialog
{
  Q_OBJECT
public:
  LocationProfilesDialog(QWidget * parent, const QString & sessionKey, bool remote, bool addBookmark,
                         const QString & local, const QString & remoteDir);
  QString local() const;
  QString remote() const;
  bool switchRequested() const { return FSwitch; }

private:
  QTreeWidget * tree(int tag) const;
  QList<Bookmark> & bookmarks(int tag) { return tag == 1 ? FSession : FShared; }
  void fill(int tag, const Bookmark * select = nullptr, const QString & selectFolder = QString());
  bool add(int tag, bool initial);
  void remove(int tag);
  void rename(int tag);
  void moveTo(int tag);
  void move(int tag, int delta);
  void itemSelected(int tag);
  void findProfile();
  void updateControls();
  int currentTag() const;
  Bookmark * selectedBookmark(int tag);

  QString FSessionKey;
  bool FRemote;
  QList<Bookmark> FSession, FShared;
  bool FSwitch = false;
  bool FChanging = false;
};
