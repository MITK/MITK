/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkLongiTrackViewIcons.h"

#include <berryIViewDescriptor.h>
#include <berryIViewRegistry.h>
#include <berryPlatformUI.h>

#include <mitkExceptionMacro.h>

QIcon QmitkLongiTrackViewIcons::Get(const std::string& viewId)
{
  const auto view = berry::PlatformUI::GetWorkbench()->GetViewRegistry()->Find(QString::fromStdString(viewId));

  if (view.IsNull())
    mitkThrow() << "No view is registered with the ID " << viewId << ".";

  return view->GetImageDescriptor();
}
