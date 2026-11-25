/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackDecisionPlate.h>

#include <QmitkLongiTrackGlyphs.h>
#include <mitkLongiTrackDisplay.h>

#include <QmitkRenderWindow.h>

#include <mitkBaseRenderer.h>

#include <vtkCallbackCommand.h>
#include <vtkRenderWindow.h>

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QTimer>
#include <QToolTip>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

namespace
{
  // The cell's viewport furniture sits along the window's edges: the
  // auto-hidden toolbar at the top, the readouts and the navigator at the
  // bottom, the colorbar with its tick scale on the right. Its input regions
  // forward presses to the render window itself, past the plate, so the
  // plate keeps out of them.
  constexpr int InsetTop = 32;
  constexpr int InsetBottom = 64;
  constexpr int InsetBottomExpandedNavigator = 132;
  constexpr int InsetRight = 52;
  constexpr int InsetLeft = 8;

  constexpr int ChipGap = 4;

  constexpr int Padding = 6;
  constexpr int RowPadding = 4;
  constexpr int Radius = 5;
  constexpr int RestingAlpha = 185;
  constexpr int HoveredAlpha = 235;
  constexpr int KeyFadeMs = 150;
}

QmitkLongiTrackDecisionPlate::QmitkLongiTrackDecisionPlate(QmitkRenderWindow* renderWindow)
  : QWidget(renderWindow),
    m_RenderWindow(renderWindow)
{
  this->setAttribute(Qt::WA_TranslucentBackground);
  this->setFocusPolicy(Qt::NoFocus);
  this->setMouseTracking(true);
  this->setCursor(Qt::ArrowCursor);
  this->hide();

  // A reference of our own: the observer must be removable in the
  // destructor whatever the order in which the window's children go.
  m_VtkRenderWindow = renderWindow->GetVtkRenderWindow();

  auto callback = vtkSmartPointer<vtkCallbackCommand>::New();
  callback->SetClientData(this);
  callback->SetCallback(&QmitkLongiTrackDecisionPlate::OnRenderEnd);
  m_ObserverTag = m_VtkRenderWindow->AddObserver(vtkCommand::EndEvent, callback);

  renderWindow->installEventFilter(this);
}

QmitkLongiTrackDecisionPlate::~QmitkLongiTrackDecisionPlate()
{
  m_VtkRenderWindow->RemoveObserver(m_ObserverTag);
}

void QmitkLongiTrackDecisionPlate::SetDecision(const QString& lesion, const QColor& color, const QString& title,
  const std::vector<Option>& options, const QString& note)
{
  const bool sameOptions = std::equal(options.begin(), options.end(), m_Options.begin(), m_Options.end(),
    [](const Option& a, const Option& b) { return a.Action == b.Action && a.Label == b.Label && a.Key == b.Key; });

  // The view sets the decision on every change of the case, during a drag, too.
  if (sameOptions && lesion == m_Lesion && color == m_Color && title == m_Title && note == m_Note)
    return;

  m_Lesion = lesion;
  m_Color = color;
  m_Title = title;
  m_Options = options;
  m_Note = note;

  this->ScheduleUpdate();
  this->update();
}

void QmitkLongiTrackDecisionPlate::SetAnchor(const std::optional<mitk::Point3D>& point, double visibleDistance,
  const std::vector<mitk::Point3D>& boxCorners)
{
  m_Point = point;
  m_VisibleDistance = visibleDistance;
  m_BoxCorners = boxCorners;
  this->ScheduleUpdate();
}

void QmitkLongiTrackDecisionPlate::SetDisarmedUntil(const QDeadlineTimer& deadline)
{
  m_DisarmedUntil = deadline;
}

void QmitkLongiTrackDecisionPlate::SetShown(bool shown)
{
  m_Shown = shown;
  this->UpdateVisibility();
}

