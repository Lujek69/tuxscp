// SPDX-License-Identifier: GPL-3.0-or-later
// Logowanie kluczami PuTTY (.ppk). Użycie (HOME tymczasowy i bez agenta, żeby nie zadziałały inne klucze):
//   HOME=$(mktemp -d) SSH_AUTH_SOCK= ppk_test test@HOST katalog_z_ppk plik_z_hasłem
#include "ppkkey.h"
#include "sshconnection.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char ** argv)
{
  QCoreApplication app(argc, argv);
  if (argc < 4)
    return 2;
  const QString target = QString::fromLocal8Bit(argv[1]);
  const QDir dir(QString::fromLocal8Bit(argv[2]));
  QFile pf(QString::fromLocal8Bit(argv[3]));
  if (!pf.open(QIODevice::ReadOnly))
    return 2;
  const QString pass = QString::fromUtf8(pf.readAll()).trimmed();
  int failures = 0;

  // Konwersja OpenSSH -> .ppk (Ppk::fromOpenSsh): klucze z puttygen -> OpenSSH -> .ppk v3;
  // niezaszyfrowane v3 bajt w bajt jak z puttygen, zaszyfrowane – z tym samym hasłem
  QTemporaryDir converted;
  std::printf("Konwersja OpenSSH -> .ppk:\n");
  for (const QString & name : dir.entryList({"*.ppk"}, QDir::Files, QDir::Name))
  {
    if (name.startsWith("dsa"))
      continue;
    QFile f(dir.filePath(name));
    f.open(QIODevice::ReadOnly);
    const QByteArray original = f.readAll();
    const bool encrypted = name.contains("_enc");
    Ppk::Info info;
    QString error;
    QByteArray pem, ppk, pem2;
    bool ok = Ppk::readInfo(original, info, error) && Ppk::toOpenSsh(original, encrypted ? pass : QString(), pem, error) &&
              Ppk::fromOpenSsh(pem, info.Comment, encrypted ? pass : QString(), ppk, error) &&
              Ppk::toOpenSsh(ppk, encrypted ? pass : QString(), pem2, error);
    // Część kluczowa PEM bez losowych "checkint" – porównanie przez klucz publiczny i długość
    QString line1, line2, c1, c2;
    ok = ok && Ppk::publicKeyLine(original, line1, c1, error) && Ppk::publicKeyLine(ppk, line2, c2, error) && line1 == line2 &&
         pem.size() == pem2.size();
    if (ok && info.Version == 3 && !encrypted)
      ok = ppk == original || QString::fromLatin1(ppk).remove('\r') == QString::fromLatin1(original).remove('\r');
    if (ok && encrypted)
    {
      QByteArray bad;
      ok = !Ppk::toOpenSsh(ppk, "zle-haslo", bad, error);
    }
    QFile out(converted.filePath("conv_" + name));
    out.open(QIODevice::WriteOnly);
    out.write(ppk);
    out.close();
    if (!ok) ++failures;
    std::printf("  %s: %s%s\n", ok ? "ok  " : "FAIL", qPrintable(name), ok ? "" : qPrintable(" " + error));
  }
  std::printf("Logowanie:\n");
  QStringList files;
  for (const QString & name : dir.entryList({"*.ppk"}, QDir::Files, QDir::Name))
    files << dir.filePath(name);
  for (const QString & name : QDir(converted.path()).entryList({"*.ppk"}, QDir::Files, QDir::Name))
    files << converted.filePath(name);
  for (const QString & file : std::as_const(files))
  {
    const QString name = QFileInfo(file).fileName();
    const bool dsa = name.startsWith("dsa");   // OpenSSH 10 i libssh 0.12 nie obsługują już DSA
    for (const bool wrong : {false, true})
    {
      SessionData d;
      d.Protocol = fsSFTP;
      d.UserName = target.section('@', 0, 0);
      d.HostName = target.section('@', 1);
      d.PortNumber = 22;
      d.PublicKeyFile = file;
      int asked = 0;
      RemoteBackend::Callbacks cb;
      cb.Progress = [](const QString &) {};
      cb.HostKey = [](const QString &, const QString &, const QString &, bool) { return 1; };
      cb.Ask = [&](const QString & title, const QString &, bool) -> QString {
        if (title != "Key passphrase") return QString();   // hasło konta – anuluj
        ++asked;
        return wrong ? QString("zle-haslo") : pass;
      };
      SshConnection c;
      QString error;
      const bool ok = c.open(d, cb, error);
      const bool encrypted = name.contains("_enc");
      bool expect = !wrong && !dsa;
      if (wrong && !encrypted) { c.close(); continue; }
      const bool pass_ = ok == expect && (!encrypted || asked > 0);
      if (!pass_) ++failures;
      std::printf("  %s: %-22s %s%s\n", pass_ ? "ok  " : "FAIL", qPrintable(name),
                  wrong ? "(złe hasło) " : "", ok ? "zalogowano" : qPrintable("błąd: " + error.section('\n', 0, 1).replace('\n', ' ')));
      c.close();
    }
  }
  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
