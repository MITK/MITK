/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackWorkerModule_h
#define mitkLongiTrackWorkerModule_h

#include <mitkFileSystem.h>
#include <mitkPythonWorker.h>

#include <string>

namespace mitk::LongiTrack
{
  /** \brief longitrack_worker.py, from the resources of MitkLongiTrack.
   *  \throw mitk::Exception if the resource is missing. */
  PythonWorker::Module ReadWorkerModule();

  /** \brief A path as the worker receives it: UTF-8, whatever the system's code page. */
  std::string ToUtf8(const fs::path& path);

  /** \brief A path the worker returned: from UTF-8, whatever the process's code page. */
  fs::path FromUtf8(const std::string& text);
}

#endif