void QmitkLongiTrackDecisionPlate::SetKeysActive(bool active)
{
  if (active == m_KeysActive)
    return;

  m_KeysActive = active;
  const qreal target = active ? 1.0 : 0.0;

  if (nullptr != m_KeyFade)
    m_KeyFade->stop();

  if (this->style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) <= 0)
  {
    m_KeyOpacity = target;
    this->update();
    return;
  }

  if (nullptr == m_KeyFade)
  {
    m_KeyFade = new QVariantAnimation(this);
    m_KeyFade->setDuration(KeyFadeMs);
    connect(m_KeyFade, &QVariantAnimation::valueChanged, this, [this](const QVariant& value)
      {
        m_KeyOpacity = value.toReal();
        this->update();
      });
  }

  m_KeyFade->setStartValue(m_KeyOpacity);
  m_KeyFade->setEndValue(target);
  m_KeyFade->start();
}

void QmitkLongiTrackDecisionPlate::SetGhosted(bool ghosted, double opacity)
{
  if (ghosted == m_Ghosted && opacity == m_GhostOpacity)
    return;

  m_Ghosted = ghosted;
  m_GhostOpacity = std::clamp(opacity, 0.0, 1.0);

  // Shift announces a Shift+click that sets the point, wherever it lands.
  this->setAttribute(Qt::WA_TransparentForMouseEvents, this->IsGhosted());
  m_Hover = -1;
  m_Pressed = -1;

  this->UpdateVisibility();
  this->update();
}

void QmitkLongiTrackDecisionPlate::NotePointDrag()
{
  if (!m_Dragging || m_PointDragging)
    return;

  // The plate stays in view, so the decision is at hand once the point is
  // where it belongs; as a ghost it shows what is beneath it.
  m_PointDragging = true;
  if (Form::Panel == m_Form && m_Point.has_value())
  {
    const auto anchor = mitk::LongiTrack::GetWindowAnchor(mitk::BaseRenderer::GetInstance(m_VtkRenderWindow), *m_Point,
      m_RenderWindow->devicePixelRatioF());
    if (anchor.has_value())
      m_DragOnLeft = this->geometry().center().x() < anchor->Position.x();
  }

  this->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  this->UpdateVisibility();
  this->update();
}

void QmitkLongiTrackDecisionPlate::SetNavigatorExpanded(bool expanded)
{
  m_NavigatorExpanded = expanded;
  this->ScheduleUpdate();
}

QmitkLongiTrackDecisionPlate::Form QmitkLongiTrackDecisionPlate::GetForm() const
{
  return m_Form;
}

bool QmitkLongiTrackDecisionPlate::OffersOptions() const
{
  return Form::Panel == m_Form || Form::Compact == m_Form;
}

bool QmitkLongiTrackDecisionPlate::AreKeysActive() const
{
  return m_KeysActive;
}

bool QmitkLongiTrackDecisionPlate::IsGhosted() const
{
  return m_Ghosted || m_PointDragging;
}

QRect QmitkLongiTrackDecisionPlate::GetOptionRect(std::size_t index) const
{
  const int rowHeight = this->RowHeight();

  if (Form::Compact == m_Form)
  {
    const int left = Padding + this->CompactNameWidth() + static_cast<int>(index) * this->CompactCellWidth();
    return QRect(left, 1, this->CompactCellWidth(), rowHeight);
  }

  const int top = Padding + this->TitleHeight() + Padding / 2 + static_cast<int>(index) * rowHeight;
  return QRect(Padding, top, this->width() - 2 * Padding, rowHeight);
}

void QmitkLongiTrackDecisionPlate::OnRenderEnd(vtkObject*, unsigned long, void* clientData, void*)
{
  static_cast<QmitkLongiTrackDecisionPlate*>(clientData)->ScheduleUpdate();
}

void QmitkLongiTrackDecisionPlate::ScheduleUpdate()
{
  if (m_UpdatePending)
    return;

  // Once per event loop pass, and never from within the render: moving the
  // plate repaints the window.
  m_UpdatePending = true;
  QTimer::singleShot(0, this, [this]()
    {
      m_UpdatePending = false;
      this->UpdatePlacement();
    });
}

