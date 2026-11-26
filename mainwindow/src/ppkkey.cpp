// SPDX-License-Identifier: GPL-3.0-or-later
// Format zgodny z PuTTY (sshpubk.c): nagłówki "Klucz: wartość", bloki base64 Public-Lines i
// Private-Lines, MAC sprawdzający integralność i poprawność hasła.
//   v2: klucz AES = SHA1(0,0,0,0 + hasło) || SHA1(0,0,0,1 + hasło), IV = 0, MAC = HMAC-SHA1
//       z kluczem SHA1("putty-private-key-file-mac-key" + hasło)
//   v3: Argon2 (id/i/d) z parametrów pliku daje 80 bajtów: klucz AES 32 | IV 16 | klucz MAC 32,
//       MAC = HMAC-SHA256 (bez szyfrowania – klucz MAC pusty)
#include "ppkkey.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QMap>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QStringList>

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("RemoteWorker", s); }

struct Parsed
{
  int Version = 0;
  QByteArray Algorithm, Encryption, Comment;
  QByteArray Public, Private, Mac;
  QMap<QByteArray, QByteArray> Fields;   // pozostałe nagłówki (Key-Derivation, Argon2-*)
};

bool parse(const QByteArray & data, Parsed & p, QString & error)
{
  QList<QByteArray> lines = data.split('\n');
  for (QByteArray & l : lines)
    l = l.trimmed();
  int i = 0;
  auto header = [&](QByteArray & key, QByteArray & value) {
    while (i < lines.size() && lines[i].isEmpty()) ++i;
    if (i >= lines.size()) return false;
    const qsizetype c = lines[i].indexOf(": ");
    if (c < 0) return false;
    key = lines[i].left(c);
    value = lines[i].mid(c + 2);
    ++i;
    return true;
  };
  auto block = [&](const QByteArray & countText, QByteArray & out) {
    bool ok = false;
    const int n = countText.toInt(&ok);
    if (!ok || n < 0 || i + n > lines.size()) return false;
    QByteArray b64;
    for (int k = 0; k < n; ++k) b64 += lines[i++];
    out = QByteArray::fromBase64(b64);
    return true;
  };
  QByteArray key, value;
  if (!header(key, value) || !key.startsWith("PuTTY-User-Key-File-"))
  {
    error = tr("Unable to load private key file \"%1\".");
    return false;
  }
  p.Version = key.mid(20).toInt();
  p.Algorithm = value;
  if (p.Version != 2 && p.Version != 3)
  {
    error = tr("File '%1' does not contain private key in known format.");
    return false;
  }
  while (header(key, value))
  {
    if (key == "Encryption") p.Encryption = value;
    else if (key == "Comment") p.Comment = value;
    else if (key == "Public-Lines") { if (!block(value, p.Public)) break; }
    else if (key == "Private-Lines") { if (!block(value, p.Private)) break; }
    else if (key == "Private-MAC") p.Mac = QByteArray::fromHex(value);
    else p.Fields.insert(key, value);
  }
  if (p.Public.isEmpty() || p.Private.isEmpty() || p.Mac.isEmpty() ||
      (p.Encryption != "none" && p.Encryption != "aes256-cbc"))
  {
    error = tr("Unable to load private key file \"%1\".");
    return false;
  }
  return true;
}

// ---- pomocnicze: łańcuchy SSH (uint32 długość + dane) ----
void putString(QByteArray & out, const QByteArray & s)
{
  const quint32 n = quint32(s.size());
  const char len[4] = {char(n >> 24), char(n >> 16), char(n >> 8), char(n)};
  out.append(len, 4);
  out.append(s);
}
void putUint32(QByteArray & out, quint32 n)
{
  const char b[4] = {char(n >> 24), char(n >> 16), char(n >> 8), char(n)};
  out.append(b, 4);
}

