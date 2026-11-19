/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMxNSyncDimension_h
#define QmitkMxNSyncDimension_h

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/**
 * \brief Synchronization dimensions a cell of the MxN editor can link
 *        per-group via the layout document's `links.<dim>` keys.
 *
 * The `selection` and `time` keys have no dimension. Selection predates the
 * per-dimension model, has its own engine (QmitkSynchronizedWidgetConnector),
 * and is handled by dedicated code paths. Time is a key of the document only:
 * every window follows the application's time, so `time` names the reserved
 * group 'global' and the engine keeps no link for it.
 *
 * Geometry is not a dimension either. Which cells share a geometry follows
 * from their slice and orientation links to named groups (see
 * QmitkMxNMultiWidget::ReinitSyncGroupGeometry). The reserved group 'global'
 * ties no geometries: it is a world point that every window following the
 * application's position shows on its own geometry.
 */
enum class QmitkMxNSyncDimension
{
  Pan,
  Zoom,
  Slice,
  Crosshair,
  Orientation,
  Windowing,
  Lut
};

inline constexpr std::array<QmitkMxNSyncDimension, 7> QmitkMxNAllSyncDimensions{
  QmitkMxNSyncDimension::Pan,       QmitkMxNSyncDimension::Zoom,      QmitkMxNSyncDimension::Slice,
  QmitkMxNSyncDimension::Crosshair, QmitkMxNSyncDimension::Orientation,
  QmitkMxNSyncDimension::Windowing, QmitkMxNSyncDimension::Lut
};

/**
 * \brief The id of the reserved group whose members follow the application's
 *        value (its time, for example) instead of a value of their own.
 *
 * The group always exists, takes no entry in a layout's `groups` dict, and is
 * reserved in every spelling: no user group may be named "Global" or "GLOBAL".
 */
inline constexpr const char* QmitkMxNGlobalGroupId = "global";

/**
 * \brief The axes the MxN synchronization surfaces present (barcodes, group-card
 *        strips, the advanced matrix, sync peek plates), in slot order: three
 *        families of three - View (how the window looks at its data:
 *        orientation, pan, zoom), Position (where in the data: slice, time,
 *        crosshair) and Content (what is shown and how: selection, windowing,
 *        LUT).
 *
 * The order is presentation only; the layout document addresses links by key.
 * Selection and Time have no QmitkMxNSyncDimension: selection has its own
 * engine, and every window follows the application's time through the
 * reserved group 'global' until time groups other than 'global' exist, so
 * there is nothing to store.
 */
enum class QmitkMxNSyncAxis
{
  Orientation,
  Pan,
  Zoom,
  Slice,
  Time,
  Crosshair,
  Selection,
  Windowing,
  Lut
};

inline constexpr std::array<QmitkMxNSyncAxis, 9> QmitkMxNAllSyncAxes{
  QmitkMxNSyncAxis::Orientation, QmitkMxNSyncAxis::Pan,       QmitkMxNSyncAxis::Zoom,
  QmitkMxNSyncAxis::Slice,       QmitkMxNSyncAxis::Time,      QmitkMxNSyncAxis::Crosshair,
  QmitkMxNSyncAxis::Selection,   QmitkMxNSyncAxis::Windowing, QmitkMxNSyncAxis::Lut
};

inline constexpr int QmitkMxNSyncAxisCount = static_cast<int>(QmitkMxNAllSyncAxes.size());

static_assert([] {
                for (std::size_t i = 0; i < QmitkMxNAllSyncAxes.size(); ++i)
                {
                  if (static_cast<std::size_t>(QmitkMxNAllSyncAxes[i]) != i)
                  {
                    return false;
                  }
                }
                return true;
              }(),
              "QmitkMxNAllSyncAxes must follow the QmitkMxNSyncAxis declaration order: a slot is its enum value");

/** \brief The axis's position on the synchronization surfaces. */
inline constexpr int QmitkMxNSyncAxisToSlot(QmitkMxNSyncAxis axis)
{
  return static_cast<int>(axis);
}

/** \brief The axis at a surface position; empty outside [0, QmitkMxNSyncAxisCount). */
inline constexpr std::optional<QmitkMxNSyncAxis> QmitkMxNSyncAxisFromSlot(int slot)
{
  if (slot < 0 || slot >= QmitkMxNSyncAxisCount)
  {
    return std::nullopt;
  }
  return QmitkMxNAllSyncAxes[static_cast<std::size_t>(slot)];
}

/** \brief The dimension an axis synchronizes; empty for Selection and Time. */
inline constexpr std::optional<QmitkMxNSyncDimension> QmitkMxNSyncAxisDimension(QmitkMxNSyncAxis axis)
{
  switch (axis)
  {
    case QmitkMxNSyncAxis::Orientation: return QmitkMxNSyncDimension::Orientation;
    case QmitkMxNSyncAxis::Pan:         return QmitkMxNSyncDimension::Pan;
    case QmitkMxNSyncAxis::Zoom:        return QmitkMxNSyncDimension::Zoom;
    case QmitkMxNSyncAxis::Slice:       return QmitkMxNSyncDimension::Slice;
    case QmitkMxNSyncAxis::Crosshair:   return QmitkMxNSyncDimension::Crosshair;
    case QmitkMxNSyncAxis::Windowing:   return QmitkMxNSyncDimension::Windowing;
    case QmitkMxNSyncAxis::Lut:         return QmitkMxNSyncDimension::Lut;
    case QmitkMxNSyncAxis::Time:
    case QmitkMxNSyncAxis::Selection:   return std::nullopt;
  }
  return std::nullopt;
}

