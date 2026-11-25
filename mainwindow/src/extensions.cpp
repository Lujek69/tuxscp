// SPDX-License-Identifier: GPL-3.0-or-later
#include "extensions.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QSet>
#include <QStandardPaths>
#include <QStringDecoder>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("Extensions", s); }

const QString ExtensionExt = QStringLiteral(".WinSCPextension");

// DoCutToken(…, EscapeQuotesInQuotesOnly = true): słowo albo "tekst w cudzysłowie" ("" = cudzysłów w środku)
bool cutToken(QString & str, QString & token)
{
  token.clear();
  int i = 0;
  while (i < str.size() && (str[i] == ' ' || str[i] == '\t'))
    ++i;
  if (i >= str.size())
  {
    str.clear();
    return false;
  }
  bool quoting = false;
  while (i < str.size())
  {
    const QChar c = str[i];
    if (!quoting && (c == ' ' || c == '\t'))
      break;
    if (c == '"' && i + 1 < str.size() && str[i + 1] == '"' && quoting)
    {
      token += '"';
      i += 2;
    }
    else if (c == '"')
    {
      quoting = !quoting;
      ++i;
    }
    else
    {
      token += c;
      ++i;
    }
  }
  while (i < str.size() && (str[i] == ' ' || str[i] == '\t'))
    ++i;
  str = str.mid(i);
  return true;
}

QString directiveError(const QString & value, const QString & directive)
{
  return tr("Invalid value \"%1\" of extension directive %2.").arg(value, directive);   // EXTENSION_DIRECTIVE_ERROR
}

// TCustomCommandType::ParseOption
bool parseOption(const QString & value, ExtensionOption & o, const QString & baseName)
{
  QString buf = value;
  if (!cutToken(buf, o.Id))
    return false;
  o.Flags = 0;
  QString word;
  bool ok = true;
  while (cutToken(buf, word) && word.startsWith('-'))
  {
    const QString f = word.toLower();
    if (f == "-run") o.Flags |= ExtensionOption::Run;
    else if (f == "-config") o.Flags |= ExtensionOption::Config;
    else if (f == "-site") o.Flags |= ExtensionOption::Site;
    else ok = false;
  }
  if (!(o.Flags & (ExtensionOption::Run | ExtensionOption::Config)))
    o.Flags |= ExtensionOption::Config;
  if (!ok)
    return false;

  QString defaultCaption, defaultDefault;
  QStringList defaultParams;
  const QString kind = word.toLower();
  using K = ExtensionOption;
  if (kind == "label") { o.OptionKind = K::Label; ok = !o.isControl(); }
  else if (kind == "link") { o.OptionKind = K::Link; ok = !o.isControl(); }
  else if (kind == "separator") { o.OptionKind = K::Separator; ok = !o.isControl(); }
  else if (kind == "group") { o.OptionKind = K::Group; ok = !o.isControl(); }
  else if (kind == "textbox") { o.OptionKind = K::TextBox; ok = o.isControl(); }
  else if (kind == "file") { o.OptionKind = K::File; ok = o.isControl(); }
  else if (kind == "sessionlogfile")
  {
    o.OptionKind = K::File;
    ok = o.isControl();
    defaultCaption = tr("&Session log file:");                         // EXTENSION_SESSIONLOG_FILE
    o.FileCaption = tr("Select file for session log");                 // EXTENSION_SESSIONLOG_CAPTION
    o.FileFilter = tr("Session log files (*.log)|*.log|All files (*.*)|*.*");
    o.FileInitial = QDir::tempPath() + "/" + baseName + ".log";        // %TEMP%\Nazwa.log
    o.FileExt = "log";
  }
  else if (kind == "dropdownlist") { o.OptionKind = K::DropDownList; ok = o.isControl(); }
  else if (kind == "combobox") { o.OptionKind = K::ComboBox; ok = o.isControl(); }
  else if (kind == "checkbox") { o.OptionKind = K::CheckBox; ok = o.isControl(); }
  else if (kind == "pausecheckbox")
  {
    o.OptionKind = K::CheckBox;
    ok = o.isControl();
    defaultCaption = tr("&Pause at the end");                          // EXTENSION_PAUSE_CHECKBOX
    defaultDefault = "-pause";
    defaultParams << "-pause";
  }
  else
    o.OptionKind = K::Unknown;   // nieznany rodzaj – opcja pomijana (zgodność z nowszymi wersjami)

  if (ok && o.OptionKind != K::Unknown && o.OptionKind != K::Separator)
  {
    ok = cutToken(buf, o.Caption);
    if (!ok && !defaultCaption.isEmpty())
    {
      o.Caption = defaultCaption;
      ok = true;
    }
    if (ok)
    {
      if (cutToken(buf, o.Default))
      {
        QString param;
        while (cutToken(buf, param))
          o.Params << param;
      }
      else
        o.Default = defaultDefault;
      if (o.Params.isEmpty())
        o.Params = defaultParams;
    }
  }
  return ok;
}

} // namespace

