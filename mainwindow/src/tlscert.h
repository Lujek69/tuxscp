// SPDX-License-Identifier: GPL-3.0-or-later
// Certyfikaty TLS serwera (FTPS, WebDAVS, S3): dane do okna potwierdzenia (VERIFY_CERT_PROMPT3 /
// CERT_TEXT2 z WinSCP) i pamięć zaakceptowanych certyfikatów w WinSCP.ini – sekcje
// [FtpsCertificates] i [HttpsCertificates], klucz "host:port", wartość "odcisk;błędy"
// (TTerminal::CacheCertificate).
#pragma once

#ifdef HAVE_LIBCURL
#include "backend.h"

#include <QString>
#include <curl/curl.h>

struct TlsCertificate
{
  QString Subject, Issuer, ValidFrom, ValidTo;
  QString Sha256, Sha1;     // "aa:bb:…" (jak ne_ssl_cert_hdigest w WinSCP)
  QString Summary;          // wynik weryfikacji, np. "Self-signed certificate."
  QByteArray PinnedKey;     // "sha256//…" dla CURLOPT_PINNEDPUBLICKEY
  long Failures = 0;
  bool Valid = false;
};

namespace TlsCert
{
  extern const char * FtpsStorage;    // "FtpsCertificates"
  extern const char * HttpsStorage;   // "HttpsCertificates"

  // Po wykonaniu żądania z CURLOPT_CERTINFO (bez weryfikacji); verifyResult z nieudanej próby
  // (CURLINFO_SSL_VERIFYRESULT), host – do sprawdzenia nazwy w certyfikacie
  TlsCertificate fromCurl(CURL * curl, long verifyResult, const QString & host);
  QString text(const TlsCertificate & c);   // CERT_TEXT2

  bool isCached(const char * storage, const QString & siteKey, const TlsCertificate & c);
  void cache(const char * storage, const QString & siteKey, const TlsCertificate & c);

  // Pełny przebieg jak TTerminal::VerifyCertificate + ConfirmCertificate: certyfikat z pamięci
  // przechodzi bez pytania, inaczej okno (Tak = zapamiętaj, Nie = tylko teraz, Anuluj).
  bool confirm(const char * storage, const QString & siteKey, const TlsCertificate & c,
               const RemoteBackend::Callbacks & cb);
}
#endif
