/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkSelectedPositionScope_h
#define mitkSelectedPositionScope_h

#include <MitkCoreExports.h>
#include <mitkExceptionMacro.h>

#include <string>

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
    Global,       /**< the application's global position (mitk::GlobalPosition): every window that follows it, in every editor */
    AllWindows    /**< every window of this editor, whatever its groups. If one of them is in the
                       global group, the global position moves, and with it every window that
                       follows it, in every editor. */
  };

  /**
   * \brief Check that a selected-position call names a window exactly when its scope needs one:
   *        'windowId' is given for Window and empty for every other scope.
   *
   * It checks only the pairing; whether the render window part has the window is the caller's
   * question (UnknownRenderWindowException).
   *
   * \throws mitk::Exception for a Window call without a window id, or another scope with one.
   */
  MITKCORE_EXPORT void CheckSelectedPositionWindowId(SelectedPositionScope scope, const std::string& windowId);

  /** \brief A selected-position call named a window the render window part doesn't have. */
  class MITKCORE_EXPORT UnknownRenderWindowException : public Exception
  {
  public:
    mitkExceptionClassMacro(UnknownRenderWindowException, Exception);
    ~UnknownRenderWindowException() override;
  };

  /**
   * \brief A selected-position call found no window to serve its scope right now: the render
   *        window part has no multi widget, or no active window while its layout is rebuilt.
   */
  class MITKCORE_EXPORT NoRenderWindowException : public Exception
  {
  public:
    mitkExceptionClassMacro(NoRenderWindowException, Exception);
    ~NoRenderWindowException() override;
  };
}

#endif