void QmitkLongiTrackDecisionPlate::UpdatePlacement()
{
  const int insetBottom = m_NavigatorExpanded ? InsetBottomExpandedNavigator : InsetBottom;
  const QRect area = m_RenderWindow->rect().adjusted(InsetLeft, InsetTop, -InsetRight, -insetBottom);
  const auto previousChipText = m_ChipText;
  auto form = Form::Hidden;
  std::optional<QRect> rect;

  const auto fits = [&area](const QSize& size) { return size.width() <= area.width() && size.height() <= area.height(); };
  const auto* renderer = mitk::BaseRenderer::GetInstance(m_VtkRenderWindow);

  if (!m_Options.empty())
  {
    if (!m_Point.has_value())
    {
      // Nothing to stand beside: the corner, where it covers least of the
      // search for the lesion or of the painting around it, which the
      // display centres.
      if (fits(this->PanelSize()))
      {
        form = Form::Panel;
        rect = QRect(area.topLeft(), this->PanelSize());
      }
      else if (fits(this->CompactSize()))
      {
        form = Form::Compact;
        rect = QRect(area.topLeft(), this->CompactSize());
      }
    }
    else if (const auto anchor = mitk::LongiTrack::GetWindowAnchor(renderer, *m_Point, m_RenderWindow->devicePixelRatioF());
             anchor.has_value())
    {
      const bool onSlice = anchor->PlaneDistance < m_VisibleDistance;

      // A point under the furniture is still in view; only the plate keeps clear of it.
      if (onSlice && m_RenderWindow->rect().contains(anchor->Position.toPoint()))
      {
        // During a point drag the plate stays on its side while that fits, rather than hop across the point.
        const bool preferLeft = m_DragOnLeft.value_or(false);
        const auto devicePixelRatio = m_RenderWindow->devicePixelRatioF();

        // Clear of the mask where there is room; otherwise over its edge rather than not at all.
        for (const int gap : { mitk::LongiTrack::GetPlateGap(renderer, *anchor, m_BoxCorners, devicePixelRatio),
                               mitk::LongiTrack::GetPlateGap(renderer, *anchor, {}, devicePixelRatio) })
        {
          rect = mitk::LongiTrack::PlaceBeside(area, anchor->Position, this->PanelSize(), gap, preferLeft);
          form = Form::Panel;

          if (!rect.has_value())
          {
            rect = mitk::LongiTrack::PlaceBeside(area, anchor->Position, this->CompactSize(), gap, preferLeft);
            form = Form::Compact;
          }

          if (rect.has_value())
            break;
        }
      }
      else
      {
        if (onSlice)
        {
          m_ChipText = tr("%1 is outside the view. Click to return.").arg(m_Lesion);
        }
        else if (anchor->SliceThickness > 0.0)
        {
          const auto slices = std::max(1L, std::lround(anchor->PlaneDistance / anchor->SliceThickness));
          m_ChipText = 1 == slices ? tr("%1: 1 slice away. Click to return.").arg(m_Lesion)
                                   : tr("%1: %2 slices away. Click to return.").arg(m_Lesion).arg(slices);
        }
        else
        {
          m_ChipText = tr("%1: %2 mm away. Click to return.").arg(m_Lesion).arg(anchor->PlaneDistance, 0, 'f', 1);
        }

        const QPointF clamped(std::clamp(anchor->Position.x(), static_cast<double>(area.left()), static_cast<double>(area.right())),
          std::clamp(anchor->Position.y(), static_cast<double>(area.top()), static_cast<double>(area.bottom())));
        rect = mitk::LongiTrack::PlaceBeside(area, clamped, this->ChipSize(), ChipGap);
        form = Form::Chip;
      }
    }
  }

  if (!rect.has_value())
    form = Form::Hidden;

  const bool formChanged = form != m_Form;
  if (formChanged)
  {
    m_Hover = -1;
    m_Pressed = -1;
  }

  m_Form = form;

  // Every render of the window ends here. Moving or repainting the plate
  // only when something changed keeps that from becoming a render loop.
  if (rect.has_value() && *rect != this->geometry())
    this->setGeometry(*rect);
  else if (formChanged || previousChipText != m_ChipText)
    this->update();

  this->UpdateVisibility();

  if (formChanged)
    emit FormChanged(form);
}

void QmitkLongiTrackDecisionPlate::UpdateVisibility()
{
  const bool visible = m_Shown && (!m_Dragging || m_PointDragging) && Form::Hidden != m_Form && !(this->IsGhosted() && m_GhostOpacity <= 0.0);
  if (visible == this->isHidden())
    this->setVisible(visible);
}

