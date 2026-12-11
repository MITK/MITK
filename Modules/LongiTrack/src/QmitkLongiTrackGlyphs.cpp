/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackGlyphs.h>

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace
{
  constexpr int IconSize = 16;

  /** Saves the painter and maps the box to the 16 units every glyph is drawn in. */
  void BeginGlyph(QPainter* painter, const QRectF& box)
  {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->translate(box.topLeft());
    painter->scale(box.width() / 16.0, box.height() / 16.0);
    painter->setBrush(Qt::NoBrush);
  }

  template <class TPaint>
  QIcon MakeIcon(TPaint paint)
  {
    QIcon icon;

    for (const int scale : { 1, 2 })
    {
      QPixmap pixmap(IconSize * scale, IconSize * scale);
      pixmap.setDevicePixelRatio(scale);
      pixmap.fill(Qt::transparent);

      QPainter painter(&pixmap);
      paint(&painter, QRectF(0.0, 0.0, IconSize, IconSize));
      painter.end();

      icon.addPixmap(pixmap);
    }

    return icon;
  }

  void PaintDot(QPainter* painter, const QPointF& center, double radius, const QColor& ink)
  {
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink);
    painter->drawEllipse(center, radius, radius);
    painter->setBrush(Qt::NoBrush);
  }

  /** A lesion's outline, dented on one side so that it never reads as the circle of a point. */
  QPainterPath LesionOutline()
  {
    QPainterPath path(QPointF(6.6, 2.3));
    path.cubicTo(QPointF(8.4, 1.9), QPointF(9.2, 3.8), QPointF(9.9, 5.0));
    path.cubicTo(QPointF(11.0, 6.6), QPointF(14.2, 5.6), QPointF(14.0, 8.8));
    path.cubicTo(QPointF(13.8, 12.3), QPointF(10.6, 14.2), QPointF(7.4, 13.8));
    path.cubicTo(QPointF(3.8, 13.4), QPointF(1.8, 10.6), QPointF(2.1, 7.4));
    path.cubicTo(QPointF(2.4, 4.4), QPointF(4.4, 2.7), QPointF(6.6, 2.3));
    path.closeSubpath();
    return path;
  }
}

void QmitkLongiTrackGlyphs::Paint(QPainter* painter, const QRectF& box, mitk::LongiTrack::EntryGlyph glyph, const QColor& ink)
{
  using mitk::LongiTrack::EntryGlyph;

  if (EntryGlyph::None == glyph)
    return;

  BeginGlyph(painter, box);

  QPen pen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  if (EntryGlyph::Undefined == glyph)
    pen.setDashPattern({ 2.3 / 1.5, 2.0 / 1.5 });
  painter->setPen(pen);
  painter->drawEllipse(QPointF(8.0, 8.0), 5.8, 5.8);

  pen.setStyle(Qt::SolidLine);
  pen.setWidthF(1.7);
  painter->setPen(pen);

  switch (glyph)
  {
    case EntryGlyph::Accepted:
    {
      const QPointF check[] = { { 5.4, 8.2 }, { 7.3, 10.1 }, { 10.8, 6.2 } };
      painter->drawPolyline(check, 3);
      break;
    }
    case EntryGlyph::Absent:
      painter->drawLine(QPointF(4.0, 12.0), QPointF(12.0, 4.0));
      break;
    case EntryGlyph::NotAssessable:
      painter->drawLine(QPointF(4.9, 8.0), QPointF(11.1, 8.0));
      break;
    default:
      break;
  }

  painter->restore();
}

QIcon QmitkLongiTrackGlyphs::GetIcon(mitk::LongiTrack::EntryGlyph glyph, const QColor& ink)
{
  if (mitk::LongiTrack::EntryGlyph::None == glyph)
    return {};

  return MakeIcon([glyph, &ink](QPainter* painter, const QRectF& box) { Paint(painter, box, glyph, ink); });
}

void QmitkLongiTrackGlyphs::PaintStep(QPainter* painter, const QRectF& box, mitk::LongiTrack::Phase step, const QColor& ink)
{
  using mitk::LongiTrack::Phase;

  if (Phase::Prompt != step && Phase::Propagate != step && Phase::Segment != step)
    return;

  BeginGlyph(painter, box);
  const QPen pen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

  switch (step)
  {
    case Phase::Prompt:
      PaintDot(painter, QPointF(6.0, 10.0), 2.4, ink);
      painter->setPen(pen);
      painter->drawLine(QPointF(11.8, 1.8), QPointF(11.8, 7.4));
      painter->drawLine(QPointF(9.0, 4.6), QPointF(14.6, 4.6));
      break;

    case Phase::Propagate:
    {
      PaintDot(painter, QPointF(3.2, 8.0), 2.2, ink);
      painter->setPen(pen);
      painter->drawLine(QPointF(6.6, 8.0), QPointF(14.0, 8.0));
      const QPointF head[] = { { 10.8, 4.8 }, { 14.0, 8.0 }, { 10.8, 11.2 } };
      painter->drawPolyline(head, 3);
      break;
    }

    default:
    {
      auto fill = ink;
      fill.setAlphaF(0.4 * ink.alphaF());
      painter->setPen(pen);
      painter->setBrush(fill);
      painter->drawPath(LesionOutline());
      break;
    }
  }

  painter->restore();
}

QIcon QmitkLongiTrackGlyphs::GetStepIcon(mitk::LongiTrack::Phase step, const QColor& ink)
{
  using mitk::LongiTrack::Phase;

  if (Phase::Prompt != step && Phase::Propagate != step && Phase::Segment != step)
    return {};

  return MakeIcon([step, &ink](QPainter* painter, const QRectF& box) { PaintStep(painter, box, step, ink); });
}

mitk::LongiTrack::EntryGlyph QmitkLongiTrackGlyphs::GetResultGlyph(mitk::LongiTrack::LesionAction action)
{
  using mitk::LongiTrack::EntryGlyph;
  using mitk::LongiTrack::LesionAction;

  switch (action)
  {
    case LesionAction::Accept:
    case LesionAction::AcceptMask:
      return EntryGlyph::Accepted;
    case LesionAction::Absent:
      return EntryGlyph::Absent;
    case LesionAction::NotAssessable:
      return EntryGlyph::NotAssessable;
    case LesionAction::Repropagate:
      return EntryGlyph::Open;
    default:
      return EntryGlyph::None;
  }
}
