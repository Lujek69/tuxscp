// SPDX-License-Identifier: GPL-3.0-or-later
// Okno logowania – układ z upstream/source/forms/Login.dfm, logika z Login.cpp.
#pragma once

#include "sessiondata.h"

#include <QDialog>

class AnchorHost;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

class LoginDialog : public QDialog
{
  Q_OBJECT
public:
  explicit LoginDialog(QWidget * parent = nullptr);

  // Dane do połączenia (wybrana strona lub "New Site" z wpisanymi polami)
  SessionData session() const;

  void selectNewSite();
  void selectSiteByName(const QString & name);
  void setProtocol(int comboIndex);

private:
  void buildSitesPanel(QWidget * panel);
  void buildSitePanel(QWidget * panel);
  void buildButtonPanel(QWidget * panel);
  void populateTree(const QString & select = QString());

  void sessionTreeChanged();
  void protocolChanged();
  void updateControls();
  void loadSite(const SessionData & d);
  SessionData fieldsToSession() const;
  void setEditable(bool editable);
  int defaultPort() const;

  void saveSession(bool saveAs);
  void deleteSite();
  void advanced();

  static int protocolToCombo(int fsProtocol);
  int comboToProtocol() const;

  AnchorHost * FSiteAnchors = nullptr;

  QTreeWidget * SessionTree = nullptr;
  QPushButton * ToolsMenuButton = nullptr;
  QPushButton * ManageButton = nullptr;

  QGroupBox * BasicGroup = nullptr;
  QGroupBox * NoteGroup = nullptr;
  QPlainTextEdit * NoteMemo = nullptr;

  QComboBox * TransferProtocolCombo = nullptr;
  QLineEdit * TransferProtocolView = nullptr;
  QLabel * EncryptionLabel = nullptr;
  QComboBox * FtpsCombo = nullptr;
  QComboBox * WebDavsCombo = nullptr;
  QLineEdit * EncryptionView = nullptr;
  QLineEdit * HostNameEdit = nullptr;
  QSpinBox * PortNumberEdit = nullptr;
  QLabel * UserNameLabel = nullptr;
  QLineEdit * UserNameEdit = nullptr;
  QLabel * PasswordLabel = nullptr;
  QLineEdit * PasswordEdit = nullptr;
  QWidget * BasicFtpPanel = nullptr;
  QCheckBox * AnonymousLoginCheck = nullptr;
  QWidget * BasicS3Panel = nullptr;

  QToolButton * SaveButton = nullptr;
  QPushButton * EditButton = nullptr;
  QPushButton * EditCancelButton = nullptr;
  QToolButton * AdvancedButton = nullptr;
  QToolButton * LoginButton = nullptr;

  SessionData FCurrent;       // wybrana strona (z pól niewidocznych w oknie: klucz, katalogi…)
  bool FEditable = true;
  bool FNewSite = true;
  int FDefaultPort = 22;
  QAction * FDesktopIconAction = nullptr;
public:
  static bool createDesktopShortcut(const QString & site, QString & error);
};
