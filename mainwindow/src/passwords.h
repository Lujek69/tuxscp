// SPDX-License-Identifier: GPL-3.0-or-later
// Hasła zapisane w WinSCP.ini – ten sam format co WinSCP, więc plik działa w obu programach:
//  - bez hasła głównego: zaciemnienie kluczem "użytkownik+host" (core/Security.cpp, EncryptPassword),
//  - z hasłem głównym: AES-256 (CTR), klucze z PBKDF2-HMAC-SHA1 (1000 iteracji), MAC HMAC-SHA1
//    (core/Cryptography.cpp, AES256EncyptWithMAC – format "fcrypt" Briana Gladmana), w opakowaniu
//    "zewnętrznego" hasła (PWALG_SIMPLE_EXTERNAL).
#pragma once

#include <QByteArray>
#include <QString>

namespace Passwords
{
  QByteArray encrypt(const QString & password, const QString & key);   // EncryptPassword
  QString decrypt(const QByteArray & stored, const QString & key);      // DecryptPassword
  bool isStrong(const QByteArray & stored);                             // zaszyfrowane hasłem głównym
  // AES z hasłem głównym (TWinConfiguration::StronglyRecryptPassword / DecryptPassword)
  QByteArray strongEncrypt(const QString & password, const QString & masterPassword);
  bool strongDecrypt(const QByteArray & stored, const QString & masterPassword, QString & password);

  QByteArray createVerifier(const QString & masterPassword);            // AES256CreateVerifier (hex)
  bool verify(const QString & masterPassword, const QByteArray & verifierHex);
  int quality(const QString & password);                                // IsValidPassword: -1, 0, 1
}
