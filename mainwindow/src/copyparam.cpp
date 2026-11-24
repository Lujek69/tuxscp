// SPDX-License-Identifier: GPL-3.0-or-later
#include "copyparam.h"
#include "filemasks.h"
#include "config.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <limits>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("CopyParam", s); }

bool b(const IniFile & ini, const QString & sec, const char * key, bool def)
{
  return ini.value(sec, QString::fromLatin1(key), def ? "1" : "0") != "0";
}
qint64 n(const IniFile & ini, const QString & sec, const char * key, qint64 def)
{
  bool ok = false;
  const qint64 v = ini.value(sec, QString::fromLatin1(key)).toLongLong(&ok);
  return ok ? v : def;
}

} // namespace

void CopyParam::load(const IniFile & ini, const QString & sec)
{
  const CopyParam d;
  AddXToDirectories = b(ini, sec, "AddXToDirectories", d.AddXToDirectories);
  AsciiFileMask = ini.value(sec, "Masks", d.AsciiFileMask);
  NameCase = int(n(ini, sec, "FileNameCase", d.NameCase));
  PreserveReadOnly = b(ini, sec, "PreserveReadOnly", d.PreserveReadOnly);
  PreserveTime = b(ini, sec, "PreserveTime", d.PreserveTime);
  PreserveTimeDirs = b(ini, sec, "PreserveTimeDirs", d.PreserveTimeDirs);
  PreserveRights = b(ini, sec, "PreserveRights", d.PreserveRights);
  IgnorePermErrors = b(ini, sec, "IgnorePermErrors", d.IgnorePermErrors);
  if (!parseRights(ini.value(sec, "Text"), Rights))
    Rights = d.Rights;
  Mode = int(n(ini, sec, "TransferMode", d.Mode));
  ResumeSupport = int(n(ini, sec, "ResumeSupport", d.ResumeSupport));
  ResumeThreshold = n(ini, sec, "ResumeThreshold", d.ResumeThreshold);
  ReplaceInvalidChars = n(ini, sec, "ReplaceInvalidChars", 1) != 0;
  LocalInvalidChars = ini.value(sec, "LocalInvalidChars", d.LocalInvalidChars);
  CalculateSize = b(ini, sec, "CalculateSize", d.CalculateSize);
  IncludeFileMask = ini.value(sec, "IncludeFileMask", d.IncludeFileMask);
  ClearArchive = b(ini, sec, "ClearArchive", d.ClearArchive);
  RemoveCtrlZ = b(ini, sec, "RemoveCtrlZ", d.RemoveCtrlZ);
  RemoveBOM = b(ini, sec, "RemoveBOM", d.RemoveBOM);
  CPSLimit = quint32(n(ini, sec, "CPSLimit", 0));
  NewerOnly = b(ini, sec, "NewerOnly", d.NewerOnly);
  EncryptNewFiles = b(ini, sec, "EncryptNewFiles", d.EncryptNewFiles);
  ExcludeHiddenFiles = b(ini, sec, "ExcludeHiddenFiles", d.ExcludeHiddenFiles);
  ExcludeEmptyDirectories = b(ini, sec, "ExcludeEmptyDirectories", d.ExcludeEmptyDirectories);
}

// TCopyParamType::Save(Storage, Defaults = NULL): wszystkie wartości
void CopyParam::save(IniFile & ini, const QString & sec) const
{
  auto sb = [&](const char * k, bool v) { ini.setValue(sec, QString::fromLatin1(k), v ? "1" : "0"); };
  auto sn = [&](const char * k, qint64 v) { ini.setValue(sec, QString::fromLatin1(k), QString::number(v)); };
  sb("AddXToDirectories", AddXToDirectories);
  ini.setValue(sec, "Masks", AsciiFileMask);
  sn("FileNameCase", NameCase);
  sb("PreserveReadOnly", PreserveReadOnly);
  sb("PreserveTime", PreserveTime);
  sb("PreserveTimeDirs", PreserveTimeDirs);
  sb("PreserveRights", PreserveRights);
  sb("IgnorePermErrors", IgnorePermErrors);
  ini.setValue(sec, "Text", rightsText(Rights));
  sn("TransferMode", Mode);
  sn("ResumeSupport", ResumeSupport);
  sn("ResumeThreshold", ResumeThreshold);
  sn("ReplaceInvalidChars", ReplaceInvalidChars ? 1 : 0);
  ini.setValue(sec, "LocalInvalidChars", LocalInvalidChars);
  sb("CalculateSize", CalculateSize);
  ini.setValue(sec, "IncludeFileMask", IncludeFileMask);
  sb("ClearArchive", ClearArchive);
  sb("RemoveCtrlZ", RemoveCtrlZ);
  sb("RemoveBOM", RemoveBOM);
  sn("CPSLimit", CPSLimit);
  sb("NewerOnly", NewerOnly);
  sb("EncryptNewFiles", EncryptNewFiles);
  sb("ExcludeHiddenFiles", ExcludeHiddenFiles);
  sb("ExcludeEmptyDirectories", ExcludeEmptyDirectories);
}

