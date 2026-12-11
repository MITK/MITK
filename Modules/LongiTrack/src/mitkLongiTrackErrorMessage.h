/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackErrorMessage_h
#define mitkLongiTrackErrorMessage_h

#include <mitkException.h>
#include <mitkLog.h>
#include <mitkLongiTrackExceptions.h>
#include <mitkPythonWorker.h>

#include <itkMacro.h>

#include <exception>
#include <string>

namespace mitk::LongiTrack
{
  /** \brief What the exception tells the user: the description of an ITK exception, mitk::Exception included,
   *  without the source location its what() adds, otherwise what(). */
  inline std::string ToMessage(const std::exception& e)
  {
    if (const auto* itkException = dynamic_cast<const itk::ExceptionObject*>(&e))
      return itkException->GetDescription();

    return e.what();
  }

  /** \brief The message of a Python exception meant for the user: its description without the Python type in
   *  front. */
  inline std::string GetUserMessage(const PythonWorkerError& e)
  {
    const std::string description = e.GetDescription();
    const auto prefix = e.GetPythonType() + ": ";
    return 0 == description.rfind(prefix, 0) ? description.substr(prefix.size()) : description;
  }

  /** \brief The fallback for a Python exception the caller does not map: logs the traceback as a warning and
   *  throws Exception with the description, Python type included. */
  [[noreturn]] inline void ThrowClientFailure(const PythonWorkerError& e)
  {
    MITK_WARN << "The LongiTrack client failed:\n" << e.GetTraceback();
    mitkThrowException(Exception) << "The LongiTrack client failed: " << e.GetDescription();
  }
}

#endif
