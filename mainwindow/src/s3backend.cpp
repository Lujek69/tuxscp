// SPDX-License-Identifier: GPL-3.0-or-later
// Amazon S3 i zgodne serwery przez libcurl z podpisem AWS SigV4 (odpowiednik TS3FileSystem, który
// w WinSCP korzysta z biblioteki libs3). Ścieżka "/" to lista kubełków, "/kubełek/a/b" – obiekt
// "a/b". Katalogi to wspólne prefiksy (delimiter "/") albo puste obiekty "katalog/", jak w WinSCP.
// Czas modyfikacji w metadanych x-amz-meta-mtime (zgodnie z rclone i s3cmd).
#include "backend.h"
#include "filesystem.h"
#include "httpsession.h"

#ifndef HAVE_LIBCURL
std::unique_ptr<RemoteBackend> createS3Backend() { return nullptr; }
#else

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <QXmlStreamReader>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

const char * DefaultRegion = "us-east-1";   // S3DefaultRegion w WinSCP

struct S3Path
{
  QString Bucket;
  QString Key;   // bez początkowego "/"; pusty = sam kubełek
};

class S3Backend : public RemoteBackend
{
public:
  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    FData = d;
    FTls = d.Ftps != 0;
    FBase = QString("%1://%2:%3").arg(FTls ? "https" : "http", d.HostName).arg(d.PortNumber);
    cb.Progress(tr("Connecting to host..."));
    if (FData.UserName.isEmpty())
    {
      FData.UserName = cb.Ask(tr("Access key ID"), tr("&Access key ID:"), true);
      if (FData.UserName.isEmpty())
      {
        error = tr("Authentication canceled.");
        return false;
      }
    }
    if (FData.Password.isEmpty())
    {
      FData.Password = cb.Ask(tr("Secret access key"), tr("&Secret access key:"), false);
      if (FData.Password.isNull())
      {
        error = tr("Authentication canceled.");
        return false;
      }
    }
    FHttp.setCredentials(FData.UserName, FData.Password);
    FHttp.setSession(FData);
    cb.Progress(tr("Authenticating..."));
    HttpSession::Response r = send("GET", {}, {});   // ListBuckets
    if (FTls && HttpSession::isCertificateError(r.Code))
    {
      // Certyfikat niezaufany: z pamięci (HttpsCertificates) albo okno z jego danymi, jak w WinSCP
      const TlsCertificate c = FHttp.certificate(FBase + "/", d.HostName);
      FCert = c;
      if (!TlsCert::confirm(TlsCert::HttpsStorage, QString("%1:%2").arg(d.HostName).arg(d.PortNumber), c, cb))
      {
        error = tr("Host key wasn't verified!");
        return false;
      }
      FHttp.trustCertificate(c.PinnedKey);
      r = send("GET", {}, {});
    }
    if (r.Code != CURLE_OK || r.Status != 200)
    {
      error = connectError(r);
      return false;
    }
    FHome = d.RemoteDirectory.isEmpty() ? QStringLiteral("/") : d.RemoteDirectory;
    FConnected = true;
    cb.Progress(tr("Reading remote directory..."));
    return true;
  }

  void close() override { FConnected = false; }
  bool isConnected() const override { return FConnected; }
  QString homeDirectory() override { return FHome; }
  QString protocolName() const override { return "S3"; }
  SessionInfo sessionInfo() override
  {
    SessionInfo i;
    i.RemoteCopy = true;
    i.SecurityProtocol = FBase.startsWith("https") ? QStringLiteral("TLS") : QString();
    i.CertSha256 = FCert.Sha256;
    i.CertSha1 = FCert.Sha1;
    i.CertText = FCert.Sha256.isEmpty() ? QString() : TlsCert::text(FCert);
    return i;
  }
  bool isEncrypted() const override { return FTls; }
  QString lastError() const override { return FError; }

  bool list(const QString & dir, QVector<RemoteEntry> & out) override
  {
    const S3Path p = split(dir);
    if (p.Bucket.isEmpty())
      return listBuckets(out);
    const QString prefix = p.Key.isEmpty() ? QString() : p.Key + '/';
    QString token;
    bool any = false;
    do
    {
      QList<QPair<QString, QString>> q = {{"list-type", "2"}, {"delimiter", "/"}};
      if (!prefix.isEmpty()) q.append({"prefix", prefix});
      if (!token.isEmpty()) q.append({"continuation-token", token});
      const HttpSession::Response r = send("GET", {p.Bucket, {}}, q);
      if (!check(r, {200}))
        return false;
      token = parseListing(r.Body, prefix, out, any);
    } while (!token.isEmpty());
    // Prefiks bez żadnego obiektu = katalog nie istnieje (S3 zwraca wtedy pustą listę)
    if (!any && !p.Key.isEmpty())
    {
      FError = tr("No such file or directory.");
      return false;
    }
    return true;
  }

  bool stat(const QString & path, RemoteStat & st) override
  {
    st = RemoteStat();
    const S3Path p = split(path);
    if (p.Bucket.isEmpty())
    {
      st.IsDir = true;
      return true;
    }
    if (p.Key.isEmpty())
    {
      const HttpSession::Response r = send("HEAD", p, {});
      st.IsDir = true;
      return check(r, {200});
    }
    const HttpSession::Response r = send("HEAD", p, {});
    if (r.Code == CURLE_OK && r.Status == 200)
    {
      st.Size = r.header("content-length").toLongLong();
      st.MTime = modificationTime(r.header("x-amz-meta-mtime"), r.header("last-modified"));
      return true;
    }
    if (r.Status != 404)
      return check(r, {200});
    // Katalog: istnieje choć jeden obiekt z prefiksem "klucz/"
    const HttpSession::Response l =
      send("GET", {p.Bucket, {}}, {{"list-type", "2"}, {"prefix", p.Key + '/'}, {"max-keys", "1"}});
    if (!check(l, {200}))
      return false;
    if (!l.Body.contains("<Contents>"))   // bez ogranicznika każdy obiekt pod prefiksem jest w Contents
    {
      FError = tr("No such file or directory.");
      return false;
    }
    st.IsDir = true;
    return true;
  }
  bool lstat(const QString & path, RemoteStat & st) override { return stat(path, st); }

  bool mkdir(const QString & path, int) override
  {
    const S3Path p = split(path);
    if (p.Key.isEmpty())   // w katalogu głównym: nowy kubełek
      return check(send("PUT", p, {}), {200});
    RemoteStat st;
    if (stat(path, st))
    {
      FError = tr("File or folder '%1' already exists.").arg(path.section('/', -1));
      return false;
    }
    return check(send("PUT", {p.Bucket, p.Key + '/'}, {}, {}, QByteArray("")), {200});
  }
  bool rmdir(const QString & path) override
  {
    const S3Path p = split(path);
    if (p.Key.isEmpty())
      return check(send("DELETE", p, {}), {200, 204});
    return check(send("DELETE", {p.Bucket, p.Key + '/'}, {}), {200, 204});   // pusty obiekt katalogu
  }
  bool unlink(const QString & path) override { return check(send("DELETE", split(path), {}), {200, 204}); }

  bool rename(const QString & from, const QString & to) override
  {
    const S3Path a = split(from), b = split(to);
    if (a.Key.isEmpty() || b.Key.isEmpty())
    {
      FError = tr("The server does not support the operation.");   // kubełków nie da się przemianować
      return false;
    }
    RemoteStat st;
    if (!stat(from, st))
      return false;
    if (!st.IsDir)
      return copyObject(a, b, {}) && check(send("DELETE", a, {}), {200, 204});
    // Katalog: każdy obiekt z prefiksem (bez ogranicznika) – kopia i usunięcie
    QStringList keys;
    if (!listKeys(a.Bucket, a.Key + '/', keys))
      return false;
    for (const QString & k : std::as_const(keys))
    {
      const S3Path src{a.Bucket, k}, dst{b.Bucket, b.Key + '/' + k.mid(a.Key.size() + 1)};
      if (!copyObject(src, dst, {}) || !check(send("DELETE", src, {}), {200, 204}))
        return false;
    }
    return true;
  }
  bool canCopy() const override { return true; }
  bool copyFile(const QString & from, const QString & to) override
  {
    const S3Path a = split(from), b = split(to);
    if (a.Key.isEmpty() || b.Key.isEmpty())
    {
      FError = tr("The server does not support the operation.");
      return false;
    }
    RemoteStat st;
    if (!stat(from, st))
      return false;
    if (!st.IsDir)
      return copyObject(a, b, {});
    QStringList keys;
    if (!listKeys(a.Bucket, a.Key + '/', keys))
      return false;
    if (!copyObject({a.Bucket, a.Key + '/'}, {b.Bucket, b.Key + '/'}, {}))   // znacznik katalogu (może nie istnieć)
      FError.clear();
    for (const QString & k : std::as_const(keys))
      if (!copyObject({a.Bucket, k}, {b.Bucket, b.Key + '/' + k.mid(a.Key.size() + 1)}, {}))
        return false;
    return true;
  }
  bool chmod(const QString &, quint32) override
  {
    FError = tr("The server does not support the operation.");
    return false;
  }
  bool setModificationTime(const QString & path, qint64 mtime) override
  {
    // Kopia obiektu na siebie z nowymi metadanymi (x-amz-metadata-directive: REPLACE)
    const S3Path p = split(path);
    if (p.Key.isEmpty())
      return true;
    RemoteStat st;
    if (!stat(path, st))
      return false;
    if (st.IsDir)
      return true;
    return copyObject(p, p, {"x-amz-metadata-directive: REPLACE", "x-amz-meta-mtime: " + QByteArray::number(mtime)});
  }

  IoResult upload(const QString & localFile, const QString & remoteFile, qint64 size, quint32, qint64 mtime,
                  const Progress & progress, qint64) override
  {
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly))
    {
      FError = in.errorString();
      return IoFailed;
    }
    if (size > MultipartThreshold)
      return uploadMultipart(in, split(remoteFile), size, mtime, progress);
    HttpSession::Request q = request("PUT", split(remoteFile), {});
    q.UploadFile = &in;
    q.UploadSize = size;
    q.Progress = progress;
    if (mtime > 0)
      q.Headers << "x-amz-meta-mtime: " + QByteArray::number(mtime);
    const HttpSession::Response r = perform(q, split(remoteFile).Bucket);
    if (r.Canceled)
      return IoCanceled;
    return check(r, {200}) ? IoOk : IoFailed;
  }

  // Pobieranie da się wznowić nagłówkiem Range; wysyłania (PUT) – nie
  bool canResume(bool upload) const override { return !upload; }

  IoResult download(const QString & remoteFile, const QString & localFile, qint64, const Progress & progress,
                    qint64 offset) override
  {
    QFile out(localFile);
    if (!out.open(offset > 0 ? QIODevice::WriteOnly | QIODevice::Append : QIODevice::WriteOnly | QIODevice::Truncate))
    {
      FError = out.errorString();
      return IoFailed;
    }
    HttpSession::Request q = request("GET", split(remoteFile), {});
    q.DownloadFile = &out;
    q.Progress = progress;
    if (offset > 0)
      q.Headers << "Range: bytes=" + QByteArray::number(offset) + "-";
    const HttpSession::Response r = perform(q, split(remoteFile).Bucket);
    if (r.Canceled)
      return IoCanceled;
    return check(r, {200, 206}) ? IoOk : IoFailed;
  }

