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
}

#endif
