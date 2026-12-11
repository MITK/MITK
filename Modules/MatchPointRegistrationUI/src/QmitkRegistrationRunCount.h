/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRegistrationRunCount_h
#define QmitkRegistrationRunCount_h

/**
 * \brief Counts the live registration runs of this process, as
 *        QmitkRegistrationJob::GetLiveRunCount() reports them.
 *
 * QmitkRegistrationJob and QmitkFramesRegistrationJob increase the count when
 * they are constructed and decrease it when they are deleted.
 */
namespace QmitkRegistrationRunCount
{
  void Increase();
  void Decrease();
}

#endif
