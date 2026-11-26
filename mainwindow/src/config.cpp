// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"
#include <QCryptographicHash>
#include <functional>
#include <QRandomGenerator>
#include <QCoreApplication>
#include <QProcess>
#include "filemasks.h"
#include <QUrl>
#include "passwords.h"
#include "sessiondata.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <limits>

bool IniFile::load(const QString & path)
{
  FSections.clear();
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return false;
  QTextStream in(&f);
  Section * cur = nullptr;
  while (!in.atEnd())
  {
    const QString line = in.readLine().trimmed();
    if (line.isEmpty() || line.startsWith(';'))
      continue;
    if (line.startsWith('[') && line.endsWith(']'))
    {
      FSections.append({line.mid(1, line.size() - 2), {}});
      cur = &FSections.last();
      continue;
    }
    const int eq = line.indexOf('=');
    if (cur && eq > 0)
      cur->Keys.append({line.left(eq), line.mid(eq + 1)});
  }
  return true;
}

bool IniFile::save(const QString & path) const
{
  QDir().mkpath(QFileInfo(path).path());
  QSaveFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  QTextStream out(&f);
  for (const Section & s : FSections)
  {
    out << '[' << s.Name << "]\n";
    for (const auto & k : s.Keys)
      out << k.first << '=' << k.second << '\n';
    out << '\n';
  }
  out.flush();
  return f.commit();
}

IniFile::Section * IniFile::find(const QString & name)
{
  for (Section & s : FSections)
    if (s.Name == name)
      return &s;
  return nullptr;
}

const IniFile::Section * IniFile::find(const QString & name) const
{
  for (const Section & s : FSections)
    if (s.Name == name)
      return &s;
  return nullptr;
}

QString IniFile::value(const QString & section, const QString & key, const QString & def) const
{
  if (const Section * s = find(section))
    for (const auto & k : s->Keys)
      if (k.first == key)
        return k.second;
  return def;
}

void IniFile::setValue(const QString & section, const QString & key, const QString & value)
{
  Section * s = find(section);
  if (!s)
  {
    FSections.append({section, {}});
    s = &FSections.last();
  }
  for (auto & k : s->Keys)
    if (k.first == key)
    {
      k.second = value;
      return;
    }
  s->Keys.append({key, value});
}

QStringList IniFile::sections() const
{
  QStringList out;
  for (const Section & s : FSections)
    out << s.Name;
  return out;
}

void IniFile::removeSection(const QString & section)
{
  FSections.removeIf([&](const Section & s) { return s.Name == section; });
}

void IniFile::removeSectionsWithPrefix(const QString & prefix)
{
  FSections.removeIf([&](const Section & s) { return s.Name.startsWith(prefix); });
}

QList<QPair<QString, QString>> IniFile::keys(const QString & section) const
{
  if (const Section * s = find(section))
    return s->Keys;
  return {};
}

// ---------------------------------------------------------------------------
Configuration & Configuration::instance()
{
  static Configuration c;
  return c;
}

QString IniFile::mungeName(const QString & s)
{
  QString out;
  for (const QChar c : s)
  {
    if (c.unicode() < 0x80 && c != '=' && c != '%')
      out += c;
    else
      for (const char b : QString(c).toUtf8())
        out += QString("%%1").arg(uchar(b), 2, 16, QChar('0')).toUpper();
  }
  return out;
}

QString IniFile::unmungeName(const QString & s)
{
  return s.contains('%') ? QUrl::fromPercentEncoding(s.toUtf8()) : s;
}

QString Configuration::defaultIniPath()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/TuxSCP/WinSCP.ini";
}

// Preferencje > Miejsce zapisu > Własny plik INI: ścieżka zapisana w ~/.config/TuxSCP/custom-ini
// (w WinSCP – w rejestrze albo /ini= w wierszu poleceń)
QString Configuration::customIniPointer()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/TuxSCP/custom-ini";
}

QString Configuration::customIniPath()
{
  QFile f(customIniPointer());
  if (!f.open(QIODevice::ReadOnly))
    return QString();
  return QString::fromUtf8(f.readAll()).trimmed();
}

void Configuration::setCustomIniPath(const QString & path)
{
  if (path.isEmpty())
  {
    QFile::remove(customIniPointer());
    return;
  }
  QDir().mkpath(QFileInfo(customIniPointer()).path());
  QFile f(customIniPointer());
  if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    f.write(path.toUtf8() + '\n');
}

QString Configuration::iniPath()
{
  const QString custom = customIniPath();
  return custom.isEmpty() ? defaultIniPath() : custom;
}

namespace {
const QString Interface = "Configuration\\Interface";
const QString Editor = "Configuration\\Interface\\Editor";
const QString QueueView = "Configuration\\Interface\\QueueView";
const QString CopyParamSec = "Configuration\\Interface\\CopyParam";

// WinSCP zapisuje bool jako 0/1
bool b(const IniFile & ini, const QString & sec, const QString & key, bool def)
{
  return ini.value(sec, key, def ? "1" : "0") != "0";
}
// TDateTime zapisywany przez WinSCP binarnie (WriteBinaryData: szesnastkowo 8 bajtów double) – w sekundach
int dateTimeSecs(const IniFile & ini, const QString & sec, const QString & key, int def)
{
  const QByteArray hex = QByteArray::fromHex(ini.value(sec, key).toLatin1());
  if (hex.size() != 8)
    return def;
  double days;
  memcpy(&days, hex.constData(), 8);
  return int(days * 86400 + 0.5);
}

QString dateTimeHex(int secs)
{
  const double days = secs / 86400.0;
  return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(&days), 8).toHex().toUpper());
}

// Float (WriteFloat) – też binarnie, 8 bajtów double
double floatValue(const IniFile & ini, const QString & sec, const QString & key, double def)
{
  const QByteArray hex = QByteArray::fromHex(ini.value(sec, key).toLatin1());
  if (hex.size() != 8)
    return def;
  double v;
  memcpy(&v, hex.constData(), 8);
  return v;
}

