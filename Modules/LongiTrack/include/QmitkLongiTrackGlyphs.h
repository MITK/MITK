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
#include <QIcon>
#include <QRectF>

class QPainter;

/** \brief The glyphs of a lesion's state on a timepoint, as the lesion table and the decision plate show them. */
namespace QmitkLongiTrackGlyphs
{
  /** \brief Paints the glyph into the box: a circle for the point, dashed while it is undefined; inside, a check for
   *  Accepted, a slash for Absent, a bar for Not assessable. Nothing for EntryGlyph::None. */
  MITKLONGITRACK_EXPORT void Paint(QPainter* painter, const QRectF& box, mitk::LongiTrack::EntryGlyph glyph, const QColor& ink);

  /** \brief The glyph as a 16 px icon for buttons and menu entries, painted at 1x and 2x in the given colour, usually
   *  the widget's text colour. It has no disabled pixmap, so the style derives the disabled look. A null icon for
   *  EntryGlyph::None. */
  MITKLONGITRACK_EXPORT QIcon GetIcon(mitk::LongiTrack::EntryGlyph glyph, const QColor& ink);

  /** \brief Paints the glyph of a pair step's button into the box: Prompt a point with a plus, Propagate a point with
   *  an arrow, Segment a filled lesion outline. None is a circle, so none reads as a point's state. Nothing for Verify
   *  and Review, which are work on single lesions and have no button. */
  MITKLONGITRACK_EXPORT void PaintStep(QPainter* painter, const QRectF& box, mitk::LongiTrack::Phase step, const QColor& ink);

  /** \brief The step's glyph as an icon like GetIcon(); a null icon for Verify and Review. */
  MITKLONGITRACK_EXPORT QIcon GetStepIcon(mitk::LongiTrack::Phase step, const QColor& ink);

  /** \brief The state an action on the decision plate leads to: Accept, Accept mask, Absent and Not assessable their
   *  decisions, Re-propagate a point that waits for a decision. None for other actions. */
  MITKLONGITRACK_EXPORT mitk::LongiTrack::EntryGlyph GetResultGlyph(mitk::LongiTrack::LesionAction action);
}

#endif
