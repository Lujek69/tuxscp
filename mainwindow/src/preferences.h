// SPDX-License-Identifier: GPL-3.0-or-later
// Okno Preferences (TPreferencesDialog) budowane z Preferences.dfm.
#pragma once

#include "copyparam.h"
#include "config.h"
#include "customcommand.h"

#include <QDialog>
#include <QSet>

class QTreeWidget;
class QTreeWidgetItem;

class PreferencesDialog : public QDialog
{
  Q_OBJECT
public:
  explicit PreferencesDialog(QWidget * parent = nullptr, const QString & startSheet = QString());
  void accept() override;

private:
  void buildNavigation();
  void loadConfiguration();
  void saveConfiguration();
  void disableUnsupported();
  void updateControls();
  void updateEditorFontLabel();

  template<class T> T * c(const char * name) const;

  QSet<QString> FSupported;   // nazwy kontrolek, które naprawdę coś zmieniają
  QString FEditorFont;
  int FEditorFontSize = 10;
  // Strona Transfer: kopia robocza ustawień domyślnych i presetów (zapis po OK)
  CopyParam FCopyParams;
  QList<CopyParamPreset> FCopyParamList;
  bool FCopyParamListDefaults = true;
  void updateCopyParamList(int select);
  void addEditCopyParam(int mode);   // CopyParamPresetDialog::Mode albo -1 = edycja domyślnych
  // Strona Polecenia (polecenia własne)
  QList<CustomCommandType> FCustomCommands;
  bool FCustomCommandsDefaults = true;
  void updateCustomCommandsView(int select);
  QList<EditorPreference> FEditorList;
  int FEditorFontColor = 0, FEditorBackgroundColor = 0;
  QString FPanelFont;
  int FPanelFontSize = 10;
  void updatePanelFontLabel();
  void updateEditorList(int select);
  void addEditEditor(bool add);
  void addEditCommand(bool add);
  void addExtension();
  bool FRestartRequired = false;   // zmiana pliku INI: ponowne uruchomienie
public:
  bool restartRequired() const { return FRestartRequired; }
private:
  void removeExtension(int index);
  // Strona Kolory plików
  QList<FileColor> FFileColors;
  void updateFileColorsView(int select);
  void addEditFileColor(bool add);
};
