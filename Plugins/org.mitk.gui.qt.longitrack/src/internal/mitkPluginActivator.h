/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkPluginActivator_h
#define mitkPluginActivator_h

#include <ctkPluginActivator.h>

class QmitkLongiTrackActiveCase;

namespace mitk
{
  class PluginActivator : public QObject, public ctkPluginActivator
  {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org_mitk_gui_qt_longitrack")
    Q_INTERFACES(ctkPluginActivator)

  public:
    void start(ctkPluginContext* context) override;
    void stop(ctkPluginContext* context) override;

    /** \brief The case all LongiTrack views work on; it lives until the application quits. */
    static QmitkLongiTrackActiveCase* GetActiveCase();
  };
}

#endif
