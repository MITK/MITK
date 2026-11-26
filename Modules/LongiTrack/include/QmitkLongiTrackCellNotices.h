/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackCellNotices_h
#define QmitkLongiTrackCellNotices_h

#include <MitkLongiTrackExports.h>

#include <QmitkLongiTrackCellNotice.h>

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>

#include <map>
#include <vector>

class QmitkMxNMultiWidget;
class QmitkRenderWindow;

/** \brief The notices and veils of one display's windows.
 *
 * A new layout rebuilds the cells, and the controller puts its notices
 * into the new ones; windows the display does not have are skipped.
 */
class MITKLONGITRACK_EXPORT QmitkLongiTrackCellNotices : public QObject
{
  Q_OBJECT

public:
  struct WindowNotice
  {
    /** The full window id of the cell, see QmitkMxNMultiWidget::GetRenderWindow(). */
    QString WindowId;

    QString Text;
    QColor Color;
    bool Veiled = false;

    bool operator==(const WindowNotice&) const = default;
  };

  explicit QmitkLongiTrackCellNotices(QmitkMxNMultiWidget* display, QObject* parent = nullptr);
  ~QmitkLongiTrackCellNotices() override;

  /** \brief The listed windows show their notice, every other window of the display none; an empty list clears the
   *  display. For input equal to the last, a window whose notice widget still lives in it does not change. */
  void SetNotices(const std::vector<WindowNotice>& notices);

  /** \brief The notice widget in the window, or null. Exposed for verification. */
  QmitkLongiTrackCellNotice* GetNoticeWidget(const QString& windowId) const;

private:
  QmitkRenderWindow* RenderWindowOf(const QString& windowId) const;

  /** \brief Puts the notices into the windows the display has now. */
  void Apply();

  QPointer<QmitkMxNMultiWidget> m_Display;
  std::vector<WindowNotice> m_Notices;
  std::map<QString, QPointer<QmitkLongiTrackCellNotice>> m_Widgets;
};

#endif
