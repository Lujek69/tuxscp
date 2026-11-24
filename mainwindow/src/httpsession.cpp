// SPDX-License-Identifier: GPL-3.0-or-later
#include "httpsession.h"
#include "netconnect.h"
#include "sessionlog.h"

#ifdef HAVE_LIBCURL
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <cstdio>

namespace {

struct CurlGlobal
{
  CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlGlobal() { curl_global_cleanup(); }
};

struct Ctx
{
  const HttpSession::Request * Req;
  HttpSession::Response * Resp;
  CURL * Curl;
  curl_off_t Reported = 0;
  qint64 Sent = 0;   // bajty pliku przekazane do curl (limit UploadSize)
};

size_t writeCb(char * p, size_t s, size_t n, void * d)
{
  auto * c = static_cast<Ctx *>(d);
  long status = 0;
  curl_easy_getinfo(c->Curl, CURLINFO_RESPONSE_CODE, &status);
  if (c->Req->DownloadFile && status < 300)   // treść błędu (np. XML z S3) nie trafia do pliku
    return c->Req->DownloadFile->write(p, qint64(s * n)) == qint64(s * n) ? s * n : 0;
  c->Resp->Body.append(p, qsizetype(s * n));
  return s * n;
}

size_t headerCb(char * p, size_t s, size_t n, void * d)
{
  auto * c = static_cast<Ctx *>(d);
  const QByteArray line = QByteArray(p, qsizetype(s * n)).trimmed();
  if (line.startsWith("HTTP/"))
  {
    c->Resp->Headers.clear();   // nowa odpowiedź (po 401 albo 100 Continue)
    c->Resp->Body.clear();
  }
  else if (const qsizetype colon = line.indexOf(':'); colon > 0)
    c->Resp->Headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
  return s * n;
}

size_t readFileCb(char * p, size_t s, size_t n, void * d)
{
  auto * c = static_cast<Ctx *>(d);
  qint64 want = qint64(s * n);
  if (c->Req->UploadSize >= 0)
    want = qMin(want, c->Req->UploadSize - c->Sent);
  if (want <= 0)
    return 0;
  const qint64 r = c->Req->UploadFile->read(p, want);
  if (r > 0) c->Sent += r;
  return r < 0 ? CURL_READFUNC_ABORT : size_t(r);
}

int seekFileCb(void * d, curl_off_t offset, int origin)
{
  auto * c = static_cast<Ctx *>(d);
  if (origin != SEEK_SET || !c->Req->UploadFile->seek(c->Req->UploadOffset + qint64(offset)))
    return CURL_SEEKFUNC_CANTSEEK;
  c->Sent = qint64(offset);
  return CURL_SEEKFUNC_OK;
}

// Dziennik: wiersz żądania i statusu na poziomie normalnym, nagłówki i komunikaty curl na Debug;
// nagłówek Authorization (hasło, podpis S3) tylko przy "zapisuj hasła"
int debugCb(CURL *, curl_infotype type, char * text, size_t size, void *)
{
  const QString block = QString::fromUtf8(text, qsizetype(size));
  if (type == CURLINFO_HEADER_OUT)
  {
    QStringList lines = block.split("\r\n", Qt::SkipEmptyParts);
    for (int i = 0; i < lines.size(); ++i)
    {
      QString l = lines[i];
      if ((l.startsWith("Authorization:", Qt::CaseInsensitive) || l.startsWith("x-amz-security-token:", Qt::CaseInsensitive)) &&
          !(Log::channel().Log && Log::channel().Log->sensitive()))
        l = l.section(':', 0, 0) + ": ****";
      if (i == 0 || Log::level() >= 1)
        Log::sent(l);
    }
  }
  else if (type == CURLINFO_HEADER_IN)
  {
    const QString l = block.trimmed();
    if (!l.isEmpty() && (l.startsWith("HTTP/") || Log::level() >= 1))
      Log::received(l);
  }
  else if (type == CURLINFO_TEXT && Log::level() >= 1)
    Log::message(block.trimmed());
  return 0;
}

int progressCb(void * d, curl_off_t, curl_off_t dlnow, curl_off_t, curl_off_t ulnow)
{
  auto * c = static_cast<Ctx *>(d);
  if (!c->Req->Progress)
    return 0;
  const curl_off_t now = c->Req->UploadFile ? ulnow : dlnow;
  if (now > c->Reported)
  {
    const qint64 delta = qint64(now - c->Reported);
    c->Reported = now;
    if (!c->Req->Progress(delta))
    {
      c->Resp->Canceled = true;
      return 1;
    }
  }
  return 0;
}

} // namespace

HttpSession::HttpSession()
{
  static CurlGlobal global;
  FCurl = curl_easy_init();
}

HttpSession::~HttpSession()
{
  curl_easy_cleanup(FCurl);
}