bool Extension::hasOptions(int flag) const
{
  for (const ExtensionOption & o : Options)
    if (o.Flags & flag)
      return true;
  return false;
}

QString Extension::optionKey(const ExtensionOption & o, const QString & site) const
{
  QString key = Id + "\\" + o.Id;
  if (o.Flags & ExtensionOption::Site)
    key += "\\" + site;
  return key;
}

QString Extensions::baseName(const QString & fileName)
{
  const int p = int(fileName.indexOf(ExtensionExt, 0, Qt::CaseInsensitive));
  // Kończy się na ".WinSCPextension" albo po nim jest kolejne rozszerzenie
  if (p > 0 && (p + ExtensionExt.size() == fileName.size() || fileName[p + ExtensionExt.size()] == '.'))
    return fileName.left(p);
  return QString();
}

// TCustomCommandType::LoadExtension(TStrings *)
bool Extensions::parse(const QStringList & lines, const QString & path, Extension & out, QString & error)
{
  out = Extension();
  out.Command.Params = ccLocal;
  out.FileName = path;
  const QString base = baseName(QFileInfo(path).fileName());
  bool anythingFound = false;
  QSet<QString> optionIds;
  QString extensionLine;
  bool stop = false;
  for (int index = 0; index <= lines.size() && !stop; ++index)
  {
    QString line = index < lines.size() ? lines[index].trimmed() : QString();
    if (!line.isEmpty())
    {
      line.replace('\t', ' ');
      bool comment = false;
      if (line.startsWith('@'))
        comment = true;
      else if (line.startsWith("rem ", Qt::CaseInsensitive))
      {
        comment = true;
        line = line.mid(4);
      }
      else if (line.startsWith('#') || line.startsWith(';') || line.startsWith('\''))
      {
        comment = true;
        line = line.mid(1);
      }
      else if (line.startsWith("//"))
      {
        comment = true;
        line = line.mid(2);
      }
      if (!comment)
      {
        stop = true;   // pierwsza linia kodu kończy nagłówek (dokończ poprzednią z "^")
        line.clear();
      }
      else
        line = line.trimmed();
    }
    // "#!/bin/sh" na początku skryptu to też komentarz – bez "@" jest pomijany niżej
    const bool continuation = line.endsWith('^');
    if (continuation)
      line = line.left(line.size() - 1).trimmed();
    if (!line.isEmpty())
      extensionLine += (extensionLine.isEmpty() ? QString() : QString(" ")) + line;
    if (continuation)
      continue;

    const int p = int(extensionLine.indexOf(' '));
    if (extensionLine.startsWith('@') && p >= 2)
    {
      const QString key = extensionLine.mid(1, p - 1).toLower();
      const QString directive = "@" + key;
      const QString value = extensionLine.mid(p + 1).trimmed();
      bool known = true;
      if (key == "name")
        out.Command.Name = value;
      else if (key == "command")
        out.Command.Command = value;
      else if (key == "require")
      {
        // Linux: tylko "winscp" (wersja portu jest zgodna z WinSCP 6), "pwsh" i "python"/"bash" (program w PATH)
        QString rest = value;
        QString dep;
        cutToken(rest, dep);
        dep = dep.toLower();
        bool failed;
        if (dep == "winscp")
          failed = false;
        else if (dep == "pwsh" || dep == "powershell")
          failed = QStandardPaths::findExecutable("pwsh").isEmpty();
        else if (dep == ".net" || dep == ".netcore" || dep == "windows")
          failed = true;
        else
          failed = QStandardPaths::findExecutable(dep).isEmpty();
        if (failed)
        {
          error = tr("The extension requires %1.").arg(value);   // EXTENSION_DEPENDENCY_ERROR
          return false;
        }
      }
      else if (key == "side")
      {
        if (value.compare("Local", Qt::CaseInsensitive) == 0)
          out.Command.Params |= ccLocal;
        else if (value.compare("Remote", Qt::CaseInsensitive) == 0)
          out.Command.Params &= ~ccLocal;
        else
        {
          error = directiveError(value, directive);
          return false;
        }
      }
      else if (key == "flag")
      {
        static const QHash<QString, int> flags = {
          {"applytodirectories", ccApplyToDirectories}, {"recursive", ccRecursive}, {"showresults", ccShowResults},
          {"copyresults", ccCopyResults}, {"remotefiles", ccRemoteFiles}, {"showresultsinmsgbox", ccShowResultsInMsgBox}};
        if (!flags.contains(value.toLower()))
        {
          error = directiveError(value, directive);
          return false;
        }
        out.Command.Params |= flags.value(value.toLower());
      }
      else if (key == "shortcut")
      {
        const QKeySequence seq(value, QKeySequence::PortableText);
        const int sc = seq.isEmpty() ? 0 : CustomCommand::toShortCut(seq[0].toCombined());
        if (!sc)
        {
          error = directiveError(value, directive);
          return false;
        }
        out.Command.ShortCut = sc;
      }
      else if (key == "option")
      {
        ExtensionOption o;
        if (!parseOption(value, o, base) || (o.isControl() && optionIds.contains(o.Id.toLower())))
        {
          error = directiveError(value, directive);
          return false;
        }
        out.Options << o;
        if (o.isControl())
          optionIds.insert(o.Id.toLower());
      }
      else if (key == "description")
        out.Description = value;
      else if (key == "homepage")
        out.HomePage = value;
      else if (key == "author" || key == "version" || key == "optionspage" || key == "source")
        ;   // bez znaczenia dla działania
      else
        known = false;
      if (known)
        anythingFound = true;
    }
    extensionLine.clear();
  }
  if (!anythingFound)
  {
    error = tr("No extension found in the document.");   // EXTENSION_NOT_FOUND
    return false;
  }
  for (const char * d : {"name", "command"})
    if ((QString(d) == "name" ? out.Command.Name : out.Command.Command).isEmpty())
    {
      error = tr("Missing mandatory extension directive %1.").arg(QString("@") + d);   // EXTENSION_DIRECTIVE_MISSING
      return false;
    }
  return true;
}

