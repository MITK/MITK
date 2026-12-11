/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <QmitkMultiLabelInspector.h>
#include <QmitkMultiLabelTreeModel.h>

#include "QmitkTestQApplication.h"

#include <mitkLabelSetImageHelper.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkImagePixelWriteAccessor.h>
#include <mitkLabelHighlightGuard.h>
#include <mitkUndoController.h>
#include <mitkVectorProperty.h>
#include <mitkVerboseLimitedLinearUndo.h>

#include <QAbstractItemView>
#include <QAction>
#include <QCompleter>
#include <QCoreApplication>
#include <QLineEdit>
#include <QMenu>
#include <QTest>
#include <QTreeView>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

class QmitkMultiLabelInspectorTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMultiLabelInspectorTestSuite);
  MITK_TEST(GetGroupIDForRemoval_WithoutSegmentation_IsEmpty);
  MITK_TEST(GetGroupIDForRemoval_OnlyEmptyGroups_IsFocusedGroup);
  MITK_TEST(GetGroupIDForRemoval_WithLabels_IsGroupOfSelectedLabel);
  MITK_TEST(MinimumHeight_GrowsInStepsUpToACap);
  MITK_TEST(SetMultiLabelSegmentation_ActiveLabelNotFirst_SelectsActiveLabel);
  MITK_TEST(SetMultiLabelSegmentation_SwitchAfterLabelChange_SelectsOnlyActiveLabel);
  MITK_TEST(AddNewGroup_GroupWithLabel_IsOneUndoStep);
  MITK_TEST(AddNewLabel_NameOfClass_TakesClassColor);
  MITK_TEST(ContextMenu_Closed_EndsHighlightAndGoes);
  MITK_TEST(RemoveLabel_Highlighted_EndsItsHighlight);
  MITK_TEST(RenameLabel_WholeClass_InstancesTakeColorAndCodes);
  MITK_TEST(RemoveInstance_DownToOneInstance_CurrentIndexOnRemainingLabel);
  MITK_TEST(SearchLabel_HighlightedEntry_GoesToHighlightedLabel);
  MITK_TEST(SearchLabel_SelectedLabel_GoesToLabelAgain);
  MITK_TEST(SearchLabel_TypedName_PrefersExactName);
  MITK_TEST(SearchLabel_MultiSelectionMode_AddsLabelToSelection);
  MITK_TEST(SearchLabel_LabelOfCollapsedGroup_ExpandsGroup);
  MITK_TEST(RemoveLabel_OneOfTwoSelectedLabels_SelectionDropsIt);
  MITK_TEST(RemoveGroup_FirstLabelOfGroupSelected_SelectionStaysQueryable);
  CPPUNIT_TEST_SUITE_END();

