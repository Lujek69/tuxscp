// SPDX-License-Identifier: GPL-3.0-or-later
// FTP/FTPS przez libcurl (odpowiednik TFTPFileSystem, który w WinSCP korzysta z silnika FileZilli).
// Listowanie: MLSD, a gdy serwer go nie zna – LIST w formacie Unix (czas z dokładnością do minuty
// lub dnia, jak w WinSCP). Polecenia (MKD, DELE, RNFR/RNTO, SITE CHMOD, MFMT) przez CURLOPT_QUOTE.
#include "backend.h"
#include "config.h"
#include "filesystem.h"
#include "tlscert.h"
#include "httpsession.h"
#include "sessionlog.h"

#ifndef HAVE_LIBCURL
std::unique_ptr<RemoteBackend> createFtpBackend() { return nullptr; }
#else

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>

#include <curl/curl.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

struct CurlGlobal
{
  CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlGlobal() { curl_global_cleanup(); }
};

class FtpBackend : public RemoteBackend
{
public:
  FtpBackend()
  {
    static CurlGlobal global;
    FCurl = curl_easy_init();
  }
  ~FtpBackend() override
  {
    close();
    if (FCurl) curl_easy_cleanup(FCurl);
  }

  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    FData = d;
    // FtpUseMlsd: asOn (0) – zawsze MLSD, asOff (1) – nigdy, asAuto (2) – wykryj
    const int mlsd = d.optionInt("FtpUseMlsd", 2);
    FMlsd = mlsd == 0 ? 1 : mlsd == 1 ? 0 : -1;
    FListAll = d.optionInt("FtpListAll", 2);   // "LIST -a": asOff – nigdy, inaczej najpierw z -a
    // Ftps: 0 = brak, 1 = niejawne (ftps://, port 990), 2/3 = jawne (AUTH TLS)
    FImplicit = d.Ftps == 1;
    FTls = d.Ftps != 0;
    FBase = QString("%1://%2:%3").arg(FImplicit ? "ftps" : "ftp", d.HostName).arg(d.PortNumber);
    cb.Progress(tr("Connecting to host..."));
    if (FData.UserName.isEmpty())
    {
      FData.UserName = cb.Ask(tr("Username"), tr("Username:"), true);
      if (FData.UserName.isEmpty())
      {
        error = tr("Authentication canceled.");
        return false;
      }
    }
    if (FData.Password.isEmpty() && FData.UserName != "anonymous")
    {
      FData.Password = cb.Ask(tr("Password"), tr("Password:"), false);
      if (FData.Password.isNull())
      {
        error = tr("Authentication canceled.");
        return false;
      }
    }
    cb.Progress(tr("Authenticating..."));
    CURLcode rc = connectProbe();
    if (FTls && (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE))
    {
      // Certyfikat niezaufany (np. samopodpisany): z pamięci (FtpsCertificates) albo okno z danymi
      const TlsCertificate c = certificate();
      FCert = c;
      if (!TlsCert::confirm(TlsCert::FtpsStorage, QString("%1:%2").arg(d.HostName).arg(d.PortNumber), c, cb))
      {
        error = tr("Host key wasn't verified!");
        return false;
      }
      FInsecure = true;
      FPinned = c.PinnedKey;
      rc = connectProbe();
    }
    if (rc != CURLE_OK)
    {
      error = connectError(rc);
      return false;
    }
    char * entry = nullptr;
    curl_easy_getinfo(FCurl, CURLINFO_FTP_ENTRY_PATH, &entry);
    FHome = entry ? QString::fromUtf8(entry) : QStringLiteral("/");
    if (FHome.isEmpty() || !FHome.startsWith('/'))
      FHome = "/";
    FConnected = true;
    cb.Progress(tr("Reading remote directory..."));
    return true;
  }

  void close() override { FConnected = false; }
  bool isConnected() const override { return FConnected; }
  QString homeDirectory() override { return FHome; }
  QString protocolName() const override { return FTls ? "FTPS" : "FTP"; }
  SessionInfo sessionInfo() override
  {
    SessionInfo i;
    i.SecurityProtocol = FTls ? QStringLiteral("TLS") : QString();
    i.ModeChanging = i.AnyCommand = i.NativeTextMode = true;
    i.CertSha256 = FCert.Sha256;
    i.CertSha1 = FCert.Sha1;
    i.CertText = FCert.Sha256.isEmpty() ? QString() : TlsCert::text(FCert);
    return i;
  }
  bool isEncrypted() const override { return FTls; }
  QString lastError() const override { return FError; }
  void beginOperation() override { FCache.clear(); }

  bool list(const QString & dir, QVector<RemoteEntry> & out) override
  {
    if (!listFromServer(dir, out))
      return false;
    FCache.insert(dir, out);
    return true;
  }

  bool listFromServer(const QString & dir, QVector<RemoteEntry> & out)
  {
    QByteArray data;
    bool ok = false;
    if (FMlsd != 0)
    {
      ok = perform(url(dir, true), "MLSD", &data);
      if (ok) FMlsd = 1;
      else if (FMlsd == -1 && FLastCode >= 500 && FLastCode < 600) FMlsd = 0;   // serwer nie zna MLSD
      else if (!ok && FMlsd == 1) return false;
    }
    if (!ok)
    {
      data.clear();
      // "LIST -a" pokazuje ukryte pliki (jak opcja "Use -a with LIST" w WinSCP); jeśli serwer jej nie zna – LIST
      ok = (FListAll != 1 && perform(url(dir, true), "LIST -a", &data)) || perform(url(dir, true), "LIST", &data);
      if (!ok)
        return false;
      parseList(data, out);
    }
    else
      parseMlsd(data, out);
    // Dowiązania z LIST: katalog, jeśli da się do niego wejść
    for (RemoteEntry & e : out)
      if (e.IsLink && !e.IsDir)
        e.IsDir = perform(url(FileSystem::join(dir, e.Name), true), nullptr, nullptr, true);
    return true;
  }

  bool stat(const QString & path, RemoteStat & st) override
  {
    if (path == "/")
    {
      st = RemoteStat();
      st.IsDir = true;
      return true;
    }
    // Wpis z listingu katalogu nadrzędnego (FTP nie ma ogólnego "stat")
    const QString parent = FileSystem::parentOf(path);
    const QString name = path.mid(path.lastIndexOf('/') + 1);
    if (!FCache.contains(parent))
    {
      QVector<RemoteEntry> entries;
      if (!list(parent, entries))
        return false;
    }
    for (const RemoteEntry & e : std::as_const(FCache[parent]))
      if (e.Name == name)
      {
        st.IsDir = e.IsDir;
        st.IsLink = e.IsLink;
        st.Size = e.Size;
        st.MTime = e.MTime;
        st.MTimePrecision = e.MTimePrecision;
        st.Mode = e.Mode;
        if (!st.IsDir && st.MTimePrecision > 0)
          preciseTime(path, st);
        return true;
      }
    FError = tr("No such file or directory.");
    return false;
  }
  bool lstat(const QString & path, RemoteStat & st) override
  {
    if (!stat(path, st))
      return false;
    if (st.IsLink)
      st.IsDir = false;
    return true;
  }

  bool mkdir(const QString & path, int mode) override
  {
    if (!quote({"MKD " + path}, FileSystem::parentOf(path)))
      return false;
    RemoteEntry e;
    e.IsDir = true;
    e.Mode = mode < 0 ? 0755 : quint32(mode);
    cacheUpdate(path, &e);
    if (mode >= 0)
      chmod(path, quint32(mode));
    return true;
  }
  bool rmdir(const QString & path) override { return quote({"RMD " + path}, FileSystem::parentOf(path)) && cacheUpdate(path, nullptr); }
  bool unlink(const QString & path) override { return quote({"DELE " + path}, FileSystem::parentOf(path)) && cacheUpdate(path, nullptr); }
  bool rename(const QString & from, const QString & to) override
  {
    if (!quote({"RNFR " + from, "RNTO " + to}, FileSystem::parentOf(from)))
      return false;
    RemoteEntry moved;
    bool found = false;
    for (const RemoteEntry & e : std::as_const(FCache[FileSystem::parentOf(from)]))
      if (e.Name == from.mid(from.lastIndexOf('/') + 1)) { moved = e; found = true; }
    cacheUpdate(from, nullptr);
    if (found)
      cacheUpdate(to, &moved);
    else
      FCache.remove(FileSystem::parentOf(to));
    return true;
  }
  bool chmod(const QString & path, quint32 mode) override
  {
    return quote({QString("SITE CHMOD %1 %2").arg(mode, 3, 8, QChar('0')).arg(path)}, FileSystem::parentOf(path));
  }
  bool setModificationTime(const QString & path, qint64 mtime) override
  {
    const QString t = QDateTime::fromSecsSinceEpoch(mtime, QTimeZone::UTC).toString("yyyyMMddHHmmss");
    // MFMT (standard), a gdy serwer go nie zna – "MDTM czas ścieżka" (vsftpd z mdtm_write)
    // MFMT (standard); serwer bez niego (vsftpd) zapamiętany – od razu "MDTM czas ścieżka"
    bool ok = false;
    if (FMfmt != 0)
    {
      ok = quote({"MFMT " + t + " " + path}, FileSystem::parentOf(path));
      if (!ok && FLastCode >= 500 && FLastCode < 510)
        FMfmt = 0;
      else if (ok)
        FMfmt = 1;
    }
    if (!ok && FMfmt != 1)
      ok = quote({"MDTM " + t + " " + path}, FileSystem::parentOf(path));
    if (!ok)
      return false;
    for (RemoteEntry & e : FCache[FileSystem::parentOf(path)])
      if (e.Name == path.mid(path.lastIndexOf('/') + 1)) { e.MTime = mtime; e.MTimePrecision = 0; }
    return true;
  }

  bool canResume(bool) const override { return true; }

  IoResult upload(const QString & localFile, const QString & remoteFile, qint64 size, quint32, qint64,
                  const Progress & progress, qint64 offset) override
  {
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly) || (offset > 0 && !in.seek(offset)))
    {
      FError = in.errorString();
      return IoFailed;
    }
    Transfer t{&in, progress, 0, false};
    prepare(url(remoteFile, false));
    curl_easy_setopt(FCurl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(FCurl, CURLOPT_INFILESIZE_LARGE, curl_off_t(size - offset));
    if (offset > 0)
      curl_easy_setopt(FCurl, CURLOPT_APPEND, 1L);   // APPE – dopisanie reszty do .filepart
    curl_easy_setopt(FCurl, CURLOPT_READFUNCTION, &readCallback);
    curl_easy_setopt(FCurl, CURLOPT_READDATA, &t);
    setProgress(t, true);
    const IoResult r = finishTransfer(curl_easy_perform(FCurl), t);
    RemoteEntry e;
    e.Size = size;
    e.Mode = 0644;
    e.MTime = QDateTime::currentSecsSinceEpoch();
    cacheUpdate(remoteFile, r == IoOk ? &e : nullptr);
    return r;
  }

  IoResult download(const QString & remoteFile, const QString & localFile, qint64, const Progress & progress,
                    qint64 offset) override
  {
    QFile out(localFile);
    if (!out.open(offset > 0 ? QIODevice::WriteOnly | QIODevice::Append : QIODevice::WriteOnly | QIODevice::Truncate))
    {
      FError = out.errorString();
      return IoFailed;
    }
    Transfer t{&out, progress, 0, false};
    prepare(url(remoteFile, false));
    if (offset > 0)
      curl_easy_setopt(FCurl, CURLOPT_RESUME_FROM_LARGE, curl_off_t(offset));   // REST
    curl_easy_setopt(FCurl, CURLOPT_WRITEFUNCTION, &fileWriteCallback);
    curl_easy_setopt(FCurl, CURLOPT_WRITEDATA, &t);
    setProgress(t, false);
    return finishTransfer(curl_easy_perform(FCurl), t);
  }

