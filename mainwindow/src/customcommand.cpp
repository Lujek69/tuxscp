// SPDX-License-Identifier: GPL-3.0-or-later
#include "customcommand.h"
#include "config.h"
#include "sessiondata.h"

#include <QCoreApplication>
#include <QKeySequence>
#include <QUrl>

namespace {

QString tr(const char * s) { return QCoreApplication::translate("CustomCommand", s); }

const QString Interface = QStringLiteral("Configuration\\Interface");
const QString CommandsSec = Interface + "\\CustomCommands";
const QString ParamsSec = Interface + "\\CustomCommandsParams";
const QString ShortCutsSec = Interface + "\\CustomCommandsShortCuts";
constexpr QChar TextToken = QChar(0);

// Długość wzorca zaczynającego się w command[i] == '!' (PatternLen wszystkich warstw); <= 0 = nieznany
int patternLen(const QString & c, int i, CustomCommand::Kind kind)
{
  const QChar next = i + 1 < c.size() ? c[i + 1] : QChar();
  // TInteractiveCustomCommand
  if (next == '?')
  {
    const int end = int(c.indexOf('!', i + 1));
    return end < 0 ? -1 : end - i + 1;
  }
  if (next == '`')
  {
    const int end = int(c.indexOf('`', i + 2));
    return end < 0 ? -1 : end - i + 1;
  }
  // TLocalCustomCommand
  if (kind == CustomCommand::Local && next == '\\')
    return 2;
  if (kind == CustomCommand::Local && next == '^')
    return 3;
  // TFileCustomCommand
  switch (next.toLower().unicode())
  {
    case 's': case 'e': case '@': case 'u': case 'p': case 'k': case '#': case '/': case '&': case 'n':
      return 2;
    default:
      return 1;
  }
}

// TCustomCommand::GetToken: len i znak wzorca (TextToken dla tekstu, '!' dla "!!")
bool getToken(const QString & c, int i, CustomCommand::Kind kind, int & len, QChar & cmd, QString * error)
{
  if (c[i] == '!')
  {
    cmd = i + 1 < c.size() ? c[i + 1] : QChar();
    if (cmd.isNull())
      len = 1;
    else if (cmd == '!')
      len = 2;
    else
      len = patternLen(c, i, kind);
    if (len <= 0 || c.size() - i < len)
    {
      if (error)
        *error = tr("Unterminated pattern '%1' starting at %2.").arg(cmd).arg(i + 1);   // CUSTOM_COMMAND_UNTERMINATED
      return false;
    }
  }
  else
  {
    cmd = TextToken;
    const int next = int(c.indexOf('!', i));
    len = (next < 0 ? int(c.size()) : next) - i;
  }
  return true;
}

} // namespace

CustomCommandData CustomCommandData::fromSession(const SessionData & d)
{
  CustomCommandData r;
  r.HostName = d.HostName;
  r.UserName = d.UserName;
  r.Password = d.Password;
  r.PortNumber = d.PortNumber;
  r.SessionName = d.sessionName();
  r.PublicKeyFile = d.PublicKeyFile;
  // TSessionData::GenerateSessionUrl(sufSession / sufComplete)
  QString scheme;
  switch (d.Protocol)
  {
    case fsSCPonly: scheme = "scp"; break;
    case fsFTP: scheme = d.Ftps == 1 ? "ftps" : d.Ftps ? "ftpes" : "ftp"; break;
    case fsWebDAV: scheme = d.Ftps ? "davs" : "dav"; break;
    case fsS3: scheme = d.Ftps ? "s3" : "s3plain"; break;
    default: scheme = "sftp"; break;
  }
  auto enc = [](const QString & s) { return QString::fromUtf8(QUrl::toPercentEncoding(s)); };
  const int def = d.Protocol == fsFTP && d.Ftps == 1 ? 990 : (d.Protocol == fsWebDAV || d.Protocol == fsS3) && d.Ftps ? 443
                                                                                                                    : SessionData::defaultPort(d.Protocol);
  const QString host = d.HostName.contains(':') ? "[" + d.HostName + "]" : d.HostName;
  const QString port = d.PortNumber != def ? ":" + QString::number(d.PortNumber) : QString();
  const QString user = d.UserName.isEmpty() ? QString() : enc(d.UserName);
  r.SessionUrl = scheme + "://" + (user.isEmpty() ? QString() : user + "@") + host + port + "/";
  r.SessionUrlWithPassword = scheme + "://" +
                             (user.isEmpty() ? QString() : user + (d.Password.isEmpty() ? QString() : ":" + enc(d.Password)) + "@") +
                             host + port + "/";
  return r;
}

