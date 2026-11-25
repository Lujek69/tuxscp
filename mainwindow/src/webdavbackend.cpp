// SPDX-License-Identifier: GPL-3.0-or-later
// WebDAV przez libcurl (odpowiednik TWebDAVFileSystem, który w WinSCP korzysta z biblioteki neon).
// Listowanie: PROPFIND Depth: 1, wysyłanie: PUT (czas modyfikacji w nagłówku X-OC-Mtime –
// rozszerzenie ownCloud/Nextcloud, obsługiwane też przez rclone), zmiana nazwy: MOVE.
// Uprawnień (chmod) WebDAV nie ma – jak w WinSCP.
#include "backend.h"
#include "filesystem.h"
#include "httpsession.h"

#ifndef HAVE_LIBCURL
std::unique_ptr<RemoteBackend> createWebDavBackend() { return nullptr; }
#else

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QTimeZone>
#include <QUrl>
#include <QXmlStreamReader>

namespace {

// Magazyn blokad (ne_lockstore) wspólny dla połączenia głównego i połączeń kolejki (UpdateFromMain):
// adres zasobu -> token; żądania zapisu do zablokowanych zasobów dostają nagłówek If
QMutex LockStoreMutex;
QHash<QString, QByteArray> & lockStore()
{
  static QHash<QString, QByteArray> store;
  return store;
}

const QByteArray LockInfoBody =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
  "<D:lockinfo xmlns:D=\"DAV:\"><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype>"
  "<D:owner>%1</D:owner></D:lockinfo>";
const QByteArray LockDiscoveryBody =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
  "<D:propfind xmlns:D=\"DAV:\"><D:prop><D:lockdiscovery/></D:prop></D:propfind>";

// Pierwszy <D:locktoken><D:href>…</D:href> z odpowiedzi LOCK/PROPFIND
QByteArray parseLockToken(const QByteArray & xml)
{
  QXmlStreamReader x(xml);
  bool inToken = false;
  while (!x.atEnd())
  {
    x.readNext();
    if (x.isStartElement() && x.name() == u"locktoken")
      inToken = true;
    else if (x.isEndElement() && x.name() == u"locktoken")
      inToken = false;
    else if (inToken && x.isStartElement() && x.name() == u"href")
      return x.readElementText().trimmed().toUtf8();
  }
  return {};
}

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

const QByteArray PropfindBody =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
  "<D:propfind xmlns:D=\"DAV:\"><D:prop>"
  "<D:resourcetype/><D:getcontentlength/><D:getlastmodified/>"
  "</D:prop></D:propfind>\n";

class WebDavBackend : public RemoteBackend
{
public:
  bool open(const SessionData & d, const Callbacks & cb, QString & error) override
  {
    FData = d;
    FTls = d.Ftps != 0;   // WinSCP: WebDAV z Ftps = ftpsImplicit oznacza HTTPS
    FBase = QString("%1://%2:%3").arg(FTls ? "https" : "http", d.HostName).arg(d.PortNumber);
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
    if (FData.Password.isEmpty())
    {
      FData.Password = cb.Ask(tr("Password"), tr("Password:"), false);
      if (FData.Password.isNull())
      {
        error = tr("Authentication canceled.");
        return false;
      }
    }
    FHttp.setCredentials(FData.UserName, FData.Password);
    FHttp.setSession(FData);
    cb.Progress(tr("Authenticating..."));
    // Katalog startowy: ścieżka z adresu (np. /remote.php/dav/files/jan/), inaczej "/"
    FHome = d.RemoteDirectory.isEmpty() ? QStringLiteral("/") : d.RemoteDirectory;
    HttpSession::Response r = propfind(FHome, 0);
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
      r = propfind(FHome, 0);
    }
    if (r.Code != CURLE_OK || r.Status != 207)
    {
      error = connectError(r);
      return false;
    }
    FConnected = true;
    cb.Progress(tr("Reading remote directory..."));
    return true;
  }

