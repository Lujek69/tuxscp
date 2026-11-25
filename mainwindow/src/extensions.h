// SPDX-License-Identifier: GPL-3.0-or-later
// Rozszerzenia WinSCP (TCustomCommandType::LoadExtension, ParseOption, GetCommandWithExpandedOptions):
// pliki "*.WinSCPextension.*" z dyrektywami w komentarzach na początku pliku:
//   @name, @command (z %EXTENSION_PATH%, %WINSCP_PATH% i %IdOpcji%), @side Local|Remote, @flag …,
//   @shortcut, @description, @homepage, @require, @option Id [-run|-config|-site] Rodzaj "Podpis" domyślna parametry…
// Katalogi: <program>/../share/linuxscp/extensions ("commonext") i ~/.config/LinuxSCP/Extensions ("userext").
// Wartości opcji: [Configuration\Interface\CustomCommandOptions] "id\opcja=wartość".
#pragma once

#include "customcommand.h"

#include <QHash>
#include <QList>
#include <QStringList>

struct ExtensionOption
{
  enum Kind { Unknown, Label, Link, Separator, Group, TextBox, File, DropDownList, ComboBox, CheckBox };
  enum Flag { Run = 0x01, Config = 0x02, Site = 0x04 };
  QString Id;            // "-" = element bez wartości (etykieta, grupa…)
  int Flags = 0;
  Kind OptionKind = Unknown;
  QString Caption, Default;
  QStringList Params;    // lista: "wartość=podpis"; pole wyboru: [wartość zaznaczona, wartość odznaczona]
  QString FileCaption, FileFilter, FileInitial, FileExt;
  bool isControl() const { return Id != QLatin1String("-"); }
};

struct Extension
{
  CustomCommandType Command;   // Name, Command (już z %EXTENSION_PATH%), Params, ShortCut
  QString Id;                  // "userext\Nazwa" / "commonext\Nazwa"
  QString FileName;
  QString Description, HomePage;
  QList<ExtensionOption> Options;
  bool hasOptions(int flag) const;
  QString optionKey(const ExtensionOption & o, const QString & site) const;   // GetOptionKey
};

namespace Extensions
{
  // Nazwa bazowa: "Nazwa.WinSCPextension.sh" -> "Nazwa"; pusta = to nie plik rozszerzenia
  QString baseName(const QString & fileName);
  bool parse(const QStringList & lines, const QString & path, Extension & out, QString & error);
  bool loadFile(const QString & path, Extension & out, QString & error);
  QStringList directories();          // commonext, userext (kolejność wczytywania)
  QString userDirectory();
  // Rozszerzenia z katalogów (bez usuniętych); błędne – opis w errors
  QList<Extension> loadAll(const QStringList & deleted, QStringList * errors = nullptr);
  // GetCommandWithExpandedOptions: %IdOpcji% -> zapisana wartość albo domyślna (escapowane "!")
  QString expandOptions(const Extension & e, const QHash<QString, QString> & values, const QString & site);
}
