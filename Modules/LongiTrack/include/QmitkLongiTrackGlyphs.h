/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackGlyphs_h
#define QmitkLongiTrackGlyphs_h

#include <MitkLongiTrackExports.h>

#include <mitkLongiTrackPairOverview.h>

#include <QColor>
#include <QRectF>

class QPainter;

/** \brief The glyphs of a lesion's state on a timepoint, as the lesion table and the decision plate show them. */
namespace QmitkLongiTrackGlyphs
{
  /** \brief Paints the glyph into the box: a circle for the point, dashed while it is undefined; inside, a check for
   *  Accepted, a slash for Absent, a bar for Not assessable. Nothing for EntryGlyph::None. */
  MITKLONGITRACK_EXPORT void Paint(QPainter* painter, const QRectF& box, mitk::LongiTrack::EntryGlyph glyph, const QColor& ink);

  /** \brief The state an action on the decision plate leads to: Accept, Absent and Not assessable their decisions,
   *  Re-propagate a point that waits for a decision. None for other actions. */
  MITKLONGITRACK_EXPORT mitk::LongiTrack::EntryGlyph GetResultGlyph(mitk::LongiTrack::LesionAction action);
}

#endif