class Reader
{
public:
  explicit Reader(const QByteArray & d) : FData(d) {}
  bool string(QByteArray & s)
  {
    if (FPos + 4 > FData.size()) return false;
    const auto * u = reinterpret_cast<const uchar *>(FData.constData() + FPos);
    const quint32 n = (quint32(u[0]) << 24) | (quint32(u[1]) << 16) | (quint32(u[2]) << 8) | u[3];
    if (FPos + 4 + qint64(n) > FData.size()) return false;
    s = FData.mid(FPos + 4, n);
    FPos += 4 + n;
    return true;
  }
  QByteArray next() { QByteArray s; FOk = FOk && string(s); return s; }
  bool ok() const { return FOk; }
private:
  QByteArray FData;
  qsizetype FPos = 0;
  bool FOk = true;
};

QByteArray mpint(const QByteArray & magnitude)   // liczba bez znaku → mpint SSH (z 0x00, gdy najstarszy bit)
{
  QByteArray m = magnitude;
  while (m.size() > 1 && m[0] == 0 && !(uchar(m[1]) & 0x80)) m.remove(0, 1);
  if (!m.isEmpty() && (uchar(m[0]) & 0x80)) m.prepend('\0');
  return m;
}

bool aes256cbcDecrypt(const QByteArray & key, const QByteArray & iv, QByteArray & data)
{
  if (data.size() % 16 != 0) return false;
  EVP_CIPHER_CTX * ctx = EVP_CIPHER_CTX_new();
  bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, reinterpret_cast<const uchar *>(key.constData()),
                               reinterpret_cast<const uchar *>(iv.constData())) == 1 &&
            EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
  QByteArray out(data.size(), Qt::Uninitialized);
  int len = 0, fin = 0;
  ok = ok && EVP_DecryptUpdate(ctx, reinterpret_cast<uchar *>(out.data()), &len,
                               reinterpret_cast<const uchar *>(data.constData()), int(data.size())) == 1 &&
       EVP_DecryptFinal_ex(ctx, reinterpret_cast<uchar *>(out.data()) + len, &fin) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (ok) data = out.left(len + fin);
  return ok;
}

bool aes256cbcEncrypt(const QByteArray & key, const QByteArray & iv, QByteArray & data)
{
  if (data.size() % 16 != 0) return false;
  EVP_CIPHER_CTX * ctx = EVP_CIPHER_CTX_new();
  bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, reinterpret_cast<const uchar *>(key.constData()),
                               reinterpret_cast<const uchar *>(iv.constData())) == 1 &&
            EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
  QByteArray out(data.size() + 16, Qt::Uninitialized);
  int len = 0, fin = 0;
  ok = ok && EVP_EncryptUpdate(ctx, reinterpret_cast<uchar *>(out.data()), &len,
                               reinterpret_cast<const uchar *>(data.constData()), int(data.size())) == 1 &&
       EVP_EncryptFinal_ex(ctx, reinterpret_cast<uchar *>(out.data()) + len, &fin) == 1;
  EVP_CIPHER_CTX_free(ctx);
  if (ok) data = out.left(len + fin);
  return ok;
}

bool argon2(const QByteArray & flavour, const QByteArray & pass, const QByteArray & salt, quint32 memory, quint32 passes,
            quint32 parallelism, QByteArray & out)
{
  const char * name = flavour == "Argon2id" ? "ARGON2ID" : flavour == "Argon2i" ? "ARGON2I" : flavour == "Argon2d" ? "ARGON2D" : nullptr;
  if (!name) return false;
  EVP_KDF * kdf = EVP_KDF_fetch(nullptr, name, nullptr);   // OpenSSL ≥ 3.2
  if (!kdf) return false;
  EVP_KDF_CTX * ctx = EVP_KDF_CTX_new(kdf);
  EVP_KDF_free(kdf);
  uint32_t threads = 1, lanes = parallelism, iter = passes, mem = memory;
  QByteArray p = pass, s = salt;
  OSSL_PARAM params[] = {
    OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, p.data(), size_t(p.size())),
    OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, s.data(), size_t(s.size())),
    OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &iter),
    OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_THREADS, &threads),
    OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
    OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &mem),
    OSSL_PARAM_construct_end()};
  out.resize(80);
  const bool ok = EVP_KDF_derive(ctx, reinterpret_cast<uchar *>(out.data()), size_t(out.size()), params) == 1;
  EVP_KDF_CTX_free(ctx);
  return ok;
}

