/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackClientInstall_h
#define QmitkLongiTrackClientInstall_h

#include <mitkLongiTrackClient.h>

#include <QString>

class QWidget;

/** \brief Installs, updates and removes the environment of the LongiTrack backend client, asking the user where needed. */
namespace QmitkLongiTrackClientInstall
{
  /** \brief Installs the client into a new environment; true if it was installed. */
  bool Install(QWidget* parent);

  /** \brief Replaces the environment with a fresh install of the packages this build pins, after asking.
   *
   * Disconnects LongiTrack first. Refuses while a backend call runs, or while the environment is in use otherwise.
   * True if the client was installed anew.
   */
  bool Update(QWidget* parent, const mitk::LongiTrack::ClientStatus& status);

  /** \brief Removes the environment, after asking, and disconnects LongiTrack first. Refuses while a backend call runs,
   *  or while the environment is in use otherwise. True if it was removed. */
  bool Uninstall(QWidget* parent);

  /** \brief What a plate says about the client; empty if it is installed. */
  QString DescribeStatus(const mitk::LongiTrack::ClientStatus& status);
}

#endif
