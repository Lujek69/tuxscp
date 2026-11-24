// SPDX-License-Identifier: GPL-3.0-or-later
#include "importsessions.h"
#include "dfmform.h"

#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QTreeWidget>
#include <QXmlStreamReader>

#include <fnmatch.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("ImportSessionsDialog", s); }

QStringList readLines(const QString & path, bool * exists = nullptr)
{
  QFile f(path);
  const bool ok = f.open(QIODevice::ReadOnly);
  if (exists) *exists = ok;
  return ok ? QString::fromUtf8(f.readAll()).split(QRegularExpression("\r?\n")) : QStringList();
}

// ---- OpenSSH (ParseOpensshDirective, CutOpensshToken) ----
bool parseDirective(QString line, QString & directive, QString & args)
{
  line = line.trimmed();
  if (line.isEmpty() || line.startsWith('#'))
    return false;
  static const QRegularExpression re(R"(^(\S+?)(?:\s*=\s*|\s+)(.*)$)");
  const auto m = re.match(line);
  if (!m.hasMatch())
    return false;
  directive = m.captured(1);
  args = m.captured(2).trimmed();
  return true;
}

QString cutToken(QString & args)
{
  args = args.trimmed();
  QString token;
  if (args.startsWith('"'))
  {
    const int end = int(args.indexOf('"', 1));
    token = args.mid(1, end < 0 ? -1 : end - 1);
    args = end < 0 ? QString() : args.mid(end + 1).trimmed();
  }
  else
  {
    const int sp = int(args.indexOf(QRegularExpression("\\s")));
    token = sp < 0 ? args : args.left(sp);
    args = sp < 0 ? QString() : args.mid(sp).trimmed();
  }
  return token;
}

bool opensshBool(const QString & v) { return v.compare("yes", Qt::CaseInsensitive) == 0; }

QString expandHome(const QString & p)
{
  return p.startsWith("~/") ? QDir::homePath() + p.mid(1) : p;
}

// TSessionData::ImportFromOpenssh: pierwsza wartość każdej dyrektywy z pasujących sekcji Host
void importOpensshHost(SessionData & d, const QStringList & lines)
{
  bool skipping = false;
  QSet<QString> used;
  for (const QString & line : lines)
  {
    QString directive, args;
    if (!parseDirective(line, directive, args))
      continue;
    const QString dir = directive.toLower();
    if (dir == "host")
    {
      skipping = true;
      while (!args.isEmpty())
      {
        QString m = cutToken(args);
        const bool negated = m.startsWith('!');
        if (negated) m.remove(0, 1);
        if (fnmatch(m.toUtf8().constData(), d.Name.toUtf8().constData(), FNM_CASEFOLD) == 0)
        {
          if (negated) { skipping = true; break; }
          skipping = false;
        }
      }
    }
    else if (dir == "match")
      skipping = true;
    else if (!skipping && !used.contains(dir))
    {
      const QString value = cutToken(args);
      if (!args.isEmpty())
        continue;
      if (dir == "addressfamily") d.setOptionInt("AddressFamily", value == "inet" ? 1 : value == "inet6" ? 2 : 0, 0);
      else if (dir == "compression") d.setOptionBool("Compression", opensshBool(value), false);
      else if (dir == "forwardagent") d.setOptionBool("AgentFwd", opensshBool(value), false);
      else if (dir == "gssapiauthentication") d.setOptionBool("AuthGSSAPI", opensshBool(value), true);
      else if (dir == "hostname") d.HostName = value;
      else if (dir == "identityfile") d.PublicKeyFile = expandHome(value);
      else if (dir == "certificatefile") d.setOption("DetachedCertificate", expandHome(value));
      else if (dir == "kbdinteractiveauthentication") d.setOptionBool("AuthKI", opensshBool(value), true);
      else if (dir == "port") d.PortNumber = value.toInt();
      else if (dir == "user") d.UserName = value;
      else if (dir == "proxyjump" && !value.contains(','))
      {
        // Tunel przez jeden serwer pośredni (ProxyJump user@host:port)
        SessionData jump;
        if (SessionData::parseUrl("sftp://" + value, jump) && !jump.HostName.isEmpty())
        {
          jump.Name = jump.HostName;
          importOpensshHost(jump, lines);
          d.setOptionBool("Tunnel", true, false);
          d.setOption("TunnelHostName", jump.HostName);
          d.setOptionInt("TunnelPortNumber", jump.PortNumber, 22);
          d.setOption("TunnelUserName", jump.UserName);
          d.setOption("TunnelPublicKeyFile", jump.PublicKeyFile);
        }
      }
      used.insert(dir);
    }
  }
}

