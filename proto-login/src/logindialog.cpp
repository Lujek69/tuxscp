// SPDX-License-Identifier: GPL-3.0-or-later
// Prototyp okna logowania. Każda kontrolka ma pozycję, rozmiar i kotwice
// przepisane z upstream/source/forms/Login.dfm (nazwy obiektów zachowane),
// a logika widoczności z TLoginDialog::UpdateControls() w Login.cpp.
#include "logindialog.h"
#include "anchors.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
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

enum { ptSFTP, ptSCP, ptFTP, ptWebDAV, ptS3 };
enum ItemKind { ikNewSite = 1, ikSite, ikFolder };
constexpr int KindRole = Qt::UserRole;
constexpr int DataRole = Qt::UserRole + 1;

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
  return b;
}

QWidget * panel(QWidget * parent = nullptr)
{
  auto * p = new QWidget(parent);
  p->setAutoFillBackground(false);
  return p;
}

} // namespace

Q_DECLARE_METATYPE(SiteData)

LoginDialog::LoginDialog(QWidget * parent) : QDialog(parent)
{
  // object LoginDialog: Caption = 'Login', ClientWidth = 873, ClientHeight = 411,
  // Constraints.MinWidth = 660, Constraints.MinHeight = 399
  setWindowTitle(tr("Login"));
  resize(873, 411);
  setMinimumSize(660 - 16, 399 - 39); // VCL Constraints liczą ramkę okna
  setSizeGripEnabled(false);

  auto * root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  auto * top = new QHBoxLayout;
  top->setSpacing(0);
  root->addLayout(top, 1);

  // object SitesPanel: Align = alClient (472 x 387)
  auto * SitesPanel = panel();
  top->addWidget(SitesPanel, 1);
  buildSitesPanel(SitesPanel);

  // object MainPanel: Align = alRight, Width = 401
  auto * MainPanel = panel();
  MainPanel->setFixedWidth(401);
  top->addWidget(MainPanel);
  auto * mainLayout = new QVBoxLayout(MainPanel);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  // object SitePanel: Align = alClient (401 x 353)
  auto * SitePanel = panel();
  mainLayout->addWidget(SitePanel, 1);
  buildSitePanel(SitePanel);

  // object ButtonPanel: Align = alBottom, Height = 34
  auto * ButtonPanel = panel();
  ButtonPanel->setFixedHeight(34);
  mainLayout->addWidget(ButtonPanel);
  buildButtonPanel(ButtonPanel);

  // object ShowAgainPanel: Align = alBottom, Height = 24
  auto * ShowAgainPanel = panel();
  ShowAgainPanel->setFixedHeight(24);
  root->addWidget(ShowAgainPanel);
  auto * a = new AnchorHost(ShowAgainPanel, {873, 24});
  auto * ShowAgainCheck = a->place(
    new QCheckBox(tr("&Show Login dialog on startup and when the last session is closed")),
    12, 0, 405, 17);
  ShowAgainCheck->setChecked(true);

  populateTree();
  selectNewSite();
}

void LoginDialog::buildSitesPanel(QWidget * p)
{
  auto * a = new AnchorHost(p, {472, 387});

  SessionTree = a->place(new QTreeWidget, 8, 8, 456, 342, akLeft | akTop | akRight | akBottom);
  SessionTree->setHeaderHidden(true);
  SessionTree->setIndentation(19);
  SessionTree->setRootIsDecorated(true);
  SessionTree->setEditTriggers(QAbstractItemView::EditKeyPressed);
  connect(SessionTree, &QTreeWidget::currentItemChanged, this, &LoginDialog::sessionTreeChanged);

  // object ToolsPopupMenu
  auto * toolsMenu = new QMenu(this);
  toolsMenu->addAction(tr("&Import Sites..."));
  toolsMenu->addSeparator();
  toolsMenu->addAction(tr("Import/&Restore Configuration..."));
  toolsMenu->addAction(tr("&Export/Backup Configuration..."));
  toolsMenu->addAction(tr("&Clean Up..."));
  toolsMenu->addSeparator();
  toolsMenu->addAction(tr("Run Pagea&nt"));
  toolsMenu->addAction(tr("Run PuTTY&gen"));
  toolsMenu->addSeparator();
  toolsMenu->addAction(tr("Check for &Updates"));
  toolsMenu->addSeparator();
  toolsMenu->addAction(tr("&Preferences..."));
  toolsMenu->addAction(tr("A&bout..."));

  ToolsMenuButton = a->place(new QPushButton(tr("&Tools")), 8, 356, 108, 25, akLeft | akBottom);
  ToolsMenuButton->setMenu(toolsMenu);

  // object ManageSitePopupMenu
  auto * manageMenu = new QMenu(this);
  manageMenu->addSection(tr("Site"));
  manageMenu->addAction(icon("document-edit", QStyle::SP_FileIcon), tr("&Edit"));
  manageMenu->addAction(icon("edit-delete", QStyle::SP_TrashIcon), tr("&Delete"));
  manageMenu->addAction(tr("&Rename"));
  manageMenu->addAction(tr("&Clone to New Site"));
  manageMenu->addAction(tr("&Generate Session URL/Code..."));
  manageMenu->addSeparator();
  manageMenu->addAction(tr("Set De&faults"));
  manageMenu->addSeparator();
  manageMenu->addAction(icon("folder-new", QStyle::SP_FileDialogNewFolder), tr("Ne&w Folder..."));

  ManageButton = a->place(new QPushButton(tr("&Manage")), 356, 356, 108, 25, akRight | akBottom);
  ManageButton->setMenu(manageMenu);
}

