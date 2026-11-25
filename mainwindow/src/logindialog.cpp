// SPDX-License-Identifier: GPL-3.0-or-later
// Okno logowania. Każda kontrolka ma pozycję, rozmiar i kotwice przepisane
// z upstream/source/forms/Login.dfm (nazwy obiektów zachowane), a logika
// widoczności z TLoginDialog::UpdateControls() w Login.cpp.
#include "logindialog.h"
#include "infodialogs.h"
#include "configtools.h"
#include "msgdlg.h"
#include <QFile>
#include <QDir>
#include <QProcess>
#include <QTextStream>
#include <QStandardPaths>
#include "siteadvanced.h"
#include "importsessions.h"
#include "passworddialogs.h"
#include "config.h"
#include "anchors.h"
#include "config.h"
#include "preferences.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

enum { ptSFTP, ptSCP, ptFTP, ptWebDAV, ptS3 };   // pozycje TransferProtocolCombo
enum ItemKind { ikNewSite = 1, ikSite, ikFolder };
constexpr int KindRole = Qt::UserRole;
constexpr int NameRole = Qt::UserRole + 1;

QIcon icon(const char * themeName, QStyle::StandardPixmap fallback)
{
  return QIcon::fromTheme(QString::fromLatin1(themeName), qApp->style()->standardIcon(fallback));
}

QLabel * label(const QString & text, QWidget * buddy = nullptr)
{
  auto * l = new QLabel(text);
  if (buddy) l->setBuddy(buddy);
  return l;
}

// VCL bsSplitButton: klik = akcja, strzałka = menu
QToolButton * splitButton(const QString & text, QMenu * menu)
{
  auto * b = new QToolButton;
  b->setText(text);
  b->setMenu(menu);
  b->setPopupMode(QToolButton::MenuButtonPopup);
  b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  // Przyciski VCL, nie płaskie przyciski paska narzędzi
  b->setProperty("vclbutton", true);   // wygląd: arkusz WinLook (motyw jasny/ciemny)
  return b;
}

QWidget * panel(QWidget * parent = nullptr)
{
  return new QWidget(parent);
}

} // namespace

LoginDialog::LoginDialog(QWidget * parent) : QDialog(parent)
{
  // object LoginDialog: Caption = 'Login', ClientWidth = 873, ClientHeight = 411
  setWindowTitle(tr("Login"));
  resize(873, 411);
  setMinimumSize(660 - 16, 399 - 39);  // VCL Constraints liczą ramkę okna

  auto * root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);
  auto * top = new QHBoxLayout;
  top->setSpacing(0);
  root->addLayout(top, 1);

  auto * SitesPanel = panel();             // Align = alClient
  top->addWidget(SitesPanel, 1);
  buildSitesPanel(SitesPanel);

  auto * MainPanel = panel();              // Align = alRight, Width = 401
  MainPanel->setFixedWidth(401);
  top->addWidget(MainPanel);
  auto * mainLayout = new QVBoxLayout(MainPanel);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);
  auto * SitePanel = panel();
  mainLayout->addWidget(SitePanel, 1);
  buildSitePanel(SitePanel);
  auto * ButtonPanel = panel();            // Align = alBottom, Height = 34
  ButtonPanel->setFixedHeight(34);
  mainLayout->addWidget(ButtonPanel);
  buildButtonPanel(ButtonPanel);

  auto * ShowAgainPanel = panel();         // Align = alBottom, Height = 24
  ShowAgainPanel->setFixedHeight(24);
  root->addWidget(ShowAgainPanel);
  auto * a = new AnchorHost(ShowAgainPanel, {873, 24});
  // ShowLoginWhenNoSession
  auto * showAgain = a->place(new QCheckBox(tr("&Show Login dialog on startup and when the last session is closed")),
                              12, 0, 405, 17);
  showAgain->setChecked(config().ShowLoginWhenNoSession);
  connect(showAgain, &QCheckBox::toggled, this, [](bool on) {
    config().ShowLoginWhenNoSession = on;
    config().save();
  });

  populateTree();
  selectNewSite();
}

