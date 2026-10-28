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

#include <mitkLongiTrackScanFolder.h>

#include <mitkIOUtil.h>
#include <mitkLog.h>

#include <usModuleInitialization.h>

#include <QCoreApplication>

#include <future>
#include <memory>

US_INITIALIZE_MODULE

namespace
{
  std::unique_ptr<QmitkLongiTrackActiveCase> s_ActiveCase;
  std::future<void> s_Sweep;

  void WaitForSweep()
  {
    if (s_Sweep.valid())
      s_Sweep.wait();
  }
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

    // Removes scan folders left by a crash or a kill. Not detached: the
    // plugin library unloads at shutdown, so quitting waits for it.
    s_Sweep = std::async(std::launch::async, []()
      {
        try
        {
          LongiTrack::SweepAbandonedScanFolders(IOUtil::GetTempPath());
        }
        catch (const Exception& e)
        {
          MITK_WARN << "LongiTrack scan files: abandoned scan folders were not removed: " << e.GetDescription();
        }
      });

    s_ActiveCase = std::make_unique<QmitkLongiTrackActiveCase>();

    // The framework stops plugins on a worker thread, but the case holds GUI
    // thread objects and removes its nodes from the data storage, whose
    // listeners are widgets. Direct, because this activator need not live on
    // the GUI thread.
    connect(qApp, &QCoreApplication::aboutToQuit, this, []()
      {
        s_ActiveCase.reset();
        WaitForSweep();
      }, Qt::DirectConnection);
  }

  void PluginActivator::stop(ctkPluginContext*)
  {
    s_ActiveCase.reset();
    WaitForSweep();
  }

  QmitkLongiTrackActiveCase* PluginActivator::GetActiveCase()
  {
    return s_ActiveCase.get();
  }
}
