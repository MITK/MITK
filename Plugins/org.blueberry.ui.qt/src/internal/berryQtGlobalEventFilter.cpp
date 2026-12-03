/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "berryQtGlobalEventFilter.h"
#include "berryShell.h"
#include "internal/berryQtControlWidget.h"

#include <QEvent>
#include <QMouseEvent>
#include <QApplication>
#include <QWidget>

#include <iostream>

namespace berry {

QtGlobalEventFilter::QtGlobalEventFilter(QObject* parent)
 : QObject(parent)
{

}

bool QtGlobalEventFilter::eventFilter(QObject* obj, QEvent* event)
{
  if (event->type() == QEvent::MouseButtonPress)
  {
    // Starting from the widget that gets the press, not from the widget at
    // the position of the mouse: the window system answers that question
    // with whatever window lies on top there, which is another one if the
    // press was sent to a window that is covered, as tests do.
    for (QObject* parent = qobject_cast<QWidget*>(obj); parent != nullptr; parent = parent->parent())
    {
      if (parent->objectName() == "PartPaneControl")
      {
        if (auto* control = dynamic_cast<QtControlWidget*>(parent); control != nullptr)
          control->FireActivateEvent();

        break;
      }
    }
  }

  return false;
}

}