int QmitkLongiTrackDecisionPlate::RowHeight() const
{
  return this->fontMetrics().height() + 2 * RowPadding;
}

int QmitkLongiTrackDecisionPlate::TitleHeight() const
{
  auto bold = this->font();
  bold.setBold(true);
  return QFontMetrics(bold).height();
}

int QmitkLongiTrackDecisionPlate::KeyWidth() const
{
  return this->fontMetrics().height() + 6;
}

int QmitkLongiTrackDecisionPlate::CompactCellWidth() const
{
  return RowPadding + this->KeyWidth() + 2 + this->fontMetrics().height() + RowPadding;
}

int QmitkLongiTrackDecisionPlate::CompactNameWidth() const
{
  return this->fontMetrics().height() + Padding + this->fontMetrics().horizontalAdvance(m_Lesion) + Padding;
}

int QmitkLongiTrackDecisionPlate::ContentWidth() const
{
  const auto metrics = this->fontMetrics();
  auto bold = this->font();
  bold.setBold(true);

  // The key's slot is reserved while the keys do not act, so the plate keeps its size when they start to.
  int width = metrics.height() + Padding + QFontMetrics(bold).horizontalAdvance(m_Title);
  for (const auto& option : m_Options)
  {
    width = std::max(width, RowPadding + this->KeyWidth() + 2 + metrics.height() + Padding + metrics.horizontalAdvance(option.Label) + RowPadding);
  }

  return width;
}