// ---- FileZilla: RemoteDir "1 0 4 home 4 user" -> /home/user ----
QString filezillaRemoteDir(QString s)
{
  if (s.isEmpty())
    return {};
  QStringList parts;
  s = s.section(' ', 1);                     // typ serwera
  const int prefix = s.section(' ', 0, 0).toInt();
  s = s.section(' ', 1);
  if (prefix > 0) s.remove(0, prefix);
  QString dir = "/";
  while (!s.trimmed().isEmpty())
  {
    s = s.trimmed();
    const int len = s.section(' ', 0, 0).toInt();
    s = s.section(' ', 1);
    const QString segment = s.left(len);
    dir = (dir.endsWith('/') ? dir : dir + '/') + segment;
    s.remove(0, len);
  }
  return dir;
}

// <Server>: TSessionData::ImportFromFilezilla
SessionData filezillaServer(QXmlStreamReader & x, const QString & path, bool settingsPasv)
{
  SessionData d;
  QString logonType = "0";
  bool pasvSet = false;
  while (x.readNextStartElement())
  {
    const QString tag = x.name().toString();
    const QString encoding = x.attributes().value("encoding").toString();
    const QString v = x.readElementText(QXmlStreamReader::SkipChildElements).trimmed();
    if (tag == "Pass")   // zapisywane potem jak w WinSCP (zaciemnione albo hasłem głównym)
      d.Password = encoding.compare("base64", Qt::CaseInsensitive) == 0 ? QString::fromUtf8(QByteArray::fromBase64(v.toLatin1())) : v;
    else if (tag == "Host") d.HostName = v;
    else if (tag == "Port") d.PortNumber = v.toInt();
    else if (tag == "Protocol")
    {
      const int p = v.toInt();   // 0 FTP, 1 SFTP, 3 FTPS, 4 FTPES
      d.Protocol = p == 1 ? fsSFTP : fsFTP;
      d.Ftps = p == 3 ? 1 : p == 4 ? 3 : 0;
    }
    else if (tag == "Logontype") logonType = v;
    else if (tag == "User") d.UserName = v;
    else if (tag == "Account") d.setOption("FtpAccount", v);
    else if (tag == "Keyfile") d.PublicKeyFile = v;
    else if (tag == "PasvMode")
    {
      if (v == "MODE_ACTIVE" || v == "MODE_PASSIVE") pasvSet = true;
      if (v == "MODE_ACTIVE") d.setOptionBool("FtpPasvMode", false, true);
    }
    else if (tag == "Comments") d.Note = v;
    else if (tag == "LocalDir") d.LocalDirectory = v;
    else if (tag == "RemoteDir") d.RemoteDirectory = filezillaRemoteDir(v);
    else if (tag == "SyncBrowsing") d.setOptionBool("SynchronizeBrowsing", v.toInt() != 0, false);
    else if (tag == "Name") d.Name = v;
  }
  if (logonType == "0")   // ANONYMOUS
  {
    d.UserName = "anonymous";
    d.Password = "anonymous@example.com";   // AnonymousPassword
  }
  if (!pasvSet && !settingsPasv)
    d.setOptionBool("FtpPasvMode", false, true);
  d.Name = (path.isEmpty() ? QString() : path + '/') + d.Name.replace('/', '_');
  return d;
}

