/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackViewSwitch.h"

#include "QmitkLongiTrackExplorationView.h"
#include "QmitkLongiTrackView.h"
#include "QmitkLongiTrackViewIcons.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QToolButton>

namespace
{
  QToolButton* CreateSegment(QWidget* parent, const QString& text, const std::string& viewId)
  {
    auto* segment = new QToolButton(parent);
    segment->setText(text);
    segment->setIcon(QmitkLongiTrackViewIcons::Get(viewId));
    segment->setIconSize(QSize(20, 20));
    segment->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    segment->setCheckable(true);
    return segment;
  }
}

QmitkLongiTrackViewSwitch::QmitkLongiTrackViewSwitch(View current, QWidget* parent)
  : QWidget(parent)
{
  auto* tracking = CreateSegment(this, tr("Tracking"), QmitkLongiTrackView::VIEW_ID);
  auto* exploration = CreateSegment(this, tr("Exploration"), QmitkLongiTrackExplorationView::VIEW_ID);

  // Exclusive, so that a click on the checked segment cannot uncheck it.
  auto* segments = new QButtonGroup(this);
  segments->addButton(tracking, static_cast<int>(View::Tracking));
  segments->addButton(exploration, static_cast<int>(View::Exploration));

  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(tracking);
  layout->addWidget(exploration);

  auto* currentSegment = segments->button(static_cast<int>(current));
  currentSegment->setChecked(true);

  // None on the checked segment: clicking it does nothing.
  if (View::Tracking == current)
    exploration->setToolTip(tr("Opens the LongiTrack Exploration view and its display: every timepoint and its lesions together"));
  else
    tracking->setToolTip(tr("Opens the LongiTrack view and its display, which work the case pair by pair"));

  connect(segments, &QButtonGroup::idClicked, this, [this, current, currentSegment](int id)
    {
      if (static_cast<int>(current) == id)
        return;

      // The click has checked the other segment. The check goes back before the other view opens, so that this
      // switch never shows the other view as the current one, also not while both views are shown side by side.
      currentSegment->setChecked(true);
      emit this->OtherViewRequested();
    });
}
