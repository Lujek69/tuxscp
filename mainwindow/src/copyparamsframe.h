// SPDX-License-Identifier: GPL-3.0-or-later
// Ramka ustawień transferu (TCopyParamsFrame, CopyParams.dfm) i okna z nią: własne ustawienia
// transferu (TCopyParamCustomDialog) oraz preset (TCopyParamPresetDialog).
#pragma once

#include "copyparam.h"

#include <QDialog>
#include <QWidget>

class CopyParamsFrame : public QWidget
{
  Q_OBJECT
public:
  // Ramka budowana w podanym widżecie (miejscu "inline CopyParamsFrame" z .dfm)
  explicit CopyParamsFrame(QWidget * host);
  void setParams(const CopyParam & p);
  CopyParam params() const;
  void setAttrs(int attrs) { FAttrs = attrs; updateControls(); }
  bool validate();   // maski i limit prędkości – komunikat i false przy błędzie

private:
  template<class T> T * c(const char * name) const;
  void updateControls();
  void dropDownRights();
  static QString rightsText(quint32 mode, bool addX);
  static bool parseRightsText(const QString & text, quint32 & mode, bool & addX);

  QWidget * FHost;
  CopyParam FParams;
  int FAttrs = 0;
};

// Atrybuty dla kierunku i protokołu (TTerminal::UsableCopyParamAttrs)
int copyParamAttrs(bool upload, int protocol);

class CopyParamCustomDialog : public QDialog
{
  Q_OBJECT
public:
  CopyParamCustomDialog(QWidget * parent, const CopyParam & params, int attrs);
  CopyParam params() const { return FParams; }

private:
  CopyParamsFrame * FFrame;
  CopyParam FParams;
};

class CopyParamPresetDialog : public QDialog
{
  Q_OBJECT
public:
  enum Mode { Add, Edit, Duplicate };
  // index: pozycja na liście (Add: wstaw za nią; -1 = na koniec)
  CopyParamPresetDialog(QWidget * parent, QList<CopyParamPreset> & list, int index, Mode mode,
                        const CopyParam & defaults);
  int resultIndex() const { return FIndex; }

private:
  bool save();

  QList<CopyParamPreset> & FList;
  int FIndex;
  Mode FMode;
  CopyParamsFrame * FFrame;
  CopyParamPreset FPreset;
};
