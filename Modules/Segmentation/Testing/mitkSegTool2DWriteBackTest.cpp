/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkDataNode.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImagePixelWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkSegTool2D.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>
#include <mitkUndoController.h>

class mitkSegTool2DWriteBackTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSegTool2DWriteBackTestSuite);
  MITK_TEST(WriteBack_UnchangedSlice_WritesNothing);
  MITK_TEST(WriteBack_ChangedSlice_WritesSliceWithUndoStep);
  CPPUNIT_TEST_SUITE_END();

  mitk::MultiLabelSegmentation::Pointer m_Segmentation;
  mitk::DataNode::Pointer m_Node;
  const mitk::PlaneGeometry* m_Plane = nullptr;
  mitk::Label::PixelType m_LabelValue = 0;

public:
  void setUp() override
  {
    unsigned int dimensions[] = { 8, 8, 8 };

    auto referenceImage = mitk::Image::New();
    referenceImage->Initialize(mitk::MakeScalarPixelType<unsigned char>(), 3, dimensions);

    m_Segmentation = mitk::MultiLabelSegmentation::New();
    m_Segmentation->Initialize(referenceImage);

    mitk::Color color;
    color.Set(1.0f, 0.0f, 0.0f);
    m_LabelValue = m_Segmentation->AddLabel("Label", color, 0)->GetValue();
    m_Segmentation->SetActiveLabel(m_LabelValue);

    m_Node = mitk::DataNode::New();
    m_Node->SetData(m_Segmentation);

    m_Plane = m_Segmentation->GetSlicedGeometry()->GetPlaneGeometry(4);

    // The undo model is process-wide; in the Workbench the interactors create it.
    [[maybe_unused]] const mitk::UndoController undoController(mitk::UndoController::VERBOSE_LIMITEDLINEARUNDO);
    mitk::UndoController::GetCurrentUndoModel()->Clear();
  }

  void tearDown() override
  {
    mitk::UndoController::GetCurrentUndoModel()->Clear();

    m_Plane = nullptr;
    m_Node = nullptr;
    m_Segmentation = nullptr;
  }

  void WriteBack_UnchangedSlice_WritesNothing()
  {
    auto slice = mitk::SegTool2D::GetAffectedImageSliceAs2DImage(m_Plane, m_Segmentation->GetGroupImage(0), 0);
    const auto segmentationMTime = m_Segmentation->GetGroupImage(0)->GetMTime();

    CPPUNIT_ASSERT(!mitk::SegTool2D::WriteBackSegmentationResult(m_Node, m_Plane, slice, 0, "Test"));

    CPPUNIT_ASSERT(mitk::UndoController::GetCurrentUndoModel()->UndoListEmpty());
    CPPUNIT_ASSERT_EQUAL(segmentationMTime, m_Segmentation->GetGroupImage(0)->GetMTime());
  }

  void WriteBack_ChangedSlice_WritesSliceWithUndoStep()
  {
    auto slice = mitk::SegTool2D::GetAffectedImageSliceAs2DImage(m_Plane, m_Segmentation->GetGroupImage(0), 0);

    {
      mitk::ImagePixelWriteAccessor<mitk::Label::PixelType, 2> accessor(slice);
      accessor.SetPixelByIndex({ { 3, 3 } }, m_LabelValue);
    }

    CPPUNIT_ASSERT(mitk::SegTool2D::WriteBackSegmentationResult(m_Node, m_Plane, slice, 0, "Test"));

    CPPUNIT_ASSERT(!mitk::UndoController::GetCurrentUndoModel()->UndoListEmpty());

    // Where the slice pixel lands depends on how the plane is aligned to the voxel grid, not on the write-back.
    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> accessor(m_Segmentation->GetGroupImage(0));
    int labelVoxels = 0;

    for (itk::IndexValueType z = 0; z < 8; ++z)
      for (itk::IndexValueType y = 0; y < 8; ++y)
        for (itk::IndexValueType x = 0; x < 8; ++x)
          labelVoxels += m_LabelValue == accessor.GetPixelByIndex({ { x, y, z } }) ? 1 : 0;

    CPPUNIT_ASSERT_EQUAL(1, labelVoxels);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkSegTool2DWriteBack)
