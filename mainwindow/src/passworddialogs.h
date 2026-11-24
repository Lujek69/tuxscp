// SPDX-License-Identifier: GPL-3.0-or-later
// Okna haseł z WinSCP budowane jak TCustomDialog (forms/Custom.cpp, windows/UserInterface.cpp):
// TMasterPasswordDialog i TSaveSessionDialog.
#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace PasswordDialogs
{
  // DoMasterPasswordDialog(): bieżące hasło główne, sprawdzone weryfikatorem; pusty = anulowano
  QString askMasterPassword(QWidget * parent);
  // DoChangeMasterPasswordDialog(): nowe hasło (z potwierdzeniem); przy włączonym haśle głównym
  // także bieżące, które zostaje zapamiętane do przeszyfrowania
  bool changeMasterPassword(QWidget * parent, QString & newPassword);
  // Preferencje > Bezpieczeństwo: włączenie, zmiana, wyłączenie (z komunikatem jak w WinSCP)
  void useMasterPassword(QWidget * parent, bool on);
  void setMasterPassword(QWidget * parent);

  // TSaveSessionDialog: nazwa, folder, "Zapisz hasło" (tekst zależny od hasła głównego)
  bool saveSession(QWidget * parent, QString & name, bool & savePassword, bool canSavePassword,
                   bool notRecommended, const QStringList & folders);
}
