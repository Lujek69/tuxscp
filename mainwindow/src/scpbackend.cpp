// SPDX-License-Identifier: GPL-3.0-or-later
// SCP (odpowiednik TSCPFileSystem): listowanie i operacje przez polecenia powłoki
// (ls, stat, mkdir, rm, mv, chmod, touch), przesyłanie protokołem scp.
// Jak w WinSCP błędem jest niezerowy kod wyjścia, a komunikatem – wyjście polecenia.
#include "backend.h"
#include "filesystem.h"
#include "sshconnection.h"
#include "sessionlog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QSet>
#include <QRegularExpression>
#include <QTimeZone>

#pragma GCC diagnostic ignored "-Wdeprecated-declarations"   // API ssh_scp_* oznaczone w libssh jako przestarzałe

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

quint32 modeFromRights(const QString & r)
{
  // "drwxr-sr-t" -> 02755 | 01000 itd.
  if (r.size() < 10) return 0;
  quint32 m = 0;
  const char rwx[] = "rwxrwxrwx";
  for (int i = 0; i < 9; ++i)
  {
    const QChar c = r[i + 1];
    if (c == rwx[i] || (i % 3 == 2 && (c == 's' || c == 't')))
      m |= 0400u >> i;
  }
  if (r[3] == 's' || r[3] == 'S') m |= 04000;
  if (r[6] == 's' || r[6] == 'S') m |= 02000;
  if (r[9] == 't' || r[9] == 'T') m |= 01000;
  return m;
}

// Kanał protokołu scp: osobny kanał exec ("scp -t"/"scp -f") albo stała powłoka, gdy w ustawieniach
// strony jest polecenie powłoki (np. "sudo su -") – wtedy scp działa z jej uprawnieniami, jak w WinSCP
class ScpChannel
{
public:
  bool active() const { return FCh != nullptr; }
  bool viaShell() const { return FShell; }

  bool start(SshConnection & ssh, const QString & command, bool viaShell, QString & error)
  {
    FShell = viaShell;
    FBuf.clear();
    Log::sent(command);
    if (viaShell)
    {
      // Powłoka (np. dash) czyta polecenia z potoku blokami i połknęłaby dane protokołu wysłane
      // zaraz za poleceniem – dane dopiero po znaczniku wypisanym tuż przed uruchomieniem scp
      FCh = ssh.rawShell();
      if (!FCh || !write("echo TuxSCP-scp-ready; " + command.toUtf8() + "\n"))
      {
        error = ssh.sshError();
        FCh = nullptr;
        return false;
      }
      QByteArray line;
      do
      {
        if (!readLine(line))
        {
          error = ssh.sshError();
          abort(ssh);
          return false;
        }
      } while (line.trimmed() != "TuxSCP-scp-ready");
      return true;
    }
    FCh = ssh_channel_new(ssh.session());
    if (!FCh || ssh_channel_open_session(FCh) != SSH_OK || ssh_channel_request_exec(FCh, command.toUtf8().constData()) != SSH_OK)
    {
      error = ssh.sshError();
      if (FCh) ssh_channel_free(FCh);
      FCh = nullptr;
      return false;
    }
    return true;
  }

  bool write(const char * data, int size)
  {
    while (FCh && size > 0)
    {
      const int n = ssh_channel_write(FCh, data, uint32_t(size));
      if (n <= 0)
        return false;
      data += n;
      size -= n;
    }
    return FCh != nullptr;
  }
  bool write(const QByteArray & d) { return write(d.constData(), int(d.size())); }

  // Najwyżej max bajtów (najpierw z bufora); <= 0 = błąd albo koniec kanału
  int read(char * out, int max)
  {
    if (!FBuf.isEmpty())
    {
      const int n = qMin(max, int(FBuf.size()));
      memcpy(out, FBuf.constData(), size_t(n));
      FBuf.remove(0, n);
      return n;
    }
    if (!FCh)
      return -1;
    for (int waited = 0; waited < 120; ++waited)
    {
      const int n = ssh_channel_read_timeout(FCh, out, uint32_t(max), 0, 500);
      if (n != 0)
        return n;
      if (ssh_channel_is_eof(FCh) || ssh_channel_is_closed(FCh))
        return -1;
    }
    return -1;   // 60 s bez danych
  }