void LoginDialog::buildSitePanel(QWidget * p)
{
  FSiteAnchors = new AnchorHost(p, {401, 353});

  // object BasicGroup: Caption = 'Session'
  BasicGroup = FSiteAnchors->place(new QGroupBox(tr("Session")), 2, 8, 391, 258, akLeft | akTop | akRight);
  auto * a = FBasicAnchors = new AnchorHost(BasicGroup, {391, 258});

  TransferProtocolCombo = a->place(new QComboBox, 8, 40, 164, 23);
  TransferProtocolCombo->addItems({"SFTP", "SCP", "FTP", "WebDAV", "Amazon S3"});
  TransferProtocolView = a->place(new QLineEdit, 8, 40, 164, 23);
  TransferProtocolView->setReadOnly(true);
  ProtocolLabel = a->place(label(tr("&File protocol:"), TransferProtocolCombo), 8, 22, 160, 16);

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

  // object BasicFtpPanel
  BasicFtpPanel = a->place(panel(), 8, 166, 374, 26, akLeft | akTop | akRight);
  auto * fa = new AnchorHost(BasicFtpPanel, {374, 26});
  AnonymousLoginCheck = fa->place(new QCheckBox(tr("A&nonymous login")), 2, 0, 182, 17);

  // object BasicS3Panel (w dfm Top = 192; widoczny jest zawsze tylko jeden panel,
  // więc stawiamy go w tym samym miejscu co BasicFtpPanel)
  BasicS3Panel = a->place(panel(), 8, 166, 374, 31, akLeft | akTop | akRight);
  auto * sa = new AnchorHost(BasicS3Panel, {374, 31});
  sa->place(new QCheckBox(tr("&Credentials from AWS environment:")), 2, 3, 245, 17, akLeft | akTop | akRight);
  auto * S3ProfileCombo = sa->place(new QComboBox, 253, 0, 121, 23, akTop | akRight);
  S3ProfileCombo->addItem(tr("Default"));

  // object SaveDropDownMenu
  auto * saveMenu = new QMenu(this);
  saveMenu->addAction(tr("&Save"));
  saveMenu->addAction(tr("Save &As..."));
  saveMenu->addSeparator();
  saveMenu->addAction(tr("Set De&faults"));
  SaveButton = a->place(splitButton(tr("&Save"), saveMenu), 8, 221, 108, 25, akLeft | akBottom);
  SaveButton->setIcon(icon("document-save", QStyle::SP_DialogSaveButton));

  EditButton = a->place(new QPushButton(tr("&Edit")), 8, 221, 108, 25, akLeft | akBottom);
  EditButton->setIcon(icon("document-edit", QStyle::SP_FileIcon));
  connect(EditButton, &QPushButton::clicked, this, [this] { setEditable(true); });

  EditCancelButton = a->place(new QPushButton(tr("Cancel")), 122, 221, 80, 25, akLeft | akBottom);
  connect(EditCancelButton, &QPushButton::clicked, this, [this] { sessionTreeChanged(); });

  // object SessionAdvancedPopupMenu
  auto * advMenu = new QMenu(this);
  advMenu->addSection(tr("Session"));
  advMenu->addAction(tr("A&dvanced..."));
  advMenu->addAction(tr("Edit &Raw Settings..."));
  advMenu->addAction(tr("Transfer Settings &Rule..."));
  advMenu->addSection(tr("Global Preferences"));
  advMenu->addAction(tr("&Logging..."));
  AdvancedButton = a->place(splitButton(tr("A&dvanced..."), advMenu), 274, 221, 108, 25, akRight | akBottom);

  // object NoteGroup
  NoteGroup = FSiteAnchors->place(new QGroupBox(tr("Note")), 2, 272, 391, 78,
                                  akLeft | akTop | akRight | akBottom);
  auto * na = new AnchorHost(NoteGroup, {391, 78});
  NoteMemo = na->place(new QPlainTextEdit, 8, 17, 375, 52, akLeft | akTop | akRight | akBottom);
  NoteMemo->setReadOnly(true);
  NoteMemo->setFrameShape(QFrame::NoFrame);  // BorderStyle = bsNone
  NoteMemo->viewport()->setAutoFillBackground(false);

  connect(TransferProtocolCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::protocolChanged);
  connect(FtpsCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::encryptionChanged);
  connect(WebDavsCombo, &QComboBox::currentIndexChanged, this, &LoginDialog::encryptionChanged);
}

