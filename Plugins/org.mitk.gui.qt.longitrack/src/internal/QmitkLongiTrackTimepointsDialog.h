/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackTimepointsDialog_h
#define QmitkLongiTrackTimepointsDialog_h

#include <mitkLongiTrackSession.h>

#include <QDialog>
#include <QPointer>

#include <vector>

class QListWidget;
class QPushButton;

/** \brief Lists the active case's timepoints in chain order and offers to reorder and append them.
 *
 * The dialog only asks: whoever opens it changes the case on MoveRequested()
 * and AppendRequested(). It follows the case's changes and the session's
 * backend calls, and it closes when the case is closed.
 */
class QmitkLongiTrackTimepointsDialog : public QDialog
{
  Q_OBJECT

public:
  QmitkLongiTrackTimepointsDialog(mitk::LongiTrack::Session* session, QWidget* parent);

signals:
  /** \brief The user asks to move the timepoint one place earlier (-1) or later (+1). */
  void MoveRequested(std::size_t timepoint, int delta);

  void AppendRequested();

private:
  void Refresh();
  void RefreshButtons();

  QPointer<mitk::LongiTrack::Session> m_Session;
  QPointer<mitk::LongiTrack::Case> m_Case;

  /** The listed timepoints' images, so that the selection follows its timepoint through a reorder. */
  std::vector<mitk::DataNode::ConstPointer> m_Images;

  QListWidget* m_Timepoints;
  QPushButton* m_Up;
  QPushButton* m_Down;
  QPushButton* m_Append;
};

#endif
