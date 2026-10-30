/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkLongiTrackDecisionPlates.h>

#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>

#include <QApplication>
#include <QKeyEvent>
#include <QShortcut>

#include <algorithm>

namespace
{
  // Shorter than a deliberate click on a lesion one has just looked at, and
  // not shown: the second click of a double click arrives as a double-click
  // event, which the plate ignores anyway.
  constexpr int DisarmMs = 200;
}

QmitkLongiTrackDecisionPlates::QmitkLongiTrackDecisionPlates(QmitkMxNMultiWidget* display,
  const std::vector<QWidget*>& shortcutScopes, QObject* parent)
  : QObject(parent),
    m_Display(display),
    m_Scopes(shortcutScopes.begin(), shortcutScopes.end())
{
  // A new layout rebuilds the cells, and the plate went with them.
  connect(display, &QmitkMxNMultiWidget::LayoutChanged, this, [this]()
    {
      this->EnsurePlate();
      this->Choose();
    });

  connect(display, &QmitkMxNMultiWidget::NavigatorExpandedChanged, this, [this](bool expanded)
    {
      if (nullptr != m_Plate)
        m_Plate->SetNavigatorExpanded(expanded);
    });

  connect(qApp, &QApplication::focusChanged, this, &QmitkLongiTrackDecisionPlates::UpdateKeys);

  // Shift is seen here: key events reach only the focused widget, and the
  // pointer may be over the display while the focus is elsewhere.
  qApp->installEventFilter(this);
}

QmitkLongiTrackDecisionPlates::~QmitkLongiTrackDecisionPlates()
{
  qApp->removeEventFilter(this);

  for (auto& [key, shortcut] : m_Shortcuts)
    delete shortcut;

  delete m_Plate;
}

void QmitkLongiTrackDecisionPlates::SetDecision(const std::optional<Decision>& decision)
{
  if (!decision.has_value())
  {
    m_Decision.reset();
    this->RemovePlate();
    this->UpdateKeys();
    return;
  }

  // The plate lives in the primary cell of the decision's column.
  if (m_Decision.has_value() && decision->Column != m_Decision->Column)
    this->RemovePlate();

  const bool newSubject = !m_Decision.has_value() || decision->Lesion != m_Decision->Lesion || decision->Timepoint != m_Decision->Timepoint;
  if (newSubject)
    m_DisarmedUntil = QDeadlineTimer(DisarmMs);

  m_Decision = decision;
  this->EnsurePlate();
  this->ApplyDecision();
  this->Choose();
}

void QmitkLongiTrackDecisionPlates::SetGhostOpacity(double opacity)
{
  m_GhostOpacity = opacity;

  if (nullptr != m_Plate)
    m_Plate->SetGhosted(m_ShiftHeld, m_GhostOpacity);
}

void QmitkLongiTrackDecisionPlates::NotePointDrag()
{
  if (nullptr != m_Plate)
    m_Plate->NotePointDrag();
}

QmitkLongiTrackDecisionPlate* QmitkLongiTrackDecisionPlates::GetShownPlate() const
{
  return nullptr != m_Plate && QmitkLongiTrackDecisionPlate::Form::Hidden != m_Plate->GetForm() ? m_Plate.data() : nullptr;
}

bool QmitkLongiTrackDecisionPlates::AreKeysActive() const
{
  return m_KeysActive;
}

bool QmitkLongiTrackDecisionPlates::eventFilter(QObject* watched, QEvent* event)
{
  if (QEvent::KeyPress == event->type() || QEvent::KeyRelease == event->type())
  {
    // Qt sends a key event to the window first and then along the widgets; the window's delivery counts once.
    const auto* key = static_cast<const QKeyEvent*>(event);
    if (watched->isWindowType() && Qt::Key_Shift == key->key() && !key->isAutoRepeat())
      this->SetShiftHeld(QEvent::KeyPress == event->type());
  }
  else if (QEvent::ApplicationDeactivate == event->type())
  {
    // A Shift released in another application never reaches this one.
    this->SetShiftHeld(false);
  }

  return QObject::eventFilter(watched, event);
}

QmitkRenderWindow* QmitkLongiTrackDecisionPlates::RenderWindowOf(mitk::LongiTrack::Column column) const
{
  if (nullptr == m_Display)
    return nullptr;

  return m_Display->GetRenderWindow(mitk::LongiTrack::GetTrackingWindowId(m_Display->GetMultiWidgetName(), column,
    mitk::LongiTrack::CellRole::Primary));
}

