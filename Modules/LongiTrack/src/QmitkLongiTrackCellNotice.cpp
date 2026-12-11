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
#include <QmitkVeil.h>

#include <QEvent>
#include <QPainter>

#include <algorithm>

namespace
{
  using QmitkLongiTrackPlateStyle::InsetLeft;
  using QmitkLongiTrackPlateStyle::InsetRight;
  using QmitkLongiTrackPlateStyle::InsetTop;
  using QmitkLongiTrackPlateStyle::Padding;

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
    Padding + this->TextIndent(metrics) + widest + Padding);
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
    QmitkPaintVeil(painter, this->rect());

  if (m_Text.isEmpty())
    return;

  const auto box = this->GetNoticeRect().translated(-this->pos());
  const auto& palette = this->palette();
  QmitkLongiTrackPlateStyle::PaintBox(painter, box, InfoSurface(palette), InfoBorder(palette));
  painter.setPen(palette.color(QPalette::WindowText));

  const auto metrics = this->fontMetrics();
  const int indent = this->TextIndent(metrics);
  const auto lines = this->Lines();
  QRect line(box.left() + Padding, box.top() + Padding, box.width() - 2 * Padding, metrics.height());

  for (qsizetype index = 0; index < lines.size(); ++index)
  {
    // Only a single word wider than the window's room is cut.
    const auto text = metrics.elidedText(lines[index], Qt::ElideRight, line.width() - indent);

    if (0 == index && m_Color.isValid())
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
  const int room = m_RenderWindow->width() - InsetLeft - InsetRight - 2 * Padding - this->TextIndent(this->fontMetrics());
  return std::max(1, room);
}

int QmitkLongiTrackCellNotice::TextIndent(const QFontMetrics& metrics) const
{
  return m_Color.isValid() ? QmitkLongiTrackPlateStyle::TextIndent(metrics) : 0;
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
