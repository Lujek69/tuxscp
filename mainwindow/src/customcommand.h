// SPDX-License-Identifier: GPL-3.0-or-later
// Polecenia własne WinSCP (TCustomCommandType, TCustomCommand, TFileCustomCommand,
// TLocalCustomCommand, TInteractiveCustomCommand) – bez GUI, wspólne dla wątku GUI i roboczego.
//
// Wzorce: !  nazwa pliku          !&  lista plików ("a" "b")    !/  bieżący katalog zdalny (z "/")
//         !@ host  !U użytkownik  !P hasło  !#  port  !K klucz  !N nazwa sesji
//         !S adres sesji  !E adres z hasłem  !?prompt?domyślna!  pytanie  !`polecenie`  wynik polecenia lokalnego
//         lokalne: !\ katalog lokalny  !^!  lokalna nazwa pliku;   !!  znak "!"
// WinSCP.ini: [Configuration\Interface\CustomCommands] nazwa=polecenie,
//             [...\CustomCommandsParams] nazwa=flagi, [...\CustomCommandsShortCuts] nazwa=skrót,
//             CustomCommandsNone=1 w [Configuration\Interface], gdy lista jest pusta.
#pragma once

#include <QList>
#include <QMetaType>
#include <QStringList>
#include <QString>
#include <functional>

class IniFile;
class SessionData;

// TCustomCommandType::Params
enum
{
  ccApplyToDirectories = 0x01,
  ccRecursive = 0x02,
  ccLocal = 0x100,
  ccShowResults = 0x200,
  ccCopyResults = 0x400,
  ccRemoteFiles = 0x800,
  ccShowResultsInMsgBox = 0x1000,
};

struct CustomCommandType
{
  QString Name;      // opis, może zawierać "&"
  QString Command;
  int Params = 0;
  int ShortCut = 0;  // TShortCut (VCL): klawisz | 0x2000 Shift | 0x4000 Ctrl | 0x8000 Alt
  bool operator==(const CustomCommandType & o) const
  {
    return Name == o.Name && Command == o.Command && Params == o.Params && ShortCut == o.ShortCut;
  }
};

// Dane sesji dla wzorców (TCustomCommandData)
struct CustomCommandData
{
  QString HostName, UserName, Password, SessionName, PublicKeyFile, SessionUrl, SessionUrlWithPassword;
  int PortNumber = 0;
  static CustomCommandData fromSession(const SessionData & d);
};

// Polecenie zdalne do wykonania w wątku roboczym (TTerminal::AnyCommand / CustomCommandOnFiles).
// Command po przebiegu interaktywnym; Files puste = polecenie bez plików.
struct RemoteCommandJob
{
  QString Directory;
  QString Command;
  int Params = 0;
  bool FileCommand = false;   // ma "!" albo "!&"
  QStringList Files;          // nazwy względem Directory
  QList<bool> IsDirectory;
  CustomCommandData Data;
};
Q_DECLARE_METATYPE(RemoteCommandJob)

namespace CustomCommand
{
  enum Kind { Remote, Local };

  // TCustomCommand::Complete. replace(index, pattern, replacement, delimit) – false = zostaw wzorzec.
  // lastPass: "!!" -> "!", inaczej podstawienia są escapowane ("!" -> "!!") do kolejnego przebiegu.
  // Pusty error = poprawnie.
  using Replacer = std::function<bool(int index, const QString & pattern, QString & replacement, bool & delimit)>;
  QString complete(const QString & command, Kind kind, bool lastPass, const Replacer & replace, QString * error = nullptr);

  // Przebieg plikowy (TFileCustomCommand / TLocalCustomCommand) z lastPass = true
  QString fileCommand(const QString & command, Kind kind, const CustomCommandData & data, const QString & path,
                      const QString & fileName, const QString & fileList,
                      const QString & localPath = QString(), const QString & localFileName = QString());

  // Wzorce pytań (!?...?...!) w kolejności: (prompt, wartość domyślna, delimit)
  struct Prompt { QString Text, Default; bool Delimit = true; };
  QList<Prompt> prompts(const QString & command, Kind kind);
  // Pierwszy przebieg (TInteractiveCustomCommand): pytania z values, !`…` z execute (wynik polecenia lokalnego)
  QString interactive(const QString & command, Kind kind, const QStringList & values,
                      const std::function<QString(const QString & cmd)> & execute);

  bool hasPattern(const QString & command, Kind kind, QChar pattern);   // FindPattern ('!' = nazwa pliku)
  bool isFileListCommand(const QString & command, Kind kind);           // !&
  bool isFileCommand(const QString & command, Kind kind);               // ! albo !& (lokalne także !^!)
  bool hasLocalFileName(const QString & command);                       // !^!
  bool isSessionCommand(const QString & command, Kind kind);            // wzorce sesji i katalogu zdalnego
  // TFileCustomCommand::Validate: składnia i nie jednocześnie "!" i "!&"
  bool validate(const QString & command, Kind kind, QString & error);

  QString delimit(const QString & s, QChar quote);         // DelimitStr
  QString shellFileList(const QStringList & names);        // "a" "b" (AddToShellFileListCommandLine)

  // Lista poleceń (TCustomCommandList)
  QList<CustomCommandType> defaults();
  QList<CustomCommandType> load(const IniFile & ini, bool * isDefault = nullptr);
  void save(IniFile & ini, const QList<CustomCommandType> & list);

  QString shortCutText(int shortCut);        // "Ctrl+Shift+F1"
  int toShortCut(int qtKeyCombination);      // Qt -> TShortCut
  int toQtKey(int shortCut);                 // TShortCut -> Qt
}
