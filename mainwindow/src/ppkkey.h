// SPDX-License-Identifier: GPL-3.0-or-later
// Klucze prywatne PuTTY (.ppk, wersje 2 i 3, także zaszyfrowane) – format domyślny w WinSCP.
// libssh ich nie zna, więc klucz jest odczytywany i zamieniany w pamięci na format OpenSSH
// ("openssh-key-v1"), z którego libssh już korzysta.
#pragma once

#include <QByteArray>
#include <QString>
#include <functional>

namespace Ppk
{
  bool isPpk(const QByteArray & fileContents);

  struct Info
  {
    int Version = 0;
    QString Algorithm;   // np. "ssh-ed25519"
    QString Comment;
    bool Encrypted = false;
  };
  bool readInfo(const QByteArray & fileContents, Info & info, QString & error);
  // Linia "algorytm base64 komentarz" do authorized_keys (Public-Lines są niezaszyfrowane)
  bool publicKeyLine(const QByteArray & fileContents, QString & line, QString & comment, QString & error);

  // Zwraca klucz w PEM "-----BEGIN OPENSSH PRIVATE KEY-----" (bez szyfrowania). Przy złym haśle
  // (niezgodny MAC) – false i error = "Wrong passphrase.".
  bool toOpenSsh(const QByteArray & fileContents, const QString & passphrase, QByteArray & pem, QString & error);

  // Odwrotnie (PuTTYgen: Load + Save private key): klucz "openssh-key-v1" bez szyfrowania → .ppk w wersji 3;
  // z hasłem zaszyfrowany (Argon2id + AES-256-CBC, jak domyślnie w PuTTYgen)
  bool fromOpenSsh(const QByteArray & pem, const QString & comment, const QString & passphrase, QByteArray & ppk,
                   QString & error);
}