void LoginDialog::buildSitesPanel(QWidget * p)
{
  auto * a = new AnchorHost(p, {472, 387});

  SessionTree = a->place(new QTreeWidget, 8, 8, 456, 342, akLeft | akTop | akRight | akBottom);
  SessionTree->setHeaderHidden(true);
  SessionTree->setIndentation(19);
  connect(SessionTree, &QTreeWidget::currentItemChanged, this, &LoginDialog::sessionTreeChanged);
  connect(SessionTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem * i) {
    if (i && i->data(0, KindRole).toInt() == ikSite)
      accept();
  });

  auto * toolsMenu = new QMenu(this);       // object ToolsPopupMenu
  // TLoginDialog::ImportActionExecute: wybrane strony dopisane (albo zastąpione) w WinSCP.ini
  connect(toolsMenu->addAction(tr("&Import Sites...")), &QAction::triggered, this, [this] {
    ImportSessionsDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted)
      return;
    QString last;
    for (SessionData s : dlg.selectedSessions())
    {
      // Hasła z importu (FileZilla) zapisane jak w WinSCP – przy haśle głównym zaszyfrowane nim
      if (s.hasPassword())
      {
        const QString master = config().UseMasterPassword ? config().masterPassword(true) : QString();
        s.storePasswords(!config().UseMasterPassword || !master.isEmpty(), master);
      }
      SiteStore::saveSite(s);
      last = s.Name;
    }
    populateTree(last);
  });
  toolsMenu->addSeparator();
  // ImportActionExecute / ExportActionExecute / CleanUpActionExecute
  connect(toolsMenu->addAction(tr("Import/&Restore Configuration...")), &QAction::triggered, this, [this] {
    if (ConfigTools::importConfiguration(this))
      reject();
  });
  connect(toolsMenu->addAction(tr("&Export/Backup Configuration...")), &QAction::triggered, this,
          [this] { ConfigTools::exportConfiguration(this); });
  connect(toolsMenu->addAction(tr("&Clean Up...")), &QAction::triggered, this, [this] {
    if (ConfigTools::cleanup(this))
      populateTree(QString());
  });
  toolsMenu->addSeparator();
  connect(toolsMenu->addAction(tr("&Preferences...")), &QAction::triggered, this, [this] {
    PreferencesDialog dlg(this);
    if (dlg.exec() == QDialog::Accepted && dlg.restartRequired())
    {
      ConfigTools::restartApplication();
      reject();
    }
  });
  connect(toolsMenu->addAction(tr("A&bout...")), &QAction::triggered, this, [this] { InfoDialogs::about(this); });
  ToolsMenuButton = a->place(new QPushButton(tr("&Tools")), 8, 356, 108, 25, akLeft | akBottom);
  ToolsMenuButton->setMenu(toolsMenu);

  auto * manageMenu = new QMenu(this);      // object ManageSitePopupMenu
  manageMenu->addSection(tr("Site"));
  connect(manageMenu->addAction(icon("document-edit", QStyle::SP_FileIcon), tr("&Edit")), &QAction::triggered,
          this, [this] { setEditable(true); });
  connect(manageMenu->addAction(icon("edit-delete", QStyle::SP_TrashIcon), tr("&Delete")), &QAction::triggered,
          this, &LoginDialog::deleteSite);
  connect(manageMenu->addAction(tr("&Clone to New Site")), &QAction::triggered, this, [this] {
    const SessionData d = fieldsToSession();
    selectNewSite();
    loadSite(d);
    FCurrent.Name.clear();
    updateControls();
  });
  manageMenu->addSeparator();
  // DesktopIconAction: plik .desktop uruchamiający program z nazwą strony
  FDesktopIconAction = manageMenu->addAction(tr("Desktop &Icon"));
  connect(FDesktopIconAction, &QAction::triggered, this, [this] {
    const QString name = FCurrent.Name;
    if (name.isEmpty())
      return;
    if (!MessageDlg::confirm(this, MessageDlg::mainInstruction(tr("Create desktop shortcut for site '%1'?").arg(name))))
      return;
    QString error;
    if (!createDesktopShortcut(name, error))
      MessageDlg::operationError(this, error);
  });
  connect(manageMenu, &QMenu::aboutToShow, this, [this] { FDesktopIconAction->setEnabled(!FCurrent.Name.isEmpty()); });
  ManageButton = a->place(new QPushButton(tr("&Manage")), 356, 356, 108, 25, akRight | akBottom);
  ManageButton->setMenu(manageMenu);
}

