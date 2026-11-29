// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "script.h"
#include "logindialog.h"
#include "bookmarkdialogs.h"
#include "editmask.h"
#include "editorprefsdialog.h"
#include "selectmask.h"
#include "infodialogs.h"
#include "msgdlg.h"
#include "authenticate.h"
#include "publickey.h"
#include "configtools.h"
#include "integration.h"
#include "extensiondialog.h"
#include "remotefilesystem.h"
#include "customcommanddialogs.h"
#include <QAbstractButton>
#include <QPushButton>
#include "siteadvanced.h"
#include "importsessions.h"
#include "passworddialogs.h"
#include "copyparamsframe.h"
#include "copydialog.h"
#include <QTabWidget>
#include <QTreeWidget>
#include "uidef.h"
#include "winlook.h"
#include "systemtheme.h"

// WinLook (nagłówek używany też w testach bez QtDBus) – portal XDG przez SystemTheme
int WinLook::systemPortalColorScheme() { return SystemTheme::portalColorScheme(); }
void WinLook::watchSystemColorScheme(void (*onChange)()) { SystemTheme::watch(onChange); }
#include "config.h"
#include "translator.h"

#include <QApplication>
#include <unistd.h>
#include <QLocalSocket>
#include <QLocalServer>
#include <QCommandLineParser>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QTimer>
#include <cstdlib>

int main(int argc, char ** argv)
{
  // Tryb skryptowy/konsolowy (winscp.com): bez okien – platforma "offscreen", wyjście w terminalu
  {
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i)
      rawArgs << QString::fromLocal8Bit(argv[i]);
    if (ScriptEngine::isScriptCommandLine(rawArgs))
    {
      qputenv("QT_QPA_PLATFORM", "offscreen");
      QApplication app(argc, argv);
      app.setApplicationName(AppName);
      Configuration::migrateFromLinuxScp();
      config().load();
      int lcid = config().LocaleSafe ? config().LocaleSafe : DictTranslator::systemLcid();
      if (qEnvironmentVariable("TUXSCP_LANG") == "en") lcid = 1033;
      for (const DictTranslator::Language & l : DictTranslator::languages())   // TUXSCP_LANG=de, chs, ptg…
        if (l.Code.compare(qEnvironmentVariable("TUXSCP_LANG"), Qt::CaseInsensitive) == 0)
          lcid = l.Lcid;
      DictTranslator::install(lcid);
      return ScriptEngine::run(rawArgs);
    }
  }
  QApplication app(argc, argv);
#ifdef TUXSCP_VERSION
  QCoreApplication::setApplicationVersion(QStringLiteral(TUXSCP_VERSION));
