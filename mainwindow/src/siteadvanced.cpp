// SPDX-License-Identifier: GPL-3.0-or-later
// Port TSiteAdvancedDialog (forms/SiteAdvanced.cpp): LoadSession/SaveSession, UpdateControls
// i UpdateNavigationTree. Wartości zapisywane jak TSessionData::DoSave – pod tymi samymi kluczami,
// z pominięciem wartości domyślnych (TSessionData::DefaultSettings).
#include "siteadvanced.h"
#include "sessioncolor.h"
#include <QMenu>
#include <QFileInfo>
#include <QStandardPaths>
#include <QProcess>
#include "dfmform.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QMenu>
#include <QTimer>
#include "publickey.h"
#include <QRadioButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTreeWidget>

namespace {

// Proste pola: kontrolka -> klucz WinSCP.ini i wartość domyślna
struct BoolField { const char * Control; const char * Key; bool Default; };
struct TextField { const char * Control; const char * Key; const char * Default; };
struct IntField { const char * Control; const char * Key; int Default; };
// TAutoSwitch (asOn = 0, asOff = 1, asAuto = 2) w liście Auto/Off/On: indeks = 2 - wartość
struct AutoSwitchField { const char * Control; const char * Key; };

const BoolField BoolFields[] = {
  {"SynchronizeBrowsingCheck", "SynchronizeBrowsing", false},
  {"UpdateDirectoriesCheck", "UpdateDirectories", true},
  {"CacheDirectoriesCheck", "CacheDirectories", true},
  {"CacheDirectoryChangesCheck", "CacheDirectoryChanges", true},
  {"PreserveDirectoryChangesCheck", "PreserveDirectoryChanges", true},
  {"ResolveSymlinksCheck", "ResolveSymlinks", true},
  {"FollowDirectorySymlinksCheck", "FollowDirectorySymlinks", false},
  {"TimeDifferenceAutoCheck", "TimeDifferenceAuto", true},
  {"TrimVMSVersionsCheck", "TrimVMSVersions", false},
  {"VMSAllRevisionsCheck", "VMSAllRevisions", false},
  {"DeleteToRecycleBinCheck", "DeleteToRecycleBin", false},
  {"OverwrittenToRecycleBinCheck", "OverwrittenToRecycleBin", false},
  {"UsePosixRenameCheck", "UsePosixRename", false},
  {"S3RequesterPaysCheck", "S3RequesterPays", false},
  {"SshNoUserAuthCheck", "SshNoUserAuth", false},
  {"TryAgentCheck2", "TryAgent", true},
  {"AuthKICheck", "AuthKI", true},
  {"AuthKIPasswordCheck", "AuthKIPassword", true},
  {"AuthGSSAPICheck3", "AuthGSSAPI", true},
  {"GSSAPIFwdTGTCheck", "GSSAPIFwdTGT", false},
  {"AgentFwdCheck", "AgentFwd", false},
  {"Ssh2LegacyDESCheck", "Ssh2DES", false},
  {"CompressionCheck", "Compression", false},
  {"AuthGSSAPIKEXCheck", "AuthGSSAPIKEX", false},
  {"FtpPasvModeCheck", "FtpPasvMode", true},
  {"ClearAliasesCheck", "ClearAliases", true},
  {"IgnoreLsWarningsCheck", "IgnoreLsWarnings", true},
  {"Scp1CompatibilityCheck", "Scp1Compatibility", false},
  {"UnsetNationalVarsCheck", "UnsetNationalVars", true},
  {"ProxyLocalhostCheck", "ProxyLocalhost", false},
  {"TunnelCheck", "Tunnel", false},
  {"SslSessionReuseCheck2", "SslSessionReuse", true},
  {"WebDavLiberalEscapingCheck", "WebDavLiberalEscaping", false},
  {"WebDavCrossDomainRedirectsCheck", "WebDavCrossDomainRedirects", false},
};

const TextField TextFields[] = {
  {"PuttySettingsEdit", "PuttySettings", ""},
  {"FtpAccountEdit", "FtpAccount", ""},
  {"PostLoginCommandsMemo", "PostLoginCommands", ""},
  {"S3DefaultReqionCombo", "S3DefaultRegion", ""},
  {"S3SessionTokenMemo", "S3SessionToken", ""},
  {"S3RoleArnEdit", "S3RoleArn", ""},
  {"DetachedCertificateEdit", "DetachedCertificate", ""},
  {"RekeyDataEdit", "RekeyBytes", "1G"},
  {"ListingCommandEdit", "ListingCommand", "ls -la"},
  {"ProxyHostEdit", "ProxyHost", ""},
  {"ProxyUsernameEdit", "ProxyUsername", ""},
  {"TunnelHostNameEdit", "TunnelHostName", ""},
  {"TunnelUserNameEdit", "TunnelUserName", ""},
  {"TunnelPrivateKeyEdit3", "TunnelPublicKeyFile", ""},
  {"TlsCertificateFileEdit", "TlsCertificateFile", ""},
};

const IntField IntFields[] = {
  {"FtpPingIntervalSecEdit", "FtpPingInterval", 30},
  {"TimeoutEdit", "Timeout", 15},
  {"RekeyTimeEdit", "RekeyTime", 60},
  {"ProxyPortEdit", "ProxyPort", 80},
  {"TunnelPortNumberEdit", "TunnelPortNumber", 22},
};

const AutoSwitchField AutoSwitchFields[] = {
  {"SFTPRealPathCombo", "SFTPRealPath"},
  {"SFTPBugSymlinkCombo", "SFTPSymlinkBug"},
  {"SFTPBugSignedTSCombo", "SFTPSignedTSBug"},
  {"FtpListAllCombo", "FtpListAll"},
  {"FtpUseMlsdCombo", "FtpUseMlsd"},
  {"FtpForcePasvIpCombo", "FtpForcePasvIp2"},
  {"FtpHostCombo", "FtpHost"},
};

// Błędy serwera SSH: zapis "2 - wartość" (WRITE_BUG), czyli wprost indeks listy Auto/Off/On
const char * BugCombos[][2] = {
  {"BugHMAC2Combo", "BugHMAC2"}, {"BugDeriveKey2Combo", "BugDeriveKey2"}, {"BugRSAPad2Combo", "BugRSAPad2"},
  {"BugPKSessID2Combo", "BugPKSessID2"}, {"BugRekey2Combo", "BugRekey2"}, {"BugMaxPkt2Combo", "BugMaxPkt2"},
  {"BugIgnore2Combo", "BugIgnore2"}, {"BugWinAdjCombo", "BugWinAdj"},
};

// Szyfry i wymiana kluczy: nazwy w WinSCP.ini i podpisy (CIPHER_NAME_*, KEX_NAME_*)
struct Algorithm { const char * Name; const char * Caption; };
const Algorithm Ciphers[] = {
  {"WARN", "-- warn below here --"}, {"3des", "3DES"}, {"blowfish", "Blowfish"}, {"aes", "AES"}, {"des", "DES"},
  {"arcfour", "Arcfour"}, {"chacha20", "ChaCha20"}, {"aesgcm", "AES-GCM"}};
const char * DefaultCipherList = "aes,chacha20,aesgcm,3des,WARN,des,blowfish,arcfour";
const Algorithm Kexes[] = {
  {"WARN", "-- warn below here --"},
  {"dh-group1-sha1", "Diffie-Hellman group 1 (1024-bit)"}, {"dh-group14-sha1", "Diffie-Hellman group 14 (2048-bit)"},
  {"dh-group15-sha512", "Diffie-Hellman group 15 (3072-bit)"}, {"dh-group16-sha512", "Diffie-Hellman group 16 (4096-bit)"},
  {"dh-group17-sha512", "Diffie-Hellman group 17 (6144-bit)"}, {"dh-group18-sha512", "Diffie-Hellman group 18 (8192-bit)"},
  {"dh-gex-sha1", "Diffie-Hellman group exchange"}, {"rsa", "RSA-based key exchange"}, {"ecdh", "ECDH key exchange"},
  {"ntru-curve25519", "NTRU Prime / Curve25519 hybrid kex"}, {"mlkem-curve25519", "ML-KEM / Curve25519 hybrid kex"},
  {"mlkem-nist", "ML-KEM / NIST ECDH hybrid kex"}};
const char * DefaultKexList = "ntru-curve25519,mlkem-curve25519,mlkem-nist,ecdh,dh-gex-sha1,dh-group18-sha512,"
                              "dh-group17-sha512,dh-group16-sha512,dh-group15-sha512,dh-group14-sha1,rsa,WARN,dh-group1-sha1";

enum { pmNone, pmSocks4, pmSocks5, pmHTTP, pmTelnet, pmCmd };
const char * DefaultProxyTelnetCommand = "connect %host %port\\n";

QString text(QWidget * w)
{
  if (auto * e = qobject_cast<QLineEdit *>(w)) return e->text();
  if (auto * c = qobject_cast<QComboBox *>(w)) return c->currentText();
  if (auto * m = qobject_cast<QPlainTextEdit *>(w)) return m->toPlainText();
  if (auto * b = qobject_cast<BrowseEdit *>(w)) return b->text();
  return {};
}
void setText(QWidget * w, const QString & t)
{
  if (auto * e = qobject_cast<QLineEdit *>(w)) e->setText(t);
  else if (auto * c = qobject_cast<QComboBox *>(w)) c->setEditText(t);
  else if (auto * m = qobject_cast<QPlainTextEdit *>(w)) m->setPlainText(t);
  else if (auto * b = qobject_cast<BrowseEdit *>(w)) b->setText(t);
}

// Lista algorytmów z ini ("aes,chacha20,…"), uzupełniona o brakujące (jak TSessionData::SetCipherList)
QStringList algorithmList(const QString & stored, const char * defaults)
{
  QStringList out;
  for (const QString & n : stored.split(',', Qt::SkipEmptyParts))
    if (!out.contains(n.trimmed())) out << n.trimmed();
  for (const QString & n : QString::fromLatin1(defaults).split(','))
    if (!out.contains(n)) out << n;
  return out;
}

} // namespace