void LoginDialog::buildButtonPanel(QWidget * p)
{
  auto * a = new AnchorHost(p, {401, 34});

  // object LoginDropDownMenu
  auto * loginMenu = new QMenu(this);
  loginMenu->addAction(icon("network-connect", QStyle::SP_DialogOkButton), tr("Login"));
  loginMenu->addAction(icon("utilities-terminal", QStyle::SP_ComputerIcon), tr("Open in &PuTTY"));

  LoginButton = a->place(splitButton(tr("Login"), loginMenu), 113, 3, 108, 25, akRight | akBottom);
  LoginButton->setIcon(icon("network-connect", QStyle::SP_DialogOkButton));
  connect(LoginButton, &QToolButton::clicked, this, &QDialog::accept);

  auto * CloseButton = a->place(new QPushButton(tr("Close")), 227, 3, 80, 25, akRight | akBottom);
  connect(CloseButton, &QPushButton::clicked, this, &QDialog::reject);

  a->place(new QPushButton(tr("Help")), 313, 3, 80, 25, akRight | akBottom);
}

void LoginDialog::populateTree()
{
  auto site = [](QTreeWidgetItem * parent, SiteData d) {
    auto * i = new QTreeWidgetItem(parent, {d.Name});
    i->setIcon(0, icon("network-server", QStyle::SP_ComputerIcon));
    i->setData(0, KindRole, ikSite);
    i->setData(0, DataRole, QVariant::fromValue(d));
    return i;
  };

  auto * newSite = new QTreeWidgetItem(SessionTree, {tr("New Site")});
  newSite->setIcon(0, icon("list-add", QStyle::SP_FileDialogNewFolder));
  newSite->setData(0, KindRole, ikNewSite);

  auto * folder = new QTreeWidgetItem(SessionTree, {tr("Praca")});
  folder->setIcon(0, icon("folder", QStyle::SP_DirIcon));
  folder->setData(0, KindRole, ikFolder);
  site(folder, {"admin@web01.example.com", ptSFTP, 0, "web01.example.com", 22, "admin",
                "Serwer produkcyjny – zmiany tylko po akceptacji."});
  site(folder, {"deploy@ci.example.com", ptSCP, 0, "ci.example.com", 2222, "deploy", ""});
  site(folder, {"ftp.example.com", ptFTP, 2, "ftp.example.com", 21, "anonymous", ""});
  folder->setExpanded(true);

  site(SessionTree->invisibleRootItem(), {"backup@nas.local", ptSFTP, 0, "nas.local", 22, "backup", ""});
  site(SessionTree->invisibleRootItem(), {"dav.example.com", ptWebDAV, 1, "dav.example.com", 443, "jan", ""});
}

void LoginDialog::selectNewSite()
{
  SessionTree->setCurrentItem(SessionTree->topLevelItem(0));
}

void LoginDialog::selectSiteByName(const QString & name)
{
  const auto found = SessionTree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
  if (!found.isEmpty())
    SessionTree->setCurrentItem(found.first());
}

void LoginDialog::setProtocol(int index)
{
  TransferProtocolCombo->setCurrentIndex(index);
}

void LoginDialog::sessionTreeChanged()
{
  auto * item = SessionTree->currentItem();
  const int kind = item ? item->data(0, KindRole).toInt() : ikNewSite;

  FNewSite = (kind == ikNewSite);
  if (kind == ikSite)
    loadSite(item->data(0, DataRole).value<SiteData>());
  else
    loadSite({});

  // LoginAction->Caption = FolderOrWorkspaceSelected ? LOGIN_OPEN : LOGIN_LOGIN
  LoginButton->setText(kind == ikFolder ? tr("Open") : tr("Login"));
  setEditable(FNewSite);
}

