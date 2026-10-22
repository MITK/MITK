/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackDecisionPlate_h
#define QmitkLongiTrackDecisionPlate_h

#include <MitkLongiTrackExports.h>

#include <mitkLongiTrackPairOverview.h>

#include <mitkPoint.h>

#include <vtkSmartPointer.h>

#include <QColor>
#include <QDeadlineTimer>
#include <QKeySequence>
#include <QPointer>
#include <QWidget>

#include <optional>
#include <vector>

class QmitkRenderWindow;
class QVariantAnimation;
class vtkObject;
class vtkRenderWindow;

/** \brief The decisions on the focused lesion's point, shown beside the point in a 2D cell of the tracking display.
 *
 * The plate is a child of the cell's render window, so the cell's viewport
 * furniture stays above it. It keeps clear of the window's edges, where that
 * furniture lives, and follows the point on every render of the window:
 * zoom, pan and slice changes move it with the point.
 *
 * Where it stands is its form:
 * - Panel: while the point is drawn, beside it; without a point, in the
 *   window's top left corner. Each option shows its key, the glyph of the
 *   state it leads to, and its label.
 * - Compact: where the panel does not fit, a row of the options' keys and
 *   glyphs, with the labels in their tooltips.
 * - Chip: while the point is on another slice or outside the view, a small
 *   note where it would be; a click asks to return to it.
 * - Hidden: when it fits nowhere.
 *
 * While the user drags in the window the plate is hidden, whatever its form.
 *
 * A click on the plate never reaches the render window. The wheel does, so
 * scrolling over the plate still changes the slice. A ghosted plate lets
 * every click through.
 */
class MITKLONGITRACK_EXPORT QmitkLongiTrackDecisionPlate : public QWidget
{
  Q_OBJECT

public:
  struct Option
  {
    mitk::LongiTrack::LesionAction Action;
    QString Label;
    QKeySequence Key;
  };

  enum class Form
  {
    Hidden,
    Panel,
    Compact,
    Chip
  };

  /** \param renderWindow The 2D cell's render window; also the parent. */
  explicit QmitkLongiTrackDecisionPlate(QmitkRenderWindow* renderWindow);
  ~QmitkLongiTrackDecisionPlate() override;

  /** \brief What the plate offers: the lesion's name and colour, the title, the options, and the note under them. */
  void SetDecision(const QString& lesion, const QColor& color, const QString& title, const std::vector<Option>& options,
    const QString& note);

  /** \brief The point the plate stays beside, and the distance from the plane within which it is drawn, in mm. */
  void SetAnchor(const std::optional<mitk::Point3D>& point, double visibleDistance);

  /** \brief Clicks do nothing before the deadline. */
  void SetDisarmedUntil(const QDeadlineTimer& deadline);

  void SetShown(bool shown);

  /** \brief The key of each option fades in while the keys act. */
  void SetKeysActive(bool active);

  /** \brief A ghosted plate is painted at the opacity and lets every click through; at opacity 0 it is hidden. */
  void SetGhosted(bool ghosted, double opacity);

  /** \brief The expanded navigator takes more of the window's bottom edge. */
  void SetNavigatorExpanded(bool expanded);

  Form GetForm() const;

  /** \brief Whether the form offers the options, Panel or Compact. */
  bool OffersOptions() const;

  bool AreKeysActive() const;
  bool IsGhosted() const;

  /** \brief The option's row, or in the compact form its cell, in the plate's coordinates. Exposed for verification. */
  QRect GetOptionRect(std::size_t index) const;

signals:
  void OptionTriggered(mitk::LongiTrack::LesionAction action);

  /** \brief The chip was clicked: the display should show the point again. */
  void ReturnRequested();

  void FormChanged(Form form);

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  bool event(QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;

private:
  void ScheduleUpdate();
  void UpdatePlacement();
  void UpdateVisibility();
  QSize PanelSize() const;
  QSize CompactSize() const;
  QSize ChipSize() const;
  int RowHeight() const;
  int TitleHeight() const;
  int KeyWidth() const;
  int CompactCellWidth() const;
  int CompactNameWidth() const;

  /** \brief The option under the position, -1 for none; the whole chip counts as one. */
  int RowAt(const QPoint& position) const;
  bool IsArmed() const;
  void Trigger(int index);
  void PaintSwatchAndText(QPainter& painter, const QRect& line, const QString& text) const;
  void PaintKeyAndGlyph(QPainter& painter, const QRect& cell, const Option& option, qreal opacity) const;

  static void OnRenderEnd(vtkObject* caller, unsigned long eventId, void* clientData, void* callData);

  QmitkRenderWindow* m_RenderWindow;
  vtkSmartPointer<vtkRenderWindow> m_VtkRenderWindow;
  unsigned long m_ObserverTag = 0;
  bool m_UpdatePending = false;

  QString m_Lesion;
  QColor m_Color;
  QString m_Title;
  std::vector<Option> m_Options;
  QString m_Note;
  QDeadlineTimer m_DisarmedUntil;

  std::optional<mitk::Point3D> m_Point;
  double m_VisibleDistance = 0.0;
  bool m_NavigatorExpanded = false;

  Form m_Form = Form::Hidden;
  QString m_ChipText;
  bool m_Shown = false;
  bool m_Dragging = false;
  bool m_ButtonDown = false;
  bool m_Ghosted = false;
  double m_GhostOpacity = 1.0;
  bool m_KeysActive = false;
  qreal m_KeyOpacity = 0.0;
  QPointer<QVariantAnimation> m_KeyFade;
  int m_Hover = -1;
  int m_Pressed = -1;
};

#endif