template<class T>
T * SiteAdvancedDialog::c(const char * name) const
{
  T * w = findChild<T *>(QString::fromLatin1(name));
  Q_ASSERT_X(w, "SiteAdvancedDialog", name);
  return w;
}

const QSet<QString> & SiteAdvancedDialog::supportedControls()
{
  static const QSet<QString> s = {
    // Katalogi, notatka
    "LocalDirectoryEdit", "RemoteDirectoryEdit", "NoteMemo",
    // SSH: uwierzytelnianie, kompresja, szyfry, wymiana kluczy, limit czasu, IPv4/IPv6
    "SshNoUserAuthCheck", "TryAgentCheck2", "AuthKICheck", "AuthKIPasswordCheck", "PrivateKeyEdit3",
    "PrivateKeyViewButton", "PrivateKeyToolsButton",
    "CompressionCheck", "CipherListBox", "CipherUpButton", "CipherDownButton",
    "KexListBox", "KexUpButton", "KexDownButton",
    "TimeoutEdit", "IPAutoButton", "IPv4Button", "IPv6Button",
    // Serwer SFTP, tunel SSH (bez lokalnego portu – port tunelu jest zbędny)
    "SftpServerEdit", "TunnelCheck", "TunnelHostNameEdit", "TunnelPortNumberEdit", "TunnelUserNameEdit",
    "TunnelPasswordEdit", "TunnelPrivateKeyEdit3",
    // Pośrednik (SSH, FTP, WebDAV/S3)
    "SshProxyMethodCombo", "FtpProxyMethodCombo", "NeonProxyMethodCombo", "ProxyHostEdit", "ProxyPortEdit",
    "ProxyUsernameEdit", "ProxyPasswordEdit", "ProxyLocalCommandEdit", "ProxyDNSCombo",
    // SCP/Powłoka: polecenie powłoki (SCP i powłoka poleceń SFTP), aliasy, zmienne narodowe
    "ShellEdit", "ClearAliasesCheck", "UnsetNationalVarsCheck", "ReturnVarEdit", "ListingCommandEdit",
    "IgnoreLsWarningsCheck", "LookupUserGroupsCheck", "SCPLsFullTimeAutoCheck",
    // FTP, TLS, S3
    "FtpPasvModeCheck", "FtpAccountEdit", "FtpUseMlsdCombo", "FtpListAllCombo",
    "MinTlsVersionCombo", "MaxTlsVersionCombo", "TlsCertificateFileEdit",
    "S3DefaultReqionCombo", "S3UrlStyleCombo", "S3SessionTokenMemo", "S3RequesterPaysCheck",
    "OKBtn", "CancelBtn",
  };
  return s;
}