void LoginDialog::buildSitePanel(QWidget * p)
{
  FSiteAnchors = new AnchorHost(p, {401, 353});

  BasicGroup = FSiteAnchors->place(new QGroupBox(tr("Session")), 2, 8, 391, 258, akLeft | akTop | akRight);
  auto * a = new AnchorHost(BasicGroup, {391, 258});

  TransferProtocolCombo = a->place(new QComboBox, 8, 40, 164, 23);
  TransferProtocolCombo->addItems({"SFTP", "SCP", "FTP", "WebDAV", "Amazon S3"});
  TransferProtocolView = a->place(new QLineEdit, 8, 40, 164, 23);
  TransferProtocolView->setReadOnly(true);
  a->place(label(tr("&File protocol:"), TransferProtocolCombo), 8, 22, 160, 16);

  FtpsCombo = a->place(new QComboBox, 178, 40, 204, 23);
  FtpsCombo->addItems({tr("No encryption"), tr("TLS/SSL Implicit encryption"), tr("TLS/SSL Explicit encryption")});
  WebDavsCombo = a->place(new QComboBox, 178, 40, 204, 23);
  WebDavsCombo->addItems({tr("No encryption"), tr("TLS/SSL Implicit encryption")});
  EncryptionView = a->place(new QLineEdit, 178, 40, 204, 23);
  EncryptionView->setReadOnly(true);
  EncryptionLabel = a->place(label(tr("&Encryption:"), FtpsCombo), 178, 22, 160, 16);

  HostNameEdit = a->place(new QLineEdit, 8, 87, 266, 23, akLeft | akTop | akRight);
  a->place(label(tr("&Hostname:"), HostNameEdit), 8, 69, 160, 16);
  PortNumberEdit = a->place(new QSpinBox, 280, 87, 102, 23, akTop | akRight);
  PortNumberEdit->setRange(1, 65535);
  PortNumberEdit->setValue(22);
  a->place(label(tr("Po&rt number:"), PortNumberEdit), 280, 69, 100, 16, akTop | akRight);

  UserNameEdit = a->place(new QLineEdit, 8, 134, 184, 23);
  UserNameLabel = a->place(label(tr("&Username:"), UserNameEdit), 8, 116, 184, 16);
  PasswordEdit = a->place(new QLineEdit, 198, 134, 184, 23, akLeft | akTop | akRight);
  PasswordEdit->setEchoMode(QLineEdit::Password);
  PasswordLabel = a->place(label(tr("&Password:"), PasswordEdit), 198, 116, 184, 16);

  BasicFtpPanel = a->place(panel(), 8, 166, 374, 26, akLeft | akTop | akRight);
  auto * fa = new AnchorHost(BasicFtpPanel, {374, 26});
  AnonymousLoginCheck = fa->place(new QCheckBox(tr("A&nonymous login")), 2, 0, 182, 17);
  // TLoginDialog::AnonymousLoginCheckClick: anonymous / anonymous@example.com, pola zablokowane
  connect(AnonymousLoginCheck, &QCheckBox::toggled, this, [this](bool on) {
    if (on)
    {
      UserNameEdit->setText("anonymous");
      PasswordEdit->setText("anonymous@example.com");
    }
    UserNameEdit->setEnabled(!on);
    PasswordEdit->setEnabled(!on);
  });

  BasicS3Panel = a->place(panel(), 8, 166, 374, 31, akLeft | akTop | akRight);  // Login.cpp: Top = BasicFtpPanel->Top
  auto * sa = new AnchorHost(BasicS3Panel, {374, 31});
  sa->place(new QCheckBox(tr("&Credentials from AWS environment:")), 2, 3, 245, 17, akLeft | akTop | akRight);
  sa->place(new QComboBox, 253, 0, 121, 23, akTop | akRight)->addItem(tr("Default"));

  auto * saveMenu = new QMenu(this);        // object SaveDropDownMenu
  connect(saveMenu->addAction(tr("&Save")), &QAction::triggered, this, [this] { saveSession(false); });
  connect(saveMenu->addAction(tr("Save &As...")), &QAction::triggered, this, [this] { saveSession(true); });
  SaveButton = a->place(splitButton(tr("&Save"), saveMenu), 8, 221, 108, 25, akLeft | akBottom);
  SaveButton->setIcon(icon("document-save", QStyle::SP_DialogSaveButton));
  connect(SaveButton, &QToolButton::clicked, this, [this] { saveSession(false); });

  EditButton = a->place(new QPushButton(tr("&Edit")), 8, 221, 108, 25, akLeft | akBottom);
  EditButton->setIcon(icon("accessories-text-editor", QStyle::SP_FileIcon));
  connect(EditButton, &QPushButton::clicked, this, [this] { setEditable(true); });
  EditCancelButton = a->place(new QPushButton(tr("Cancel")), 122, 221, 80, 25, akLeft | akBottom);
  connect(EditCancelButton, &QPushButton::clicked, this, [this] { sessionTreeChanged(); });

  auto * advMenu = new QMenu(this);         // object SessionAdvancedPopupMenu
  advMenu->addSection(tr("Session"));
  connect(advMenu->addAction(tr("A&dvanced...")), &QAction::triggered, this, &LoginDialog::advanced);
  AdvancedButton = a->place(splitButton(tr("A&dvanced..."), advMenu), 274, 221, 108, 25, akRight | akBottom);
  connect(AdvancedButton, &QToolButton::clicked, this, &LoginDialog::advanced);

  NoteGroup = FSiteAnchors->place(new QGroupBox(tr("Note")), 2, 272, 391, 78, akLeft | akTop | akRight | akBottom);
  auto * na = new AnchorHost(NoteGroup, {391, 78});
  NoteMemo = na->place(new QPlainTextEdit, 8, 17, 375, 52, akLeft | akTop | akRight | akBottom);
  NoteMemo->setReadOnly(true);
  NoteMemo->setFrameShape(QFrame::NoFrame);
  NoteMemo->viewport()->setAutoFillBackground(false);

  connect(TransferProtocolCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::protocolChanged);
  connect(FtpsCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::protocolChanged);
  connect(WebDavsCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::protocolChanged);
}

