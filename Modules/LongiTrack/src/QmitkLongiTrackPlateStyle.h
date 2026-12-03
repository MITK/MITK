/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackPlateStyle_h
#define QmitkLongiTrackPlateStyle_h

#include <QColor>
#include <QRect>
#include <QStringList>

class QFontMetrics;
class QPainter;

/** \brief What the decision plate and the cell notice share, so that a notice stands where a docked plate stands and
 *  is laid out like it. */
namespace QmitkLongiTrackPlateStyle
{
  // The cell's viewport furniture sits along the window's edges: the
  // auto-hidden toolbar at the top, the readouts and the navigator at the
  // bottom, the colorbar with its tick scale on the right. Its input regions
  // forward presses to the render window itself, past anything over it, so
  // the plates keep out of them.
  constexpr int InsetTop = 32;
  constexpr int InsetRight = 52;
  constexpr int InsetLeft = 8;

  constexpr int Padding = 6;
  constexpr int Radius = 5;
  constexpr int RestingAlpha = 185;

  /** \brief Where the text of a line with a swatch starts, from the line's left. */
  int TextIndent(const QFontMetrics& metrics);

  /** \brief A swatch of the colour at the line's left, centred vertically, and the text after it. */
  void PaintSwatchAndText(QPainter& painter, const QRect& line, const QColor& swatch, const QString& text, const QFontMetrics& metrics);

  /** \brief The box: filled with the surface colour, a 1 px border, rounded corners. */
  void PaintBox(QPainter& painter, const QRect& rect, const QColor& surface, const QColor& border);

  /** \brief The text's lines, one or more per line of the text, wrapped at the width between words; a single word
   *  wider than that keeps a line of its own. */
  QStringList WrapLines(const QString& text, const QFontMetrics& metrics, int width);
}

#endif
