/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNAxisGlyph_h
#define QmitkMxNAxisGlyph_h

#include <MitkQtWidgetsExports.h>

#include <QmitkMxNSyncDimension.h>

#include <QColor>
#include <QRectF>
#include <QtGlobal>

class QPainter;
class QPixmap;

/**
 * \brief The axis's display name, untranslated: callers pass it through tr(),
 *        so every surface names an axis alike.
 */
inline const char* QmitkMxNSyncAxisLabel(QmitkMxNSyncAxis axis)
{
  switch (axis)
  {
    case QmitkMxNSyncAxis::Orientation: return "Orientation";
    case QmitkMxNSyncAxis::Pan:         return "Pan";
    case QmitkMxNSyncAxis::Zoom:        return "Zoom";
    case QmitkMxNSyncAxis::Slice:       return "Slice";
    case QmitkMxNSyncAxis::Time:        return "Time";
    case QmitkMxNSyncAxis::Crosshair:   return "Crosshair";
    case QmitkMxNSyncAxis::Selection:   return "Data selection";
    case QmitkMxNSyncAxis::Windowing:   return "Windowing";
    case QmitkMxNSyncAxis::Lut:         return "LUT";
  }
  return "";
}

/** \brief Readable text ink on a fill in 'hue', for every surface that fills
 *         with a group's colour. */
MITKQTWIDGETS_EXPORT QColor QmitkMxNInkFor(const QColor& hue);

/**
 * \brief The opacity, relative to its resting one, at which a synchronization
 *        surface draws its other elements while some of them are highlighted.
 *
 * Fading the rest works for every group colour, where brightening or framing
 * the highlighted elements in white fails on light hues. A group's own linked
 * and unlinked looks keep their order when both fade.
 */
inline constexpr qreal QmitkMxNHighlightFade = 0.35;

/**
 * \brief Render the glyph that presents 'axis' on every surface, recolored to
 *        'color', as a 'sizePx' square pixmap (device pixels) carrying
 *        'devicePixelRatio'.
 *
 * The glyphs are embedded SVG resources whose placeholder color (`#00ff00`,
 * the same convention QmitkIconTheme uses) is swapped for 'color' at load,
 * so a glyph can take any foreground (a group hue, a grayed decoupled state)
 * and stay crisp at any size. Returns a null pixmap if the resource is missing.
 */
MITKQTWIDGETS_EXPORT QPixmap QmitkMxNRenderAxisGlyph(QmitkMxNSyncAxis axis, const QColor& color, int sizePx,
                                                     qreal devicePixelRatio = 1.0);

/**
 * \brief Render the glyph of 'axis' as a sticker: the glyph in 'color' at
 *        'sizePx' (device pixels), outlined by a dark inner and a white outer
 *        ring - a glyph lifted to the front of whatever it overlaps.
 *
 * The rings grow outward, so the pixmap is larger than the glyph by
 * QmitkMxNAxisGlyphStickerMargin(sizePx) on every side; draw it centred on
 * where the plain glyph would go. The pixmap already carries
 * 'devicePixelRatio'. Glyph and rings form one composite, so painting it at
 * reduced opacity fades the sticker as a whole rather than letting the rings
 * show through the glyph. Returns a null pixmap if the resource is missing.
 */
MITKQTWIDGETS_EXPORT QPixmap QmitkMxNRenderAxisGlyphSticker(QmitkMxNSyncAxis axis,
                                                            const QColor& color,
                                                            int sizePx,
                                                            qreal devicePixelRatio);

/** \brief The device pixels a sticker of 'sizePx' extends past its glyph on
 *         each side. */
MITKQTWIDGETS_EXPORT int QmitkMxNAxisGlyphStickerMargin(int sizePx);

/**
 * \brief The red that marks what a window cannot show of its groups' values:
 *        the warning badges, the warning stack and a parked slice. Saturated,
 *        so it reads apart from every group hue, the rose among them.
 */
MITKQTWIDGETS_EXPORT QColor QmitkMxNWarningColor();

/**
 * \brief Where the warning badge of a glyph drawn at 'glyph' goes: a disc in
 *        its upper-right corner, sized for the resting glyph box
 *        'restingBox', so it keeps its size on an enlarged glyph. The
 *        lower-right corner is the offset's.
 */
MITKQTWIDGETS_EXPORT QRectF QmitkMxNWarningBadgeRect(const QRectF& glyph, qreal restingBox);

/** \brief Paint a warning badge into 'badge' (see QmitkMxNWarningBadgeRect). */
MITKQTWIDGETS_EXPORT void QmitkMxNPaintWarningBadge(QPainter& painter, const QRectF& badge);

#endif
