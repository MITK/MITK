/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkVeil.h>

#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace
{
  const QColor VeilEdge(128, 128, 128, 204);
  const QColor VeilCentre(128, 128, 128, 51);
  constexpr double BandFraction = 0.3;  // of the area's shorter side

  QGradientStops VeilStops()
  {
    return { { 0.0, VeilCentre }, { 1.0, VeilEdge } };
  }
}

/* The strength follows the distance from an inner rectangle: flat inside, and rising to the edges' strength over a
 * band along the border, rounded in the corners. Nine tiles on whole pixels, filled without antialiasing, so that no
 * seam shows where two of them meet. */
void QmitkPaintVeil(QPainter& painter, const QRect& area)
{
  const int band = static_cast<int>(std::lround(BandFraction * std::min(area.width(), area.height())));
  const int x0 = area.left();
  const int x1 = x0 + band;
  const int x3 = area.left() + area.width();
  const int x2 = x3 - band;
  const int y0 = area.top();
  const int y1 = y0 + band;
  const int y3 = area.top() + area.height();
  const int y2 = y3 - band;

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, false);

  painter.fillRect(QRect(x1, y1, x2 - x1, y2 - y1), VeilCentre);

  const auto edge = [&painter](const QRect& tile, const QPointF& inside, const QPointF& border)
  {
    QLinearGradient gradient(inside, border);
    gradient.setStops(VeilStops());
    painter.fillRect(tile, gradient);
  };

  edge(QRect(x1, y0, x2 - x1, band), QPointF(0, y1), QPointF(0, y0));
  edge(QRect(x1, y2, x2 - x1, band), QPointF(0, y2), QPointF(0, y3));
  edge(QRect(x0, y1, band, y2 - y1), QPointF(x1, 0), QPointF(x0, 0));
  edge(QRect(x2, y1, band, y2 - y1), QPointF(x2, 0), QPointF(x3, 0));

  // Beyond the band, the corners keep the edges' strength.
  const auto corner = [&painter, band](const QRect& tile, const QPointF& centre)
  {
    QRadialGradient gradient(centre, band);
    gradient.setStops(VeilStops());
    painter.fillRect(tile, gradient);
  };

  corner(QRect(x0, y0, band, band), QPointF(x1, y1));
  corner(QRect(x2, y0, band, band), QPointF(x2, y1));
  corner(QRect(x0, y2, band, band), QPointF(x1, y2));
  corner(QRect(x2, y2, band, band), QPointF(x2, y2));

  painter.restore();
}
