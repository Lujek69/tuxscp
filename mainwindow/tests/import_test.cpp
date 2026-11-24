// SPDX-License-Identifier: GPL-3.0-or-later
// Import stron z PuTTY, FileZilli, OpenSSH, pliku INI i known_hosts (pliki w tests/import)
#include "importsessions.h"

#include <QCoreApplication>
#include <QFile>
#include <cstdio>

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { ++failures; std::printf("  FAIL: %s\n", qPrintable(QString(msg))); } \
                              else std::printf("  ok:   %s\n", qPrintable(QString(msg))); } while (0)

static const SessionData * find(const SiteImport::Result & r, const QString & name)
{
  for (const SessionData & s : r.Sessions)
    if (s.Name == name) return &s;
  return nullptr;
}

int main(int argc, char ** argv)
{
  QCoreApplication app(argc, argv);
  const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("tests/import");

  std::printf("PuTTY\n");
  auto p = SiteImport::putty(dir + "/putty/sessions", "PuTTY");
  const SessionData * s = find(p, "Serwer ą");
  CHECK(p.Sessions.size() == 1 && s, "tylko sesje SSH, nazwa zdekodowana");
  CHECK(s && s->HostName == "example.org" && s->UserName == "jan" && s->PortNumber == 2222 &&
          s->PublicKeyFile == "/home/jan/klucz.ppk", "host user@host, port, klucz");
  CHECK(s && s->optionInt("ProxyMethod", 0) == 2 && s->option("ProxyHost") == "proxy.lan" &&
          s->optionBool("Compression", false) && s->option("Cipher").startsWith("chacha20"), "pośrednik, kompresja, szyfry");

  std::printf("FileZilla\n");
  auto f = SiteImport::filezilla(dir + "/filezilla/sitemanager.xml", dir + "/filezilla/brak.xml");
  const SessionData * g = find(f, "Główny FTP");
  CHECK(f.Sessions.size() == 3, QString("trzy strony (jest %1)").arg(f.Sessions.size()));
  CHECK(g && g->Protocol == fsFTP && g->Ftps == 3 && g->UserName == "anna" && g->Password == "sekret" &&
          !g->optionBool("FtpPasvMode", true) && g->RemoteDirectory == "/home/anna" && g->Note == "notatka",
        "FTPES, tryb aktywny, katalog zdalny, hasło z base64");
  CHECK(find(f, "Praca/Firma") && find(f, "Praca/Firma")->Protocol == fsSFTP, "folder Praca, SFTP");
  CHECK(find(f, "Praca/Klienci/Anonim") && find(f, "Praca/Klienci/Anonim")->UserName == "anonymous", "zagnieżdżony folder, anonim");

  std::printf("OpenSSH\n");
  auto o = SiteImport::openssh(dir + "/ssh/config");
  QStringList names;
  for (const SessionData & x : o.Sessions) names << x.Name;
  CHECK(names == QStringList({"db", "bastion", "web1", "web2"}), "strony z Host bez masek i z Include: " + names.join(","));
  const SessionData * db = find(o, "db");
  CHECK(db && db->HostName == "10.0.0.5" && db->PortNumber == 5432 && db->PublicKeyFile.endsWith("/.ssh/db_key") &&
          db->optionInt("AddressFamily", 0) == 1 && db->optionBool("Compression", false), "db: Host * i Include");
  const SessionData * w = find(o, "web1");
  CHECK(w && w->UserName == "deploy" && w->optionBool("Tunnel", false) && w->option("TunnelHostName") == "bastion.example.com" &&
          w->optionInt("TunnelPortNumber", 22) == 2200 && w->option("TunnelUserName") == "ops", "ProxyJump jako tunel");

  std::printf("known_hosts\n");
  QFile kh(dir + "/ssh/known_hosts");
  (void)kh.open(QIODevice::ReadOnly);
  auto k = SiteImport::knownHosts(QString::fromUtf8(kh.readAll()).split('\n'), QString());
  names.clear();
  for (const SessionData & x : k.Sessions) names << x.Name;
  CHECK(names == QStringList({"github.com", "git.example:2222"}), "hosty bez powtórzeń i zaszyfrowanych: " + names.join(","));
  CHECK(find(k, "git.example:2222") && find(k, "git.example:2222")->PortNumber == 2222, "port z [host]:port");

  std::printf("INI\n");
  auto i = SiteImport::ini(dir + "/winscp.ini");
  CHECK(i.Sessions.size() == 1 && i.Sessions[0].Name == "Folder/z ini" && i.Sessions[0].Protocol == fsFTP, "bez Default Settings");

  std::printf("Zaznaczenie i błędy\n");
  SessionData existing;
  existing.Name = "web1";
  SiteImport::selectNew(o, {existing});
  CHECK(o.Selected == QList<bool>({true, true, false, true}), "istniejące strony odznaczone");
  CHECK(!SiteImport::openssh(dir + "/brak").Error.isEmpty() && !SiteImport::putty(dir + "/brak", "KiTTY").Error.isEmpty(),
        "komunikat przy braku źródła");

  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