int n(const IniFile & ini, const QString & sec, const QString & key, int def)
{
  bool ok = false;
  const int v = ini.value(sec, key).toInt(&ok);
  return ok ? v : def;
}
} // namespace

QStringList commaTextSplit(const QString & text)
{
  QStringList out;
  int i = 0;
  const int len = int(text.size());
  auto skipSpace = [&] { while (i < len && text[i].unicode() <= ' ') ++i; };
  skipSpace();
  while (i < len)
  {
    QString item;
    if (text[i] == '"')
    {
      ++i;
      while (i < len)
      {
        if (text[i] == '"')
        {
          if (i + 1 < len && text[i + 1] == '"') { item += '"'; i += 2; continue; }
          ++i;
          break;
        }
        item += text[i++];
      }
      // tekst po cudzysłowie zamykającym aż do separatora dołączany (jak AnsiExtractQuotedStr)
      while (i < len && text[i] != ',' && text[i].unicode() > ' ')
        item += text[i++];
    }
    else
      while (i < len && text[i] != ',' && text[i].unicode() > ' ')
        item += text[i++];
    out << item;
    skipSpace();
    if (i < len && text[i] == ',')
    {
      ++i;
      skipSpace();
      if (i >= len)
        out << QString();   // separator na końcu = pusty element
    }
  }
  return out;
}

QString commaTextJoin(const QStringList & items)
{
  QStringList out;
  for (QString item : items)
  {
    bool quote = item.isEmpty();
    for (const QChar c : item)
      if (c.unicode() <= ' ' || c == ',' || c == '"') { quote = true; break; }
    if (quote)
      item = '"' + item.replace('"', "\"\"") + '"';
    out << item;
  }
  return out.join(',');
}