bool CopyParam::operator==(const CopyParam & o) const
{
  return Mode == o.Mode && AsciiFileMask == o.AsciiFileMask && NameCase == o.NameCase &&
         PreserveReadOnly == o.PreserveReadOnly && PreserveTime == o.PreserveTime &&
         PreserveTimeDirs == o.PreserveTimeDirs && PreserveRights == o.PreserveRights &&
         IgnorePermErrors == o.IgnorePermErrors && Rights == o.Rights && AddXToDirectories == o.AddXToDirectories &&
         ResumeSupport == o.ResumeSupport && ResumeThreshold == o.ResumeThreshold &&
         ReplaceInvalidChars == o.ReplaceInvalidChars && LocalInvalidChars == o.LocalInvalidChars &&
         CalculateSize == o.CalculateSize && IncludeFileMask == o.IncludeFileMask && ClearArchive == o.ClearArchive &&
         RemoveCtrlZ == o.RemoveCtrlZ && RemoveBOM == o.RemoveBOM && CPSLimit == o.CPSLimit &&
         NewerOnly == o.NewerOnly && EncryptNewFiles == o.EncryptNewFiles &&
         ExcludeHiddenFiles == o.ExcludeHiddenFiles && ExcludeEmptyDirectories == o.ExcludeEmptyDirectories;
}

// DoGetInfoStr: rodzaj transferu zawsze, potem opcje inne niż domyślne
QString CopyParam::infoStr(const QString & separator, int attrs) const
{
  const CopyParam d;
  QStringList out;
  bool someIncluded = false;
  auto add = [&](const QString & s, int except) {
    if (attrs & except) return false;
    if (!s.isEmpty()) out << s;
    someIncluded = true;
    return true;
  };
  const bool maskDiffers = Mode == tmAutomatic && AsciiFileMask != d.AsciiFileMask;
  const bool modeDiffers = Mode != d.Mode || maskDiffers;
  if (!(attrs & (cpaIncludeMaskOnly | cpaNoTransferMode)))
  {
    const QString type = Mode == tmBinary ? tr("Binary") : Mode == tmAscii ? tr("Text")
                         : maskDiffers ? tr("Automatic (%1)").arg(AsciiFileMask) : tr("Automatic");
    out << tr("Transfer type: %1").arg(type);
    if (modeDiffers)
      someIncluded = true;
  }
  if (NameCase != d.NameCase)
  {
    static const char * const cases[] = {"No change", "Upper case", "Lower case", "First upper case", "Lower case 8.3"};
    add(tr("Filename modification: %1").arg(tr(cases[qBound(0, NameCase, 4)])), cpaIncludeMaskOnly);
  }
  if (!ReplaceInvalidChars)
    add(tr("Do not replace invalid characters"), cpaIncludeMaskOnly);
  if (PreserveRights != d.PreserveRights || (PreserveRights && (Rights != d.Rights || AddXToDirectories != d.AddXToDirectories)))
  {
    QString r = rightsText(Rights);
    if (AddXToDirectories)
      r += ", " + tr("Add X to directories");
    if (PreserveRights)
      add(tr("Set permissions: %1").arg(r), cpaIncludeMaskOnly | cpaNoRights);
  }
  const bool timeDirs = PreserveTime && PreserveTimeDirs;
  if (PreserveTime != d.PreserveTime || timeDirs != d.PreserveTimeDirs)
  {
    QString s = PreserveTime ? tr("Preserve timestamp") : tr("Do not preserve timestamp");
    bool addIt = false;
    if (timeDirs != d.PreserveTimeDirs && !(attrs & cpaNoPreserveTimeDirs))
    {
      s = tr("%1 (including directories)").arg(s);
      addIt = true;
    }
    if (PreserveTime != d.PreserveTime && !(attrs & (cpaIncludeMaskOnly | cpaNoPreserveTime)))
      addIt = true;
    if (addIt)
      add(s, 0);
  }
  if ((PreserveRights || PreserveTime) && IgnorePermErrors)
    add(tr("Ignore permission errors"), cpaIncludeMaskOnly | cpaNoIgnorePermErrors);
  if (PreserveReadOnly)
    add(tr("Preserve read-only"), cpaIncludeMaskOnly | cpaNoPreserveReadOnly);
  if (!CalculateSize)
    add(tr("Do not calculate transfer size"), cpaIncludeMaskOnly | cpaNoCalculateSize);
  if (ClearArchive)
    add(tr("Clear 'Archive' attribute"), cpaIncludeMaskOnly | cpaNoClearArchive);
  if (Mode == tmAscii || Mode == tmAutomatic)
  {
    if (RemoveBOM)
      add(tr("Remove BOM"), cpaIncludeMaskOnly | cpaNoRemoveBOM | cpaNoTransferMode);
    if (RemoveCtrlZ)
      add(tr("Remove EOF mark"), cpaIncludeMaskOnly | cpaNoRemoveCtrlZ | cpaNoTransferMode);
  }
  if (IncludeFileMask != d.IncludeFileMask)
    add(tr("File mask: %1").arg(IncludeFileMask), cpaNoIncludeMask);
  if (CPSLimit > 0)
    add(tr("Transfer speed limit: %1 KB/s").arg(CPSLimit / 1024), cpaIncludeMaskOnly);
  if (NewerOnly)
    add(tr("New and updated files only"), cpaIncludeMaskOnly | cpaNoNewerOnly);
  if (!EncryptNewFiles)
    add(tr("Do not encrypt new files"), cpaIncludeMaskOnly | cpaNoEncryptNewFiles);
  if (ExcludeHiddenFiles)
    add(tr("Exclude hidden files"), cpaNoIncludeMask);
  if (ExcludeEmptyDirectories)
    add(tr("Exclude empty directories"), 0);
  if (!someIncluded && out.size() <= 1)
    return tr("Default transfer settings");
  return out.join(separator);
}

