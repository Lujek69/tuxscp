// SPDX-License-Identifier: GPL-3.0-or-later
#include "infodialogs.h"
#include <cstdio>

#include "anchors.h"
#include "dfmform.h"
#include "dirmodel.h"
#include "remotefilesystem.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <functional>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("InfoDialogs", s); }
QString yesNo(bool b) { return b ? tr("Yes") : tr("No"); }   // BooleanToStr

// SpaceStr: rozmiar w bajtach i skrócony, "Nieznane" dla 0
QString spaceStr(qint64 bytes)
{
  if (bytes == 0)
    return tr("Unknown");   // FSINFO_BYTES_UNKNOWN
  const QString s = QLocale().toString(bytes);
  const QString f = DirModel::formatBytes(bytes);
  return f == s ? s : QString("%1 (%2)").arg(s, f);
}

} // namespace

void InfoDialogs::fileSystemInfo(QWidget * parent, RemoteFileSystem * fs, const QString & currentPath)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/FileSystemInfo.json");
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  const SessionInfo i = fs->sessionInfo();
  SpaceAvailable space;
  bool spaceChecked = false;

  struct Row { QTreeWidget * View; QString Label, Value; };
  // TFileSystemInfoDialog::Feed – ta sama kolejność dla okna i dla schowka
  auto feed = [&](const std::function<void(QWidget * control, const QString & label, const QString & value)> & add) {
    auto * server = d.findChild<QTreeWidget *>("ServerView");
    add(server, tr("Remote system"), i.RemoteSystem);
    add(server, tr("File transfer protocol"), fs->protocolName());
    add(server, tr("Cryptographic protocol"), i.SecurityProtocol);
    add(server, tr("SSH implementation"), i.SshImplementation);
    QString cipher = i.CipherCS;
    if (i.CipherCS != i.CipherSC)
      cipher += "/" + i.CipherSC;
    add(server, tr("Encryption algorithm"), cipher);
    if (i.SecurityProtocol == "SSH-2")
    {
      QString comp = i.CompressionCS.isEmpty() ? tr("No") : i.CompressionCS;
      if (i.CompressionCS != i.CompressionSC)
        comp += "/" + (i.CompressionSC.isEmpty() ? tr("No") : i.CompressionSC);
      add(server, tr("Compression"), comp);
    }
    add(d.findChild<QLineEdit *>("HostKeyFingerprintSHA256Edit"), QString(), i.HostKeySha256);
    add(d.findChild<QLineEdit *>("HostKeyFingerprintMD5Edit"), QString(), i.HostKeyMd5);
    add(d.findChild<QLineEdit *>("CertificateFingerprintSha256Edit"), QString(), i.CertSha256);
    add(d.findChild<QLineEdit *>("CertificateFingerprintSha1Edit"), QString(), i.CertSha1);
    auto * proto = d.findChild<QTreeWidget *>("ProtocolView");
    add(proto, tr("Can change permissions"), yesNo(i.ModeChanging));
    add(proto, tr("Can change ACL"), yesNo(false));
    add(proto, tr("Can change owner/group"), yesNo(i.OwnerGroupChanging));
    add(proto, tr("Can execute arbitrary command"),
        i.AnyCommand && !i.ShellAnyCommand && fs->protocolName().startsWith("FTP") ? tr("Protocol commands only")
                                                                                   : yesNo(i.AnyCommand));
    add(proto, tr("Can create symbolic/hard link"), yesNo(i.SymbolicLink) + "/" + yesNo(i.HardLink));
    add(proto, tr("Can lookup user groups"), yesNo(i.UserGroupListing));
    add(proto, tr("Can duplicate remote files"), yesNo(i.RemoteCopy));
    add(proto, tr("Can check available space"), yesNo(i.CheckingSpace));
    add(proto, tr("Can calculate file checksum"), yesNo(i.Checksum));
    add(proto, tr("Native text (ASCII) mode transfers"), yesNo(i.NativeTextMode));
    add(d.findChild<QPlainTextEdit *>("InfoMemo"), QString(), i.AdditionalInfo);
    if (spaceChecked)
    {
      auto * sv = d.findChild<QTreeWidget *>("SpaceAvailableView");
      add(sv, tr("Total bytes on device"), spaceStr(space.BytesOnDevice));
      add(sv, tr("Free bytes on device"), spaceStr(space.UnusedBytesOnDevice));
      add(sv, tr("Total bytes for user"), spaceStr(space.BytesAvailableToUser));
      add(sv, tr("Free bytes for user"), spaceStr(space.UnusedBytesAvailableToUser));
      add(sv, tr("Bytes per allocation unit"), spaceStr(space.BytesPerAllocationUnit));
    }
  };

  // ControlsAddItem: listy, pola odcisków (grupa ukryta bez wartości), dodatkowe informacje
  auto fill = [&] {
    for (const char * v : {"ServerView", "ProtocolView", "SpaceAvailableView"})
      d.findChild<QTreeWidget *>(v)->clear();
    feed([&](QWidget * control, const QString & label, const QString & value) {
      if (auto * view = qobject_cast<QTreeWidget *>(control))
      {
        if (!value.isEmpty())
          new QTreeWidgetItem(view, {label, value});
      }
      else if (auto * edit = qobject_cast<QLineEdit *>(control))
      {
        edit->setText(value);
        edit->setReadOnly(true);
        if (QWidget * group = edit->parentWidget(); qobject_cast<QGroupBox *>(group))
          group->setVisible(!value.isEmpty() || group->property("hasValue").toBool());
        if (!value.isEmpty())
          edit->parentWidget()->setProperty("hasValue", true);
      }
      else if (auto * memo = qobject_cast<QPlainTextEdit *>(control))
      {
        memo->setPlainText(value);
        memo->setReadOnly(true);
        memo->parentWidget()->setVisible(!value.isEmpty());
      }
    });
    for (const char * v : {"ServerView", "ProtocolView", "SpaceAvailableView"})
    {
      auto * view = d.findChild<QTreeWidget *>(v);
      view->resizeColumnToContents(0);
    }
  };
  if (auto * alg = d.findChild<QLineEdit *>("HostKeyAlgorithmEdit"))
  {
    alg->setText(i.HostKeyAlgorithm);
    alg->setReadOnly(true);
  }
  fill();
  // Zakładka "Wolne miejsce": ścieżka bieżąca, przycisk (SpaceAvailableSupported)
  auto * pathEdit = d.findChild<QLineEdit *>("SpaceAvailablePathEdit");
  auto * spaceButton = d.findChild<QPushButton *>("SpaceAvailableButton");
  pathEdit->setText(currentPath);
  auto * pages = d.findChild<QTabWidget *>("PageControl");
  if (QWidget * sheet = d.findChild<QWidget *>("SpaceAvailableSheet"))
    sheet->setEnabled(i.CheckingSpace);
  auto updateControls = [&] { spaceButton->setEnabled(i.CheckingSpace && !pathEdit->text().isEmpty()); };
  QObject::connect(pathEdit, &QLineEdit::textChanged, &d, updateControls);
  updateControls();
  QObject::connect(spaceButton, &QPushButton::clicked, &d, [&] {
    const int id = fs->checkSpace(pathEdit->text());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QEventLoop loop;
    QString error;
    auto c = QObject::connect(fs, &RemoteFileSystem::spaceChecked, &loop,
                              [&](int i2, const SpaceAvailable & s, const QString & e) {
      if (i2 != id) return;
      space = s;
      error = e;
      loop.quit();
    });
    loop.exec();
    QObject::disconnect(c);
    QApplication::restoreOverrideCursor();
    spaceChecked = error.isEmpty();
    if (!error.isEmpty())
      space = SpaceAvailable();
    spaceChecked = true;
    fill();
  });
  // "Kopiuj do schowka": wszystkie wartości z nagłówkami grup (ClipboardAddItem)
  QObject::connect(d.findChild<QPushButton *>("ClipboardButton"), &QPushButton::clicked, &d, [&] {
    QString text;
    QWidget * last = nullptr;
    feed([&](QWidget * control, const QString & label, const QString & value) {
      if (value.isEmpty() || !control->isEnabled())
        return;
      auto * group = qobject_cast<QGroupBox *>(control->parentWidget());
      QWidget * key = group ? group : control;
      if (last != key)
      {
        if (last)
          text += QString(60, '-') + "\n";
        if (group)
          text += group->title().remove('&') + "\n";
        last = key;
      }
      if (qobject_cast<QTreeWidget *>(control))
        text += QString("%1 = %2\n").arg(label, value);
      else
      {
        for (QLabel * l : control->parentWidget()->findChildren<QLabel *>(Qt::FindDirectChildrenOnly))
          if (l->buddy() == control)
            text += l->text().remove('&').remove(QRegularExpression(":$")) + " = ";
        text += value.trimmed() + "\n";
      }
    });
    QApplication::clipboard()->setText(text);
  });
  // Pełny certyfikat (CertificateViewButton)
  if (auto * b = d.findChild<QPushButton *>("CertificateViewButton"))
  {
    b->setEnabled(!i.CertText.isEmpty());
    QObject::connect(b, &QPushButton::clicked, &d, [&] {
      QDialog c(&d);
      c.setWindowTitle(tr("Certificate"));
      auto * v = new QVBoxLayout(&c);
      auto * memo = new QPlainTextEdit(i.CertText, &c);
      memo->setReadOnly(true);
      v->addWidget(memo);
      c.resize(520, 360);
      c.exec();
    });
  }
  pages->setCurrentIndex(0);
  d.exec();
}

