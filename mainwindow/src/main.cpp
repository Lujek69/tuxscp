// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"
#include "uidef.h"
#include "winlook.h"

#include <QApplication>
#include <QDebug>
#include <QCommandLineParser>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QTimer>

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
  cli.addOptions({shot, queue, menu, size});
  cli.process(app);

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

  if (qEnvironmentVariableIsSet("LINUXSCP_DEBUG"))
  {
    qWarning().noquote() << "theme" << QIcon::themeName() << QIcon::themeSearchPaths()
            << "go-up null:" << QIcon::fromTheme("go-up").isNull();
    for (QWidget * c : w.findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
      qWarning().noquote() << c->metaObject()->className() << c->objectName() << c->geometry() << c->isVisible();
    for (QWidget * c : w.centralWidget()->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
      qWarning().noquote() << "  central:" << c->metaObject()->className() << c->objectName() << c->geometry() << c->isVisible();
    for (QWidget * c : w.findChildren<QWidget *>("LocalPanel"))
    {
      qWarning().noquote() << "LocalPanel" << c->geometry() << c->isVisible() << c->isHidden() << c->testAttribute(Qt::WA_WState_ExplicitShowHide) << c->isWindow() << c->windowFlags();
      for (QWidget * d : c->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        qWarning().noquote() << "   " << d->metaObject()->className() << d->objectName() << d->geometry() << d->isVisible();
    }
  }

  if (cli.isSet(shot))
  {
    QTimer::singleShot(400, [&] {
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
      app.quit();
    });
  }
  return app.exec();
}
