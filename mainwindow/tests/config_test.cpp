// SPDX-License-Identifier: GPL-3.0-or-later
// Test konfiguracji: zapis/odczyt WinSCP.ini, współistnienie ustawień i stron.
// Uruchamiać z tymczasowym XDG_CONFIG_HOME (nie rusza prawdziwej konfiguracji).
#include "extensions.h"
#include "bookmarks.h"
#include "config.h"
#include "filemasks.h"
#include "customcommand.h"
#include <QKeySequence>
#include "passwords.h"
#include "sessionlog.h"
#include <QDir>
#include <QTemporaryDir>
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
          c.EditorTabSize == 8 && c.QueueViewShow == 1 && c.DefaultCopyParam.ResumeSupport == 1 && c.DefaultCopyParam.ResumeThreshold == 102400,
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
  c.DefaultCopyParam.ResumeSupport = 0;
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
  CHECK(c.ShowHiddenFiles && c.FormatSizeBytes == 2 && c.EditorTabSize == 4 && c.DefaultCopyParam.ResumeSupport == 0,
        "konfiguracja przetrwała zapis stron");
  CHECK(SiteStore::load().size() == 2, "obie strony zapisane");

  QFile f(Configuration::iniPath());
  const QString ini = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
  CHECK(ini.contains("[Configuration\\Interface]") && ini.contains("ShowHiddenFiles=1") &&
          ini.contains("[Configuration\\Interface\\Editor]") && ini.contains("TabSize=4") &&
          ini.contains("[Sessions\\Folder/test@host%20%C4%85]"),
        "format pliku zgodny z WinSCP.ini");
  // Ustawienia zaawansowane i klucze nieznane portowi przechodzą przez wczytanie i zapis bez zmian
  {
    QFile w(Configuration::iniPath());
    if (w.open(QIODevice::Append))
      w.write("\n[Sessions\\zaawansowana]\nHostName=h\nProxyMethod=2\nProxyHost=proxy.example\nCipher=chacha20,aes,aesgcm,3des,WARN,des,blowfish,arcfour\n"
              "SftpServer=sudo%20/usr/lib/openssh/sftp-server\nNieznanyKlucz=abc\n");
    w.close();
    QList<SessionData> sites = SiteStore::load();
    SessionData adv;
    for (const SessionData & x : sites) if (x.Name == "zaawansowana") adv = x;
    CHECK(adv.optionInt("ProxyMethod", 0) == 2 && adv.option("ProxyHost") == "proxy.example" &&
            adv.option("SftpServer") == "sudo /usr/lib/openssh/sftp-server" && adv.optionInt("Timeout", 15) == 15,
          "odczyt ustawień zaawansowanych (wartość domyślna dla brakującego klucza)");
    adv.setOptionInt("Timeout", 15, 15);     // domyślna – nie zapisuje się
    adv.setOptionInt("PingType", 2, 0);
    SiteStore::saveSite(adv);
    QFile r(Configuration::iniPath());
    const QString text = r.open(QIODevice::ReadOnly) ? QString::fromUtf8(r.readAll()) : QString();
    CHECK(text.contains("NieznanyKlucz=abc") && text.contains("PingType=2") && !text.contains("\nTimeout=") &&
            text.contains("SftpServer=sudo%20/usr/lib/openssh/sftp-server"),
          "zapis: nieznane klucze zachowane, wartości domyślne pominięte");
  }
  // Hasła w formacie WinSCP
  {
    // Wektor z testów Metasploita (rex/parser/winscp_spec.rb) – hasło zapisane przez prawdziwy WinSCP
    CHECK(Passwords::decrypt("A35C7659654B2AB83C292F392E323D31392F392E2A392E723A392E3D3034332F2835323B723F33312F383A2F383A3B2F3B3B3B",
                             "usernameserver.feralhosting.com") == "sdfsdfgsggg",
          "zgodność z WinSCP (wektor testowy)");
    const QByteArray simple = Passwords::encrypt("zażółć!", "jan" "host.pl");
    CHECK(simple.size() >= 100 && Passwords::decrypt(simple, "janhost.pl") == "zażółć!" &&
            Passwords::decrypt(simple, "innyhost.pl").isEmpty() && !Passwords::isStrong(simple),
          "zaciemnienie hasła kluczem użytkownik+host");
    const QByteArray strong = Passwords::strongEncrypt("tajne hasło", "Glowne1!");
    QString out;
    CHECK(Passwords::isStrong(strong) && Passwords::strongDecrypt(strong, "Glowne1!", out) && out == "tajne hasło" &&
            !Passwords::strongDecrypt(strong, "zle", out), "AES z hasłem głównym, złe hasło odrzucone");
    const QByteArray verifier = Passwords::createVerifier("Glowne1!");
    CHECK(Passwords::verify("Glowne1!", verifier) && !Passwords::verify("glowne1!", verifier), "weryfikator hasła głównego");
    CHECK(Passwords::quality("abc") == 0 && Passwords::quality("Abcdef") == 1 && Passwords::quality("") == -1,
          "ocena hasła jak IsValidPassword");

    SessionData h;
    h.Name = "z hasłem";
    h.HostName = "serwer";
    h.UserName = "u";
    h.Password = "p@ss";
    h.storePasswords(true, QString());
    SiteStore::saveSite(h);
    Configuration & c = config();
    QStringList errors;
    CHECK(c.changeMasterPassword("Glowne1!", errors) && errors.isEmpty() && c.UseMasterPassword, "włączenie hasła głównego");
    SessionData h2;
    for (const SessionData & x : SiteStore::load()) if (x.Name == "z hasłem") h2 = x;
    QString err;
    CHECK(h2.needsMasterPassword() && !h2.loadPasswords(QString(), err) && h2.loadPasswords("Glowne1!", err) &&
            h2.Password == "p@ss", "hasło strony przeszyfrowane hasłem głównym");
    c.setMasterPassword("Glowne1!");
    CHECK(c.changeMasterPassword(QString(), errors) && errors.isEmpty() && !c.UseMasterPassword, "usunięcie hasła głównego");
    SessionData h3;
    for (const SessionData & x : SiteStore::load()) if (x.Name == "z hasłem") h3 = x;
    CHECK(!h3.needsMasterPassword() && h3.loadPasswords(QString(), err) && h3.Password == "p@ss", "z powrotem zaciemnione");
  }
  // Dziennik sesji: wzorce nazw, rotacja, ustawienia w [Configuration\Logging]
  {
    SessionData d;
    d.Name = "Praca/serwer";
    d.HostName = "host.pl";
    const QDateTime t(QDate(2026, 3, 4), QTime(5, 6, 7));
    const QString name = SessionLog::expandFileName("%TEMP%/!Y-!M-!D_!T_!@_!S_!!.log", t, &d);
    CHECK(name == QDir::tempPath() + "/2026-03-04_050607_host.pl_Praca_serwer_!.log", qPrintable("wzorce nazwy dziennika: " + name));
    Configuration & c = config();
    QTemporaryDir dir;
    c.Logging = true;
    c.LogFileName = dir.path() + "/s.log";
    c.LogFileAppend = false;
    c.LogMaxSize = 300;
    c.LogMaxCount = 2;
    c.LogActions = true;
    c.ActionsLogFileName = dir.path() + "/s.xml";
    {
      SessionLog log(d);
      for (int i = 0; i < 40; ++i)
        log.add('.', QString("wiersz %1").arg(i));
      SessionLog::Action a;
      a.Name = "upload";
      a.Parameters = {{"filename", "/a & b.txt"}, {"destination", "/x/a.txt"}};
      a.Success = false;
      a.Error = "Brak dostępu\n\nPermission denied.";
      log.action(a);
    }
    QStringList files = QDir(dir.path()).entryList({"s.log*"}, QDir::Files, QDir::Name);
    CHECK(files == QStringList({"s.log", "s.log.1", "s.log.2"}), qPrintable("rotacja: najwyżej 2 stare pliki: " + files.join(",")));
    QFile xml(dir.path() + "/s.xml");
    const QString x = xml.open(QIODevice::ReadOnly) ? QString::fromUtf8(xml.readAll()) : QString();
    CHECK(x.contains("<upload>") && x.contains("value=\"/a &amp; b.txt\"") && x.contains("<message>Permission denied.</message>") &&
            x.trimmed().endsWith("</session>"), "dziennik XML: akcja z błędem, znaki zastąpione, zamknięty");
    c.LogProtocol = 1;
    c.save();
    c.Logging = false;
    c.LogProtocol = 0;
    c.load();
    CHECK(c.Logging && c.LogProtocol == 1 && c.LogMaxSize == 300 && c.LogMaxCount == 2 && c.LogActions, "ustawienia dziennika zapisane");
  }
  // Zakładki / profile lokalizacji: zapis w [Configuration\Bookmarks\...] i odczyt
  {
    SessionData d;
    SessionData::parseUrl("sftp://jan@example.com:2222", d);
    const QString key = Bookmarks::sessionKey(d);
    CHECK(key == "jan@example.com:2222", qPrintable("klucz sesji: " + key));
    QList<Bookmark> in = {
      {"/var/www", "", "", "/var/www", 0},
      {"Projekt = ważny", "Praca", "/home/jan/projekt", "/srv/projekt", 0},
      {"Kopie", "Praca", "/home/jan/kopie", "", 0},
    };
    Bookmarks::save(key, in);
    Bookmarks::save(Bookmarks::sharedKey(), {{"/etc", "", "", "/etc", 0}});
    const QList<Bookmark> out = Bookmarks::load(key);
    bool same = out.size() == in.size();
    for (int i = 0; same && i < in.size(); ++i)
    {
      const Bookmark * o = nullptr;
      for (const Bookmark & b : out)
        if (b.Name == in[i].Name && b.Node == in[i].Node) o = &b;
      same = o && o->Local == in[i].Local && o->Remote == in[i].Remote;
    }
    CHECK(same, "zakładki: zapis i odczyt (folder, '=' i polskie znaki w nazwie)");
    CHECK(Bookmarks::load(Bookmarks::sharedKey()).size() == 1, "zakładki wspólne osobno");
    Bookmarks::save(Bookmarks::sharedKey(), {{"/etc", "", "", "/etc", 0x4000 | '1'}});
    CHECK(Bookmarks::load(Bookmarks::sharedKey()).value(0).ShortCut == (0x4000 | '1'), "skrót klawiszowy zakładki wspólnej");
    QFile ini(Configuration::iniPath());
    const QString t = ini.open(QIODevice::ReadOnly) ? QString::fromUtf8(ini.readAll()) : QString();
    CHECK(t.contains("[Configuration\\Bookmarks\\Remote\\jan@example.com%3A2222\\Praca]") &&
            t.contains("Projekt %3D wa%C5%BCny=/srv/projekt"), "zakładki: format WinSCP.ini");
    CHECK(!t.contains("Kopie=\n") && !t.contains("/var/www=\n"), "zakładki: puste strony pomijane");
  }
  // Polecenia własne: wzorce jak TCustomCommand/TFileCustomCommand/TLocalCustomCommand
  {
    CustomCommandData d;
    d.HostName = "example.com";
    d.UserName = "jan";
    d.PortNumber = 2222;
    d.SessionName = "Praca";
    using CC = CustomCommand::Kind;
    const QString f = CustomCommand::fileCommand("cat \"!\" '!' ! !!x", CustomCommand::Remote, d, "/srv/www", "a \"$b\".txt", QString());
    CHECK(f == "cat \"a \\\"\\$b\\\".txt\" 'a \"$b\".txt' a \"\\$b\".txt !x", qPrintable("escapowanie nazw w cudzysłowach: " + f));
    CHECK(CustomCommand::fileCommand("echo !/ !@ !u !# !N", CustomCommand::Remote, d, "/srv", QString(), QString()) ==
            "echo /srv/ example.com jan 2222 Praca", "wzorce sesji");
    CHECK(CustomCommand::fileCommand("ls !&", CustomCommand::Remote, d, "/", QString(),
                                     CustomCommand::shellFileList({"a b", "-x", "c$"})) == "ls \"a b\" \"./-x\" \"c\\$\"",
          "lista plików !&");
    CHECK(CustomCommand::fileCommand("diff \"!^!\" \"!\" !\\", CustomCommand::Local, d, "/r", "/tmp/x", QString(), "/home/l/", "/home/l/y") ==
            "diff \"/home/l/y\" \"/tmp/x\" /home/l", "polecenie lokalne bez escapowania, !^! i !\\");
    const auto ps = CustomCommand::prompts("tar -f \"!?&Archive Name:?archive.tgz!\" !?Raw\\?x y! !&", CustomCommand::Remote);
    CHECK(ps.size() == 2 && ps[0].Text == "&Archive Name:" && ps[0].Default == "archive.tgz" && ps[1].Text == "Raw" &&
            ps[1].Default == "x y" && !ps[1].Delimit, "pytania !?…?…! (z \\? bez escapowania)");
    const QString inter = CustomCommand::interactive("grep \"!?P?!\" !& !`echo 1`", CustomCommand::Remote, {"a!b$"},
                                                     [](const QString & c) { return c == "echo 1" ? QString("w!") : QString(); });
    CHECK(inter == "grep \"a!!b\\$\" !& w!!", qPrintable("przebieg interaktywny: " + inter));
    CHECK(CustomCommand::fileCommand(inter, CustomCommand::Remote, d, "/", QString(), "\"f\"") == "grep \"a!b\\$\" \"f\" w!",
          "przebieg końcowy po interaktywnym");
    QString err;
    CHECK(!CustomCommand::validate("cp ! !&", CustomCommand::Remote, err) && err.contains("4") && err.contains("6"),
          qPrintable("! i !& naraz – błąd: " + err));
    CHECK(!CustomCommand::validate("echo !?niedomknięte", CustomCommand::Remote, err), "niedomknięty wzorzec");
    CHECK(CustomCommand::isFileCommand("touch \"!\"", CC::Remote) && !CustomCommand::isFileCommand("ls -la", CC::Remote) &&
            CustomCommand::isFileListCommand("ls !&", CC::Remote) && CustomCommand::hasLocalFileName("diff !^! !"),
          "rodzaje poleceń");
    // Lista w WinSCP.ini: domyślne nie są zapisywane; zmienione – nazwa=polecenie, flagi, skróty
    Configuration & c = config();
    c.load();
    CHECK(c.CustomCommandsDefaults && c.CustomCommandList.size() == 6, "domyślne polecenia własne");
    c.CustomCommandList = {{"&Moje = 1", "ls -la !&", ccShowResults, 0x4000 | '1'}, {"Lokalne", "xdg-open \"!\"", ccLocal, 0}};
    c.CustomCommandsDefaults = false;
    c.save();
    c.CustomCommandList.clear();
    c.load();
    CHECK(!c.CustomCommandsDefaults && c.CustomCommandList.size() == 2 && c.CustomCommandList[0].Name == "&Moje = 1" &&
            c.CustomCommandList[0].Params == ccShowResults && c.CustomCommandList[0].ShortCut == (0x4000 | '1') &&
            c.CustomCommandList[1].Params == ccLocal,
          "polecenia własne: zapis i odczyt");
    QFile ini(Configuration::iniPath());
    const QString t = ini.open(QIODevice::ReadOnly) ? QString::fromUtf8(ini.readAll()) : QString();
    CHECK(t.contains("[Configuration\\Interface\\CustomCommands]\n&Moje %3D 1=ls -la !&") &&
            t.contains("[Configuration\\Interface\\CustomCommandsShortCuts]\n&Moje %3D 1=16433"),
          "polecenia własne: format WinSCP.ini");
    c.CustomCommandList.clear();
    c.save();
    c.load();
    CHECK(!c.CustomCommandsDefaults && c.CustomCommandList.isEmpty(), "pusta lista (CustomCommandsNone)");
    CHECK(CustomCommand::shortCutText(0x4000 | '1') == QKeySequence(Qt::CTRL | Qt::Key_1).toString(QKeySequence::NativeText) &&
            CustomCommand::toShortCut(Qt::CTRL | Qt::SHIFT | Qt::ALT | Qt::Key_G) == (0x2000 | 0x4000 | 0x8000 | 'G'),
          "skróty klawiszowe TShortCut");
  }
  // Reguły automatycznego wyboru presetu (TCopyParamRule::Matches)
  {
    CopyParamPreset p;
    p.HasRule = true;
    p.RuleHostName = "*.example.com";
    p.RuleRemoteDirectory = "/var/www/*";
    CHECK(p.ruleMatches("srv.example.com", "jan", "/var/www/html", "/home/jan"), "reguła: host i podkatalog");
    CHECK(p.ruleMatches("srv.example.com", "jan", "/var/www/html/img", "/home/jan"), "reguła: głębszy podkatalog");
    CHECK(!p.ruleMatches("srv.example.com", "jan", "/var/www", "/home/jan"), "reguła: sam katalog nadrzędny nie pasuje");
    CHECK(!p.ruleMatches("example.org", "jan", "/var/www/html", "/home/jan"), "reguła: inny host");
    p.RuleHostName.clear();
    p.RuleRemoteDirectory = "/srv/dane";
    p.RuleLocalDirectory = "*/projekty/*";
    p.RuleUserName = "jan;ewa";
    CHECK(p.ruleMatches("h", "ewa", "/srv/dane", "/home/ewa/projekty/a") && p.ruleMatches("h", "jan", "/srv/dane/x", "/home/ewa/projekty/a/b"),
          "reguła: katalog z podkatalogami, lista użytkowników, katalog lokalny");
    CHECK(!p.ruleMatches("h", "adam", "/srv/dane", "/home/ewa/projekty/a"), "reguła: inny użytkownik");
    p.HasRule = false;
    CHECK(!p.ruleMatches("h", "jan", "/srv/dane", "/home/ewa/projekty/a"), "preset bez reguły nie jest wybierany");
  }
  // Lista edytorów (Preferencje > Edytory): [Configuration\Interface\Editor\N]
  {
    Configuration & c = config();
    c.EditorList = {{"*.py; *.sh", EditorPreference::External, "gnome-text-editor", true, false},
                    {"*.pdf", EditorPreference::Open, QString(), false, false},
                    {"*.*", EditorPreference::Internal, QString(), false, false}};
    c.save();
    c.EditorList.clear();
    c.load();
    QStringList got;
    for (const auto & e : c.EditorList) got << e.FileMask + "/" + QString::number(e.Editor);
    CHECK(got == QStringList({"*.py; *.sh/1", "*.pdf/2", "*.*/0"}), qPrintable("lista edytorów: " + got.join(" | ")));
    CHECK(c.editorFor("skrypt.sh").Editor == EditorPreference::External && c.editorFor("a.pdf").Editor == EditorPreference::Open &&
            c.editorFor("x.txt").Editor == EditorPreference::Internal && c.EditorList[0].name() == "Gnome-text-editor",
          "wybór edytora według maski");
  }
  // Kolory plików (Preferencje > Kolory plików): FileColors = CommaText "BBGGRR:maska"
  {
    CHECK(commaTextSplit("a, \"b c\" ,\"d\"\"e\",") == QStringList({"a", "b c", "d\"e", ""}), "CommaText: odczyt");
    CHECK(commaTextJoin({"a", "b c", "d\"e", "f,g", ""}) == "a,\"b c\",\"d\"\"e\",\"f,g\",\"\"", "CommaText: zapis");
    Configuration & c = config();
    const int version = c.FileColorsVersion;
    c.setFileColors({{0x0000FF, "*.txt"}, {0xFF8000, "*.sh; *.md"}, {0x008000, "*/"}, {0x000000, "*>1M"}});
    CHECK(c.FileColorsVersion != version, "kolory plików: nowa wersja listy");
    c.save();
    c.setFileColors({});
    c.load();
    QStringList got;
    for (const FileColor & fc : c.FileColors) got << QString::number(fc.Color, 16) + "=" + fc.Mask;
    CHECK(got == QStringList({"ff=*.txt", "ff8000=*.sh; *.md", "8000=*/", "0=*>1M"}), qPrintable("kolory plików: " + got.join(" | ")));
    QFile f(Configuration::iniPath());
    f.open(QIODevice::ReadOnly);
    const QString t = QString::fromUtf8(f.readAll());
    CHECK(t.contains("FileColors=0000FF:*.txt,\"FF8000:*.sh; *.md\",008000:*/,000000:*>1M\n"), "kolory plików: format WinSCP");
    // DirViewGetItemColor: dopasowanie bez rekurencji i bez dopasowań niejawnych
    CHECK(FileMasks("*.txt").matchesColor("a.txt", false, "/x", 0, 0) && !FileMasks("*.txt").matchesColor("d", true, "/x", 0, 0),
          "kolor: maska plików nie barwi katalogów");
    CHECK(FileMasks("*/").matchesColor("d", true, "/x", 0, 0) && !FileMasks("*/").matchesColor("a.txt", false, "/x", 0, 0),
          "kolor: maska katalogów");
    CHECK(FileMasks("| *.tmp").matchesColor("a.txt", false, "/x", 0, 0) && !FileMasks("| *.tmp").matchesColor("a.tmp", false, "/x", 0, 0),
          "kolor: sama maska wykluczająca");
    CHECK(!FileMasks("src/").matchesColor("plik", true, "/home/src", 0, 0), "kolor: katalog nie dziedziczy koloru rodzica");
    // DirViewMatchMask (zaznaczanie maską, filtr): katalogi pasują niejawnie, gdy maska dotyczy tylko plików
    bool implicit = false;
    CHECK(FileMasks("*.txt").matchesName("d", true, 0, 0, implicit) && implicit, "filtr: katalog pasuje niejawnie");
    CHECK(FileMasks("*.txt").matchesName("a.txt", false, 0, 0, implicit) && !implicit &&
            !FileMasks("*.txt").matchesName("a.jpg", false, 0, 0, implicit), "zaznaczanie: maska plików");
    CHECK(!FileMasks("| *.jpg").matchesName("a.jpg", false, 0, 0, implicit) &&
            FileMasks("| *.jpg").matchesName("a.txt", false, 0, 0, implicit) && !implicit, "filtr: maska wykluczająca");
    CHECK(FileMasks("*>100K").matchesName("x", false, 200000, 0, implicit) && !FileMasks("*>100K").matchesName("x", false, 1000, 0, implicit),
          "zaznaczanie: warunek rozmiaru");
  }
  // Drzewa katalogów, interfejs i historia poleceń (klucze WinSCP)
  {
    Configuration & c = config();
    c.LocalPanelTree = {true, 140};
    c.RemotePanelTree = {false, 90};
    c.UiInterface = 1;
    c.ExplorerDriveViewWidth = 222;
    c.History.clear();
    c.addToHistory("Commands", "ls -la");
    c.addToHistory("Commands", "pwd");
    c.addToHistory("Commands", "ls -la");   // powtórzenie przenosi na początek
    c.addToHistory("LocalCommands", "make");
    c.save();
    c.LocalPanelTree = {};
    c.RemotePanelTree = {true, 1};
    c.UiInterface = 0;
    c.ExplorerDriveViewWidth = 0;
    c.History.clear();
    c.load();
    CHECK(c.LocalPanelTree.DriveView && c.LocalPanelTree.DriveViewHeight == 140, "drzewo panelu lokalnego: zapis i odczyt");
    CHECK(!c.RemotePanelTree.DriveView && c.RemotePanelTree.DriveViewHeight == 90, "drzewo panelu zdalnego: zapis i odczyt");
    CHECK(c.UiInterface == 1 && c.ExplorerDriveViewWidth == 222, "interfejs Explorer i szerokość drzewa");
    CHECK(c.History.value("Commands") == QStringList({"ls -la", "pwd"}), "historia poleceń: kolejność bez powtórzeń");
    CHECK(c.History.value("LocalCommands") == QStringList({"make"}), "historia poleceń lokalnych");
    QFile f(Configuration::iniPath());
    f.open(QIODevice::ReadOnly);
    const QString t = QString::fromUtf8(f.readAll());
    CHECK(t.contains("[Configuration\\Interface\\Commander\\LocalPanel]") && t.contains("DriveView=1\nDriveViewHeight=140\n"),
          "drzewo: klucze WinSCP DriveView/DriveViewHeight");
    CHECK(t.contains("[Configuration\\History\\Commands]\n0=ls -la\n1=pwd\n"), "historia: format WinSCP");
    CHECK(t.contains("Interface=1\n"), "Interface=1 w [Configuration\\Interface]");
  }
  // Katalog tymczasowy (Preferencje > Miejsce zapisu, TemporaryDirectoryForRemoteFiles)
  {
    Configuration & c = config();
    QTemporaryDir base;
    c.DDTemporaryDirectory = base.path();
    CHECK(c.expandedTemporaryDirectory() == base.path(), "własny katalog tymczasowy");
    c.TemporaryDirectoryAppendSession = true;
    c.TemporaryDirectoryAppendPath = true;
    c.TemporaryDirectoryDeterministic = false;
    QString root;
    const QString d1 = c.temporaryDirectoryForRemoteFiles("/home/test/dane", "test@serwer", false, &root);
    CHECK(root.startsWith(base.path() + "/scp") && d1 == root + "/test@serwer/home/test/dane" && QDir(d1).exists(),
          qPrintable("katalog edycji: scpXXXXX/sesja/ścieżka: " + d1));
    const QString d2 = c.temporaryDirectoryForRemoteFiles("/home/test/dane", "test@serwer", true, &root);
    CHECK(d2 == root && QFileInfo(d2).fileName().startsWith("scp"), "prosty katalog (bez sesji i ścieżki)");
    c.TemporaryDirectoryDeterministic = true;
    const QString d3 = c.temporaryDirectoryForRemoteFiles("/var/www", "a/b", false, &root);
    CHECK(root.isEmpty() && d3 == base.path() + "/a_b/var/www", qPrintable("deterministyczny: " + d3));
    const QStringList found = c.findTemporaryFolders();
    CHECK(found.size() == 2 && found.contains(QFileInfo(d2).absoluteFilePath()), "wyszukiwanie katalogów scp*");
    c.save();
    c.DDTemporaryDirectory.clear();
    c.TemporaryDirectoryAppendSession = false;
    c.load();
    CHECK(c.DDTemporaryDirectory == base.path() && c.TemporaryDirectoryAppendSession && c.TemporaryDirectoryDeterministic,
          "Miejsce zapisu: zapis i odczyt");
    c.DDTemporaryDirectory.clear();
    c.TemporaryDirectoryDeterministic = false;
    c.TemporaryDirectoryAppendSession = false;
    CHECK(c.expandedTemporaryDirectory() == Configuration::systemTemporaryDirectory(), "systemowy katalog tymczasowy");
  }
  // Rozszerzenia (TCustomCommandType::LoadExtension, ParseOption, GetCommandWithExpandedOptions)
  {
    const QStringList lines = {
      "#!/bin/bash",
      "# @name &Test Extension",
      "# @command bash \"%EXTENSION_PATH%\" \"%Mode%\" \"%Name%\" ^",
      "#   \"%Flag%\" !&",
      "# @description Opis",
      "# @flag RemoteFiles",
      "# @flag ShowResults",
      "# @side Remote",
      "# @shortcut Ctrl+Shift+F9",
      "# @option - -run group \"Grupa\"",
      "# @option Name -run textbox \"&Name:\" \"a!b\"",
      "# @option Mode -config dropdownlist \"&Mode:\" fast fast=Szybko \"slow=Powoli \"\"bezpiecznie\"\"\"",
      "# @option Flag checkbox \"&Flag\" \"\" \"-flag\"",
      "echo kod",
      "# @name Ignorowane po kodzie"};
    Extension e;
    QString error;
    CHECK(Extensions::parse(lines, "/x/Test.WinSCPextension.sh", e, error), qPrintable("rozszerzenie: parsowanie " + error));
    CHECK(e.Command.Name == "&Test Extension" && e.Description == "Opis", "rozszerzenie: @name, @description (pierwsza linia kodu kończy nagłówek)");
    CHECK(e.Command.Command == "bash \"%EXTENSION_PATH%\" \"%Mode%\" \"%Name%\" \"%Flag%\" !&", qPrintable("rozszerzenie: @command z ^: " + e.Command.Command));
    CHECK(!(e.Command.Params & ccLocal) && (e.Command.Params & ccRemoteFiles) && (e.Command.Params & ccShowResults),
          "rozszerzenie: @side Remote, @flag");
    CHECK(CustomCommand::shortCutText(e.Command.ShortCut) == "Ctrl+Shift+F9", "rozszerzenie: @shortcut");
    CHECK(e.Options.size() == 4 && e.Options[0].OptionKind == ExtensionOption::Group && !e.Options[0].isControl(),
          "rozszerzenie: opcja grupy");
    CHECK(e.Options[2].Params == QStringList({"fast=Szybko", "slow=Powoli \"bezpiecznie\""}) && (e.Options[2].Flags & ExtensionOption::Config),
          qPrintable("rozszerzenie: lista z cudzysłowami: " + e.Options[2].Params.join("|")));
    CHECK((e.Options[3].Flags & ExtensionOption::Config) && e.Options[3].Default.isEmpty() && e.Options[3].Params == QStringList({"-flag"}),
          "rozszerzenie: pole wyboru (domyślnie -config)");
    e.Id = "userext\\Test";
    QHash<QString, QString> values;
    values.insert("userext\\Test\\Mode", "slow!");
    const QString cmd = Extensions::expandOptions(e, values, "strona");
    CHECK(cmd == "bash \"%EXTENSION_PATH%\" \"slow!!\" \"a!b\" \"\" !&", qPrintable("rozszerzenie: podstawianie opcji: " + cmd));
    Extension bad;
    CHECK(!Extensions::parse({"# @command x"}, "/x/B.WinSCPextension.sh", bad, error) && error.contains("@name"),
          "rozszerzenie: brak @name = błąd");
    CHECK(!Extensions::parse({"# @name A", "# @command x", "# @flag Nieznana"}, "/x/C.WinSCPextension.sh", bad, error),
          "rozszerzenie: nieznany @flag = błąd");
    CHECK(!Extensions::parse({"# @name A", "# @command x", "# @option A textbox \"a\"", "# @option a textbox \"b\""},
                             "/x/D.WinSCPextension.sh", bad, error), "rozszerzenie: powtórzony identyfikator opcji = błąd");
    CHECK(Extensions::baseName("Verify.WinSCPextension.sh") == "Verify" && Extensions::baseName("Verify.WinSCPextension") == "Verify" &&
          Extensions::baseName("Verify.sh").isEmpty() && Extensions::baseName("x.WinSCPextensionX").isEmpty(), "rozszerzenie: nazwa bazowa");
    // Katalog użytkownika (XDG_CONFIG_HOME testu): wczytanie, %EXTENSION_PATH%, lista usuniętych
    QDir().mkpath(Extensions::userDirectory());
    const QString path = Extensions::userDirectory() + "/Moje.WinSCPextension.py";
    { QFile f(path); f.open(QIODevice::WriteOnly); f.write("# @name Moje\n# @command python3 \"%EXTENSION_PATH%\" !\nprint(1)\n"); }
    QList<Extension> all = Extensions::loadAll({});
    bool found = false;
    for (const Extension & x : all)
      if (x.Id == "userext\\Moje" && x.Command.Command == "python3 \"" + path + "\" !" && (x.Command.Params & ccLocal))
        found = true;
    CHECK(found, "rozszerzenie: wczytanie z katalogu użytkownika");
    all = Extensions::loadAll({"userext\\Moje"});
    found = false;
    for (const Extension & x : all)
      found = found || x.Id == "userext\\Moje";
    CHECK(!found, "rozszerzenie: usunięte pomijane");
    QFile::remove(path);
  }
  // Preferencje dopięte: klucze WinSCP (nazwy z REGCONFIG) i własny plik INI
  {
    Configuration & c = config();
    c.NortonLikeMode = 2;
    c.DDTransferConfirmation = 1;
    c.SessionRememberPassword = false;
    c.PanelSearch = -1;
    c.TreeOnLeft = true;
    c.ShowFullAddress = false;
    c.AutoWorkspace = "Moja przestrzeń";
    c.PuttyPath = "xterm -e ssh !U@!@";
    c.save();
    c.NortonLikeMode = 1; c.DDTransferConfirmation = 2; c.SessionRememberPassword = true; c.PanelSearch = 0;
    c.TreeOnLeft = false; c.ShowFullAddress = true; c.AutoWorkspace.clear(); c.PuttyPath.clear();
    c.load();
    CHECK(c.NortonLikeMode == 2 && c.DDTransferConfirmation == 1 && !c.SessionRememberPassword && c.PanelSearch == -1 &&
            c.TreeOnLeft && !c.ShowFullAddress && c.AutoWorkspace == "Moja przestrzeń" && c.PuttyPath == "xterm -e ssh !U@!@",
          "nowe opcje Preferencji: zapis i odczyt");
    QFile f(Configuration::iniPath());
    f.open(QIODevice::ReadOnly);
    const QString t = QString::fromUtf8(f.readAll());
    CHECK(t.contains("ExplorerStyleSelection=2\n") && t.contains("DDTransferConfirmation2=1\n") &&
            t.contains("QueueRememberPassword=0\n") && t.contains("PanelSearch=-1\n"),
          "nowe opcje: nazwy kluczy jak w WinSCP");
    f.close();
    // Własny plik INI: wskazanie w ~/.config/TuxSCP/custom-ini, powrót do automatycznego
    QTemporaryDir other;
    const QString custom = other.filePath("inny.ini");
    Configuration::setCustomIniPath(custom);
    CHECK(Configuration::iniPath() == custom, "własny plik INI: ścieżka");
    c.save();
    CHECK(QFile::exists(custom), "własny plik INI: zapis do wskazanego pliku");
    Configuration::setCustomIniPath(QString());
    CHECK(Configuration::iniPath() == Configuration::defaultIniPath() && !QFile::exists(Configuration::customIniPointer()),
          "automatyczny plik INI po wyłączeniu własnego");
    c.NortonLikeMode = 1; c.DDTransferConfirmation = 2; c.SessionRememberPassword = true; c.PanelSearch = 0;
    c.TreeOnLeft = false; c.ShowFullAddress = true; c.AutoWorkspace.clear(); c.PuttyPath.clear();
    c.save();
  }
  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