SiteAdvancedDialog::SiteAdvancedDialog(QWidget * parent, const SessionData & data) : QDialog(parent), FData(data)
{
  DfmForm::build(this, ":/forms/SiteAdvanced.json");
  FTree = c<QTreeWidget>("NavigationTree");
  FPages = c<QTabWidget>("PageControl");
  initControls();
  loadSession();

  // Kontrolki bez działania w porcie: wyszarzone, wartość zostaje w WinSCP.ini
  const QSet<QString> & ok = supportedControls();
  for (QWidget * w : FPages->findChildren<QWidget *>())
  {
    const bool input = qobject_cast<QAbstractButton *>(w) || qobject_cast<QComboBox *>(w) ||
                       qobject_cast<QLineEdit *>(w) || qobject_cast<QPlainTextEdit *>(w) ||
                       qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QListWidget *>(w) ||
                       qobject_cast<BrowseEdit *>(w);
    if (input && !w->objectName().isEmpty() && !ok.contains(w->objectName()) &&
        !(qobject_cast<QLineEdit *>(w) && qobject_cast<QComboBox *>(w->parentWidget())) &&
        !qobject_cast<BrowseEdit *>(w->parentWidget()))
    {
      w->setEnabled(false);
      w->setProperty("unsupported", true);
    }
  }
  for (QWidget * w : findChildren<QWidget *>(QStringLiteral("HelpButton")))   // pomoc – jeszcze nie ma
    w->setEnabled(false);
  // Kolor strony (ColorButtonClick): menu z paletą, kolor jako ikona na przycisku
  FColor = FData.optionInt("Color", 0);
  connect(c<QPushButton>("ColorButton"), &QPushButton::clicked, this, [this] {
    QMenu * menu = SessionColor::createMenu(this, FColor, [this](int color) {
      FColor = color;
      updateColorButton();
    });
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto * b = c<QPushButton>("ColorButton");
    menu->popup(b->mapToGlobal(QPoint(0, b->height())));
  });
  updateColorButton();

  connect(c<QPushButton>("OKBtn"), &QPushButton::clicked, this, [this] { saveSession(); accept(); });
  // PrivateKeyViewButtonClick: linia klucza publicznego do authorized_keys
  connect(c<QPushButton>("PrivateKeyViewButton"), &QPushButton::clicked, this, [this] {
    PublicKey::display(this, c<BrowseEdit>("PrivateKeyEdit3")->text().trimmed());
  });
  // PrivateKeyMenu: PuTTYgen (gdy jest zainstalowany – pakiet putty/putty-tools), konwersja klucza
  // .ppk <-> OpenSSH (PuTTYgen: Conversions) i instalacja klucza na serwerze
  {
    auto * menu = new QMenu(this);
    QAction * puttygen = menu->addAction(tr("&Generate New Key Pair with PuTTYgen..."));
    connect(puttygen, &QAction::triggered, this, [] {
      QProcess::startDetached(QStandardPaths::findExecutable("puttygen"), {});
    });
    QAction * convert = menu->addAction(QString());
    connect(convert, &QAction::triggered, this, [this] {
      QString newFile;
      if (PublicKey::convert(this, c<BrowseEdit>("PrivateKeyEdit3")->text().trimmed(), newFile))
        c<BrowseEdit>("PrivateKeyEdit3")->setText(newFile);
    });
    connect(menu, &QMenu::aboutToShow, this, [this, puttygen, convert] {
      puttygen->setEnabled(!QStandardPaths::findExecutable("puttygen").isEmpty());
      const QString key = c<BrowseEdit>("PrivateKeyEdit3")->text().trimmed();
      const bool ppk = PublicKey::isPuttyKey(key);
      convert->setText(ppk ? tr("Convert to &OpenSSH Format...") : tr("Convert to &PuTTY Format (.ppk)..."));
      convert->setEnabled(QFileInfo(key).isFile());
    });
    menu->addSeparator();
    connect(menu->addAction(tr("&Install Public Key into Server...")), &QAction::triggered, this, [this] {
      // GetSessionData: bieżące wartości okna bez zatwierdzania zmian
      const SessionData backup = FData;
      saveSession();
      const SessionData current = FData;
      FData = backup;
      QString fileName = current.PublicKeyFile;
      if (PublicKey::upload(this, current, fileName))
      {
        c<BrowseEdit>("PrivateKeyEdit3")->setText(fileName);
        c<BrowseEdit>("PrivateKeyEdit3")->edit()->setFocus();
      }
    });
    c<QPushButton>("PrivateKeyToolsButton")->setMenu(menu);
  }
  auto updateKeyView = [this] {
    c<QPushButton>("PrivateKeyViewButton")->setEnabled(!c<BrowseEdit>("PrivateKeyEdit3")->text().trimmed().isEmpty());
  };
  connect(c<BrowseEdit>("PrivateKeyEdit3")->edit(), &QLineEdit::textChanged, this, updateKeyView);
  QTimer::singleShot(0, this, updateKeyView);
  connect(c<QPushButton>("CancelBtn"), &QPushButton::clicked, this, &QDialog::reject);
  connect(c<QPushButton>("CipherUpButton"), &QPushButton::clicked, this, [this] { moveListItem("CipherListBox", -1); });
  connect(c<QPushButton>("CipherDownButton"), &QPushButton::clicked, this, [this] { moveListItem("CipherListBox", 1); });
  connect(c<QPushButton>("KexUpButton"), &QPushButton::clicked, this, [this] { moveListItem("KexListBox", -1); });
  connect(c<QPushButton>("KexDownButton"), &QPushButton::clicked, this, [this] { moveListItem("KexListBox", 1); });
  // Każda zmiana: UpdateControls (DataChange)
  for (QCheckBox * w : findChildren<QCheckBox *>()) connect(w, &QCheckBox::toggled, this, &SiteAdvancedDialog::updateControls);
  for (QRadioButton * w : findChildren<QRadioButton *>()) connect(w, &QRadioButton::toggled, this, &SiteAdvancedDialog::updateControls);
  for (QComboBox * w : findChildren<QComboBox *>())
  {
    connect(w, &QComboBox::currentIndexChanged, this, &SiteAdvancedDialog::updateControls);
    connect(w, &QComboBox::editTextChanged, this, &SiteAdvancedDialog::updateControls);
  }
  for (QListWidget * w : findChildren<QListWidget *>()) connect(w, &QListWidget::currentRowChanged, this, &SiteAdvancedDialog::updateControls);
  connect(FTree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem * item) {
    if (item)
      if (auto * page = item->data(0, Qt::UserRole).value<QWidget *>())
        FPages->setCurrentWidget(page);
  });
  FPages->setCurrentWidget(c<QWidget>("EnvironmentSheet"));
  updateControls();
}

