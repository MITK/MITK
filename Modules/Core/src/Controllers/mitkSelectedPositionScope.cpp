/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkSelectedPositionScope.h>

// The out-of-line destructors make Core the one home of these exceptions' vtables and type
// information, so that a catch in another module matches a throw from any module.
mitk::UnknownRenderWindowException::~UnknownRenderWindowException() = default;

mitk::NoRenderWindowException::~NoRenderWindowException() = default;

void mitk::CheckSelectedPositionWindowId(SelectedPositionScope scope, const std::string& windowId)
{
  if (SelectedPositionScope::Window != scope && !windowId.empty())
  {
    mitkThrow() << "A selected position names the window '" << windowId << "' for a scope other than Window.";
  }
  if (SelectedPositionScope::Window == scope && windowId.empty())
  {
    mitkThrow() << "A selected position in the Window scope names no window.";
  }
}
