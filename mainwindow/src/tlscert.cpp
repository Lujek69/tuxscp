// SPDX-License-Identifier: GPL-3.0-or-later
#include "tlscert.h"

#ifdef HAVE_LIBCURL
#include "config.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>

#include <openssl/asn1.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

QString name(const X509_NAME * n)
{
  // Jak WinSCP: "CN=…, O=…" – kolejne pola po przecinku
  BIO * b = BIO_new(BIO_s_mem());
  X509_NAME_print_ex(b, n, 0, XN_FLAG_ONELINE & ~ASN1_STRFLGS_ESC_MSB & ~XN_FLAG_SPC_EQ);
  char * p = nullptr;
  const long len = BIO_get_mem_data(b, &p);
  const QString r = QString::fromUtf8(p, len);
  BIO_free(b);
  return r;
}

QString date(const ASN1_TIME * t)
{
  struct tm tm = {};
  if (!t || ASN1_TIME_to_tm(t, &tm) != 1)
    return {};
  const QDateTime d(QDate(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday), QTime(tm.tm_hour, tm.tm_min, tm.tm_sec),
                    QTimeZone::UTC);
  return QLocale().toString(d.toLocalTime(), QLocale::ShortFormat);
}

QString verifyText(long code)
{
  switch (code)
  {
    case X509_V_OK: return tr("Certificate is valid.");
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT: return tr("Self-signed certificate.");
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN: return tr("Self-signed certificate in certificate chain.");
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT: return tr("Unable to get issuer certificate.");
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY: return tr("Unable to get local issuer certificate.");
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE: return tr("Unable to verify the first certificate.");
    case X509_V_ERR_UNABLE_TO_DECRYPT_CERT_SIGNATURE: return tr("Unable to decrypt certificate signature.");
    case X509_V_ERR_UNABLE_TO_DECODE_ISSUER_PUBLIC_KEY: return tr("Unable to decode issuer public key.");
    case X509_V_ERR_ERROR_IN_CERT_NOT_BEFORE_FIELD: return tr("Format error in certificate's valid from field.");
    case X509_V_ERR_ERROR_IN_CERT_NOT_AFTER_FIELD: return tr("Format error in certificate's valid until field.");
    case X509_V_ERR_INVALID_CA: return tr("Invalid CA certificate.");
    case X509_V_ERR_PATH_LENGTH_EXCEEDED: return tr("Path length constraint exceeded.");
    case X509_V_ERR_INVALID_PURPOSE: return tr("Unsupported certificate purpose.");
    case X509_V_ERR_KEYUSAGE_NO_CERTSIGN: return tr("Key usage does not include certificate signing.");
    default:
    {
      // Pozostałe (np. certyfikat wygasły) – opis z OpenSSL, jak WinSCP dla kodów spoza listy
      const char * s = X509_verify_cert_error_string(code);
      return s ? QString::fromUtf8(s) + '.' : tr("Unknown certificate verification error.");
    }
  }
}

QString hexDigest(const QByteArray & der, QCryptographicHash::Algorithm a)
{
  return QString::fromLatin1(QCryptographicHash::hash(der, a).toHex(':'));
}

} // namespace

const char * TlsCert::FtpsStorage = "FtpsCertificates";
const char * TlsCert::HttpsStorage = "HttpsCertificates";