  // Linia protokołu (bez "\n"); czyta po kawałku do bufora – za linią nadawca czeka na odpowiedź
  bool readLine(QByteArray & line)
  {
    for (;;)
    {
      const int eol = int(FBuf.indexOf('\n'));
      if (eol >= 0)
      {
        line = FBuf.left(eol);
        FBuf.remove(0, eol + 1);
        return true;
      }
      char tmp[4096];
      if (!FCh)
        return false;
      int n = 0;
      for (int waited = 0; waited < 120 && n == 0; ++waited)
      {
        n = ssh_channel_read_timeout(FCh, tmp, sizeof tmp, 0, 500);
        if (n == 0 && (ssh_channel_is_eof(FCh) || ssh_channel_is_closed(FCh)))
          return false;
      }
      if (n <= 0)
        return false;
      FBuf.append(tmp, n);
    }
  }

  // Odpowiedź drugiej strony: 0 = OK, 1 = ostrzeżenie, 2 = błąd krytyczny (z komunikatem), -1 = kanał
  int ack(QString & message)
  {
    message.clear();
    char c;
    if (read(&c, 1) != 1)
      return -1;
    if (c == 0)
      return 0;
    QByteArray line;
    if (c != 1 && c != 2)
    {
      readLine(line);
      message = QString::fromUtf8(QByteArray(1, c) + line).trimmed();
      return 2;
    }
    readLine(line);
    message = QString::fromUtf8(line).trimmed();
    Log::received(message);
    return c;
  }

  // Normalne zakończenie: kanał exec zamknięty (scp kończy po EOF), powłoka zostaje
  void close(SshConnection &)
  {
    if (FCh && !FShell)
    {
      ssh_channel_send_eof(FCh);
      ssh_channel_close(FCh);
      ssh_channel_free(FCh);
    }
    FCh = nullptr;
    FBuf.clear();
  }

  // Przerwanie w połowie: kanał exec zamknięty, powłoka zamknięta (następne polecenie otworzy nową)
  void abort(SshConnection & ssh)
  {
    if (FCh && FShell)
      ssh.resetShell();
    else if (FCh)
    {
      ssh_channel_close(FCh);
      ssh_channel_free(FCh);
    }
    FCh = nullptr;
    FBuf.clear();
  }

private:
  ssh_channel FCh = nullptr;
  bool FShell = false;
  QByteArray FBuf;
};