// <Folder>nazwa<Server/>…<Folder/>…</Folder> – nazwa to tekst przed elementami
void filezillaFolder(QXmlStreamReader & x, const QString & path, bool pasv, QList<SessionData> & out)
{
  QString name;
  while (!x.atEnd())
  {
    x.readNext();
    if (x.isCharacters() && !x.isWhitespace() && name.isEmpty())
      name = x.text().trimmed().toString().replace('/', '_');
    else if (x.isStartElement())
    {
      const QString sub = path.isEmpty() ? name : path + '/' + name;
      if (x.name() == u"Server") out << filezillaServer(x, sub, pasv);
      else if (x.name() == u"Folder") filezillaFolder(x, sub, pasv, out);
      else x.skipCurrentElement();
    }
    else if (x.isEndElement())
      return;
  }
}

void filezillaLevel(QXmlStreamReader & x, const QString & path, bool pasv, QList<SessionData> & out)
{
  while (x.readNextStartElement())
  {
    if (x.name() == u"Server") out << filezillaServer(x, path, pasv);
    else if (x.name() == u"Folder") filezillaFolder(x, path, pasv, out);
    else x.skipCurrentElement();
  }
}

} // namespace

// ---------------------------------------------------------------------------
void SiteImport::selectNew(Result & r, const QList<SessionData> & existing)
{
  QSet<QString> names;
  for (const SessionData & s : existing)
    names.insert(s.Name);
  r.Selected.clear();
  for (const SessionData & s : std::as_const(r.Sessions))
    r.Selected << !names.contains(s.Name);
}

// PuTTY dla Linuksa: ~/.putty/sessions/<nazwa zakodowana %XX>, wiersze "Klucz=Wartość". Klucze
// mają te same nazwy i kodowanie co w WinSCP.ini (WinSCP przejął je z PuTTY), import tylko SSH.
SiteImport::Result SiteImport::putty(const QString & sessionsDir, const QString & toolName)
{
  Result r;
  static const QStringList copied = {
    "Compression", "AddressFamily", "TryAgent", "AgentFwd", "AuthKI", "AuthGSSAPI", "Cipher", "KEX",
    "ProxyMethod", "ProxyHost", "ProxyPort", "ProxyUsername", "ProxyTelnetCommand", "ProxyDNS", "ProxyLocalhost",
    "PingInterval", "PingIntervalSecs", "RekeyTime", "RekeyBytes"};
  const QDir dir(sessionsDir);
  for (const QString & file : dir.entryList(QDir::Files, QDir::Name))
  {
    QMap<QString, QString> kv;
    for (const QString & line : readLines(dir.filePath(file)))
      if (const int eq = int(line.indexOf('=')); eq > 0)
        kv.insert(line.left(eq), line.mid(eq + 1));
    if (kv.value("Protocol", "ssh") != "ssh" || file == "Default%20Settings")
      continue;
    SessionData d;
    d.Name = SiteStore::decodeName(file);
    d.Protocol = fsSFTP;
    QString host = kv.value("HostName");
    if (host.contains('@'))   // PuTTY pozwala na "user@host"
    {
      d.UserName = host.section('@', 0, -2);
      host = host.section('@', -1);
    }
    d.HostName = host;
    d.PortNumber = kv.value("PortNumber", "22").toInt();
    if (!kv.value("UserName").isEmpty())
      d.UserName = kv.value("UserName");
    d.PublicKeyFile = kv.value("PublicKeyFile");
    for (const QString & k : copied)
      if (kv.contains(k))
        d.Options.insert(k, SiteStore::encodeName(kv.value(k)));
    if (!d.HostName.isEmpty())
      r.Sessions << d;
  }
  if (r.Sessions.isEmpty())
    r.Error = tr("No sites found in %1 sites registry key (%2).").arg(toolName, sessionsDir);
  return r;
}