void SiteAdvancedDialog::initControls()
{
  const QStringList autoSwitch = {tr("Auto"), tr("Off"), tr("On")};   // ComboAutoSwitchInitialize
  for (const char * name : {"UtfCombo", "SFTPRealPathCombo", "SFTPBugSymlinkCombo", "SFTPBugSignedTSCombo",
                            "FtpListAllCombo", "FtpUseMlsdCombo", "FtpForcePasvIpCombo", "FtpHostCombo"})
  {
    c<QComboBox>(name)->clear();
    c<QComboBox>(name)->addItems(autoSwitch);
  }
  for (const auto & b : BugCombos)
  {
    c<QComboBox>(b[0])->clear();
    c<QComboBox>(b[0])->addItems(autoSwitch);
  }
  // Port lokalny tunelu: "Autoselect" i zakres z konfiguracji (TunnelLocalPortNumberLow/High)
  auto * port = c<QComboBox>("TunnelLocalPortNumberEdit");
  const QString autoselect = port->count() ? port->itemText(0) : tr("Autoselect");
  port->clear();
  port->addItem(autoselect);
  for (int p = 50000; p <= 50099; ++p)
    port->addItem(QString::number(p));
}

int SiteAdvancedDialog::proxyMethod() const
{
  // GetProxyMethod: lista zależna od protokołu (SSH: do Local; FTP i WebDAV/S3: do HTTP)
  const int p = FData.Protocol;
  const bool ssh = p == fsSFTP || p == fsSFTPonly || p == fsSCPonly;
  const char * combo = ssh ? "SshProxyMethodCombo" : p == fsFTP ? "FtpProxyMethodCombo" : "NeonProxyMethodCombo";
  const int i = c<QComboBox>(combo)->currentIndex();
  return (!ssh && i > pmHTTP) ? pmNone : i;
}