  void close() override { FConnected = false; }
  bool isConnected() const override { return FConnected; }
  QString homeDirectory() override { return FHome; }
  QString protocolName() const override { return "WebDAV"; }
  SessionInfo sessionInfo() override
  {
    SessionInfo i;
    i.RemoteCopy = true;
    i.Locking = true;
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
    const HttpSession::Response r = propfind(dir, 1);
    if (!check(r, {207}))
      return false;
    const QString self = normalize(dir);
    for (const RemoteEntry & e : parseMultistatus(r.Body))
      if (normalize(e.Name) != self)
      {
        RemoteEntry n = e;
        n.Name = normalize(e.Name).section('/', -1);
        if (!n.Name.isEmpty())
          out.append(n);
      }
    return true;
  }

  bool stat(const QString & path, RemoteStat & st) override
  {
    const HttpSession::Response r = propfind(path, 0);
    if (!check(r, {207}))
      return false;
    const QVector<RemoteEntry> v = parseMultistatus(r.Body);
    if (v.isEmpty())
    {
      FError = tr("No such file or directory.");
      return false;
    }
    st = RemoteStat();
    st.IsDir = v[0].IsDir;
    st.Size = v[0].Size;
    st.MTime = v[0].MTime;
    return true;
  }
  bool lstat(const QString & path, RemoteStat & st) override { return stat(path, st); }

  bool mkdir(const QString & path, int) override
  {
    // RFC 4918: MKCOL na istniejącym zasobie = 405, ale np. rclone odpowiada 201 – sprawdź najpierw
    if (propfind(path, 0).Status == 207)
    {
      FError = tr("File or folder '%1' already exists.").arg(path.section('/', -1));
      return false;
    }
    return check(request("MKCOL", url(path, true)), {201});
  }
  bool rmdir(const QString & path) override { return check(request("DELETE", url(path, true)), {200, 204}); }
  bool unlink(const QString & path) override
  {
    HttpSession::Request q;
    q.Method = "DELETE";
    q.Url = url(path, false);
    addIf(q, {q.Url});
    return check(FHttp.perform(q), {200, 204});
  }

  // LOCK: blokada wyłączna do zapisu, bez limitu czasu, właściciel = nazwa użytkownika
  bool lock(const QString & path) override
  {
    RemoteStat st;
    const bool dir = stat(path, st) && st.IsDir;
    HttpSession::Request q;
    q.Method = "LOCK";
    q.Url = url(path, dir);
    q.Headers << "Depth: infinity" << "Timeout: Infinite" << "Content-Type: application/xml; charset=utf-8";
    q.Body = QString::fromUtf8(LockInfoBody).arg(FData.UserName.toHtmlEscaped()).toUtf8();
    const HttpSession::Response r = FHttp.perform(q);
    if (!check(r, {200, 201}))
      return false;
    QByteArray token = r.header("Lock-Token").trimmed();
    if (token.startsWith('<') && token.endsWith('>'))
      token = token.mid(1, token.size() - 2);
    if (token.isEmpty())
      token = parseLockToken(r.Body);
    const QMutexLocker locker(&LockStoreMutex);
    lockStore().insert(q.Url, token);
    return true;
  }

