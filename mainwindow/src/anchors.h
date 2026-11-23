// SPDX-License-Identifier: GPL-3.0-or-later
// Emulacja VCL Anchors (akLeft/akTop/akRight/akBottom) dla Qt.
// Pozycje i rozmiary bierzemy 1:1 z plików .dfm, a przy zmianie rozmiaru
// rodzica przesuwamy/rozciągamy kontrolki tak samo jak robi to VCL.
#pragma once

#include <QEvent>
#include <QObject>
#include <QRect>
#include <QWidget>
#include <vector>

enum Anchor { akLeft = 1, akTop = 2, akRight = 4, akBottom = 8 };
constexpr int akDefault = akLeft | akTop;

class AnchorHost : public QObject
{
public:
  // designSize = rozmiar rodzica w .dfm (Width/Height lub ClientWidth/ClientHeight)
  AnchorHost(QWidget * parent, QSize designSize)
    : QObject(parent), FParent(parent), FDesign(designSize)
  {
    parent->installEventFilter(this);
  }

  template<class T>
  T * place(T * w, int left, int top, int width, int height, int anchors = akDefault)
  {
    w->setParent(FParent);
    FItems.push_back({w, QRect(left, top, width, height), anchors});
    apply(FItems.back());
    return w;
  }

  // Zmiana "projektowej" geometrii w trakcie działania (np. BasicGroup->Height = ...)
  void setDesignRect(QWidget * w, QRect r)
  {
    for (auto & i : FItems)
      if (i.W == w) { i.R = r; apply(i); }
  }
  QRect designRect(QWidget * w) const
  {
    for (auto & i : FItems)
      if (i.W == w) return i.R;
    return {};
  }
  void setDesignSize(QSize s) { FDesign = s; relayout(); }
  QSize designSize() const { return FDesign; }

  void relayout() { for (auto & i : FItems) apply(i); }

protected:
  bool eventFilter(QObject * o, QEvent * e) override
  {
    if (o == FParent && e->type() == QEvent::Resize)
      relayout();
    return false;
  }

private:
  struct Item { QWidget * W; QRect R; int A; };

  static void axis(int pos, int size, int delta, bool a1, bool a2, int & outPos, int & outSize)
  {
    outPos = pos; outSize = size;
    if (a1 && a2) outSize = size + delta;     // rozciągnij
    else if (a2) outPos = pos + delta;        // przyklej do prawej/dołu
    else if (!a1) outPos = pos + delta / 2;   // brak kotwic: wyśrodkuj
  }

  void apply(const Item & i)
  {
    const int dx = FParent->width() - FDesign.width();
    const int dy = FParent->height() - FDesign.height();
    int x, w, y, h;
    axis(i.R.x(), i.R.width(), dx, i.A & akLeft, i.A & akRight, x, w);
    axis(i.R.y(), i.R.height(), dy, i.A & akTop, i.A & akBottom, y, h);
    i.W->setGeometry(x, y, qMax(0, w), qMax(0, h));
  }

  QWidget * FParent;
  QSize FDesign;
  std::vector<Item> FItems;
};