void SiteAdvancedDialog::loadSession()
{
  FNoUpdate = true;
  const SessionData & d = FData;
  for (const auto & f : BoolFields)
    c<QAbstractButton>(f.Control)->setChecked(d.optionBool(f.Key, f.Default));
  for (const auto & f : TextFields)
    setText(c<QWidget>(f.Control), d.option(f.Key, QString::fromUtf8(f.Default)));
  for (const auto & f : IntFields)
    c<QSpinBox>(f.Control)->setValue(d.optionInt(f.Key, f.Default));
  for (const auto & f : AutoSwitchFields)
    c<QComboBox>(f.Control)->setCurrentIndex(qBound(0, 2 - d.optionInt(f.Key, 2), 2));
  for (const auto & b : BugCombos)
    c<QComboBox>(b[0])->setCurrentIndex(qBound(0, d.optionInt(b[1], 0), 2));

  // Katalogi
  c<BrowseEdit>("LocalDirectoryEdit")->setText(d.LocalDirectory);
  c<QLineEdit>("RemoteDirectoryEdit")->setText(d.RemoteDirectory);
  // Środowisko
  (d.optionInt("ConsiderDST", 1) == 0 ? c<QRadioButton>("DSTModeWinCheck") : c<QRadioButton>("DSTModeUnixCheck"))->setChecked(true);
  c<QComboBox>("EOLTypeCombo")->setCurrentIndex(d.optionInt("EOLType", 0) == 0 ? 0 : 1);
  const int notUtf = d.optionInt("Utf", 2);
  c<QComboBox>("UtfCombo")->setCurrentIndex(notUtf == 0 ? 1 : notUtf == 1 ? 2 : 0);
  // TimeDifference (liczba zmiennoprzecinkowa w dniach) – port jej nie stosuje; pokazujemy 0
  c<QSpinBox>("TimeDifferenceEdit")->setValue(0);
  c<QSpinBox>("TimeDifferenceMinutesEdit")->setValue(0);
  c<QLineEdit>("RecycleBinPathEdit")->setText(d.option("RecycleBinPath", "/tmp").isEmpty() ? "/tmp" : d.option("RecycleBinPath", "/tmp"));
  // SFTP
  auto * sftpServer = c<QComboBox>("SftpServerEdit");
  sftpServer->setEditText(d.option("SftpServer").isEmpty() ? sftpServer->itemText(0) : d.option("SftpServer"));
  c<QCheckBox>("AllowScpFallbackCheck")->setChecked(d.Protocol == fsSFTP);
  const int maxVersion = d.optionInt("SFTPMaxVersion", -1);
  c<QComboBox>("SFTPMaxVersionCombo")->setCurrentIndex(maxVersion < 0 ? 0 : maxVersion + 1);
  // S3
  c<QComboBox>("S3UrlStyleCombo")->setCurrentIndex(d.optionInt("S3UrlStyle", 0) == 1 ? 1 : 0);
  // Uwierzytelnianie
  c<BrowseEdit>("PrivateKeyEdit3")->setText(d.PublicKeyFile);
  // Szyfry i wymiana kluczy (kolejność = priorytet)
  auto fillList = [](QListWidget * list, const QStringList & names, const Algorithm * algs, int count) {
    list->clear();
    for (const QString & n : names)
      for (int i = 0; i < count; ++i)
        if (n == QLatin1String(algs[i].Name))
        {
          auto * item = new QListWidgetItem(tr(algs[i].Caption), list);
          item->setData(Qt::UserRole, n);
        }
  };
  fillList(c<QListWidget>("CipherListBox"), algorithmList(d.option("Cipher"), DefaultCipherList), Ciphers, int(std::size(Ciphers)));
  fillList(c<QListWidget>("KexListBox"), algorithmList(d.option("KEX"), DefaultKexList), Kexes, int(std::size(Kexes)));
  // Połączenie
  c<QCheckBox>("BufferSizeCheck")->setChecked(d.optionInt("SendBuf", 262144) > 0 && d.optionBool("SshSimple", true));
  const int pingType = d.optionInt("PingType", 0);
  (pingType == 1 ? c<QRadioButton>("PingNullPacketButton") : pingType == 2 ? c<QRadioButton>("PingDummyCommandButton")
                                                                           : c<QRadioButton>("PingOffButton"))->setChecked(true);
  c<QSpinBox>("PingIntervalSecEdit")->setValue(d.optionInt("PingInterval", 0) * 60 + d.optionInt("PingIntervalSecs", 30));
  const int ftpPing = d.optionInt("FtpPingType", 2);
  (ftpPing == 1 || ftpPing == 2 ? c<QRadioButton>("FtpPingDummyCommandButton")
   : ftpPing == 3 ? c<QRadioButton>("FtpPingDirectoryListingButton") : c<QRadioButton>("FtpPingOffButton"))->setChecked(true);
  const int af = d.optionInt("AddressFamily", 0);
  (af == 1 ? c<QRadioButton>("IPv4Button") : af == 2 ? c<QRadioButton>("IPv6Button") : c<QRadioButton>("IPAutoButton"))->setChecked(true);
  // Powłoka
  auto * shell = c<QComboBox>("ShellEdit");
  shell->setEditText(d.option("Shell").isEmpty() ? shell->itemText(0) : d.option("Shell"));
  auto * returnVar = c<QComboBox>("ReturnVarEdit");
  returnVar->setEditText(d.option("ReturnVar").isEmpty() ? returnVar->itemText(0) : d.option("ReturnVar"));
  c<QCheckBox>("SCPLsFullTimeAutoCheck")->setChecked(d.optionInt("SCPLsFullTime", 2) != 1);
  // LookupUserGroups2 (TAutoSwitch: asOn 0, asOff 1, asAuto 2) – pole trójstanowe jak w WinSCP
  auto * lookup = c<QCheckBox>("LookupUserGroupsCheck");
  lookup->setTristate(true);
  const int lug = d.optionInt("LookupUserGroups2", 2);
  lookup->setCheckState(lug == 0 ? Qt::Checked : lug == 1 ? Qt::Unchecked : Qt::PartiallyChecked);
  // Pośrednik
  const int pm = d.optionInt("ProxyMethod", pmNone);
  c<QComboBox>("SshProxyMethodCombo")->setCurrentIndex(pm);
  c<QComboBox>("FtpProxyMethodCombo")->setCurrentIndex(pm <= pmHTTP ? pm : pmNone);
  c<QComboBox>("NeonProxyMethodCombo")->setCurrentIndex(pm <= pmHTTP ? pm : pmNone);
  c<QLineEdit>("ProxyPasswordEdit")->setText(d.ProxyPassword);
  const QString cmd = d.option("ProxyTelnetCommand", DefaultProxyTelnetCommand);
  c<QLineEdit>("ProxyTelnetCommandEdit")->setText(pm == pmCmd ? QString::fromLatin1(DefaultProxyTelnetCommand) : cmd);
  c<QLineEdit>("ProxyLocalCommandEdit")->setText(pm == pmCmd ? cmd : QString());
  // ProxyDNS zapisane jako (wartość + 2) % 3; lista Auto/No/Yes = 2 - wartość
  const int proxyDns = (d.optionInt("ProxyDNS", 1) + 1) % 3;
  c<QComboBox>("ProxyDNSCombo")->setCurrentIndex(2 - proxyDns);
  // Tunel
  c<QLineEdit>("TunnelPasswordEdit")->setText(d.TunnelPassword);
  auto * tunnelPort = c<QComboBox>("TunnelLocalPortNumberEdit");
  const int localPort = d.optionInt("TunnelLocalPortNumber", 0);
  tunnelPort->setEditText(localPort == 0 ? tunnelPort->itemText(0) : QString::number(localPort));
  // TLS: TLS 1.0 … 1.3 (TlsVersionToIndex)
  auto tlsIndex = [](int v) { return v <= 10 ? 0 : v == 11 ? 1 : v == 12 ? 2 : 3; };
  c<QComboBox>("MinTlsVersionCombo")->setCurrentIndex(tlsIndex(d.optionInt("MinTlsVersion", 12)));
  c<QComboBox>("MaxTlsVersionCombo")->setCurrentIndex(tlsIndex(d.optionInt("MaxTlsVersion", 13)));
  // Notatka
  c<QPlainTextEdit>("NoteMemo")->setPlainText(d.Note);
  FNoUpdate = false;
}

