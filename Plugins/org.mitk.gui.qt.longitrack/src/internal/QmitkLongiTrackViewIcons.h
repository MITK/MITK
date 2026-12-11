/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackViewIcons_h
#define QmitkLongiTrackViewIcons_h

#include <QIcon>

#include <string>

/** \brief The icons of the LongiTrack views, for controls that stand for a view. */
namespace QmitkLongiTrackViewIcons
{
  /** \brief The icon that plugin.xml declares for the view with the ID, the one its tab shows, themed.
   *
   * \throws mitk::Exception if no view with the ID is registered.
   */
  QIcon Get(const std::string& viewId);
}

#endif