void LoginDialog::buildButtonPanel(QWidget * p)
{
  auto * a = new AnchorHost(p, {401, 34});
  auto * loginMenu = new QMenu(this);       // object LoginDropDownMenu
  connect(loginMenu->addAction(icon("network-connect", QStyle::SP_DialogOkButton), tr("Login")),
          &QAction::triggered, this, &QDialog::accept);
  LoginButton = a->place(splitButton(tr("Login"), loginMenu), 113, 3, 108, 25, akRight | akBottom);
  LoginButton->setIcon(icon("network-connect", QStyle::SP_DialogOkButton));
  LoginButton->setProperty("defaultbutton", true);   // Default = True
  connect(LoginButton, &QToolButton::clicked, this, &QDialog::accept);

  auto * CloseButton = a->place(new QPushButton(tr("Close")), 227, 3, 80, 25, akRight | akBottom);
  connect(CloseButton, &QPushButton::clicked, this, &QDialog::reject);
  a->place(new QPushButton(tr("Help")), 313, 3, 80, 25, akRight | akBottom)->setEnabled(false);
}

// Strony z SiteStore; '/' w nazwie tworzy foldery (jak w WinSCP)
void LoginDialog::populateTree(const QString & select)
{
  const QSignalBlocker b(SessionTree);
  SessionTree->clear();
  auto * newSite = new QTreeWidgetItem(SessionTree, {tr("New Site")});
  newSite->setIcon(0, icon("list-add", QStyle::SP_FileDialogNewFolder));
  newSite->setData(0, KindRole, ikNewSite);

  QTreeWidgetItem * toSelect = nullptr;
  for (const SessionData & s : SiteStore::load())
  {
    QTreeWidgetItem * parent = SessionTree->invisibleRootItem();
    const QStringList parts = s.Name.split('/');
    for (int i = 0; i < parts.size() - 1; ++i)
    {
      QTreeWidgetItem * folder = nullptr;
      for (int c = 0; c < parent->childCount(); ++c)
        if (parent->child(c)->data(0, KindRole).toInt() == ikFolder && parent->child(c)->text(0) == parts[i])
          folder = parent->child(c);
      if (!folder)
      {
        folder = new QTreeWidgetItem(parent, {parts[i]});
        folder->setIcon(0, icon("folder", QStyle::SP_DirIcon));
        folder->setData(0, KindRole, ikFolder);
        folder->setExpanded(true);
      }
      parent = folder;
    }
    auto * item = new QTreeWidgetItem(parent, {parts.last()});
    item->setIcon(0, icon("network-server", QStyle::SP_ComputerIcon));
    item->setData(0, KindRole, ikSite);
    item->setData(0, NameRole, s.Name);
    if (s.Name == select)
      toSelect = item;
  }
  SessionTree->expandAll();
  if (toSelect)
    SessionTree->setCurrentItem(toSelect);
}