class ScpBackend : public RemoteBackend
{
public:
  ~ScpBackend() override { close(); }

  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    if (!FSsh.open(d, cb, error))
      return false;
    FListingCommand = d.option("ListingCommand", "ls -la").trimmed();
    if (FListingCommand.isEmpty())
      FListingCommand = QStringLiteral("ls -la");
    FIgnoreLsWarnings = d.optionBool("IgnoreLsWarnings", true);
    FLsFullTime = d.optionInt("SCPLsFullTime", 2);          // asOn 0, asOff 1, asAuto 2
    FLookupUserGroups = d.optionInt("LookupUserGroups2", 2);
    FGroupsLookedUp = false;
    FGroups.clear();
    cb.Progress(tr("Starting the session..."));
    // Sprawdzenie powłoki i GNU ls (WinSCP: "Looking up user groups"/"Retrieving current directory")
    QByteArray out, err;
    if (FSsh.shell("echo TuxSCP", &out, &err) != 0 || !out.contains("TuxSCP"))
    {
      error = tr("Cannot initialize SCP protocol. Is the host running a shell?") + "\n\n" + QString::fromUtf8(err);
      close();
      return false;
    }
    cb.Progress(tr("Reading remote directory..."));
    return true;
  }

  void close() override
  {
    FDownload.abort(FSsh);
    FUpload.abort(FSsh);
    FDownloadQueue.clear();
    FSsh.close();
  }
  void endOperation() override
  {
    finishDownload();
    closeUpload();
  }
  bool canExecute() const override { return true; }
  bool checksum(const QString & path, QString & sha256) override
  {
    QByteArray out;
    if (!run("sha256sum -- " + shellQuote(path), &out))
      return false;
    sha256 = QString::fromLatin1(out.left(64)).toLower();
    return sha256.size() == 64;
  }
  int execute(QString & dir, const QString & command, QString & output) override
  {
    FError.clear();
    releaseShell();
    const int status = FSsh.anyCommand(dir, command, output);
    if (status < 0)
      FError = output.isEmpty() ? FSsh.sshError() : output;
    return status;
  }
  void beginOperation() override
  {
    finishDownload();
    closeUpload();
    FPrefetch.clear();
    FNewDirs.clear();
    FCreated.clear();
  }
  int socketDescriptor() const override { return FSsh.session() ? ssh_get_fd(FSsh.session()) : -1; }
  bool isConnected() const override { return FSsh.isConnected(); }
  QString protocolName() const override { return "SCP"; }
  SessionInfo sessionInfo() override
  {
    SessionInfo i = FSsh.info();
    i.ModeChanging = i.AnyCommand = i.ShellAnyCommand = i.SymbolicLink = i.HardLink = i.Checksum = true;
    i.UserGroupListing = i.RemoteCopy = true;
    // TSCPFileSystem: system zdalny z "uname -a" (FSINFO_REMOTE_SYSTEM)
    QByteArray out;
    if (FSsh.shell("uname -a", &out, nullptr) == 0)
      i.RemoteSystem = QString::fromUtf8(out).trimmed();
    return i;
  }
  QString lastError() const override { return FError; }

  QString homeDirectory() override
  {
    QByteArray out;
    if (run("pwd", &out))
      return QString::fromUtf8(out).trimmed();
    return "/";
  }

  bool list(const QString & dir, QVector<RemoteEntry> & out) override
  {
    // GNU ls z czasem w sekundach od epoki (dokładność do sekundy, jak SFTP)
    // Polecenie listy ze strony SCP/Powłoka (domyślnie "ls -la", np. "ls -lan"); "Ignoruj
    // ostrzeżenia LS": niezerowy kod wyjścia nie jest błędem, gdy ls coś wypisał
    // "Używaj ls --full-time" (SCPLsFullTime): GNU ls z czasem w sekundach; Auto – gdy ls go nie zna
    // (busybox, BSD), dalej zwykły format "Mmm dd hh:mm" / "Mmm dd  rrrr" z dokładnością do minuty/dnia
    QByteArray o;
    bool fullTime = FLsFullTime != 1;
    if (fullTime)
    {
      const bool ok = run(QString("LC_ALL=C %1 --time-style=+%s --quoting-style=literal %2").arg(FListingCommand, shellQuote(dir)), &o);
      if (!ok && FLsFullTime == 2 && o.trimmed().isEmpty() && run(QString("LC_ALL=C %1 -d /").arg(FListingCommand)))
      {
        Log::message("Directory listing with --full-time failed, will try without.");
        FLsFullTime = 1;
        fullTime = false;
      }
      else if (!ok && !(FIgnoreLsWarnings && !o.trimmed().isEmpty()))
        return false;
    }
    if (!fullTime && !run(QString("LC_ALL=C %1 %2").arg(FListingCommand, shellQuote(dir)), &o) &&
        !(FIgnoreLsWarnings && !o.trimmed().isEmpty()))
      return false;
    QStringList links;
    static const QRegularExpression re(R"(^([-dlcbps][-rwxsStT]{9})[.+@]?\s+\d+\s+(\S+)\s+(\S+)\s+(\d+)\s+(-?\d+)\s(.*)$)");
    static const QRegularExpression reShort(
      R"(^([-dlcbps][-rwxsStT]{9})[.+@]?\s+\d+\s+(\S+)\s+(\S+)\s+(\d+)\s+([A-Z][a-z]{2})\s+(\d{1,2})\s+(\d{1,2}:\d{2}|\d{4})\s(.*)$)");
    for (const QString & line : QString::fromUtf8(o).split('\n', Qt::SkipEmptyParts))
    {
      const auto m = (fullTime ? re : reShort).match(line);
      if (!m.hasMatch())
        continue;
      RemoteEntry e;
      const QString rights = m.captured(1);
      QString name = m.captured(fullTime ? 6 : 8);
      e.IsDir = rights[0] == 'd';
      e.IsLink = rights[0] == 'l';
      if (e.IsLink)
      {
        const int arrow = name.indexOf(" -> ");
        if (arrow >= 0)
        {
          e.LinkTarget = name.mid(arrow + 4);
          name = name.left(arrow);
        }
      }
      if (name == "." || name == "..")
        continue;
      e.Name = name;
      e.Owner = m.captured(2);
      e.Group = m.captured(3);
      e.Size = m.captured(4).toLongLong();
      if (fullTime)
        e.MTime = m.captured(5).toLongLong();
      else
        shortTime(m.captured(5), m.captured(6).toInt(), m.captured(7), e);
      e.Mode = modeFromRights(rights);
      if (e.IsLink)
        links << name;
      out.append(e);
    }
    if (!links.isEmpty())
    {
      // Cel dowiązań: jedno polecenie stat -L dla wszystkich (zerwane pomija)
      QStringList quoted;
      for (const QString & l : links)
        quoted << shellQuote(l);
      QByteArray so;
      runAllowFail(QString("cd %1 && LC_ALL=C stat -L -c '%n|%F|%s|%Y' -- %2 2>/dev/null")
                     .arg(shellQuote(dir), quoted.join(' ')), &so);
      for (const QString & line : QString::fromUtf8(so).split('\n', Qt::SkipEmptyParts))
      {
        const QStringList f = line.split('|');
        if (f.size() < 4) continue;
        const QString n = f.mid(0, f.size() - 3).join('|');
        for (RemoteEntry & e : out)
          if (e.Name == n && e.IsLink)
          {
            e.IsDir = f[f.size() - 3] == "directory";
            if (!e.IsDir)
            {
              e.Size = f[f.size() - 2].toLongLong();
              e.MTime = f[f.size() - 1].toLongLong();
            }
          }
      }
    }
    return true;
  }

  bool statImpl(const QString & path, RemoteStat & st, bool follow)
  {
    // W katalogu utworzonym w tej operacji plik, którego jeszcze nie wysłaliśmy, nie istnieje –
    // bez pytania serwera (przy wysyłaniu drzewa oszczędza polecenie na każdy plik)
    if (FNewDirs.contains(FileSystem::parentOf(path)) && !FCreated.contains(path))
    {
      FError = tr("No such file or directory.");
      return false;
    }
    QByteArray o;
    if (!run(QString("LC_ALL=C stat %1 -c '%F|%s|%Y|%a' -- %2").arg(follow ? "-L" : "", shellQuote(path)), &o))
      return false;
    const QStringList f = QString::fromUtf8(o).trimmed().split('|');
    if (f.size() < 4)
    {
      FError = QString::fromUtf8(o);
      return false;
    }
    st.IsDir = f[0] == "directory";
    st.IsLink = f[0] == "symbolic link";
    st.Size = f[1].toLongLong();
    st.MTime = f[2].toLongLong();
    st.Mode = f[3].toUInt(nullptr, 8);
    return true;
  }
  bool stat(const QString & path, RemoteStat & st) override { return statImpl(path, st, true); }
  bool lstat(const QString & path, RemoteStat & st) override { return statImpl(path, st, false); }
  QString readLink(const QString & path) override
  {
    QByteArray o;
    return runAllowFail(QString("readlink %1").arg(shellQuote(path)), &o) ? QString::fromUtf8(o).trimmed() : QString();
  }

  bool canCopy() const override { return true; }
  bool copyFile(const QString & from, const QString & to) override
  {
    return run(QString("cp -p -R -- %1 %2").arg(shellQuote(from), shellQuote(to)));
  }
  bool createLink(const QString & link, const QString & target, bool hard) override
  {
    return run(QString("ln %1%2 %3").arg(hard ? "" : "-s ", shellQuote(target), shellQuote(link)));
  }
  bool mkdir(const QString & path, int mode) override
  {
    const bool ok = run(mode < 0 ? QString("mkdir %1").arg(shellQuote(path))
                                 : QString("mkdir %1 && chmod %2 %1").arg(shellQuote(path)).arg(mode, 4, 8, QChar('0')));
    if (ok)
    {
      FNewDirs.insert(path);
      FCreated.insert(path);
    }
    return ok;
  }
  bool rmdir(const QString & path) override { return run(QString("rmdir %1").arg(shellQuote(path))); }
  bool unlink(const QString & path) override
  {
    FCreated.remove(path);
    return run(QString("rm -f %1").arg(shellQuote(path)));
  }
  bool rename(const QString & from, const QString & to) override
  {
    // Pamięć istnienia plików w nowych katalogach: nazwa docelowa istnieje (np. po .filepart)
    FCreated.insert(to);
    return run(QString("mv -f %1 %2").arg(shellQuote(from), shellQuote(to)));
  }
  bool chmod(const QString & path, quint32 mode) override
  {
    return run(QString("chmod %1 %2").arg(mode, 4, 8, QChar('0')).arg(shellQuote(path)));
  }
  bool setModificationTime(const QString & path, qint64 mtime) override
  {
    // Plik wysłany otwartym kanałem "scp -t": libssh nie czeka na potwierdzenie zapisu, więc
    // zdalny scp może jeszcze pisać – "touch" teraz zostałby nadpisany. Czas ustawiany po
    // zamknięciu kanału, wszystkie naraz (flushTimes).
    if (FUpload.active() && FileSystem::parentOf(path) == FUploadDir)
    {
      FPendingTimes.append({path, mtime});
      return true;
    }
    return run(touchCommand(path, mtime));
  }

  IoResult upload(const QString & localFile, const QString & remoteFile, qint64 size, quint32 mode, qint64,
                  const Progress & progress, qint64) override
  {
    FError.clear();
    finishDownload();
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly))
    {
      FError = in.errorString();
      return IoFailed;
    }
    const QString dir = FileSystem::parentOf(remoteFile);
    const QString name = remoteFile.mid(remoteFile.lastIndexOf('/') + 1);
    // Kanał "scp -r -t katalog" zostaje otwarty dla kolejnych plików w tym samym katalogu
    // (jak TSCPFileSystem::CopyToRemote); zamykany przez "E" na koniec
    if (FUpload.active() && FUploadDir != dir)
      closeUpload();
    if (!FUpload.active())
    {
      QString msg;
      if (!FUpload.start(FSsh, "scp -r -t -- " + shellQuote(dir), FSsh.customShell(), FError) || FUpload.ack(msg) != 0)
      {
        if (FError.isEmpty()) FError = msg.isEmpty() ? FSsh.sshError() : msg;
        FUpload.abort(FSsh);
        return IoFailed;
      }
      FUploadDir = dir;
    }
    QString msg;
    const QByteArray header = QString("C%1 %2 %3\n").arg(mode & 07777, 4, 8, QChar('0')).arg(size).arg(name).toUtf8();
    int a = FUpload.write(header) ? FUpload.ack(msg) : -1;
    if (a != 0)
    {
      FError = msg.isEmpty() ? FSsh.sshError() : msg;
      if (a != 1)   // 1 = ostrzeżenie (np. brak uprawnień) – kanał działa dalej
        FUpload.abort(FSsh);
      return IoFailed;
    }
    FCreated.insert(remoteFile);
    QByteArray buf(65536, Qt::Uninitialized);
    qint64 sent = 0;
    while (sent < size)
    {
      const qint64 n = in.read(buf.data(), qMin<qint64>(buf.size(), size - sent));
      if (n <= 0 || !FUpload.write(buf.constData(), int(n)))
      {
        FError = n <= 0 ? tr("Unexpected end of file.") : FSsh.sshError();
        FUpload.abort(FSsh);   // w połowie danych kanał nie nadaje się do następnego pliku
        return IoFailed;
      }
      sent += n;
      if (!progress(n))
      {
        FUpload.abort(FSsh);
        return IoCanceled;
      }
    }
    a = FUpload.write(QByteArray(1, '\0')) ? FUpload.ack(msg) : -1;
    if (a != 0)
    {
      FError = msg.isEmpty() ? FSsh.sshError() : msg;
      if (a != 1)
        FUpload.abort(FSsh);
      return IoFailed;
    }
    return IoOk;
  }

  // Pliki z planu pobierania: kolejne download() biorą je z jednego "scp -f a b c ..."
  void prefetchDownloads(const QStringList & files) override { FPrefetch = files; }

  IoResult download(const QString & remoteFile, const QString & localFile, qint64, const Progress & progress, qint64) override
  {
    FError.clear();
    closeUpload();
    if (!FDownloadQueue.contains(remoteFile))
    {
      finishDownload();
      // Następne pliki z planu w tym samym strumieniu (limit długości polecenia)
      QStringList files{remoteFile};
      int length = remoteFile.size();
      const int at = int(FPrefetch.indexOf(remoteFile));
      for (int i = at + 1; at >= 0 && i < FPrefetch.size() && files.size() < 500 && length < 60000; ++i)
      {
        files << FPrefetch[i];
        length += int(FPrefetch[i].size()) + 3;
      }
      QStringList quoted;
      for (const QString & f : files) quoted << shellQuote(f);
      if (!FDownload.start(FSsh, "scp -f -- " + quoted.join(' '), FSsh.customShell(), FError) ||
          !FDownload.write(QByteArray(1, '\0')))
      {
        if (FError.isEmpty()) FError = FSsh.sshError();
        FDownload.abort(FSsh);
        return IoFailed;
      }
      FDownloadQueue = files;
    }
    // Pliki pominięte przez wykonawcę (np. "nie nadpisuj") – odrzucane bez danych
    while (!FDownloadQueue.isEmpty() && FDownloadQueue.first() != remoteFile)
      if (!skipNext())
        return IoFailed;
    FDownloadQueue.removeFirst();
    QByteArray line;
    for (;;)
    {
      if (!FDownload.readLine(line))
      {
        FError = FSsh.sshError();
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
        return IoFailed;
      }
      if (line.startsWith('T'))   // czasy (-p) – nieużywane, ale potwierdzane
      {
        FDownload.write(QByteArray(1, '\0'));
        continue;
      }
      break;
    }
    if (line.startsWith('\x01') || line.startsWith('\x02'))
    {
      // Błąd źródła dla tego pliku (np. brak dostępu); "\x02" kończy scp
      FError = QString::fromUtf8(line.mid(1)).trimmed();
      if (line.startsWith('\x02'))
      {
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
      }
      return IoFailed;
    }
    // "C0644 1234 nazwa"
    const QList<QByteArray> parts = line.mid(1).split(' ');
    bool ok = false;
    const qint64 size = parts.value(1).toLongLong(&ok);
    if (!line.startsWith('C') || !ok)
    {
      // SCP_INVALID_CONTROL_RECORD
      FError = tr("SCP protocol error: Invalid control record (%1; %2)").arg(QString::fromUtf8(line), remoteFile);
      FDownload.abort(FSsh);
      FDownloadQueue.clear();
      return IoFailed;
    }
    QFile out(localFile);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
      FError = out.errorString();
      FDownload.write("\x01" + out.errorString().toUtf8() + "\n");   // źródło pomija dane
      return IoFailed;
    }
    FDownload.write(QByteArray(1, '\0'));
    QByteArray buf(65536, Qt::Uninitialized);
    qint64 got = 0;
    while (got < size)
    {
      const int n = FDownload.read(buf.data(), int(qMin<qint64>(buf.size(), size - got)));
      if (n <= 0)
      {
        FError = FSsh.sshError();
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
        return IoFailed;
      }
      if (out.write(buf.constData(), n) != n)
      {
        FError = out.errorString();
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
        return IoFailed;
      }
      got += n;
      if (!progress(n))
      {
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
        return IoCanceled;
      }
    }
    QString msg;
    const int a = FDownload.ack(msg);   // koniec danych od źródła
    if (a != 0)
    {
      FError = msg.isEmpty() ? FSsh.sshError() : msg;
      FDownload.abort(FSsh);
      FDownloadQueue.clear();
      return IoFailed;
    }
    FDownload.write(QByteArray(1, '\0'));
    if (FDownloadQueue.isEmpty())
      FDownload.close(FSsh);   // źródło kończy po ostatnim pliku
    return IoOk;
  }

