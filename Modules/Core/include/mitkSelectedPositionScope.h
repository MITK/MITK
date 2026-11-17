/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkSelectedPositionScope_h
#define mitkSelectedPositionScope_h

#include <mitkExceptionMacro.h>

namespace mitk
{
  /**
   * \brief Which windows a selected-position call reads or moves.
   *
   * A selected position is the cursor (the point the user picked) together
   * with the cut point (where the shown slices cut). Setting a selected
   * position moves both, as a click at that point would.
   */
  enum class SelectedPositionScope
  {
    ActiveWindow, /**< the active window and the groups it is linked in, as a click there would */
    Window,       /**< the window named by the window id, as a click there would */
    Global,       /**< the application's global position: every window in the global group, in every editor */
    AllWindows    /**< every window of this editor, whatever its groups */
  };

  /** \brief A selected-position call named a window the render window part doesn't have. */
  class UnknownRenderWindowException : public Exception
  {
  public:
    mitkExceptionClassMacro(UnknownRenderWindowException, Exception);
  };
}

#endif