QString CustomCommand::delimit(const QString & s, QChar quote)
{
  QString special;
  if (quote != '\'')
  {
    special = "$\\";
    if (quote == '"')
      special += "`\"";
  }
  QString r;
  for (const QChar c : s)
  {
    if (special.contains(c))
      r += '\\';
    r += c;
  }
  if (r.startsWith('-'))
    r.prepend("./");
  return r;
}

QString CustomCommand::shellFileList(const QStringList & names)
{
  QStringList out;
  for (const QString & n : names)
    out << "\"" + delimit(n, '"') + "\"";
  return out.join(' ');
}

QString CustomCommand::complete(const QString & command, Kind kind, bool lastPass, const Replacer & replace, QString * error)
{
  QString result;
  int index = 0, patternIndex = 0;
  while (index < command.size())
  {
    int len;
    QChar cmd;
    if (!getToken(command, index, kind, len, cmd, error))
      return QString();
    if (cmd == TextToken)
      result += command.mid(index, len);
    else if (cmd == '!')
      result += lastPass ? QStringLiteral("!") : command.mid(index, len);
    else
    {
      QChar quote;
      if (index > 0 && index + len < command.size() && QStringLiteral("\"'").contains(command[index - 1]) &&
          command[index - 1] == command[index + len])
        quote = command[index - 1];
      const QString pattern = command.mid(index, len);
      QString replacement;
      bool delimitIt = true;
      if (replace(patternIndex, pattern, replacement, delimitIt))
      {
        if (!lastPass)
          replacement.replace("!", "!!");
        // Polecenia lokalne nie są escapowane (TLocalCustomCommand::DelimitReplacement)
        if (delimitIt && kind == Remote)
          replacement = delimit(replacement, quote);
        result += replacement;
      }
      else
        result += pattern;
      ++patternIndex;
    }
    index += len;
  }
  if (error)
    error->clear();
  return result;
}

QString CustomCommand::fileCommand(const QString & command, Kind kind, const CustomCommandData & data, const QString & path,
                                   const QString & fileName, const QString & fileList, const QString & localPath,
                                   const QString & localFileName)
{
  return complete(command, kind, true, [&](int, const QString & p, QString & r, bool & delimitIt) {
    const QString l = p.toLower();
    if (kind == Local && p == "!\\")
    {
      r = localPath;
      while (r.size() > 1 && r.endsWith('/')) r.chop(1);
    }
    else if (kind == Local && p == "!^!") r = localFileName;
    else if (l == "!s") r = data.SessionUrl;
    else if (l == "!e") r = data.SessionUrlWithPassword;
    else if (p == "!@") r = data.HostName;
    else if (l == "!u") r = data.UserName;
    else if (l == "!p") r = data.Password;
    else if (l == "!#") r = QString::number(data.PortNumber);
    else if (l == "!k") r = data.PublicKeyFile;
    else if (p == "!/") r = path.endsWith('/') ? path : path + '/';
    else if (p == "!&")
    {
      r = fileList;
      delimitIt = false;   // już escapowana
    }
    else if (l == "!n") r = data.SessionName;
    else if (p.startsWith("!?") || p.startsWith("!`")) return false;
    else r = fileName;
    return true;
  });
}