private:
  static S3Path split(const QString & path)
  {
    const QString p = path.startsWith('/') ? path.mid(1) : path;
    S3Path r;
    r.Bucket = p.section('/', 0, 0);
    r.Key = p.section('/', 1);
    if (r.Key.endsWith('/'))
      r.Key.chop(1);
    return r;
  }

  // Wysyłanie wieloczęściowe (pliki powyżej 64 MB; S3 przyjmuje jednym PUT najwyżej 5 GB):
  // CreateMultipartUpload, UploadPart (min. 5 MB, najwyżej 10 000 części), Complete; przy błędzie Abort
  static constexpr qint64 MultipartThreshold = 64LL * 1024 * 1024;

  IoResult uploadMultipart(QFile & in, const S3Path & p, qint64 size, qint64 mtime, const Progress & progress)
  {
    QList<QByteArray> headers;
    if (mtime > 0)
      headers << "x-amz-meta-mtime: " + QByteArray::number(mtime);
    HttpSession::Response r = send("POST", p, {{"uploads", QString()}}, headers, QByteArray(""));
    if (!check(r, {200}))
      return IoFailed;
    QString uploadId;
    QXmlStreamReader x(r.Body);
    while (!x.atEnd())
      if (x.readNext() == QXmlStreamReader::StartElement && x.name() == u"UploadId")
        uploadId = x.readElementText();
    if (uploadId.isEmpty())
    {
      FError = errorMessage(r);
      return IoFailed;
    }
    const qint64 minPart = 16LL * 1024 * 1024;
    qint64 partSize = qMax(minPart, (size + 9999) / 10000);
    partSize = (partSize + 1024 * 1024 - 1) / (1024 * 1024) * (1024 * 1024);
    QByteArray complete = "<CompleteMultipartUpload>";
    IoResult result = IoOk;
    int part = 1;
    for (qint64 offset = 0; offset < size; offset += partSize, ++part)
    {
      HttpSession::Request q = request("PUT", p, {{"partNumber", QString::number(part)}, {"uploadId", uploadId}});
      q.UploadFile = &in;
      q.UploadOffset = offset;
      q.UploadSize = qMin(partSize, size - offset);
      q.Progress = progress;
      const HttpSession::Response pr = perform(q, p.Bucket);
      if (pr.Canceled) { result = IoCanceled; break; }
      if (!check(pr, {200})) { result = IoFailed; break; }
      complete += "<Part><PartNumber>" + QByteArray::number(part) + "</PartNumber><ETag>" +
                  QString::fromLatin1(pr.header("etag")).toHtmlEscaped().toLatin1() + "</ETag></Part>";
    }
    if (result == IoOk)
    {
      complete += "</CompleteMultipartUpload>";
      const HttpSession::Response c = send("POST", p, {{"uploadId", uploadId}}, {"Content-Type: application/xml"}, complete);
      // CompleteMultipartUpload potrafi zwrócić 200 z <Error> w treści
      if (!check(c, {200}) || c.Body.contains("<Error>"))
      {
        if (c.Body.contains("<Error>"))
          FError = errorMessage(c);
        result = IoFailed;
      }
    }
    if (result != IoOk)
    {
      const QString error = FError;
      send("DELETE", p, {{"uploadId", uploadId}});   // AbortMultipartUpload – części nie zostają na serwerze
      FError = error;
    }
    return result;
  }

  // Styl adresu (strona S3, S3UrlStyle): wirtualny host (kubełek.host/klucz, domyślny w WinSCP)
  // albo ścieżka (host/kubełek/klucz). Wirtualny host wymaga nazwy kubełka zgodnej z DNS i nazwy
  // hosta (nie adresu IP) – inaczej ścieżka.
  bool virtualHost(const QString & bucket) const
  {
    static const QRegularExpression dnsBucket("^[a-z0-9][a-z0-9-]{1,61}[a-z0-9]$");
    static const QRegularExpression ip(R"(^[0-9.]+$|:)");
    return FData.optionInt("S3UrlStyle", 0) == 0 && !ip.match(FData.HostName).hasMatch() &&
           dnsBucket.match(bucket).hasMatch();
  }

  QString url(const S3Path & p, const QList<QPair<QString, QString>> & query) const
  {
    QString u;
    if (!p.Bucket.isEmpty() && virtualHost(p.Bucket))
    {
      u = QString("%1://%2.%3:%4/").arg(FTls ? "https" : "http", p.Bucket, FData.HostName).arg(FData.PortNumber);
      u += QString::fromLatin1(QUrl::toPercentEncoding(p.Key, "/"));
    }
    else
    {
      u = FBase + '/';
      if (!p.Bucket.isEmpty())
      {
        u += QString::fromLatin1(QUrl::toPercentEncoding(p.Bucket));
        if (!p.Key.isEmpty())
          u += '/' + QString::fromLatin1(QUrl::toPercentEncoding(p.Key, "/"));
      }
    }
    QStringList parts;
    for (const auto & [k, v] : query)
      parts << QString::fromLatin1(QUrl::toPercentEncoding(k)) + '=' + QString::fromLatin1(QUrl::toPercentEncoding(v));
    if (!parts.isEmpty())
      u += '?' + parts.join('&');
    return u;
  }

  HttpSession::Request request(const QByteArray & method, const S3Path & p, const QList<QPair<QString, QString>> & query)
  {
    HttpSession::Request q;
    q.Method = method;
    q.Url = url(p, query);
    // Poświadczenia tymczasowe (STS) i kubełki "requester pays" (strona S3)
    if (const QString token = FData.option("S3SessionToken").trimmed(); !token.isEmpty())
      q.Headers << "x-amz-security-token: " + token.toUtf8();
    if (FData.optionBool("S3RequesterPays", false))
      q.Headers << "x-amz-request-payer: requester";
    return q;
  }

  // Podpis zależy od regionu kubełka; gdy serwer wskaże inny (x-amz-bucket-region), powtórz
  HttpSession::Response perform(HttpSession::Request & q, const QString & bucket)
  {
    const QString def = FData.option("S3DefaultRegion").trimmed();
    const QString region = FRegions.value(bucket, def.isEmpty() ? QString::fromLatin1(DefaultRegion) : def);
    FHttp.setAwsSigV4(QString("aws:amz:%1:s3").arg(region));
    HttpSession::Response r = FHttp.perform(q);
    const QString hinted = QString::fromLatin1(r.header("x-amz-bucket-region"));
    if (!bucket.isEmpty() && !hinted.isEmpty() && hinted != region && (r.Status == 301 || r.Status == 400))
    {
      FRegions.insert(bucket, hinted);
      FHttp.setAwsSigV4(QString("aws:amz:%1:s3").arg(hinted));
      if (q.UploadFile)
        q.UploadFile->seek(0);
      r = FHttp.perform(q);
    }
    return r;
  }

  HttpSession::Response send(const QByteArray & method, const S3Path & p, const QList<QPair<QString, QString>> & query,
                             const QList<QByteArray> & headers = {}, const QByteArray & body = QByteArray())
  {
    HttpSession::Request q = request(method, p, query);
    q.Headers += headers;
    q.Body = body;
    return perform(q, p.Bucket);
  }

  bool copyObject(const S3Path & from, const S3Path & to, const QList<QByteArray> & extra)
  {
    QList<QByteArray> h = extra;
    h << "x-amz-copy-source: " + QUrl::toPercentEncoding('/' + from.Bucket + '/' + from.Key, "/");
    const HttpSession::Response r = send("PUT", to, {}, h, QByteArray(""));
    // CopyObject potrafi zwrócić 200 z <Error> w treści
    if (r.Status == 200 && r.Body.contains("<Error>"))
    {
      FError = errorMessage(r);
      return false;
    }
    return check(r, {200});
  }

  bool listKeys(const QString & bucket, const QString & prefix, QStringList & keys)
  {
    QString token;
    do
    {
      QList<QPair<QString, QString>> q = {{"list-type", "2"}, {"prefix", prefix}};
      if (!token.isEmpty()) q.append({"continuation-token", token});
      const HttpSession::Response r = send("GET", {bucket, {}}, q);
      if (!check(r, {200}))
        return false;
      token.clear();
      QXmlStreamReader x(r.Body);
      while (!x.atEnd())
        if (x.readNext() == QXmlStreamReader::StartElement)
        {
          if (x.name() == u"Key") keys << x.readElementText();
          else if (x.name() == u"NextContinuationToken") token = x.readElementText();
        }
    } while (!token.isEmpty());
    return true;
  }

  bool listBuckets(QVector<RemoteEntry> & out)
  {
    const HttpSession::Response r = send("GET", {}, {});
    if (!check(r, {200}))
      return false;
    QXmlStreamReader x(r.Body);
    RemoteEntry e;
    while (!x.atEnd())
    {
      x.readNext();
      if (x.isStartElement() && x.name() == u"Bucket") { e = RemoteEntry(); e.IsDir = true; }
      else if (x.isStartElement() && x.name() == u"Name") e.Name = x.readElementText();
      else if (x.isStartElement() && x.name() == u"CreationDate") e.MTime = isoTime(x.readElementText());
      else if (x.isEndElement() && x.name() == u"Bucket" && !e.Name.isEmpty()) out.append(e);
    }
    return true;
  }

  // ListObjectsV2: Contents (pliki) i CommonPrefixes (katalogi); zwraca NextContinuationToken
  QString parseListing(const QByteArray & xml, const QString & prefix, QVector<RemoteEntry> & out, bool & any)
  {
    QXmlStreamReader x(xml);
    QString token;
    RemoteEntry e;
    bool inContents = false, inPrefixes = false;
    while (!x.atEnd())
    {
      x.readNext();
      const QStringView n = x.name();
      if (x.isStartElement())
      {
        if (n == u"Contents") { e = RemoteEntry(); inContents = true; }
        else if (n == u"CommonPrefixes") inPrefixes = true;
        else if (n == u"NextContinuationToken") token = x.readElementText();
        else if (inContents && n == u"Key") e.Name = x.readElementText().mid(prefix.size());
        else if (inContents && n == u"Size") e.Size = x.readElementText().toLongLong();
        else if (inContents && n == u"LastModified") e.MTime = isoTime(x.readElementText());
        else if (inPrefixes && n == u"Prefix")
        {
          any = true;
          RemoteEntry d;
          d.IsDir = true;
          d.Name = x.readElementText().mid(prefix.size());
          d.Name.chop(1);
          if (!d.Name.isEmpty())
            out.append(d);
        }
      }
      else if (x.isEndElement())
      {
        if (n == u"Contents")
        {
          inContents = false;
          any = true;
          if (!e.Name.isEmpty() && !e.Name.contains('/'))   // pomiń obiekt samego katalogu ("prefiks/")
            out.append(e);
        }
        else if (n == u"CommonPrefixes")
          inPrefixes = false;
      }
    }
    // Listing nie podaje metadanych – dokładny czas z x-amz-meta-mtime (HEAD) dla każdego pliku byłby
    // drogi; LastModified serwera wystarcza do wyświetlania (jak w WinSCP). Gdy rclone/AWS ustawi
    // LastModified z metadanych, i tak jest dokładny.
    return token;
  }

  static qint64 isoTime(const QString & s)
  {
    QDateTime t = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!t.isValid()) t = QDateTime::fromString(s, Qt::ISODate);
    return t.isValid() ? t.toSecsSinceEpoch() : 0;
  }

  static qint64 modificationTime(const QByteArray & meta, const QByteArray & lastModified)
  {
    bool ok = false;
    const double m = meta.toDouble(&ok);   // rclone zapisuje też ułamki sekund
    if (ok && m > 0)
      return qint64(m);
    static const QStringList months = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const QStringList f = QString::fromLatin1(lastModified).split(' ', Qt::SkipEmptyParts);   // RFC 1123
    if (f.size() >= 5)
    {
      const QTime tm = QTime::fromString(f[4], "HH:mm:ss");
      const QDateTime t(QDate(f[3].toInt(), int(months.indexOf(f[2])) + 1, f[1].toInt()), tm, QTimeZone::UTC);
      if (t.isValid())
        return t.toSecsSinceEpoch();
    }
    return 0;
  }

  // <Error><Code>NoSuchKey</Code><Message>…</Message></Error> – jak WinSCP: komunikat i kod
  static QString errorMessage(const HttpSession::Response & r)
  {
    QString code, message;
    QXmlStreamReader x(r.Body);
    while (!x.atEnd())
      if (x.readNext() == QXmlStreamReader::StartElement)
      {
        if (x.name() == u"Code") code = x.readElementText();
        else if (x.name() == u"Message") message = x.readElementText();
      }
    if (code.isEmpty())
      return httpErrorText(r);
    return (message.isEmpty() ? code : message) + "\n" + tr("Error code: %1").arg(code);
  }

  bool check(const HttpSession::Response & r, std::initializer_list<long> ok)
  {
    if (r.Code == CURLE_OK)
      for (long s : ok)
        if (r.Status == s)
        {
          FError.clear();
          return true;
        }
    if (r.Code == CURLE_COULDNT_CONNECT || r.Code == CURLE_OPERATION_TIMEDOUT || r.Code == CURLE_SEND_ERROR ||
        r.Code == CURLE_RECV_ERROR)
      FConnected = false;
    FError = r.Status == 404 && r.Body.isEmpty() ? tr("No such file or directory.") : errorMessage(r);
    return false;
  }

  QString connectError(const HttpSession::Response & r) const
  {
    switch (r.Code)
    {
      case CURLE_COULDNT_RESOLVE_HOST: return tr("Host \"%1\" does not exist.").arg(FData.HostName);
      case CURLE_COULDNT_CONNECT: return tr("Network error: Connection to \"%1\" refused.").arg(FData.HostName);
      case CURLE_OPERATION_TIMEDOUT: return tr("Network error: Connection to \"%1\" timed out.").arg(FData.HostName);
      default: break;
    }
    if (r.Status == 403 || r.Status == 401)
      return tr("Access denied.") + "\n\n" + errorMessage(r);
    return errorMessage(r);
  }

  HttpSession FHttp;
  SessionData FData;
  QString FBase, FHome, FError;
  TlsCertificate FCert;
  QHash<QString, QString> FRegions;   // kubełek -> region (gdy inny niż domyślny)
  bool FTls = false, FConnected = false;
};

} // namespace

std::unique_ptr<RemoteBackend> createS3Backend()
{
  return std::make_unique<S3Backend>();
}

#endif