SiteImport::Result SiteImport::filezilla(const QString & siteManagerXml, const QString & settingsXml)
{
  Result r;
  QFile f(siteManagerXml);
  if (!f.open(QIODevice::ReadOnly))
  {
    r.Error = tr("FileZilla site manager file not found (%1).").arg(siteManagerXml);
    return r;
  }
  // Tryb pasywny z ustawień ogólnych ("Use Pasv mode"), gdy strona go nie określa
  bool pasv = true;
  QFile sf(settingsXml);
  if (sf.open(QIODevice::ReadOnly))
  {
    QXmlStreamReader s(&sf);
    while (!s.atEnd())
      if (s.readNext() == QXmlStreamReader::StartElement && s.name() == u"Setting" &&
          s.attributes().value("name") == u"Use Pasv mode")
        pasv = s.readElementText().trimmed() != "0";
  }
  QXmlStreamReader x(&f);
  while (x.readNextStartElement())
  {
    if (x.name() != u"FileZilla3") { x.skipCurrentElement(); continue; }
    while (x.readNextStartElement())
      if (x.name() == u"Servers")
        filezillaLevel(x, QString(), pasv, r.Sessions);
      else
        x.skipCurrentElement();
  }
  if (r.Sessions.isEmpty())
    r.Error = tr("No sites found in FileZilla site manager file (%1).").arg(siteManagerXml);
  return r;
}

// TConfiguration::SelectOpensshSessionsForImport: Include rozwijane w miejscu, strona dla każdej
// nazwy z dyrektywy Host bez znaków wieloznacznych
SiteImport::Result SiteImport::openssh(const QString & configFile)
{
  Result r;
  bool exists = false;
  QStringList lines = readLines(configFile, &exists);
  if (!exists)
  {
    r.Error = tr("OpenSSH config file not found.") + "\n(" + configFile + ")";
    return r;
  }
  const QString sshDir = QFileInfo(configFile).path();
  for (int i = 0; i < lines.size(); ++i)
  {
    QString directive, args;
    if (parseDirective(lines[i], directive, args) && directive.compare("Include", Qt::CaseInsensitive) == 0)
    {
      QStringList included;
      while (!args.isEmpty())
      {
        QString p = expandHome(cutToken(args));
        if (!p.startsWith('/'))
          p = sshDir + '/' + p;
        const QFileInfo fi(p);
        for (const QString & f : QDir(fi.path()).entryList({fi.fileName()}, QDir::Files, QDir::Name))
          included += readLines(fi.path() + '/' + f);
      }
      lines.removeAt(i);
      for (int k = 0; k < included.size(); ++k)
        lines.insert(i + k, included[k]);
      --i;
    }
  }
  QSet<QString> hosts;
  for (const QString & line : std::as_const(lines))
  {
    QString directive, args;
    if (!parseDirective(line, directive, args) || directive.compare("Host", Qt::CaseInsensitive) != 0)
      continue;
    while (!args.isEmpty())
    {
      const QString name = cutToken(args);
      if (hosts.contains(name) || name.contains('*') || name.contains('?') || name.startsWith('!'))
        continue;
      SessionData d;
      d.Name = name;
      d.HostName = name;
      d.Protocol = fsSFTP;
      importOpensshHost(d, lines);
      r.Sessions << d;
      hosts.insert(name);
    }
  }
  if (r.Sessions.isEmpty())
    r.Error = tr("No Host directives for specific hosts found in OpenSSH config file.") + "\n(" + configFile + ")";
  return r;
}

SiteImport::Result SiteImport::ini(const QString & iniPath)
{
  Result r;
  for (const SessionData & s : SiteStore::loadFrom(iniPath))
    if (s.Name != "Default Settings")
      r.Sessions << s;
  if (r.Sessions.isEmpty())
    r.Error = tr("No sites found in \"%1\".").arg(iniPath);
  return r;
}

// TStoredSessionList::ImportFromKnownHosts: strona "host" albo "host:port" z każdego wpisu
// (wpisy zaszyfrowane "|1|…" nie zawierają nazwy hosta – pomijane)
SiteImport::Result SiteImport::knownHosts(const QStringList & lines, const QString & sourceForError)
{
  Result r;
  QSet<QString> names;
  for (QString line : lines)
  {
    line = line.trimmed();
    if (line.isEmpty() || line.startsWith('#') || line.startsWith('|') || line.startsWith('@'))
      continue;
    QString host = line.section(' ', 0, 0).section(',', 0, 0);
    int port = -1;
    if (host.startsWith('['))
    {
      port = host.section("]:", 1).toInt();
      host = host.mid(1).section(']', 0, 0);
    }
    const QString name = port >= 0 ? QString("%1:%2").arg(host).arg(port) : host;
    if (host.isEmpty() || names.contains(name))
      continue;
    names.insert(name);
    SessionData d;
    d.Name = name;
    d.HostName = host;
    d.Protocol = fsSFTP;
    if (port >= 0)
      d.PortNumber = port;
    r.Sessions << d;
  }
  if (r.Sessions.isEmpty())
    r.Error = tr("No host keys found in known_hosts.") + (sourceForError.isEmpty() ? QString() : "\n(" + sourceForError + ")");
  return r;
}

