/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackCellNotice.h>

#include "QmitkLongiTrackPlateStyle.h"

#include <QmitkIconTheme.h>
#include <QmitkRenderWindow.h>

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace
{
  using QmitkLongiTrackPlateStyle::InsetLeft;
  using QmitkLongiTrackPlateStyle::InsetRight;
  using QmitkLongiTrackPlateStyle::InsetTop;
  using QmitkLongiTrackPlateStyle::Padding;

  // The same in both themes: the veil marks the window, whatever the image
  // and the palette under it. Strong at the edges, so it stands out in a
  // grid of windows; light in the centre, where the anatomy stays readable.
  const QColor VeilEdge(128, 128, 128, 204);
  const QColor VeilCentre(128, 128, 128, 51);

  // In the colours of QmitkInfoCard's info message: the notice informs. The
  // decision plate's highlighted border marks what takes clicks, and the
  // notice lets every click through.
  QColor InfoSurface(const QPalette& palette)
  {
    auto surface = QmitkIconTheme::IsDarkTheme() ? QColor("#3f3f46") : palette.color(QPalette::Base);
    surface.setAlpha(QmitkLongiTrackPlateStyle::RestingAlpha);
    return surface;
  }

  QColor InfoBorder(const QPalette& palette)
  {
    return QmitkIconTheme::IsDarkTheme() ? QColor("#54545a") : palette.color(QPalette::Mid);
  }

  QGradientStops VeilStops()
  {
    return { { 0.0, VeilCentre }, { 1.0, VeilEdge } };
  }

  /** The veil follows the distance from an inner rectangle: flat inside, and fading to the edges' strength over a
   *  band along the window's border, 30 % of its shorter side wide, rounded in the corners. Nine tiles on whole
   *  pixels, filled without antialiasing, so that no seam shows where two of them meet. */
  void PaintVeil(QPainter& painter, const QRect& window)
  {
    const int band = static_cast<int>(std::lround(0.3 * std::min(window.width(), window.height())));
    const int x0 = window.left();
    const int x1 = x0 + band;
    const int x3 = window.left() + window.width();
    const int x2 = x3 - band;
    const int y0 = window.top();
    const int y1 = y0 + band;
    const int y3 = window.top() + window.height();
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
}

QmitkLongiTrackCellNotice::QmitkLongiTrackCellNotice(QmitkRenderWindow* renderWindow)
  : QWidget(renderWindow),
    m_RenderWindow(renderWindow)
{
  this->setAttribute(Qt::WA_TranslucentBackground);
  this->setAttribute(Qt::WA_TransparentForMouseEvents);
  this->setFocusPolicy(Qt::NoFocus);
  this->hide();

  renderWindow->installEventFilter(this);
}

void QmitkLongiTrackCellNotice::SetNotice(const QString& text, const QColor& color)
{
  if (text == m_Text && color == m_Color)
    return;

  m_Text = text;
  m_Color = color;
  this->UpdateGeometry();
}

void QmitkLongiTrackCellNotice::SetVeiled(bool veiled)
{
  if (veiled == m_Veiled)
    return;

  m_Veiled = veiled;
  this->UpdateGeometry();
}

bool QmitkLongiTrackCellNotice::IsVeiled() const
{
  return m_Veiled;
}

QRect QmitkLongiTrackCellNotice::GetNoticeRect() const
{
  if (m_Text.isEmpty())
    return {};

  const auto metrics = this->fontMetrics();
  const auto lines = this->Lines();

  int widest = 0;
  for (const auto& line : lines)
    widest = std::max(widest, metrics.horizontalAdvance(line));

  const int width = std::min(m_RenderWindow->width() - InsetLeft - InsetRight,
    Padding + QmitkLongiTrackPlateStyle::TextIndent(metrics) + widest + Padding);
  const int height = Padding + static_cast<int>(lines.size()) * metrics.height() + Padding;

  return QRect(InsetLeft, InsetTop, std::max(0, width), height);
}

bool QmitkLongiTrackCellNotice::eventFilter(QObject* watched, QEvent* event)
{
  if (watched == m_RenderWindow && QEvent::Resize == event->type())
    this->UpdateGeometry();

  return QWidget::eventFilter(watched, event);
}

void QmitkLongiTrackCellNotice::changeEvent(QEvent* event)
{
  // The Workbench's style sheet sets the font, also anew on a theme or font change.
  if (QEvent::FontChange == event->type() || QEvent::StyleChange == event->type())
    this->UpdateGeometry();

  QWidget::changeEvent(event);
}

void QmitkLongiTrackCellNotice::paintEvent(QPaintEvent*)
{
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  if (m_Veiled && !this->rect().isEmpty())
    PaintVeil(painter, this->rect());

  if (m_Text.isEmpty())
    return;

  const auto box = this->GetNoticeRect().translated(-this->pos());
  const auto& palette = this->palette();
  QmitkLongiTrackPlateStyle::PaintBox(painter, box, InfoSurface(palette), InfoBorder(palette));
  painter.setPen(palette.color(QPalette::WindowText));

  const auto metrics = this->fontMetrics();
  const int indent = QmitkLongiTrackPlateStyle::TextIndent(metrics);
  const auto lines = this->Lines();
  QRect line(box.left() + Padding, box.top() + Padding, box.width() - 2 * Padding, metrics.height());

  for (qsizetype index = 0; index < lines.size(); ++index)
  {
    // Only a single word wider than the window's room is cut.
    const auto text = metrics.elidedText(lines[index], Qt::ElideRight, line.width() - indent);

    if (0 == index)
      QmitkLongiTrackPlateStyle::PaintSwatchAndText(painter, line, m_Color, text, metrics);
    else
      painter.drawText(line.adjusted(indent, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text);

    line.translate(0, metrics.height());
  }
}

QStringList QmitkLongiTrackCellNotice::Lines() const
{
  return QmitkLongiTrackPlateStyle::WrapLines(m_Text, this->fontMetrics(), this->TextWidth());
}

int QmitkLongiTrackCellNotice::TextWidth() const
{
  const int room = m_RenderWindow->width() - InsetLeft - InsetRight - 2 * Padding - QmitkLongiTrackPlateStyle::TextIndent(this->fontMetrics());
  return std::max(1, room);
}

void QmitkLongiTrackCellNotice::UpdateGeometry()
{
  // Measured in the font the widget is painted with: a style sheet sets it
  // only on polishing, which a new widget gets only once it is shown.
  this->ensurePolished();

  const bool shown = m_Veiled || !m_Text.isEmpty();

  // Without the veil, only the notice's box: no full-window translucent child where none is needed.
  if (shown)
  {
    const auto geometry = m_Veiled ? m_RenderWindow->rect() : this->GetNoticeRect();
    if (geometry != this->geometry())
      this->setGeometry(geometry);
  }

  if (shown == this->isHidden())
    this->setVisible(shown);

  this->update();
}