void Configuration::load()
{
  IniFile ini;
  ini.load(iniPath());
  ConfirmOverwriting = b(ini, Interface, "ConfirmOverwriting", true);
  ConfirmDeleting = b(ini, Interface, "ConfirmDeleting", true);
  ConfirmRecycling = b(ini, Interface, "ConfirmRecycling", true);
  DeleteToRecycleBin = b(ini, Interface, "DeleteToRecycleBin", true);
  ShowHiddenFiles = b(ini, Interface, "ShowHiddenFiles", false);
  FormatSizeBytes = n(ini, Interface, "FormatSizeBytes", 1);
  RenameWholeName = b(ini, Interface, "RenameWholeName", false);
  DefaultDirIsHome = b(ini, Interface, "DefaultDirIsHome", true);
  SynchronizeSummary = b(ini, Interface, "SynchronizeSummary", true);
  DDTransferConfirmation = qBound(0, n(ini, Interface, "DDTransferConfirmation2", 2), 2);
  ConfirmExitOnCompletion = b(ini, Interface, "ConfirmExitOnCompletion", true);
  ConfirmCommandSession = b(ini, Interface, "ConfirmCommandSession", true);
  BalloonNotifications = b(ini, Interface, "BalloonNotifications", true);
  PreservePanelState = b(ini, Interface, "PreservePanelState", true);
  PanelSearch = qBound(-1, n(ini, Interface, "PanelSearch", 0), 2);
  NortonLikeMode = qBound(0, n(ini, Interface + "\\Commander", "ExplorerStyleSelection", 1), 2);
  TreeOnLeft = b(ini, Interface + "\\Commander", "TreeOnLeft", false);
  ExplorerKeyboardShortcuts = b(ini, Interface + "\\Commander", "ExplorerKeyboardShortcuts", false);
  ShowFullAddress = b(ini, Interface + "\\Explorer", "ShowFullAddress", true);
  EditorCheckNotModified = b(ini, Interface, "EditorCheckNotModified", false);
  EnableQueueByDefault = b(ini, Interface, "EnableQueueByDefault", true);
  MinimizeToTray = b(ini, Interface, "MinimizeToTray", false);
  ExternalSessionInExistingInstance = b(ini, Interface, "ExternalSessionInExistingInstance", true);
  AutoSaveWorkspace = b(ini, Interface, "AutoSaveWorkspace", false);
  AutoWorkspace = ini.value(Interface, "AutoWorkspace");
  AutoSaveWorkspacePasswords = b(ini, Interface, "AutoSaveWorkspacePasswords", false);
  SessionRememberPassword = b(ini, Interface, "QueueRememberPassword", true);
  PuttyPath = ini.value(Interface, "PuttyPath");
  AutoOpenInPutty = b(ini, Interface, "AutoOpenInPutty", false);
  PuttyPassword = b(ini, Interface, "PuttyPassword", false);
  TryFtpWhenSshFails = b(ini, Interface, "TryFtpWhenSshFails", true);
  ShowInaccesibleDirectories = b(ini, Interface, "ShowInaccesibleDirectories", true);
  NaturalOrderNumericalSorting = b(ini, Interface, "NaturalOrderNumericalSorting", true);
  AlwaysSortDirectoriesByName = b(ini, Interface, "AlwaysSortDirectoriesByName", false);
  FullRowSelect = b(ini, Interface, "FullRowSelect", false);
  ShowLoginWhenNoSession = b(ini, Interface, "ShowLoginWhenNoSession", true);
  UseLocationProfiles = b(ini, Interface, "UseLocationProfiles", false);
  UseSharedBookmarks = b(ini, Interface, "UseSharedBookmarks", false);
  SelectMask = ini.value(Interface, "SelectMask", "*.*");
  SelectDirectories = b(ini, Interface, "SelectDirectories", false);
  CopyParamAutoSelectNotice = b(ini, Interface, "CopyParamAutoSelectNotice", true);
  QueueTransfersLimit = n(ini, Interface, "QueueTransfersLimit", 2);
  SessionReopenAuto = n(ini, Interface, "SessionReopenAuto", 5000);
  ConfirmClosingSession = b(ini, Interface, "ConfirmClosingSession", true);
  ConfirmTransferring = b(ini, Interface, "ConfirmTransferring", true);
  ContinueOnError = b(ini, Interface, "ContinueOnError", false);
  ConfirmResume = b(ini, Interface, "ConfirmResume", true);
  BeepOnFinish = b(ini, Interface, "BeepOnFinish", false);
  BeepOnFinishAfter = dateTimeSecs(ini, Interface, "BeepOnFinishAfter", 30);
  FlashTaskbar = b(ini, Interface, "FlashTaskbar", true);
  DoubleClickAction = n(ini, Interface, "CopyOnDoubleClick", 2);
  CopyOnDoubleClickConfirmation = b(ini, Interface, "CopyOnDoubleClickConfirmation", false);
  PanelFontName = ini.value(Interface, "PanelFontName");
  PanelFontSize = n(ini, Interface, "PanelFontSize", 0);
  SwappedPanels = b(ini, Interface + "\\Commander", "SwappedPanels", false);
  StatusBar = b(ini, Interface + "\\Commander", "StatusBar", true);
  SessionsTabs = b(ini, Interface + "\\Commander", "SessionsTabs", true);
  LocalStatusBar = b(ini, Interface + "\\Commander\\LocalPanel", "StatusBar", true);
  RemoteStatusBar = b(ini, Interface + "\\Commander\\RemotePanel", "StatusBar", true);
  // Klucz z czasów nazwy LinuxSCP ("LinuxSCPToolbars") – odczytywany, gdy nowego jeszcze nie ma
  ToolbarsVisibility = ini.value(Interface + "\\Commander", "TuxSCPToolbars",
                                 ini.value(Interface + "\\Commander", "LinuxSCPToolbars"));
  ExplorerToolbarsVisibility = ini.value(Interface + "\\Explorer", "TuxSCPToolbars",
                                         ini.value(Interface + "\\Explorer", "LinuxSCPToolbars"));
  LockToolbars = b(ini, Interface, "LockToolbars", false);
  SelectiveToolbarText = b(ini, Interface, "SelectiveToolbarText", true);
  LargerToolbar = qBound(0, n(ini, Interface, "LargerToolbar", 0), 2);
  LocalPanelDirViewParams = ini.value(Interface + "\\Commander\\LocalPanel", "DirViewParams", LocalPanelDirViewParams);
  RemotePanelDirViewParams = ini.value(Interface + "\\Commander\\RemotePanel", "DirViewParams", RemotePanelDirViewParams);
  OtherLocalPanelDirViewParams = ini.value(Interface + "\\Commander\\OtherLocalPanel", "DirViewParams",
                                           OtherLocalPanelDirViewParams);
  PreserveLocalDirectory = b(ini, Interface + "\\Commander", "PreserveLocalDirectory", false);
  PathInCaption = n(ini, Interface, "PathInCaption", 0);
  KeepOpenWhenNoSession = b(ini, Interface, "KeepOpenWhenNoSession", true);
  SessionTabCaptionTruncation = b(ini, Interface, "SessionTabCaptionTruncation", true);
  DefaultToNewRemoteTab = b(ini, Interface, "DefaultToNewRemoteTab", true);
  DarkTheme = qBound(0, n(ini, Interface, "DarkTheme", 2), 2);
  SessionSilentDisconnect = b(ini, Interface, "SessionSilentDisconnect", false);
  RefreshRemotePanel = b(ini, Interface, "RefreshRemotePanel", false);
  RefreshRemotePanelInterval = dateTimeSecs(ini, Interface, "RefreshRemotePanelInterval", 60);
  DDWarnLackOfTempSpace = b(ini, Interface, "DDWarnLackOfTempSpace", true);
  {
    // Drzewa katalogów paneli Commandera i Explorera, wybór interfejsu
    const QString commander = Interface + "\\Commander\\";
    const QList<QPair<QString, PanelTree *>> trees = {
      {"LocalPanel", &LocalPanelTree}, {"RemotePanel", &RemotePanelTree}, {"OtherLocalPanel", &OtherLocalPanelTree}};
    for (const auto & [name, tree] : trees)
    {
      tree->DriveView = b(ini, commander + name, "DriveView", false);
      tree->DriveViewHeight = qBound(30, n(ini, commander + name, "DriveViewHeight", 100), 2000);
      tree->DriveViewWidth = qBound(30, n(ini, commander + name, "DriveViewWidth", 100), 2000);
      tree->ViewStyle = qBound(0, n(ini, commander + name, "ViewStyle", 3), 4);
    }
    UiInterface = qBound(0, n(ini, Interface, "Interface", 0), 1);
    ExplorerDriveView = b(ini, Interface + "\\Explorer", "DriveView", true);
    ExplorerDriveViewWidth = qBound(70, n(ini, Interface + "\\Explorer", "DriveViewWidth", 180), 2000);
    ExplorerViewStyle = qBound(0, n(ini, Interface + "\\Explorer", "ViewStyle", 0), 4);
    History.clear();
    const QString prefix = "Configuration\\History\\";
    for (const QString & sec : ini.sections())
      if (sec.startsWith(prefix))
      {
        QMap<int, QString> values;
        for (const auto & kv : ini.keys(sec))
        {
          bool ok = false;
          const int i = kv.first.toInt(&ok);
          if (ok)
            values.insert(i, kv.second);
        }
        History.insert(sec.mid(prefix.size()), values.values());
      }
  }
  ExtensionsDeleted = ini.value(Interface, "FExtensionsDeleted").split('|', Qt::SkipEmptyParts);
  CustomCommandOptions.clear();
  for (const auto & kv : ini.keys(Interface + "\\CustomCommandOptions"))
    CustomCommandOptions.insert(IniFile::unmungeName(kv.first), kv.second);
  reloadExtensions();
  Banners.clear();
  for (const auto & kv : ini.keys("Configuration\\Banners"))
    Banners.insert(IniFile::unmungeName(kv.first), kv.second);
  DDWarnLackOfTempSpaceRatio = floatValue(ini, Interface, "DDWarnLackOfTempSpaceRatio", 1.1);
  DDTemporaryDirectory = ini.value(Interface, "DDTemporaryDirectory");
  TemporaryDirectoryAppendSession = b(ini, Interface, "TemporaryDirectoryAppendSession", false);
  TemporaryDirectoryAppendPath = b(ini, Interface, "TemporaryDirectoryAppendPath", true);
  TemporaryDirectoryDeterministic = b(ini, Interface, "TemporaryDirectoryDeterministic", false);
  TemporaryDirectoryCleanup = b(ini, Interface, "TemporaryDirectoryCleanup", true);
  ConfirmTemporaryDirectoryCleanup = b(ini, Interface, "ConfirmTemporaryDirectoryCleanup", true);
  {
    // TFileColorData::LoadList: kolor szesnastkowo (RestoreColor), ":" i maska
    QList<FileColor> colors;
    for (const QString & item : commaTextSplit(ini.value(Interface, "FileColors")))
    {
      const int colon = int(item.indexOf(':'));
      FileColor fc;
      fc.Color = (colon < 0 ? item : item.left(colon)).toInt(nullptr, 16);
      fc.Mask = colon < 0 ? QString() : item.mid(colon + 1);
      colors << fc;
    }
    setFileColors(colors);
  }
  ExternalIpAddress = ini.value(Interface, "ExternalIpAddress");
  LocalPortNumberMin = n(ini, Interface, "LocalPortNumberMin", 0);
  LocalPortNumberMax = n(ini, Interface, "LocalPortNumberMax", 0);
  SessionReopenTimeout = n(ini, Interface, "SessionReopenTimeout", 0);
  SessionReopenAutoStall = n(ini, Interface, "SessionReopenAutoStall", 60000);
  SessionReopenAutoIdle = n(ini, Interface, "SessionReopenAutoIdle", 9000);
  SessionReopenAutoIdleOn = b(ini, Interface, "SessionReopenAutoIdleOn", true);
  SessionReopenAutoInactive = b(ini, Interface, "SessionReopenAutoInactive", false);
  QueueKeepDoneItems = b(ini, Interface, "QueueKeepDoneItems", true);
  QueueKeepDoneItemsFor = n(ini, Interface, "QueueKeepDoneItemsFor", 15);
  QueueByDefault = b(ini, CopyParamSec, "Queue", false);
  QueueNoConfirmation = b(ini, CopyParamSec, "QueueNoConfirmation", true);
  QueueParallel = b(ini, CopyParamSec, "QueueParallel", true);
  ParallelTransferThreshold = n(ini, Interface, "ParallelTransferThreshold", -1);
  AutoReadDirectoryAfterOp = b(ini, Interface, "AutoReadDirectoryAfterOp", true);
  LocaleSafe = n(ini, Interface, "LocaleSafe", 0);
  SynchronizeParams = n(ini, Interface, "SynchronizeParams", 0x42);
  SynchronizeMode = n(ini, Interface, "SynchronizeMode", 0);
  SynchronizeOptions = n(ini, Interface, "SynchronizeOptions", 0x01 | 0x04);
  QueueAutoPopup = b(ini, Interface, "QueueAutoPopup", true);
  WorkspaceConnectAll = b(ini, Interface, "WorkspaceConnectAll", false);
  CompareByTime = b(ini, Interface + "\\Commander", "CompareByTime", true);
  CompareBySize = b(ini, Interface + "\\Commander", "CompareBySize", false);
  EditorFontName = ini.value(Editor, "FontName2");
  EditorEncoding = n(ini, Editor, "Encoding", 65001);
  EditorFontColor = n(ini, Editor, "FontColor", 0);
  EditorBackgroundColor = n(ini, Editor, "BackgroundColor", 0);
  // TEditorList::Load: podklucze 0, 1, …; bez listy – jeden edytor wewnętrzny dla wszystkich plików
  EditorList.clear();
  for (int i = 0;; ++i)
  {
    const QString sec = Editor + "\\" + QString::number(i);
    if (!ini.sections().contains(sec))
      break;
    EditorPreference e;
    e.FileMask = ini.value(sec, "FileMask", "*.*");
    e.Editor = n(ini, sec, "Editor", EditorPreference::Internal);
    e.ExternalEditor = ini.value(sec, "ExternalEditor");
    e.ExternalEditorText = b(ini, sec, "ExternalEditorText", false);
    e.SDIExternalEditor = b(ini, sec, "SDIExternalEditor", false);
    EditorList << e;
  }
  if (EditorList.isEmpty())
    EditorList << EditorPreference();
  EditorFontSize = n(ini, Editor, "FontSize", 10);
  EditorWordWrap = b(ini, Editor, "WordWrap", false);
  EditorTabSize = n(ini, Editor, "TabSize", 8);
  EditorWarnLargeFile = b(ini, Editor, "WarnOrLargeFileSize", true);
  EditorLargeFileSize = n(ini, Editor, "LargeFileSize", 10 * 1024);
  QueueViewShow = n(ini, QueueView, "Show", 1);
  QueueFileList = b(ini, QueueView, "FileList", false);
  QueueFileListHeight = qBound(20, n(ini, QueueView, "FileListHeight", 90), 2000);
  QueueViewToolBar = b(ini, QueueView, "ToolBar", true);
  DefaultCopyParam = CopyParam();
  DefaultCopyParam.load(ini, CopyParamSec);
  CopyParamCurrent = ini.value(Interface, "CopyParamCurrent");
  CustomCommandList = CustomCommand::load(ini, &CustomCommandsDefaults);
  const int presets = n(ini, CopyParamSec, "CopyParamList", -1);
  CopyParamListDefaults = presets < 0;
  CopyParamList.clear();
  if (CopyParamListDefaults)
    CopyParamList = CopyParams::defaultPresets(DefaultCopyParam);
  for (int i = 0; i < presets; ++i)
  {
    const QString sec = CopyParamSec + "\\" + QString::number(i);
    CopyParamPreset p;
    p.Name = ini.value(sec, "Name", QString::number(i));
    p.Params.load(ini, sec);
    p.HasRule = b(ini, sec, "HasRule", false);
    p.RuleHostName = ini.value(sec, "HostName");
    p.RuleUserName = ini.value(sec, "UserName");
    p.RuleRemoteDirectory = ini.value(sec, "RemoteDirectory");
    p.RuleLocalDirectory = ini.value(sec, "LocalDirectory");
    CopyParamList << p;
  }
  g_ResumeThreshold = resumeThresholdBytes();
  {
    const QString L = "Configuration\\Logging";
    Logging = b(ini, L, "Logging", false);
    LogFileName = ini.value(L, "LogFileName", "%TEMP%/!S.log").replace('\\', '/');
    LogFileAppend = b(ini, L, "LogFileAppend", true);
    LogSensitive = b(ini, L, "LogSensitive", false);
    LogMaxSize = ini.value(L, "LogMaxSize", "0").toLongLong();
    LogMaxCount = n(ini, L, "LogMaxCount", 0);
    LogProtocol = n(ini, L, "LogProtocol", 0);
    LogActions = b(ini, L, "LogActions", false);
    ActionsLogFileName = ini.value(L, "ActionsLogFileName", "%TEMP%/!S.xml").replace('\\', '/');
  }
  UseMasterPassword = b(ini, "Configuration\\Security", "UseMasterPassword", false);
  MasterPasswordVerifier = ini.value("Configuration\\Security", "MasterPasswordVerifier");
}

