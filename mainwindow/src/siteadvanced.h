// SPDX-License-Identifier: GPL-3.0-or-later
// Okno "Zaawansowane ustawienia witryny" (TSiteAdvancedDialog) zbudowane z SiteAdvanced.dfm.
// Ustawienia trafiają do SessionData pod nazwami i w kodowaniu kluczy WinSCP.ini.
#pragma once

#include "sessiondata.h"

#include <QDialog>
#include <QSet>

class QTreeWidget;
class QTabWidget;

class SiteAdvancedDialog : public QDialog
{
  Q_OBJECT
public:
  SiteAdvancedDialog(QWidget * parent, const SessionData & data);
  SessionData session() const { return FData; }

  // Ustawienia, które port już stosuje przy połączeniu; pozostałe kontrolki są wyszarzone
  // (wartość z WinSCP.ini zostaje zachowana)
  static const QSet<QString> & supportedControls();

private:
  template<class T> T * c(const char * name) const;
  void initControls();
  void loadSession();
  void saveSession();
  void updateControls();
  void updateNavigationTree();
  void moveListItem(const char * list, int delta);
  int proxyMethod() const;

  SessionData FData;
  int FColor = 0;   // TSessionData::Color
  void updateColorButton();
  QTreeWidget * FTree = nullptr;
  QTabWidget * FPages = nullptr;
  bool FNoUpdate = false;
};
