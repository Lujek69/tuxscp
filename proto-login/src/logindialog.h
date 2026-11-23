// SPDX-License-Identifier: GPL-3.0-or-later
// Prototyp okna logowania – układ odwzorowany z upstream/source/forms/Login.dfm
#pragma once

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

struct SiteData
{
  QString Name;
  int Protocol = 0;   // 0 SFTP, 1 SCP, 2 FTP, 3 WebDAV, 4 S3
  int Encryption = 0;
  QString HostName;
  int Port = 22;
  QString UserName;
  QString Note;
};

class LoginDialog : public QDialog
{
  Q_OBJECT
public:
  explicit LoginDialog(QWidget * parent = nullptr);

  // Do zrzutów ekranu / testów
  void selectNewSite();
  void selectSiteByName(const QString & name);
  void setProtocol(int index);

private:
  void buildSitesPanel(QWidget * panel);
  void buildSitePanel(QWidget * panel);
  void buildButtonPanel(QWidget * panel);
  void populateTree();

  void sessionTreeChanged();
  void protocolChanged();
  void encryptionChanged();
  void updateControls();
  void loadSite(const SiteData & d);
  void setEditable(bool editable);
  int defaultPort() const;

  AnchorHost * FSiteAnchors = nullptr;
  AnchorHost * FBasicAnchors = nullptr;

  QTreeWidget * SessionTree = nullptr;
  QPushButton * ToolsMenuButton = nullptr;
  QPushButton * ManageButton = nullptr;

  QGroupBox * BasicGroup = nullptr;
  QGroupBox * NoteGroup = nullptr;
  QPlainTextEdit * NoteMemo = nullptr;

  QLabel * ProtocolLabel = nullptr;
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

  bool FEditable = true;
  bool FNewSite = true;
  int FDefaultPort = 22;
};
