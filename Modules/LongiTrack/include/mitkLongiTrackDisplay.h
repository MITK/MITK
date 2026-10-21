/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackDisplay_h
#define mitkLongiTrackDisplay_h

#include <mitkLongiTrackCase.h>

#include <nlohmann/json.hpp>

#include <QString>

#include <vector>

class QmitkMxNMultiWidget;

namespace mitk::LongiTrack
{
  /** \brief The columns of the tracking editor: the active pair's baseline and follow-up. */
  enum class Column
  {
    Baseline,
    Followup
  };

  /** \brief The cells of a tracking column. */
  enum class CellRole
  {
    Axial,
    Sagittal,
    ThreeD
  };

  /** \brief The full window id of a tracking cell, "<widgetName>__bl_axial" and so on. */
  MITKLONGITRACK_EXPORT QString GetTrackingWindowId(const QString& widgetName, Column column, CellRole role);

  /** \brief The layout document of the tracking editor.
   *
   * Two columns of equal width, each with a large axial cell over a sagittal
   * and a 3D cell. Selection and crosshair are linked within a column, zoom
   * per role across the columns, windowing and colormap across the 2D cells.
   * The selection groups show no data on their own (select_all false);
   * BindColumns() decides what each cell shows.
   */
  MITKLONGITRACK_EXPORT nlohmann::json CreateTrackingLayout(const std::string& widgetName);

  /** \brief The cells that show one timepoint, and what they show besides its image and segmentation. */
  struct DisplayColumn
  {
    std::size_t Timepoint = 0;

    /** Every cell of the column. */
    std::vector<QString> WindowIds;

    /** The cell whose crosshair link the column's crosshair follows. */
    QString CrosshairWindowId;

    /** The 2D cells a jump centres on its point. */
    std::vector<QString> CentredWindowIds;

    /** The column's selection group, which carries the timepoint's display name. */
    std::string SelectionGroup;

    /** Nodes only this column shows, e.g. interaction point sets. */
    std::vector<DataNode*> ExtraNodes;
  };

  /** \brief The two columns of the tracking editor for a pair. */
  MITKLONGITRACK_EXPORT std::vector<DisplayColumn> GetTrackingColumns(const QString& widgetName, std::size_t pair);

  /** \brief Makes each column's cells show exactly their timepoint's image and segmentation, plus the column's extra nodes.
   *
   * The binding writes the renderer-specific "visible" of the case's nodes
   * and the extra nodes of all columns, for every cell of every column. It
   * does not go through the cells' selection model: switching a pair then
   * only flips properties, and a refit of a cell sees the same visibility as
   * its rendering. A cell rebuilt by ApplyLayout or a reopened editor has
   * lost these properties, so the binding must be repeated then.
   *
   * A column's 3D cells volume-render its image through the renderer-specific
   * "volumerendering". An image without transfer function gets the default
   * preset of mitk::TransferFunctionPresets on the node, as the Volume
   * Visualization view would give it.
   *
   * The nodes must already be in the data storage. A node that carries a
   * renderer-specific "visible" true when it is added would enter the cell's
   * selection model instead.
   *
   * Cells the widget does not have are skipped. Each column's selection
   * group gets the timepoint's label, see Case::GetTimepointLabel().
   */
  MITKLONGITRACK_EXPORT void BindColumns(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns);

  /** \brief Hides the case's nodes and the columns' extra nodes in every cell of the columns, e.g. before another case is bound. */
  MITKLONGITRACK_EXPORT void UnbindColumns(const Case& aCase, const std::vector<DisplayColumn>& columns);

  /** \brief Fits each cell of the column to what it shows. Puts the crosshair back on the plane's centre. */
  MITKLONGITRACK_EXPORT void ReinitColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column);

  /** \brief Puts the column's crosshair on the point and centres the column's cells on it, keeping their zoom.
   *
   * The 3D cells keep their orientation, too. Moving their cameras here
   * reaches no other cell: MxN relays only camera changes made by the
   * user, so the other column's 3D cell stays on its own point.
   *
   * The crosshair is set through the editor's interaction event handler,
   * with the column's crosshair cell as sender, so it reaches exactly the
   * cells crosshair-linked to that cell. QmitkMxNMultiWidget::SetSelectedPosition()
   * would not do: without a window id it moves every cell of the editor to one
   * world point, although each column shows another timepoint, and with an id
   * it bypasses the links.
   *
   * Call it after any reinit, which would put the crosshair back on the
   * plane's centre.
   */
  MITKLONGITRACK_EXPORT void JumpColumn(QmitkMxNMultiWidget* widget, const DisplayColumn& column, const Point3D& point);

  /** \brief Jumps each column to the lesion's point on its timepoint; a column whose timepoint has none stays where it is. */
  MITKLONGITRACK_EXPORT void JumpToLesion(QmitkMxNMultiWidget* widget, const Case& aCase, const std::vector<DisplayColumn>& columns,
    const LesionUID& lesion);

  /** \brief Makes the lesion's label the active label of every timepoint's segmentation that has it.
   *
   * The multi-label mapper outlines the active label, so the lesion's masks
   * stand out in every display. The active label is state of the
   * segmentation: changing it counts as a change of the case.
   */
  MITKLONGITRACK_EXPORT void ActivateLesionLabels(const Case& aCase, const LesionUID& lesion);

  /** \brief The full window id of an exploration cell, "<widgetName>__tp<k>", with k counted from 1. */
  MITKLONGITRACK_EXPORT QString GetExplorationWindowId(const QString& widgetName, std::size_t timepoint);

  /** \brief The layout document of the exploration editor.
   *
   * One axial cell per timepoint in chain order, at most four per row,
   * spread evenly over the rows: 5 timepoints give 3 + 2, 7 give 4 + 3.
   * Selection and crosshair are linked per cell only, and its selection
   * group shows no data on its own (select_all false). Zoom, windowing and
   * colormap are linked across all cells; slice, orientation and pan are
   * not.
   */
  MITKLONGITRACK_EXPORT nlohmann::json CreateExplorationLayout(const std::string& widgetName, std::size_t numberOfTimepoints);

  /** \brief One column per timepoint of the exploration editor, each a single cell, without extra nodes. */
  MITKLONGITRACK_EXPORT std::vector<DisplayColumn> GetExplorationColumns(const QString& widgetName, std::size_t numberOfTimepoints);
}

#endif
