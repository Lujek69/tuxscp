// SPDX-License-Identifier: GPL-3.0-or-later
// Logowanie kluczami PuTTY (.ppk). Użycie (HOME tymczasowy i bez agenta, żeby nie zadziałały inne klucze):
//   HOME=$(mktemp -d) SSH_AUTH_SOCK= ppk_test test@HOST katalog_z_ppk plik_z_hasłem
#include "ppkkey.h"
#include "sshconnection.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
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
  for (const QString & name : dir.entryList({"*.ppk"}, QDir::Files, QDir::Name))
  {
    const bool dsa = name.startsWith("dsa");   // OpenSSH 10 i libssh 0.12 nie obsługują już DSA
    for (const bool wrong : {false, true})
    {
      SessionData d;
      d.Protocol = fsSFTP;
      d.UserName = target.section('@', 0, 0);
      d.HostName = target.section('@', 1);
      d.PortNumber = 22;
      d.PublicKeyFile = dir.filePath(name);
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
