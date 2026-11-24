// SPDX-License-Identifier: GPL-3.0-or-later
#include "passwords.h"

#include <QMessageAuthenticationCode>
#include <QRandomGenerator>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace {

constexpr uchar SimpleMagic = 0xA3, SimpleFlag = 0xFF;
constexpr uchar SimpleInternal = 0x00, SimpleExternal = 0x01, SimpleInternal2 = 0x02;
constexpr int SimpleMaxLen = 50;
const char * const Hex = "0123456789ABCDEF";

void putChar(QByteArray & out, uchar ch)
{
  ch = uchar(~ch ^ SimpleMagic);
  out.append(Hex[ch >> 4]).append(Hex[ch & 0x0F]);
}

uchar nextChar(QByteArray & s)
{
  if (s.size() < 2)
    return 0;
  const int hi = int(QByteArray(Hex).indexOf(s[0])), lo = int(QByteArray(Hex).indexOf(s[1]));
  s.remove(0, 2);
  return uchar(~(((hi << 4) + lo) ^ SimpleMagic));
}

// ---- fcrypt (tryb 3: klucz 32, sól 16, MAC 10) ----
constexpr int KeyLen = 32, SaltLen = 16, MacLen = 10;

struct Fcrypt
{
  QByteArray EncKey, MacKey;
};

Fcrypt deriveKeys(const QString & password, const QByteArray & salt)
{
  const QByteArray pw = password.toUtf8();
  QByteArray k(2 * KeyLen + 2, '\0');   // + 2 bajty weryfikatora hasła (nieużywane)
  PKCS5_PBKDF2_HMAC_SHA1(pw.constData(), int(pw.size()), reinterpret_cast<const uchar *>(salt.constData()),
                         int(salt.size()), 1000, int(k.size()), reinterpret_cast<uchar *>(k.data()));
  return {k.left(KeyLen), k.mid(KeyLen, KeyLen)};
}

// AES CTR Gladmana: licznik 16 bajtów od zera, przed każdym blokiem zwiększany jako liczba
// little-endian na pierwszych 8 bajtach
QByteArray ctr(const QByteArray & key, const QByteArray & data)
{
  EVP_CIPHER_CTX * ctx = EVP_CIPHER_CTX_new();
  EVP_EncryptInit_ex(ctx, EVP_aes_256_ecb(), nullptr, reinterpret_cast<const uchar *>(key.constData()), nullptr);
  EVP_CIPHER_CTX_set_padding(ctx, 0);
  uchar nonce[16] = {}, block[16];
  QByteArray out = data;
  for (qsizetype i = 0; i < out.size(); ++i)
  {
    if (i % 16 == 0)
    {
      for (int j = 0; j < 8 && !++nonce[j]; ++j) {}
      int len = 0;
      EVP_EncryptUpdate(ctx, block, &len, nonce, 16);
    }
    out[i] = char(out[i] ^ block[i % 16]);
  }
  EVP_CIPHER_CTX_free(ctx);
  return out;
}

QByteArray mac(const QByteArray & key, const QByteArray & encrypted)
{
  return QMessageAuthenticationCode::hash(encrypted, key, QCryptographicHash::Sha1).left(MacLen);
}

