// SPDX-License-Identifier: GPL-3.0-or-later
// Test integracyjny przesyłania przez TransferQueue (to samo co okno główne).
// Użycie: transfer_test sftp://test@HOST /home/test/dane <klucz_prywatny>
// Pobiera wybrane pliki/katalogi, wysyła je z powrotem do ~/upload_test
// i porównuje sumy SHA-256 (lokalnie oraz przez ssh na serwerze).
#include "sshconnection.h"
#include "filesystem.h"
#include "sessiondata.h"
#include "transferqueue.h"
#include "copyparam.h"
#include "sessionlog.h"
#include "config.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>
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
  const int id = q.add(upload, src, target, false, false, nullptr, true);   // jak transfer w tle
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

// Okno komunikatu: MessageDlg (TMessageForm) albo QMessageBox
static bool isMessageBox(QWidget * w)
{
  return w->inherits("QMessageBox") || w->objectName() == "MessageForm";
}

static QString messageText(QWidget * w)
{
  QStringList parts;
  for (const char * name : {"qt_msgbox_label", "qt_msgbox_informativelabel", "MainMessageLabel", "MessageLabel", "MessageMemo"})
    if (QObject * l = w->findChild<QObject *>(name))
      parts << (l->property("text").isValid() ? l->property("text").toString() : l->property("plainText").toString());
  return parts.join('\n');
}