void SiteAdvancedDialog::updateColorButton()
{
  auto * b = c<QPushButton>("ColorButton");
  b->setIcon(FColor ? SessionColor::icon(FColor) : QIcon());
  b->setLayoutDirection(Qt::RightToLeft);   // ImageAlignment = iaRight
}

void SiteAdvancedDialog::saveSession()
{
  FData.setOptionInt("Color", FColor, 0);
  SessionData & d = FData;
  // Wyszarzone (niedziałające w porcie) pola zapisujemy tak samo – to wartości wczytane z pliku
  for (const auto & f : BoolFields)
    d.setOptionBool(f.Key, c<QAbstractButton>(f.Control)->isChecked(), f.Default);
  for (const auto & f : TextFields)
    d.setOption(f.Key, text(c<QWidget>(f.Control)), QString::fromUtf8(f.Default));
  for (const auto & f : IntFields)
    d.setOptionInt(f.Key, c<QSpinBox>(f.Control)->value(), f.Default);
  for (const auto & f : AutoSwitchFields)
    d.setOptionInt(f.Key, 2 - c<QComboBox>(f.Control)->currentIndex(), 2);
  for (const auto & b : BugCombos)
    d.setOptionInt(b[1], c<QComboBox>(b[0])->currentIndex(), 0);

  d.LocalDirectory = c<BrowseEdit>("LocalDirectoryEdit")->text().trimmed();
  d.RemoteDirectory = c<QLineEdit>("RemoteDirectoryEdit")->text().trimmed();
  d.setOptionInt("ConsiderDST", c<QRadioButton>("DSTModeWinCheck")->isChecked() ? 0 : 1, 1);
  d.setOptionInt("EOLType", c<QComboBox>("EOLTypeCombo")->currentIndex() == 0 ? 0 : 1, 0);
  const int utf = c<QComboBox>("UtfCombo")->currentIndex();
  d.setOptionInt("Utf", utf == 1 ? 0 : utf == 2 ? 1 : 2, 2);
  d.setOption("RecycleBinPath", c<QLineEdit>("RecycleBinPathEdit")->text(), "/tmp");

  auto * sftpServer = c<QComboBox>("SftpServerEdit");
  d.setOption("SftpServer", sftpServer->currentText() == sftpServer->itemText(0) ? QString() : sftpServer->currentText().trimmed());
  if (d.Protocol == fsSFTP || d.Protocol == fsSFTPonly)
    d.Protocol = c<QCheckBox>("AllowScpFallbackCheck")->isChecked() ? fsSFTP : fsSFTPonly;
  d.setOptionInt("SFTPMaxVersion", c<QComboBox>("SFTPMaxVersionCombo")->currentIndex() - 1, -1);
  d.setOptionInt("S3UrlStyle", c<QComboBox>("S3UrlStyleCombo")->currentIndex(), 0);
  d.PublicKeyFile = c<BrowseEdit>("PrivateKeyEdit3")->text().trimmed();

  auto listValue = [](QListWidget * list) {
    QStringList names;
    for (int i = 0; i < list->count(); ++i)
      names << list->item(i)->data(Qt::UserRole).toString();
    return names.join(',');
  };
  d.setOption("Cipher", listValue(c<QListWidget>("CipherListBox")), DefaultCipherList);
  d.setOption("KEX", listValue(c<QListWidget>("KexListBox")), DefaultKexList);

  const int pingType = c<QRadioButton>("PingNullPacketButton")->isChecked() ? 1 : c<QRadioButton>("PingDummyCommandButton")->isChecked() ? 2 : 0;
  d.setOptionInt("PingType", pingType, 0);
  const int ping = c<QSpinBox>("PingIntervalSecEdit")->value();
  d.setOptionInt("PingInterval", ping / 60, 0);
  d.setOptionInt("PingIntervalSecs", ping % 60, 30);
  const int ftpPing = c<QRadioButton>("FtpPingDummyCommandButton")->isChecked() ? 2
                      : c<QRadioButton>("FtpPingDirectoryListingButton")->isChecked() ? 3 : 0;
  d.setOptionInt("FtpPingType", ftpPing, 2);
  d.setOptionInt("AddressFamily", c<QRadioButton>("IPv4Button")->isChecked() ? 1 : c<QRadioButton>("IPv6Button")->isChecked() ? 2 : 0, 0);

  auto * shell = c<QComboBox>("ShellEdit");
  d.setOption("Shell", shell->currentText() == shell->itemText(0) ? QString() : shell->currentText().trimmed());
  const Qt::CheckState lug = c<QCheckBox>("LookupUserGroupsCheck")->checkState();
  d.setOption("LookupUserGroups2", lug == Qt::Checked ? "0" : lug == Qt::Unchecked ? "1" : "2", "2");
  d.setOption("SCPLsFullTime", c<QCheckBox>("SCPLsFullTimeAutoCheck")->isChecked() ? "2" : "1", "2");
  auto * returnVar = c<QComboBox>("ReturnVarEdit");
  d.setOption("ReturnVar", returnVar->currentText() == returnVar->itemText(0) ? QString() : returnVar->currentText().trimmed());

  const int pm = proxyMethod();
  d.setOptionInt("ProxyMethod", pm, pmNone);
  d.ProxyPassword = c<QLineEdit>("ProxyPasswordEdit")->text();
  d.setOption("ProxyTelnetCommand", pm == pmCmd ? c<QLineEdit>("ProxyLocalCommandEdit")->text()
                                                : c<QLineEdit>("ProxyTelnetCommandEdit")->text(), DefaultProxyTelnetCommand);
  d.setOptionInt("ProxyDNS", (2 - c<QComboBox>("ProxyDNSCombo")->currentIndex() + 2) % 3, 1);

  d.TunnelPassword = c<QLineEdit>("TunnelPasswordEdit")->text();
  auto * tunnelPort = c<QComboBox>("TunnelLocalPortNumberEdit");
  d.setOptionInt("TunnelLocalPortNumber", tunnelPort->currentText() == tunnelPort->itemText(0) ? 0 : tunnelPort->currentText().toInt(), 0);

  const int tls[] = {10, 11, 12, 13};
  d.setOptionInt("MinTlsVersion", tls[qBound(0, c<QComboBox>("MinTlsVersionCombo")->currentIndex(), 3)], 12);
  d.setOptionInt("MaxTlsVersion", tls[qBound(0, c<QComboBox>("MaxTlsVersionCombo")->currentIndex(), 3)], 13);
  d.Note = c<QPlainTextEdit>("NoteMemo")->toPlainText();
}