QList<CustomCommand::Prompt> CustomCommand::prompts(const QString & command, Kind kind)
{
  QList<Prompt> out;
  complete(command, kind, false, [&](int, const QString & p, QString &, bool &) {
    if (p.size() >= 3 && p[1] == '?')
    {
      // ParsePromptPattern: "!?prompt?default!", "\?" przed drugim "?" = bez escapowania
      Prompt pr;
      const QString body = p.mid(2, p.size() - 3);
      int pos = int(body.indexOf('?'));
      if (pos >= 0)
      {
        pr.Default = body.mid(pos + 1);
        if (pos > 0 && body[pos - 1] == '\\')
        {
          pr.Delimit = false;
          --pos;
        }
        pr.Text = body.left(pos);
      }
      else
        pr.Text = body;
      out << pr;
    }
    return false;
  });
  return out;
}

QString CustomCommand::interactive(const QString & command, Kind kind, const QStringList & values,
                                   const std::function<QString(const QString &)> & execute)
{
  const QList<Prompt> ps = prompts(command, kind);
  int promptIndex = 0;
  return complete(command, kind, false, [&](int, const QString & p, QString & r, bool & delimitIt) {
    if (p.size() >= 3 && p[1] == '?')
    {
      const int i = promptIndex++;
      r = i < values.size() ? values[i] : (i < ps.size() ? ps[i].Default : QString());
      delimitIt = i < ps.size() ? ps[i].Delimit : true;
      return true;
    }
    if (p.size() >= 3 && p[1] == '`')
    {
      // Polecenie lokalne: najpierw jego własne wzorce (bez plików), potem wynik bez escapowania
      r = execute ? execute(p.mid(2, p.size() - 3)) : QString();
      delimitIt = false;
      return true;
    }
    return false;
  });
}

bool CustomCommand::hasPattern(const QString & command, Kind kind, QChar pattern)
{
  int index = 0;
  while (index < command.size())
  {
    int len;
    QChar cmd;
    if (!getToken(command, index, kind, len, cmd, nullptr))
      return false;
    if ((pattern != '!' && cmd != TextToken && cmd.toLower() == pattern.toLower()) ||
        (pattern == '!' && len == 1 && cmd != TextToken) || (pattern.isNull() && cmd != TextToken))
      return true;
    index += len;
  }
  return false;
}

bool CustomCommand::isFileListCommand(const QString & command, Kind kind) { return hasPattern(command, kind, '&'); }
bool CustomCommand::hasLocalFileName(const QString & command) { return hasPattern(command, Local, '^'); }

bool CustomCommand::isFileCommand(const QString & command, Kind kind)
{
  return hasPattern(command, kind, '!') || hasPattern(command, kind, '&') || (kind == Local && hasLocalFileName(command));
}

bool CustomCommand::isSessionCommand(const QString & command, Kind kind)
{
  for (QChar c : {QChar('@'), QChar('u'), QChar('p'), QChar('#'), QChar('/'), QChar('s'), QChar('e'), QChar('k'), QChar('n')})
    if (hasPattern(command, kind, c))
      return true;
  return false;
}

bool CustomCommand::validate(const QString & command, Kind kind, QString & error)
{
  int index = 0, list = 0, single = 0;
  while (index < command.size())
  {
    int len;
    QChar cmd;
    if (!getToken(command, index, kind, len, cmd, &error))
      return false;
    if (cmd == '&')
      list = index + 1;
    else if (cmd != TextToken && len == 1)
      single = index + 1;
    index += len;
  }
  if (list > 0 && single > 0)
  {
    // CUSTOM_COMMAND_FILELIST_ERROR
    error = tr("Cannot combine file name pattern (starting at %1) with file list pattern (starting at %2).").arg(single).arg(list);
    return false;
  }
  error.clear();
  return true;
}