// ---------------------------------------------------------------------------
ImportSessionsDialog::ImportSessionsDialog(QWidget * parent) : QDialog(parent)
{
  DfmForm::build(this, ":/forms/ImportSessions.json");
  FSource = findChild<QComboBox *>("SourceComboBox");
  FList = findChild<QTreeWidget *>("SessionListView2");
  FExisting = SiteStore::load();
  // Panel błędu wewnątrz listy (Init: 8 px od krawędzi)
  if (auto * panel = findChild<QWidget *>("ErrorPanel"))
  {
    panel->setGeometry(FList->geometry().adjusted(8, 8, -8, -8));
    panel->setAutoFillBackground(true);
    panel->setStyleSheet("background: palette(base);");
    if (auto * label = findChild<QLabel *>("ErrorLabel"))
    {
      label->setWordWrap(true);
      label->setAlignment(Qt::AlignCenter);
    }
    panel->hide();
  }
  connect(findChild<QPushButton *>("OKButton"), &QPushButton::clicked, this, [this] { saveSelection(); accept(); });
  connect(findChild<QPushButton *>("CancelButton"), &QPushButton::clicked, this, &QDialog::reject);
  if (auto * help = findChild<QWidget *>("HelpButton"))
    help->setEnabled(false);
  connect(findChild<QPushButton *>("CheckAllButton"), &QPushButton::clicked, this, [this] {
    // ListViewCheckAll(caToggle): zaznacz wszystkie, a gdy już są – odznacz
    bool all = true;
    for (int i = 0; i < FList->topLevelItemCount(); ++i)
      all = all && FList->topLevelItem(i)->checkState(0) == Qt::Checked;
    for (int i = 0; i < FList->topLevelItemCount(); ++i)
      FList->topLevelItem(i)->setCheckState(0, all ? Qt::Unchecked : Qt::Checked);
    updateControls();
  });
  connect(FList, &QTreeWidget::itemChanged, this, &ImportSessionsDialog::updateControls);
  connect(findChild<QPushButton *>("PasteButton"), &QPushButton::clicked, this, [this] {
    const int i = SiteImport::KnownHosts;
    FResults[i] = SiteImport::knownHosts(QGuiApplication::clipboard()->text().split(QRegularExpression("\r?\n")), QString());
    SiteImport::selectNew(FResults[i], FExisting);
    FShown = -1;
    showSessions();
  });
  connect(findChild<QPushButton *>("BrowseButton"), &QPushButton::clicked, this, [this] {
    const QString f = QFileDialog::getOpenFileName(this, tr("Select file to import sites from"),
                                                   FIniFile.isEmpty() ? QDir::homePath() : FIniFile,
                                                   tr("INI files (*.ini)") + ";;" + tr("All files (*.*)"));
    if (f.isEmpty())
      return;
    FIniFile = f;
    const int i = SiteImport::IniFile;
    FResults[i] = SiteImport::ini(f);
    SiteImport::selectNew(FResults[i], FExisting);
    FShown = -1;
    showSessions();
  });
  connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &ImportSessionsDialog::updateControls);
  connect(FSource, &QComboBox::activated, this, [this] { saveSelection(); showSessions(); });

  // Init: pierwsze źródło, w którym są strony
  for (int i = 0; i < SiteImport::SourceCount; ++i)
    loadSource(i);
  int first = 0;
  for (int i = 0; i < SiteImport::SourceCount; ++i)
    if (!FResults[i].Sessions.isEmpty()) { first = i; break; }
  FSource->setCurrentIndex(first);
  showSessions();
}