// Pola klucza prywatnego w kolejności openssh-key-v1 (PROTOCOL.key / sshkey_private_serialize)
bool opensshPrivateFields(const QByteArray & alg, const QByteArray & pub, const QByteArray & priv, QByteArray & out)
{
  Reader rp(pub), rk(priv);
  rp.next();   // nazwa algorytmu
  if (alg == "ssh-rsa")
  {
    const QByteArray e = rp.next(), n = rp.next();
    const QByteArray d = rk.next(), p = rk.next(), q = rk.next(), iqmp = rk.next();
    if (!rp.ok() || !rk.ok()) return false;
    for (const QByteArray & f : {n, e, d, iqmp, p, q}) putString(out, f);
    return true;
  }
  if (alg == "ssh-dss")
  {
    const QByteArray p = rp.next(), q = rp.next(), g = rp.next(), y = rp.next(), x = rk.next();
    if (!rp.ok() || !rk.ok()) return false;
    for (const QByteArray & f : {p, q, g, y, x}) putString(out, f);
    return true;
  }
  if (alg.startsWith("ecdsa-sha2-"))
  {
    const QByteArray curve = rp.next(), point = rp.next(), d = rk.next();
    if (!rp.ok() || !rk.ok()) return false;
    for (const QByteArray & f : {curve, point, mpint(d)}) putString(out, f);
    return true;
  }
  if (alg == "ssh-ed25519")
  {
    // PuTTY: ziarno 32 bajty (little-endian, bez redukcji); OpenSSH: pk i sk = ziarno || pk
    const QByteArray pk = rp.next();
    QByteArray seed = rk.next();
    if (!rp.ok() || !rk.ok() || pk.size() != 32 || seed.size() > 32) return false;
    seed.append(QByteArray(32 - seed.size(), '\0'));   // mp_get_byte: zera z przodu liczby = na końcu LE
    putString(out, pk);
    putString(out, seed + pk);
    return true;
  }
  return false;
}

} // namespace

bool Ppk::isPpk(const QByteArray & fileContents)
{
  return fileContents.startsWith("PuTTY-User-Key-File-");
}

bool Ppk::readInfo(const QByteArray & fileContents, Info & info, QString & error)
{
  Parsed p;
  if (!parse(fileContents, p, error))
    return false;
  info.Version = p.Version;
  info.Algorithm = QString::fromLatin1(p.Algorithm);
  info.Comment = QString::fromUtf8(p.Comment);
  info.Encrypted = p.Encryption != "none";
  return true;
}

bool Ppk::publicKeyLine(const QByteArray & fileContents, QString & line, QString & comment, QString & error)
{
  Parsed p;
  if (!parse(fileContents, p, error))
    return false;
  comment = QString::fromUtf8(p.Comment);
  line = QString::fromLatin1(p.Algorithm) + ' ' + QString::fromLatin1(p.Public.toBase64());
  if (!comment.isEmpty())
    line += ' ' + comment;
  return true;
}