TlsCertificate TlsCert::fromCurl(CURL * curl, long verifyResult, const QString & host)
{
  TlsCertificate c;
  curl_certinfo * info = nullptr;
  if (curl_easy_getinfo(curl, CURLINFO_CERTINFO, &info) != CURLE_OK || !info || info->num_of_certs < 1)
    return c;
  QByteArray pem;
  for (curl_slist * s = info->certinfo[0]; s; s = s->next)
    if (qstrncmp(s->data, "Cert:", 5) == 0)
      pem = QByteArray(s->data + 5);
  BIO * b = BIO_new_mem_buf(pem.constData(), int(pem.size()));
  X509 * x = PEM_read_bio_X509(b, nullptr, nullptr, nullptr);
  BIO_free(b);
  if (!x)
    return c;
  unsigned char * der = nullptr;
  const int derLen = i2d_X509(x, &der);
  const QByteArray d(reinterpret_cast<const char *>(der), derLen);
  OPENSSL_free(der);
  c.Sha256 = hexDigest(d, QCryptographicHash::Sha256);
  c.Sha1 = hexDigest(d, QCryptographicHash::Sha1);
  c.Subject = name(X509_get_subject_name(x));
  c.Issuer = name(X509_get_issuer_name(x));
  c.ValidFrom = date(X509_get0_notBefore(x));
  c.ValidTo = date(X509_get0_notAfter(x));
  // Klucz publiczny (SPKI) do przypięcia – po akceptacji przyjmujemy tylko ten klucz
  unsigned char * spki = nullptr;
  const int spkiLen = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(x), &spki);
  c.PinnedKey = "sha256//" + QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(spki), spkiLen),
                                                      QCryptographicHash::Sha256).toBase64();
  OPENSSL_free(spki);
  QStringList summary;
  if (verifyResult != X509_V_OK)
  {
    summary << verifyText(verifyResult);
    c.Failures |= 0x08;   // NE_SSL_UNTRUSTED
  }
  const QByteArray h = host.toUtf8();
  static const QRegularExpression ipRe(R"(^[0-9.]+$|:)");   // IPv4 albo IPv6
  const bool ip = ipRe.match(host).hasMatch();
  const int match = ip ? X509_check_ip_asc(x, h.constData(), 0) : X509_check_host(x, h.constData(), size_t(h.size()), 0, nullptr);
  if (match != 1)
  {
    summary << tr("Certificate was not issued for this server. You might be connecting to a server that is "
                  "pretending to be \"%1\".").arg(host);
    c.Failures |= 0x04;   // NE_SSL_IDMISMATCH
  }
  if (summary.isEmpty())
    summary << verifyText(X509_V_OK);
  c.Summary = summary.join(' ');
  X509_free(x);
  c.Valid = true;
  return c;
}

QString TlsCert::text(const TlsCertificate & c)
{
  return tr("Issuer:\n%1\nSubject:\n%2\nValid: %3 – %4\n\nFingerprints:\n- SHA-256: %5\n- SHA-1: %6\n\nSummary: %7")
    .arg(c.Issuer, c.Subject, c.ValidFrom, c.ValidTo, c.Sha256, c.Sha1, c.Summary);
}

bool TlsCert::isCached(const char * storage, const QString & siteKey, const TlsCertificate & c)
{
  IniFile ini;
  ini.load(Configuration::iniPath());
  const QString cached = ini.value(QString::fromLatin1(storage), siteKey);
  // "odcisk;błędy" – porównujemy odcisk (SHA-256 albo starszy SHA-1), bez względu na wielkość liter
  const QString fp = cached.section(';', 0, 0);
  return !fp.isEmpty() && (fp.compare(c.Sha256, Qt::CaseInsensitive) == 0 || fp.compare(c.Sha1, Qt::CaseInsensitive) == 0);
}

void TlsCert::cache(const char * storage, const QString & siteKey, const TlsCertificate & c)
{
  IniFile ini;
  ini.load(Configuration::iniPath());
  ini.setValue(QString::fromLatin1(storage), siteKey,
               c.Sha256 + ';' + QString("%1").arg(c.Failures, 2, 16, QChar('0')).toUpper());   // "%s;%2.2X"
  ini.save(Configuration::iniPath());
}

bool TlsCert::confirm(const char * storage, const QString & siteKey, const TlsCertificate & c,
                      const RemoteBackend::Callbacks & cb)
{
  if (!c.Valid)
    return false;
  if (isCached(storage, siteKey, c))
    return true;
  const int answer = cb.Certificate(siteKey, text(c), c.Sha256 + "\n" + c.Sha1);
  if (answer == 2)
    cache(storage, siteKey, c);
  return answer != 0;
}
#endif