bool CopyParam::allowTransfer(const QString & name, bool directory, const QString & path, qint64 size, qint64 mtime,
                              bool hidden) const
{
  if (hidden && ExcludeHiddenFiles)
    return false;
  if (IncludeFileMask.trimmed().isEmpty())
    return true;
  return FileMasks(IncludeFileMask).matches(name, directory, path, size, mtime);
}

bool CopyParam::useAscii(const QString & name) const
{
  if (Mode == tmAscii) return true;
  if (Mode == tmBinary) return false;
  return FileMasks(AsciiFileMask).matches(name, false, QString(), 0, 0);
}

QString CopyParam::changeCase(const QString & name) const
{
  switch (NameCase)
  {
    case ncUpperCase: return name.toUpper();
    case ncLowerCase: return name.toLower();
    case ncFirstUpperCase: return name.isEmpty() ? name : name.left(1).toUpper() + name.mid(1).toLower();
    case ncLowerCaseShort:   // tylko nazwy 8.3 pisane wielkimi literami (nazwy z DOS)
    {
      const QString base = name.section('.', 0, 0), ext = name.contains('.') ? name.section('.', 1) : QString();
      return (base.size() <= 8 && ext.size() <= 3 && !ext.contains('.') && name == name.toUpper()) ? name.toLower() : name;
    }
    default: return name;
  }
}

qint64 CopyParam::resumeThreshold() const
{
  switch (ResumeSupport)
  {
    case 0: return -1;                                   // rsOn
    case 2: return std::numeric_limits<qint64>::max();   // rsOff
    default: return ResumeThreshold;
  }
}

QString CopyParam::rightsText(quint32 mode)
{
  QString s;
  for (int i = 8; i >= 0; --i)
    s += (mode & (1u << i)) ? "xwr"[i % 3] : '-';
  return s;
}

bool CopyParam::parseRights(const QString & text, quint32 & mode)
{
  const QString t = text.trimmed();
  bool ok = false;
  if (t.size() >= 3 && t.size() <= 4)
  {
    const uint v = t.toUInt(&ok, 8);
    if (ok) { mode = v & 07777; return true; }
  }
  if (t.size() != 9)
    return false;
  quint32 m = 0;
  for (int i = 0; i < 9; ++i)
  {
    const QChar c = t[i];
    if (c == '-') continue;
    if (c != QLatin1Char("rwx"[i % 3])) return false;
    m |= 1u << (8 - i);
  }
  mode = m;
  return true;
}

QString CopyParam::speedText(quint32 cps)
{
  return cps == 0 ? tr("Unlimited") : QString::number(cps / 1024);
}

