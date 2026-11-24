// SPDX-License-Identifier: GPL-3.0-or-later
// SCP (odpowiednik TSCPFileSystem): listowanie i operacje przez polecenia powłoki
// (ls, stat, mkdir, rm, mv, chmod, touch), przesyłanie protokołem scp.
// Jak w WinSCP błędem jest niezerowy kod wyjścia, a komunikatem – wyjście polecenia.
#include "backend.h"
#include "filesystem.h"
#include "sshconnection.h"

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

class ScpBackend : public RemoteBackend
{
public:
  ~ScpBackend() override { close(); }

  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    if (!FSsh.open(d, cb, error))
      return false;
    cb.Progress(tr("Starting the session..."));
    // Sprawdzenie powłoki i GNU ls (WinSCP: "Looking up user groups"/"Retrieving current directory")
    QByteArray out, err;
    if (FSsh.shell("echo LinuxSCP", &out, &err) != 0 || !out.contains("LinuxSCP"))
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
    closeUpload();
    FSsh.close();
  }
  void endOperation() override { closeUpload(); }
  bool canExecute() const override { return true; }
  int execute(QString & dir, const QString & command, QString & output) override
  {
    FError.clear();
    const int status = FSsh.anyCommand(dir, command, output);
    if (status < 0)
      FError = output.isEmpty() ? FSsh.sshError() : output;
    return status;
  }
  void beginOperation() override
  {
    closeUpload();
    FNewDirs.clear();
    FCreated.clear();
  }
  bool isConnected() const override { return FSsh.isConnected(); }
  QString protocolName() const override { return "SCP"; }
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
    QByteArray o;
    if (!run(QString("LC_ALL=C ls -la --time-style=+%s --quoting-style=literal %1").arg(shellQuote(dir)), &o))
      return false;
    QStringList links;
    static const QRegularExpression re(R"(^([-dlcbps][-rwxsStT]{9})[.+@]?\s+\d+\s+(\S+)\s+(\S+)\s+(\d+)\s+(-?\d+)\s(.*)$)");
    for (const QString & line : QString::fromUtf8(o).split('\n', Qt::SkipEmptyParts))
    {
      const auto m = re.match(line);
      if (!m.hasMatch())
        continue;
      RemoteEntry e;
      const QString rights = m.captured(1);
      QString name = m.captured(6);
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
      e.MTime = m.captured(5).toLongLong();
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
    if (FUpload && FileSystem::parentOf(path) == FUploadDir)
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
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly))
    {
      FError = in.errorString();
      return IoFailed;
    }
    const QString dir = FileSystem::parentOf(remoteFile);
    const QString name = remoteFile.mid(remoteFile.lastIndexOf('/') + 1);
    // Kanał "scp -t katalog" zostaje otwarty dla kolejnych plików w tym samym katalogu (jak scp -r)
    if (FUpload && FUploadDir != dir)
      closeUpload();
    if (!FUpload)
    {
      FUpload = ssh_scp_new(FSsh.session(), SSH_SCP_WRITE, dir.toUtf8().constData());
      if (!FUpload || ssh_scp_init(FUpload) != SSH_OK)
      {
        FError = FSsh.sshError();
        closeUpload();
        return IoFailed;
      }
      FUploadDir = dir;
    }
    ssh_scp scp = FUpload;
    if (ssh_scp_push_file64(scp, name.toUtf8().constData(), quint64(size), int(mode & 0777)) != SSH_OK)
    {
      FError = FSsh.sshError();
      closeUpload();
      return IoFailed;
    }
    FCreated.insert(remoteFile);
    QByteArray buf(65536, Qt::Uninitialized);
    IoResult result = IoOk;
    qint64 sent = 0;
    // Pusty plik: libssh potwierdza koniec pliku (i wraca do stanu na następny plik w tym samym
    // kanale) dopiero przy zapisie – zapis zera bajtów
    if (size == 0 && ssh_scp_write(scp, "", 0) != SSH_OK)
    {
      FError = FSsh.sshError();
      result = IoFailed;
    }
    while (sent < size)
    {
      const qint64 n = in.read(buf.data(), qMin<qint64>(buf.size(), size - sent));
      if (n <= 0)
      {
        FError = tr("Unexpected end of file.");
        result = IoFailed;
        break;
      }
      if (ssh_scp_write(scp, buf.constData(), size_t(n)) != SSH_OK)
      {
        FError = FSsh.sshError();
        result = IoFailed;
        break;
      }
      sent += n;
      if (!progress(n))
      {
        result = IoCanceled;
        break;
      }
    }
    if (result != IoOk)
      closeUpload();   // przerwany plik – kanał w połowie danych nie nadaje się do następnego
    return result;
  }

  IoResult download(const QString & remoteFile, const QString & localFile, qint64, const Progress & progress, qint64) override
  {
    FError.clear();
    closeUpload();
    ssh_scp scp = ssh_scp_new(FSsh.session(), SSH_SCP_READ, remoteFile.toUtf8().constData());
    if (!scp || ssh_scp_init(scp) != SSH_OK)
    {
      FError = FSsh.sshError();
      if (scp) ssh_scp_free(scp);
      return IoFailed;
    }
    const int rc = ssh_scp_pull_request(scp);
    if (rc != SSH_SCP_REQUEST_NEWFILE)
    {
      FError = rc == SSH_SCP_REQUEST_WARNING ? QString::fromUtf8(ssh_scp_request_get_warning(scp)) : FSsh.sshError();
      ssh_scp_free(scp);
      return IoFailed;
    }
    const quint64 size = ssh_scp_request_get_size64(scp);
    QFile out(localFile);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
      FError = out.errorString();
      ssh_scp_deny_request(scp, "local error");
      ssh_scp_free(scp);
      return IoFailed;
    }
    ssh_scp_accept_request(scp);
    QByteArray buf(65536, Qt::Uninitialized);
    IoResult result = IoOk;
    quint64 got = 0;
    while (got < size)
    {
      const int n = ssh_scp_read(scp, buf.data(), size_t(qMin<quint64>(quint64(buf.size()), size - got)));
      if (n <= 0)
      {
        FError = FSsh.sshError();
        result = IoFailed;
        break;
      }
      if (out.write(buf.constData(), n) != n)
      {
        FError = out.errorString();
        result = IoFailed;
        break;
      }
      got += quint64(n);
      if (!progress(n))
      {
        result = IoCanceled;
        break;
      }
    }
    if (result == IoOk)
      ssh_scp_pull_request(scp);   // potwierdzenie końca pliku
    ssh_scp_close(scp);
    ssh_scp_free(scp);
    return result;
  }

private:
  void closeUpload()
  {
    if (FUpload)
    {
      ssh_scp_close(FUpload);
      ssh_scp_free(FUpload);
      FUpload = nullptr;
    }
    FUploadDir.clear();
    flushTimes();
  }

  // GNU touch: -d @epoch; inaczej -t w UTC
  static QString touchCommand(const QString & path, qint64 mtime)
  {
    const QString t = QDateTime::fromSecsSinceEpoch(mtime, QTimeZone::UTC).toString("yyyyMMddHHmm.ss");
    return QString("touch -d @%1 %2 2>/dev/null || TZ=UTC touch -t %3 %2").arg(mtime).arg(shellQuote(path), t);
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

  ssh_scp FUpload = nullptr;
  QString FUploadDir;
  QList<QPair<QString, qint64>> FPendingTimes;   // czasy plików wysłanych otwartym kanałem
  QSet<QString> FNewDirs, FCreated;

  // Polecenie; przy niezerowym kodzie wyjścia FError = polecenie + jego wyjście (jak WinSCP)
  bool run(const QString & command, QByteArray * out = nullptr)
  {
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
