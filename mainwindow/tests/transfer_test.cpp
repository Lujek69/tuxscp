// SPDX-License-Identifier: GPL-3.0-or-later
// Test integracyjny przesyłania przez TransferQueue (to samo co okno główne).
// Użycie: transfer_test sftp://test@HOST /home/test/dane <klucz_prywatny>
// Pobiera wybrane pliki/katalogi, wysyła je z powrotem do ~/upload_test
// i porównuje sumy SHA-256 (lokalnie oraz przez ssh na serwerze).
#include "sessiondata.h"
#include "transferqueue.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>
#include <cstdio>

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { ++failures; std::printf("  FAIL: %s\n", qPrintable(msg)); } \
                              else std::printf("  ok:   %s\n", qPrintable(msg)); } while (0)

static QString sha(const QString & file)
{
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) return {};
  QCryptographicHash h(QCryptographicHash::Sha256);
  h.addData(&f);
  return h.result().toHex();
}

// Sumy plików z drzewa lokalnego: ścieżka względna -> sha256
static QMap<QString, QString> localTree(const QString & root)
{
  QMap<QString, QString> out;
  QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
  while (it.hasNext())
  {
    const QString f = it.next();
    out[QDir(root).relativeFilePath(f)] = sha(f);
  }
  return out;
}

// To samo po stronie serwera, przez ssh + sha256sum
static QMap<QString, QString> remoteTree(const QString & host, const QString & key, const QString & root)
{
  QProcess p;
  p.start("ssh", {"-i", key, "-o", "BatchMode=yes", host,
                  QString("cd '%1' && find . -type f -print0 | xargs -0 sha256sum").arg(root)});
  p.waitForFinished(120000);
  QMap<QString, QString> out;
  for (const QString & line : QString::fromUtf8(p.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts))
    out[line.mid(66).mid(2)] = line.left(64);   // "<sha>  ./ścieżka"
  return out;
}

static bool runItem(TransferQueue & q, bool upload, const QStringList & src, const QString & target,
                    QString * error = nullptr, int cancelAfterMs = -1, double * mbps = nullptr)
{
  QEventLoop loop;
  bool ok = false;
  qint64 bytes = 0;
  QElapsedTimer t;
  t.start();
  const int id = q.add(upload, src, target);
  QObject::connect(&q, &TransferQueue::itemProgress, &loop, [&](int i) {
    if (const QueueItem * it = q.item(i)) bytes = it->Progress.Done;
  });
  QObject::connect(&q, &TransferQueue::itemFinished, &loop,
                   [&](int i, bool, const QString &, const QString & e, bool canceled, bool) {
    if (i != id) return;
    ok = e.isEmpty() && !canceled;
    if (error) *error = canceled ? "canceled" : e;
    loop.quit();
  });
  if (cancelAfterMs >= 0)
    QTimer::singleShot(cancelAfterMs, &loop, [&] { q.cancel(id); });
  QTimer::singleShot(300000, &loop, &QEventLoop::quit);
  loop.exec();
  if (mbps && t.elapsed() > 0)
    *mbps = bytes / 1048576.0 / (t.elapsed() / 1000.0);
  return ok;
}

