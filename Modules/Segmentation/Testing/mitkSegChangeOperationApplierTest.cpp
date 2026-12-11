/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLabelSetImage.h>
#include <mitkSegChangeOperationApplier.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkUndoController.h>

class mitkSegChangeOperationApplierTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSegChangeOperationApplierTestSuite);
  MITK_TEST(UndoLabelPropertyChange_KeepsLaterLockAndVisibility);
  MITK_TEST(UndoGroupModification_KeepsLaterLockAndVisibility);
  MITK_TEST(UndoGroupModification_RestoresOwnLockAndVisibility);
  CPPUNIT_TEST_SUITE_END();

  mitk::MultiLabelSegmentation::Pointer m_Segmentation;
  mitk::Label::PixelType m_LabelValue = 0;

  static mitk::Color MakeColor(float r, float g, float b)
  {
    mitk::Color color;
    color.Set(r, g, b);
    return color;
  }

public:
  void setUp() override
  {
    unsigned int dimensions[] = { 4, 4, 4 };

    auto referenceImage = mitk::Image::New();
    referenceImage->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);

    m_Segmentation = mitk::MultiLabelSegmentation::New();
    m_Segmentation->Initialize(referenceImage);
    m_LabelValue = m_Segmentation->AddLabel("Label", MakeColor(1.0f, 0.0f, 0.0f), 0)->GetValue();
    m_Segmentation->GetLabel(m_LabelValue)->SetLocked(false);

    // The undo model is process-wide; in the Workbench the interactors create it.
    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);
    mitk::UndoController::GetCurrentUndoModel()->Clear();
  }

  void tearDown() override
  {
    mitk::UndoController::GetCurrentUndoModel()->Clear();
    m_Segmentation = nullptr;
  }

  void UndoLabelPropertyChange_KeepsLaterLockAndVisibility()
  {
    {
      mitk::SegLabelPropModifyUndoRedoHelper undoRedoHelper(m_Segmentation, { m_LabelValue });
      m_Segmentation->GetLabel(m_LabelValue)->SetColor(MakeColor(0.0f, 1.0f, 0.0f));
      undoRedoHelper.RegisterUndoRedoOperationEvent("Change color");
    }

    m_Segmentation->GetLabel(m_LabelValue)->SetLocked(true);
    m_Segmentation->GetLabel(m_LabelValue)->SetVisible(false);

    mitk::UndoController::GetCurrentUndoModel()->Undo();

    auto label = m_Segmentation->GetLabel(m_LabelValue);
    CPPUNIT_ASSERT_EQUAL(1.0f, label->GetColor().GetRed());
    CPPUNIT_ASSERT(label->GetLocked());
    CPPUNIT_ASSERT(!label->GetVisible());
  }

  void UndoGroupModification_KeepsLaterLockAndVisibility()
  {
    mitk::Label::PixelType addedValue = 0;

    {
      mitk::SegGroupModifyUndoRedoHelper undoRedoHelper(m_Segmentation, { 0 }, false, 0, false, true, true);
      addedValue = m_Segmentation->AddLabel("Added", MakeColor(0.0f, 0.0f, 1.0f), 0)->GetValue();
      undoRedoHelper.RegisterUndoRedoOperationEvent("Add label");
    }

    m_Segmentation->GetLabel(m_LabelValue)->SetLocked(true);
    m_Segmentation->GetLabel(m_LabelValue)->SetVisible(false);

    mitk::UndoController::GetCurrentUndoModel()->Undo();

    CPPUNIT_ASSERT(!m_Segmentation->ExistLabel(addedValue));

    auto label = m_Segmentation->GetLabel(m_LabelValue);
    CPPUNIT_ASSERT(label->GetLocked());
    CPPUNIT_ASSERT(!label->GetVisible());
  }

  void UndoGroupModification_RestoresOwnLockAndVisibility()
  {
    {
      // Like applying a label preset, the step itself changes lock and visibility.
      mitk::SegGroupModifyUndoRedoHelper undoRedoHelper(m_Segmentation, { 0 }, false, 0, false, true, true);
      auto label = m_Segmentation->GetLabel(m_LabelValue);
      label->SetColor(MakeColor(0.0f, 1.0f, 0.0f));
      label->SetLocked(true);
      label->SetVisible(false);
      undoRedoHelper.RegisterUndoRedoOperationEvent("Apply preset");
    }

    mitk::UndoController::GetCurrentUndoModel()->Undo();

    auto label = m_Segmentation->GetLabel(m_LabelValue);
    CPPUNIT_ASSERT_EQUAL(1.0f, label->GetColor().GetRed());
    CPPUNIT_ASSERT(!label->GetLocked());
    CPPUNIT_ASSERT(label->GetVisible());

    mitk::UndoController::GetCurrentUndoModel()->Redo();

    label = m_Segmentation->GetLabel(m_LabelValue);
    CPPUNIT_ASSERT_EQUAL(0.0f, label->GetColor().GetRed());
    CPPUNIT_ASSERT(label->GetLocked());
    CPPUNIT_ASSERT(!label->GetVisible());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkSegChangeOperationApplier)
