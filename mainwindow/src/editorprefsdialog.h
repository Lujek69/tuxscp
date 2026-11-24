// SPDX-License-Identifier: GPL-3.0-or-later
// Okno "Dodaj edytor" / "Edytuj edytor" (TEditorPreferencesDialog, EditorPreferences.dfm).
#pragma once

#include "config.h"

class QWidget;

namespace EditorPrefsDialog
{
  enum Mode { Add, Edit };
  bool edit(QWidget * parent, EditorPreference & editor, Mode mode);
}