QStringList QmitkLongiTrackDecisionPlate::NoteLines() const
{
  if (m_Note.isEmpty())
    return {};

  const auto metrics = this->fontMetrics();
  const int width = this->ContentWidth();
  QStringList lines;

  for (const auto& paragraph : m_Note.split('\n'))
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

QSize QmitkLongiTrackDecisionPlate::PanelSize() const
{
  const auto metrics = this->fontMetrics();
  int width = this->ContentWidth();
  int height = Padding + this->TitleHeight() + Padding / 2 + static_cast<int>(m_Options.size()) * this->RowHeight();

  if (const auto lines = this->NoteLines(); !lines.isEmpty())
  {
    // Only a single word longer than the content can widen the plate.
    for (const auto& line : lines)
      width = std::max(width, metrics.horizontalAdvance(line));

    height += Padding / 2 + static_cast<int>(lines.size()) * metrics.height();
  }

  return QSize(width + 2 * Padding, height + Padding);
}

QSize QmitkLongiTrackDecisionPlate::CompactSize() const
{
  const int width = Padding + this->CompactNameWidth() + static_cast<int>(m_Options.size()) * this->CompactCellWidth() + Padding;
  return QSize(width, this->RowHeight() + 2);
}

QSize QmitkLongiTrackDecisionPlate::ChipSize() const
{
  const auto metrics = this->fontMetrics();
  return QSize(metrics.height() + Padding + metrics.horizontalAdvance(m_ChipText) + 2 * Padding, this->RowHeight());
}

int QmitkLongiTrackDecisionPlate::RowAt(const QPoint& position) const
{
  if (Form::Chip == m_Form)
    return this->rect().contains(position) ? 0 : -1;

  if (!this->OffersOptions())
    return -1;

  for (std::size_t index = 0; index < m_Options.size(); ++index)
  {
    if (this->GetOptionRect(index).contains(position))
      return static_cast<int>(index);
  }

  return -1;
}

bool QmitkLongiTrackDecisionPlate::IsArmed() const
{
  return m_DisarmedUntil.hasExpired();
}

void QmitkLongiTrackDecisionPlate::Trigger(int index)
{
  // So that the keys work after a click, as they would after a click into the image.
  m_RenderWindow->setFocus(Qt::MouseFocusReason);

  if (Form::Chip == m_Form)
    emit ReturnRequested();
  else if (index >= 0 && index < static_cast<int>(m_Options.size()))
    emit OptionTriggered(m_Options[index].Action);
}

bool QmitkLongiTrackDecisionPlate::eventFilter(QObject* watched, QEvent* event)
{
  if (watched != m_RenderWindow)
    return QWidget::eventFilter(watched, event);

  switch (event->type())
  {
    case QEvent::MouseButtonPress:
      m_ButtonDown = true;
      break;

    case QEvent::MouseMove:
      // A plain click keeps the plate; a drag, which moves the point or the
      // view under it, hides it until the release.
      if (m_ButtonDown && !m_Dragging && Qt::NoButton != static_cast<QMouseEvent*>(event)->buttons())
      {
        m_Dragging = true;
        this->UpdateVisibility();
      }
      break;

    case QEvent::MouseButtonRelease:
      if (Qt::NoButton == static_cast<QMouseEvent*>(event)->buttons())
      {
        m_ButtonDown = false;
        if (m_Dragging)
        {
          m_Dragging = false;
          m_PointDragging = false;
          m_DragOnLeft.reset();
          this->setAttribute(Qt::WA_TransparentForMouseEvents, this->IsGhosted());
          this->UpdateVisibility();
          this->ScheduleUpdate();
          this->update();
        }
      }
      break;

    case QEvent::Resize:
      this->ScheduleUpdate();
      break;

    default:
      break;
  }

  return QWidget::eventFilter(watched, event);
}

bool QmitkLongiTrackDecisionPlate::event(QEvent* event)
{
  if (QEvent::ToolTip == event->type())
  {
    auto* help = static_cast<QHelpEvent*>(event);
    const int row = this->RowAt(help->pos());

    if (Form::Chip == m_Form && row >= 0)
    {
      QToolTip::showText(help->globalPos(), tr("Show the point again"), this);
    }
    else if (row >= 0)
    {
      const auto& option = m_Options[row];
      const auto text = m_KeysActive && !option.Key.isEmpty()
        ? tr("%1 (%2)").arg(option.Label, option.Key.toString(QKeySequence::NativeText))
        : option.Label;
      QToolTip::showText(help->globalPos(), text, this);
    }
    else
    {
      QToolTip::hideText();
    }

    return true;
  }

  return QWidget::event(event);
}

void QmitkLongiTrackDecisionPlate::PaintSwatchAndText(QPainter& painter, const QRect& line, const QString& text) const
{
  const auto metrics = this->fontMetrics();
  const int swatch = metrics.height() - 4;
  const QRect swatchRect(line.left(), line.top() + (line.height() - swatch) / 2, swatch, swatch);
  painter.fillRect(swatchRect, m_Color);
  painter.drawText(QRect(swatchRect.right() + Padding, line.top(), line.width(), line.height()), Qt::AlignLeft | Qt::AlignVCenter, text);
}

void QmitkLongiTrackDecisionPlate::PaintKeyAndGlyph(QPainter& painter, const QRect& cell, const Option& option, qreal opacity) const
{
  const auto text = this->palette().color(QPalette::WindowText);
  const QRect key(cell.left() + RowPadding, cell.top() + 2, this->KeyWidth(), cell.height() - 4);

  if (m_KeyOpacity > 0.0 && !option.Key.isEmpty())
  {
    auto bold = this->font();
    bold.setBold(true);

    painter.save();
    painter.setOpacity(opacity * m_KeyOpacity);
    painter.setPen(QPen(text, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(key).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    painter.setFont(bold);
    painter.drawText(key, Qt::AlignCenter, option.Key.toString(QKeySequence::NativeText));
    painter.restore();
  }

  const int glyph = this->fontMetrics().height();
  const QRectF glyphBox(key.right() + 2, cell.top() + (cell.height() - glyph) / 2.0, glyph, glyph);
  QmitkLongiTrackGlyphs::Paint(&painter, glyphBox, QmitkLongiTrackGlyphs::GetResultGlyph(option.Action), text);
}

void QmitkLongiTrackDecisionPlate::paintEvent(QPaintEvent*)
{
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  const qreal opacity = this->IsGhosted() ? m_GhostOpacity : 1.0;
  painter.setOpacity(opacity);

  const auto& palette = this->palette();
  auto background = palette.color(QPalette::Window);
  background.setAlpha(this->underMouse() ? HoveredAlpha : RestingAlpha);

  painter.setPen(QPen(palette.color(QPalette::Highlight), 1.0));
  painter.setBrush(background);
  painter.drawRoundedRect(QRectF(this->rect()).adjusted(0.5, 0.5, -0.5, -0.5), Radius, Radius);

  const auto text = palette.color(QPalette::WindowText);
  painter.setPen(text);

  if (Form::Chip == m_Form)
  {
    this->PaintSwatchAndText(painter, this->rect().adjusted(Padding, 0, -Padding, 0), m_ChipText);
    return;
  }

  const auto paintHover = [&](const QRect& rect, int index)
    {
      if (index != m_Hover || !this->IsArmed())
        return;

      auto hover = palette.color(QPalette::Highlight);
      hover.setAlpha(index == m_Pressed ? 160 : 90);
      painter.setPen(Qt::NoPen);
      painter.setBrush(hover);
      painter.drawRoundedRect(rect, 3, 3);
      painter.setPen(text);
    };

  if (Form::Compact == m_Form)
  {
    this->PaintSwatchAndText(painter, QRect(Padding, 1, this->CompactNameWidth(), this->RowHeight()), m_Lesion);

    for (std::size_t index = 0; index < m_Options.size(); ++index)
    {
      const auto cell = this->GetOptionRect(index);
      paintHover(cell, static_cast<int>(index));
      this->PaintKeyAndGlyph(painter, cell, m_Options[index], opacity);
    }

    return;
  }

  auto bold = this->font();
  bold.setBold(true);
  painter.setFont(bold);
  this->PaintSwatchAndText(painter, QRect(Padding, Padding, this->width() - 2 * Padding, this->TitleHeight()), m_Title);
  painter.setFont(this->font());

  const auto metrics = this->fontMetrics();
  const int labelLeft = RowPadding + this->KeyWidth() + 2 + metrics.height() + Padding;

  for (std::size_t index = 0; index < m_Options.size(); ++index)
  {
    const auto row = this->GetOptionRect(index);
    paintHover(row, static_cast<int>(index));
    this->PaintKeyAndGlyph(painter, row, m_Options[index], opacity);
    painter.drawText(QRect(row.left() + labelLeft, row.top(), row.width(), row.height()), Qt::AlignLeft | Qt::AlignVCenter, m_Options[index].Label);
  }

  if (!m_Note.isEmpty())
  {
    auto dim = text;
    dim.setAlpha(170);
    painter.setPen(dim);
    int top = this->GetOptionRect(m_Options.size()).top() + Padding / 2;

    for (const auto& line : this->NoteLines())
    {
      painter.drawText(QRect(Padding, top, this->width() - 2 * Padding, metrics.height()), Qt::AlignLeft | Qt::AlignVCenter, line);
      top += metrics.height();
    }
  }
}

void QmitkLongiTrackDecisionPlate::mousePressEvent(QMouseEvent* event)
{
  // Accepted, or the press would go on to the render window: a click on the
  // plate must neither move the crosshair nor set the point.
  event->accept();

  if (Qt::LeftButton == event->button())
  {
    m_Pressed = this->RowAt(event->position().toPoint());
    this->update();
  }
}

void QmitkLongiTrackDecisionPlate::mouseReleaseEvent(QMouseEvent* event)
{
  event->accept();

  if (Qt::LeftButton != event->button())
    return;

  const int pressed = m_Pressed;
  m_Pressed = -1;
  this->update();

  if (pressed >= 0 && pressed == this->RowAt(event->position().toPoint()) && this->IsArmed())
    this->Trigger(pressed);
}

void QmitkLongiTrackDecisionPlate::mouseDoubleClickEvent(QMouseEvent* event)
{
  // The base would take it as another press, and the second click of a
  // double click would decide the next lesion.
  event->accept();
}

void QmitkLongiTrackDecisionPlate::mouseMoveEvent(QMouseEvent* event)
{
  event->accept();

  const int hover = this->RowAt(event->position().toPoint());
  if (hover != m_Hover)
  {
    m_Hover = hover;
    this->update();
  }
}

void QmitkLongiTrackDecisionPlate::leaveEvent(QEvent* event)
{
  m_Hover = -1;
  this->update();
  QWidget::leaveEvent(event);
}
