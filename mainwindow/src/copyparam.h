// SPDX-License-Identifier: GPL-3.0-or-later
// Ustawienia transferu (TCopyParamType, core/CopyParam.cpp) i presety (TCopyParamList,
// windows/GUIConfiguration.cpp). Zapis w WinSCP.ini: [Configuration\Interface\CopyParam] –
// ustawienia domyślne i "CopyParamList=N" (-1 = presety domyślne), presety w podsekcjach
// [Configuration\Interface\CopyParam\0] … z kluczem "Name".
#pragma once

#include "filemasks.h"

#include <QList>
#include <QMetaType>
#include <QString>

class IniFile;

enum TransferMode { tmBinary = 0, tmAscii = 1, tmAutomatic = 2 };
enum FileNameCase { ncNoChange = 0, ncUpperCase = 1, ncLowerCase = 2, ncFirstUpperCase = 3, ncLowerCaseShort = 4 };

// Atrybuty wyłączające opcje w danym kontekście (cpa*)
enum CopyParamAttrs
{
  cpaIncludeMaskOnly = 0x01, cpaNoTransferMode = 0x02, cpaNoIncludeMask = 0x04, cpaNoClearArchive = 0x08,
  cpaNoPreserveTime = 0x10, cpaNoRights = 0x20, cpaNoPreserveReadOnly = 0x40, cpaNoIgnorePermErrors = 0x80,
  cpaNoNewerOnly = 0x100, cpaNoRemoveCtrlZ = 0x200, cpaNoRemoveBOM = 0x400, cpaNoPreserveTimeDirs = 0x800,
  cpaNoResumeSupport = 0x1000, cpaNoEncryptNewFiles = 0x2000, cpaNoCalculateSize = 0x4000,
};

struct CopyParam
{
  int Mode = tmBinary;
  QString AsciiFileMask = QStringLiteral("*.*html; *.htm; *.txt; *.php; *.php3; *.cgi; *.c; *.cpp; *.h; *.pas; "
                                         "*.bas; *.tex; *.pl; *.js; .htaccess; *.xtml; *.css; *.cfg; *.ini; *.sh; *.xml");
  int NameCase = ncNoChange;
  // Maska operacji (TCopyParamType::FileMask, np. "*.bak" albo nowa nazwa) – tylko dla elementów
  // najwyższego poziomu; nie zapisywana (skrypty: get/put z docelową nazwą)
  QString OperationMask;
  QString applyOperationMask(const QString & name) const;
  bool PreserveReadOnly = false;
  bool PreserveTime = true;
  bool PreserveTimeDirs = false;
  bool PreserveRights = false;
  bool IgnorePermErrors = false;
  quint32 Rights = 0644;            // TRights::rfDefault
  bool AddXToDirectories = true;
  bool Append = false;              // put -append (tylko skrypty, nie zapisywane)
  int ResumeSupport = 1;            // rsOn 0, rsSmart 1, rsOff 2
  qint64 ResumeThreshold = 100 * 1024;
  bool ReplaceInvalidChars = true;  // InvalidCharsReplacement: TokenReplacement
  QString LocalInvalidChars;        // na Linuksie tylko "/" (zawsze niedozwolony)
  bool CalculateSize = true;
  QString IncludeFileMask;
  bool ClearArchive = false;
  bool RemoveCtrlZ = false;
  bool RemoveBOM = false;
  quint32 CPSLimit = 0;             // B/s, 0 = bez limitu
  bool NewerOnly = false;
  bool EncryptNewFiles = true;
  bool ExcludeHiddenFiles = false;
  bool ExcludeEmptyDirectories = false;

  void load(const IniFile & ini, const QString & section);
  void save(IniFile & ini, const QString & section) const;
  bool operator==(const CopyParam & o) const;
  bool operator!=(const CopyParam & o) const { return !(*this == o); }

  // Opis ustawień innych niż domyślne (TCopyParamType::GetInfoStr); "Domyślne ustawienia
  // transferu", gdy wszystkie są domyślne
  QString infoStr(const QString & separator, int attrs = 0) const;
  // AllowTransfer: maska plików i ukryte pliki
  bool allowTransfer(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime,
                     bool hidden) const;
  bool useAscii(const QString & name) const;
  QString changeCase(const QString & name) const;   // ChangeFileName (bez rozszerzenia 8.3)
  qint64 resumeThreshold() const;                   // próg .filepart z ResumeSupport

  static QString rightsText(quint32 mode);           // "rw-r--r--"
  static bool parseRights(const QString & text, quint32 & mode);   // "rw-r--r--" albo "644"
  static QString speedText(quint32 cps);             // SetSpeedLimit: "Unlimited" albo KB/s
  static bool parseSpeed(const QString & text, quint32 & cps);
};
Q_DECLARE_METATYPE(CopyParam)

struct CopyParamPreset
{
  QString Name;
  CopyParam Params;
  // Reguła automatycznego wyboru (TCopyParamRule): maski hosta, użytkownika i katalogów
  bool HasRule = false;
  QString RuleHostName, RuleUserName, RuleRemoteDirectory, RuleLocalDirectory;
  bool ruleMatches(const QString & host, const QString & user, const QString & remoteDir, const QString & localDir) const;
  QString ruleInfo(const QString & separator) const;   // TCopyParamRule::GetInfoStr
};

namespace CopyParams
{
  QList<CopyParamPreset> defaultPresets(const CopyParam & defaults);   // DefaultLocalized
}