// TCustomCommandType::LoadExtension(path): %EXTENSION_PATH% w poleceniu = ścieżka pliku rozszerzenia
bool Extensions::loadFile(const QString & path, Extension & out, QString & error)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
  {
    error = f.errorString();
    return false;
  }
  QByteArray data = f.readAll();
  if (data.startsWith("\xEF\xBB\xBF"))
    data = data.mid(3);
  const QStringList lines = QString::fromUtf8(data).split('\n');
  if (!parse(lines, path, out, error))
    return false;
  out.Command.Command.replace("%EXTENSION_PATH%", path, Qt::CaseInsensitive);
  out.Command.Command.replace("%WINSCP_PATH%", qEnvironmentVariableIsSet("APPIMAGE") ? qEnvironmentVariable("APPIMAGE")
                                                                                     : QCoreApplication::applicationFilePath(),
                              Qt::CaseInsensitive);
  return true;
}

QString Extensions::userDirectory()
{
  return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/Extensions";
}

QStringList Extensions::directories()
{
  // commonext: rozszerzenia dołączone do programu (paczka .deb / AppImage: usr/share/linuxscp/extensions,
  // przy uruchomieniu z katalogu budowania – extensions obok źródeł)
  const QString app = QCoreApplication::applicationDirPath();
  QString common = QDir(app + "/../share/linuxscp/extensions").absolutePath();
  if (!QDir(common).exists() && QDir(app + "/../extensions").exists())
    common = QDir(app + "/../extensions").absolutePath();
  return {common, userDirectory()};
}

QList<Extension> Extensions::loadAll(const QStringList & deleted, QStringList * errors)
{
  QList<Extension> out;
  QSet<QString> names;
  const QStringList dirs = directories();
  static const char * const ids[] = {"commonext", "userext"};
  for (int i = 0; i < dirs.size(); ++i)
  {
    const QDir dir(dirs[i]);
    for (const QFileInfo & fi : dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name))
    {
      const QString base = baseName(fi.fileName());
      if (base.isEmpty())
        continue;
      const QString id = QString(ids[i]) + "\\" + base;
      if (deleted.contains(id, Qt::CaseInsensitive))
        continue;
      Extension e;
      QString error;
      if (!loadFile(fi.absoluteFilePath(), e, error))
      {
        if (errors)
          *errors << tr("Error loading an extension from \"%1\".").arg(fi.absoluteFilePath()) + "\n" + error;
        continue;
      }
      e.Id = id;
      const QString name = QString(e.Command.Name).remove('&').toLower();
      if (names.contains(name))   // EXTENSION_DUPLICATE: pierwsze wygrywa (wspólne przed użytkownika)
        continue;
      names.insert(name);
      out << e;
    }
  }
  return out;
}

QString Extensions::expandOptions(const Extension & e, const QHash<QString, QString> & values, const QString & site)
{
  QString result = e.Command.Command;
  for (const ExtensionOption & o : e.Options)
  {
    if (!o.isControl())
      continue;
    const QString key = e.optionKey(o, site);
    const bool stored = values.contains(key);
    QString value = stored ? values.value(key) : o.Default;
    // Opcja z wzorcami (pole tekstowe, plik) z wartością domyślną zostaje nieescapowana (CanHavePatterns)
    const bool escape = stored || !(o.OptionKind == ExtensionOption::TextBox || o.OptionKind == ExtensionOption::File);
    if (o.OptionKind == ExtensionOption::File && value.startsWith("~/"))
      value = QDir::homePath() + value.mid(1);
    if (escape)
      value.replace("!", "!!");   // TCustomCommand::Escape
    result.replace("%" + o.Id + "%", value, Qt::CaseInsensitive);
  }
  return result;
}
