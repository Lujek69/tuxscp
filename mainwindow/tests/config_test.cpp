// SPDX-License-Identifier: GPL-3.0-or-later
// Test konfiguracji: zapis/odczyt WinSCP.ini, współistnienie ustawień i stron.
// Uruchamiać z tymczasowym XDG_CONFIG_HOME (nie rusza prawdziwej konfiguracji).
#include "config.h"
#include "sessiondata.h"

#include <QCoreApplication>
#include <QFile>
#include <cstdio>

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { ++failures; std::printf("  FAIL: %s\n", msg); } \
                              else std::printf("  ok:   %s\n", msg); } while (0)

int main(int argc, char ** argv)
{
  QCoreApplication app(argc, argv);
  if (!qEnvironmentVariableIsSet("XDG_CONFIG_HOME"))
  {
    std::printf("Ustaw XDG_CONFIG_HOME na katalog tymczasowy.\n");
    return 2;
  }
  QFile::remove(Configuration::iniPath());

  Configuration & c = config();
  c.load();
  CHECK(c.ConfirmOverwriting && c.ConfirmDeleting && !c.ShowHiddenFiles && c.FormatSizeBytes == 1 &&
          c.EditorTabSize == 8 && c.QueueViewShow == 1 && c.ResumeSupport == 1 && c.ResumeThreshold == 102400,
        "wartości domyślne jak w WinSCP");
  CHECK(g_ResumeThreshold.load() == 102400, "próg .filepart = 100 KB");

  SessionData s;
  s.Name = "Folder/test@host ą";
  s.HostName = "host";
  s.UserName = "test";
  CHECK(SiteStore::saveSite(s), "zapis strony");

  c.ShowHiddenFiles = true;
  c.FormatSizeBytes = 2;
  c.EditorTabSize = 4;
  c.ResumeSupport = 0;
  CHECK(c.save(), "zapis konfiguracji");
  CHECK(g_ResumeThreshold.load() < 0, "rsOn: wszystkie pliki przez .filepart");

  CHECK(SiteStore::load().size() == 1 && SiteStore::load().first().Name == s.Name,
        "strona przetrwała zapis konfiguracji");
  SessionData s2 = s;
  s2.Name = "druga";
  SiteStore::saveSite(s2);

  c.ShowHiddenFiles = false;
  c.EditorTabSize = 8;
  c.load();
  CHECK(c.ShowHiddenFiles && c.FormatSizeBytes == 2 && c.EditorTabSize == 4 && c.ResumeSupport == 0,
        "konfiguracja przetrwała zapis stron");
  CHECK(SiteStore::load().size() == 2, "obie strony zapisane");

  QFile f(Configuration::iniPath());
  const QString ini = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
  CHECK(ini.contains("[Configuration\\Interface]") && ini.contains("ShowHiddenFiles=1") &&
          ini.contains("[Configuration\\Interface\\Editor]") && ini.contains("TabSize=4") &&
          ini.contains("[Sessions\\Folder/test@host%20%C4%85]"),
        "format pliku zgodny z WinSCP.ini");
  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
