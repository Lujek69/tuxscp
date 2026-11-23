// SPDX-License-Identifier: GPL-3.0-or-later
#include "logindialog.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFont>
#include <QPalette>
#include <QStyleFactory>
#include <QTimer>

// Jasny motyw zbliżony do Windows 10/11 (WinSCP: Font = Segoe UI, Height = -12)
static void applyWindowsLook(QApplication & app)
{
  app.setStyle(QStyleFactory::create("Fusion"));

  QPalette p;
  p.setColor(QPalette::Window, QColor(0xf0, 0xf0, 0xf0));
  p.setColor(QPalette::WindowText, Qt::black);
  p.setColor(QPalette::Base, Qt::white);
  p.setColor(QPalette::AlternateBase, QColor(0xf7, 0xf7, 0xf7));
  p.setColor(QPalette::Text, Qt::black);
  p.setColor(QPalette::Button, QColor(0xe1, 0xe1, 0xe1));
  p.setColor(QPalette::ButtonText, Qt::black);
  p.setColor(QPalette::Highlight, QColor(0x00, 0x78, 0xd7));
  p.setColor(QPalette::HighlightedText, Qt::white);
  p.setColor(QPalette::ToolTipBase, Qt::white);
  p.setColor(QPalette::ToolTipText, Qt::black);
  p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6d, 0x6d, 0x6d));
  p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6d, 0x6d, 0x6d));
  app.setPalette(p);

  QFont f;
  f.setFamilies({"Segoe UI", "Selawik", "Open Sans", "Noto Sans", "DejaVu Sans"});
  f.setPixelSize(12);
  app.setFont(f);
}

int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  app.setApplicationName("proto-login");
  applyWindowsLook(app);

  QCommandLineParser cli;
  cli.addHelpOption();
  QCommandLineOption shot("screenshot", "Zapisz zrzut okna do pliku i zakończ.", "file");
  QCommandLineOption proto("protocol", "Wybierz protokół (0 SFTP, 1 SCP, 2 FTP, 3 WebDAV, 4 S3).", "n");
  QCommandLineOption site("site", "Zaznacz zapisaną stronę o tej nazwie.", "name");
  QCommandLineOption size("size", "Rozmiar okna, np. 1000x500.", "WxH");
  cli.addOptions({shot, proto, site, size});
  cli.process(app);

  LoginDialog dlg;
  if (cli.isSet(site)) dlg.selectSiteByName(cli.value(site));
  if (cli.isSet(proto)) dlg.setProtocol(cli.value(proto).toInt());
  if (cli.isSet(size))
  {
    const auto wh = cli.value(size).split('x');
    if (wh.size() == 2) dlg.resize(wh[0].toInt(), wh[1].toInt());
  }

  if (cli.isSet(shot))
  {
    dlg.show();
    QTimer::singleShot(300, [&] {
      dlg.grab().save(cli.value(shot));
      app.quit();
    });
    return app.exec();
  }

  dlg.show();
  return app.exec();
}
