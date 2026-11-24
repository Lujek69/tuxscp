// SPDX-License-Identifier: GPL-3.0-or-later
// Wspólne połączenie HTTP(S) dla WebDAV i S3 (libcurl): uwierzytelnianie, certyfikat TLS
// do zaakceptowania (jak w WinSCP), żądania z danymi w pamięci albo w pliku, postęp.
#pragma once

#include "backend.h"
#include "tlscert.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>

#ifdef HAVE_LIBCURL
#include <curl/curl.h>

class QFile;

class HttpSession
{
public:
  HttpSession();
  ~HttpSession();

  struct Request
  {
    QByteArray Method = "GET";
    QString Url;
    QList<QByteArray> Headers;
    QByteArray Body;                 // treść żądania z pamięci
    QFile * UploadFile = nullptr;    // albo z pliku (PUT)
    qint64 UploadSize = -1;          // ile bajtów od UploadOffset (część pliku przy S3 multipart)
    qint64 UploadOffset = 0;
    QFile * DownloadFile = nullptr;  // odpowiedź do pliku zamiast do Response
    RemoteBackend::Progress Progress;
  };
  struct Response
  {
    long Status = 0;
    QByteArray Body;
    CURLcode Code = CURLE_OK;
    bool Canceled = false;
    QHash<QByteArray, QByteArray> Headers;   // nagłówki odpowiedzi (nazwy małymi literami)
    QByteArray header(const QByteArray & name) const { return Headers.value(name.toLower()); }
  };

  void setCredentials(const QString & user, const QString & password) { FUser = user.toUtf8(); FPass = password.toUtf8(); }
  void setAwsSigV4(const QString & spec) { FSigV4 = spec.toUtf8(); }   // np. "aws:amz:us-east-1:s3"
  // Po akceptacji certyfikatu: bez weryfikacji łańcucha, ale tylko z tym kluczem publicznym serwera
  void trustCertificate(const QByteArray & pinnedKey) { FInsecure = true; FPinned = pinnedKey; }
  void setSession(const SessionData & d) { FSession = d; FHasSession = true; }
  Response perform(const Request & r);
  TlsCertificate certificate(const QString & url, const QString & host);   // połączenie bez weryfikacji
  static bool isCertificateError(CURLcode c)
  {
    return c == CURLE_PEER_FAILED_VERIFICATION || c == CURLE_SSL_CACERT_BADFILE;
  }

private:
  CURL * FCurl;
  QByteArray FUser, FPass, FSigV4, FUrl, FMethod;
  bool FInsecure = false;
  QByteArray FPinned;
  SessionData FSession;
  bool FHasSession = false;
  long FVerifyResult = 0;   // CURLINFO_SSL_VERIFYRESULT ostatniego żądania
  long FAuth = long(CURLAUTH_ANY);
};

// Ustawienia strony wspólne dla FTP, WebDAV i S3 (TFTPFileSystem / TNeonFileSystem): limit czasu,
// IPv4/IPv6, pośrednik, zakres wersji TLS, certyfikat klienta. curl kopiuje napisy, więc
// wystarczy wywołać po każdym curl_easy_reset.
void curlApplySession(CURL * curl, const SessionData & d, bool tls, bool addressFamily);

// Komunikat błędu jak w WinSCP: kod i opis HTTP albo błąd sieci
QString httpErrorText(const HttpSession::Response & r);
#endif
