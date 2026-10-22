/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackGlyphs.h>

#include <QPainter>

void QmitkLongiTrackGlyphs::Paint(QPainter* painter, const QRectF& box, mitk::LongiTrack::EntryGlyph glyph, const QColor& ink)
{
  using mitk::LongiTrack::EntryGlyph;

  if (EntryGlyph::None == glyph)
    return;

  // Drawn in a box of 16 units.
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  painter->translate(box.topLeft());
  painter->scale(box.width() / 16.0, box.height() / 16.0);
  painter->setBrush(Qt::NoBrush);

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

mitk::LongiTrack::EntryGlyph QmitkLongiTrackGlyphs::GetResultGlyph(mitk::LongiTrack::LesionAction action)
{
  using mitk::LongiTrack::EntryGlyph;
  using mitk::LongiTrack::LesionAction;

  switch (action)
  {
    case LesionAction::Accept:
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