private:
  // Koniec wysyłania: "E" kończy "scp -r -t", potem odłożone czasy plików
  void closeUpload()
  {
    if (FUpload.active())
    {
      QString msg;
      if (!FUpload.write("E\n") || FUpload.ack(msg) != 0)
        FUpload.abort(FSsh);
      else
        FUpload.close(FSsh);
    }
    FUploadDir.clear();
    flushTimes();
  }

  // Następny plik strumienia pobierania odrzucony bez danych
  bool skipNext()
  {
    QByteArray line;
    for (;;)
    {
      if (!FDownload.readLine(line))
      {
        FError = FSsh.sshError();
        FDownload.abort(FSsh);
        FDownloadQueue.clear();
        return false;
      }
      if (line.startsWith('T'))
      {
        FDownload.write(QByteArray(1, '\0'));
        continue;
      }
      break;
    }
    FDownloadQueue.removeFirst();
    if (line.startsWith('C'))
      FDownload.write("\x01skipped\n");
    else if (line.startsWith('\x02'))
    {
      FDownload.abort(FSsh);
      FDownloadQueue.clear();
    }
    if (FDownloadQueue.isEmpty() && FDownload.active())
      FDownload.close(FSsh);
    return true;
  }

  // Strumień pobierania niepotrzebny: na kanale exec zamknięcie (kończy scp), w powłoce
  // odrzucenie pozostałych plików, żeby scp skończył się sam
  void finishDownload()
  {
    if (FDownload.active() && FDownload.viaShell())
      while (!FDownloadQueue.isEmpty() && FDownload.active())
        if (!skipNext())
          break;
    if (FDownload.active())
      FDownload.close(FSsh);
    FDownloadQueue.clear();
  }

  // GNU touch: -d @epoch; inaczej -t w UTC
  static QString touchCommand(const QString & path, qint64 mtime)
  {
    const QString t = QDateTime::fromSecsSinceEpoch(mtime, QTimeZone::UTC).toString("yyyyMMddHHmm.ss");
    return QString("touch -d @%1 %2 2>/dev/null || TZ=UTC touch -t %3 %2").arg(mtime).arg(shellQuote(path), t);
  }

  // Powłoka z ustawień przenosi też scp – przed zwykłym poleceniem musi być wolna
  void releaseShell()
  {
    if (!FSsh.customShell())
      return;
    if (FDownload.active())
      finishDownload();
    if (FUpload.active())
    {
      // Odłożone czasy zostają na liście – closeUpload by je od razu wysłał (rekurencja w run)
      auto pending = std::exchange(FPendingTimes, {});
      closeUpload();
      FPendingTimes = pending;
    }
  }

  void flushTimes()
  {
    const auto pending = std::exchange(FPendingTimes, {});
    for (int i = 0; i < pending.size(); i += 100)
    {
      QStringList cmds;
      for (int j = i; j < qMin(i + 100, int(pending.size())); ++j)
        cmds << touchCommand(pending[j].first, pending[j].second);
      QByteArray o, e;
      FSsh.shell(cmds.join("; "), &o, &e);
    }
  }

  ScpChannel FUpload, FDownload;
  QString FUploadDir;
  QStringList FDownloadQueue;   // pliki pozostałe w strumieniu "scp -f"
  QStringList FPrefetch;
  QString FListingCommand = QStringLiteral("ls -la");
  bool FIgnoreLsWarnings = true;        // pliki z planu pobierania bieżącej operacji
  // Czas z ls bez --full-time (TRemoteFile::SetListingStr): "hh:mm" – bieżący rok (albo poprzedni,
  // gdy data wypada w przyszłości), "rrrr" – sam dzień; czas serwera jak lokalny (jak WinSCP)
  static void shortTime(const QString & month, int day, const QString & timeOrYear, RemoteEntry & e)
  {
    static const QStringList months = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const int mon = int(months.indexOf(month)) + 1;
    const QDate today = QDate::currentDate();
    QDateTime t;
    if (timeOrYear.contains(':'))
    {
      const QTime hm = QTime::fromString(timeOrYear.size() == 4 ? "0" + timeOrYear : timeOrYear, "hh:mm");
      t = QDateTime(QDate(today.year(), mon, day), hm);
      if (t.date() > today.addDays(1))
        t = QDateTime(QDate(today.year() - 1, mon, day), hm);
      e.MTimePrecision = 1;
    }
    else
    {
      t = QDateTime(QDate(timeOrYear.toInt(), mon, day), QTime(0, 0));
      e.MTimePrecision = 2;
    }
    e.MTime = t.isValid() ? t.toSecsSinceEpoch() : 0;
  }

  // Zmiana właściciela i grupy: chown / chgrp (TSCPFileSystem::ChangeFileProperties)
  bool canChangeOwner() const override { return true; }
  bool chown(const QString & path, const QString & owner, const QString & group) override
  {
    if (!owner.isEmpty() && !run(QString("chown %1 %2").arg(shellQuote(owner), shellQuote(path))))
      return false;
    if (!group.isEmpty() && !run(QString("chgrp %1 %2").arg(shellQuote(group), shellQuote(path))))
      return false;
    return true;
  }
  // LookupUsersGroups: polecenie "groups" (wyłączone przez "Wyszukaj grupy użytkownika")
  QStringList userGroups() override
  {
    if (!FGroupsLookedUp && FLookupUserGroups != 1)
    {
      FGroupsLookedUp = true;
      QByteArray o;
      if (run("groups", &o))
      {
        const QString line = QString::fromUtf8(o).trimmed().section('\n', -1);
        // "groups" bez argumentu: "g1 g2"; niektóre systemy: "user : g1 g2"
        FGroups = line.section(':', -1).split(' ', Qt::SkipEmptyParts);
      }
    }
    return FGroups;
  }

  int FLsFullTime = 2;
  int FLookupUserGroups = 2;
  bool FGroupsLookedUp = false;
  QStringList FGroups;
  QList<QPair<QString, qint64>> FPendingTimes;   // czasy plików wysłanych otwartym kanałem
  QSet<QString> FNewDirs, FCreated;

  // Polecenie; przy niezerowym kodzie wyjścia FError = polecenie + jego wyjście (jak WinSCP)
  bool run(const QString & command, QByteArray * out = nullptr)
  {
    releaseShell();
    QByteArray o, e;
    const int rc = FSsh.shell(command, &o, &e);
    if (out) *out = o;
    if (rc == 0)
    {
      FError.clear();
      return true;
    }
    FError = rc < 0 ? FSsh.sshError()
                    : QString::fromUtf8(e.isEmpty() ? o : e).trimmed() + "\n" +
                        tr("Command '%1'\nfailed with return code %2 and error message").arg(command).arg(rc);
    return false;
  }
  bool runAllowFail(const QString & command, QByteArray * out)
  {
    QByteArray e;
    return FSsh.shell(command, out, &e) >= 0;
  }

  SshConnection FSsh;
  QString FError;
};

} // namespace

std::unique_ptr<RemoteBackend> createScpBackend()
{
  return std::make_unique<ScpBackend>();
}