  // UNLOCK: token z magazynu, a gdy plik zablokowała inna (wcześniejsza) sesja – z lockdiscovery
  bool unlock(const QString & path) override
  {
    RemoteStat st;
    const bool dir = stat(path, st) && st.IsDir;
    const QString address = url(path, dir);
    QByteArray token;
    {
      const QMutexLocker locker(&LockStoreMutex);
      token = lockStore().value(address);
    }
    if (token.isEmpty())
    {
      HttpSession::Request q;
      q.Method = "PROPFIND";
      q.Url = address;
      q.Headers << "Depth: 0" << "Content-Type: application/xml; charset=utf-8";
      q.Body = LockDiscoveryBody;
      const HttpSession::Response r = FHttp.perform(q);
      if (!check(r, {207}))
        return false;
      token = parseLockToken(r.Body);
    }
    if (token.isEmpty())
    {
      FError = tr("File '%1' is not locked.").arg(path.section('/', -1));   // NOT_LOCKED
      return false;
    }
    HttpSession::Request q;
    q.Method = "UNLOCK";
    q.Url = address;
    q.Headers << "Lock-Token: <" + token + ">";
    const HttpSession::Response r = FHttp.perform(q);
    const bool ok = check(r, {200, 204});
    if (ok || r.Status == 409 || r.Status == 412)
    {
      const QMutexLocker locker(&LockStoreMutex);
      lockStore().remove(address);
    }
    return ok;
  }
  bool rename(const QString & from, const QString & to) override
  {
    RemoteStat st;
    const bool dir = stat(from, st) && st.IsDir;
    HttpSession::Request q;
    q.Method = "MOVE";
    q.Url = url(from, dir);
    // Bez nadpisywania (jak WinSCP przy zmianie nazwy); wysyłanie .filepart samo usuwa stary plik
    q.Headers << "Destination: " + url(to, dir).toUtf8() << "Overwrite: F";
    addIf(q, {q.Url, url(to, dir)});
    return check(FHttp.perform(q), {201, 204});
  }
  bool canCopy() const override { return true; }
  bool copyFile(const QString & from, const QString & to) override
  {
    RemoteStat st;
    const bool dir = stat(from, st) && st.IsDir;
    HttpSession::Request q;
    q.Method = "COPY";   // RFC 4918, katalogi z Depth: infinity
    q.Url = url(from, dir);
    q.Headers << "Destination: " + url(to, dir).toUtf8() << "Overwrite: T" << "Depth: infinity";
    return check(FHttp.perform(q), {201, 204});
  }
  bool chmod(const QString &, quint32) override
  {
    FError = tr("The server does not support the operation.");
    return false;
  }
  bool setModificationTime(const QString &, qint64) override
  {
    // Czas ustawia nagłówek X-OC-Mtime przy wysyłaniu; osobno WebDAV tego nie umie (getlastmodified
    // jest chronione), więc tak jak WinSCP – bez błędu.
    return true;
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
    HttpSession::Request q;
    q.Method = "PUT";
    q.Url = url(remoteFile, false);
    q.UploadFile = &in;
    q.UploadSize = size;
    q.Progress = progress;
    addIf(q, {q.Url});
    if (mtime > 0)
      q.Headers << "X-OC-Mtime: " + QByteArray::number(mtime);
    const HttpSession::Response r = FHttp.perform(q);
    if (r.Canceled)
      return IoCanceled;
    return check(r, {200, 201, 204}) ? IoOk : IoFailed;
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
    HttpSession::Request q;
    q.Url = url(remoteFile, false);
    q.DownloadFile = &out;
    q.Progress = progress;
    if (offset > 0)
      q.Headers << "Range: bytes=" + QByteArray::number(offset) + "-";
    const HttpSession::Response r = FHttp.perform(q);
    if (r.Canceled)
      return IoCanceled;
    return check(r, {200, 206}) ? IoOk : IoFailed;
  }

private:
  // Nagłówek If z tokenami zablokowanych zasobów, których dotyczy żądanie (lista z tagami RFC 4918)
  static void addIf(HttpSession::Request & q, const QStringList & addresses)
  {
    QByteArray header;
    const QMutexLocker locker(&LockStoreMutex);
    for (const QString & a : addresses)
      if (const QByteArray token = lockStore().value(a); !token.isEmpty())
        header += "<" + a.toUtf8() + "> (<" + token + ">) ";
    if (!header.isEmpty())
      q.Headers << "If: " + header.trimmed();
  }

  QString url(const QString & path, bool dir) const
  {
    QString u = FBase;
    for (const QString & seg : path.split('/', Qt::SkipEmptyParts))
      u += '/' + QString::fromLatin1(QUrl::toPercentEncoding(seg));
    if (dir || u == FBase)
      u += '/';
    return u;
  }

  static QString normalize(QString p)
  {
    while (p.size() > 1 && p.endsWith('/'))
      p.chop(1);
    return p.isEmpty() ? QStringLiteral("/") : p;
  }

  HttpSession::Response request(const QByteArray & method, const QString & address)
  {
    HttpSession::Request q;
    q.Method = method;
    q.Url = address;
    return FHttp.perform(q);
  }