void LoginDialog::loadSite(const SiteData & d)
{
  const QSignalBlocker b1(TransferProtocolCombo), b2(FtpsCombo), b3(WebDavsCombo);
  TransferProtocolCombo->setCurrentIndex(d.Protocol);
  FtpsCombo->setCurrentIndex(d.Protocol == ptFTP ? d.Encryption : 0);
  WebDavsCombo->setCurrentIndex(d.Protocol == ptWebDAV ? d.Encryption : 0);
  HostNameEdit->setText(d.HostName);
  PortNumberEdit->setValue(d.Port);
  UserNameEdit->setText(d.UserName);
  PasswordEdit->clear();
  NoteMemo->setPlainText(d.Note);
  FDefaultPort = defaultPort();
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
    case ptWebDAV: return WebDavsCombo->currentIndex() == 1 ? 443 : 80;
    case ptS3: return WebDavsCombo->currentIndex() == 1 ? 443 : 80;
    default: return 22;
  }
}

void LoginDialog::protocolChanged()
{
  // TLoginDialog::TransferProtocolComboChange – podmień port tylko jeśli był domyślny
  const int port = defaultPort();
  if (PortNumberEdit->value() == FDefaultPort)
    PortNumberEdit->setValue(port);
  FDefaultPort = port;
  if (TransferProtocolCombo->currentIndex() == ptS3 && HostNameEdit->text().isEmpty())
  {
    HostNameEdit->setText("s3.amazonaws.com");
    const QSignalBlocker b(WebDavsCombo);
    WebDavsCombo->setCurrentIndex(1);  // S3 domyślnie po TLS
    PortNumberEdit->setValue(FDefaultPort = defaultPort());
  }
  updateControls();
}

void LoginDialog::encryptionChanged()
{
  protocolChanged();
}

void LoginDialog::updateControls()
{
  const int proto = TransferProtocolCombo->currentIndex();
  const bool ftp = proto == ptFTP, webdav = proto == ptWebDAV, s3 = proto == ptS3;
  const bool ed = FEditable;

  TransferProtocolCombo->setVisible(ed);
  TransferProtocolView->setVisible(!ed);
  TransferProtocolView->setText(TransferProtocolCombo->currentText());

  // Login.cpp: WebDavsCombo służy też dla S3
  EncryptionLabel->setVisible(ftp || webdav || s3);
  FtpsCombo->setVisible(ed && ftp);
  WebDavsCombo->setVisible(ed && (webdav || s3));
  EncryptionView->setVisible(!ed && (ftp || webdav || s3));
  EncryptionView->setText(ftp ? FtpsCombo->currentText() : WebDavsCombo->currentText());
  EncryptionLabel->setBuddy(ftp ? static_cast<QWidget *>(FtpsCombo) : WebDavsCombo);

  for (QLineEdit * e : {HostNameEdit, UserNameEdit, PasswordEdit})
    e->setReadOnly(!ed);
  PortNumberEdit->setReadOnly(!ed);
  PortNumberEdit->setButtonSymbols(ed ? QAbstractSpinBox::UpDownArrows : QAbstractSpinBox::NoButtons);

  UserNameLabel->setText(s3 ? tr("&Access key ID:") : tr("&Username:"));
  PasswordLabel->setText(s3 ? tr("&Secret access key:") : tr("&Password:"));

  // BasicGroup->Height = FBasicGroupBaseHeight + wysokości widocznych paneli
  // (isVisible() nie nadaje się tutaj – przed pokazaniem okna zawsze zwraca false)
  const bool ftpPanel = ftp && ed, s3Panel = s3 && ed;
  BasicFtpPanel->setVisible(ftpPanel);
  BasicS3Panel->setVisible(s3Panel);
  const int baseHeight = 258 - 26 - 31;  // dfm: BasicGroup.Height - FtpPanel - S3Panel
  const int groupHeight = baseHeight + (ftpPanel ? 26 : 0) + (s3Panel ? 31 : 0);
  const QRect g = FSiteAnchors->designRect(BasicGroup);
  FSiteAnchors->setDesignRect(BasicGroup, QRect(g.x(), g.y(), g.width(), groupHeight));
  // FNoteGroupOffset = NoteGroup->Top - (BasicGroup->Top + BasicGroup->Height) = 6
  const int noteTop = g.y() + groupHeight + 6;
  const QRect n = FSiteAnchors->designRect(NoteGroup);
  FSiteAnchors->setDesignRect(NoteGroup, QRect(n.x(), noteTop, n.width(), (272 + 78) - noteTop));
  NoteGroup->setVisible(!NoteMemo->toPlainText().isEmpty());

  // Przyciski: nowa strona = Zapisz; zapisana = Edytuj; edycja zapisanej = Zapisz + Anuluj
  SaveButton->setVisible(ed);
  EditButton->setVisible(!ed);
  EditCancelButton->setVisible(ed && !FNewSite);
  AdvancedButton->setVisible(true);
}