void InfoDialogs::license(QWidget * parent)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/License.json");
  QFile f(":/LICENSE");
  auto * memo = d.findChild<QPlainTextEdit *>("LicenseMemo");
  if (f.open(QIODevice::ReadOnly))
    memo->setPlainText(QString::fromUtf8(f.readAll()));
  memo->setReadOnly(true);
  memo->setLineWrapMode(QPlainTextEdit::NoWrap);
  d.exec();
}

// TAboutDialog: nazwa i wersja programu, prawa autorskie (port oparty na WinSCP),
// komponenty zewnętrzne (ThirdPartyPanel), licencja
void InfoDialogs::about(QWidget * parent)
{
  QDialog d(parent);
  DfmForm::build(&d, ":/forms/About.json");
  d.setWindowTitle(tr("About application"));
  d.findChild<QWidget *>("HelpButton")->setEnabled(false);
  auto * app = d.findChild<QLabel *>("ApplicationLabel");
  app->setText(QCoreApplication::applicationName());
  QFont bold = app->font();
  bold.setBold(true);
  app->setFont(bold);
  app->adjustSize();
  d.findChild<QLabel *>("VersionLabel")->setText(tr("Version %1").arg(QCoreApplication::applicationVersion().isEmpty()
                                                                         ? QStringLiteral("0.1.0")
                                                                         : QCoreApplication::applicationVersion()));
  // Prawa autorskie TuxSCP; WinSCP (Martin Prikryl) jest na liście komponentów poniżej
  d.findChild<QLabel *>("WinSCPCopyrightLabel")->setText(tr("Copyright © 2026 TuxSCP contributors"));
  // HomepageLabel: strona projektu TuxSCP (ustawiana przy budowaniu: -DTUXSCP_HOMEPAGE=…)
  if (auto * home = d.findChild<QLabel *>("HomepageLabel"))
  {
    const QString url = QStringLiteral(TUXSCP_HOMEPAGE);
    home->setVisible(!url.isEmpty());
    home->setText(QString("<a href=\"%1\">%1</a>").arg(url.toHtmlEscaped()));
    home->setOpenExternalLinks(true);
    home->setTextFormat(Qt::RichText);
  }
  auto * product = d.findChild<QLabel *>("ProductSpecificMessageLabel");
  product->setWordWrap(true);
  product->setText(tr("TuxSCP is an independent, unofficial Linux port of WinSCP. It is not affiliated with "
                      "the WinSCP project or its author."));
  for (const char * n : {"ForumUrlLabel", "RegistrationLabel", "RegistrationBox"})
    if (QWidget * w = d.findChild<QWidget *>(n))
      w->hide();
  // AutoSize etykiet (dłuższe teksty niż w .dfm): do prawego marginesu
  if (QWidget * panel = d.findChild<QWidget *>("Panel"))
    for (QObject * o : panel->children())
      if (auto * host = dynamic_cast<AnchorHost *>(o))
        for (const char * n : {"VersionLabel", "WinSCPCopyrightLabel", "ProductSpecificMessageLabel", "HomepageLabel"})
          if (QWidget * w = panel->findChild<QWidget *>(n))
          {
            QRect r = host->designRect(w);
            r.setRight(455 - 8);
            host->setDesignRect(w, r);
          }
  // Opis portu w dwóch liniach; bez strony projektu – w miejscu odnośnika
  if (QWidget * panel = d.findChild<QWidget *>("Panel"))
    for (QObject * o : panel->children())
      if (auto * host = dynamic_cast<AnchorHost *>(o))
      {
        QWidget * home = panel->findChild<QWidget *>("HomepageLabel");
        QRect r = host->designRect(product);
        if (home && home->isHidden() && host->designRect(home).isValid())
          r.moveTop(host->designRect(home).top());
        r.setHeight(qMax(product->heightForWidth(r.width()), 2 * product->fontMetrics().lineSpacing()));
        host->setDesignRect(product, r);
      }
  // Bez rejestracji: ShiftControls(RegistrationLabel->Top, RegistrationBox->Top - ThirdPartyPanel->Top)
  if (QWidget * panel = d.findChild<QWidget *>("Panel"))
    for (QObject * o : panel->children())
      if (auto * host = dynamic_cast<AnchorHost *>(o))
        for (const char * n : {"Label3", "ThirdPartyPanel"})
          if (QWidget * w = panel->findChild<QWidget *>(n))
            host->setDesignRect(w, host->designRect(w).translated(0, 168 - 283));
  d.resize(d.width(), d.height() - (283 - 168));
  // Ikona programu (IconPaintBox 48×48)
  if (QWidget * box = d.findChild<QWidget *>("IconPaintBox"))
  {
    auto * icon = new QLabel(box->parentWidget());
    icon->setGeometry(box->geometry());
    icon->setPixmap(QApplication::windowIcon().pixmap(48, 48));
    box->hide();
    icon->show();
  }
  // Komponenty zewnętrzne (GenerateThirdParty): lista z licencjami
  if (QWidget * panel = d.findChild<QWidget *>("ThirdPartyPanel"))
  {
    auto * browser = new QTextBrowser(panel);
    browser->setOpenExternalLinks(true);
    browser->setFrameShape(QFrame::NoFrame);
    auto * l = new QVBoxLayout(panel);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(browser);
    const QString html = QStringLiteral(
      "<p>%1</p>"
      "<p><b>WinSCP</b><br>Copyright © 2000–2026 Martin Přikryl<br>GNU GPL 3</p>"
      "<p><b>Qt %2</b><br>Copyright © The Qt Company Ltd.<br>GNU LGPL 3</p>"
      "<p><b>libssh</b><br>Copyright © Aris Adamantiadis, Andreas Schneider and others<br>GNU LGPL 2.1</p>"
      "<p><b>OpenSSL</b><br>Copyright © The OpenSSL Project Authors<br>Apache License 2.0</p>"
      "<p><b>libcurl</b><br>Copyright © Daniel Stenberg and many contributors<br>curl license</p>"
      "<p><b>Adwaita Legacy</b> %3<br>Copyright © GNOME Project<br>GNU LGPL 3 / CC BY-SA 3.0</p>"
      "<p><b>Liberation Sans</b><br>Copyright © Red Hat, Inc.<br>SIL Open Font License 1.1</p>")
      .arg(tr("This software uses following third party components:"), QString::fromLatin1(qVersion()),
           tr("(file type icons)"));
    browser->setHtml(html);
  }
  if (auto * b = d.findChild<QPushButton *>("LicenseButton"))
    QObject::connect(b, &QPushButton::clicked, &d, [&d] { license(&d); });
  d.exec();
}