// ---------------------------------------------------------------------------
QList<CustomCommandType> CustomCommand::defaults()
{
  // TWinConfiguration::DefaultLocalized; "Drukuj" przez lp zamiast notepad.exe /p
  return {
    {tr("&Execute"), "\"./!\"", 0, 0},
    {tr("&Touch"), "touch \"!\"", ccApplyToDirectories | ccRecursive, 0},
    {tr("Ta&r/GZip..."), QString("tar -cz  -f \"!?%1?archive.tgz!\" !&").arg(tr("&Archive Name:")), ccApplyToDirectories, 0},
    {tr("&UnTar/GZip..."), QString("tar -xz --directory=\"!?%1?.!\" -f \"!\"").arg(tr("&Extract to directory:")), 0, 0},
    {tr("&Grep..."), QString("grep \"!?%1?!\" !&").arg(tr("&Search for pattern:")), ccShowResults, 0},
    {tr("&Print"), "lp \"!\"", ccLocal, 0},
  };
}

QList<CustomCommandType> CustomCommand::load(const IniFile & ini, bool * isDefault)
{
  const bool none = ini.value(Interface, "CustomCommandsNone", "0") != "0";
  const auto commands = ini.keys(CommandsSec);
  if (commands.isEmpty() && !none)
  {
    if (isDefault) *isDefault = true;
    return defaults();
  }
  if (isDefault) *isDefault = false;
  QList<CustomCommandType> out;
  for (const auto & [raw, value] : commands)
  {
    CustomCommandType c;
    c.Name = IniFile::unmungeName(raw);
    c.Command = value;
    c.Params = ini.value(ParamsSec, raw, "0").toInt();
    c.ShortCut = ini.value(ShortCutsSec, raw, "0").toInt();
    out << c;
  }
  return out;
}

void CustomCommand::save(IniFile & ini, const QList<CustomCommandType> & list)
{
  for (const QString & s : {CommandsSec, ParamsSec, ShortCutsSec})
    ini.removeSection(s);
  for (const CustomCommandType & c : list)
  {
    const QString key = IniFile::mungeName(c.Name);
    ini.setValue(CommandsSec, key, c.Command);
    ini.setValue(ParamsSec, key, QString::number(c.Params));
    if (c.ShortCut)
      ini.setValue(ShortCutsSec, key, QString::number(c.ShortCut));
  }
  ini.setValue(Interface, "CustomCommandsNone", list.isEmpty() ? "1" : "0");
}

// TShortCut: kod VK | scShift 0x2000 | scCtrl 0x4000 | scAlt 0x8000
int CustomCommand::toShortCut(int qt)
{
  const int key = qt & ~Qt::KeyboardModifierMask;
  int vk = 0;
  if ((key >= Qt::Key_0 && key <= Qt::Key_9) || (key >= Qt::Key_A && key <= Qt::Key_Z))
    vk = key;   // te same kody ASCII
  else if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
    vk = 0x70 + (key - Qt::Key_F1);
  else
    return 0;
  if (qt & Qt::ShiftModifier) vk |= 0x2000;
  if (qt & Qt::ControlModifier) vk |= 0x4000;
  if (qt & Qt::AltModifier) vk |= 0x8000;
  return vk;
}

int CustomCommand::toQtKey(int sc)
{
  const int vk = sc & 0xFF;
  int key = 0;
  if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z'))
    key = vk;
  else if (vk >= 0x70 && vk <= 0x87)
    key = Qt::Key_F1 + (vk - 0x70);
  else
    return 0;
  if (sc & 0x2000) key |= Qt::ShiftModifier;
  if (sc & 0x4000) key |= Qt::ControlModifier;
  if (sc & 0x8000) key |= Qt::AltModifier;
  return key;
}

QString CustomCommand::shortCutText(int sc)
{
  const int k = toQtKey(sc);
  return k ? QKeySequence(k).toString(QKeySequence::NativeText) : QString();
}
