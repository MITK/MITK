/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackDisplays_h
#define QmitkLongiTrackDisplays_h

#include <QString>

namespace berry
{
  struct IWorkbenchPage;
}

class QmitkMxNMultiWidget;

/** \brief Opening and finding the LongiTrack displays, the plugin's MxN editors. */
namespace QmitkLongiTrackDisplays
{
  /** \brief The multi widget of the open editor with the ID, or nullptr if none is open or it shows its error panel. */
  QmitkMxNMultiWidget* Find(berry::IWorkbenchPage* page, const QString& editorId);

  /** \brief Opens the editor with the ID on the active data storage, or brings the open one to the front.
   *
   * The editor is not activated, so the keyboard focus stays where it is.
   *
   * \return The editor's multi widget, or nullptr if the editor shows its error panel.
   * \throws mitk::Exception if the editor cannot be opened.
   */
  QmitkMxNMultiWidget* Show(berry::IWorkbenchPage* page, const QString& editorId);

  /** \brief Whether the editor with the ID is open and not hidden behind another editor. */
  bool IsShown(berry::IWorkbenchPage* page, const QString& editorId);
}

#endif
