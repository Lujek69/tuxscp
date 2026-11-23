// SPDX-License-Identifier: GPL-3.0-or-later
// Emulacja VCL Anchors (akLeft/akTop/akRight/akBottom) dla Qt.
// Pozycje i rozmiary bierzemy 1:1 z plików .dfm, a przy zmianie rozmiaru
// rodzica przesuwamy/rozciągamy kontrolki tak samo jak robi to VCL.
#pragma once

#include <QEvent>
#include <QObject>
#include <QRect>
#include <QAbstractButton>
#include <QPushButton>
#include <QWidget>
#include <algorithm>
#include <vector>

enum Anchor { akLeft = 1, akTop = 2, akRight = 4, akBottom = 8 };
constexpr int akDefault = akLeft | akTop;
// TAlign z VCL
enum Align { alNone = 0, alTop, alBottom, alLeft, alRight, alClient };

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
    // Tłumaczenia bywają dłuższe niż angielski oryginał: pola wyboru, przyciski opcji i etykiety
    // niezakotwiczone z prawej rosną do szerokości tekstu (nie zmniejszamy ich)
    if (!(anchors & akRight) && (qobject_cast<QAbstractButton *>(w) && !qobject_cast<QPushButton *>(w)))
      width = qMax(width, w->sizeHint().width());
    FItems.push_back({w, QRect(left, top, width, height), anchors, alNone});
    apply(FItems.back());
    return w;
  }

  // Kontrolka z Align (alTop/alBottom/alLeft/alRight/alClient) – zajmuje krawędź/resztę rodzica
  template<class T>
  T * placeAligned(T * w, int align, int left, int top, int width, int height)
  {
    w->setParent(FParent);
    FItems.push_back({w, QRect(left, top, width, height), akDefault, align});
    w->installEventFilter(this);   // pokazanie/ukrycie zmienia układ pozostałych
    relayout();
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

  void relayout()
  {
    for (auto & i : FItems)
      if (i.Al == alNone)
        apply(i);
    layoutAligned();
  }

protected:
  bool eventFilter(QObject * o, QEvent * e) override
  {
    if (o == FParent && e->type() == QEvent::Resize)
      relayout();
    else if (o != FParent && (e->type() == QEvent::ShowToParent || e->type() == QEvent::HideToParent))
      layoutAligned();
    return false;
  }

private:
  struct Item { QWidget * W; QRect R; int A; int Al; };

  // Jak TWinControl::AlignControls: najpierw alTop, alBottom, alLeft, alRight, na końcu alClient;
  // w obrębie jednego rodzaju – według pozycji projektowej. Ukryte kontrolki nie zajmują miejsca.
  void layoutAligned()
  {
    QRect r(0, 0, FParent->width(), FParent->height());
    for (int al : {alTop, alBottom, alLeft, alRight, alClient})
    {
      std::vector<Item *> list;
      for (auto & i : FItems)
        if (i.Al == al && !i.W->isHidden())
          list.push_back(&i);
      std::stable_sort(list.begin(), list.end(), [al](const Item * a, const Item * b) {
        switch (al)
        {
          case alTop: return a->R.top() < b->R.top();
          case alBottom: return a->R.bottom() > b->R.bottom();
          case alLeft: return a->R.left() < b->R.left();
          case alRight: return a->R.right() > b->R.right();
          default: return false;
        }
      });
      for (Item * i : list)
      {
        switch (al)
        {
          case alTop:
            i->W->setGeometry(r.left(), r.top(), r.width(), i->R.height());
            r.setTop(r.top() + i->R.height());
            break;
          case alBottom:
            i->W->setGeometry(r.left(), r.bottom() + 1 - i->R.height(), r.width(), i->R.height());
            r.setBottom(r.bottom() - i->R.height());
            break;
          case alLeft:
            i->W->setGeometry(r.left(), r.top(), i->R.width(), r.height());
            r.setLeft(r.left() + i->R.width());
            break;
          case alRight:
            i->W->setGeometry(r.right() + 1 - i->R.width(), r.top(), i->R.width(), r.height());
            r.setRight(r.right() - i->R.width());
            break;
          default:
            i->W->setGeometry(r);
        }
      }
    }
  }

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