bool CopyParam::parseSpeed(const QString & text, quint32 & cps)
{
  const QString t = text.trimmed();
  if (t.isEmpty() || t.compare(tr("Unlimited"), Qt::CaseInsensitive) == 0 || t.compare("Unlimited", Qt::CaseInsensitive) == 0)
  {
    cps = 0;
    return true;
  }
  bool ok = false;
  const uint kb = t.toUInt(&ok);
  if (ok) cps = kb * 1024;
  return ok;
}

QList<CopyParamPreset> CopyParams::defaultPresets(const CopyParam & defaults)
{
  QList<CopyParamPreset> l;
  CopyParamPreset p;
  p.Params = defaults;
  p.Params.Mode = tmAscii;
  p.Name = tr("&Text");
  l << p;
  p.Params = defaults;
  p.Params.Mode = tmBinary;
  p.Name = tr("&Binary");
  l << p;
  p.Params = defaults;
  p.Params.NewerOnly = true;
  p.Name = tr("&New and updated files only");
  l << p;
  p.Params = defaults;
  p.Params.IncludeFileMask = "| */";
  p.Name = tr("Exclude &directories");
  l << p;
  return l;
}

// TCopyParamRule::Match: pusta maska pasuje zawsze; nazwy – maską pliku, katalogi – maskami
// katalogów (ForceDirectoryMasks), także podkatalogi pasującego katalogu
static bool ruleMatch(const QString & mask, const QString & value, bool path)
{
  if (mask.trimmed().isEmpty())
    return true;
  if (!path)
    return FileMasks(mask).matches(value, false, QString(), 0, 0);
  QStringList lists[4];
  FileMasks::split(mask, lists);
  lists[2] += lists[0];
  lists[3] += lists[1];
  lists[0].clear();
  lists[1].clear();
  QString v = value;
  while (v.size() > 1 && v.endsWith('/'))
    v.chop(1);
  const int slash = int(v.lastIndexOf('/'));
  const QString name = v.mid(slash + 1);
  const QString parent = slash <= 0 ? QStringLiteral("/") : v.left(slash);
  return FileMasks(FileMasks::compose(lists)).matches(name.isEmpty() ? QStringLiteral("/") : name, true, parent, 0, 0);
}

bool CopyParamPreset::ruleMatches(const QString & host, const QString & user, const QString & remoteDir,
                                  const QString & localDir) const
{
  return HasRule && ruleMatch(RuleHostName, host, false) && ruleMatch(RuleUserName, user, false) &&
         ruleMatch(RuleRemoteDirectory, remoteDir, true) && ruleMatch(RuleLocalDirectory, localDir, true);
}

QString CopyParamPreset::ruleInfo(const QString & separator) const
{
  QStringList out;
  if (!RuleHostName.isEmpty()) out << QCoreApplication::translate("CopyParam", "Hostname: %1").arg(RuleHostName);
  if (!RuleUserName.isEmpty()) out << QCoreApplication::translate("CopyParam", "Username: %1").arg(RuleUserName);
  if (!RuleRemoteDirectory.isEmpty()) out << QCoreApplication::translate("CopyParam", "Remote directory: %1").arg(RuleRemoteDirectory);
  if (!RuleLocalDirectory.isEmpty()) out << QCoreApplication::translate("CopyParam", "Local directory: %1").arg(RuleLocalDirectory);
  return out.join(separator);
}

// MaskFileName: część nazwy i rozszerzenie maski osobno; "*" = odpowiadająca część oryginału,
// "?" = znak oryginału z tej pozycji; "*" i "*.*" bez zmian
QString CopyParam::applyOperationMask(const QString & name) const
{
  const QString mask = OperationMask;
  if (mask.isEmpty() || mask == "*" || mask == "*.*")
    return name;
  auto split = [](const QString & s, QString & base, QString & ext) {
    const int dot = int(s.lastIndexOf('.'));
    base = dot < 0 ? s : s.left(dot);
    ext = dot < 0 ? QString() : s.mid(dot + 1);
    return dot >= 0;
  };
  QString nb, ne, mb, me;
  split(name, nb, ne);
  const bool maskDot = split(mask, mb, me);
  auto part = [](const QString & m, const QString & orig) {
    QString out;
    for (int i = 0; i < m.size(); ++i)
    {
      if (m[i] == '*')
        out += orig.mid(i);
      else if (m[i] == '?')
        out += i < orig.size() ? QString(orig[i]) : QString();
      else
        out += m[i];
      if (m[i] == '*')
        break;
    }
    return out;
  };
  const QString base = part(mb, nb);
  if (!maskDot)
    return base;
  const QString ext = part(me, ne);
  return ext.isEmpty() ? base : base + '.' + ext;
}