public:
  void setUp() override
  {
    // Constructing any QWidget requires a live QApplication. Use the shared,
    // never-destroyed instance so '-platform minimal' from the driver args is honoured.
    EnsureQApplication();
  }

  void tearDown() override
  {
  }

  static mitk::MultiLabelSegmentation::Pointer GenerateSegmentation()
  {
    auto seg = mitk::MultiLabelSegmentation::New();
    auto regularImage = mitk::Image::New();
    unsigned int dimensions[3] = { 5, 5, 5 };
    regularImage->Initialize(mitk::MakeScalarPixelType<char>(), 3, dimensions);
    seg->Initialize(regularImage);
    return seg;
  }

  /** Moves the focus onto a group row the way a mouse click does: group rows are not
   * selectable, so QmitkMultiLabelTreeView::selectionCommand() yields NoUpdate and only
   * QTreeView::currentIndex moves. The tree view is the only handle on the focus, as it
   * cannot be set through the public interface of the inspector. */
  static void FocusGroup(QmitkMultiLabelInspector& inspector, int groupID)
  {
    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    const auto index = view->model()->index(groupID, 0, QModelIndex());
    CPPUNIT_ASSERT_MESSAGE("Group row does not exist.", index.isValid());

    view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
  }

  void GetGroupIDForRemoval_WithoutSegmentation_IsEmpty()
  {
    QmitkMultiLabelInspector inspector;

    CPPUNIT_ASSERT(!inspector.GetGroupIDForRemoval().has_value());
  }

  /** Groups are not selectable, so a segmentation without any labels has no selection at all.
   * Group operations must then fall back to the focused group. */
  void GetGroupIDForRemoval_OnlyEmptyGroups_IsFocusedGroup()
  {
    auto seg = GenerateSegmentation();
    seg->AddGroup();

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelSegmentation(seg);

    CPPUNIT_ASSERT(inspector.GetSelectedLabels().empty());

    auto groupID = inspector.GetGroupIDForRemoval();
    CPPUNIT_ASSERT_MESSAGE("First group is not focused after setting a label-less segmentation.",
      groupID.has_value());
    CPPUNIT_ASSERT_EQUAL(mitk::MultiLabelSegmentation::GroupIndexType(0), groupID.value());

    FocusGroup(inspector, 1);

    groupID = inspector.GetGroupIDForRemoval();
    CPPUNIT_ASSERT(groupID.has_value());
    CPPUNIT_ASSERT_EQUAL(mitk::MultiLabelSegmentation::GroupIndexType(1), groupID.value());
  }

  /** As long as a label is selected, it determines the group, regardless of the focus. */
  void GetGroupIDForRemoval_WithLabels_IsGroupOfSelectedLabel()
  {
    auto seg = GenerateSegmentation();
    seg->AddLabel("A", mitk::Color(1.0f), 0);
    seg->AddGroup();

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelSegmentation(seg);

    CPPUNIT_ASSERT_EQUAL(std::size_t(1), inspector.GetSelectedLabels().size());

    FocusGroup(inspector, 1);

    const auto groupID = inspector.GetGroupIDForRemoval();
    CPPUNIT_ASSERT(groupID.has_value());
    CPPUNIT_ASSERT_EQUAL(mitk::MultiLabelSegmentation::GroupIndexType(0), groupID.value());
  }

  /** A short list leaves room for the tools below it, a longer one gets the room for more rows,
   * in two steps up to a cap. */
  void MinimumHeight_GrowsInStepsUpToACap()
  {
    auto seg = GenerateSegmentation();

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelSegmentation(seg);

    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    // The tree shows the group row and one row per label.
    const auto heightForRows = [&seg, view](unsigned int rows) {
      while (seg->GetTotalNumberOfLabels() + 1 < rows)
        seg->AddLabel(std::to_string(seg->GetTotalNumberOfLabels()), mitk::Color(1.0f), 0);

      return view->minimumSizeHint().height();
    };

    const auto threeRows = heightForRows(3);
    const auto fourRows = heightForRows(4);
    const auto sixRows = heightForRows(6);
    const auto sevenRows = heightForRows(7);
    const auto manyRows = heightForRows(21);

    CPPUNIT_ASSERT_MESSAGE("The minimum height did not grow with more than three rows.", fourRows > threeRows);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The minimum height grew within a step.", fourRows, sixRows);
    CPPUNIT_ASSERT_MESSAGE("The minimum height did not grow with more than six rows.", sevenRows > sixRows);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The minimum height grew beyond the cap.", sevenRows, manyRows);

    // From 3.5 to 6.5 rows and from 6.5 to 10.5 rows, apart from rounding each height to a pixel.
    const auto firstStep = sixRows - threeRows;
    const auto secondStep = sevenRows - sixRows;
    CPPUNIT_ASSERT_MESSAGE("The steps are not three and four rows high.", std::abs(3 * secondStep - 4 * firstStep) <= 7);
  }

  /** In single selection mode the active label is preselected, so that consumers that write the
   * selection back as active label keep it. */
  void SetMultiLabelSegmentation_ActiveLabelNotFirst_SelectsActiveLabel()
  {
    auto seg = GenerateSegmentation();
    seg->AddLabel("A", mitk::Color(1.0f), 0);
    const auto secondValue = seg->AddLabel("B", mitk::Color(1.0f), 0)->GetValue();
    seg->AddLabel("C", mitk::Color(1.0f), 0);
    seg->SetActiveLabel(secondValue);

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelSegmentation(seg);

    const auto selectedLabels = inspector.GetSelectedLabels();
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), selectedLabels.size());
    CPPUNIT_ASSERT_EQUAL(secondValue, selectedLabels.front());
  }

  /** A change of a label of the previous segmentation must not leak into the selection of the
   * next one. The selection is written back as active label, as the Segmentation view does, so a
   * leaked label would replace the active label of the next segmentation. */
  void SetMultiLabelSegmentation_SwitchAfterLabelChange_SelectsOnlyActiveLabel()
  {
    auto previous = GenerateSegmentation();
    previous->AddLabel("A", mitk::Color(1.0f), 0);

    auto next = GenerateSegmentation();
    for (const auto* name : { "A", "B" })
      next->AddLabel(name, mitk::Color(1.0f), 0);
    const auto activeValue = next->AddLabel("C", mitk::Color(1.0f), 0)->GetValue();
    next->SetActiveLabel(activeValue);

    QmitkMultiLabelInspector inspector;
    mitk::MultiLabelSegmentation* writeBackTarget = previous;
    QmitkMultiLabelInspector::LabelValueVectorType selectionsOfNext;

    QObject::connect(&inspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
      [&](const QmitkMultiLabelInspector::LabelValueVectorType& labels)
      {
        if (1 != labels.size())
          return;

        writeBackTarget->SetActiveLabel(labels.front());

        if (writeBackTarget == next)
          selectionsOfNext.push_back(labels.front());
      });

    inspector.SetMultiLabelSegmentation(previous);

    // The model takes the added label as the one nearest to the last change. Its value exists in
    // the next segmentation, too, but is not the active label there.
    const auto addedValue = previous->AddLabel("B", mitk::Color(1.0f), 0)->GetValue();
    CPPUNIT_ASSERT(addedValue != activeValue && next->ExistLabel(addedValue));

    writeBackTarget = next;
    inspector.SetMultiLabelSegmentation(next);

    CPPUNIT_ASSERT_EQUAL(activeValue, next->GetActiveLabel()->GetValue());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ activeValue }) == selectionsOfNext);
  }

  static QModelIndex FindLabelRow(const QTreeView* view, QmitkMultiLabelInspector::LabelValueType value)
  {
    const auto matches = view->model()->match(view->model()->index(0, 0), QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole,
      QVariant(value), 1, Qt::MatchRecursive);
    CPPUNIT_ASSERT_MESSAGE("The label has no row.", !matches.empty());
    return matches.front();
  }

  static QmitkMultiLabelInspector::LabelValueVectorType GetHighlightedLabels(const mitk::DataNode* node)
  {
    const auto* property = dynamic_cast<const mitk::IntVectorProperty*>(
      node->GetProperty(mitk::LabelHighlightGuard::PROPERTY_NAME_LABELS_HIGHLIGHTED()));

    if (nullptr == property)
      return {};

    const auto& values = property->GetValue();
    return QmitkMultiLabelInspector::LabelValueVectorType(values.begin(), values.end());
  }

  /** The labels the context menu acts on stay highlighted while it is open. Closing it ends the
   * highlight, also when the mouse never left the tree, e.g. for a pick by keyboard. The menu and
   * its actions go with it. */
  void ContextMenu_Closed_EndsHighlightAndGoes()
  {
    auto seg = GenerateSegmentation();
    const auto value = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();
    seg->AddLabel("B", mitk::Color(1.0f), 0);
    auto node = mitk::DataNode::New();
    node->SetData(seg);

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelNode(node);
    inspector.SetSelectedLabel(value);

    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    const auto labelRow = FindLabelRow(view, value);
    view->selectionModel()->setCurrentIndex(labelRow, QItemSelectionModel::NoUpdate);
    emit view->entered(labelRow);

    const auto menuCount = inspector.findChildren<QMenu*>().size();
    const auto actionCount = inspector.findChildren<QAction*>().size();

    emit view->customContextMenuRequested(QPoint());

    const auto menus = inspector.findChildren<QMenu*>();
    CPPUNIT_ASSERT_MESSAGE("No context menu was opened.", menus.size() == menuCount + 1 && menus.back()->isVisible());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ value }) == GetHighlightedLabels(node));

    menus.back()->hide();
    CPPUNIT_ASSERT_MESSAGE("A label is still highlighted after the context menu was closed.", GetHighlightedLabels(node).empty());

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The context menu was not deleted.", menuCount, inspector.findChildren<QMenu*>().size());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("Actions of the context menu were left behind.", actionCount, inspector.findChildren<QAction*>().size());
  }

  /** A highlighted label that is removed, e.g. by undo, must not leave the other labels dimmed. */
  void RemoveLabel_Highlighted_EndsItsHighlight()
  {
    auto seg = GenerateSegmentation();
    const auto value = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();
    seg->AddLabel("B", mitk::Color(1.0f), 0);
    auto node = mitk::DataNode::New();
    node->SetData(seg);

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelNode(node);

    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    emit view->entered(FindLabelRow(view, value));
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ value }) == GetHighlightedLabels(node));

    seg->RemoveLabel(value);
    CPPUNIT_ASSERT_MESSAGE("The removed label is still highlighted.", GetHighlightedLabels(node).empty());
  }

  /** A group comes with its first label, and one undo step takes back both. Redo restores both. */
  void AddNewGroup_GroupWithLabel_IsOneUndoStep()
  {
    auto seg = GenerateSegmentation();
    seg->AddLabel("A", mitk::Color(1.0f), 0);

    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);
    auto* undo = dynamic_cast<mitk::VerboseLimitedLinearUndo*>(mitk::UndoController::GetCurrentUndoModel());
    CPPUNIT_ASSERT(nullptr != undo);
    undo->Clear();

    QmitkMultiLabelInspector inspector;
    inspector.SetAllowLabelModification(true);
    inspector.SetMultiLabelSegmentation(seg);

    const auto* newLabel = inspector.AddNewGroup();
    CPPUNIT_ASSERT_MESSAGE("The group got no label.", nullptr != newLabel);
    const auto newValue = newLabel->GetValue();

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Adding a group is not one undo step.", std::size_t(1), undo->GetUndoDescriptions().size());

    undo->Undo();
    CPPUNIT_ASSERT_MESSAGE("Undo did not remove the group.", 1 == seg->GetNumberOfGroups());
    CPPUNIT_ASSERT(!seg->ExistLabel(newValue));

    undo->Redo();
    CPPUNIT_ASSERT_MESSAGE("Redo did not restore the group.", 2 == seg->GetNumberOfGroups());
    CPPUNIT_ASSERT_MESSAGE("Redo did not restore the label of the group.", seg->ExistLabel(newValue));

    undo->Clear();
  }

  /** A new label named like a class of its group is another instance of that class and looks like it. */
  void AddNewLabel_NameOfClass_TakesClassColor()
  {
    auto seg = GenerateSegmentation();
    const auto classValue = seg->AddLabel("Liver", mitk::MakeColor(1.0f, 0.0f, 0.0f), 0)->GetValue();

    // Adding a label registers an undo step.
    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);

    QmitkMultiLabelInspector inspector;
    inspector.SetAllowLabelModification(true);
    inspector.SetDefaultLabelNaming(false);
    inspector.SetMultiLabelSegmentation(seg);
    inspector.SetSelectedLabel(classValue);

    // Stands in for the naming dialog, in which the name of the class was typed.
    QObject::connect(&inspector, &QmitkMultiLabelInspector::LabelRenameRequested,
      [](mitk::Label* label, bool, bool&) { label->SetName("Liver"); label->SetColor(mitk::MakeColor(0.0f, 0.0f, 1.0f)); });

    const auto* newLabel = inspector.AddNewLabel();
    CPPUNIT_ASSERT(nullptr != newLabel);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), seg->GetLabelValuesByName(0, "Liver").size());
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The new instance does not have the color of its class.", 1.0, newLabel->GetColor().GetRed(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(0.0, newLabel->GetColor().GetBlue(), 1e-6);

    mitk::UndoController::GetCurrentUndoModel()->Clear();
  }

  /** Renaming a whole class renames all its instances, and they keep looking and being coded alike. */
  void RenameLabel_WholeClass_InstancesTakeColorAndCodes()
  {
    auto seg = GenerateSegmentation();
    const auto firstValue = seg->AddLabel("Liver", mitk::MakeColor(1.0f, 0.0f, 0.0f), 0)->GetValue();
    const auto secondValue = seg->AddLabel("Liver", mitk::MakeColor(1.0f, 0.0f, 0.0f), 0)->GetValue();
    const auto thirdValue = seg->AddLabel("Liver", mitk::MakeColor(1.0f, 0.0f, 0.0f), 0)->GetValue();
    seg->GetLabel(secondValue)->SetVisible(false);
    seg->GetLabel(thirdValue)->SetSegmentedPropertyCategory(mitk::DICOMCodeSequence("2", "TEST", "Stale category"));

    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);
    auto* undo = dynamic_cast<mitk::VerboseLimitedLinearUndo*>(mitk::UndoController::GetCurrentUndoModel());
    CPPUNIT_ASSERT(nullptr != undo);
    undo->Clear();

    QmitkMultiLabelInspector inspector;
    inspector.SetAllowLabelModification(true);
    inspector.SetMultiLabelSegmentation(seg);
    inspector.SetSelectedLabel(firstValue);

    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    const auto classRow = FindLabelRow(view, firstValue).parent();
    CPPUNIT_ASSERT_MESSAGE("The instance has no class row.", classRow.isValid());
    view->selectionModel()->setCurrentIndex(classRow, QItemSelectionModel::NoUpdate);

    // Stands in for the naming dialog, in which a suggestion was picked.
    QObject::connect(&inspector, &QmitkMultiLabelInspector::LabelRenameRequested, [](mitk::Label* label, bool, bool&) {
      label->SetName("Spleen");
      label->SetColor(mitk::MakeColor(0.0f, 0.0f, 1.0f));
      label->SetSegmentedPropertyType(mitk::DICOMCodeSequenceWithModifiers("78961009", "SCT", "Spleen"));
    });

    CPPUNIT_ASSERT(QMetaObject::invokeMethod(&inspector, "OnRenameLabel", Qt::DirectConnection, Q_ARG(bool, false)));

    for (const auto value : { firstValue, secondValue, thirdValue })
    {
      const auto label = seg->GetLabel(value);
      CPPUNIT_ASSERT_EQUAL(std::string("Spleen"), label->GetName());
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("An instance does not have the color of its class.", 1.0, label->GetColor().GetBlue(), 1e-6);
      CPPUNIT_ASSERT_MESSAGE("An instance does not have the code of its class.",
        label->GetSegmentedPropertyType().has_value() && "78961009" == label->GetSegmentedPropertyType()->GetValue());
    }

    CPPUNIT_ASSERT_MESSAGE("A code the class does not have survived.", !seg->GetLabel(thirdValue)->GetSegmentedPropertyCategory().has_value());
    CPPUNIT_ASSERT_MESSAGE("The visibility was taken from the class.", !seg->GetLabel(secondValue)->GetVisible());

    CPPUNIT_ASSERT_EQUAL_MESSAGE("Renaming a class is not one undo step.", std::size_t(1), undo->GetUndoDescriptions().size());
    undo->Undo();

    CPPUNIT_ASSERT_EQUAL(std::string("Liver"), seg->GetLabel(secondValue)->GetName());
    CPPUNIT_ASSERT_MESSAGE("Undo did not take back the code.", !seg->GetLabel(secondValue)->GetSegmentedPropertyType().has_value());
    CPPUNIT_ASSERT_MESSAGE("Undo did not restore the code.", seg->GetLabel(thirdValue)->GetSegmentedPropertyCategory().has_value());

    undo->Clear();
  }

  /** A label that is down to one instance loses its instance rows, and the current index with them.
   * Keyboard and context menu actions work on the current index, so it must come back. In single
   * selection mode the tree view takes care of that itself, in multi selection mode it does not. */
  void RemoveInstance_DownToOneInstance_CurrentIndexOnRemainingLabel()
  {
    auto seg = GenerateSegmentation();
    const auto firstValue = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();
    const auto secondValue = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiSelectionMode(true);
    inspector.SetMultiLabelSegmentation(seg);
    inspector.SetSelectedLabel(secondValue);

    auto* view = inspector.findChild<QTreeView*>();
    CPPUNIT_ASSERT_MESSAGE("Inspector has no tree view.", nullptr != view);

    view->selectionModel()->setCurrentIndex(FindLabelRow(view, secondValue), QItemSelectionModel::NoUpdate);

    seg->RemoveLabel(secondValue);

    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ firstValue }) == inspector.GetSelectedLabels());
    CPPUNIT_ASSERT_MESSAGE("The current index is not on the remaining label.",
      QVariant(firstValue) == view->currentIndex().data(QmitkMultiLabelTreeModel::ItemModelRole::LabelInstanceValueRole));
  }

  /** A label per name, each painted into a voxel apart from the origin, so that going to a label
   * computes its center of mass and the inspector reports it. */
  static mitk::MultiLabelSegmentation::Pointer GenerateSegmentationWithPaintedLabels(const std::vector<std::string>& names,
    QmitkMultiLabelInspector::LabelValueVectorType& values)
  {
    auto seg = GenerateSegmentation();

    for (const auto& name : names)
      values.push_back(seg->AddLabel(name, mitk::Color(1.0f), 0)->GetValue());

    auto* groupImage = seg->GetGroupImage(0);

    {
      mitk::ImagePixelWriteAccessor<mitk::MultiLabelSegmentation::LabelValueType, 3> accessor(groupImage);

      for (std::size_t i = 0; i < values.size(); ++i)
      {
        itk::Index<3> index;
        index.Fill(static_cast<itk::IndexValueType>(i + 1));
        accessor.SetPixelByIndexSafe(index, values[i]);
      }
    }

    groupImage->Modified();
    return seg;
  }

  struct SearchFixture
  {
    QmitkMultiLabelInspector inspector;
    QLineEdit* searchBox = nullptr;
    QAbstractItemView* popup = nullptr;
    QmitkMultiLabelInspector::LabelValueVectorType wentTo;

    explicit SearchFixture(mitk::MultiLabelSegmentation* seg)
    {
      inspector.SetMultiLabelSegmentation(seg);
      inspector.show();

      QObject::connect(&inspector, &QmitkMultiLabelInspector::GoToLabel,
        [this](QmitkMultiLabelInspector::LabelValueType label, const mitk::Point3D&) { wentTo.push_back(label); });

      searchBox = inspector.findChild<QLineEdit*>("labelSearchBox");
      CPPUNIT_ASSERT_MESSAGE("Inspector has no search box.", nullptr != searchBox && nullptr != searchBox->completer());
      popup = searchBox->completer()->popup();
    }

    void Type(const char* text)
    {
      QTest::keyClicks(searchBox, text);
      CPPUNIT_ASSERT_MESSAGE("The search box shows no completions.", popup->isVisible());
    }

    /** While the popup is open, the keyboard goes to it, and the completer forwards keys to the search box. */
    void Press(Qt::Key key)
    {
      QTest::keyClick(popup, key);
      QCoreApplication::processEvents();
    }
  };

  /** Return on an entry highlighted in the popup goes to that entry. Going to it changes the label
   * (its center of mass is computed), which must not let the completer fall back to the typed text
   * and its first match. */
  void SearchLabel_HighlightedEntry_GoesToHighlightedLabel()
  {
    QmitkMultiLabelInspector::LabelValueVectorType values;
    auto seg = GenerateSegmentationWithPaintedLabels({ "Aorta", "Heart", "Lesion", "Liver" }, values);
    const auto aorta = values[0];
    const auto liver = values[3];

    // None of the entries is selected, so that a search for the first entry changes the selection.
    SearchFixture fixture(seg);
    fixture.inspector.SetSelectedLabel(aorta);
    fixture.Type("e");
    fixture.Press(Qt::Key_Up); // Highlights the last entry.
    fixture.Press(Qt::Key_Return);

    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ liver }) == fixture.inspector.GetSelectedLabels());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ liver }) == fixture.wentTo);
    CPPUNIT_ASSERT_MESSAGE("The search box was not cleared.", fixture.searchBox->text().isEmpty());
  }

  /** The location of a selected label may be out of view, so searching for it goes to it again. */
  void SearchLabel_SelectedLabel_GoesToLabelAgain()
  {
    QmitkMultiLabelInspector::LabelValueVectorType values;
    auto seg = GenerateSegmentationWithPaintedLabels({ "Heart", "Liver" }, values);
    const auto liver = values[1];

    SearchFixture fixture(seg);
    fixture.inspector.SetSelectedLabel(liver);
    fixture.Type("liver");
    fixture.Press(Qt::Key_Return);

    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ liver }) == fixture.inspector.GetSelectedLabels());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ liver }) == fixture.wentTo);
  }

  /** Typed text without a highlighted entry goes to the label of that name, even if the name of an
   * earlier label contains the text. */
  void SearchLabel_TypedName_PrefersExactName()
  {
    QmitkMultiLabelInspector::LabelValueVectorType values;
    auto seg = GenerateSegmentationWithPaintedLabels({ "Bile duct", "Duct" }, values);
    const auto duct = values[1];

    SearchFixture fixture(seg);
    fixture.Type("duct");
    fixture.Press(Qt::Key_Return);

    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ duct }) == fixture.inspector.GetSelectedLabels());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ duct }) == fixture.wentTo);
  }

  /** With multi selection a click adds a label to the selection, and so does the search. */
  void SearchLabel_MultiSelectionMode_AddsLabelToSelection()
  {
    QmitkMultiLabelInspector::LabelValueVectorType values;
    auto seg = GenerateSegmentationWithPaintedLabels({ "Heart", "Liver", "Spleen" }, values);
    const auto heart = values[0];
    const auto spleen = values[2];

    SearchFixture fixture(seg);
    fixture.inspector.SetMultiSelectionMode(true);
    fixture.inspector.SetSelectedLabels({ spleen });

    QmitkMultiLabelInspector::LabelValueVectorType emitted;
    QObject::connect(&fixture.inspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
      [&emitted](QmitkMultiLabelInspector::LabelValueVectorType labels) { emitted = labels; });

    fixture.Type("heart");
    fixture.Press(Qt::Key_Return);

    auto selected = fixture.inspector.GetSelectedLabels();
    CPPUNIT_ASSERT_MESSAGE("The selection differs from the one that was signaled.", emitted == selected);

    std::sort(selected.begin(), selected.end());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ heart, spleen }) == selected);
  }

  /** A found label is shown as selected, also when its group was collapsed. */
  void SearchLabel_LabelOfCollapsedGroup_ExpandsGroup()
  {
    QmitkMultiLabelInspector::LabelValueVectorType values;
    auto seg = GenerateSegmentationWithPaintedLabels({ "Heart", "Liver" }, values);

    SearchFixture fixture(seg);
    auto* view = fixture.inspector.findChild<QTreeView*>();
    view->collapseAll();

    fixture.Type("liver");
    fixture.Press(Qt::Key_Return);

    const auto selected = view->selectionModel()->selectedRows();
    CPPUNIT_ASSERT_EQUAL(qsizetype(1), selected.size());
    CPPUNIT_ASSERT_MESSAGE("The group of the found label is still collapsed.", view->isExpanded(selected.front().parent()));
  }

  /** A label removed from outside, e.g. by an undo, leaves the view with exactly the remaining
   * selection, so the selection model reports no change for it. Consumers like the Boolean
   * operations take their operands from the selection of the inspector. */
  void RemoveLabel_OneOfTwoSelectedLabels_SelectionDropsIt()
  {
    auto seg = GenerateSegmentation();
    const auto firstValue = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();
    const auto secondValue = seg->AddLabel("B", mitk::Color(1.0f), 0)->GetValue();

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiSelectionMode(true);
    inspector.SetMultiLabelSegmentation(seg);
    inspector.SetSelectedLabels({ firstValue, secondValue });

    CPPUNIT_ASSERT_EQUAL(std::size_t(2), inspector.GetSelectedLabels().size());

    QmitkMultiLabelInspector::LabelValueVectorType lastSignaledLabels;

    QObject::connect(&inspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
      [&lastSignaledLabels](const QmitkMultiLabelInspector::LabelValueVectorType& labels) { lastSignaledLabels = labels; });

    seg->RemoveLabel(secondValue);

    const QmitkMultiLabelInspector::LabelValueVectorType expectedLabels = { firstValue };
    CPPUNIT_ASSERT_MESSAGE("The removed label is still selected.", expectedLabels == inspector.GetSelectedLabels());
    CPPUNIT_ASSERT_MESSAGE("The changed selection was not signaled.", expectedLabels == lastSignaledLabels);
  }

  /** The selection moves on while a group is removed label by label. Consumers render every
   * signaled selection right away, as the operand fields of the Boolean operations do, and query
   * the segmentation for it. */
  void RemoveGroup_FirstLabelOfGroupSelected_SelectionStaysQueryable()
  {
    auto seg = GenerateSegmentation();
    const auto remainingValue = seg->AddLabel("A", mitk::Color(1.0f), 0)->GetValue();
    seg->AddGroup();
    const auto selectedValue = seg->AddLabel("B", mitk::Color(1.0f), 1)->GetValue();
    seg->AddLabel("C", mitk::Color(1.0f), 1);

    QmitkMultiLabelInspector inspector;
    inspector.SetMultiLabelSegmentation(seg);
    inspector.SetSelectedLabel(selectedValue);

    std::string error;

    QObject::connect(&inspector, &QmitkMultiLabelInspector::CurrentSelectionChanged,
      [&seg, &error](const QmitkMultiLabelInspector::LabelValueVectorType& labels)
      {
        try
        {
          for (const auto value : labels)
          {
            const auto label = seg->GetLabel(value);

            if (label.IsNull())
              mitkThrow() << "Selected label " << value << " does not exist.";

            mitk::LabelSetImageHelper::CreateDisplayLabelName(seg, label);
          }
        }
        catch (const mitk::Exception& e)
        {
          error = e.GetDescription();
        }
      });

    seg->RemoveGroup(1);

    CPPUNIT_ASSERT_MESSAGE("Selection could not be queried: " + error, error.empty());
    CPPUNIT_ASSERT(QmitkMultiLabelInspector::LabelValueVectorType({ remainingValue }) == inspector.GetSelectedLabels());
  }
};

MITK_TEST_SUITE_REGISTRATION(QmitkMultiLabelInspector)