  HttpSession::Response propfind(const QString & path, int depth)
  {
    HttpSession::Request q;
    q.Method = "PROPFIND";
    q.Url = url(path, depth > 0);
    q.Headers << "Depth: " + QByteArray::number(depth) << "Content-Type: application/xml; charset=utf-8";
    q.Body = PropfindBody;
    HttpSession::Response r = FHttp.perform(q);
    // Katalog pod adresem bez "/" bywa przekierowany (301) – spróbuj z ukośnikiem
    if (r.Status == 301 && depth == 0)
    {
      q.Url = url(path, true);
      r = FHttp.perform(q);
    }
    return r;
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
    FError = r.Status == 404 ? tr("No such file or directory.") : httpErrorText(r);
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
    if (r.Status == 401)
      return tr("Access denied.") + "\n\n" + httpErrorText(r);
    return httpErrorText(r);
  }

  // "Mon, 23 Nov 2026 22:20:46 GMT" (RFC 1123; Qt::RFC2822Date go nie przyjmuje), a gdyby serwer
  // podał ISO 8601 – też
  static qint64 parseHttpDate(const QString & s)
  {
    static const QRegularExpression re(R"((\d{1,2})[ -](\w{3})[ -](\d{2,4}) (\d{2}):(\d{2}):(\d{2}))");
    static const QStringList months = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    const auto m = re.match(s);
    if (m.hasMatch())
    {
      int year = m.captured(3).toInt();
      if (year < 100) year += year < 70 ? 2000 : 1900;   // RFC 850
      const QDateTime t(QDate(year, int(months.indexOf(m.captured(2).toLower())) + 1, m.captured(1).toInt()),
                        QTime(m.captured(4).toInt(), m.captured(5).toInt(), m.captured(6).toInt()), QTimeZone::UTC);
      if (t.isValid())
        return t.toSecsSinceEpoch();
    }
    const QDateTime iso = QDateTime::fromString(s, Qt::ISODate);
    return iso.isValid() ? iso.toSecsSinceEpoch() : 0;
  }

  // <D:multistatus><D:response><D:href/><D:propstat><D:prop>...</D:prop><D:status/></D:propstat></D:response>
  // RemoteEntry::Name zawiera tu pełną, zdekodowaną ścieżkę z href
  static QVector<RemoteEntry> parseMultistatus(const QByteArray & xml)
  {
    QVector<RemoteEntry> out;
    QXmlStreamReader r(xml);
    RemoteEntry cur;
    bool inResponse = false, okPropstat = true;
    RemoteEntry pending;   // właściwości z bieżącego propstat (liczą się tylko przy statusie 200)
    while (!r.atEnd())
    {
      r.readNext();
      const QStringView name = r.name();
      if (r.isStartElement())
      {
        if (name == u"response") { cur = RemoteEntry(); inResponse = true; }
        else if (!inResponse) continue;
        else if (name == u"href")
        {
          const QString href = r.readElementText().trimmed();
          const QUrl u(href);
          cur.Name = QUrl::fromPercentEncoding((u.isRelative() ? href : u.path(QUrl::FullyEncoded)).toUtf8());
        }
        else if (name == u"propstat") { pending = RemoteEntry(); okPropstat = true; }
        else if (name == u"collection") pending.IsDir = true;
        else if (name == u"getcontentlength") pending.Size = r.readElementText().trimmed().toLongLong();
        else if (name == u"getlastmodified")
        {
          pending.MTime = parseHttpDate(r.readElementText().trimmed());
        }
        else if (name == u"status") okPropstat = r.readElementText().contains(" 200");
      }
      else if (r.isEndElement())
      {
        if (name == u"propstat" && okPropstat)
        {
          cur.IsDir = cur.IsDir || pending.IsDir;
          if (pending.Size) cur.Size = pending.Size;
          if (pending.MTime) cur.MTime = pending.MTime;
        }
        else if (name == u"response" && inResponse)
        {
          if (cur.IsDir) cur.Size = 0;
          out.append(cur);
          inResponse = false;
        }
      }
    }
    return out;
  }

  HttpSession FHttp;
  SessionData FData;
  QString FBase, FHome, FError;
  TlsCertificate FCert;
  bool FTls = false, FConnected = false;
};

} // namespace

std::unique_ptr<RemoteBackend> createWebDavBackend()
{
  return std::make_unique<WebDavBackend>();
}

#endif