#endif
  app.setApplicationName(AppName);
  Configuration::migrateFromLinuxScp();
  // Ikona okien i powiązanie z tuxscp.desktop (Wayland: app_id)
  QGuiApplication::setDesktopFileName("tuxscp");
  {
    QIcon icon;
    for (int s : {16, 32, 48, 64, 128, 256})
      icon.addFile(QString(":/icons/tuxscp-%1.png").arg(s), QSize(s, s));
    app.setWindowIcon(icon);
  }
  WinLook::apply(app);

  QCommandLineParser cli;
  cli.addHelpOption();
  QCommandLineOption shot("screenshot", "Zapisz zrzut okna do pliku i zakończ.", "file");
  QCommandLineOption queue("queue", "Pokaż kolejkę z przykładowymi transferami.");
  QCommandLineOption menu("menu", "Na zrzucie otwórz menu o tym numerze (0 = pierwsze).", "n");
  QCommandLineOption size("size", "Rozmiar okna, np. 1200x800.", "WxH");
  QCommandLineOption noLogin("no-login", "Nie pokazuj okna logowania przy starcie.");
  QCommandLineOption login("login", "Pokaż okno logowania także w trybie --screenshot.");
  QCommandLineOption prefs("preferences", "Otwórz okno Preferences (opcjonalnie na stronie).", "sheet");
  QCommandLineOption importSites("import-sites", "Otwórz okno Import Sites (do zrzutów ekranu).");
  QCommandLineOption pwDialog("password-dialog", "Otwórz okno haseł (save, master, change) – do zrzutów ekranu.", "name");
  QCommandLineOption siteAdv("site-advanced", "Otwórz okno Advanced Site Settings dla adresu sesji (np. sftp://h) na stronie.", "url:sheet");
  QCommandLineOption copy("copy", "Po połączeniu zaznacz ten plik w panelu zdalnym i otwórz okno Download.", "name");
  cli.addOptions({shot, queue, menu, size, noLogin, login, copy, prefs, siteAdv, importSites, pwDialog});
  cli.addPositionalArgument("url", "Sesja do otwarcia, np. sftp://user@host/ścieżka.");
  cli.addPositionalArgument("-privatekey=<plik>", "Klucz prywatny (jak w linii poleceń WinSCP).");
  // WinSCP przyjmuje /privatekey=… – zamień na postać zrozumiałą dla parsera
  QStringList args = app.arguments();
  QString privateKey;
  for (int i = args.size() - 1; i > 0; --i)
    if (args[i].startsWith("/privatekey=", Qt::CaseInsensitive) || args[i].startsWith("-privatekey=", Qt::CaseInsensitive))
      privateKey = args.takeAt(i).section('=', 1);
  cli.process(args);

  config().load();
  // ExternalSessionInExistingInstance: adres sesji (np. kliknięty link sftp://) trafia do działającego
  // okna TuxSCP przez gniazdo lokalne, a ta instancja kończy działanie
  const QString instanceServer = QString("tuxscp-%1").arg(getuid());
  if (!cli.positionalArguments().isEmpty() && !cli.isSet(shot) && config().ExternalSessionInExistingInstance)
  {
    QLocalSocket socket;
    socket.connectToServer(instanceServer);
    if (socket.waitForConnected(500))
    {
      socket.write((cli.positionalArguments().first() + "\n" + privateKey + "\n").toUtf8());
      socket.waitForBytesWritten(1000);
      socket.disconnectFromServer();
      return 0;
    }
  }
  WinLook::setMode(config().DarkTheme);   // Motyw z WinSCP.ini (DarkTheme)
  // Język: LocaleSafe z WinSCP.ini albo język systemu; TUXSCP_LANG=en/pl nadpisuje (testy, zrzuty)
  int lcid = config().LocaleSafe ? config().LocaleSafe : DictTranslator::systemLcid();
  if (qEnvironmentVariable("TUXSCP_LANG") == "en") lcid = 1033;
  for (const DictTranslator::Language & l : DictTranslator::languages())   // TUXSCP_LANG=de, chs, ptg…
    if (l.Code.compare(qEnvironmentVariable("TUXSCP_LANG"), Qt::CaseInsensitive) == 0)
      lcid = l.Lcid;
  DictTranslator::install(lcid);
  // Presety domyślne mają nazwy w języku interfejsu (TGUIConfiguration::DefaultLocalized)
  if (config().CopyParamListDefaults)
    config().CopyParamList = CopyParams::defaultPresets(config().DefaultCopyParam);
  if (config().CustomCommandsDefaults)
    config().CustomCommandList = CustomCommand::defaults();
  UiDef ui;
  if (!ui.load(":/mainwindow.json", config().UiInterface == 1))
    qFatal("Nie można wczytać :/mainwindow.json");

  MainWindow w(&ui);
  // Hasło główne (TWinConfiguration::AskForMasterPassword) – okno nad aktywnym oknem programu
  config().MasterPasswordPrompt = [&w] {
    return PasswordDialogs::askMasterPassword(QApplication::activeWindow() ? QApplication::activeWindow() : &w);
  };
  if (cli.isSet(size))
  {
    const auto wh = cli.value(size).split('x');
    if (wh.size() == 2) w.resize(wh[0].toInt(), wh[1].toInt());
  }
  if (cli.isSet(queue))
  {
    w.fillDemoQueue();
    w.setQueueVisible(true);
  }
  w.show();

  // Adres sesji albo nazwa zapisanej strony (jak "winscp.exe NazwaStrony", także "Folder/Strona")
  auto sessionFromArgument = [](const QString & target, const QString & key, SessionData & out) {
    bool ok = SessionData::parseUrl(target, out);
    if (!ok)
      for (const SessionData & site : SiteStore::load())
        if (site.Name == target)
        {
          out = site;
          ok = true;
          break;
        }
    if (ok && !key.isEmpty())
      out.PublicKeyFile = key;
    return ok;
  };
  SessionData startSession;
  const QStringList pos = cli.positionalArguments();
  const bool haveUrl = !pos.isEmpty() && sessionFromArgument(pos.first(), privateKey, startSession);
  if (!pos.isEmpty() && !haveUrl)
    qWarning("Nieprawidłowy adres sesji: %s", qPrintable(pos.first()));
  // Serwer instancji: sesje z kolejnych uruchomień (ExternalSessionInExistingInstance) w tym oknie
  QLocalServer instance;
  if (!cli.isSet(shot))
  {
    QLocalServer::removeServer(instanceServer);   // pozostałość po przerwanym procesie
    instance.listen(instanceServer);
    QObject::connect(&instance, &QLocalServer::newConnection, &w, [&instance, &w, sessionFromArgument] {
      while (QLocalSocket * c = instance.nextPendingConnection())
      {
        QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
        QObject::connect(c, &QLocalSocket::readyRead, &w, [c, &w, sessionFromArgument] {
          if (!c->canReadLine())
            return;
          const QString target = QString::fromUtf8(c->readLine()).trimmed();
          const QString key = c->canReadLine() ? QString::fromUtf8(c->readLine()).trimmed() : QString();
          SessionData d;
          if (sessionFromArgument(target, key, d))
          {
            w.showNormal();
            w.raise();
            w.activateWindow();
            w.openSession(d);
          }
        });
      }
    });
  }
  if (!cli.isSet(shot))
    QTimer::singleShot(0, &w, [&w] { w.cleanupTemporaryFolders(); });
  if (haveUrl)
    QTimer::singleShot(0, &w, [&] { w.whenStartupReady([&] { w.openSession(startSession); }); });
  else if (cli.isSet(pwDialog))
    QTimer::singleShot(0, &w, [&] {
      const QString which = cli.value(pwDialog);
      QString name = "Praca/test@serwer", p;
      bool save = false;
      if (which == "copy")
      {
        CopyParam p = config().DefaultCopyParam;
        p.IncludeFileMask = "*.txt | zz*";
        p.CPSLimit = 256 * 1024;
        CopyDialog d(true, false, {"a.txt", "b.txt"}, "/home/test", p, fsSFTP, &w);
        d.exec();
      }
      else if (which == "copyparams")
      {
        CopyParam p = config().DefaultCopyParam;
        p.IncludeFileMask = "*.txt | zz*";
        CopyParamCustomDialog d(&w, p, copyParamAttrs(true, fsSFTP));
        d.exec();
      }
      else if (which == "opendir" || which == "profiles" || which == "addbookmark")
      {
        // Zrzuty okien zakładek: sesja test@serwer, katalogi przykładowe
        SessionData d;
        SessionData::parseUrl("sftp://test@serwer", d);
        config().UseLocationProfiles = which == "profiles";
        QString l = "/home/user/projekty", r = "/var/www/html";
        BookmarkDialogs::openDirectory(&w, d, true, which == "addbookmark", l, r);
      }
      else if (which == "customcommand" || which == "adhoc")
      {
        CustomCommandType c = config().CustomCommandList.value(2);
        CustomCommandDialogs::edit(&w, which == "adhoc" ? CustomCommandDialogs::AdHoc : CustomCommandDialogs::Edit, c,
                                   config().CustomCommandList);
      }
      else if (which.startsWith("desktop:"))
      {
        QString error;
        if (!LoginDialog::createDesktopShortcut(which.mid(8), error))
          qWarning("%s", qPrintable(error));
      }
      else if (which == "msgerror")
        MessageDlg::operationError(&w, QCoreApplication::translate("x", "Cannot create remote file '%1'.")
                                         .arg("/var/www/index.html") +
                                         "\n\nPermission denied.\nError code: 3\nError message from server: Permission denied");
      else if (which == "msgconfirm")
      {
        MessageDlg::Params p;
        p.NeverAskAgainCheck = true;
        MessageDlg::show(&w, MessageDlg::mainInstruction(QCoreApplication::translate("x", "Delete 3 files?")) +
                               "\n\n" + "a.txt, b.txt, c.txt", MessageDlg::Confirmation, MessageDlg::OK | MessageDlg::Cancel, p);
      }
      else if (which == "msgtimeout")
      {
        MessageDlg::Params p;
        p.Timeout = 9;
        p.TimeoutAnswer = MessageDlg::Retry;
        MessageDlg::show(&w, "Network error: Connection to \"server\" timed out.", MessageDlg::Error,
                         MessageDlg::Retry | MessageDlg::Abort, p);
      }
      else if (which == "msghostkey" || which == "msgoverwrite" || which == "msgask")
      {
        RemoteFileSystem fs(&w);
        if (which == "msghostkey")
          fs.askHostKey("example.com:22", "ssh-ed25519", "ssh-ed25519 255 SHA256:Xc3kQ1Hk2b0oAkd8Hq3E9v6YlqR9pX4sT7uWm2ZcN0A", false);
        else if (which == "msgoverwrite")
          fs.askOverwrite("/home/test/dane/raport.txt", true, 20480, QDateTime::currentDateTime(), 12288,
                          QDateTime::currentDateTime().addDays(-3));
        else
          fs.askError(QCoreApplication::translate("x", "Cannot open remote file '%1'.").arg("/etc/shadow") +
                      "\n\nPermission denied.\nError code: 3\nError message from server: Permission denied");
      }
      else if (which == "authprompt" || which == "authbanner" || which == "authlog" || which == "authexpire")
      {
        auto * a = new AuthenticateDialog(&w, "test@example.com - TuxSCP");
        for (const char * m : {"Searching for host...", "Connecting to host...", "Authenticating...",
                               "Using username \"test\"."})
          a->addLog(QCoreApplication::translate("x", m));
        a->show();
        QTimer::singleShot(100, a, [a, which] {
          bool flag = false;
          if (which == "authprompt")
            a->prompt(QCoreApplication::translate("x", "Password"), QCoreApplication::translate("x", "Password:"), false,
                      true, &flag);
          else if (which == "authexpire")
            a->prompt("Server prompt", "You are required to change your password immediately (administrator enforced).\n"
                                       "Changing password for test.\nCurrent password: ", false, false, nullptr);
          else if (which == "authbanner")
            a->banner("Authorized access only.\nAll activity on this system is logged and monitored.\n\n"
                      "Maintenance window: Sunday 02:00-04:00 UTC.", flag);
        });
      }
      else if (which.startsWith("pubkey:"))
        PublicKey::display(&w, which.mid(7));
      else if (which.startsWith("extoptions:"))   // okno opcji rozszerzenia nr N (run|config)
      {
        const int n = which.section(':', 1, 1).toInt();
        if (n < config().ExtensionList.size())
          ExtensionDialog::execute(&w, config().ExtensionList[n],
                                   which.section(':', 2, 2) == "config" ? ExtensionOption::Config : ExtensionOption::Run, QString());
        else
          qWarning("Brak rozszerzenia %d (%s)", n, qPrintable(config().ExtensionErrors.join(" | ")));
      }
      else if (which == "integration")   // Preferencje > Integracja bez okien (test na tymczasowym HOME)
      {
        QString m;
        std::fprintf(stderr, "desktop=%d %s\n", Integration::createDesktopIcon(m), qPrintable(m));
        std::fprintf(stderr, "url=%d %s\n", Integration::registerUrlHandlers(m), qPrintable(m));
        std::fprintf(stderr, "path=%d %s\n", Integration::addToSearchPath(m), qPrintable(m.section('\n', 0, 0)));
      }
      else if (which == "cleanupdlg")
        ConfigTools::cleanup(&w);
      else if (which == "cleanup")
        w.cleanupTemporaryFolders();
      else if (which == "about")
        InfoDialogs::about(&w);
      else if (which == "license")
        InfoDialogs::license(&w);
      else if (which.startsWith("mark:"))
        QTimer::singleShot(700, &w, [&w, spec = which.mid(5)] { w.debugMark(spec); });
      else if (which == "filecolor" || which == "select")
      {
        QString mask = "*.txt; *.log";
        int color = 0x0000FF;
        bool dirs = false;
        SelectMask::execute(&w, which == "select" ? SelectMask::Select : SelectMask::FileColor, mask, &dirs, &color);
      }
      else if (which == "editorprefs")
      {
        EditorPreference e = config().EditorList.value(0);
        EditorPrefsDialog::edit(&w, e, EditorPrefsDialog::Edit);
      }
      else if (which == "editmask")
      {
        QString m = "*.txt; *.html; photo??.png | *.bak; .git/; node_modules/";
        EditMask::edit(&w, m);
      }
      else if (which == "rights")
      {
        CopyParam p = config().DefaultCopyParam;
        p.PreserveRights = true;
        CopyParamCustomDialog d(&w, p, copyParamAttrs(true, fsSFTP));
        QTimer::singleShot(100, &d, [&d] {
          if (auto * e = d.findChild<QWidget *>("RightsEdit"))
            for (auto * b : e->findChildren<QAbstractButton *>()) b->click();
          // Rozwinięta ramka uprawnień to osobne okno – zrzut do pliku z TUXSCP_POPUP_SHOT
          QTimer::singleShot(50, [] {
            if (QWidget * p = QApplication::activePopupWidget())
              p->grab().save(qEnvironmentVariable("TUXSCP_POPUP_SHOT"));
          });
        });
        d.exec();
      }
      else if (which == "save") PasswordDialogs::saveSession(&w, name, save, true, true, {"Praca"});
      else if (which == "master") PasswordDialogs::askMasterPassword(&w);
      else PasswordDialogs::changeMasterPassword(&w, p);
    });
  else if (cli.isSet(importSites))
    QTimer::singleShot(0, &w, [&] {
      ImportSessionsDialog dlg(&w);
      dlg.exec();
    });
  else if (cli.isSet(siteAdv))
    QTimer::singleShot(0, &w, [&] {
      SessionData d;
      const QString arg = cli.value(siteAdv);
      SessionData::parseUrl(arg.section(' ', 0, 0), d);
      d.setOptionInt("Color", qEnvironmentVariableIntValue("TUXSCP_TEST_COLOR"), 0);
      SiteAdvancedDialog dlg(&w, d);
      if (qEnvironmentVariableIsSet("TUXSCP_POPUP_SHOT"))
        QTimer::singleShot(100, &dlg, [&dlg] {
          if (auto * b = dlg.findChild<QPushButton *>("ColorButton")) b->click();
          QTimer::singleShot(50, [] {
            if (QWidget * p = QApplication::activePopupWidget())
              p->grab().save(qEnvironmentVariable("TUXSCP_POPUP_SHOT"));
          });
        });
      if (const QString sheet = arg.section(' ', 1); !sheet.isEmpty())
        if (auto * page = dlg.findChild<QWidget *>(sheet))
          if (auto * pages = dlg.findChild<QTabWidget *>("PageControl"))
          {
            pages->setCurrentWidget(page);
            for (QTreeWidgetItemIterator it(dlg.findChild<QTreeWidget *>("NavigationTree")); *it; ++it)
              if ((*it)->data(0, Qt::UserRole).value<QWidget *>() == page)
                (*it)->treeWidget()->setCurrentItem(*it);
          }
      dlg.exec();
    });
  else if (cli.isSet(prefs))
    QTimer::singleShot(0, &w, [&] { w.showPreferences(cli.value(prefs)); });
  else if (!cli.isSet(noLogin) && config().ShowLoginWhenNoSession && (!cli.isSet(shot) || cli.isSet(login)))
    QTimer::singleShot(0, &w, [&] { w.whenStartupReady([&] { w.showLogin(); }); });  // "Show Login dialog on startup"

  if (cli.isSet(shot))
  {
    // Z adresem sesji: zrzut po połączeniu i wczytaniu katalogu
    auto takeShot = [&] {
      QPixmap pm = w.grab();
      if (cli.isSet(menu))
      {
        // Zrzut otwartego menu ("2") albo menu z podmenu ("2:3" – podmenu pozycji nr 3) doklejony obok
        const auto acts = w.menuBar()->actions();
        const int n = cli.value(menu).section(':', 0, 0).toInt();
        const int subIndex = cli.value(menu).contains(':') ? cli.value(menu).section(':', 1).toInt() : -1;
        if (n >= 0 && n < acts.size())
          if (QMenu * m = acts[n]->menu())
          {
            emit m->aboutToShow();
            m->adjustSize();
            const QRect r = w.menuBar()->actionGeometry(acts[n]);
            const QPixmap mp = m->grab();
            QPixmap sp;
            QRect subRect;
            const auto items = m->actions();
            if (subIndex >= 0 && subIndex < items.size())
              if (QMenu * sm = items[subIndex]->menu())
              {
                emit sm->aboutToShow();
                sm->adjustSize();
                sp = sm->grab();
                subRect = m->actionGeometry(items[subIndex]);
              }
            const QPoint mpos(r.left(), w.menuBar()->y() + r.bottom() + 1);
            const QPoint spos(mpos.x() + mp.width() - 3, mpos.y() + subRect.top() - 3);
            QPixmap out(qMax(pm.width(), spos.x() + sp.width()), qMax(pm.height(), mpos.y() + mp.height()));
            out.fill(Qt::white);
            QPainter p(&out);
            p.drawPixmap(0, 0, pm);
            p.drawPixmap(mpos, mp);
            if (!sp.isNull())
              p.drawPixmap(spos, sp);
            p.end();
            pm = out;
          }
      }
      pm.save(cli.value(shot));
      // Otwarte okna edytora – osobny zrzut
      for (QWidget * t : QApplication::topLevelWidgets())
        if (t->isVisible() && (t->inherits("EditorWindow") || t->inherits("FileFindDialog")))
        {
          QString f = cli.value(shot);
          f.insert(f.lastIndexOf('.'), t->inherits("EditorWindow") ? "-editor" : "-find");
          t->grab().save(f);
        }
      // Otwarte okno modalne (błąd, pytanie) – osobny zrzut obok
      if (QWidget * modal = QApplication::activeModalWidget())
      {
        QString f = cli.value(shot);
        f.insert(f.lastIndexOf('.'), "-dialog");
        modal->grab().save(f);
      }
      QCoreApplication::exit(0);
      std::exit(0);  // także z wnętrza pętli okna modalnego
    };
    if (haveUrl)
    {
      QObject::connect(&w, &MainWindow::sessionOpened, &w, [&] {   // tylko pierwsza sesja
        if (cli.isSet(copy))
          QTimer::singleShot(800, &w, [&] { w.debugCopy(cli.value(copy)); });
        QTimer::singleShot(qEnvironmentVariableIsSet("TUXSCP_SHOT_DELAY") ? qEnvironmentVariableIntValue("TUXSCP_SHOT_DELAY") : cli.value(copy).startsWith("editsave") ? 5000 : cli.value(copy).startsWith("keepuptodate") ? 14000 : cli.value(copy).startsWith("find") ? 6000 : cli.value(copy).startsWith("duplicate") ? 7000 : cli.value(copy).startsWith("queue") || cli.value(copy).startsWith("gen") || cli.value(copy).startsWith("dupl") || cli.value(copy).startsWith("movr") ? 4000 : cli.value(copy).contains(";ext:") ? 9000 : 1500, &w, takeShot);
      }, Qt::SingleShotConnection);
      QTimer::singleShot(qMax(30000, qEnvironmentVariableIntValue("TUXSCP_SHOT_DELAY") + 10000), &app, [&] {
        qWarning("Przekroczono czas połączenia");
        takeShot();
      });
    }
    else
    {
      // Bez sesji: operacje --copy "mark:..." od razu (np. karta lokalna – localtab:)
      if (cli.isSet(copy))
        QTimer::singleShot(300, &w, [&] { w.debugCopy(cli.value(copy)); });
      QTimer::singleShot(qEnvironmentVariableIsSet("TUXSCP_SHOT_DELAY") ? qEnvironmentVariableIntValue("TUXSCP_SHOT_DELAY")
                         : cli.value(pwDialog).startsWith("mark:") ? 1500 : 400, &w, takeShot);
    }
  }
  return app.exec();
}
