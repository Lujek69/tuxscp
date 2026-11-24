// SPDX-License-Identifier: GPL-3.0-or-later
// Dane strony (TSessionData) i ich zapis w pliku zgodnym z WinSCP.ini.
#pragma once

#include <QList>
#include <QMap>
#include <QMetaType>
#include <QString>

// TFSProtocol z rdzenia WinSCP (wartości jak w WinSCP.ini)
enum FSProtocol { fsSCPonly = 0, fsSFTP = 1, fsSFTPonly = 2, fsFTP = 5, fsWebDAV = 6, fsS3 = 7 };

struct SessionData
{
  QString Name;               // nazwa strony, może zawierać '/' (foldery)
  int Protocol = fsSFTP;
  QString HostName;
  int PortNumber = 22;
  int Ftps = 0;               // TFtps: 0 brak, 1 TLS/SSL niejawne, 3 TLS/SSL jawne (AUTH TLS)
  QString UserName;
  QString Password;           // nigdy nie zapisywane na dysk
  QString PublicKeyFile;
  QString RemoteDirectory;
  QString LocalDirectory;
  QString Note;
  QString ProxyPassword, TunnelPassword;   // jak Password – tylko w pamięci

  // Pozostałe ustawienia strony (Zaawansowane ustawienia witryny) pod nazwami kluczy z WinSCP.ini,
  // w postaci zapisanej w pliku. Brak klucza = wartość domyślna WinSCP (jak DoSave, który pomija
  // wartości domyślne). Nieznane klucze też tu trafiają, żeby zapis ich nie gubił.
  QMap<QString, QString> Options;

  // Hasła zapisane w WinSCP.ini (Password, ProxyPasswordEnc, TunnelPassword – zaszyfrowane jak
  // w WinSCP) <-> pola Password, ProxyPassword, TunnelPassword. master: hasło główne albo pusty.
  bool loadPasswords(const QString & master, QString & error);
  // save = false: bez hasła sesji i tunelu (hasło pośrednika WinSCP zapisuje zawsze); puste pole
  // przy save = true zostawia hasło już zapisane
  void storePasswords(bool save, const QString & master);
  bool hasPassword() const { return !Password.isEmpty() || !TunnelPassword.isEmpty(); }
  bool hasStoredPassword() const { return Options.contains("Password") || Options.contains("PasswordPlain"); }
  bool needsMasterPassword() const;   // któreś hasło zaszyfrowane hasłem głównym
  QString option(const QString & key, const QString & def = QString()) const;
  int optionInt(const QString & key, int def) const;
  bool optionBool(const QString & key, bool def) const { return optionInt(key, def ? 1 : 0) != 0; }
  void setOption(const QString & key, const QString & value, const QString & def = QString());
  void setOptionInt(const QString & key, int value, int def) { setOption(key, QString::number(value), QString::number(def)); }
  void setOptionBool(const QString & key, bool value, bool def) { setOptionInt(key, value ? 1 : 0, def ? 1 : 0); }

  QString defaultName() const;          // "user@host" jak TSessionData::GetDefaultSessionName
  QString sessionName() const { return Name.isEmpty() ? defaultName() : Name; }
  static int defaultPort(int protocol);
  // sftp://user@host:port/path, z opcjonalnym -privatekey=… (jak linia poleceń WinSCP)
  static bool parseUrl(const QString & url, SessionData & out);
};

Q_DECLARE_METATYPE(SessionData)

// Strony w ~/.config/LinuxSCP/WinSCP.ini, sekcje [Sessions\<nazwa zakodowana jak w WinSCP>]
class SiteStore
{
public:
  static QString path();
  static QList<SessionData> load() { return loadFrom(path()); }
  static QList<SessionData> loadFrom(const QString & iniPath);   // także cudzy WinSCP.ini (import)
  static bool save(const QList<SessionData> & sites);
  static bool saveSite(const SessionData & site);   // dodaj albo zastąp
  static bool removeSite(const QString & name);
  static QString encodeName(const QString & name);
  static QString decodeName(const QString & encoded);
};
