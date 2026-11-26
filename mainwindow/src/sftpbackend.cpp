// SPDX-License-Identifier: GPL-3.0-or-later
// SFTP przez libssh (odpowiednik TSFTPFileSystem). Przesyłanie z potokiem
// asynchronicznych żądań (sftp_aio), żeby nie czekać na każdą odpowiedź serwera.
#include "backend.h"
#include "filesystem.h"
#include "sshconnection.h"
#include "sessionlog.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <deque>
#include <fcntl.h>
#include <sys/time.h>

#include <libssh/sftp.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }
constexpr int PipelineDepth = 16;

class SftpBackend : public RemoteBackend
{
public:
  ~SftpBackend() override { close(); }

  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    if (!FSsh.open(d, cb, error))
      return false;
    cb.Progress(tr("Starting the session..."));
    const QString server = d.option("SftpServer");
    if (server.isEmpty())
      FSftp = sftp_new(FSsh.session());
    else
    {
      // Własny serwer SFTP (strona SFTP: np. "sudo /usr/lib/openssh/sftp-server") – kanał exec
      ssh_channel ch = ssh_channel_new(FSsh.session());
      if (ch && ssh_channel_open_session(ch) == SSH_OK &&
          ssh_channel_request_exec(ch, server.toUtf8().constData()) == SSH_OK)
        FSftp = sftp_new_channel(FSsh.session(), ch);
      else if (ch)
        ssh_channel_free(ch);
    }
    if (!FSftp || sftp_init(FSftp) != SSH_OK)
    {
      error = tr("Cannot initialize SFTP protocol. Is the host running an SFTP server?") + "\n\n" + FSsh.sshError();
      close();
      return false;
    }
    Log::message("Using SFTP protocol.");
    Log::message(QString("SFTP version %1 negotiated.").arg(sftp_server_version(FSftp)));
    cb.Progress(tr("Reading remote directory..."));
    return true;
  }

  void close() override
  {
    if (FSftp) { sftp_free(FSftp); FSftp = nullptr; }
    FSsh.close();
  }

  int socketDescriptor() const override { return FSsh.session() ? ssh_get_fd(FSsh.session()) : -1; }
  bool isConnected() const override { return FSftp && FSsh.isConnected(); }

  QString homeDirectory() override
  {
    QString home = "/";
    if (char * p = sftp_canonicalize_path(FSftp, "."))
    {
      home = QString::fromUtf8(p);
      ssh_string_free_char(p);
    }
    return home;
  }

  QString protocolName() const override { return QString("SFTP-%1").arg(sftp_server_version(FSftp)); }
  SessionInfo sessionInfo() override
  {
    SessionInfo i = FSsh.info();
    i.ModeChanging = i.AnyCommand = i.SymbolicLink = i.Checksum = true;
    i.UserGroupListing = i.RemoteCopy = true;
    i.CheckingSpace = sftp_extension_supported(FSftp, "statvfs@openssh.com", "2") != 0;
    i.HardLink = sftp_extension_supported(FSftp, "hardlink@openssh.com", "1") != 0;
    // FSINFO_SFTP_EXTENSIONS: rozszerzenia SFTP serwera
    QStringList ext;
    for (unsigned n = 0; n < sftp_extensions_get_count(FSftp); ++n)
      ext << QString("  %1=%2").arg(QString::fromUtf8(sftp_extensions_get_name(FSftp, n)),
                                    QString::fromUtf8(sftp_extensions_get_data(FSftp, n)));
    if (!ext.isEmpty())
      i.AdditionalInfo = QObject::tr("The server supports these SFTP extensions:") + "\n" + ext.join("\n");
    return i;
  }
  bool spaceAvailable(const QString & path, SpaceAvailable & out) override
  {
    sftp_statvfs_t v = sftp_statvfs(FSftp, path.toUtf8().constData());
    if (!v)
      return false;
    const qint64 unit = qint64(v->f_frsize ? v->f_frsize : v->f_bsize);
    out.BytesOnDevice = qint64(v->f_blocks) * unit;
    out.UnusedBytesOnDevice = qint64(v->f_bfree) * unit;
    out.BytesAvailableToUser = 0;
    out.UnusedBytesAvailableToUser = qint64(v->f_bavail) * unit;
    out.BytesPerAllocationUnit = qint64(v->f_bsize);
    sftp_statvfs_free(v);
    return true;
  }

  // WinSCP otwiera do poleceń osobną sesję SCP ("secondary shell"); tu powłoka w osobnym kanale
  // tej samej sesji SSH
  bool canExecute() const override { return true; }
  // WinSCP bez rozszerzenia check-file liczy sumy w powłoce poleceń (fcSecondaryShell)
  bool checksum(const QString & path, QString & sha256) override
  {
    QByteArray out;
    if (FSsh.shell("sha256sum -- " + shellQuote(path), &out, nullptr) != 0)
      return false;
    sha256 = QString::fromLatin1(out.left(64)).toLower();
    return sha256.size() == 64;
  }
  // SFTP nie ma kopiowania: polecenie cp w powłoce tej samej sesji SSH (jak fcSecondaryShell w WinSCP)
  bool canCopy() const override { return true; }
  bool copyFile(const QString & from, const QString & to) override
  {
    FLocalError.clear();
    QByteArray err;
    if (FSsh.shell(QString("cp -p -R -- %1 %2").arg(shellQuote(from), shellQuote(to)), nullptr, &err) == 0)
      return true;
    FLocalError = QString::fromUtf8(err).trimmed();
    if (FLocalError.isEmpty())
      FLocalError = FSsh.sshError();
    return false;
  }
  int execute(QString & dir, const QString & command, QString & output) override
  {
    FLocalError.clear();
    const int status = FSsh.anyCommand(dir, command, output);
    if (status < 0)
      FLocalError = output.isEmpty() ? tr("Cannot open shell session.") + "\n" + FSsh.sshError() : output;
    return status;
  }

  // Komunikaty jak SFTP_STATUS_* w TextsCore WinSCP + "Error code: N"
  QString lastError() const override
  {
    if (!FLocalError.isEmpty())
      return FLocalError;
    const int code = FSftp ? sftp_get_error(FSftp) : -1;
    QString status;
    switch (code)
    {
      case SSH_FX_EOF: status = tr("Unexpected end of file."); break;
      case SSH_FX_NO_SUCH_FILE: status = tr("No such file or directory."); break;
      case SSH_FX_PERMISSION_DENIED: status = tr("Permission denied."); break;
      case SSH_FX_FAILURE: status = tr("General failure (server should provide error description)."); break;
      case SSH_FX_BAD_MESSAGE: status = tr("Bad message (badly formatted packet or protocol incompatibility)."); break;
      case SSH_FX_NO_CONNECTION: status = tr("No connection."); break;
      case SSH_FX_CONNECTION_LOST: status = tr("Connection lost."); break;
      case SSH_FX_OP_UNSUPPORTED: status = tr("The server does not support the operation."); break;
      default: status = tr("Unknown error."); break;
    }
    return status + "\n" + tr("Error code: %1").arg(code);
  }

  bool list(const QString & path, QVector<RemoteEntry> & out) override
  {
    FLocalError.clear();
    const QByteArray p = path.toUtf8();
    sftp_dir dir = sftp_opendir(FSftp, p.constData());
    if (!dir)
      return false;
    while (sftp_attributes a = sftp_readdir(FSftp, dir))
    {
      const QString name = QString::fromUtf8(a->name);
      if (name != "." && name != "..")
      {
        RemoteEntry e;
        e.Name = name;
        e.IsDir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
        e.IsLink = a->type == SSH_FILEXFER_TYPE_SYMLINK;
        e.Size = qint64(a->size);
        e.MTime = qint64(a->mtime64 ? a->mtime64 : a->mtime);
        e.Mode = a->permissions;
        e.Owner = a->owner ? QString::fromUtf8(a->owner) : QString::number(a->uid);
        e.Group = a->group ? QString::fromUtf8(a->group) : QString::number(a->gid);
        FUids.insert(e.Owner, a->uid);   // nazwy z listingu do zmiany właściciela (TRemoteTokenList)
        FGids.insert(e.Group, a->gid);
        out.append(e);
      }
      sftp_attributes_free(a);
    }
    sftp_closedir(dir);
    // Dowiązania: cel i to, czy wskazuje na katalog (jak TSFTPFileSystem::ReadSymlink)
    for (RemoteEntry & e : out)
      if (e.IsLink)
      {
        const QString full = FileSystem::join(path, e.Name);
        e.LinkTarget = readLink(full);
        RemoteStat st;
        if (stat(full, st))
        {
          e.IsDir = st.IsDir;
          if (!e.IsDir)
          {
            e.Size = st.Size;
            e.MTime = st.MTime;
          }
        }
        else
          e.LinkTarget += QString();   // zerwane dowiązanie – zostaje jako plik
      }
    return true;
  }

  static void fill(sftp_attributes a, RemoteStat & st)
  {
    st.IsDir = a->type == SSH_FILEXFER_TYPE_DIRECTORY;
    st.IsLink = a->type == SSH_FILEXFER_TYPE_SYMLINK;
    st.Size = qint64(a->size);
    st.MTime = qint64(a->mtime64 ? a->mtime64 : a->mtime);
    st.Mode = a->permissions & 07777;
  }

  bool stat(const QString & path, RemoteStat & st) override
  {
    FLocalError.clear();
    sftp_attributes a = sftp_stat(FSftp, path.toUtf8().constData());
    if (!a) return false;
    fill(a, st);
    sftp_attributes_free(a);
    return true;
  }

  bool lstat(const QString & path, RemoteStat & st) override
  {
    FLocalError.clear();
    sftp_attributes a = sftp_lstat(FSftp, path.toUtf8().constData());
    if (!a) return false;
    fill(a, st);
    sftp_attributes_free(a);
    return true;
  }

  QString readLink(const QString & path) override
  {
    QString r;
    if (char * t = sftp_readlink(FSftp, path.toUtf8().constData()))
    {
      r = QString::fromUtf8(t);
      ssh_string_free_char(t);
    }
    return r;
  }

  bool createLink(const QString & link, const QString & target, bool hard) override
  {
    // OpenSSH zamienia argumenty SSH_FXP_SYMLINK – libssh wysyła je w kolejności oczekiwanej przez serwer
    return (hard ? sftp_hardlink(FSftp, target.toUtf8().constData(), link.toUtf8().constData())
                 : sftp_symlink(FSftp, target.toUtf8().constData(), link.toUtf8().constData())) == 0;
  }
  bool mkdir(const QString & path, int mode) override
  {
    FLocalError.clear();
    const QByteArray p = path.toUtf8();
    if (sftp_mkdir(FSftp, p.constData(), mode < 0 ? 0755 : mode_t(mode)) < 0)
      return false;
    if (mode >= 0)
      sftp_chmod(FSftp, p.constData(), mode_t(mode));   // serwer stosuje umask przy mkdir
    return true;
  }
  bool rmdir(const QString & path) override { FLocalError.clear(); return sftp_rmdir(FSftp, path.toUtf8().constData()) == 0; }
  bool unlink(const QString & path) override { FLocalError.clear(); return sftp_unlink(FSftp, path.toUtf8().constData()) == 0; }
  bool rename(const QString & from, const QString & to) override
  {
    FLocalError.clear();
    return sftp_rename(FSftp, from.toUtf8().constData(), to.toUtf8().constData()) == 0;
  }
  bool chmod(const QString & path, quint32 mode) override
  {
    FLocalError.clear();
    return sftp_chmod(FSftp, path.toUtf8().constData(), mode_t(mode)) == 0;
  }
  bool setModificationTime(const QString & path, qint64 mtime) override
  {
    FLocalError.clear();
    struct timeval times[2];
    times[0].tv_sec = times[1].tv_sec = time_t(mtime);
    times[0].tv_usec = times[1].tv_usec = 0;
    return sftp_utimes(FSftp, path.toUtf8().constData(), times) == 0;
  }

  bool canResume(bool) const override { return true; }

  // SFTP v3: właściciel i grupa jako uid/gid – nazwa znana z listingów albo liczba
  bool canChangeOwner() const override { return true; }
  bool chown(const QString & path, const QString & owner, const QString & group) override
  {
    if (owner.isEmpty() && group.isEmpty())
      return true;
    sftp_attributes a = sftp_stat(FSftp, path.toUtf8().constData());
    if (!a)
      return false;
    uid_t uid = a->uid;
    gid_t gid = a->gid;
    sftp_attributes_free(a);
    auto resolve = [this](const QString & v, const QHash<QString, quint32> & known, quint32 & id) {
      bool numeric = false;
      const quint32 n = v.toUInt(&numeric);
      if (numeric) { id = n; return true; }
      if (!known.contains(v))
      {
        FLocalError = tr("Unknown user or group '%1'.").arg(v);
        return false;
      }
      id = known.value(v);
      return true;
    };
    quint32 u = uid, g = gid;
    FLocalError.clear();
    if ((!owner.isEmpty() && !resolve(owner, FUids, u)) || (!group.isEmpty() && !resolve(group, FGids, g)))
      return false;
    return sftp_chown(FSftp, path.toUtf8().constData(), uid_t(u), gid_t(g)) == 0;
  }
  QStringList userGroups() override { return FGids.keys(); }

  IoResult upload(const QString & localFile, const QString & remoteFile, qint64, quint32 mode, qint64,
                  const Progress & progress, qint64 offset) override
  {
    return write(localFile, remoteFile, mode, progress, offset, offset, offset > 0 ? O_WRONLY : O_WRONLY | O_CREAT | O_TRUNC);
  }

  bool canAppend() const override { return true; }

  IoResult append(const QString & localFile, const QString & remoteFile, quint32 mode, const Progress & progress) override
  {
    // Zapis od bieżącego końca pliku (nieistniejący plik jest tworzony)
    sftp_attributes a = sftp_stat(FSftp, remoteFile.toUtf8().constData());
    const qint64 end = a ? qint64(a->size) : 0;
    if (a)
      sftp_attributes_free(a);
    return write(localFile, remoteFile, mode, progress, 0, end, O_WRONLY | O_CREAT);
  }

  IoResult write(const QString & localFile, const QString & remoteFile, quint32 mode, const Progress & progress,
                 qint64 localOffset, qint64 remoteOffset, int flags)
  {
    FLocalError.clear();
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly) || (localOffset > 0 && !in.seek(localOffset)))
    {
      FLocalError = in.errorString();
      return IoFailed;
    }
    sftp_file f = sftp_open(FSftp, remoteFile.toUtf8().constData(), flags, mode_t(mode));
    if (!f)
      return IoFailed;
    if (remoteOffset > 0 && sftp_seek64(f, quint64(remoteOffset)) < 0)
    {
      sftp_close(f);
      return IoFailed;
    }
    sftp_limits_t lim = sftp_limits(FSftp);
    const size_t chunk = lim ? size_t(qMin<quint64>(lim->max_write_length, 256 * 1024)) : 32768;
    sftp_limits_free(lim);
    std::deque<sftp_aio> inflight;
    QByteArray buf(int(chunk), Qt::Uninitialized);
    IoResult result = IoOk;
    bool eof = false;
    while (!eof || !inflight.empty())
    {
      while (!eof && inflight.size() < PipelineDepth)
      {
        const qint64 n = in.read(buf.data(), qint64(chunk));
        if (n <= 0) { eof = true; break; }
        sftp_aio aio = nullptr;
        if (sftp_aio_begin_write(f, buf.constData(), size_t(n), &aio) < 0)
        {
          result = IoFailed;
          eof = true;
          break;
        }
        inflight.push_back(aio);
      }
      if (inflight.empty())
        break;
      sftp_aio aio = inflight.front();
      inflight.pop_front();
      const ssize_t written = sftp_aio_wait_write(&aio);
      if (written < 0)
      {
        if (result == IoOk) result = IoFailed;
        eof = true;
        continue;
      }
      if (result == IoOk && !progress(written))
      {
        result = IoCanceled;
        eof = true;   // dokończ oczekujące żądania, potem posprzątaj
      }
    }
    sftp_close(f);
    return result;
  }

  IoResult download(const QString & remoteFile, const QString & localFile, qint64 size,
                    const Progress & progress, qint64 offset) override
  {
    FLocalError.clear();
    sftp_file f = sftp_open(FSftp, remoteFile.toUtf8().constData(), O_RDONLY, 0);
    if (!f)
      return IoFailed;
    if (offset > 0 && sftp_seek64(f, quint64(offset)) < 0)
    {
      sftp_close(f);
      return IoFailed;
    }
    QFile out(localFile);
    if (!out.open(offset > 0 ? QIODevice::WriteOnly | QIODevice::Append : QIODevice::WriteOnly | QIODevice::Truncate))
    {
      sftp_close(f);
      FLocalError = out.errorString();
      return IoFailed;
    }
    sftp_limits_t lim = sftp_limits(FSftp);
    const size_t chunk = lim ? size_t(qMin<quint64>(lim->max_read_length, 256 * 1024)) : 32768;
    sftp_limits_free(lim);
    std::deque<sftp_aio> inflight;
    QByteArray buf(int(chunk), Qt::Uninitialized);
    qint64 requested = offset;
    IoResult result = IoOk;
    bool eof = false;
    while (!eof || !inflight.empty())
    {
      // Rozmiar znany z planu – nie prosimy dalej niż koniec pliku (+1 żądanie, gdy plik urósł)
      while (!eof && inflight.size() < PipelineDepth && requested <= size)
      {
        sftp_aio aio = nullptr;
        if (sftp_aio_begin_read(f, chunk, &aio) < 0)
        {
          result = IoFailed;
          eof = true;
          break;
        }
        inflight.push_back(aio);
        requested += qint64(chunk);
      }
      if (inflight.empty())
        break;
      sftp_aio aio = inflight.front();
      inflight.pop_front();
      const ssize_t n = sftp_aio_wait_read(&aio, buf.data(), size_t(buf.size()));
      if (n < 0)
      {
        if (result == IoOk) result = IoFailed;
        eof = true;
        continue;
      }
      if (n == 0)
      {
        eof = true;
        continue;
      }
      if (result == IoOk && out.write(buf.constData(), n) != n)
      {
        FLocalError = out.errorString();
        result = IoFailed;
        eof = true;
        continue;
      }
      if (result == IoOk && !progress(n))
      {
        result = IoCanceled;
        eof = true;
      }
      if (n < ssize_t(chunk) && requested > size)
        eof = true;   // krótka odpowiedź na ostatnie żądanie = koniec pliku
    }
    sftp_close(f);
    return result;
  }

  bool canDownloadRange() const override { return true; }

  // Bajty [offset, offset + length) do nowego pliku lokalnego, potokiem żądań jak download
  IoResult downloadRange(const QString & remoteFile, const QString & localFile, qint64 offset, qint64 length,
                         const Progress & progress) override
  {
    FLocalError.clear();
    sftp_file f = sftp_open(FSftp, remoteFile.toUtf8().constData(), O_RDONLY, 0);
    if (!f)
      return IoFailed;
    if (offset > 0 && sftp_seek64(f, quint64(offset)) < 0)
    {
      sftp_close(f);
      return IoFailed;
    }
    QFile out(localFile);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
      sftp_close(f);
      FLocalError = out.errorString();
      return IoFailed;
    }
    sftp_limits_t lim = sftp_limits(FSftp);
    const size_t chunk = lim ? size_t(qMin<quint64>(lim->max_read_length, 256 * 1024)) : 32768;
    sftp_limits_free(lim);
    std::deque<std::pair<sftp_aio, qint64>> inflight;   // żądanie i jego długość
    QByteArray buf(int(chunk), Qt::Uninitialized);
    qint64 requested = 0, written = 0;
    IoResult result = IoOk;
    bool eof = false;
    while (!eof || !inflight.empty())
    {
      while (!eof && inflight.size() < PipelineDepth && requested < length)
      {
        const qint64 want = qMin<qint64>(qint64(chunk), length - requested);
        sftp_aio aio = nullptr;
        if (sftp_aio_begin_read(f, size_t(want), &aio) < 0)
        {
          result = IoFailed;
          eof = true;
          break;
        }
        inflight.push_back({aio, want});
        requested += want;
      }
      if (inflight.empty())
        break;
      auto [aio, want] = inflight.front();
      inflight.pop_front();
      const ssize_t n = sftp_aio_wait_read(&aio, buf.data(), size_t(want));
      if (n < 0)
      {
        if (result == IoOk) result = IoFailed;
        eof = true;
        continue;
      }
      if (n == 0)
      {
        eof = true;
        continue;
      }
      if (result == IoOk && out.write(buf.constData(), n) != n)
      {
        FLocalError = out.errorString();
        result = IoFailed;
        eof = true;
        continue;
      }
      written += n;
      if (result == IoOk && !progress(n))
      {
        result = IoCanceled;
        eof = true;
      }
    }
    sftp_close(f);
    if (result == IoOk && written != length)
    {
      FLocalError = QString("Inconsistent size of part %1 (%2 instead of %3 bytes)").arg(localFile).arg(written).arg(length);
      return IoFailed;
    }
    return result;
  }

private:
  SshConnection FSsh;
  sftp_session FSftp = nullptr;
  QString FLocalError;
  QHash<QString, quint32> FUids, FGids;
};

} // namespace

std::unique_ptr<RemoteBackend> createSftpBackend()
{
  return std::make_unique<SftpBackend>();
}