void LoginDialog::selectNewSite()
{
  SessionTree->setCurrentItem(SessionTree->topLevelItem(0));
  sessionTreeChanged();
}

void LoginDialog::selectSiteByName(const QString & name)
{
  QTreeWidgetItemIterator it(SessionTree);
  for (; *it; ++it)
    if ((*it)->data(0, NameRole).toString() == name)
    {
      SessionTree->setCurrentItem(*it);
      sessionTreeChanged();
      return;
    }
}

void LoginDialog::setProtocol(int comboIndex)
{
  TransferProtocolCombo->setCurrentIndex(comboIndex);
}

int LoginDialog::protocolToCombo(int fs)
{
  switch (fs)
  {
    case fsSCPonly: return ptSCP;
    case fsFTP: return ptFTP;
    case fsWebDAV: return ptWebDAV;
    case fsS3: return ptS3;
    default: return ptSFTP;
  }
}

int LoginDialog::comboToProtocol() const
{
  switch (TransferProtocolCombo->currentIndex())
  {
    case ptSCP: return fsSCPonly;
    case ptFTP: return fsFTP;
    case ptWebDAV: return fsWebDAV;
    case ptS3: return fsS3;
    default: return FCurrent.Protocol == fsSFTPonly ? fsSFTPonly : fsSFTP;
  }
}

void LoginDialog::sessionTreeChanged()
{
  auto * item = SessionTree->currentItem();
  const int kind = item ? item->data(0, KindRole).toInt() : ikNewSite;
  FNewSite = (kind == ikNewSite);
  SessionData d;
  if (kind == ikSite)
  {
    const QString name = item->data(0, NameRole).toString();
    for (const SessionData & s : SiteStore::load())
      if (s.Name == name)
        d = s;
  }
  loadSite(d);
  LoginButton->setText(kind == ikFolder ? tr("Open") : tr("Login"));
  setEditable(FNewSite);
}

void LoginDialog::loadSite(const SessionData & d)
{
  FCurrent = d;
  const QSignalBlocker b1(TransferProtocolCombo), b2(FtpsCombo), b3(WebDavsCombo);
  TransferProtocolCombo->setCurrentIndex(protocolToCombo(d.Protocol));
  FtpsCombo->setCurrentIndex(d.Ftps == 1 ? 1 : d.Ftps >= 2 ? 2 : 0);
  WebDavsCombo->setCurrentIndex(d.Ftps != 0 ? 1 : 0);
  HostNameEdit->setText(d.HostName);
  PortNumberEdit->setValue(d.PortNumber);
  UserNameEdit->setText(d.UserName);
  // Zapisane hasło w polu (jak WinSCP); zaszyfrowane hasłem głównym – dopiero gdy je znamy,
  // inaczej odszyfrowanie przy połączeniu
  SessionData withPasswords = d;
  QString error;
  if (!withPasswords.needsMasterPassword() || !config().masterPassword(false).isEmpty())
    withPasswords.loadPasswords(config().masterPassword(false), error);
  FCurrent.ProxyPassword = withPasswords.ProxyPassword;
  FCurrent.TunnelPassword = withPasswords.TunnelPassword;
  PasswordEdit->setText(withPasswords.Password);
  NoteMemo->setPlainText(d.Note);
  FDefaultPort = defaultPort();
}

SessionData LoginDialog::fieldsToSession() const
{
  SessionData d = FCurrent;
  d.Protocol = comboToProtocol();
  // FtpsCombo: brak / TLS/SSL niejawne (ftpsImplicit = 1) / TLS/SSL jawne (ftpsExplicitTls = 3)
  // WebDavsCombo: brak / TLS/SSL (ftpsImplicit = 1, czyli HTTPS)
  d.Ftps = d.Protocol == fsFTP ? QList<int>{0, 1, 3}.value(FtpsCombo->currentIndex())
         : d.Protocol == fsWebDAV || d.Protocol == fsS3 ? (WebDavsCombo->currentIndex() == 1 ? 1 : 0) : 0;
  d.HostName = HostNameEdit->text().trimmed();
  d.PortNumber = PortNumberEdit->value();
  d.UserName = UserNameEdit->text().trimmed();
  d.Password = PasswordEdit->text();
  return d;
}

SessionData LoginDialog::session() const
{
  return fieldsToSession();
}

void LoginDialog::setEditable(bool editable)
{
  FEditable = editable;
  updateControls();
}