HttpSession::Response HttpSession::perform(const Request & r)
{
  Response resp;
  Ctx ctx{&r, &resp, FCurl};
  if (r.UploadFile && r.UploadOffset > 0)
    r.UploadFile->seek(r.UploadOffset);
  curl_easy_reset(FCurl);   // połączenie zostaje w pamięci podręcznej (keep-alive)
  FUrl = r.Url.toUtf8();
  FMethod = r.Method;
  curl_easy_setopt(FCurl, CURLOPT_URL, FUrl.constData());
  curl_easy_setopt(FCurl, CURLOPT_CONNECTTIMEOUT, 15L);
  if (FHasSession)
    curlApplySession(FCurl, FSession, FSession.Ftps != 0, false);
  curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYPEER, FInsecure ? 0L : 1L);
  curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYHOST, FInsecure ? 0L : 2L);
  if (!FPinned.isEmpty())
    curl_easy_setopt(FCurl, CURLOPT_PINNEDPUBLICKEY, FPinned.constData());
  if (!FSigV4.isEmpty())
  {
    curl_easy_setopt(FCurl, CURLOPT_AWS_SIGV4, FSigV4.constData());
    curl_easy_setopt(FCurl, CURLOPT_USERPWD, (FUser + ':' + FPass).constData());
  }
  else if (!FUser.isEmpty())
  {
    curl_easy_setopt(FCurl, CURLOPT_HTTPAUTH, FAuth);
    curl_easy_setopt(FCurl, CURLOPT_USERNAME, FUser.constData());
    curl_easy_setopt(FCurl, CURLOPT_PASSWORD, FPass.constData());
  }
  if (r.Method == "HEAD")
    curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
  else if (r.Method == "PUT" && r.UploadFile)
  {
    curl_easy_setopt(FCurl, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(FCurl, CURLOPT_READFUNCTION, &readFileCb);
    curl_easy_setopt(FCurl, CURLOPT_READDATA, &ctx);
    curl_easy_setopt(FCurl, CURLOPT_SEEKFUNCTION, &seekFileCb);   // ponowienie po 401 (negocjacja)
    curl_easy_setopt(FCurl, CURLOPT_SEEKDATA, &ctx);
    curl_easy_setopt(FCurl, CURLOPT_INFILESIZE_LARGE, curl_off_t(r.UploadSize));
  }
  else if (r.Method != "GET")
    curl_easy_setopt(FCurl, CURLOPT_CUSTOMREQUEST, FMethod.constData());
  if (!r.UploadFile && (!r.Body.isEmpty() || r.Method == "PUT" || r.Method == "POST"))
  {
    curl_easy_setopt(FCurl, CURLOPT_POSTFIELDS, r.Body.constData());
    curl_easy_setopt(FCurl, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(r.Body.size()));
  }
  curl_slist * headers = nullptr;
  for (const QByteArray & h : r.Headers)
    headers = curl_slist_append(headers, h.constData());
  headers = curl_slist_append(headers, "Expect:");   // bez "100-continue" (szybciej przy małych plikach)
  curl_easy_setopt(FCurl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(FCurl, CURLOPT_WRITEFUNCTION, &writeCb);
  curl_easy_setopt(FCurl, CURLOPT_WRITEDATA, &ctx);
  curl_easy_setopt(FCurl, CURLOPT_HEADERFUNCTION, &headerCb);
  if (Log::enabled())
  {
    curl_easy_setopt(FCurl, CURLOPT_DEBUGFUNCTION, &debugCb);
    curl_easy_setopt(FCurl, CURLOPT_VERBOSE, 1L);
  }
  curl_easy_setopt(FCurl, CURLOPT_HEADERDATA, &ctx);
  curl_easy_setopt(FCurl, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(FCurl, CURLOPT_XFERINFOFUNCTION, &progressCb);
  curl_easy_setopt(FCurl, CURLOPT_XFERINFODATA, &ctx);
  resp.Code = curl_easy_perform(FCurl);
  curl_slist_free_all(headers);
  curl_easy_getinfo(FCurl, CURLINFO_RESPONSE_CODE, &resp.Status);
  curl_easy_getinfo(FCurl, CURLINFO_SSL_VERIFYRESULT, &FVerifyResult);
  // Po pierwszej negocjacji: jeśli serwer zna tylko Basic, wysyłaj go od razu (bez 401 przy każdym
  // żądaniu – tak robi neon w WinSCP)
  if (FAuth == long(CURLAUTH_ANY) && !FUser.isEmpty() && resp.Code == CURLE_OK && resp.Status != 401)
  {
    long avail = 0;
    curl_easy_getinfo(FCurl, CURLINFO_HTTPAUTH_AVAIL, &avail);
    if (avail == long(CURLAUTH_BASIC))
      FAuth = CURLAUTH_BASIC;
  }
  static const bool debug = qEnvironmentVariableIsSet("LINUXSCP_HTTP_DEBUG");   // diagnostyka protokołu
  if (debug)
    std::fprintf(stderr, "HTTP %s %s -> %ld (%d)\n", r.Method.constData(), FUrl.constData(), resp.Status, int(resp.Code));
  if (resp.Code == CURLE_ABORTED_BY_CALLBACK)
    resp.Canceled = true;
  return resp;
}

TlsCertificate HttpSession::certificate(const QString & url, const QString & host)
{
  const long verifyResult = FVerifyResult;   // z nieudanej próby z weryfikacją
  curl_easy_reset(FCurl);
  const QByteArray u = url.toUtf8();
  curl_easy_setopt(FCurl, CURLOPT_URL, u.constData());
  curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYPEER, 0L);
  curl_easy_setopt(FCurl, CURLOPT_SSL_VERIFYHOST, 0L);
  if (FHasSession)
    curlApplySession(FCurl, FSession, true, false);
  curl_easy_setopt(FCurl, CURLOPT_CERTINFO, 1L);
  curl_easy_setopt(FCurl, CURLOPT_NOBODY, 1L);
  curl_easy_perform(FCurl);
  return TlsCert::fromCurl(FCurl, verifyResult, host);
}

void curlApplySession(CURL * curl, const SessionData & d, bool tls, bool addressFamily)
{
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, long(d.optionInt("Timeout", 15)));
  if (addressFamily)   // w WinSCP tylko SSH i FTP
  {
    const int af = d.optionInt("AddressFamily", 0);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, af == 1 ? CURL_IPRESOLVE_V4 : af == 2 ? CURL_IPRESOLVE_V6 : CURL_IPRESOLVE_WHATEVER);
  }
  const ProxySettings proxy = ProxySettings::fromSession(d);
  if (proxy.appliesTo(d.HostName))
  {
    const QByteArray url = proxy.curlUrl().toUtf8();
    if (!url.isEmpty())
    {
      curl_easy_setopt(curl, CURLOPT_PROXY, url.constData());
      curl_easy_setopt(curl, CURLOPT_HTTPPROXYTUNNEL, 1L);   // HTTP CONNECT także dla http:// i FTP
    }
  }
  else
    curl_easy_setopt(curl, CURLOPT_PROXY, "");   // bez pośrednika ze zmiennych środowiska
  if (tls)
  {
    // Zakres wersji TLS (strona TLS/SSL): minimum i maksimum
    auto version = [](int v) { return v <= 10 ? CURL_SSLVERSION_TLSv1_0 : v == 11 ? CURL_SSLVERSION_TLSv1_1
                                                 : v == 12 ? CURL_SSLVERSION_TLSv1_2 : CURL_SSLVERSION_TLSv1_3; };
    auto maxVersion = [](int v) { return v <= 10 ? CURL_SSLVERSION_MAX_TLSv1_0 : v == 11 ? CURL_SSLVERSION_MAX_TLSv1_1
                                                    : v == 12 ? CURL_SSLVERSION_MAX_TLSv1_2 : CURL_SSLVERSION_MAX_TLSv1_3; };
    curl_easy_setopt(curl, CURLOPT_SSLVERSION,
                     long(version(d.optionInt("MinTlsVersion", 12)) | maxVersion(d.optionInt("MaxTlsVersion", 13))));
    // Certyfikat klienta: PEM (certyfikat i klucz w jednym pliku) albo PKCS#12 (.pfx/.p12)
    const QString cert = d.option("TlsCertificateFile");
    if (!cert.isEmpty())
    {
      const bool p12 = cert.endsWith(".pfx", Qt::CaseInsensitive) || cert.endsWith(".p12", Qt::CaseInsensitive);
      curl_easy_setopt(curl, CURLOPT_SSLCERT, cert.toUtf8().constData());
      curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, p12 ? "P12" : "PEM");
      if (!p12)
        curl_easy_setopt(curl, CURLOPT_SSLKEY, cert.toUtf8().constData());
    }
  }
}

QString httpErrorText(const HttpSession::Response & r)
{
  if (r.Code != CURLE_OK && r.Status == 0)
    return QString::fromUtf8(curl_easy_strerror(r.Code));
  static const QHash<long, const char *> reasons = {
    {400, "Bad Request"}, {401, "Unauthorized"}, {403, "Forbidden"}, {404, "Not Found"},
    {405, "Method Not Allowed"}, {409, "Conflict"}, {412, "Precondition Failed"}, {415, "Unsupported Media Type"},
    {423, "Locked"}, {500, "Internal Server Error"}, {501, "Not Implemented"}, {502, "Bad Gateway"},
    {503, "Service Unavailable"}, {507, "Insufficient Storage"}};
  // WinSCP (neon): "403 Forbidden" itd.
  return QString("%1 %2").arg(r.Status).arg(QString::fromLatin1(reasons.value(r.Status, "")));
}
#endif
