// SPDX-License-Identifier: GPL-3.0-or-later
// Import stron (TImportSessionsDialog, ImportSessions.dfm) z PuTTY, KiTTY, FileZilli, konfiguracji
// OpenSSH, innego pliku WinSCP.ini i known_hosts – według reguł TStoredSessionList::ImportFrom*.
#pragma once

#include "sessiondata.h"

#include <QDialog>
#include <QList>
#include <QStringList>

namespace SiteImport
{
  enum Source { Putty, Kitty, Filezilla, Openssh, IniFile, KnownHosts, SourceCount };

  struct Result
  {
    QList<SessionData> Sessions;
    QList<bool> Selected;   // domyślnie: strony, których jeszcze nie ma (SelectSessionsToImport)
    QString Error;          // komunikat, gdy brak stron
  };

  Result putty(const QString & sessionsDir, const QString & toolName);
  Result filezilla(const QString & siteManagerXml, const QString & settingsXml);
  Result openssh(const QString & configFile);
  Result ini(const QString & iniPath);
  Result knownHosts(const QStringList & lines, const QString & sourceForError);
  void selectNew(Result & r, const QList<SessionData> & existing);
}

class QComboBox;
class QTreeWidget;

class ImportSessionsDialog : public QDialog
{
  Q_OBJECT
public:
  explicit ImportSessionsDialog(QWidget * parent);
  QList<SessionData> selectedSessions() const;   // po OK

private:
  void loadSource(int index);
  void showSessions();
  void saveSelection();
  void updateControls();

  QList<SessionData> FExisting;
  SiteImport::Result FResults[SiteImport::SourceCount];
  bool FLoaded[SiteImport::SourceCount] = {};
  int FShown = -1;
  QString FIniFile;
  QComboBox * FSource = nullptr;
  QTreeWidget * FList = nullptr;
};