bool Configuration::save()
{
  IniFile ini;
  ini.load(iniPath());   // zachowaj strony i nieznane klucze
  auto sb = [&](const QString & sec, const char * key, bool v) { ini.setValue(sec, key, v ? "1" : "0"); };
  auto sn = [&](const QString & sec, const char * key, qint64 v) { ini.setValue(sec, key, QString::number(v)); };
  sb(Interface, "ConfirmOverwriting", ConfirmOverwriting);
  sb(Interface, "ConfirmDeleting", ConfirmDeleting);
  sb(Interface, "ConfirmRecycling", ConfirmRecycling);
  sb(Interface, "DeleteToRecycleBin", DeleteToRecycleBin);
  sb(Interface, "ShowHiddenFiles", ShowHiddenFiles);
  sn(Interface, "FormatSizeBytes", FormatSizeBytes);
  sb(Interface, "RenameWholeName", RenameWholeName);
  sb(Interface, "DefaultDirIsHome", DefaultDirIsHome);
  sb(Interface, "SynchronizeSummary", SynchronizeSummary);
  sn(Interface, "DDTransferConfirmation2", DDTransferConfirmation);
  sb(Interface, "ConfirmExitOnCompletion", ConfirmExitOnCompletion);
  sb(Interface, "ConfirmCommandSession", ConfirmCommandSession);
  sb(Interface, "BalloonNotifications", BalloonNotifications);
  sb(Interface, "PreservePanelState", PreservePanelState);
  sn(Interface, "PanelSearch", PanelSearch);
  sn(Interface + "\\Commander", "ExplorerStyleSelection", NortonLikeMode);
  sb(Interface + "\\Commander", "TreeOnLeft", TreeOnLeft);
  sb(Interface + "\\Commander", "ExplorerKeyboardShortcuts", ExplorerKeyboardShortcuts);
  sb(Interface + "\\Explorer", "ShowFullAddress", ShowFullAddress);
  sb(Interface, "EditorCheckNotModified", EditorCheckNotModified);
  sb(Interface, "EnableQueueByDefault", EnableQueueByDefault);
  sb(Interface, "MinimizeToTray", MinimizeToTray);
  sb(Interface, "ExternalSessionInExistingInstance", ExternalSessionInExistingInstance);
  sb(Interface, "AutoSaveWorkspace", AutoSaveWorkspace);
  ini.setValue(Interface, "AutoWorkspace", AutoWorkspace);
  sb(Interface, "AutoSaveWorkspacePasswords", AutoSaveWorkspacePasswords);
  sb(Interface, "QueueRememberPassword", SessionRememberPassword);
  ini.setValue(Interface, "PuttyPath", PuttyPath);
  sb(Interface, "AutoOpenInPutty", AutoOpenInPutty);
  sb(Interface, "PuttyPassword", PuttyPassword);
  sb(Interface, "TryFtpWhenSshFails", TryFtpWhenSshFails);
  sb(Interface, "ShowInaccesibleDirectories", ShowInaccesibleDirectories);
  sb(Interface, "NaturalOrderNumericalSorting", NaturalOrderNumericalSorting);
  sb(Interface, "AlwaysSortDirectoriesByName", AlwaysSortDirectoriesByName);
  sb(Interface, "FullRowSelect", FullRowSelect);
  sb(Interface, "ShowLoginWhenNoSession", ShowLoginWhenNoSession);
  sb(Interface, "UseLocationProfiles", UseLocationProfiles);
  sb(Interface, "UseSharedBookmarks", UseSharedBookmarks);
  ini.setValue(Interface, "SelectMask", SelectMask);
  sb(Interface, "SelectDirectories", SelectDirectories);
  sb(Interface, "CopyParamAutoSelectNotice", CopyParamAutoSelectNotice);
  sn(Interface, "QueueTransfersLimit", QueueTransfersLimit);
  sn(Interface, "SessionReopenAuto", SessionReopenAuto);
  sb(Interface, "ConfirmClosingSession", ConfirmClosingSession);
  sb(Interface, "ConfirmTransferring", ConfirmTransferring);
  sb(Interface, "ContinueOnError", ContinueOnError);
  sb(Interface, "ConfirmResume", ConfirmResume);
  sb(Interface, "BeepOnFinish", BeepOnFinish);
  ini.setValue(Interface, "BeepOnFinishAfter", dateTimeHex(BeepOnFinishAfter));
  sb(Interface, "FlashTaskbar", FlashTaskbar);
  sn(Interface, "CopyOnDoubleClick", DoubleClickAction);
  sb(Interface, "CopyOnDoubleClickConfirmation", CopyOnDoubleClickConfirmation);
  ini.setValue(Interface, "PanelFontName", PanelFontName);
  sn(Interface, "PanelFontSize", PanelFontSize);
  sb(Interface + "\\Commander", "SwappedPanels", SwappedPanels);
  sb(Interface + "\\Commander", "StatusBar", StatusBar);
  sb(Interface + "\\Commander", "SessionsTabs", SessionsTabs);
  sb(Interface + "\\Commander\\LocalPanel", "StatusBar", LocalStatusBar);
  sb(Interface + "\\Commander\\RemotePanel", "StatusBar", RemoteStatusBar);
  ini.setValue(Interface + "\\Commander", "TuxSCPToolbars", ToolbarsVisibility);
  ini.setValue(Interface + "\\Explorer", "TuxSCPToolbars", ExplorerToolbarsVisibility);
  sb(Interface, "LockToolbars", LockToolbars);
  sb(Interface, "SelectiveToolbarText", SelectiveToolbarText);
  sn(Interface, "LargerToolbar", LargerToolbar);
  ini.setValue(Interface + "\\Commander\\LocalPanel", "DirViewParams", LocalPanelDirViewParams);
  ini.setValue(Interface + "\\Commander\\RemotePanel", "DirViewParams", RemotePanelDirViewParams);
  ini.setValue(Interface + "\\Commander\\OtherLocalPanel", "DirViewParams", OtherLocalPanelDirViewParams);
  sb(Interface + "\\Commander", "PreserveLocalDirectory", PreserveLocalDirectory);
  sn(Interface, "PathInCaption", PathInCaption);
  sb(Interface, "KeepOpenWhenNoSession", KeepOpenWhenNoSession);
  sb(Interface, "SessionTabCaptionTruncation", SessionTabCaptionTruncation);
  sb(Interface, "DefaultToNewRemoteTab", DefaultToNewRemoteTab);
  sn(Interface, "DarkTheme", DarkTheme);
  sb(Interface, "SessionSilentDisconnect", SessionSilentDisconnect);
  sb(Interface, "RefreshRemotePanel", RefreshRemotePanel);
  ini.setValue(Interface, "RefreshRemotePanelInterval", dateTimeHex(RefreshRemotePanelInterval));
  sb(Interface, "DDWarnLackOfTempSpace", DDWarnLackOfTempSpace);
  ini.setValue(Interface, "DDTemporaryDirectory", DDTemporaryDirectory);
  sb(Interface, "TemporaryDirectoryAppendSession", TemporaryDirectoryAppendSession);
  sb(Interface, "TemporaryDirectoryAppendPath", TemporaryDirectoryAppendPath);
  sb(Interface, "TemporaryDirectoryDeterministic", TemporaryDirectoryDeterministic);
  sb(Interface, "TemporaryDirectoryCleanup", TemporaryDirectoryCleanup);
  sb(Interface, "ConfirmTemporaryDirectoryCleanup", ConfirmTemporaryDirectoryCleanup);
  {
    const QString commander = Interface + "\\Commander\\";
    const QList<QPair<QString, const PanelTree *>> trees = {
      {"LocalPanel", &LocalPanelTree}, {"RemotePanel", &RemotePanelTree}, {"OtherLocalPanel", &OtherLocalPanelTree}};
    for (const auto & [name, tree] : trees)
    {
      sb(commander + name, "DriveView", tree->DriveView);
      sn(commander + name, "DriveViewHeight", tree->DriveViewHeight);
      sn(commander + name, "DriveViewWidth", tree->DriveViewWidth);
      sn(commander + name, "ViewStyle", tree->ViewStyle);
    }
    sn(Interface, "Interface", UiInterface);
    sb(Interface + "\\Explorer", "DriveView", ExplorerDriveView);
    sn(Interface + "\\Explorer", "DriveViewWidth", ExplorerDriveViewWidth);
    sn(Interface + "\\Explorer", "ViewStyle", ExplorerViewStyle);
    ini.removeSectionsWithPrefix("Configuration\\History\\");
    for (auto it = History.cbegin(); it != History.cend(); ++it)
      for (int i = 0; i < it.value().size(); ++i)
        ini.setValue("Configuration\\History\\" + it.key(), QString::number(i), it.value()[i]);
  }
  ini.setValue(Interface, "FExtensionsDeleted", ExtensionsDeleted.join('|'));
  ini.removeSection(Interface + "\\CustomCommandOptions");
  for (auto it = CustomCommandOptions.cbegin(); it != CustomCommandOptions.cend(); ++it)
    ini.setValue(Interface + "\\CustomCommandOptions", IniFile::mungeName(it.key()), it.value());
  ini.removeSection("Configuration\\Banners");
  for (auto it = Banners.cbegin(); it != Banners.cend(); ++it)
    ini.setValue("Configuration\\Banners", IniFile::mungeName(it.key()), it.value());
  {
    QStringList items;
    for (const FileColor & fc : FileColors)   // StoreColor: IntToHex(Color, 6)
      items << QString::number(fc.Color, 16).toUpper().rightJustified(6, '0') + ':' + fc.Mask;
    ini.setValue(Interface, "FileColors", commaTextJoin(items));
  }
  ini.setValue(Interface, "ExternalIpAddress", ExternalIpAddress);
  sn(Interface, "LocalPortNumberMin", LocalPortNumberMin);
  sn(Interface, "LocalPortNumberMax", LocalPortNumberMax);
  sn(Interface, "SessionReopenTimeout", SessionReopenTimeout);
  sn(Interface, "SessionReopenAutoStall", SessionReopenAutoStall);
  sn(Interface, "SessionReopenAutoIdle", SessionReopenAutoIdle);
  sb(Interface, "SessionReopenAutoIdleOn", SessionReopenAutoIdleOn);
  sb(Interface, "SessionReopenAutoInactive", SessionReopenAutoInactive);
  sb(Interface, "QueueKeepDoneItems", QueueKeepDoneItems);
  sn(Interface, "QueueKeepDoneItemsFor", QueueKeepDoneItemsFor);
  sb(Interface, "AutoReadDirectoryAfterOp", AutoReadDirectoryAfterOp);
  if (LocaleSafe)
    sn(Interface, "LocaleSafe", LocaleSafe);
  sn(Interface, "SynchronizeParams", SynchronizeParams);
  sn(Interface, "SynchronizeOptions", SynchronizeOptions);
  sb(Interface, "QueueAutoPopup", QueueAutoPopup);
  sb(Interface, "WorkspaceConnectAll", WorkspaceConnectAll);
  sn(Interface, "SynchronizeMode", SynchronizeMode);
  sb(Interface + "\\Commander", "CompareByTime", CompareByTime);
  sb(Interface + "\\Commander", "CompareBySize", CompareBySize);
  ini.setValue(Editor, "FontName2", EditorFontName);
  sn(Editor, "Encoding", EditorEncoding);
  sn(Editor, "FontColor", EditorFontColor);
  sn(Editor, "BackgroundColor", EditorBackgroundColor);
  ini.removeSectionsWithPrefix(Editor + "\\");
  for (int i = 0; i < EditorList.size(); ++i)
  {
    const QString sec = Editor + "\\" + QString::number(i);
    const EditorPreference & e = EditorList[i];
    ini.setValue(sec, "FileMask", e.FileMask);
    sn(sec, "Editor", e.Editor);
    ini.setValue(sec, "ExternalEditor", e.ExternalEditor);
    sb(sec, "ExternalEditorText", e.ExternalEditorText);
    sb(sec, "SDIExternalEditor", e.SDIExternalEditor);
    sb(sec, "DetectMDIExternalEditor", false);
  }
  sn(Editor, "FontSize", EditorFontSize);
  sb(Editor, "WordWrap", EditorWordWrap);
  sn(Editor, "TabSize", EditorTabSize);
  sb(Editor, "WarnOrLargeFileSize", EditorWarnLargeFile);
  sn(Editor, "LargeFileSize", EditorLargeFileSize);
  sn(QueueView, "Show", QueueViewShow);
  sb(QueueView, "FileList", QueueFileList);
  sn(QueueView, "FileListHeight", QueueFileListHeight);
  sb(QueueView, "ToolBar", QueueViewToolBar);
  DefaultCopyParam.save(ini, CopyParamSec);
  sb(CopyParamSec, "Queue", QueueByDefault);
  sb(CopyParamSec, "QueueNoConfirmation", QueueNoConfirmation);
  sb(CopyParamSec, "QueueParallel", QueueParallel);
  sn(Interface, "ParallelTransferThreshold", ParallelTransferThreshold);
  ini.setValue(Interface, "CopyParamCurrent", CopyParamCurrent);
  if (!CustomCommandsDefaults)
    CustomCommand::save(ini, CustomCommandList);
  ini.removeSectionsWithPrefix(CopyParamSec + "\\");
  if (CopyParamListDefaults)
    sn(CopyParamSec, "CopyParamList", -1);
  else
  {
    sn(CopyParamSec, "CopyParamList", CopyParamList.size());
    for (int i = 0; i < CopyParamList.size(); ++i)
    {
      const CopyParamPreset & p = CopyParamList[i];
      const QString sec = CopyParamSec + "\\" + QString::number(i);
      ini.setValue(sec, "Name", p.Name);
      p.Params.save(ini, sec);
      sb(sec, "HasRule", p.HasRule);
      if (p.HasRule)
      {
        ini.setValue(sec, "HostName", p.RuleHostName);
        ini.setValue(sec, "UserName", p.RuleUserName);
        ini.setValue(sec, "RemoteDirectory", p.RuleRemoteDirectory);
        ini.setValue(sec, "LocalDirectory", p.RuleLocalDirectory);
      }
    }
  }
  g_ResumeThreshold = resumeThresholdBytes();
  {
    const QString L = "Configuration\\Logging";
    sb(L, "Logging", Logging);
    ini.setValue(L, "LogFileName", LogFileName);
    sb(L, "LogFileAppend", LogFileAppend);
    sb(L, "LogSensitive", LogSensitive);
    sn(L, "LogMaxSize", LogMaxSize);
    sn(L, "LogMaxCount", LogMaxCount);
    sn(L, "LogProtocol", LogProtocol);
    sb(L, "LogActions", LogActions);
    ini.setValue(L, "ActionsLogFileName", ActionsLogFileName);
  }
  sb("Configuration\\Security", "UseMasterPassword", UseMasterPassword);
  ini.setValue("Configuration\\Security", "MasterPasswordVerifier", MasterPasswordVerifier);
  const bool ok = ini.save(iniPath());
  emit changed();
  return ok;
}

