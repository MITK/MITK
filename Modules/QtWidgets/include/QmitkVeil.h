/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkVeil_h
#define QmitkVeil_h

#include <MitkQtWidgetsExports.h>

class QPainter;
class QRect;

/**
 * \brief Paint the veil over 'area' that marks a window whose image is not
 *        what the window is asked to show.
 *
 * Grey and the same in both themes, so it marks the window whatever the image
 * and the palette under it. Strong at the edges, so a veiled window stands out
 * in a grid of windows; light in the middle, where the image stays readable.
 * Every window marked this way takes this veil, so that one look carries one
 * meaning. Leaves the painter's state as it found it.
 */
MITKQTWIDGETS_EXPORT void QmitkPaintVeil(QPainter& painter, const QRect& area);

#endif