void ImportSessionsDialog::loadSource(int i)
{
  const QString home = QDir::homePath();
  switch (i)
  {
    case SiteImport::Putty: FResults[i] = SiteImport::putty(home + "/.putty/sessions", "PuTTY"); break;
    case SiteImport::Kitty: FResults[i] = SiteImport::putty(home + "/.kitty/sessions", "KiTTY"); break;
    case SiteImport::Filezilla:
    {
      // FileZilla 3 na Linuksie: ~/.config/filezilla, starsze wersje ~/.filezilla
      QString dir = home + "/.config/filezilla";
      if (!QFile::exists(dir + "/sitemanager.xml") && QFile::exists(home + "/.filezilla/sitemanager.xml"))
        dir = home + "/.filezilla";
      FResults[i] = SiteImport::filezilla(dir + "/sitemanager.xml", dir + "/filezilla.xml");
      break;
    }
    case SiteImport::Openssh: FResults[i] = SiteImport::openssh(home + "/.ssh/config"); break;
    case SiteImport::IniFile:
      FResults[i] = SiteImport::Result();
      FResults[i].Error = tr("No sites found in \"%1\".").arg(QString());
      break;
    case SiteImport::KnownHosts:
    {
      bool exists = false;
      const QStringList lines = readLines(home + "/.ssh/known_hosts", &exists);
      FResults[i] = exists ? SiteImport::knownHosts(lines, home + "/.ssh/known_hosts") : SiteImport::Result();
      if (!exists)
        FResults[i].Error = tr("OpenSSH known_hosts file not found.");
      break;
    }
  }
  SiteImport::selectNew(FResults[i], FExisting);
  FLoaded[i] = true;
}

void ImportSessionsDialog::saveSelection()
{
  if (FShown < 0)
    return;
  SiteImport::Result & r = FResults[FShown];
  for (int k = 0; k < FList->topLevelItemCount() && k < r.Selected.size(); ++k)
    r.Selected[k] = FList->topLevelItem(k)->checkState(0) == Qt::Checked;
}

void ImportSessionsDialog::showSessions()
{
  const int i = FSource->currentIndex();
  FShown = i;
  const SiteImport::Result & r = FResults[i];
  const QSignalBlocker b(FList);
  FList->clear();
  for (int k = 0; k < r.Sessions.size(); ++k)
  {
    auto * item = new QTreeWidgetItem(FList, {r.Sessions[k].Name});
    item->setCheckState(0, r.Selected.value(k) ? Qt::Checked : Qt::Unchecked);
    const SessionData & s = r.Sessions[k];
    item->setToolTip(0, i == SiteImport::KnownHosts ? tr("Host: %1\nHost key: %2").arg(s.HostName, "–")
                                                     : s.defaultName());
  }
  auto * panel = findChild<QWidget *>("ErrorPanel");
  if (panel)
  {
    if (auto * label = findChild<QLabel *>("ErrorLabel"))
      label->setText(r.Error);
    panel->setVisible(r.Sessions.isEmpty() && !r.Error.isEmpty());
    panel->raise();
  }
  updateControls();
}

void ImportSessionsDialog::updateControls()
{
  const int i = FSource->currentIndex();
  findChild<QWidget *>("BrowseButton")->setVisible(i == SiteImport::IniFile);
  auto * paste = findChild<QWidget *>("PasteButton");
  paste->setVisible(i == SiteImport::KnownHosts);
  paste->setEnabled(!QGuiApplication::clipboard()->text().isEmpty());
  bool any = false;
  for (int k = 0; k < FList->topLevelItemCount(); ++k)
    any = any || FList->topLevelItem(k)->checkState(0) == Qt::Checked;
  findChild<QWidget *>("OKButton")->setEnabled(any);
  findChild<QWidget *>("CheckAllButton")->setEnabled(FList->topLevelItemCount() > 0);
}

QList<SessionData> ImportSessionsDialog::selectedSessions() const
{
  QList<SessionData> out;
  const SiteImport::Result & r = FResults[FShown < 0 ? 0 : FShown];
  for (int k = 0; k < r.Sessions.size(); ++k)
    if (r.Selected.value(k))
      out << r.Sessions[k];
  return out;
}