qint64 Configuration::resumeThresholdBytes() const
{
  return DefaultCopyParam.resumeThreshold();
}

CopyParam Configuration::currentCopyParam() const
{
  if (!CopyParamCurrent.isEmpty())
    for (const CopyParamPreset & p : CopyParamList)
      if (p.Name == CopyParamCurrent)
        return p.Params;
  return DefaultCopyParam;
}

QString Configuration::masterPassword(bool ask)
{
  if (FMasterPassword.isEmpty() && ask && MasterPasswordPrompt)
    FMasterPassword = MasterPasswordPrompt();
  return FMasterPassword;
}

bool Configuration::changeMasterPassword(const QString & newPassword, QStringList & errors)
{
  const QString oldPassword = FMasterPassword;
  // Najpierw zmiana w pamięci, potem przeszyfrowanie stron (SiteStore odczytuje stare hasło sam)
  QList<SessionData> sites = SiteStore::load();
  for (SessionData & s : sites)
  {
    QString error;
    if (!s.loadPasswords(oldPassword, error))
      errors << s.Name + ": " + error;
  }
  UseMasterPassword = !newPassword.isEmpty();
  MasterPasswordVerifier = UseMasterPassword ? QString::fromLatin1(Passwords::createVerifier(newPassword)) : QString();
  FMasterPassword = newPassword;
  for (SessionData & s : sites)
    s.storePasswords(s.hasPassword(), newPassword);
  const bool ok = SiteStore::save(sites);
  return save() && ok;
}

