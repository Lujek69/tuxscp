// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "uidef.h"
#include "winlook.h"
#include "config.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QTimer>
#include <cstdlib>

int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setApplicationName(AppName);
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
  QCommandLineOption copy("copy", "Po połączeniu zaznacz ten plik w panelu zdalnym i otwórz okno Download.", "name");
  cli.addOptions({shot, queue, menu, size, noLogin, login, copy, prefs});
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
  UiDef ui;
  if (!ui.load(":/mainwindow.json"))
    qFatal("Nie można wczytać :/mainwindow.json");

  MainWindow w(&ui);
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

  SessionData startSession;
  const QStringList pos = cli.positionalArguments();
  const bool haveUrl = !pos.isEmpty() && SessionData::parseUrl(pos.first(), startSession);
  if (!pos.isEmpty() && !haveUrl)
    qWarning("Nieprawidłowy adres sesji: %s", qPrintable(pos.first()));
  startSession.PublicKeyFile = privateKey;
  if (haveUrl)
    QTimer::singleShot(0, &w, [&] { w.openSession(startSession); });
  else if (cli.isSet(prefs))
    QTimer::singleShot(0, &w, [&] { w.showPreferences(cli.value(prefs)); });
  else if (!cli.isSet(noLogin) && config().ShowLoginWhenNoSession && (!cli.isSet(shot) || cli.isSet(login)))
    QTimer::singleShot(0, &w, [&] { w.showLogin(); });  // "Show Login dialog on startup"

  if (cli.isSet(shot))
  {
    // Z adresem sesji: zrzut po połączeniu i wczytaniu katalogu
    auto takeShot = [&] {
      QPixmap pm = w.grab();
      if (cli.isSet(menu))
      {
        // Zrzut otwartego menu doklejony w miejscu, gdzie by się pokazało
        const auto acts = w.menuBar()->actions();
        const int n = cli.value(menu).toInt();
        if (n >= 0 && n < acts.size())
          if (QMenu * m = acts[n]->menu())
          {
            const QRect r = w.menuBar()->actionGeometry(acts[n]);
            m->adjustSize();
            m->ensurePolished();
            const QPixmap mp = m->grab();
            QPixmap out(qMax(pm.width(), r.left() + mp.width()), qMax(pm.height(), r.bottom() + mp.height()));
            out.fill(Qt::white);
            QPainter p(&out);
            p.drawPixmap(0, 0, pm);
            p.drawPixmap(r.left(), w.menuBar()->y() + r.bottom() + 1, mp);
            p.end();
            pm = out;
          }
      }
      pm.save(cli.value(shot));
      // Otwarte okna edytora – osobny zrzut
      for (QWidget * t : QApplication::topLevelWidgets())
        if (t->isVisible() && t->inherits("EditorWindow"))
        {
          QString f = cli.value(shot);
          f.insert(f.lastIndexOf('.'), "-editor");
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
      QObject::connect(&w, &MainWindow::sessionOpened, &w, [&] {
        if (cli.isSet(copy))
          QTimer::singleShot(800, &w, [&] { w.debugCopy(cli.value(copy)); });
        QTimer::singleShot(cli.value(copy).startsWith("editsave") ? 5000 : 1500, &w, takeShot);
      });
      QTimer::singleShot(30000, &app, [&] { qWarning("Przekroczono czas połączenia"); takeShot(); });
    }
    else
      QTimer::singleShot(400, &w, takeShot);
  }
  return app.exec();
}