void SiteAdvancedDialog::moveListItem(const char * list, int delta)
{
  auto * l = c<QListWidget>(list);
  const int row = l->currentRow();
  if (row < 0 || row + delta < 0 || row + delta >= l->count())
    return;
  QListWidgetItem * item = l->takeItem(row);
  l->insertItem(row + delta, item);
  l->setCurrentRow(row + delta);
}

void SiteAdvancedDialog::updateControls()
{
  if (FNoUpdate)
    return;
  FNoUpdate = true;
  const int p = FData.Protocol;
  const bool ssh = p == fsSFTP || p == fsSFTPonly || p == fsSCPonly;
  const bool sftp = p == fsSFTP || p == fsSFTPonly, scp = p == fsSCPonly, ftp = p == fsFTP;
  const bool webdav = p == fsWebDAV, s3 = p == fsS3, neon = webdav || s3;
  const bool ssl = (ftp || webdav || s3) && FData.Ftps != 0;
  // enable z uwzględnieniem kontrolek wyszarzonych na stałe (nieobsługiwanych)
  auto enable = [](QWidget * w, bool on) { if (!w->property("unsupported").toBool()) w->setEnabled(on); };

  // Strony widoczne w drzewie (TabSheet->Enabled w UpdateControls)
  c<QWidget>("SftpSheet")->setProperty("pageEnabled", sftp);
  c<QWidget>("ScpSheet")->setProperty("pageEnabled", ssh);
  c<QWidget>("FtpSheet")->setProperty("pageEnabled", ftp);
  c<QWidget>("S3Sheet")->setProperty("pageEnabled", s3);
  c<QWidget>("WebDavSheet")->setProperty("pageEnabled", webdav);
  c<QWidget>("EncryptionSheet")->setProperty("pageEnabled", sftp);
  c<QWidget>("TunnelSheet")->setProperty("pageEnabled", ssh);
  c<QWidget>("SslSheet")->setProperty("pageEnabled", ssl);
  for (const char * page : {"AdvancedSheet", "KexSheet", "AuthSheet", "BugsSheet"})
    c<QWidget>(page)->setProperty("pageEnabled", ssh);
  // Strona powłoki: "SCP/Shell" albo "Shell" (LOGIN_SCP_SHELL_PAGE / LOGIN_SHELL_PAGE)
  FPages->setTabText(FPages->indexOf(c<QWidget>("ScpSheet")), scp ? tr("SCP/Shell") : tr("Shell"));
  c<QWidget>("ScpLsOptionsGroup")->setVisible(scp);
  c<QWidget>("OtherShellOptionsGroup")->setVisible(scp);

  // Połączenie
  enable(c<QWidget>("FtpPasvModeCheck"), ftp);
  c<QWidget>("PingGroup")->setVisible(!ftp);
  c<QWidget>("FtpPingGroup")->setVisible(ftp);
  enable(c<QWidget>("IPvGroup"), ssh || ftp);
  enable(c<QWidget>("IPAutoButton"), ssh);

  // Uwierzytelnianie
  const bool authGroup = !c<QCheckBox>("SshNoUserAuthCheck")->isChecked();
  enable(c<QWidget>("AuthenticationGroup"), authGroup);
  enable(c<QWidget>("AuthKIPasswordCheck"), authGroup && c<QCheckBox>("AuthKICheck")->isChecked());
  enable(c<QWidget>("AuthenticationParamsGroup"), authGroup);

  // Szyfry / KEX: przyciski przesuwania
  auto * ciphers = c<QListWidget>("CipherListBox");
  c<QWidget>("CipherUpButton")->setEnabled(ciphers->currentRow() > 0);
  c<QWidget>("CipherDownButton")->setEnabled(ciphers->currentRow() >= 0 && ciphers->currentRow() < ciphers->count() - 1);
  auto * kex = c<QListWidget>("KexListBox");
  c<QWidget>("KexUpButton")->setEnabled(kex->currentRow() > 0);
  c<QWidget>("KexDownButton")->setEnabled(kex->currentRow() >= 0 && kex->currentRow() < kex->count() - 1);

  // Pośrednik: lista zależna od protokołu i pola zależne od metody
  c<QWidget>("SshProxyMethodCombo")->setVisible(ssh);
  c<QWidget>("FtpProxyMethodCombo")->setVisible(ftp);
  c<QWidget>("NeonProxyMethodCombo")->setVisible(neon);
  const int pm = proxyMethod();
  const QString command = pm == pmCmd ? c<QLineEdit>("ProxyLocalCommandEdit")->text() : c<QLineEdit>("ProxyTelnetCommandEdit")->text();
  const bool hostPort = pm == pmSocks4 || pm == pmSocks5 || pm == pmHTTP || pm == pmTelnet;
  enable(c<QWidget>("ProxyHostEdit"), hostPort || (pm == pmCmd && command.contains("%proxyhost", Qt::CaseInsensitive)));
  enable(c<QWidget>("ProxyHostLabel"), c<QWidget>("ProxyHostEdit")->isEnabled());
  enable(c<QWidget>("ProxyPortEdit"), hostPort || (pm == pmCmd && command.contains("%proxyport", Qt::CaseInsensitive)));
  enable(c<QWidget>("ProxyPortLabel"), c<QWidget>("ProxyPortEdit")->isEnabled());
  enable(c<QWidget>("ProxyUsernameEdit"), (pm == pmSocks4 && (ssh || neon)) || pm == pmSocks5 || pm == pmHTTP ||
                                          ((pm == pmTelnet || pm == pmCmd) && command.contains("%user", Qt::CaseInsensitive)));
  enable(c<QWidget>("ProxyUsernameLabel"), c<QWidget>("ProxyUsernameEdit")->isEnabled());
  enable(c<QWidget>("ProxyPasswordEdit"), pm == pmSocks5 || pm == pmHTTP ||
                                          ((pm == pmTelnet || pm == pmCmd) && command.contains("%pass", Qt::CaseInsensitive)));
  enable(c<QWidget>("ProxyPasswordLabel"), c<QWidget>("ProxyPasswordEdit")->isEnabled());
  c<QWidget>("ProxySettingsGroup")->setVisible(ssh);
  enable(c<QWidget>("ProxySettingsGroup"), pm != pmNone && ssh);
  const bool local = pm == pmCmd;
  for (const char * w : {"ProxyLocalCommandEdit", "ProxyLocalCommandLabel", "ProxyLocalCommandBrowseButton", "ProxyLocalCommandHintText"})
    c<QWidget>(w)->setVisible(local);
  for (const char * w : {"ProxyTelnetCommandEdit", "ProxyTelnetCommandLabel", "ProxyTelnetCommandHintText"})
    c<QWidget>(w)->setVisible(!local);

  // Katalogi i środowisko
  enable(c<QWidget>("ResolveSymlinksCheck"), sftp || scp);
  enable(c<QWidget>("EOLTypeCombo"), sftp || scp);
  enable(c<QWidget>("DSTModeGroup"), sftp || scp);
  enable(c<QWidget>("UtfCombo"), sftp || ftp || scp);

  // Tunel, FTP
  const bool tunnel = c<QCheckBox>("TunnelCheck")->isChecked();
  enable(c<QWidget>("TunnelSessionGroup"), tunnel);
  enable(c<QWidget>("TunnelOptionsGroup"), tunnel);
  enable(c<QWidget>("TunnelAuthenticationParamsGroup"), tunnel);
  enable(c<QWidget>("FtpListAllCombo"), c<QComboBox>("FtpUseMlsdCombo")->currentIndex() == 1);   // MLSD wyłączone
  c<QWidget>("TlsAuthenticationGroup")->setVisible(ssl && (ftp || webdav));
  FNoUpdate = false;
  updateNavigationTree();
}

