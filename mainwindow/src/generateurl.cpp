// SPDX-License-Identifier: GPL-3.0-or-later
#include "generateurl.h"

#include "dfmform.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QUrl>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("GenerateUrl", s); }

QString scheme(const SessionData & d)
{
  switch (d.Protocol)
  {
    case fsSCPonly: return "scp";
    case fsFTP: return d.Ftps == 1 ? "ftps" : d.Ftps == 3 ? "ftpes" : "ftp";
    case fsWebDAV: return d.Ftps ? "davs" : "dav";
    case fsS3: return d.Ftps ? "s3" : "s3plain";
    default: return "sftp";
  }
}

int defaultPortFor(const SessionData & d)
{
  if (d.Ftps == 1)
    return d.Protocol == fsFTP ? 990 : 443;
  if (d.Protocol == fsS3)
    return 80;
  return SessionData::defaultPort(d.Protocol);
}

QString encode(const QString & s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }

// Ustawienia zaawansowane dla adresu/skryptu (GetRawSettingsForUrl): bez haseł i danych okna
QList<QPair<QString, QString>> rawSettings(const SessionData & d)
{
  static const QStringList skip = {"Password", "PasswordPlain", "ProxyPassword", "ProxyPasswordEnc", "TunnelPassword",
                                   "TunnelPasswordPlain", "Color", "TabName", "Note", "IsWorkspace", "Folder"};
  QList<QPair<QString, QString>> out;
  for (auto it = d.Options.begin(); it != d.Options.end(); ++it)
    if (!skip.contains(it.key()))
      out.append({it.key(), it.value()});
  return out;
}

// QuoteStringParam: parametr skryptu w cudzysłowach, gdy zawiera spacje lub cudzysłowy
QString quoteParam(const QString & s)
{
  if (!s.contains(' ') && !s.contains('"') && !s.isEmpty())
    return s;
  return '"' + QString(s).replace("\"", "\"\"") + '"';
}

} // namespace

// TSessionData::GenerateSessionUrl
QString GenerateUrl::sessionUrl(const SessionData & d, bool userName, bool password, bool hostKey,
                                const QString & hostKeyText, const QString & path, bool raw)
{
  QString url = scheme(d) + "://";
  if (userName && !d.UserName.isEmpty())
  {
    url += encode(d.UserName);
    if (password && !d.Password.isEmpty())
      url += ":" + encode(d.Password);
    if (hostKey && !hostKeyText.isEmpty())
    {
      // "typ SHA256:base64" → "typ-base64url" (NormalizeFingerprint, Base64ToUrlSafe)
      QString alg = hostKeyText.section(' ', 0, 0), fp = hostKeyText.section(' ', 1);
      fp.remove("SHA256:").replace('+', '-').replace('/', '_').remove('=');
      url += ";fingerprint=" + alg + "-" + fp;
    }
    if (raw)
      for (const auto & [k, v] : rawSettings(d))
        url += ";x-" + encode(k.toLower()) + "=" + encode(v);
    url += "@";
  }
  url += d.HostName.contains(':') ? "[" + d.HostName + "]" : encode(d.HostName);
  if (d.PortNumber != defaultPortFor(d))
    url += ":" + QString::number(d.PortNumber);
  url += "/";
  if (!path.isEmpty())
  {
    QString p = path.startsWith('/') ? path.mid(1) : path;
    QStringList parts = p.split('/');
    for (QString & part : parts)
      part = encode(part);
    url += parts.join('/');
    if (!p.isEmpty() && !p.endsWith('/') && path.endsWith('/'))
      url += "/";
  }
  return url;
}