bool Ppk::toOpenSsh(const QByteArray & fileContents, const QString & passphrase, QByteArray & pem, QString & error)
{
  Parsed p;
  if (!parse(fileContents, p, error))
    return false;
  const bool encrypted = p.Encryption != "none";
  const QByteArray pass = encrypted ? passphrase.toUtf8() : QByteArray();
  QByteArray priv = p.Private, macKey;
  if (p.Version == 2)
  {
    if (encrypted)
    {
      const QByteArray key = (QCryptographicHash::hash(QByteArray(4, '\0') + pass, QCryptographicHash::Sha1) +
                              QCryptographicHash::hash(QByteArray("\0\0\0\1", 4) + pass, QCryptographicHash::Sha1)).left(32);
      if (!aes256cbcDecrypt(key, QByteArray(16, '\0'), priv))
      {
        error = tr("Wrong passphrase.");
        return false;
      }
    }
    macKey = QCryptographicHash::hash("putty-private-key-file-mac-key" + pass, QCryptographicHash::Sha1);
  }
  else if (encrypted)
  {
    QByteArray k;
    if (!argon2(p.Fields.value("Key-Derivation"), pass, QByteArray::fromHex(p.Fields.value("Argon2-Salt")),
                p.Fields.value("Argon2-Memory").toUInt(), p.Fields.value("Argon2-Passes").toUInt(),
                p.Fields.value("Argon2-Parallelism").toUInt(), k))
    {
      error = tr("Unable to load private key file \"%1\".") + "\n" + "Argon2 (OpenSSL 3.2+)";
      return false;
    }
    if (!aes256cbcDecrypt(k.left(32), k.mid(32, 16), priv))
    {
      error = tr("Wrong passphrase.");
      return false;
    }
    macKey = k.mid(48, 32);
  }
  // MAC obejmuje algorytm, szyfrowanie, komentarz, część publiczną i prywatną (z dopełnieniem)
  QByteArray macData;
  for (const QByteArray & f : {p.Algorithm, p.Encryption, p.Comment, p.Public, priv})
    putString(macData, f);
  const QByteArray mac = QMessageAuthenticationCode::hash(
    macData, macKey, p.Version == 2 ? QCryptographicHash::Sha1 : QCryptographicHash::Sha256);
  if (mac != p.Mac)
  {
    error = encrypted ? tr("Wrong passphrase.") : tr("Unable to load private key file \"%1\".");
    return false;
  }

  QByteArray fields;
  if (!opensshPrivateFields(p.Algorithm, p.Public, priv, fields))
  {
    error = tr("Unable to load private key file \"%1\".");
    return false;
  }
  // openssh-key-v1 bez szyfrowania
  QByteArray inner;
  const quint32 check = QRandomGenerator::system()->generate();
  putUint32(inner, check);
  putUint32(inner, check);
  putString(inner, p.Algorithm);
  inner += fields;
  putString(inner, p.Comment);
  for (char pad = 1; inner.size() % 8 != 0; ++pad)
    inner.append(pad);
  QByteArray blob("openssh-key-v1", 15);   // z kończącym zerem
  putString(blob, "none");
  putString(blob, "none");
  putString(blob, QByteArray());
  putUint32(blob, 1);
  putString(blob, p.Public);
  putString(blob, inner);
  pem = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
  const QByteArray b64 = blob.toBase64();
  for (qsizetype i = 0; i < b64.size(); i += 70)
    pem += b64.mid(i, 70) + '\n';
  pem += "-----END OPENSSH PRIVATE KEY-----\n";
  return true;
}

