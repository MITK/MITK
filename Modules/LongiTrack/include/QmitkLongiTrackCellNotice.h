/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkLongiTrackCellNotice_h
#define QmitkLongiTrackCellNotice_h

#include <MitkLongiTrackExports.h>

#include <QColor>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QWidget>

class QmitkRenderWindow;

/** \brief What a display window shows instead of the focused lesion, or why the window takes no prompts: a veil over
 *  the window, a notice in its top left corner, or both.
 *
 * A child of the window's render window, so the cell's viewport furniture
 * stays above it. It lets every mouse event through to the render window
 * and never takes the focus. The veil is strongest at the window's edges.
 * The notice stands where a docked decision plate stands, laid out like it,
 * but in the colours of an info card: the plate's highlighted border marks
 * what takes clicks. Its text breaks where it has line breaks and wraps at
 * the width a docked plate may take; it never widens past the window.
 */
class MITKLONGITRACK_EXPORT QmitkLongiTrackCellNotice : public QWidget
{
  Q_OBJECT

public:
  /** \param renderWindow The cell's render window; also the parent. */
  explicit QmitkLongiTrackCellNotice(QmitkRenderWindow* renderWindow);

  /** \brief The notice's text and the swatch's colour; an empty text shows no notice, an invalid colour no swatch. */
  void SetNotice(const QString& text, const QColor& color);

  void SetVeiled(bool veiled);
  bool IsVeiled() const;

  /** \brief The notice's box in the render window's coordinates; empty without text. Exposed for verification. */
  QRect GetNoticeRect() const;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void changeEvent(QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;

private:
  /** \brief The text's lines, wrapped at the width of the notice's box. */
  QStringList Lines() const;

  /** \brief The width the text of a line may take. */
  int TextWidth() const;

  /** \brief Where the text of every line starts, from the box's padding: after the swatch, or at once without one. */
  int TextIndent(const QFontMetrics& metrics) const;

  void UpdateGeometry();

  QmitkRenderWindow* m_RenderWindow;
  QString m_Text;
  QColor m_Color;
  bool m_Veiled = false;
};

#endif