int main(int argc, char ** argv)
{
  QApplication app(argc, argv);
  // Certyfikat samopodpisany (FTPS) / nieznany klucz hosta: w teście "Connect Once" (bez zapisu)
  QTimer hostKeyResponder;
  QObject::connect(&hostKeyResponder, &QTimer::timeout, [] {
    // Certyfikat TLS: domyślnie "No" (bez zapamiętania); CERT_BUTTON=Yes zapisuje go w WinSCP.ini
    static const QString certButton = qEnvironmentVariable("CERT_BUTTON", "No");
    for (QWidget * w : QApplication::topLevelWidgets())
      if (w->isVisible() && isMessageBox(w))
      {
        const bool cert = messageText(w).contains("certificate is not known");
        for (QObject * b : w->findChildren<QObject *>())
          if (b->inherits("QPushButton") &&
              b->property("text").toString().remove('&') == (cert ? certButton : QString("Connect Once")))
          {
            std::printf("  (%s: %s)\n", cert ? "certyfikat TLS" : "klucz hosta", qPrintable(cert ? certButton : "Connect Once"));
            QMetaObject::invokeMethod(b, "click");
          }
      }
  });
  hostKeyResponder.start(200);
  // Inne okna (np. błąd z Retry/Skip/Abort) – wypisz treść, żeby zawieszony test było widać
  QTimer dialogLogger;
  QObject::connect(&dialogLogger, &QTimer::timeout, [] {
    static QSet<QWidget *> seen;
    for (QWidget * w : QApplication::topLevelWidgets())
      if (w->isVisible() && isMessageBox(w) && !seen.contains(w))
      {
        seen.insert(w);
        std::printf("  [okno] %s\n", qPrintable(messageText(w).replace('\n', " | ")));
      }
  });
  dialogLogger.start(3000);
  if (argc < 4)
  {
    std::printf("Użycie: %s sftp://user@host /zdalny/katalog/dane klucz_prywatny\n", argv[0]);
    return 2;
  }
  SessionData s;
  SessionData::parseUrl(QString::fromLocal8Bit(argv[1]), s);
  const QString data = QString::fromLocal8Bit(argv[2]);
  s.PublicKeyFile = QString::fromLocal8Bit(argv[3]);
  // Ustawienia zaawansowane jak w WinSCP.ini: SESSION_OPTIONS="ProxyMethod=2;ProxyHost=127.0.0.1;…"
  for (const QString & kv : qEnvironmentVariable("SESSION_OPTIONS").split(';', Qt::SkipEmptyParts))
    s.setOption(kv.section('=', 0, 0), kv.section('=', 1), QString(QChar(0)));
  s.ProxyPassword = qEnvironmentVariable("PROXY_PASSWORD");
  // S3: login to klucz dostępu, więc konto ssh do sprawdzania plików podaje SSH_USER
  const QString sshHost = qEnvironmentVariable("SSH_USER", s.UserName) + "@" + qEnvironmentVariable("SSH_HOST", s.HostName);
  // WebDAV: katalog główny serwera to podkatalog w systemie plików VM (np. /home/test/dav)
  const QString fsRoot = qEnvironmentVariable("REMOTE_FS_ROOT");
  auto srv = [&](const QString & p) { return fsRoot + p; };
  const bool hasModes = s.Protocol != fsWebDAV && s.Protocol != fsS3;   // WebDAV i S3 nie mają uprawnień
  // Serwer testowy WebDAV/S3 (rclone) trzyma listingi katalogów przez 1 s – po zmianach przez ssh odczekaj
  auto settle = [&] { if (!hasModes) QThread::msleep(1500); };
  const QString remoteUpload = FileSystem::join(QFileInfo(data).path(), "upload_test");

  QTemporaryDir tmp;
  TransferQueue q(nullptr, s);
  // Dziennik sesji / XML: LOG_FILE=…, LOG_LEVEL=-1..2, XML_LOG=…
  std::shared_ptr<SessionLog> sessionLog;
  if (qEnvironmentVariableIsSet("LOG_FILE") || qEnvironmentVariableIsSet("XML_LOG"))
  {
    Configuration & c = config();
    c.Logging = qEnvironmentVariableIsSet("LOG_FILE");
    c.LogFileName = qEnvironmentVariable("LOG_FILE");
    c.LogFileAppend = false;
    c.LogProtocol = qEnvironmentVariableIntValue("LOG_LEVEL");
    c.LogActions = qEnvironmentVariableIsSet("XML_LOG");
    c.ActionsLogFileName = qEnvironmentVariable("XML_LOG");
    sessionLog = std::make_shared<SessionLog>(s);
    q.setLog(sessionLog, QString());   // nagłówek sesji dopisuje kolejka przy łączeniu
  }

  if (qEnvironmentVariableIsSet("EXPIRE_OLD_FILE"))
  {
    // Wygasłe hasło (PAM przez keyboard-interactive): odpowiedzi z plików, wypisywane są tylko pytania.
    // EXPIRE_PHASE=2 – logowanie nowym hasłem po zmianie.
    auto readFile = [](const QString & f) {
      QFile file(f);
      return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
    };
    const QString oldPassword = readFile(qEnvironmentVariable("EXPIRE_OLD_FILE"));
    const QString newPassword = readFile(qEnvironmentVariable("EXPIRE_NEW_FILE"));
    const bool phase2 = qEnvironmentVariable("EXPIRE_PHASE") == "2";
    SessionData e = s;
    e.PublicKeyFile.clear();
    e.Password.clear();
    e.setOption("TryAgent", "0", "1");
    RemoteFileSystem fs(nullptr);
    int prompts = 0;
    RemoteFileSystem::Prompter prompter;
    prompter.Password = [&](const QString & title, const QString & prompt, bool echo) {
      ++prompts;
      std::printf("  [pytanie %d] %s | %s%s\n", prompts, qPrintable(title), qPrintable(QString(prompt).replace('\n', " / ")),
                  echo ? " (echo)" : "");
      if (prompts > 8)
        return QString();
      const QString p = prompt.toLower();
      if (p.contains("new") || p.contains("retype") || p.contains("nowe") || p.contains("ponownie"))
        return newPassword;
      return phase2 ? newPassword : oldPassword;
    };
    fs.setPrompter(prompter);
    QObject::connect(&fs, &RemoteFileSystem::progress, [](const QString & m) {
      std::printf("  [postęp] %s\n", qPrintable(QString(m).replace('\n', " / ")));
    });
    QEventLoop loop;
    bool opened = false;
    QString failure;
    QObject::connect(&fs, &RemoteFileSystem::opened, &loop, [&] { opened = true; loop.quit(); });
    QObject::connect(&fs, &RemoteFileSystem::openFailed, &loop, [&](const QString & m) { failure = m; loop.quit(); });
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    fs.open(e);
    loop.exec();
    std::printf("%s %s\n", opened ? "POŁĄCZONO" : "BŁĄD:", qPrintable(QString(failure).replace('\n', " / ")));
    return opened ? 0 : 1;
  }

  if (qEnvironmentVariableIsSet("SMALL_FILES"))
  {
    // Wiele małych plików: katalog duzo_plikow (2000 plików) w obie strony, czas i pliki/s
    QString error;
    QElapsedTimer t;
    t.start();
    runItem(q, false, {data + "/duzo_plikow"}, tmp.path(), &error);
    const double down = t.elapsed() / 1000.0;
    std::printf("download 2000 plików: %.1f s (%.0f plików/s) %s\n", down, 2000 / down, qPrintable(error.section('\n', 0, 0)));
    QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                              QString("rm -rf '%1'; mkdir -p '%1'").arg(srv(remoteUpload))});
    settle();
    t.restart();
    runItem(q, true, {tmp.path() + "/duzo_plikow"}, remoteUpload, &error);
    const double up = t.elapsed() / 1000.0;
    std::printf("upload 2000 plików: %.1f s (%.0f plików/s) %s\n", up, 2000 / up, qPrintable(error.section('\n', 0, 0)));
    QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                              QString("rm -rf '%1'").arg(srv(remoteUpload))});
    return 0;
  }

  if (qEnvironmentVariableIsSet("SPEED_ONLY"))
  {
    // Sam przepływ: jeden plik 100 MB w obie strony
    QString error;
    double mbps = 0;
    runItem(q, false, {data + "/100_MB.bin"}, tmp.path(), &error, -1, &mbps);
    std::printf("download 100 MB: %.1f MB/s %s\n", mbps, qPrintable(error));
    QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                              QString("mkdir -p '%1'").arg(srv(remoteUpload))});
    settle();
    runItem(q, true, {tmp.path() + "/100_MB.bin"}, remoteUpload, &error, -1, &mbps);
    std::printf("upload 100 MB: %.1f MB/s %s\n", mbps, qPrintable(error));
    QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                              QString("rm -rf '%1'").arg(srv(remoteUpload))});
    return 0;
  }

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
                            QString("rm -rf '%1' && mkdir -p '%1'").arg(srv(remoteUpload))});
  settle();
  QStringList up;
  for (const QString & e : QDir(tmp.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
    up << tmp.path() + "/" + e;
  CHECK(runItem(q, true, up, remoteUpload, &error, -1, &mbps), "wysłanie bez błędów " + error);
  std::printf("  prędkość: %.1f MB/s\n", mbps);

  std::printf("3. Porównanie sum SHA-256 (lokalne kopie vs serwer)\n");
  const auto local = localTree(tmp.path());
  const auto remote = remoteTree(sshHost, s.PublicKeyFile, srv(remoteUpload));
  CHECK(local.size() == remote.size(),
        QString("liczba plików: lokalnie %1, na serwerze %2").arg(local.size()).arg(remote.size()));
  int diff = 0;
  for (auto it = local.begin(); it != local.end(); ++it)
    if (remote.value(it.key()) != it.value())
    {
      if (++diff <= 5) std::printf("    różnica: %s\n", qPrintable(it.key()));
    }
  CHECK(diff == 0, QString("zgodne sumy wszystkich plików (różnic: %1)").arg(diff));
  const auto original = remoteTree(sshHost, s.PublicKeyFile, srv(data) + "/Ąę katalog");
  Q_UNUSED(original);
  CHECK(remote.value("zażółć gęślą jaźń.txt") == sha(tmp.path() + "/zażółć gęślą jaźń.txt"), "polskie znaki w nazwie");

  std::printf("4. Przerwanie transferu w trakcie\n");
  QTemporaryDir tmp2;
  CHECK(!runItem(q, false, {data + "/rzadki_3_GB.img"}, tmp2.path(), &error, 500) && error == "canceled",
        "transfer przerwany (" + error + ")");
  // Pobieranie da się wznowić we wszystkich protokołach poza SCP – wtedy zostaje tylko .filepart
  {
    const QStringList left = QDir(tmp2.path()).entryList(QDir::Files);
    const bool resumable = s.Protocol != fsSCPonly;
    CHECK(resumable ? left == QStringList{"rzadki_3_GB.img.filepart"} : left.isEmpty(),
          resumable ? "po przerwaniu zostaje .filepart do wznowienia" : "po przerwaniu nie zostaje plik (SCP bez wznawiania)");
  }

  std::printf("4b. Wznowienie przerwanego pobierania\n");
  if (s.Protocol != fsSCPonly)
  {
    QTemporaryDir tmp4;
    auto add = [&](int cancelMs) {
      QEventLoop l;
      QString e;
      bool c = false;
      // Pierwszy raz z limitem prędkości, żeby szybki protokół (FTP bez TLS) nie skończył przed przerwaniem
      CopyParam p;
      if (cancelMs >= 0)
        p.CPSLimit = 20 * 1024 * 1024;
      const int id = q.add(false, {data + "/100_MB.bin"}, tmp4.path(), false, true, &p);   // bez pytań: wznów
      QObject::connect(&q, &TransferQueue::itemFinished, &l, [&](int i, bool, const QString &, const QString & err, bool cn, bool) {
        if (i == id) { e = err; c = cn; l.quit(); } });
      if (cancelMs >= 0)
        QObject::connect(&q, &TransferQueue::itemProgress, &l, [&](int i) {
          if (const QueueItem * it = q.item(i); i == id && it && it->Progress.FileDone > 20 * 1024 * 1024) q.cancel(id); });
      l.exec();
      return c ? QString("canceled") : e;
    };
    CHECK(add(0) == "canceled", "pobieranie przerwane po ok. 20 MB");
    const qint64 partial = QFileInfo(tmp4.path() + "/100_MB.bin.filepart").size();
    CHECK(partial > 0 && partial < 100LL * 1024 * 1024, QString("częściowy plik: %1 MB").arg(partial / 1048576));
    CHECK(add(-1).isEmpty(), "wznowienie bez błędów");
    const auto remote100 = remoteTree(sshHost, s.PublicKeyFile, srv(data));
    CHECK(sha(tmp4.path() + "/100_MB.bin") == remote100.value("100_MB.bin") && !QFile::exists(tmp4.path() + "/100_MB.bin.filepart"),
          "suma SHA-256 wznowionego pliku zgodna z serwerem");
  }
  // Wysyłanie wznawiają SFTP i FTP (WebDAV i S3 – PUT całego pliku, SCP – wcale)
  if (s.Protocol == fsSFTP || s.Protocol == fsSFTPonly || s.Protocol == fsFTP)
  {
    std::printf("4c. Wznowienie przerwanego wysyłania\n");
    const QString R = remoteUpload + "/resume";
    QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                              QString("rm -rf '%1'; mkdir -p '%1'").arg(srv(R))});
    settle();
    const QString local = tmp.path() + "/100_MB.bin";
    auto add = [&](bool cancel) {
      QEventLoop l;
      QString e;
      bool c = false;
      CopyParam p;
      if (cancel)
        p.CPSLimit = 20 * 1024 * 1024;
      const int id = q.add(true, {local}, R, false, true, &p);
      QObject::connect(&q, &TransferQueue::itemFinished, &l, [&](int i, bool, const QString &, const QString & err, bool cn, bool) {
        if (i == id) { e = err; c = cn; l.quit(); } });
      if (cancel)
        QObject::connect(&q, &TransferQueue::itemProgress, &l, [&](int i) {
          if (const QueueItem * it = q.item(i); i == id && it && it->Progress.FileDone > 30 * 1024 * 1024) q.cancel(id); });
      l.exec();
      return c ? QString("canceled") : e;
    };
    CHECK(add(true) == "canceled", "wysyłanie przerwane po ok. 30 MB");
    settle();
    QProcess pr;
    pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, QString("stat -c %s '%1/100_MB.bin.filepart'").arg(srv(R))});
    pr.waitForFinished(30000);
    const qint64 part = QString::fromUtf8(pr.readAllStandardOutput()).trimmed().toLongLong();
    CHECK(part > 0 && part < 100LL * 1024 * 1024, QString("częściowy plik na serwerze: %1 MB").arg(part / 1048576));
    CHECK(add(false).isEmpty(), "wznowienie wysyłania bez błędów");
    CHECK(remoteTree(sshHost, s.PublicKeyFile, srv(R)).value("100_MB.bin") == sha(local), "suma SHA-256 po wznowieniu wysyłania");
  }

  std::printf("5. Katalog bez dostępu (oczekiwany błąd)\n");
  // askError pokazałby okno – w teście pomijamy go przez brak rodzica i automatyczne zamknięcie
  QTimer::singleShot(1500, [] {
    for (QWidget * w : QApplication::topLevelWidgets())
      if (w->isVisible() && isMessageBox(w))
      {
        std::printf("  okno błędu: %s\n", qPrintable(messageText(w).section('\n', 0, 0)));
        // przycisk "Skip"
        for (QObject * b : w->findChildren<QObject *>())
          if (b->inherits("QPushButton") && b->property("text").toString().remove('&') == "Skip")
            QMetaObject::invokeMethod(b, "click");
      }
  });
  QTemporaryDir tmp3;
  // rclone (WebDAV/S3) pokazuje katalog bez dostępu jako pusty – tam sprawdzamy nieistniejący katalog
  const bool r = runItem(q, false, {data + (hasModes ? "/brak_dostepu" : "/nie_istnieje")}, tmp3.path(), &error);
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
      const int id = q.add(upload, {src}, dst, true, false, nullptr, true);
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
                     QString("test -e '%1/przenies' && echo jest || echo brak").arg(srv(remoteUpload))});
    pr.waitForFinished(30000);
    CHECK(QString::fromUtf8(pr.readAllStandardOutput()).trimmed() == "brak", "zdalny katalog źródłowy usunięty");
  }

  std::printf("6. Operacje na plikach (SFTP)\n");
  {
    RemoteFileSystem fs(nullptr);
    QEventLoop loop;
    QObject::connect(&fs, &RemoteFileSystem::opened, &loop, &QEventLoop::quit);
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
      settle();
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    const QString base = remoteUpload + "/ops";
    CHECK(wait(fs.createDirectory(base, -1)).isEmpty(), "Create folder");
    CHECK(wait(fs.createDirectory(base + "/Nowy katalog ąę", 0750)).isEmpty(), "Create folder z uprawnieniami 0750");
    if (hasModes)
      CHECK(remote(QString("stat -c %a '%1/Nowy katalog ąę'").arg(srv(base))) == "750", "uprawnienia 750 na serwerze");
    CHECK(!wait(fs.createDirectory(base + "/Nowy katalog ąę", -1)).isEmpty(), "błąd przy istniejącym katalogu");
    remote(QString("printf abc > '%1/plik.txt'; mkdir -p '%1/drzewo/a/b'; touch '%1/drzewo/a/b/x'").arg(srv(base)));
    CHECK(wait(fs.rename(base + "/plik.txt", base + "/zmieniony ż.txt")).isEmpty(), "Rename");
    CHECK(remote(QString("cat '%1/zmieniony ż.txt'").arg(srv(base))) == "abc", "plik po zmianie nazwy");
    CHECK(!wait(fs.rename(base + "/zmieniony ż.txt", base + "/drzewo")).isEmpty(), "Rename na istniejącą nazwę = błąd");
    if (hasModes)
    {
    CHECK(wait(fs.changeMode({base + "/drzewo"}, 0600, 0077, true, false)).isEmpty(), "chmod rekurencyjny");
    CHECK(remote(QString("stat -c %a '%1/drzewo' '%1/drzewo/a/b/x'").arg(srv(base))).split('\n').join(' ') == "700 600",
          "chmod: katalog 700, plik 600 (bity x pliku bez zmian)");
    }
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
    // Dowiązania (Symlink.dfm): symboliczne na SFTP/SCP, twarde przez hardlink@openssh.com / ln
    if (s.Protocol == fsSFTP || s.Protocol == fsSFTPonly || s.Protocol == fsSCPonly)
    {
      CHECK(wait(fs.createLink(base + "/dowiązanie", "zmieniony ż.txt", false)).isEmpty() &&
              remote(QString("readlink '%1/dowiązanie'").arg(srv(base))) == "zmieniony ż.txt",
            "dowiązanie symboliczne");
      CHECK(wait(fs.createLink(base + "/twarde", base + "/zmieniony ż.txt", true)).isEmpty() &&
              remote(QString("stat -c %h '%1/twarde'").arg(srv(base))) == "2",
            "dowiązanie twarde");
      CHECK(!wait(fs.createLink(base + "/dowiązanie", "inny", false)).isEmpty(), "dowiązanie na istniejącą nazwę = błąd");
    }
    // Duplikowanie i przenoszenie na serwerze (Shift+F5/F6): cp, WebDAV COPY, kopia obiektów S3
    if (s.Protocol != fsFTP)
    {
      config().ConfirmOverwriting = false;
      CHECK(wait(fs.remoteTransfer({base + "/zmieniony ż.txt"}, base, "kopia.txt", false)).isEmpty() &&
              remote(QString("cat '%1/kopia.txt'").arg(srv(base))) == "abc",
            "duplikowanie pliku z nową nazwą");
      CHECK(wait(fs.createDirectory(base + "/cel", -1)).isEmpty() &&
              wait(fs.remoteTransfer({base + "/drzewo"}, base + "/cel", "*.*", false)).isEmpty() &&
              remote(QString("test -f '%1/cel/drzewo/a/b/x' && echo tak").arg(srv(base))) == "tak",
            "duplikowanie katalogu z zawartością");
      remote(QString("printf xyz > '%1/cel/kopia.txt'").arg(srv(base)));
      CHECK(wait(fs.remoteTransfer({base + "/kopia.txt"}, base + "/cel", "*.*", false)).isEmpty() &&
              remote(QString("cat '%1/cel/kopia.txt'").arg(srv(base))) == "abc",
            "duplikowanie z nadpisaniem istniejącego pliku");
      CHECK(wait(fs.remoteTransfer({base + "/kopia.txt"}, base + "/cel", "przeniesiony.txt", true)).isEmpty() &&
              remote(QString("test ! -e '%1/kopia.txt' && cat '%1/cel/przeniesiony.txt'").arg(srv(base))) == "abc",
            "przenoszenie z nową nazwą");
      config().ConfirmOverwriting = true;
    }
    CHECK(wait(fs.rename(base + "/drzewo", base + "/drzewo ą")).isEmpty() &&
            remote(QString("test -f '%1/drzewo ą/a/b/x' && test ! -e '%1/drzewo' && echo tak").arg(srv(base))) == "tak",
          "Rename katalogu z zawartością");
    CHECK(wait(fs.remove({base})).isEmpty(), "Delete rekurencyjny");
    CHECK(remote(QString("test -e '%1' && echo jest || echo brak").arg(srv(base))) == "brak", "katalog usunięty z serwera");
  }

  std::printf("7. Synchronizacja (algorytm z TTerminal::SynchronizeCollect)\n");
  {
    RemoteFileSystem fs(nullptr);
    QEventLoop loop;
    QObject::connect(&fs, &RemoteFileSystem::opened, &loop, &QEventLoop::quit);
    fs.open(s);
    loop.exec();
    auto remote = [&](const QString & cmd) {
      QProcess pr;
      pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, cmd});
      pr.waitForFinished(30000);
      settle();
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    QTemporaryDir ld;
    const QString L = ld.path(), R = remoteUpload + "/sync";
    auto lwrite = [&](const QString & rel, const QByteArray & data, const QString & when) {
      QDir().mkpath(QFileInfo(L + "/" + rel).path());
      QFile f(L + "/" + rel);
      if (f.open(QIODevice::WriteOnly)) { f.write(data); f.close(); }
      QFile t(L + "/" + rel);
      if (t.open(QIODevice::ReadWrite))
        t.setFileTime(QDateTime::fromString(when, Qt::ISODate), QFileDevice::FileModificationTime);
    };
    lwrite("same.txt", "same", "2024-01-01T10:00:00");
    lwrite("newer_local.txt", "local v2", "2024-03-01T10:00:00");
    lwrite("newer_remote.txt", "local v1", "2024-01-01T10:00:00");
    lwrite("only_local.txt", "L", "2024-01-01T10:00:00");
    lwrite("size_diff.txt", "longer content", "2024-01-01T10:00:00");
    lwrite("sum_diff.txt", "abcd", "2024-01-01T10:00:00");
    lwrite("sub/x.txt", "x", "2024-01-01T10:00:00");
    lwrite("nowy katalog ą/plik.txt", "nowy", "2024-01-01T10:00:00");
    remote(QString("rm -rf '%1'; mkdir -p '%1/sub'; cd '%1' && printf same > same.txt && printf 'remote v1' > newer_local.txt "
                   "&& printf 'remote v2' > newer_remote.txt && printf R > only_remote.txt && printf short > size_diff.txt "
                   "&& printf wxyz > sum_diff.txt && touch -d '2024-01-01 10:00:00' same.txt size_diff.txt sum_diff.txt && touch -d '2024-02-01 10:00:00' newer_local.txt "
                   "&& touch -d '2024-03-01 10:00:00' newer_remote.txt && touch -d '2024-01-01' only_remote.txt").arg(srv(R)));
    auto collect = [&](SyncParams p) {
      QVector<SyncItem> items;
      QEventLoop l;
      const int id = fs.synchronizeCollect(p, L, R);
      QObject::connect(&fs, &RemoteFileSystem::syncCollected, &l,
                       [&](int i, const QVector<SyncItem> & it, const QString & e, bool) {
        if (i != id) return;
        if (!e.isEmpty()) std::printf("    błąd: %s\n", qPrintable(e));
        items = it; l.quit(); });
      l.exec();
      QMap<QString, QString> m;   // nazwa -> akcja[+ jeśli zaznaczona]
      for (const SyncItem & it : items)
        m[QDir(L).relativeFilePath(it.localPath())] = QString::number(it.Act) + (it.Checked ? "+" : "");
      return std::make_pair(items, m);
    };
    // Akcje: 1 UploadNew, 2 DownloadNew, 3 UploadUpdate, 4 DownloadUpdate, 5 DeleteRemote, 6 DeleteLocal
    SyncParams p;   // Remote, Synchronize files, po czasie
    auto [items, m] = collect(p);
    CHECK(m.value("newer_local.txt") == "3+" && m.value("only_local.txt") == "1+" && m.value("sub/x.txt") == "1+" &&
            m.value("nowy katalog ą") == "1+" && m.value("only_remote.txt") == "5" && !m.contains("same.txt") &&
            !m.contains("newer_remote.txt") && !m.contains("size_diff.txt"),
          "tryb Remote: wysyłka nowszych i nowych, usunięcie zdalnych tylko z 'Delete files'");
    p.BySize = true;
    CHECK(collect(p).second.value("size_diff.txt") == "3+", "kryterium rozmiaru: ten sam czas, inny rozmiar");
    if (s.Protocol == fsSFTP || s.Protocol == fsSFTPonly || s.Protocol == fsSCPonly)
    {
      SyncParams pc;
      pc.ByChecksum = true;
      const auto mc = collect(pc).second;
      CHECK(mc.value("sum_diff.txt") == "3+" && !mc.contains("same.txt"),
            "kryterium sumy kontrolnej: ten sam czas i rozmiar, inna treść");
    }
    p.BySize = false;
    p.Mirror = true;
    CHECK(collect(p).second.value("newer_remote.txt") == "3+", "Mirror: starszy lokalny zastępuje nowszy zdalny");
    p.Mirror = false;
    p.Mode = SyncParams::Both;
    {
      auto mb = collect(p).second;
      CHECK(mb.value("newer_remote.txt") == "4+" && mb.value("newer_local.txt") == "3+" && mb.value("only_remote.txt") == "2+",
            "tryb Both: każdy nowszy w swoją stronę, nowe pobierane i wysyłane");
    }
    p.Mode = SyncParams::Local;
    {
      auto ml = collect(p).second;
      CHECK(ml.value("newer_remote.txt") == "4+" && ml.value("only_local.txt") == "6" && ml.value("only_remote.txt") == "2+",
            "tryb Local: pobieranie, usuwanie lokalnych tylko z 'Delete files'");
    }
    // Wykonanie: Remote + Delete files -> serwer ma być kopią lokalnego katalogu (bez nowszych zdalnych)
    p = SyncParams();
    p.Delete = true;
    auto [all, mm] = collect(p);
    QEventLoop l2;
    bool ok = false;
    const int qid = q.addSynchronization(all, false, L, R);
    QObject::connect(&q, &TransferQueue::itemFinished, &l2, [&](int i, bool, const QString &, const QString & e, bool c, bool) {
      if (i == qid) { ok = e.isEmpty() && !c; if (!e.isEmpty()) std::printf("    %s\n", qPrintable(e)); l2.quit(); } });
    l2.exec();
    CHECK(ok, "wykonanie listy kontrolnej");
    const QString after = remote(QString("cd '%1' && find . -type f | sort | tr '\\n' ' '; echo; cat newer_local.txt").arg(srv(R)));
    CHECK(after.contains("./nowy katalog ą/plik.txt") && after.contains("./sub/x.txt") && !after.contains("only_remote") &&
            after.contains("./newer_remote.txt") && after.endsWith("local v2"),
          "po synchronizacji: nowe wysłane, zbędny zdalny usunięty, nowszy zdalny zostawiony");
    if (s.Protocol == fsWebDAV)
      std::printf("  (WebDAV: czas wysłanego pliku zależy od obsługi X-OC-Mtime przez serwer – pominięte)\n");
    else
    CHECK(remote(QString("stat -c %Y '%1/newer_local.txt'").arg(srv(R))) == QString::number(
            QDateTime::fromString("2024-03-01T10:00:00", Qt::ISODate).toSecsSinceEpoch()),
          "zachowany czas modyfikacji wysłanego pliku");
    CHECK(collect(SyncParams()).first.size() == 0 || [&] {
            for (const SyncItem & it : collect(SyncParams()).first) if (it.Checked) return false; return true; }(),
          "ponowne porównanie: brak zmian do wykonania");
    // Synchronize timestamps (Local): czas lokalnego pliku = czas zdalnego, bez przesyłania treści
    SyncParams ts;
    ts.Mode = SyncParams::Local;
    ts.Timestamp = true;
    auto [tsi, tsm] = collect(ts);
    QEventLoop l3;
    const int tid = q.addSynchronization(tsi, true, L, R);
    QObject::connect(&q, &TransferQueue::itemFinished, &l3, [&](int i) { if (i == tid) l3.quit(); });
    l3.exec();
    CHECK(QFileInfo(L + "/newer_remote.txt").lastModified().toSecsSinceEpoch() ==
            QDateTime::fromString("2024-03-01T10:00:00", Qt::ISODate).toSecsSinceEpoch(),
          "Synchronize timestamps: czas skopiowany");
    QFile lr(L + "/newer_remote.txt");
    CHECK(lr.open(QIODevice::ReadOnly) && lr.readAll() == "local v1", "Synchronize timestamps: treść bez zmian");
  }

  std::printf("8. Ustawienia transferu (TCopyParamType)\n");
  {
    auto remote = [&](const QString & cmd) {
      QProcess pr;
      pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, cmd});
      pr.waitForFinished(60000);
      settle();
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    auto run = [&](bool upload, const QStringList & src, const QString & dst, const CopyParam & p, bool move = false,
                   qint64 * ms = nullptr) {
      QEventLoop l;
      QString err;
      QElapsedTimer t;
      t.start();
      const int id = q.add(upload, src, dst, move, false, &p, true);
      QObject::connect(&q, &TransferQueue::itemFinished, &l, [&](int i, bool, const QString &, const QString & e, bool, bool) {
        if (i == id) { err = e; l.quit(); } });
      l.exec();
      if (ms) *ms = t.elapsed();
      if (!err.isEmpty()) std::printf("    %s\n", qPrintable(err.section('\n', 0, 0)));
      return err.isEmpty();
    };
    auto lwrite = [](const QString & f, const QByteArray & d) {
      QDir().mkpath(QFileInfo(f).path());
      QFile x(f);
      if (x.open(QIODevice::WriteOnly)) x.write(d);
    };
    const QString R = remoteUpload + "/cp";
    remote(QString("rm -rf '%1'; mkdir -p '%1'").arg(srv(R)));
    QTemporaryDir ld;
    const QString L = ld.path() + "/src";
    lwrite(L + "/a.txt", "linia1\nlinia2\n");
    lwrite(L + "/b.log", "log");
    lwrite(L + "/.ukryty", "h");
    lwrite(L + "/pusty_po_masce/c.log", "x");
    lwrite(L + "/sub/d.txt", "d");
    lwrite(L + "/zz.txt", "pomijany");

    CopyParam mask;
    mask.IncludeFileMask = "*.txt | zz*";
    mask.ExcludeHiddenFiles = true;
    mask.ExcludeEmptyDirectories = true;
    mask.NameCase = ncUpperCase;
    CHECK(run(true, {L}, R, mask), "wysyłanie z maską");
    CHECK(remote(QString("cd '%1' && find . | sort | tr '\\n' ' '").arg(srv(R))) == ". ./SRC ./SRC/A.TXT ./SRC/SUB ./SRC/SUB/D.TXT",
          "maska *.txt | zz*, bez ukrytych i pustych katalogów, wielkie litery: " +
            remote(QString("cd '%1' && find . | sort | tr '\\n' ' '").arg(srv(R))));

    if (hasModes)
    {
      CopyParam rights;
      rights.PreserveRights = true;
      rights.Rights = 0600;
      rights.PreserveTime = false;
      CHECK(run(true, {L + "/sub"}, R, rights), "wysyłanie z uprawnieniami 600");
      CHECK(remote(QString("stat -c %a '%1/sub' '%1/sub/d.txt'").arg(srv(R))).split('\n').join(' ') == "700 600",
            "uprawnienia: katalog 700 (X do R), plik 600");
      const qint64 age = QDateTime::currentSecsSinceEpoch() - remote(QString("stat -c %Y '%1/sub/d.txt'").arg(srv(R))).toLongLong();
      CHECK(age >= 0 && age < 120, "bez zachowania czasu: czas wysłania");
    }

    // Tryb tekstowy na serwer z końcami CR/LF (EOLType=1) i z powrotem; BOM usuwany
    {
      SessionData crlf = s;
      crlf.setOptionInt("EOLType", 1, 0);
      TransferQueue tq(nullptr, crlf);
      CopyParam text;
      text.Mode = tmAscii;
      text.RemoveBOM = true;
      lwrite(L + "/bom.txt", "\xEF\xBB\xBFzazolc\nkoniec\n");
      QEventLoop l;
      const int id = tq.add(true, {L + "/bom.txt"}, R, false, true, &text);
      QObject::connect(&tq, &TransferQueue::itemFinished, &l, [&](int i) { if (i == id) l.quit(); });
      l.exec();
      CHECK(remote(QString("od -An -c '%1/bom.txt' | tr -s ' ' | tr -d '\\n'").arg(srv(R))).trimmed() ==
              "z a z o l c \\r \\n k o n i e c \\r \\n", "tekst: LF -> CR/LF, bez BOM");
      QTemporaryDir back;
      QEventLoop l2;
      const int id2 = tq.add(false, {R + "/bom.txt"}, back.path(), false, true, &text);
      QObject::connect(&tq, &TransferQueue::itemFinished, &l2, [&](int i) { if (i == id2) l2.quit(); });
      l2.exec();
      QFile f(back.path() + "/bom.txt");
      CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == "zazolc\nkoniec\n", "tekst: CR/LF -> LF przy pobieraniu");
    }

    // Tylko nowsze: zdalny nowszy zostaje, a przy przenoszeniu oryginał nie jest usuwany
    {
      remote(QString("printf zdalny > '%1/n.txt'; touch -d '2030-01-01' '%1/n.txt'").arg(srv(R)));
      lwrite(L + "/n.txt", "lokalny");
      CopyParam newer;
      newer.NewerOnly = true;
      CHECK(run(true, {L + "/n.txt"}, R, newer, true), "tylko nowsze (przenoszenie)");
      CHECK(remote(QString("cat '%1/n.txt'").arg(srv(R))) == "zdalny" && QFile::exists(L + "/n.txt"),
            "nowszy zdalny nienadpisany, oryginał zostaje");
      remote(QString("touch -d '2001-01-01' '%1/n.txt'").arg(srv(R)));
      CHECK(run(true, {L + "/n.txt"}, R, newer) && remote(QString("cat '%1/n.txt'").arg(srv(R))) == "lokalny",
            "starszy zdalny nadpisany bez pytania");
    }

    // Limit prędkości: 512 KB przy 128 KB/s to ok. 4 s
    {
      lwrite(L + "/limit.bin", QByteArray(512 * 1024, 'x'));
      CopyParam slow;
      slow.CPSLimit = 128 * 1024;
      qint64 ms = 0;
      CHECK(run(true, {L + "/limit.bin"}, R, slow, false, &ms) && ms >= 3500 && ms < 15000,
            QString("limit 128 KB/s: 512 KB w %1 ms").arg(ms));
    }
  }

  std::printf("10. Kolejka: równoległe transfery i zakończone elementy\n");
  {
    QTemporaryDir ld;
    for (int k = 0; k < 3; ++k)
    {
      QFile f(ld.path() + QString("/rownolegle_%1.bin").arg(k));
      if (f.open(QIODevice::WriteOnly)) f.write(QByteArray(1024 * 1024, char('a' + k)));
    }
    config().QueueTransfersLimit = 2;
    config().QueueKeepDoneItems = true;
    config().QueueKeepDoneItemsFor = 60;
    TransferQueue pq(nullptr, s);
    CopyParam slow;
    slow.CPSLimit = 400 * 1024;   // ok. 2,5 s na plik
    QList<int> ids;
    for (int k = 0; k < 3; ++k)
      ids << pq.add(true, {ld.path() + QString("/rownolegle_%1.bin").arg(k)}, remoteUpload, false, true, &slow);
    int maxRunning = 0, finished = 0;
    QEventLoop l;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &l, [&] {
      int running = 0;
      for (const QueueItem & i : pq.items())
        if (i.St == QueueItem::Running) ++running;
      maxRunning = qMax(maxRunning, running);
    });
    QObject::connect(&pq, &TransferQueue::itemFinished, &l, [&](int, bool, const QString &, const QString & e, bool, bool) {
      if (!e.isEmpty()) std::printf("    %s\n", qPrintable(e));
      if (++finished == 3) l.quit();
    });
    poll.start(100);
    QTimer::singleShot(60000, &l, &QEventLoop::quit);
    QElapsedTimer t;
    t.start();
    l.exec();
    int done = 0;
    for (const QueueItem & i : pq.items())
      if (i.St == QueueItem::Done) ++done;
    CHECK(finished == 3 && maxRunning == 2, QString("najwyżej 2 transfery naraz (było %1), wszystkie zakończone w %2 ms")
                                              .arg(maxRunning).arg(t.elapsed()));
    CHECK(done == 3, QString("zakończone elementy zostają na liście (%1)").arg(done));
    pq.cancel(ids.first());
    CHECK(pq.items().size() == 2, "usunięcie zakończonego elementu z listy");

    // Operacje panelu kolejki: wyłączone przetwarzanie, przesuwanie, "wykonaj teraz", wstrzymanie
    auto waitUntil = [](const std::function<bool()> & pred, int ms) {
      QElapsedTimer w;
      w.start();
      while (!pred() && w.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
      return pred();
    };
    config().QueueTransfersLimit = 1;
    TransferQueue oq(nullptr, s);
    oq.setEnabled(false);
    QList<int> o;
    for (int k = 0; k < 3; ++k)
      o << oq.add(true, {ld.path() + QString("/rownolegle_%1.bin").arg(k)}, remoteUpload, false, true, &slow);
    auto state = [&](int id) { const QueueItem * i = oq.item(id); return i ? int(i->St) : -1; };
    waitUntil([] { return false; }, 1000);
    CHECK(state(o[0]) == QueueItem::Pending && state(o[1]) == QueueItem::Pending && state(o[2]) == QueueItem::Pending,
          "wyłączona kolejka nie startuje elementów");
    CHECK(oq.move(o[2], -1) && oq.items()[1].Id == o[2] && !oq.move(o[0], -1), "przesunięcie oczekującego w górę");
    oq.execute(o[1]);
    CHECK(waitUntil([&] { return state(o[1]) == QueueItem::Running; }, 15000) && state(o[0]) == QueueItem::Pending,
          "\"wykonaj teraz\" mimo wyłączonej kolejki");
    waitUntil([&] { return oq.item(o[1]) && oq.item(o[1])->Progress.Done > 100 * 1024; }, 10000);
    oq.setPaused(o[1], true);
    waitUntil([] { return false; }, 500);
    const qint64 before = oq.item(o[1]) ? oq.item(o[1])->Progress.Done : -1;
    waitUntil([] { return false; }, 1500);
    const qint64 after = oq.item(o[1]) ? oq.item(o[1])->Progress.Done : -2;
    CHECK(oq.item(o[1]) && oq.item(o[1])->Paused && after - before < 64 * 1024,
          QString("wstrzymany transfer stoi (%1 → %2 B)").arg(before).arg(after));
    oq.setPaused(o[1], false);
    oq.setSpeed(o[1], 0);   // bez limitu – reszta pliku od razu
    CHECK(waitUntil([&] { return state(o[1]) == QueueItem::Done; }, 15000), "wznowiony transfer kończy się");
    oq.setEnabled(true);
    CHECK(waitUntil([&] { return state(o[0]) == QueueItem::Done && state(o[2]) == QueueItem::Done; }, 30000),
          "po włączeniu kolejki pozostałe elementy przesłane");
    oq.deleteAllDone();
    CHECK(oq.items().isEmpty(), "usunięcie wszystkich zakończonych");
    config().QueueTransfersLimit = 2;
    config().QueueKeepDoneItemsFor = 15;
  }

  std::printf("11. Automatyczne ponowne połączenie w trakcie przesyłania\n");
  if (s.Protocol == fsSFTP || s.Protocol == fsSFTPonly || s.Protocol == fsSCPonly)
  {
    QTemporaryDir ld;
    const QByteArray data(3 * 1024 * 1024, 'r');
    {
      QFile f(ld.path() + "/wznowienie.bin");
      if (f.open(QIODevice::WriteOnly)) f.write(data);
    }
    config().SessionReopenAuto = 2000;
    config().SessionReopenTimeout = 30000;
    RemoteFileSystem fs(nullptr);
    QEventLoop open;
    QObject::connect(&fs, &RemoteFileSystem::opened, &open, &QEventLoop::quit);
    fs.open(s);
    open.exec();
    CopyParam slow;
    slow.CPSLimit = 300 * 1024;   // ok. 10 s
    QEventLoop l;
    QString error;
    bool canceled = false;
    int reconnects = 0;
    QObject::connect(&fs, &RemoteFileSystem::progress, &l, [&](const QString &) { ++reconnects; });
    const int id = fs.transfer(true, {ld.path() + "/wznowienie.bin"}, remoteUpload, false, true, slow);
    QObject::connect(&fs, &RemoteFileSystem::transferFinished, &l, [&](int i, const QString & e, bool c) {
      if (i == id) { error = e; canceled = c; l.quit(); } });
    // Po 3 s zerwanie wszystkich połączeń SSH użytkownika testowego na serwerze
    QTimer::singleShot(3000, [&] {
      QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost.section('@', 0, 0).isEmpty() ? sshHost : sshHost,
                                "pkill -KILL -u " + s.UserName + " -f 'sshd(-session)?: " + s.UserName + "' || true"});
    });
    QTimer::singleShot(90000, &l, &QEventLoop::quit);
    l.exec();
    if (!error.isEmpty()) std::printf("    %s\n", qPrintable(error.section('\n', 0, 0)));
    const QString sum = QString::fromUtf8(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    QProcess pr;
    pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, "sha256sum " + srv(remoteUpload) + "/wznowienie.bin"});
    pr.waitForFinished(30000);
    CHECK(error.isEmpty() && !canceled && reconnects > 0 && QString::fromUtf8(pr.readAllStandardOutput()).startsWith(sum),
          QString("transfer dokończony po zerwaniu połączenia (SessionReopenAuto, prób: %1)").arg(reconnects));
    config().SessionReopenAuto = 5000;
    config().SessionReopenTimeout = 0;
  }
  else
    std::printf("  (tylko SSH – pominięte)\n");

  std::printf("9. Polecenia (konsola i polecenia własne)\n");
  {
    RemoteFileSystem fs(nullptr);
    QEventLoop loop;
    QObject::connect(&fs, &RemoteFileSystem::opened, &loop, &QEventLoop::quit);
    fs.open(s);
    loop.exec();
    auto remote = [&](const QString & cmd) {
      QProcess pr;
      pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, cmd});
      pr.waitForFinished(60000);
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    // Wykonanie zadania; zwraca wyjście, dir = katalog po poleceniu
    auto exec = [&](RemoteCommandJob job, QString * dir = nullptr, QString * error = nullptr) {
      QString out, err, newDir;
      QEventLoop l;
      const int id = fs.runCommand(job);
      QObject::connect(&fs, &RemoteFileSystem::commandOutput, &l, [&](int i, const QString &, const QString & o) {
        if (i == id) out += o; });
      QObject::connect(&fs, &RemoteFileSystem::commandFinished, &l, [&](int i, const QString & d, const QString & e) {
        if (i == id) { newDir = d; err = e; l.quit(); } });
      l.exec();
      if (dir) *dir = newDir;
      if (error) *error = err;
      else if (!err.isEmpty()) std::printf("    %s\n", qPrintable(err));
      return out;
    };
    const QString R = remoteUpload + "/cmd";
    const CustomCommandData data = CustomCommandData::fromSession(s);
    if (!fs.canExecute())
    {
      QString err;
      RemoteCommandJob job;
      job.Directory = remoteUpload;
      job.Command = "ls";
      exec(job, nullptr, &err);
      CHECK(!err.isEmpty(), "protokół bez poleceń: Otwórz terminal niedostępne, polecenie odrzucone");
    }
    else if (s.Protocol == fsFTP)
    {
      RemoteCommandJob job;
      job.Directory = remoteUpload;
      job.Command = "SYST";
      const QString out = exec(job);
      CHECK(out.startsWith("215"), "FTP: polecenie surowe SYST -> " + out.section('\n', 0, 0));
      job.Command = "HELP";
      const QString help = exec(job);
      CHECK(help.count('\n') >= 1 && help.startsWith("214"), "FTP: odpowiedź wielowierszowa (HELP)");
    }
    else
    {
      remote(QString("rm -rf '%1'; mkdir -p '%1/sub/głęboki' && cd '%1' && echo 1 > a.txt && echo 22 > 'b c.txt' && "
                     "echo x > sub/x.txt && echo y > 'sub/głęboki/y \"\\$z.txt'").arg(srv(R)));
      // Konsola: wynik, stderr razem z wyjściem, "cd" zmienia katalog
      RemoteCommandJob job;
      job.Directory = R;
      job.Command = "echo konsola; ls nie_ma_takiego 2>/dev/null || echo błąd >&2; cd sub";
      QString dir;
      const QString out = exec(job, &dir);
      CHECK(out.contains("konsola") && out.contains("błąd") && dir == R + "/sub",
            QString("konsola: wyjście i katalog po cd (%1)").arg(dir));
      // "!" dla każdego pliku (nazwa ze spacją w cudzysłowie)
      job = RemoteCommandJob();
      job.Directory = R;
      job.Data = data;
      job.FileCommand = true;
      job.Command = "cp \"!\" \"!.kopia\"";
      job.Files = {"a.txt", "b c.txt"};
      job.IsDirectory = {false, false};
      exec(job);
      CHECK(remote(QString("cd '%1' && cat a.txt.kopia 'b c.txt.kopia'").arg(srv(R))) == "1\n22", "polecenie dla każdego pliku");
      // "!&" – jedno wywołanie z listą, katalog pominięty bez ccApplyToDirectories
      job.Command = "wc -c !&";
      job.Files = {"a.txt", "b c.txt", "sub"};
      job.IsDirectory = {false, false, true};
      const QString wc = exec(job);
      CHECK(wc.contains("2 a.txt") && wc.contains("3 b c.txt") && wc.contains("5 ") && !wc.contains("sub"),
            "lista plików !& (bez katalogu): " + wc.simplified());
      // Rekurencja: zawartość katalogu (pełne ścieżki, znaki specjalne) i sam katalog
      job.Command = "printf '%s\\n' \"!\" >> lista.txt";
      job.Files = {"sub"};
      job.IsDirectory = {true};
      job.Params = ccRecursive | ccApplyToDirectories;
      exec(job);
      const QStringList list = remote(QString("cd '%1' && sort lista.txt").arg(srv(R))).split('\n');
      const QString full = R + "/sub";
      CHECK(list.size() == 4 && list.contains("sub") && list.contains(full + "/x.txt") && list.contains(full + "/głęboki") &&
              list.contains(full + "/głęboki/y \"\\$z.txt"),
            "rekurencja z katalogami: " + list.join(" | "));
      // Niedomknięty cudzysłów nie blokuje powłoki
      job = RemoteCommandJob();
      job.Directory = R;
      job.Command = "echo \"niedomknięty";
      QString unterminated;
      exec(job, nullptr, &unterminated);
      job.Command = "echo dalej";
      CHECK(exec(job).trimmed() == "dalej", "błąd składni polecenia nie blokuje powłoki");
      job.Command = "exit 3";
      exec(job, nullptr, &unterminated);
      job.Command = "echo po exit";
      CHECK(exec(job).trimmed() == "po exit", "po \"exit\" nowa powłoka");
      // Wzorce sesji i katalogu
      job = RemoteCommandJob();
      job.Directory = R;
      job.Data = data;
      job.Command = "echo '!/' '!@' '!u' '!#' 'x!!y'";
      CHECK(exec(job).trimmed() == QString("%1/ %2 %3 %4 x!y").arg(R, s.HostName, s.UserName).arg(s.PortNumber),
            "wzorce !/ !@ !U !# !!");
      // Kod wyjścia różny od zera nie jest błędem połączenia
      job.Command = "false";
      QString err;
      exec(job, nullptr, &err);
      CHECK(err.isEmpty(), "polecenie z kodem wyjścia 1 bez błędu");
    }
  }

  if (s.Protocol == fsWebDAV)
  {
    std::printf("13. Blokowanie plików (WebDAV LOCK/UNLOCK)\n");
    RemoteFileSystem fs(nullptr);
    QEventLoop loop;
    QObject::connect(&fs, &RemoteFileSystem::opened, &loop, &QEventLoop::quit);
    fs.open(s);
    loop.exec();
    QCoreApplication::processEvents();
    CHECK(fs.sessionInfo().Locking, "WebDAV: możliwość blokowania");
    auto wait = [&](int id) {
      QString err;
      QEventLoop l;
      QObject::connect(&fs, &FileSystem::operationFinished, &l, [&](int i, const QString & e) {
        if (i == id) { err = e; l.quit(); }
      });
      l.exec();
      return err;
    };
    QTemporaryDir lt;
    const QString local = lt.filePath("zablokowany.txt");
    { QFile f(local); f.open(QIODevice::WriteOnly); f.write("v1\n"); }
    QString error;
    runItem(q, true, {local}, remoteUpload, &error);
    const QString remote = remoteUpload + "/zablokowany.txt";
    CHECK(wait(fs.lockFiles({remote}, true)).isEmpty(), "blokada pliku");
    const QString again = wait(fs.lockFiles({remote}, true));
    CHECK(!again.isEmpty(), "ponowna blokada = błąd (423 Locked)");
    { QFile f(local); f.open(QIODevice::WriteOnly); f.write("v2 po blokadzie\n"); }
    CHECK(runItem(q, true, {local}, remoteUpload, &error), qPrintable("wysłanie do zablokowanego pliku z tokenem (kolejka): " + error));
    CHECK(wait(fs.lockFiles({remote}, false)).isEmpty(), "odblokowanie pliku");
    const QString notLocked = wait(fs.lockFiles({remote}, false));
    CHECK(notLocked.contains("is not locked"), qPrintable("ponowne odblokowanie: " + notLocked.section('\n', 0, 0)));
  }

  if (s.Protocol == fsSFTP || s.Protocol == fsSFTPonly)
  {
    std::printf("12. Instalacja klucza publicznego (TTerminal::UploadPublicKey)\n");
    auto remote = [&](const QString & cmd) {
      QProcess pr;
      pr.start("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost, cmd});
      pr.waitForFinished(30000);
      return QString::fromUtf8(pr.readAllStandardOutput()).trimmed();
    };
    // Linie z plików .ppk (część publiczna jest jawna także w kluczach zaszyfrowanych)
    const QString ppkDir = QDir::home().filePath(".config/linuxscp-test/ppk");
    for (const char * name : {"ed25519_v3.ppk", "ed25519_v3_enc.ppk", "rsa_v2.ppk"})
      if (QFile::exists(ppkDir + "/" + name))
      {
        QString line, comment, error;
        const bool ok = SshConnection::publicKeyLine(ppkDir + "/" + name, line, comment, error);
        const QString alg = line.section(' ', 0, 0);
        const QByteArray blob = QByteArray::fromBase64(line.section(' ', 1, 1).toLatin1());
        CHECK(ok && blob.mid(4, alg.size()) == alg.toLatin1(), QString("linia klucza z %1").arg(name));
      }
    // Nowa para kluczy OpenSSH: linia z .pub i (bez .pub) z klucza prywatnego przez libssh
    QTemporaryDir kd;
    const QString key = kd.filePath("klucz");
    QProcess::execute("ssh-keygen", {"-q", "-t", "ed25519", "-N", "", "-C", "linuxscp-test-key", "-f", key});
    QString line, comment, error;
    CHECK(SshConnection::publicKeyLine(key, line, comment, error) && comment == "linuxscp-test-key" &&
            line.startsWith("ssh-ed25519 AAAA"),
          "linia klucza z pliku .pub obok klucza prywatnego");
    QFile::copy(key, kd.filePath("bez_pub"));
    QString line2, comment2;
    CHECK(SshConnection::publicKeyLine(kd.filePath("bez_pub"), line2, comment2, error) &&
            line2.startsWith("ssh-ed25519 AAAA") && line2.section(' ', 0, 1) == line.section(' ', 0, 1),
          "linia klucza z klucza prywatnego OpenSSH (bez .pub)");
    CHECK(!SshConnection::publicKeyLine(tmp.filePath("brak"), line2, comment2, error) && !error.isEmpty(),
          "brak pliku klucza = błąd");

    // Kopia authorized_keys (jest w nim klucz, którym loguje się test) – na końcu odtworzona
    remote("cp -p ~/.ssh/authorized_keys ~/.ssh/authorized_keys.linuxscp-test");
    const QString blob = line.section(' ', 1, 1);
    {
      RemoteFileSystem fs(nullptr);
      QEventLoop loop;
      QObject::connect(&fs, &RemoteFileSystem::opened, &loop, &QEventLoop::quit);
      fs.open(s);
      loop.exec();
      QStringList messages;
      QObject::connect(&fs, &RemoteFileSystem::progress, [&](const QString & m) { messages << m; });
      auto install = [&](QString & result) {
        QString err;
        QEventLoop l;
        const int id = fs.uploadPublicKey(line, comment);
        QObject::connect(&fs, &RemoteFileSystem::publicKeyInstalled, &l,
                         [&](int i, const QString & r, const QString & e) {
                           if (i == id) { result = r; err = e; l.quit(); }
                         });
        l.exec();
        return err;
      };
      QString result;
      CHECK(install(result).isEmpty() && result.contains(comment), "instalacja klucza");
      CHECK(remote(QString("grep -c '%1' ~/.ssh/authorized_keys").arg(blob)) == "1", "linia dopisana do authorized_keys");
      CHECK(messages.join('\n').contains("does not contain the public key line yet"), "komunikat: brak linii w pliku");
      messages.clear();
      CHECK(install(result).isEmpty(), "ponowna instalacja");
      CHECK(remote(QString("grep -c '%1' ~/.ssh/authorized_keys").arg(blob)) == "1", "bez podwójnej linii");
      CHECK(messages.join('\n').contains("already contains public key line"), "komunikat: linia już jest");
      CHECK(remote("stat -c %a ~/.ssh") == "700", "katalog .ssh z prawami 700");
      CHECK(remote("tail -c 1 ~/.ssh/authorized_keys | od -An -c").trimmed() == "\\n", "plik kończy się nową linią");
    }
    {
      // Logowanie nowym kluczem (bez agenta)
      SessionData k = s;
      k.PublicKeyFile = key;
      k.setOption("TryAgent", "0", "1");
      RemoteFileSystem fs(nullptr);
      QEventLoop loop;
      bool opened = false;
      QObject::connect(&fs, &RemoteFileSystem::opened, &loop, [&] { opened = true; loop.quit(); });
      QObject::connect(&fs, &RemoteFileSystem::openFailed, &loop, &QEventLoop::quit);
      fs.open(k);
      loop.exec();
      CHECK(opened, "logowanie zainstalowanym kluczem");
    }
    remote("cat ~/.ssh/authorized_keys.linuxscp-test > ~/.ssh/authorized_keys && rm -f ~/.ssh/authorized_keys.linuxscp-test");
    CHECK(remote(QString("grep -c '%1' ~/.ssh/authorized_keys").arg(blob)) == "0", "authorized_keys odtworzony");
  }

  QProcess::execute("ssh", {"-i", s.PublicKeyFile, "-o", "BatchMode=yes", sshHost,
                            QString("rm -rf '%1'").arg(srv(remoteUpload))});
  std::printf("\n%s (%d błędów)\n", failures ? "NIEUDANE" : "WSZYSTKO OK", failures);
  return failures ? 1 : 0;
}