// ---- ScramblePassword / UnscramblePassword ----
const uchar ScrambleTable[256] = {
    0, 223, 235, 233, 240, 185,  88, 102,  22, 130,  27,  53,  79, 125,  66, 201,
   90,  71,  51,  60, 134, 104, 172, 244, 139,  84,  91,  12, 123, 155, 237, 151,
  192,   6,  87,  32, 211,  38, 149,  75, 164, 145,  52, 200, 224, 226, 156,  50,
  136, 190, 232,  63, 129, 209, 181, 120,  28,  99, 168,  94, 198,  40, 238, 112,
   55, 217, 124,  62, 227,  30,  36, 242, 208, 138, 174, 231,  26,  54, 214, 148,
   37, 157,  19, 137, 187, 111, 228,  39, 110,  17, 197, 229, 118, 246, 153,  80,
   21, 128,  69, 117, 234,  35,  58,  67,  92,   7, 132, 189,   5, 103,  10,  15,
  252, 195,  70, 147, 241, 202, 107,  49,  20, 251, 133,  76, 204,  73, 203, 135,
  184,  78, 194, 183,   1, 121, 109,  11, 143, 144, 171, 161,  48, 205, 245,  46,
   31,  72, 169, 131, 239, 160,  25, 207, 218, 146,  43, 140, 127, 255,  81,  98,
   42, 115, 173, 142, 114,  13,   2, 219,  57,  56,  24, 126,   3, 230,  47, 215,
    9,  44, 159,  33, 249,  18,  93,  95,  29, 113, 220,  89,  97, 182, 248,  64,
   68,  34,   4,  82,  74, 196, 213, 165, 179, 250, 108, 254,  59,  14, 236, 175,
   85, 199,  83, 106,  77, 178, 167, 225,  45, 247, 163, 158,   8, 221,  61, 191,
  119,  16, 253, 105, 186,  23, 170, 100, 216,  65, 162, 122, 150, 176, 154, 193,
  206, 222, 188, 152, 210, 243,  96,  41,  86, 180, 101, 177, 166, 141, 212, 116};

QByteArray scramble(const QString & password)
{
  const QByteArray pw = password.toUtf8();
  const int len = int(pw.size());
  const int padding = (((len + 3) / 17) * 17 + 17) - 3 - len;
  QByteArray buf;
  for (int i = 0; i < padding; ++i)
  {
    int p;
    do p = int(QRandomGenerator::system()->bounded(1, 256)); while (p >= '0' && p <= '9');
    buf.append(char(p));
  }
  buf.append(char('0' + len % 10)).append(char('0' + (len / 10) % 10)).append(char('0' + (len / 100) % 10));
  buf.append(pw);
  int last = 31;
  for (qsizetype i = 0; i < buf.size(); ++i)
  {
    last = (last + uchar(buf[i])) % 255 + 1;
    buf[i] = char(ScrambleTable[last]);
  }
  return buf;
}

bool unscramble(QByteArray s, QString & password)
{
  static uchar unscrambleTable[256];
  static const bool init = [] { for (int i = 0; i < 256; ++i) unscrambleTable[ScrambleTable[i]] = uchar(i); return true; }();
  Q_UNUSED(init);
  int last = 31;
  for (qsizetype i = 0; i < s.size() && s[i] != '\0'; ++i)
  {
    int x = int(unscrambleTable[uchar(s[i])]) - 1 - (last % 255);
    if (x <= 0) x += 255;
    s[i] = char(x);
    last = (last + x) % 255 + 1;
  }
  qsizetype p = 0;
  while (p < s.size() && (s[p] < '0' || s[p] > '9')) ++p;
  if (s.size() - p < 3)
    return false;
  const int len = (s[p] - '0') + 10 * (s[p + 1] - '0') + 100 * (s[p + 2] - '0');
  const int total = ((len + 3) / 17) * 17 + 17;
  if (len < 0 || total != s.size() || total - p - 3 != len)
    return false;
  password = QString::fromUtf8(s.right(len));
  return true;
}

} // namespace

QByteArray Passwords::encrypt(const QString & password, const QString & key)
{
  if (password.isEmpty())
    return {};
  const QByteArray data = key.toUtf8() + password.toUtf8();
  QByteArray out;
  putChar(out, SimpleFlag);
  const int len = int(data.size());
  if (len > 255)
  {
    putChar(out, SimpleInternal2);
    putChar(out, uchar(len >> 8));
    putChar(out, uchar(len & 0xFF));
  }
  else
  {
    putChar(out, SimpleInternal);
    putChar(out, uchar(len));
  }
  const int dataLen = int(out.size() / 2) + 1 + len;
  const int shift = dataLen < SimpleMaxLen ? int(QRandomGenerator::system()->bounded(SimpleMaxLen - dataLen)) : 0;
  putChar(out, uchar(shift));
  for (int i = 0; i < shift; ++i)
    putChar(out, uchar(QRandomGenerator::system()->bounded(256)));
  for (const char c : data)
    putChar(out, uchar(c));
  while (out.size() < SimpleMaxLen * 2)
    putChar(out, uchar(QRandomGenerator::system()->bounded(256)));
  return out;
}