void GenerateUrl::execute(QWidget * parent, const SessionData & d, const QString & remoteDir, const QStringList & files,
                          const QString & hostKeyText)
{
  QDialog dlg(parent);
  DfmForm::build(&dlg, ":/forms/GenerateUrl.json");
  const bool fileUrl = !files.isEmpty();
  dlg.setWindowTitle(fileUrl ? tr("Generate file URL") : tr("Generate session URL/code"));
  dlg.findChild<QWidget *>("HelpButton")->setEnabled(false);
  auto * pages = dlg.findChild<QTabWidget *>("OptionsPageControl");
  auto * memo = dlg.findChild<QPlainTextEdit *>("ResultMemo");
  memo->setReadOnly(true);
  auto * group = dlg.findChild<QGroupBox *>("ResultGroup");
  auto * format = dlg.findChild<QComboBox *>("ScriptFormatCombo");
  auto * scriptDesc = dlg.findChild<QLabel *>("ScriptDescriptionLabel");
  scriptDesc->setWordWrap(true);
  // Formaty skryptu: plik skryptu, skrypt powłoki (zamiast .bat), wiersz poleceń; bez PowerShell
  format->clear();
  format->addItems({tr("Script file"), tr("Shell script"), tr("Command-line")});
  auto check = [&](const char * n) { return dlg.findChild<QCheckBox *>(n); };
  check("UserNameCheck")->setChecked(true);
  check("HostKeyCheck")->setChecked(!hostKeyText.isEmpty());
  check("RemoteDirectoryCheck")->setChecked(false);
  // Przedrostek "winscp-" i rozszerzenie zapisu dotyczą tylko WinSCP w Windows
  check("WinSCPSpecificCheck")->setEnabled(false);
  check("SaveExtensionCheck")->setEnabled(false);
  // Kod .NET – nie dotyczy portu; adresy plików – bez skryptu i kodu
  const int assembly = pages->indexOf(dlg.findChild<QWidget *>("AssemblySheet"));
  if (assembly >= 0)
    pages->setTabVisible(assembly, false);
  if (fileUrl)
    pages->setTabVisible(pages->indexOf(dlg.findChild<QWidget *>("ScriptSheet")), false);

  auto update = [&] {
    check("PasswordCheck")->setEnabled(check("UserNameCheck")->isChecked() && !d.Password.isEmpty());
    check("HostKeyCheck")->setEnabled(check("UserNameCheck")->isChecked() && !hostKeyText.isEmpty());
    check("RawSettingsCheck")->setEnabled(check("UserNameCheck")->isChecked() && !rawSettings(d).isEmpty());
    check("RemoteDirectoryCheck")->setEnabled(!remoteDir.isEmpty() && !fileUrl);
    const bool user = check("UserNameCheck")->isChecked();
    const bool pass = user && check("PasswordCheck")->isChecked() && check("PasswordCheck")->isEnabled();
    const bool key = user && check("HostKeyCheck")->isChecked() && check("HostKeyCheck")->isEnabled();
    const bool raw = user && check("RawSettingsCheck")->isChecked() && check("RawSettingsCheck")->isEnabled();
    QString text;
    if (pages->currentWidget() == dlg.findChild<QWidget *>("UrlSheet"))
    {
      group->setTitle(tr("URL"));
      if (fileUrl)
      {
        QStringList urls;
        for (const QString & f : files)
          urls << sessionUrl(d, user, pass, key, hostKeyText, f, raw);
        text = urls.join('\n');
      }
      else
        text = sessionUrl(d, user, pass, key, hostKeyText,
                          check("RemoteDirectoryCheck")->isChecked() ? remoteDir + "/" : QString(), raw);
    }
    else
    {
      // TGenerateUrlDialog::GenerateScript: open, miejsca na polecenia, exit
      QString open = "open " + sessionUrl(d, true, !d.Password.isEmpty(), false, QString(), QString(), false);
      if (!hostKeyText.isEmpty())
        open += " -hostkey=" + quoteParam(hostKeyText);
      if (!d.PublicKeyFile.isEmpty())
        open += " -privatekey=" + quoteParam(d.PublicKeyFile);
      const auto rs = rawSettings(d);
      if (!rs.isEmpty())
      {
        open += " -rawsettings";
        for (const auto & [k, v] : rs)
          open += " " + quoteParam(k + "=" + v);
      }
      const QStringList commands = {open, QString(), "# " + tr("Your command %1").arg(1), "# " + tr("Your command %1").arg(2),
                                    QString(), "exit"};
      const QString exe = QCoreApplication::applicationName().toLower();
      const QString log = "/writable/path/to/log/" + exe + ".log";
      QString desc;
      switch (format->currentIndex())
      {
        case 0:
          group->setTitle(tr("Script file"));
          text = commands.join('\n');
          desc = tr("Execute the script using a command like:") + "\n" +
                 QString("%1 /log=\"%2\" /script=\"%3\"").arg(exe, log, "/path/to/script/script.txt");
          break;
        case 1:
        {
          group->setTitle(tr("Shell script"));
          QStringList lines = {"#!/bin/sh", QString(), QString("%1 \\").arg(exe), QString("  /log=\"%1\" \\").arg(log),
                               "  /command \\"};
          for (const QString & c : commands)
            if (!c.isEmpty())
              lines << QString("    \"%1\" \\").arg(QString(c).replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$"));
          lines.last().chop(2);
          lines << QString() << "status=$?" << "if [ $status -eq 0 ]; then" << "  echo \"Success\"" << "else"
                << "  echo \"Error\"" << "fi" << "exit $status";
          text = lines.join('\n');
          break;
        }
        default:
        {
          group->setTitle(tr("Command-line arguments"));
          QStringList args = {QString("/log=\"%1\"").arg(log), "/command"};
          for (const QString & c : commands)
            if (!c.isEmpty())
              args << "\"" + QString(c).replace("\"", "\\\"") + "\"";
          text = args.join(' ');
          desc = tr("Command-line arguments for %1").arg(exe);
          break;
        }
      }
      if (hostKeyText.isEmpty() && (d.Protocol == fsSFTP || d.Protocol == fsSFTPonly || d.Protocol == fsSCPonly))
        desc += (desc.isEmpty() ? "" : "\n") +
                tr("A server host key is not known. Please connect at least once, before generating the code.");
      scriptDesc->setText(desc);
    }
    memo->setPlainText(text);
  };
  for (const char * n : {"UserNameCheck", "PasswordCheck", "HostKeyCheck", "RemoteDirectoryCheck", "RawSettingsCheck"})
    QObject::connect(check(n), &QCheckBox::toggled, &dlg, update);
  QObject::connect(format, &QComboBox::currentIndexChanged, &dlg, update);
  QObject::connect(pages, &QTabWidget::currentChanged, &dlg, update);
  QObject::connect(dlg.findChild<QPushButton *>("ClipboardButton"), &QPushButton::clicked, &dlg,
                   [memo] { QApplication::clipboard()->setText(memo->toPlainText()); });
  pages->setCurrentIndex(0);
  update();
  dlg.exec();
}