void QmitkLongiTrackDecisionPlates::EnsurePlate()
{
  if (!m_Decision.has_value())
    return;

  auto* renderWindow = this->RenderWindowOf(m_Decision->Column);
  if (nullptr != m_Plate && m_Plate->parentWidget() == renderWindow)
    return;

  this->RemovePlate();
  if (nullptr == renderWindow)
    return;

  m_Plate = new QmitkLongiTrackDecisionPlate(renderWindow);
  connect(m_Plate, &QmitkLongiTrackDecisionPlate::OptionTriggered, this, &QmitkLongiTrackDecisionPlates::Trigger);
  connect(m_Plate, &QmitkLongiTrackDecisionPlate::ReturnRequested, this, [this]()
    {
      if (m_Decision.has_value())
        emit ReturnRequested(m_Decision->Timepoint);
    });
  connect(m_Plate, &QmitkLongiTrackDecisionPlate::FormChanged, this, &QmitkLongiTrackDecisionPlates::Choose);

  m_Plate->SetNavigatorExpanded(m_Display->IsNavigatorExpanded());
  m_Plate->SetGhosted(m_ShiftHeld, m_GhostOpacity);
  this->ApplyDecision();
}

void QmitkLongiTrackDecisionPlates::ApplyDecision()
{
  if (nullptr == m_Plate || !m_Decision.has_value())
    return;

  m_Plate->SetDecision(m_Decision->Lesion, m_Decision->Color, m_Decision->Title, m_Decision->Options, m_Decision->Note);
  m_Plate->SetAnchor(m_Decision->Anchor, m_Decision->VisibleDistance, m_Decision->MaskCorners);
  m_Plate->SetDisarmedUntil(m_DisarmedUntil);
}

void QmitkLongiTrackDecisionPlates::RemovePlate()
{
  // Deleted later: a removal can follow from a click on the plate, whose handler then still runs.
  if (nullptr != m_Plate)
  {
    m_Plate->hide();
    m_Plate->deleteLater();
  }

  m_Plate = nullptr;
}

void QmitkLongiTrackDecisionPlates::Choose()
{
  if (nullptr != m_Plate)
    m_Plate->SetShown(QmitkLongiTrackDecisionPlate::Form::Hidden != m_Plate->GetForm());

  this->UpdateKeys();
}

void QmitkLongiTrackDecisionPlates::UpdateKeys()
{
  const auto* focus = QApplication::focusWidget();
  const bool inScope = nullptr != focus && std::any_of(m_Scopes.begin(), m_Scopes.end(), [focus](const QPointer<QWidget>& scope)
    {
      return nullptr != scope && (scope == focus || scope->isAncestorOf(focus));
    });

  m_KeysActive = inScope && nullptr != m_Plate && m_Plate->OffersOptions();

  if (nullptr != m_Plate)
    m_Plate->SetKeysActive(m_KeysActive);

  for (auto& [key, shortcut] : m_Shortcuts)
  {
    if (nullptr != shortcut)
      shortcut->setEnabled(false);
  }

  if (!m_KeysActive)
    return;

  for (std::size_t scope = 0; scope < m_Scopes.size(); ++scope)
  {
    if (nullptr == m_Scopes[scope])
      continue;

    for (const auto& option : m_Decision->Options)
    {
      if (option.Key.isEmpty())
        continue;

      auto& shortcut = m_Shortcuts[{ scope, option.Action }];
      if (nullptr == shortcut)
      {
        shortcut = new QShortcut(option.Key, m_Scopes[scope]);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        // Held down, the key would decide one lesion after the other.
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, this, [this, action = option.Action]() { this->Trigger(action); });
      }

      shortcut->setEnabled(true);
    }
  }
}

void QmitkLongiTrackDecisionPlates::SetShiftHeld(bool held)
{
  if (held == m_ShiftHeld)
    return;

  m_ShiftHeld = held;

  if (nullptr != m_Plate)
    m_Plate->SetGhosted(held, m_GhostOpacity);
}

void QmitkLongiTrackDecisionPlates::Trigger(mitk::LongiTrack::LesionAction action)
{
  // A key may come while the display is behind another editor: then the plate is not seen, and nothing is decided.
  if (!m_Decision.has_value() || nullptr == m_Plate || !m_Plate->isVisible() || !m_Plate->OffersOptions())
    return;

  emit ActionTriggered(action, m_Decision->Timepoint);
}
