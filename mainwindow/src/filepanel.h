// SPDX-License-Identifier: GPL-3.0-or-later
// Panel plików (LocalPanel / RemotePanel z ScpCommander.dfm):
// dok z paskami narzędzi, TPathLabel, lista plików, pasek stanu panelu.
#pragma once

#include "dirmodel.h"

#include <QMainWindow>
#include <QStringList>

class QComboBox;
class QLabel;
class QToolBar;
class QTreeView;
class UiDef;

class PathLabel : public QWidget
{
  Q_OBJECT
public:
  explicit PathLabel(QWidget * parent = nullptr);
  void setPath(const QString & path) { FPath = path; update(); }
  void setActive(bool active) { FActive = active; update(); }
  QSize sizeHint() const override { return {100, 21}; }
signals:
  void clicked();
protected:
  void paintEvent(QPaintEvent *) override;
  void mousePressEvent(QMouseEvent *) override { emit clicked(); }
private:
  QString FPath;
  bool FActive = false;
};

class FilePanel : public QMainWindow
{
  Q_OBJECT
public:
  enum Side { Local, Remote };

  FilePanel(Side side, UiDef * ui, const QString & startPath, QWidget * parent = nullptr);

  Side side() const { return FSide; }
  void setActive(bool active);
  bool isActive() const { return FActive; }
  QTreeView * view() const { return FView; }
  DirModel * model() const { return FModel; }
  void navigate(const QString & path, bool addToHistory = true);

signals:
  void activated(FilePanel * panel);

protected:
  bool eventFilter(QObject * o, QEvent * e) override;
  void resizeEvent(QResizeEvent * e) override;

private:
  QWidget * makeCombo(const QJsonObject & item, QWidget * parent);
  void connectActions();
  void openCurrent();
  void updateStatus();
  void applyColumnWidths();
  QString prefix() const { return FSide == Local ? "Local" : "Remote"; }

  Side FSide;
  UiDef * FUi;
  bool FActive = false;
  DirModel * FModel;
  QTreeView * FView;
  PathLabel * FPathLabel;
  QComboBox * FPathCombo = nullptr;
  QToolBar * FStretchBar = nullptr;
  QList<QToolBar *> FFirstRow;
  QLabel * FStatusSelection;
  QLabel * FStatusHidden;
  QLabel * FStatusFilter;
  QStringList FBack, FForward;
};