bool Ppk::fromOpenSsh(const QByteArray & pem, const QString & comment, const QString & passphrase, QByteArray & ppk,
                      QString & error)
{
  error = tr("File '%1' does not contain private key in known format.");
  QByteArray b64;
  for (const QByteArray & l : pem.split('\n'))
    if (!l.startsWith("-----"))
      b64 += l.trimmed();
  const QByteArray blob = QByteArray::fromBase64(b64);
  static const QByteArray magic("openssh-key-v1", 15);
  if (!blob.startsWith(magic))
    return false;
  // szyfr, KDF, opcje KDF, uint32 liczba kluczy, klucz publiczny, część prywatna (PROTOCOL.key)
  qsizetype pos = magic.size();
  auto readU32 = [&](quint32 & v) {
    if (pos + 4 > blob.size()) return false;
    const auto * u = reinterpret_cast<const uchar *>(blob.constData() + pos);
    v = (quint32(u[0]) << 24) | (quint32(u[1]) << 16) | (quint32(u[2]) << 8) | u[3];
    pos += 4;
    return true;
  };
  auto readStr = [&](QByteArray & s) {
    quint32 n = 0;
    if (!readU32(n) || pos + qint64(n) > blob.size()) return false;
    s = blob.mid(pos, n);
    pos += n;
    return true;
  };
  QByteArray cipher, tmp, pub, priv;
  quint32 nkeys = 0;
  if (!readStr(cipher) || cipher != "none" || !readStr(tmp) || !readStr(tmp) || !readU32(nkeys) || nkeys != 1 ||
      !readStr(pub) || !readStr(priv))
    return false;
  if (priv.size() < 8 || priv.left(4) != priv.mid(4, 4))
    return false;
  Reader rest(priv.mid(8));
  const QByteArray alg = rest.next();
  QByteArray privBlob;
  if (alg == "ssh-rsa")
  {
    rest.next(); rest.next();   // n, e
    const QByteArray d = rest.next(), iqmp = rest.next(), p = rest.next(), q = rest.next();
    for (const QByteArray & f : {d, p, q, iqmp}) putString(privBlob, f);
  }
  else if (alg == "ssh-dss")
  {
    rest.next(); rest.next(); rest.next(); rest.next();   // p, q, g, y
    putString(privBlob, rest.next());
  }
  else if (alg.startsWith("ecdsa-sha2-"))
  {
    rest.next(); rest.next();   // krzywa, punkt
    putString(privBlob, rest.next());
  }
  else if (alg == "ssh-ed25519")
  {
    rest.next();   // pk
    const QByteArray sk = rest.next();
    if (sk.size() != 64)
      return false;
    putString(privBlob, sk.left(32));   // ziarno (eddsa_private_blob)
  }
  else
    return false;
  if (!rest.ok())
    return false;

  // Szyfrowanie i MAC jak w PuTTY (ppk_save_sb, wersja 3)
  const bool encrypt = !passphrase.isEmpty();
  const QByteArray encryption = encrypt ? "aes256-cbc" : "none";
  const QByteArray commentBytes = comment.toUtf8();
  QByteArray privPadded = privBlob;
  if (encrypt)
  {
    // Dopełnienie do 16 bajtów: początek skrótu SHA-1 części prywatnej (jak PuTTY)
    const QByteArray pad = QCryptographicHash::hash(privBlob, QCryptographicHash::Sha1);
    privPadded += pad.left((16 - privBlob.size() % 16) % 16);
  }
  QByteArray macKey;
  const quint32 memory = 8192, passes = 13, parallelism = 1;
  QByteArray salt;
  if (encrypt)
  {
    salt.resize(16);
    for (char & c : salt) c = char(QRandomGenerator::system()->generate() & 0xff);
    QByteArray kk;
    if (!argon2("Argon2id", passphrase.toUtf8(), salt, memory, passes, parallelism, kk))
    {
      error = "Argon2 (OpenSSL 3.2+)";
      return false;
    }
    if (!aes256cbcEncrypt(kk.left(32), kk.mid(32, 16), privPadded))
    {
      error = tr("Unable to load private key file \"%1\".");
      return false;
    }
    macKey = kk.mid(48, 32);
  }
  QByteArray macData;   // MAC liczony z części prywatnej przed szyfrowaniem (z dopełnieniem)
  QByteArray privPlainPadded = privBlob;
  if (encrypt)
    privPlainPadded += QCryptographicHash::hash(privBlob, QCryptographicHash::Sha1).left((16 - privBlob.size() % 16) % 16);
  for (const QByteArray & f : {alg, encryption, commentBytes, pub, privPlainPadded})
    putString(macData, f);
  const QByteArray mac = QMessageAuthenticationCode::hash(macData, macKey, QCryptographicHash::Sha256);

  auto lines = [](const QByteArray & data) {
    const QByteArray b = data.toBase64();
    QByteArray out;
    int n = 0;
    for (qsizetype i = 0; i < b.size(); i += 64, ++n)
      out += b.mid(i, 64) + '\n';
    return QPair<int, QByteArray>(n, out);
  };
  const auto pubLines = lines(pub), privLines = lines(privPadded);
  ppk = "PuTTY-User-Key-File-3: " + alg + "\n";
  ppk += "Encryption: " + encryption + "\n";
  ppk += "Comment: " + commentBytes + "\n";
  ppk += "Public-Lines: " + QByteArray::number(pubLines.first) + "\n" + pubLines.second;
  if (encrypt)
  {
    ppk += "Key-Derivation: Argon2id\n";
    ppk += "Argon2-Memory: " + QByteArray::number(memory) + "\n";
    ppk += "Argon2-Passes: " + QByteArray::number(passes) + "\n";
    ppk += "Argon2-Parallelism: " + QByteArray::number(parallelism) + "\n";
    ppk += "Argon2-Salt: " + salt.toHex() + "\n";
  }
  ppk += "Private-Lines: " + QByteArray::number(privLines.first) + "\n" + privLines.second;
  ppk += "Private-MAC: " + mac.toHex() + "\n";
  error.clear();
  return true;
}