int LoginDialog::defaultPort() const
{
  switch (TransferProtocolCombo->currentIndex())
  {
    case ptFTP: return FtpsCombo->currentIndex() == 1 ? 990 : 21;
    case ptWebDAV:
    case ptS3: return WebDavsCombo->currentIndex() == 1 ? 443 : 80;
    default: return 22;
  }
}

void LoginDialog::protocolChanged()
{
  // TLoginDialog::TransferProtocolComboChange – podmień port tylko jeśli był domyślny
  // Przełączenie na S3: domyślnie Amazon przez HTTPS (S3HostName, ftpsImplicit w WinSCP)
  if (sender() == TransferProtocolCombo && TransferProtocolCombo->currentIndex() == ptS3)
  {
    const QSignalBlocker b(WebDavsCombo);
    WebDavsCombo->setCurrentIndex(1);
    if (HostNameEdit->text().trimmed().isEmpty())
      HostNameEdit->setText("s3.amazonaws.com");
  }
  const int port = defaultPort();
  if (PortNumberEdit->value() == FDefaultPort)
    PortNumberEdit->setValue(port);
  FDefaultPort = port;
  updateControls();
}

void LoginDialog::updateControls()
{
  const int proto = TransferProtocolCombo->currentIndex();
  const bool ftp = proto == ptFTP, webdav = proto == ptWebDAV, s3 = proto == ptS3;
  const bool ed = FEditable;

  TransferProtocolCombo->setVisible(ed);
  TransferProtocolView->setVisible(!ed);
  TransferProtocolView->setText(TransferProtocolCombo->currentText());
  EncryptionLabel->setVisible(ftp || webdav || s3);
  FtpsCombo->setVisible(ed && ftp);
  WebDavsCombo->setVisible(ed && (webdav || s3));
  EncryptionView->setVisible(!ed && (ftp || webdav || s3));
  EncryptionView->setText(ftp ? FtpsCombo->currentText() : WebDavsCombo->currentText());

  for (QLineEdit * e : {HostNameEdit, UserNameEdit})
    e->setReadOnly(!ed);
  PortNumberEdit->setReadOnly(!ed);
  PortNumberEdit->setButtonSymbols(ed ? QAbstractSpinBox::UpDownArrows : QAbstractSpinBox::NoButtons);
  UserNameLabel->setText(s3 ? tr("&Access key ID:") : tr("&Username:"));
  PasswordLabel->setText(s3 ? tr("&Secret access key:") : tr("&Password:"));

  // BasicGroup->Height = FBasicGroupBaseHeight + wysokość widocznego panelu
  const bool ftpPanel = ftp && ed, s3Panel = s3 && ed;
  BasicFtpPanel->setVisible(ftpPanel);
  BasicS3Panel->setVisible(s3Panel);
  const int groupHeight = (258 - 26 - 31) + (ftpPanel ? 26 : 0) + (s3Panel ? 31 : 0);
  const QRect g = FSiteAnchors->designRect(BasicGroup);
  FSiteAnchors->setDesignRect(BasicGroup, QRect(g.x(), g.y(), g.width(), groupHeight));
  const int noteTop = g.y() + groupHeight + 6;   // FNoteGroupOffset
  const QRect n = FSiteAnchors->designRect(NoteGroup);
  FSiteAnchors->setDesignRect(NoteGroup, QRect(n.x(), noteTop, n.width(), (272 + 78) - noteTop));
  NoteGroup->setVisible(!NoteMemo->toPlainText().isEmpty());

  SaveButton->setVisible(ed);
  EditButton->setVisible(!ed);
  EditCancelButton->setVisible(ed && !FNewSite);
}