// TEditorPreferences::GetName: "Wewnętrzny edytor", "Aplikacja skojarzona" albo nazwa programu
QString EditorPreference::name() const
{
  if (Editor == Internal)
    return QCoreApplication::translate("Configuration", "&Internal editor").remove('&');
  if (Editor == Open)
    return QCoreApplication::translate("Configuration", "&Associated application").remove('&');
  const QStringList parts = QProcess::splitCommand(ExternalEditor);
  QString n = parts.isEmpty() ? ExternalEditor : QFileInfo(parts.first()).fileName();
  if (n.endsWith(".desktop"))
    n.chop(8);
  if (!n.isEmpty())
    n[0] = n[0].toUpper();
  return n;
}

// TWinConfiguration::FindEditor: pierwszy edytor z pasującą maską
const EditorPreference & Configuration::editorFor(const QString & fileName) const
{
  static const EditorPreference fallback;
  for (const EditorPreference & e : EditorList)
    if (FileMasks(e.FileMask).matches(fileName, false, QString(), 0, 0))
      return e;
  return fallback;
}

// BannerHash: SHA-256 tekstu banera (szesnastkowo)
static QString bannerHash(const QString & banner)
{
  return QString::fromLatin1(QCryptographicHash::hash(banner.toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool Configuration::showBanner(const QString & sessionKey, const QString & banner) const
{
  return Banners.value(sessionKey) != bannerHash(banner);
}

void Configuration::neverShowBanner(const QString & sessionKey, const QString & banner)
{
  Banners.insert(sessionKey, bannerHash(banner));
}

// SaveToHistory: na początek listy, bez powtórzeń, najwyżej max pozycji
void Configuration::addToHistory(const QString & name, const QString & value, int max)
{
  if (value.trimmed().isEmpty())
    return;
  QStringList & list = History[name];
  list.removeAll(value);
  list.prepend(value);
  while (list.size() > max)
    list.removeLast();
}

QString Configuration::systemTemporaryDirectory()
{
  return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
}

QString Configuration::expandedTemporaryDirectory() const
{
  QString dir = DDTemporaryDirectory.trimmed();
  if (dir.startsWith("~/"))
    dir = QDir::homePath() + dir.mid(1);
  return dir.isEmpty() ? systemTemporaryDirectory() : QDir::cleanPath(dir);
}

QString Configuration::uniqueTemporaryDir() const
{
  const QString base = expandedTemporaryDirectory();
  static const char chars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    QString name = "scp";
    for (int i = 0; i < 5; ++i)
      name += QLatin1Char(chars[QRandomGenerator::global()->bounded(36)]);
    const QString dir = base + "/" + name;
    if (!QFileInfo::exists(dir) && QDir().mkpath(dir))
      return dir;
  }
  return QString();
}

QString Configuration::temporaryDirectoryForRemoteFiles(const QString & remoteDir, const QString & sessionName, bool simple,
                                                        QString * root) const
{
  QString result;
  if (!TemporaryDirectoryDeterministic || simple)
  {
    result = uniqueTemporaryDir();
    if (root)
      *root = result;
  }
  else
  {
    result = expandedTemporaryDirectory();
    if (root)
      root->clear();
  }
  if (result.isEmpty())
    return result;
  auto valid = [](QString s) { return s.replace('/', '_').replace(QChar(0), '_'); };   // MakeValidFileName
  if (TemporaryDirectoryAppendSession && !simple)
    result += "/" + valid(sessionName);
  if (TemporaryDirectoryAppendPath && !simple)
  {
    for (const QString & part : remoteDir.split('/', Qt::SkipEmptyParts))
      if (part != "." && part != "..")
        result += "/" + part;
  }
  QDir().mkpath(result);
  return result;
}

QStringList Configuration::findTemporaryFolders() const
{
  QStringList out;
  const QDir base(expandedTemporaryDirectory());
  for (const QFileInfo & fi : base.entryInfoList({"scp*"}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden))
    out << fi.absoluteFilePath();
  return out;
}

void Configuration::reloadExtensions()
{
  ExtensionErrors.clear();
  ExtensionList = Extensions::loadAll(ExtensionsDeleted, &ExtensionErrors);
}

void Configuration::migrateFromLinuxScp()
{
  const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
  const QDir oldDir(base + "/LinuxSCP");
  const QString newPath = base + "/TuxSCP";
  if (QFileInfo::exists(newPath) || !oldDir.exists())
    return;
  std::function<void(const QString &, const QString &)> copy = [&copy](const QString & from, const QString & to) {
    QDir().mkpath(to);
    const QDir src(from);
    for (const QFileInfo & fi : src.entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot))
    {
      const QString target = to + "/" + fi.fileName();
      if (fi.isDir() && !fi.isSymLink())
        copy(fi.absoluteFilePath(), target);
      else if (QFile::copy(fi.absoluteFilePath(), target))
        QFile(target).setPermissions(QFile(fi.absoluteFilePath()).permissions());
    }
  };
  copy(oldDir.absolutePath(), newPath);
}