// UpdateNavigationTree: węzły z włączonych stron; Tag % 100 == 2 = podstrona poprzedniej strony
void SiteAdvancedDialog::updateNavigationTree()
{
  QWidget * current = FPages->currentWidget();
  const QSignalBlocker b(FTree);
  FTree->clear();
  QTreeWidgetItem * top = nullptr, * active = nullptr;
  for (int i = 0; i < FPages->count(); ++i)
  {
    QWidget * page = FPages->widget(i);
    const QVariant enabled = page->property("pageEnabled");
    if (enabled.isValid() && !enabled.toBool())
      continue;
    const bool indented = page->property("dfmTag").toInt() % 100 == 2;
    QString label = FPages->tabText(i);
    label.replace("&&", QChar(0xE000)).remove('&').replace(QChar(0xE000), "&");
    auto * item = (indented && top) ? new QTreeWidgetItem(top) : new QTreeWidgetItem(FTree);
    if (!indented)
      top = item;
    item->setText(0, label);
    item->setData(0, Qt::UserRole, QVariant::fromValue(page));
    if (page == current)
      active = item;
  }
  FTree->expandAll();
  if (!active)
  {
    FPages->setCurrentWidget(c<QWidget>("EnvironmentSheet"));
    active = FTree->topLevelItem(0);
  }
  FTree->setCurrentItem(active);
}
