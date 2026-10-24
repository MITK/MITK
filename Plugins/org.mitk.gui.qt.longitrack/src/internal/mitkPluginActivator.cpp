/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkPluginActivator.h"

#include "QmitkLongiTrackActiveCase.h"
#include "QmitkLongiTrackExplorationView.h"
#include "QmitkLongiTrackPreferencePage.h"
#include "QmitkLongiTrackTrackingDisplayPreferencePage.h"
#include "QmitkLongiTrackView.h"

#include <usModuleInitialization.h>

#include <QCoreApplication>

#include <memory>

US_INITIALIZE_MODULE

namespace
{
  std::unique_ptr<QmitkLongiTrackActiveCase> s_ActiveCase;
}

namespace mitk
{
  void PluginActivator::start(ctkPluginContext* context)
  {
    // The editor and the display preference page are classes of the MxN
    // editor plugin, which registers them itself.
    BERRY_REGISTER_EXTENSION_CLASS(QmitkLongiTrackView, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkLongiTrackExplorationView, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkLongiTrackPreferencePage, context)
    BERRY_REGISTER_EXTENSION_CLASS(QmitkLongiTrackTrackingDisplayPreferencePage, context)

    s_ActiveCase = std::make_unique<QmitkLongiTrackActiveCase>();

    // The framework stops plugins on a worker thread, but the case holds GUI
    // thread objects and removes its nodes from the data storage, whose
    // listeners are widgets. Direct, because this activator need not live on
    // the GUI thread.
    connect(qApp, &QCoreApplication::aboutToQuit, this, []() { s_ActiveCase.reset(); }, Qt::DirectConnection);
  }

  void PluginActivator::stop(ctkPluginContext*)
  {
    s_ActiveCase.reset();
  }

  QmitkLongiTrackActiveCase* PluginActivator::GetActiveCase()
  {
    return s_ActiveCase.get();
  }
}
