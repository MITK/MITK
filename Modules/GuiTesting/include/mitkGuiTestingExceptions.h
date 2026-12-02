/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkGuiTestingExceptions_h
#define mitkGuiTestingExceptions_h

#include <mitkException.h>

#include <MitkGuiTestingExports.h>

namespace mitk
{
  /** \brief An id names no widget that is visible. */
  class MITKGUITESTING_EXPORT GuiWidgetNotFoundException : public Exception
  {
  public:
    mitkExceptionClassMacro(GuiWidgetNotFoundException, Exception);
  };

  /**
   * \brief The application does not take the input right now, as it would not
   *        take it from a user: the widget is disabled or covered, a dialog
   *        blocks it, or it has no such item.
   */
  class MITKGUITESTING_EXPORT GuiActionRefusedException : public Exception
  {
  public:
    mitkExceptionClassMacro(GuiActionRefusedException, Exception);
  };

  /** \brief The input makes no sense for the widget, like text for a number field. */
  class MITKGUITESTING_EXPORT GuiInvalidInputException : public Exception
  {
  public:
    mitkExceptionClassMacro(GuiInvalidInputException, Exception);
  };
}

#endif
