/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkSingleNodeSelectionWidget_h
#define QmitkSingleNodeSelectionWidget_h

#include <MitkQtWidgetsExports.h>

#include <mitkDataStorage.h>
#include <mitkWeakPointer.h>
#include <mitkNodePredicateBase.h>

#include <QmitkAbstractNodeSelectionWidget.h>
#include <QmitkNodeSelectionButton.h>
#include <memory>

class QmitkAbstractDataStorageModel;

namespace Ui { class QmitkSingleNodeSelectionWidget; }

/**
* \class QmitkSingleNodeSelectionWidget
* \brief Widget that represents a node selection of (max) one node. It acts like a button. Clicking on it
*        allows to change the selection.
*
* \remark This class provides a public function 'SetAutoSelectNewNodes' that can be used to enable
*         the auto selection mode (default is false).
*         The initial auto selection is emitted via the base-class Q_SIGNAL 'CurrentSelectionChanged'
*         by whichever call completes the configuration: 'SetAutoSelectNewNodes', 'SetDataStorage'
*         or 'SetNodePredicate'. Connect a receiving slot before that call, if the initial valid
*         auto selection should not get lost.
*/
class MITKQTWIDGETS_EXPORT QmitkSingleNodeSelectionWidget : public QmitkAbstractNodeSelectionWidget
{
  Q_OBJECT

public:
  explicit QmitkSingleNodeSelectionWidget(QWidget* parent = nullptr);
  ~QmitkSingleNodeSelectionWidget() override;

  mitk::DataNode::Pointer GetSelectedNode() const;
  bool GetAutoSelectNewNodes() const;

  using NodeList = QmitkAbstractNodeSelectionWidget::NodeList;

public Q_SLOTS:
  void SetCurrentSelectedNode(mitk::DataNode* selectedNode);

  /**
  * Sets the auto selection mode (default is false).
  * If auto select is true and the following conditions are fulfilled, the widget will
  * select a node automatically from the data storage:
  *  - a data storage is set
  *  - data storage contains at least one node that matches the given predicate
  *  - no selection is set
  * A selection emptied with the clear button stays empty until a matching node is added,
  * which is then selected.
  *
  * \remark Enabling the auto selection mode by calling 'SetAutoSelectNewNodes(true)'
  *         will directly emit a 'QmitkSingleNodeSelectionWidget::CurrentSelectionChanged' Q_SIGNAL
  *         if a valid auto selection was made. While auto selection is enabled, the same applies to
  *         'SetDataStorage' and 'SetNodePredicate'.
  *         If this initial emission should not get lost, connect the
  *         'QmitkSingleNodeSelectionWidget::CurrentSelectionChanged' Q_SIGNAL to a receiving function
  *         before any of these calls.
  */
  void SetAutoSelectNewNodes(bool autoSelect);

protected Q_SLOTS:
  virtual void OnClearSelection();

protected:
  void ReviseSelectionChanged(const NodeList& oldInternalSelection, NodeList& newInternalSelection) override;

  bool eventFilter(QObject *obj, QEvent *ev) override;
  void EditSelection();
  void UpdateInfo() override;

  void OnDataStorageChanged() override;
  void OnNodeAddedToStorage(const mitk::DataNode* node) override;
  void OnNodePredicateChanged() override;

  void AutoSelectNodes();

  /** Helper function that gets a suitable auto selected node from the datastorage that fits to the predicate settings.
   \param ignoreNodes You may pass a list of nodes that must not be chosen as auto selected node. */
  mitk::DataNode::Pointer DetermineAutoSelectNode(const NodeList& ignoreNodes = {});

  /** See documentation of SetAutoSelectNewNodes for details*/
  bool m_AutoSelectNodes;

  std::unique_ptr<Ui::QmitkSingleNodeSelectionWidget> m_Controls;

private:
  /** True from a clear by the user until a node is selected, a matching node is added, or the
   *  data storage or the predicate changes. Auto selection must not refill the selection meanwhile. */
  bool m_ClearedByUser = false;
};

#endif
