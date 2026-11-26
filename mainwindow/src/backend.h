// SPDX-License-Identifier: GPL-3.0-or-later
// Interfejs protokołu (odpowiednik TCustomFileSystem z rdzenia WinSCP: TSFTPFileSystem,
// TSCPFileSystem, TFTPFileSystem). Wspólna logika – przesyłanie, synchronizacja, operacje
// na plikach, pytania do użytkownika – jest w RemoteWorker i woła tylko te metody.
// Wszystkie wywołania z jednego wątku (wątku RemoteWorker).
#pragma once

#include "sessiondata.h"

#include <QMetaType>
#include <QString>
#include <QVector>
#include <functional>
#include <memory>

struct RemoteEntry  // bez QIcon – ikony tworzy wątek GUI
{
  QString Name;
  bool IsDir = false;     // katalog albo dowiązanie do katalogu
  bool IsLink = false;
  qint64 Size = 0;
  qint64 MTime = 0;       // sekundy od epoki (UTC)
  int MTimePrecision = 0; // 0 = sekundy, 1 = minuty, 2 = dni (LIST na FTP) – jak TModificationFmt
  quint32 Mode = 0;
  QString Owner;
  QString Group;
  QString LinkTarget;
};
Q_DECLARE_METATYPE(RemoteEntry)

struct RemoteStat
{
  bool IsDir = false;
  bool IsLink = false;
  qint64 Size = 0;
  qint64 MTime = 0;
  int MTimePrecision = 0;
  quint32 Mode = 0;
};

// Okno "Informacje o serwerze/protokole" (TSessionInfo + TFileSystemInfo z rdzenia WinSCP)
struct SessionInfo
{
  QString RemoteSystem, SecurityProtocol, SshImplementation;
  QString CipherCS, CipherSC, CompressionCS, CompressionSC;
  QString HostKeyAlgorithm, HostKeySha256, HostKeyMd5;
  QString CertSha256, CertSha1, CertText;
  QString AdditionalInfo;
  // Możliwości protokołu (fc* w TFSCapability) – tak, jak je obsługuje ten port
  bool ModeChanging = false, OwnerGroupChanging = false, AnyCommand = false, ShellAnyCommand = false;
  bool SymbolicLink = false, HardLink = false, UserGroupListing = false, RemoteCopy = false;
  bool CheckingSpace = false, Checksum = false, NativeTextMode = false;
  bool Locking = false;   // fcLocking (WebDAV LOCK/UNLOCK)
};
Q_DECLARE_METATYPE(SessionInfo)

struct SpaceAvailable   // TSpaceAvailable; 0 = nieznane
{
  qint64 BytesOnDevice = 0, UnusedBytesOnDevice = 0, BytesAvailableToUser = 0, UnusedBytesAvailableToUser = 0;
  qint64 BytesPerAllocationUnit = 0;
};
Q_DECLARE_METATYPE(SpaceAvailable)

class RemoteBackend
{
public:
  struct Callbacks
  {
    std::function<void(const QString & message)> Progress;
    // 0 = anuluj, 1 = połącz raz, 2 = akceptuj na stałe (klucz hosta SSH albo certyfikat TLS)
    std::function<int(const QString & host, const QString & keyType, const QString & fingerprint, bool changed)> HostKey;
    std::function<QString(const QString & title, const QString & prompt, bool echo)> Ask;   // pusty = anuluj
    // Certyfikat TLS spoza pamięci: 0 = anuluj, 1 = tylko teraz, 2 = zapamiętaj (VERIFY_CERT_PROMPT3)
    std::function<int(const QString & siteKey, const QString & details, const QString & fingerprints)> Certificate;
    std::function<void(const QString & banner)> Banner;   // baner serwera SSH (przed uwierzytelnieniem)
  };
  using Progress = std::function<bool(qint64 delta)>;   // false = przerwij
  enum IoResult { IoOk, IoFailed, IoCanceled };

  virtual ~RemoteBackend() = default;

  static std::unique_ptr<RemoteBackend> create(int fsProtocol);

  virtual bool open(const SessionData & data, const Callbacks & callbacks, QString & error) = 0;
  virtual void close() = 0;
  virtual bool isConnected() const = 0;
  virtual QString homeDirectory() = 0;
  virtual QString protocolName() const = 0;   // pasek stanu: "SFTP-3", "SCP", "FTP", "FTPS"
  virtual SessionInfo sessionInfo() { return {}; }
  virtual bool spaceAvailable(const QString & path, SpaceAvailable & out) { Q_UNUSED(path); Q_UNUSED(out); return false; }
  virtual bool isEncrypted() const { return true; }
  // Początek operacji użytkownika (np. FTP czyści zapamiętane listingi katalogów)
  virtual void beginOperation() {}
  // Koniec przesyłania: dokończ odłożone potwierdzenia (SCP: zamknięcie kanału "scp -t"; libssh
  // nie czyta odpowiedzi po ostatnim pliku, więc bez tego czas pliku mógłby być ustawiony później)
  virtual void endOperation() {}
  // Pliki, które operacja zaraz pobierze (w tej kolejności) – SCP pobiera je jednym "scp -f"
  virtual void prefetchDownloads(const QStringList & remoteFiles) { Q_UNUSED(remoteFiles); }