private:
  struct Transfer
  {
    QFile * File;
    Progress Callback;
    curl_off_t Reported;
    bool Canceled;
  };

  // Zapamiętany listing katalogu nadrzędnego: wstaw/zastąp (e) albo usuń (nullptr) wpis
  bool cacheUpdate(const QString & path, const RemoteEntry * e)
  {
    const QString parent = FileSystem::parentOf(path);
    if (!FCache.contains(parent))
      return true;
    const QString name = path.mid(path.lastIndexOf('/') + 1);
    QVector<RemoteEntry> & v = FCache[parent];
    v.erase(std::remove_if(v.begin(), v.end(), [&](const RemoteEntry & x) { return x.Name == name; }), v.end());
    if (e)
    {
      RemoteEntry n = *e;
      n.Name = name;
      v.append(n);
    }
    return true;
  }

  // Ścieżka bezwzględna: "%2F" na początku każe curl zacząć od katalogu głównego serwera
  QString url(const QString & path, bool dir) const
  {
    QString u = FBase + "/%2F";
    for (const QString & seg : path.split('/', Qt::SkipEmptyParts))
      u += '/' + QString::fromLatin1(QUrl::toPercentEncoding(seg));
    if (dir)
      u += '/';
    return u;
  }

  void prepare(const QString & address)
  {
    curl_easy_reset(FCurl);   // połączenie sterujące zostaje w pamięci podręcznej uchwytu
    FUrl = address.toUtf8();
    curl_easy_setopt(FCurl, CURLOPT_URL, FUrl.constData());
    FUser = FData.UserName.toUtf8();
    FPass = (FData.UserName == "anonymous" && FData.Password.isEmpty()) ? QByteArray("anonymous@example.com")
                                                                        : FData.Password.toUtf8();
    curl_easy_setopt(FCurl, CURLOPT_USERNAME, FUser.constData());
    curl_easy_setopt(FCurl, CURLOPT_PASSWORD, FPass.constData());
    curlApplySession(FCurl, FData, FTls, true);
    if (!FData.optionBool("FtpPasvMode", true))
    {
      // Tryb aktywny (PORT/EPRT): adres zewnętrzny i zakres portów z Preferencje > Sieć
      // (CURLOPT_FTPPORT: "adres[:port-port]", "-" = adres domyślny)
      // ("-" nie łączy się z zakresem portów – wtedy sam zakres, adres domyślny)
      QString port = config().ExternalIpAddress.trimmed();
      if (config().LocalPortNumberMin > 0 && config().LocalPortNumberMax >= config().LocalPortNumberMin)
        port += QString(":%1-%2").arg(config().LocalPortNumberMin).arg(config().LocalPortNumberMax);
      if (port.isEmpty())
        port = "-";
      FFtpPort = port.toUtf8();
      curl_easy_setopt(FCurl, CURLOPT_FTPPORT, FFtpPort.constData());
    }
    if (const QString account = FData.option("FtpAccount"); !account.isEmpty())
      curl_easy_setopt(FCurl, CURLOPT_FTP_ACCOUNT, account.toUtf8().constData());
    curl_easy_setopt(FCurl, CURLOPT_FTP_FILEMETHOD, long(CURLFTPMETHOD_SINGLECWD));
    curl_easy_setopt(FCurl, CURLOPT_TRANSFERTEXT, 0L);   // tryb binarny (TransferMode = tmBinary)
    if (FTls)
    {
      curl_easy_setopt(FCurl, CURLOPT_USE_SSL, long(CURLUSESSL_ALL));
      curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYPEER, FInsecure ? 0L : 1L);
      curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYHOST, FInsecure ? 0L : 2L);
      if (!FPinned.isEmpty())
        curl_easy_setopt(FCurl, CURLOPT_PINNEDPUBLICKEY, FPinned.constData());
    }
    // Odpowiedzi serwera (do komunikatów błędów jak w WinSCP)
    FResponses.clear();
    FLastResponse.clear();
    curl_easy_setopt(FCurl, CURLOPT_DEBUGFUNCTION, &debugCallback);
    curl_easy_setopt(FCurl, CURLOPT_DEBUGDATA, this);
    curl_easy_setopt(FCurl, CURLOPT_VERBOSE, 1L);
  }

  // Polecenie na kanale danych (MLSD/LIST) albo – przy noBody – samo wejście do katalogu
  bool perform(const QString & address, const char * customRequest, QByteArray * data, bool noBody = false)
  {
    prepare(address);
    if (customRequest)
    {
      FCustom = customRequest;
      curl_easy_setopt(FCurl, CURLOPT_CUSTOMREQUEST, FCustom.constData());
    }
    if (noBody)
      curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
    if (data)
    {
      curl_easy_setopt(FCurl, CURLOPT_WRITEFUNCTION, &bufferWriteCallback);
      curl_easy_setopt(FCurl, CURLOPT_WRITEDATA, data);
    }
    const CURLcode rc = curl_easy_perform(FCurl);
    return check(rc);
  }

  // Polecenia z prefiksem "*": nieudane polecenie nie zrywa połączenia sterującego (bez tego curl
  // rozłącza się po każdej odpowiedzi 4xx/5xx i następne polecenie zaczyna od logowania);
  // wynik każdego polecenia z jego odpowiedzi (debugCallback)
  // dir: katalog, z którego wysłać polecenia – ten sam co przy przesyłaniu pliku, więc curl nie
  // przechodzi między katalogami (CWD) przy każdym pliku; ścieżki w poleceniach są bezwzględne
  bool quote(const QStringList & commands, const QString & dir = QString())
  {
    prepare(dir.isEmpty() ? FBase + "/" : url(dir, true));
    curl_slist * list = nullptr;
    for (const QString & c : commands)
      list = curl_slist_append(list, ("*" + c).toUtf8().constData());
    curl_easy_setopt(FCurl, CURLOPT_QUOTE, list);
    curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
    FCommandResults.clear();
    const CURLcode rc = curl_easy_perform(FCurl);
    curl_slist_free_all(list);
    if (!check(rc))
      return false;
    for (const QString & c : commands)
    {
      const auto it = std::find_if(FCommandResults.cbegin(), FCommandResults.cend(),
                                   [&](const QPair<QString, QString> & r) { return r.first == c; });
      if (it == FCommandResults.cend())
        continue;
      const int code = it->second.left(3).toInt();
      FLastCode = code;
      if (code >= 400)
      {
        FLastResponse = it->second;
        FError = it->second;
        return false;
      }
    }
    return true;
  }

  // Konsola na FTP (TFTPFileSystem::AnyCommand): polecenie wysyłane bez zmian, wynik = odpowiedź serwera
  bool canExecute() const override { return true; }
  int execute(QString & dir, const QString & command, QString & output) override
  {
    FCaptureCommand = command.trimmed();
    FCaptured.clear();
    const bool ok = quote({FCaptureCommand}, dir);
    FCaptureCommand.clear();
    output = FCaptured.join('\n');
    if (!ok && FCaptured.isEmpty())
      return -1;
    return FLastCode >= 400 ? 1 : 0;
  }

  bool check(CURLcode rc)
  {
    long code = 0;
    curl_easy_getinfo(FCurl, CURLINFO_RESPONSE_CODE, &code);
    FLastCode = int(code);
    if (rc == CURLE_OK)
    {
      FError.clear();
      return true;
    }
    if (rc == CURLE_COULDNT_CONNECT || rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_SEND_ERROR ||
        rc == CURLE_RECV_ERROR)
      FConnected = false;
    // Jak WinSCP: odpowiedź serwera, np. "550 Permission denied."
    FError = FLastResponse.isEmpty() ? QString::fromUtf8(curl_easy_strerror(rc)) : FLastResponse;
    return false;
  }

  CURLcode connectProbe()
  {
    prepare(FBase + "/");
    curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
    const CURLcode rc = curl_easy_perform(FCurl);
    check(rc);
    return rc;
  }

  QString connectError(CURLcode rc) const
  {
    switch (rc)
    {
      case CURLE_COULDNT_RESOLVE_HOST: return tr("Host \"%1\" does not exist.").arg(FData.HostName);
      case CURLE_COULDNT_CONNECT: return tr("Network error: Connection to \"%1\" refused.").arg(FData.HostName);
      case CURLE_OPERATION_TIMEDOUT: return tr("Network error: Connection to \"%1\" timed out.").arg(FData.HostName);
      case CURLE_LOGIN_DENIED: return tr("Access denied.") + "\n\n" + FLastResponse;
      default: return QString::fromUtf8(curl_easy_strerror(rc)) + (FLastResponse.isEmpty() ? "" : "\n\n" + FLastResponse);
    }
  }

  // Certyfikat serwera (połączenie próbne bez weryfikacji, CURLOPT_CERTINFO)
  TlsCertificate certificate()
  {
    long verifyResult = 0;
    curl_easy_getinfo(FCurl, CURLINFO_SSL_VERIFYRESULT, &verifyResult);   // z nieudanej próby
    prepare(FBase + "/");
    curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(FCurl, CURLOPT_CERTINFO, 1L);
    curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
    curl_easy_perform(FCurl);
    return TlsCert::fromCurl(FCurl, verifyResult, FData.HostName);
  }

  // MDTM daje czas z dokładnością do sekundy (LIST tylko do minuty)
  void preciseTime(const QString & path, RemoteStat & st)
  {
    if (quote({"MDTM " + path}, FileSystem::parentOf(path)))
    {
      static const QRegularExpression re("^213 (\\d{14})");
      for (const QString & r : std::as_const(FResponses))
      {
        const auto m = re.match(r);
        if (m.hasMatch())
        {
          const QDateTime t = QDateTime::fromString(m.captured(1), "yyyyMMddHHmmss");
          if (t.isValid())
          {
            st.MTime = QDateTime(t.date(), t.time(), QTimeZone::UTC).toSecsSinceEpoch();
            st.MTimePrecision = 0;
          }
        }
      }
    }
  }

  void parseMlsd(const QByteArray & data, QVector<RemoteEntry> & out)
  {
    for (const QString & line : QString::fromUtf8(data).split(QRegularExpression("\r?\n"), Qt::SkipEmptyParts))
    {
      const int sp = line.indexOf(' ');
      if (sp < 0) continue;
      RemoteEntry e;
      e.Name = line.mid(sp + 1);
      QString type;
      for (const QString & fact : line.left(sp).split(';', Qt::SkipEmptyParts))
      {
        const QString key = fact.section('=', 0, 0).toLower();
        const QString value = fact.section('=', 1);
        if (key == "type") type = value.toLower();
        else if (key == "size") e.Size = value.toLongLong();
        else if (key == "modify")
        {
          const QDateTime t = QDateTime::fromString(value.left(14), "yyyyMMddHHmmss");
          e.MTime = QDateTime(t.date(), t.time(), QTimeZone::UTC).toSecsSinceEpoch();
        }
        else if (key == "unix.mode") e.Mode = value.toUInt(nullptr, 8);
        else if (key == "unix.owner" || key == "unix.ownername") e.Owner = value;
        else if (key == "unix.group" || key == "unix.groupname") e.Group = value;
      }
      if (type == "cdir" || type == "pdir" || e.Name == "." || e.Name == "..")
        continue;
      e.IsDir = type == "dir";
      e.IsLink = type.startsWith("os.unix=symlink") || type.startsWith("os.unix=slink");
      out.append(e);
    }
  }

  // Format Unix z LIST: "drwxr-xr-x 2 1000 1000 4096 Nov 23 22:32 nazwa" (czas UTC przy use_localtime=NO)
  void parseList(const QByteArray & data, QVector<RemoteEntry> & out)
  {
    static const QRegularExpression re(
      R"(^([-dlcbps][-rwxsStT]{9})[.+@]?\s+\d+\s+(\S+)\s+(\S+)\s+(\d+)\s+(\w{3})\s+(\d{1,2})\s+(\d{1,2}:\d{2}|\d{4})\s(.*)$)");
    static const QStringList months = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    const QDate today = QDateTime::currentDateTimeUtc().date();
    for (const QString & line : QString::fromUtf8(data).split(QRegularExpression("\r?\n"), Qt::SkipEmptyParts))
    {
      const auto m = re.match(line);
      if (!m.hasMatch())
        continue;
      RemoteEntry e;
      const QString rights = m.captured(1);
      QString name = m.captured(8);
      e.IsDir = rights[0] == 'd';
      e.IsLink = rights[0] == 'l';
      if (e.IsLink && name.contains(" -> "))
      {
        e.LinkTarget = name.section(" -> ", 1);
        name = name.section(" -> ", 0, 0);
      }
      if (name == "." || name == "..")
        continue;
      e.Name = name;
      e.Owner = m.captured(2);
      e.Group = m.captured(3);
      e.Size = m.captured(4).toLongLong();
      for (int i = 0; i < 9; ++i)
        if (rights[i + 1] != '-' && rights[i + 1] != 'S' && rights[i + 1] != 'T')
          e.Mode |= 0400u >> i;
      const int month = int(months.indexOf(m.captured(5).toLower())) + 1;
      const int day = m.captured(6).toInt();
      const QString tm = m.captured(7);
      QDateTime t;
      if (tm.contains(':'))
      {
        // Bez roku: ostatnie pół roku; data "w przyszłości" oznacza ubiegły rok
        int year = today.year();
        if (QDate(year, month, day) > today.addDays(1))
          --year;
        t = QDateTime(QDate(year, month, day), QTime::fromString(tm.rightJustified(5, '0'), "HH:mm"), QTimeZone::UTC);
        e.MTimePrecision = 1;
      }
      else
      {
        t = QDateTime(QDate(tm.toInt(), month, day), QTime(0, 0), QTimeZone::UTC);
        e.MTimePrecision = 2;
      }
      e.MTime = t.toSecsSinceEpoch();
      out.append(e);
    }
  }

  void setProgress(Transfer & t, bool upload)
  {
    curl_easy_setopt(FCurl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(FCurl, CURLOPT_XFERINFOFUNCTION, upload ? &uploadProgress : &downloadProgress);
    curl_easy_setopt(FCurl, CURLOPT_XFERINFODATA, &t);
  }

  IoResult finishTransfer(CURLcode rc, Transfer & t)
  {
    if (t.Canceled || rc == CURLE_ABORTED_BY_CALLBACK)
    {
      FError.clear();
      return IoCanceled;
    }
    return check(rc) ? IoOk : IoFailed;
  }

  static size_t bufferWriteCallback(char * ptr, size_t size, size_t n, void * data)
  {
    static_cast<QByteArray *>(data)->append(ptr, qsizetype(size * n));
    return size * n;
  }
  static size_t fileWriteCallback(char * ptr, size_t size, size_t n, void * data)
  {
    auto * t = static_cast<Transfer *>(data);
    return t->File->write(ptr, qint64(size * n)) == qint64(size * n) ? size * n : 0;
  }
  static size_t readCallback(char * ptr, size_t size, size_t n, void * data)
  {
    auto * t = static_cast<Transfer *>(data);
    const qint64 r = t->File->read(ptr, qint64(size * n));
    return r < 0 ? CURL_READFUNC_ABORT : size_t(r);
  }
  static int report(Transfer * t, curl_off_t now)
  {
    if (now > t->Reported)
    {
      const qint64 delta = qint64(now - t->Reported);
      t->Reported = now;
      if (!t->Callback(delta))
      {
        t->Canceled = true;
        return 1;   // przerywa transfer
      }
    }
    return 0;
  }
  static int uploadProgress(void * data, curl_off_t, curl_off_t, curl_off_t, curl_off_t ulnow)
  {
    return report(static_cast<Transfer *>(data), ulnow);
  }
  static int downloadProgress(void * data, curl_off_t, curl_off_t dlnow, curl_off_t, curl_off_t)
  {
    return report(static_cast<Transfer *>(data), dlnow);
  }
  static int debugCallback(CURL *, curl_infotype type, char * text, size_t size, void * data)
  {
    // Dziennik jak FileZilla/WinSCP: polecenia '>', odpowiedzi '<', komunikaty curl na poziomach Debug
    if (type == CURLINFO_HEADER_OUT)
    {
      QString cmd = QString::fromUtf8(text, qsizetype(size)).trimmed();
      static_cast<FtpBackend *>(data)->FPendingCommand = cmd;
      if (cmd.startsWith("PASS ", Qt::CaseInsensitive))
        cmd = "PASS " + (Log::channel().Log && Log::channel().Log->sensitive() ? cmd.mid(5) : QString("****"));
      Log::sent(cmd);
      return 0;
    }
    if (type == CURLINFO_TEXT && Log::level() >= 1)
      Log::message(QString::fromUtf8(text, qsizetype(size)).trimmed());
    if (type != CURLINFO_HEADER_IN)
      return 0;
    auto * self = static_cast<FtpBackend *>(data);
    const QString line = QString::fromUtf8(text, qsizetype(size)).trimmed();
    Log::received(line);
    if (!self->FCaptureCommand.isEmpty() && self->FPendingCommand == self->FCaptureCommand)
      self->FCaptured << line;
    // Odpowiedź końcowa ("226 …", nie "226-…") na ostatnie wysłane polecenie
    if (!self->FPendingCommand.isEmpty() && line.size() >= 4 && line[3] == ' ')
    {
      self->FCommandResults.append({self->FPendingCommand, line});
      self->FPendingCommand.clear();
    }
    self->FResponses << line;
    if (line.size() > 3 && (line[0] == '4' || line[0] == '5'))
      self->FLastResponse = line;
    return 0;
  }

  CURL * FCurl = nullptr;
  SessionData FData;
  QString FBase, FHome, FError, FLastResponse;
  QStringList FResponses;
  QByteArray FUrl, FUser, FPass, FCustom, FPinned, FFtpPort;
  bool FTls = false, FImplicit = false, FInsecure = false, FConnected = false;
  TlsCertificate FCert;   // certyfikat serwera, gdy był sprawdzany (okno informacji o serwerze)
  int FMlsd = -1;   // -1 nieznane, 0 brak, 1 obsługiwane
  int FMfmt = -1;   // jak wyżej, dla MFMT
  QString FPendingCommand;
  QString FCaptureCommand;   // execute(): zbierane linie odpowiedzi na to polecenie
  QStringList FCaptured;
  QList<QPair<QString, QString>> FCommandResults;   // polecenie -> odpowiedź (bieżące żądanie)
  int FListAll = 2;
  int FLastCode = 0;
  QHash<QString, QVector<RemoteEntry>> FCache;   // listingi katalogów w bieżącej operacji
};

} // namespace

std::unique_ptr<RemoteBackend> createFtpBackend()
{
  return std::make_unique<FtpBackend>();
}

#endif
