/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkMAPAlgorithmLoader.h"

#include <mitkExceptionMacro.h>

#include <mapDeploymentDLLAccess.h>

mitk::LoadedMAPAlgorithm mitk::LoadMAPAlgorithm(const std::string& libraryPath, ::map::deployment::DLLHandle* openLibrary)
{
  LoadedMAPAlgorithm result;
  result.m_Library = openLibrary;

  try
  {
    if (result.m_Library.IsNull())
      result.m_Library = ::map::deployment::openDeploymentDLL(libraryPath);

    result.m_Algorithm = ::map::deployment::getRegistrationAlgorithm(result.m_Library);
  }
  catch (const itk::ExceptionObject& e)
  {
    // The description only: what() leads with the source file of the throwing code.
    mitkThrow() << "Cannot load algorithm from " << libraryPath << ". Details: " << e.GetDescription();
  }
  catch (const std::exception& e)
  {
    mitkThrow() << "Cannot load algorithm from " << libraryPath << ". Details: " << e.what();
  }

  if (result.m_Algorithm.IsNull())
    mitkThrow() << "Cannot load algorithm from " << libraryPath << ". The library gives no algorithm.";

  return result;
}