QString Passwords::decrypt(const QByteArray & stored, const QString & key)
{
  if (stored.isEmpty())
    return {};
  QByteArray s = stored.toUpper();
  int length;
  const uchar flag = nextChar(s);
  if (flag == SimpleFlag)
  {
    const uchar version = nextChar(s);
    if (version == SimpleInternal) length = nextChar(s);
    else if (version == SimpleInternal2) { length = nextChar(s) << 8; length += nextChar(s); }
    else length = -1;
  }
  else
    length = flag;
  if (length < 0)
    return {};
  s.remove(0, int(nextChar(s)) * 2);
  QByteArray result;
  for (int i = 0; i < length; ++i)
    result.append(char(nextChar(s)));
  if (flag == SimpleFlag)
  {
    const QByteArray k = key.toUtf8();
    if (!result.startsWith(k))
      return {};
    result.remove(0, k.size());
  }
  return QString::fromUtf8(result);
}

bool Passwords::isStrong(const QByteArray & stored)
{
  QByteArray s = stored.toUpper();
  return nextChar(s) == SimpleFlag && nextChar(s) == SimpleExternal;
}

QByteArray Passwords::strongEncrypt(const QString & password, const QString & masterPassword)
{
  QByteArray salt(SaltLen, '\0');
  RAND_bytes(reinterpret_cast<uchar *>(salt.data()), SaltLen);
  const Fcrypt k = deriveKeys(masterPassword, salt);
  const QByteArray enc = ctr(k.EncKey, scramble(password));
  QByteArray out;
  putChar(out, SimpleFlag);
  putChar(out, SimpleExternal);
  return out + (salt + enc + mac(k.MacKey, enc)).toHex().toUpper();
}

bool Passwords::strongDecrypt(const QByteArray & stored, const QString & masterPassword, QString & password)
{
  if (!isStrong(stored))
    return false;
  const QByteArray bin = QByteArray::fromHex(stored.mid(4));
  if (bin.size() <= SaltLen + MacLen)
    return false;
  const QByteArray salt = bin.left(SaltLen), enc = bin.mid(SaltLen, bin.size() - SaltLen - MacLen), m = bin.right(MacLen);
  const Fcrypt k = deriveKeys(masterPassword, salt);
  if (mac(k.MacKey, enc) != m)
    return false;
  return unscramble(ctr(k.EncKey, enc), password);
}

QByteArray Passwords::createVerifier(const QString & masterPassword)
{
  QByteArray salt(SaltLen, '\0'), dummy(SaltLen, '\0');
  RAND_bytes(reinterpret_cast<uchar *>(salt.data()), SaltLen);
  RAND_bytes(reinterpret_cast<uchar *>(dummy.data()), SaltLen);
  const Fcrypt k = deriveKeys(masterPassword, salt);
  return (salt + dummy + mac(k.MacKey, ctr(k.EncKey, dummy))).toHex().toUpper();
}

bool Passwords::verify(const QString & masterPassword, const QByteArray & verifierHex)
{
  const QByteArray v = QByteArray::fromHex(verifierHex);
  if (v.size() != 2 * SaltLen + MacLen)
    return false;
  const Fcrypt k = deriveKeys(masterPassword, v.left(SaltLen));
  return mac(k.MacKey, ctr(k.EncKey, v.mid(SaltLen, SaltLen))) == v.right(MacLen);
}

int Passwords::quality(const QString & password)
{
  if (password.isEmpty() || password.size() > 128)
    return -1;
  int a = 0, b = 0, c = 0, d = 0;
  for (const QChar ch : password)
  {
    if (ch.isLower()) a = 1;
    else if (ch.isUpper()) b = 1;
    else if (ch.isDigit()) c = 1;
    else d = 1;
  }
  return (password.size() >= 6 && a + b + c + d >= 2) ? 1 : 0;
}
