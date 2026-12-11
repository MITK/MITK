/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackViewSwitch_h
#define QmitkLongiTrackViewSwitch_h

#include <QWidget>

/** \brief Two segments, Tracking and Exploration, that switch between the LongiTrack views.
 *
 * The segment of the view that holds the switch stays checked and works like
 * the active tab: clicking it does nothing. Clicking the other segment asks
 * for the other view; opening it is up to the receiver.
 */
class QmitkLongiTrackViewSwitch : public QWidget
{
  Q_OBJECT

public:
  enum class View
  {
    Tracking,
    Exploration
  };

  /** \brief \a current is the view that holds the switch. */
  explicit QmitkLongiTrackViewSwitch(View current, QWidget* parent = nullptr);

signals:
  void OtherViewRequested();
};

#endif