// Odpowiednik okna "Save session as site"
void LoginDialog::saveSession(bool saveAs)
{
  SessionData d = fieldsToSession();
  if (d.HostName.isEmpty())
  {
    MessageDlg::warning(this, tr("Host name must be specified."));
    return;
  }
  // DoSaveSession: "Zapisz hasło" domyślnie, gdy strona już je miała albo jest hasło główne
  // (bez niego zapis hasła jest "niezalecany"); anonimowe logowanie – zawsze
  const bool notRecommended = !config().UseMasterPassword && d.UserName.compare("anonymous", Qt::CaseInsensitive) != 0;
  const bool canSave = d.hasPassword() || d.hasStoredPassword();
  bool savePassword = d.hasStoredPassword() || !notRecommended;
  if (FNewSite || saveAs || d.Name.isEmpty() || (canSave && !savePassword))
  {
    QStringList folders;
    for (const SessionData & s : SiteStore::load())
      if (s.Name.contains('/') && !folders.contains(s.Name.section('/', 0, -2)))
        folders << s.Name.section('/', 0, -2);
    folders.sort(Qt::CaseInsensitive);
    QString name = d.Name.isEmpty() ? d.defaultName() : d.Name;
    if (!PasswordDialogs::saveSession(this, name, savePassword, canSave, notRecommended, folders))
      return;
    d.Name = name;
  }
  if (savePassword && config().UseMasterPassword && config().masterPassword(true).isEmpty())
    return;
  d.storePasswords(savePassword, savePassword && config().UseMasterPassword ? config().masterPassword(false) : QString());
  if (!SiteStore::saveSite(d))
  {
    MessageDlg::operationError(this, tr("Cannot write to \"%1\".").arg(SiteStore::path()));
    return;
  }
  populateTree(d.Name);
  sessionTreeChanged();
}

void LoginDialog::deleteSite()
{
  auto * item = SessionTree->currentItem();
  if (!item || item->data(0, KindRole).toInt() != ikSite)
    return;
  const QString name = item->data(0, NameRole).toString();
  if (!MessageDlg::confirm(this, tr("Delete site '%1'?").arg(name), MessageDlg::OK | MessageDlg::Cancel))
    return;
  SiteStore::removeSite(name);
  populateTree();
  selectNewSite();
}

// TLoginDialog::SessionAdvancedActionExecute: okno na bieżących polach (protokół, szyfrowanie)
void LoginDialog::advanced()
{
  SiteAdvancedDialog dlg(this, fieldsToSession());
  if (dlg.exec() != QDialog::Accepted)
    return;
  const SessionData d = dlg.session();
  // Pola z okna logowania zostają; z okna zaawansowanego bierzemy resztę
  FCurrent.Protocol = d.Protocol;
  FCurrent.PublicKeyFile = d.PublicKeyFile;
  FCurrent.RemoteDirectory = d.RemoteDirectory;
  FCurrent.LocalDirectory = d.LocalDirectory;
  FCurrent.Note = d.Note;
  FCurrent.Options = d.Options;
  FCurrent.ProxyPassword = d.ProxyPassword;
  FCurrent.TunnelPassword = d.TunnelPassword;
  NoteMemo->setPlainText(d.Note);
  if (!FEditable)
  {
    // Jak w WinSCP: zmiana zaawansowanych ustawień zapisanej strony przełącza w tryb edycji
    setEditable(true);
  }
}

// CreateDesktopSessionShortCut: ~/Pulpit/<strona>.desktop, Exec = ten program z nazwą strony
bool LoginDialog::createDesktopShortcut(const QString & site, QString & error)
{
  const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
  if (desktop.isEmpty() || !QDir().mkpath(desktop))
  {
    error = tr("Cannot find desktop folder.");
    return false;
  }
  // Argument w Exec: cudzysłowy, escapowane " ` $ \ (specyfikacja Desktop Entry), % podwojone
  auto quote = [](QString v) {
    v.replace('\\', "\\\\").replace('"', "\\\"").replace('`', "\\`").replace('$', "\\$").replace('%', "%%");
    return '"' + v + '"';
  };
  const QString app = qEnvironmentVariable("APPIMAGE", QCoreApplication::applicationFilePath());
  const QString leaf = site.mid(site.lastIndexOf('/') + 1);
  QString fileName = site;
  fileName.replace('/', " - ");
  const QString path = desktop + "/" + fileName + ".desktop";
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    error = f.errorString();
    return false;
  }
  QTextStream out(&f);
  out << "[Desktop Entry]\n"
      << "Type=Application\n"
      << "Version=1.0\n"
      << "Name=" << leaf << "\n"
      << "Comment=" << QCoreApplication::applicationName() << ": " << site << "\n"
      << "Exec=" << quote(app) << " " << quote(site) << "\n"
      << "Icon=network-server\n"
      << "Terminal=false\n"
      << "Categories=Network;FileTransfer;\n";
  out.flush();
  f.close();
  f.setPermissions(f.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
  // GNOME: plik uruchamialny dopiero po oznaczeniu jako zaufany
  QProcess::execute("gio", {"set", path, "metadata::trusted", "true"});
  return true;
}