/** \brief The axis presenting a dimension. */
inline constexpr QmitkMxNSyncAxis QmitkMxNSyncAxisOf(QmitkMxNSyncDimension dimension)
{
  switch (dimension)
  {
    case QmitkMxNSyncDimension::Pan:         return QmitkMxNSyncAxis::Pan;
    case QmitkMxNSyncDimension::Zoom:        return QmitkMxNSyncAxis::Zoom;
    case QmitkMxNSyncDimension::Slice:       return QmitkMxNSyncAxis::Slice;
    case QmitkMxNSyncDimension::Crosshair:   return QmitkMxNSyncAxis::Crosshair;
    case QmitkMxNSyncDimension::Orientation: return QmitkMxNSyncAxis::Orientation;
    case QmitkMxNSyncDimension::Windowing:   return QmitkMxNSyncAxis::Windowing;
    case QmitkMxNSyncDimension::Lut:         return QmitkMxNSyncAxis::Lut;
  }
  return QmitkMxNSyncAxis::Pan;
}

/**
 * \brief The axis's `links` key in the v3 layout document ("time", "selection", ...): the one key
 *        table, which serialization, parsing and messages use.
 */
inline const char* QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxis axis)
{
  switch (axis)
  {
    case QmitkMxNSyncAxis::Orientation: return "orientation";
    case QmitkMxNSyncAxis::Pan:         return "pan";
    case QmitkMxNSyncAxis::Zoom:        return "zoom";
    case QmitkMxNSyncAxis::Slice:       return "slice";
    case QmitkMxNSyncAxis::Time:        return "time";
    case QmitkMxNSyncAxis::Crosshair:   return "crosshair";
    case QmitkMxNSyncAxis::Selection:   return "selection";
    case QmitkMxNSyncAxis::Windowing:   return "windowing";
    case QmitkMxNSyncAxis::Lut:         return "lut";
  }
  return "";
}

/** \brief Parse a v3 `links` key; empty for an unknown key. */
inline std::optional<QmitkMxNSyncAxis> QmitkMxNSyncAxisFromLinkKey(std::string_view key)
{
  for (const auto axis : QmitkMxNAllSyncAxes)
  {
    if (key == QmitkMxNSyncAxisToLinkKey(axis))
    {
      return axis;
    }
  }
  return std::nullopt;
}

/** \brief The dimension's `links` key in the v3 layout document. */
inline const char* QmitkMxNSyncDimensionToLinkKey(QmitkMxNSyncDimension dimension)
{
  return QmitkMxNSyncAxisToLinkKey(QmitkMxNSyncAxisOf(dimension));
}

/**
 * \brief Parse a v3 `links` key; empty for "selection" and "time", which have
 *        no dimension, and for unknown keys. Callers that reject unknown keys
 *        handle "selection" and "time" first.
 */
inline std::optional<QmitkMxNSyncDimension> QmitkMxNSyncDimensionFromLinkKey(std::string_view key)
{
  const auto axis = QmitkMxNSyncAxisFromLinkKey(key);
  return axis.has_value() ? QmitkMxNSyncAxisDimension(*axis) : std::nullopt;
}

/**
 * \brief Whether links on 'axis' may target the reserved group 'global': Time, Slice and Crosshair,
 *        the axes of the application's position and time; never Orientation, Pan or Zoom.
 *
 * The loader and the engine API refuse 'global' on every other axis, and the layout editor strikes
 * those axes through on the group's card. A stored link names the group by its canonical id
 * QmitkMxNGlobalGroupId, whatever spelling it was given; the group takes no palette entry, no entry
 * in a layout's `groups`, and is not listed by QmitkMxNMultiWidget::GetSyncGroupInfos.
 */
inline constexpr bool QmitkMxNSyncAxisAcceptsGlobal(QmitkMxNSyncAxis axis)
{
  return QmitkMxNSyncAxis::Time == axis || QmitkMxNSyncAxis::Slice == axis || QmitkMxNSyncAxis::Crosshair == axis;
}

/**
 * \brief Whether a window rests on the reserved group 'global' on 'dimension': slice and crosshair.
 *
 * A new window links these dimensions to 'global', and a tie it drops to another group on them
 * (leaving the group, joining one with Replace, the group's axis switched off or the group
 * deleted) falls back there. On windowing and LUT a dropped tie falls back to the editor's default
 * group, where a new window links them; on pan, zoom and orientation it unlinks. An explicit
 * unlink (QmitkMxNMultiWidget::ClearSyncLink) still makes a window a group of one.
 */
inline constexpr bool QmitkMxNSyncDimensionRestsOnGlobal(QmitkMxNSyncDimension dimension)
{
  return QmitkMxNSyncDimension::Slice == dimension || QmitkMxNSyncDimension::Crosshair == dimension;
}

#endif
