/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackPlateStyle.h"

#include <QFontMetrics>
#include <QPainter>

namespace
{
  int SwatchSize(const QFontMetrics& metrics)
  {
    return metrics.height() - 4;
  }
}

int QmitkLongiTrackPlateStyle::TextIndent(const QFontMetrics& metrics)
{
  return SwatchSize(metrics) - 1 + Padding;
}

void QmitkLongiTrackPlateStyle::PaintSwatchAndText(QPainter& painter, const QRect& line, const QColor& swatch, const QString& text,
  const QFontMetrics& metrics)
{
  const int size = SwatchSize(metrics);
  const QRect swatchRect(line.left(), line.top() + (line.height() - size) / 2, size, size);
  painter.fillRect(swatchRect, swatch);
  painter.drawText(QRect(line.left() + TextIndent(metrics), line.top(), line.width(), line.height()), Qt::AlignLeft | Qt::AlignVCenter, text);
}

void QmitkLongiTrackPlateStyle::PaintBox(QPainter& painter, const QRect& rect, const QColor& surface, const QColor& border)
{
  painter.setPen(QPen(border, 1.0));
  painter.setBrush(surface);
  painter.drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), Radius, Radius);
}

QStringList QmitkLongiTrackPlateStyle::WrapLines(const QString& text, const QFontMetrics& metrics, int width)
{
  QStringList lines;

  for (const auto& paragraph : text.split('\n'))
  {
    QString line;
    for (const auto& word : paragraph.split(' ', Qt::SkipEmptyParts))
    {
      const auto longer = line.isEmpty() ? word : line + ' ' + word;
      if (!line.isEmpty() && metrics.horizontalAdvance(longer) > width)
      {
        lines << line;
        line = word;
      }
      else
      {
        line = longer;
      }
    }

    lines << line;
  }

  return lines;
}
