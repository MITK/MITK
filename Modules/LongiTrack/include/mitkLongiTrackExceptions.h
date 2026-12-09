/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackExceptions_h
#define mitkLongiTrackExceptions_h

#include <mitkExceptionMacro.h>

#include <MitkLongiTrackExports.h>

namespace mitk::LongiTrack
{
  /** \brief Base of all errors raised by the LongiTrack module. */
  class MITKLONGITRACK_EXPORT Exception : public mitk::Exception
  {
  public:
    mitkExceptionClassMacro(Exception, mitk::Exception);
  };

  /** \brief A scan file's voxel grid differs from the segmentation a mask is
   *  meant for, so voxel indices of the one do not address the other. */
  class MITKLONGITRACK_EXPORT GridMismatchException : public Exception
  {
  public:
    mitkExceptionClassMacro(GridMismatchException, Exception);
  };

  /** \brief Images or a task list do not form a valid case. */
  class MITKLONGITRACK_EXPORT InvalidCaseException : public Exception
  {
  public:
    mitkExceptionClassMacro(InvalidCaseException, Exception);
  };

  /** \brief An action does not apply to a lesion in its current state. */
  class MITKLONGITRACK_EXPORT InvalidActionException : public Exception
  {
  public:
    mitkExceptionClassMacro(InvalidActionException, Exception);
  };

  /** \brief A segmentation the call's results belong to was replaced from outside while the call ran. */
  class MITKLONGITRACK_EXPORT SegmentationReplacedException : public InvalidActionException
  {
  public:
    mitkExceptionClassMacro(SegmentationReplacedException, InvalidActionException);
  };

  /** \brief An action would change the case while a backend call runs. */
  class MITKLONGITRACK_EXPORT CaseBusyException : public Exception
  {
  public:
    mitkExceptionClassMacro(CaseBusyException, Exception);
  };

  /** \brief A key of the requested name already exists in the client tooling's identity folder. */
  class MITKLONGITRACK_EXPORT RemoteIdentityExistsException : public Exception
  {
  public:
    mitkExceptionClassMacro(RemoteIdentityExistsException, Exception);
  };
}

#endif