  virtual bool list(const QString & dir, QVector<RemoteEntry> & out) = 0;   // dowiązania rozwiązane
  virtual bool stat(const QString & path, RemoteStat & st) = 0;             // podąża za dowiązaniami
  virtual bool lstat(const QString & path, RemoteStat & st) = 0;
  virtual QString readLink(const QString &) { return {}; }
  virtual bool mkdir(const QString & path, int mode) = 0;                    // mode < 0 = domyślne serwera
  virtual bool rmdir(const QString & path) = 0;
  virtual bool unlink(const QString & path) = 0;
  virtual bool rename(const QString & from, const QString & to) = 0;
  virtual bool chmod(const QString & path, quint32 mode) = 0;
  virtual bool setModificationTime(const QString & path, qint64 mtime) = 0;
  // mtime: czas modyfikacji źródła – protokoły, które ustawiają go przy wysyłaniu (WebDAV X-OC-Mtime)
  // offset > 0: wznowienie – dane od tego miejsca dopisywane do istniejącego pliku (.filepart)
  virtual IoResult upload(const QString & localFile, const QString & remoteFile, qint64 size, quint32 mode,
                          qint64 mtime, const Progress & progress, qint64 offset) = 0;
  virtual IoResult download(const QString & remoteFile, const QString & localFile, qint64 size,
                            const Progress & progress, qint64 offset) = 0;
  // Właściciel i grupa (fcChangeOwner/fcChangeGroup); pusty = bez zmian
  virtual bool canChangeOwner() const { return false; }
  virtual bool chown(const QString & path, const QString & owner, const QString & group)
  {
    Q_UNUSED(path); Q_UNUSED(owner); Q_UNUSED(group);
    return false;
  }
  // Grupy użytkownika do listy we Właściwościach (TTerminal::LookupUsersGroups)
  virtual QStringList userGroups() { return {}; }
  // Gniazdo połączenia (SSH) – do przerwania zawieszonego połączenia z innego wątku (shutdown)
  virtual int socketDescriptor() const { return -1; }
  // Część pliku do osobnego pliku lokalnego (pobieranie jednego pliku wieloma połączeniami, tylko SFTP)
  virtual bool canDownloadRange() const { return false; }
  virtual IoResult downloadRange(const QString & remoteFile, const QString & localFile, qint64 offset, qint64 length,
                                 const Progress & progress)
  {
    Q_UNUSED(remoteFile); Q_UNUSED(localFile); Q_UNUSED(offset); Q_UNUSED(length); Q_UNUSED(progress);
    return IoFailed;
  }
  // put -append (SSH_FXF_APPEND w WinSCP, tylko SFTP): cały plik lokalny dopisany na końcu zdalnego
  virtual bool canAppend() const { return false; }
  virtual IoResult append(const QString & localFile, const QString & remoteFile, quint32 mode, const Progress & progress)
  {
    Q_UNUSED(localFile); Q_UNUSED(remoteFile); Q_UNUSED(mode); Q_UNUSED(progress);
    return IoFailed;
  }
  // Czy protokół umie wznowić przesyłanie w danym kierunku (WinSCP: SFTP i FTP; SCP nie)
  virtual bool canResume(bool upload) const { Q_UNUSED(upload); return false; }

  // Dowolne polecenie (TTerminal::AnyCommand) – konsola i polecenia własne. dir: katalog bieżący,
  // po wykonaniu katalog po poleceniu (np. "cd" w konsoli); output: wyjście razem z błędami.
  // Zwraca kod wyjścia, -1 = polecenia nie dało się wykonać (lastError).
  virtual bool canExecute() const { return false; }
  virtual int execute(QString & dir, const QString & command, QString & output)
  {
    Q_UNUSED(dir); Q_UNUSED(command); Q_UNUSED(output);
    return -1;
  }

  // Suma kontrolna SHA-256 pliku (porównanie "według sumy kontrolnej"); false = nieobsługiwane/błąd
  virtual bool checksum(const QString & path, QString & sha256) { Q_UNUSED(path); Q_UNUSED(sha256); return false; }
  // Kopia na serwerze (TTerminal::CopyFiles, fcRemoteCopy), rekurencyjnie dla katalogów
  virtual bool copyFile(const QString & from, const QString & to) { Q_UNUSED(from); Q_UNUSED(to); return false; }
  virtual bool canCopy() const { return false; }
  // Dowiązanie symboliczne (link wskazuje na target) albo twarde
  virtual bool createLink(const QString & link, const QString & target, bool hard)
  { Q_UNUSED(link); Q_UNUSED(target); Q_UNUSED(hard); return false; }
  // Blokady plików (TWebDAVFileSystem::LockFile/UnlockFile); false + lastError przy błędzie
  virtual bool lock(const QString & path) { Q_UNUSED(path); return false; }
  virtual bool unlock(const QString & path) { Q_UNUSED(path); return false; }

  // Opis ostatniego błędu (np. "Permission denied.\nError code: 3") – dopisywany pod nagłówkiem WinSCP
  virtual QString lastError() const = 0;
};