int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  if (argc < 4)
  {
    std::printf("Użycie: %s sftp://user@host /zdalny/katalog/dane klucz_prywatny\n", argv[0]);
    return 2;
  }
  SessionData s;
  SessionData::parseUrl(QString::fromLocal8Bit(argv[1]), s);
  const QString data = QString::fromLocal8Bit(argv[2]);
  s.PublicKeyFile = QString::fromLocal8Bit(argv[3]);
  const QString sshHost = s.UserName + "@" + s.HostName;
  const QString remoteUpload = QFileInfo(data).path() + "/upload_test";

  QTemporaryDir tmp;
  TransferQueue q(nullptr, s);

  std::printf("1. Pobieranie (download)\n");
  const QStringList items = {"100_MB.bin", "5_MB.bin", "pusty.txt", "1023_bajty.bin", "zażółć gęślą jaźń.txt",
                             "📁 emoji 🚀.txt", "plik ze spacjami.txt", "Ąę katalog", "gleboko", "duzo_plikow",
                             "link_do_pliku.txt", "stary_2001.txt"};
  QStringList src;
  for (const QString & i : items) src << data + "/" + i;
  QString error;
  double mbps = 0;
  CHECK(runItem(q, false, src, tmp.path(), &error, -1, &mbps), "pobranie bez błędów " + error);
  std::printf("  prędkość: %.1f MB/s\n", mbps);
  CHECK(QFileInfo(tmp.path() + "/100_MB.bin").size() == 100LL * 1024 * 1024, "100_MB.bin ma pełny rozmiar");
  CHECK(QDir(tmp.path() + "/duzo_plikow").entryList(QDir::Files).size() == 2000, "duzo_plikow: 2000 plików");
  CHECK(QFile::exists(tmp.path() + "/gleboko/a/b/c/d/e/f/g/h/dno.txt"), "głębokie zagnieżdżenie");
  CHECK(QFileInfo(tmp.path() + "/stary_2001.txt").lastModified().date().year() == 2001, "zachowany czas modyfikacji");
  CHECK(!QFile::exists(tmp.path() + "/100_MB.bin.filepart"), "brak pozostałości .filepart");

  std::printf("2. Wysyłanie (upload) do %s\n", qPrintable(remoteUpload));
  QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                            QString("rm -rf '%1' && mkdir -p '%1'").arg(remoteUpload)});
  QStringList up;
  for (const QString & e : QDir(tmp.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
    up << tmp.path() + "/" + e;
  CHECK(runItem(q, true, up, remoteUpload, &error, -1, &mbps), "wysłanie bez błędów " + error);
  std::printf("  prędkość: %.1f MB/s\n", mbps);

  std::printf("3. Porównanie sum SHA-256 (lokalne kopie vs serwer)\n");
  const auto local = localTree(tmp.path());
  const auto remote = remoteTree(sshHost, s.PublicKeyFile, remoteUpload);
  CHECK(local.size() == remote.size(),
        QString("liczba plików: lokalnie %1, na serwerze %2").arg(local.size()).arg(remote.size()));
  int diff = 0;
  for (auto it = local.begin(); it != local.end(); ++it)
    if (remote.value(it.key()) != it.value())
    {
      if (++diff <= 5) std::printf("    różnica: %s\n", qPrintable(it.key()));
    }
  CHECK(diff == 0, QString("zgodne sumy wszystkich plików (różnic: %1)").arg(diff));
  const auto original = remoteTree(sshHost, s.PublicKeyFile, data + "/Ąę katalog");
  Q_UNUSED(original);
  CHECK(remote.value("zażółć gęślą jaźń.txt") == sha(tmp.path() + "/zażółć gęślą jaźń.txt"), "polskie znaki w nazwie");

  std::printf("4. Przerwanie transferu w trakcie\n");
  QTemporaryDir tmp2;
  CHECK(!runItem(q, false, {data + "/rzadki_3_GB.img"}, tmp2.path(), &error, 500) && error == "canceled",
        "transfer przerwany (" + error + ")");
  CHECK(QDir(tmp2.path()).entryList(QDir::Files).isEmpty(), "po przerwaniu nie zostaje plik ani .filepart");

  std::printf("5. Katalog bez dostępu (oczekiwany błąd)\n");
  // askError pokazałby okno – w teście pomijamy go przez brak rodzica i automatyczne zamknięcie
  QTimer::singleShot(1500, [] {
    for (QWidget * w : QApplication::topLevelWidgets())
      if (w->isVisible() && w->inherits("QMessageBox"))
      {
        std::printf("  okno błędu: %s\n", qPrintable(w->findChild<QWidget *>("qt_msgbox_label")
                                                     ? w->findChild<QWidget *>("qt_msgbox_label")->property("text").toString()
                                                         .section('\n', 0, 0) : QString()));
        // przycisk "Skip"
        for (QObject * b : w->findChildren<QObject *>())
          if (b->inherits("QPushButton") && b->property("text").toString().remove('&') == "Skip")
            QMetaObject::invokeMethod(b, "click");
      }
  });
  QTemporaryDir tmp3;
  const bool r = runItem(q, false, {data + "/brak_dostepu"}, tmp3.path(), &error);
  CHECK(!r && error.contains("skipped"), "błąd zgłoszony i pominięty: " + error.section('\n', 0, 0));

  std::printf("5b. Przenoszenie (Move = Upload/Download and Delete)\n");
  {
    QTemporaryDir mv;
    QDir(mv.path()).mkpath("przenies/pod");
    auto write = [](const QString & f, const QByteArray & d) { QFile x(f); if (x.open(QIODevice::WriteOnly)) x.write(d); };
    write(mv.path() + "/przenies/a.txt", "a");
    write(mv.path() + "/przenies/pod/b.txt", "bb");
    auto moveItem = [&](bool upload, const QString & src, const QString & dst) {
      QEventLoop l; bool ok = false;
      const int id = q.add(upload, {src}, dst, true);
      QObject::connect(&q, &TransferQueue::itemFinished, &l, [&](int i, bool, const QString &, const QString & e, bool c, bool) {
        if (i == id) { ok = e.isEmpty() && !c; if (!e.isEmpty()) std::printf("    %s\n", qPrintable(e)); l.quit(); } });
      l.exec();
      return ok;
    };
    CHECK(moveItem(true, mv.path() + "/przenies", remoteUpload), "Upload and Delete");
    CHECK(!QFileInfo::exists(mv.path() + "/przenies"), "lokalny katalog źródłowy usunięty");
    const bool ok = moveItem(false, remoteUpload + "/przenies", mv.path());
    CHECK(ok && QFile::exists(mv.path() + "/przenies/pod/b.txt"), "Download and Delete");
    QProcess pr;
    pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                     QString("test -e '%1/przenies' && echo jest || echo brak").arg(remoteUpload)});
    pr.waitForFinished(30000);
    CHECK(QString::fromUtf8(pr.readAllStandardOutput()).trimmed() == "brak", "zdalny katalog źródłowy usunięty");
  }

  std::printf("6. Operacje na plikach (SFTP)\n");
  {
    SftpFileSystem fs(nullptr);
    QEventLoop loop;
    QObject::connect(&fs, &SftpFileSystem::opened, &loop, &QEventLoop::quit);
    fs.open(s);
    loop.exec();
    auto wait = [&](int id) {
      QString err;
      QEventLoop l;
      QObject::connect(&fs, &FileSystem::operationFinished, &l, [&](int i, const QString & e) {
        if (i == id) { err = e; l.quit(); }
      });
      l.exec();
      return err;
    };
    auto remote = [&](const QString & cmd) {
      QProcess pr;
      pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, cmd});
      pr.waitForFinished(30000);
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    const QString base = remoteUpload + "/ops";
    CHECK(wait(fs.createDirectory(base, -1)).isEmpty(), "Create folder");
    CHECK(wait(fs.createDirectory(base + "/Nowy katalog ąę", 0750)).isEmpty(), "Create folder z uprawnieniami 0750");
    CHECK(remote(QString("stat -c %a '%1/Nowy katalog ąę'").arg(base)) == "750", "uprawnienia 750 na serwerze");
    CHECK(!wait(fs.createDirectory(base + "/Nowy katalog ąę", -1)).isEmpty(), "błąd przy istniejącym katalogu");
    remote(QString("printf abc > '%1/plik.txt'; mkdir -p '%1/drzewo/a/b'; touch '%1/drzewo/a/b/x'").arg(base));
    CHECK(wait(fs.rename(base + "/plik.txt", base + "/zmieniony ż.txt")).isEmpty(), "Rename");
    CHECK(remote(QString("cat '%1/zmieniony ż.txt'").arg(base)) == "abc", "plik po zmianie nazwy");
    CHECK(!wait(fs.rename(base + "/zmieniony ż.txt", base + "/drzewo")).isEmpty(), "Rename na istniejącą nazwę = błąd");
    CHECK(wait(fs.changeMode({base + "/drzewo"}, 0600, 0077, true, false)).isEmpty(), "chmod rekurencyjny");
    CHECK(remote(QString("stat -c %a '%1/drzewo' '%1/drzewo/a/b/x'").arg(base)).split('\n').join(' ') == "700 600",
          "chmod: katalog 700, plik 600 (bity x pliku bez zmian)");
    {
      qint64 bytes = -1; int files = 0, dirs = 0;
      QEventLoop l;
      const int id = fs.calculateSize({base});
      QObject::connect(&fs, &FileSystem::sizeCalculated, &l, [&](int i, qint64 b, int f, int d) {
        if (i == id) { bytes = b; files = f; dirs = d; l.quit(); }
      });
      l.exec();
      CHECK(bytes == 3 && files == 2 && dirs == 5, QString("Calculate: %1 B, %2 pliki, %3 katalogi").arg(bytes).arg(files).arg(dirs));
    }
    CHECK(wait(fs.remove({base})).isEmpty(), "Delete rekurencyjny");
    CHECK(remote(QString("test -e '%1' && echo jest || echo brak").arg(base)) == "brak", "katalog usunięty z serwera");
  }

  QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                            QString("rm -rf '%1'").arg(remoteUpload)});
  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
