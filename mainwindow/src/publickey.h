// SPDX-License-Identifier: GPL-3.0-or-later
// Instalacja klucza publicznego na serwerze (TTerminalManager::UploadPublicKey): wybór pliku klucza,
// pytanie przy serwerze innym niż OpenSSH, dopisanie linii do ~/.ssh/authorized_keys i komunikat.
// W otwartej sesji (Sesja > Zainstaluj klucz publiczny) albo przez tymczasowe połączenie z oknem
// łączenia (Zaawansowane ustawienia strony > Uwierzytelnianie > Narzędzia).
#pragma once

#include <QString>

class QWidget;
class RemoteFileSystem;
class SessionData;

namespace PublicKey
{
  // fs = otwarta sesja SFTP; fileName – plik startowy, po wyborze wybrany plik. false = anulowano okno pliku
  bool upload(QWidget * parent, RemoteFileSystem * fs, QString & fileName);
  bool upload(QWidget * parent, const SessionData & data, QString & fileName);

  // Okno "Klucz publiczny" (PrivateKeyViewButton): linia do authorized_keys z możliwością skopiowania
  void display(QWidget * parent, const QString & fileName);
}
