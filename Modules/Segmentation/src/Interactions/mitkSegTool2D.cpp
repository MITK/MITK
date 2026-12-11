/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkSegTool2D.h>
#include <mitkToolManager.h>

#include <mitkApplicationCursor.h>
#include <mitkBaseRenderer.h>
#include <mitkDataStorage.h>
#include <mitkInteractionKeyEvent.h>
#include <mitkInteractionKeyReleaseEvent.h>
#include <mitkPlaneGeometry.h>
#include <mitkTimeNavigationController.h>
#include <mitkImageAccessByItk.h>
#include <mitkNodePredicateProperty.h>
#include <mitkLabelSetImageHelper.h>

// Include of the new ImageExtractor
#include <mitkMorphologicalOperations.h>
#include <mitkPlanarCircle.h>

#include <usGetModuleContext.h>
#include <usModuleResource.h>
#include <usModuleResourceStream.h>

// Includes for 3DSurfaceInterpolation
#include <mitkImageToContourFilter.h>
#include <mitkSurfaceInterpolationController.h>

// includes for resling and overwriting
#include <mitkExtractSliceFilter.h>
#include <mitkVtkImageOverwrite.h>
#include <vtkImageData.h>
#include <vtkSmartPointer.h>

#include <mitkUndoController.h>
#include <mitkSegChangeOperationApplier.h>

#include <mitkAbstractTransformGeometry.h>
#include <mitkLabelSetImage.h>

#include <mitkContourModelUtils.h>

// #include <itkImageRegionIterator.h>

#include <vtkAbstractArray.h>
#include <vtkFieldData.h>

#include <mitkImageReadAccessor.h>

#include <cstring>

#define ROUND(a) ((a) > 0 ? (int)((a) + 0.5) : -(int)(0.5 - (a)))

namespace
{
  bool HaveEqualPixels(const mitk::Image* lhs, const mitk::Image* rhs)
  {
    if (nullptr == lhs || nullptr == rhs)
      return false;

    if (lhs->GetPixelType() != rhs->GetPixelType() || lhs->GetDimension() != rhs->GetDimension())
      return false;

    std::size_t numberOfBytes = lhs->GetPixelType().GetSize();

    for (unsigned int i = 0; i < lhs->GetDimension(); ++i)
    {
      if (lhs->GetDimension(i) != rhs->GetDimension(i))
        return false;

      numberOfBytes *= lhs->GetDimension(i);
    }

    mitk::ImageReadAccessor lhsAccessor(lhs);
    mitk::ImageReadAccessor rhsAccessor(rhs);

    return 0 == std::memcmp(lhsAccessor.GetData(), rhsAccessor.GetData(), numberOfBytes);
  }
}

bool mitk::SegTool2D::m_SurfaceInterpolationEnabled = true;

mitk::SegTool2D::SliceInformation::SliceInformation(const mitk::Image* aSlice, const mitk::PlaneGeometry* aPlane, mitk::TimeStepType aTimestep) :
  slice(aSlice), plane(aPlane), timestep(aTimestep)
{
}

mitk::SegTool2D::SegTool2D(const char *type, const us::Module *interactorModule)
  : Tool(type, interactorModule), m_Contourmarkername("Position")
{
  this->BlocksDisplayLeftButtonOn();
  this->ClaimsExclusiveInteractionOn();
}

mitk::SegTool2D::~SegTool2D()
{
}

bool mitk::SegTool2D::CanHandle(const BaseData *referenceData, const BaseData *workingData) const
{
  if (!Superclass::CanHandle(referenceData, workingData))
    return false;

  auto* referenceImage = dynamic_cast<const Image*>(referenceData);
  if (referenceImage == nullptr)
    return false;

  if (m_RequiresScalarReferenceSlice && !HasSingleComponentSlices(referenceImage))
    return false;

  auto* segmentation = dynamic_cast<const MultiLabelSegmentation*>(workingData);
  if (segmentation == nullptr)
    return false;

  return segmentation->GetTotalNumberOfLabels() > 0;
}

bool mitk::SegTool2D::FilterEvents(InteractionEvent *interactionEvent, DataNode *)
{
  // 2D tools operate on the slice shown in a 2D render window. Internal events
  // are broadcast without a sender.
  const auto *sender = interactionEvent->GetSender();

  if (nullptr == sender || sender->GetMapperID() != BaseRenderer::Standard2D)
    return false;

  // Besides positions, key events are needed, e.g. to invert a tool while a modifier key is held.
  return nullptr != dynamic_cast<const InteractionPositionEvent *>(interactionEvent) ||
         nullptr != dynamic_cast<const InteractionKeyEvent *>(interactionEvent) ||
         nullptr != dynamic_cast<const InteractionKeyReleaseEvent *>(interactionEvent);
}

bool mitk::SegTool2D::DetermineAffectedImageSlice(const Image *image,
                                                  const PlaneGeometry *plane,
                                                  int &affectedDimension,
                                                  int &affectedSlice)
{
  assert(image);
  assert(plane);

  // compare normal of plane to the three axis vectors of the image
  Vector3D normal = plane->GetNormal();
  Vector3D imageNormal0 = image->GetSlicedGeometry()->GetAxisVector(0);
  Vector3D imageNormal1 = image->GetSlicedGeometry()->GetAxisVector(1);
  Vector3D imageNormal2 = image->GetSlicedGeometry()->GetAxisVector(2);

  normal.Normalize();
  imageNormal0.Normalize();
  imageNormal1.Normalize();
  imageNormal2.Normalize();

  imageNormal0.SetVnlVector(vnl_cross_3d<ScalarType>(normal.GetVnlVector(), imageNormal0.GetVnlVector()));
  imageNormal1.SetVnlVector(vnl_cross_3d<ScalarType>(normal.GetVnlVector(), imageNormal1.GetVnlVector()));
  imageNormal2.SetVnlVector(vnl_cross_3d<ScalarType>(normal.GetVnlVector(), imageNormal2.GetVnlVector()));

  double eps(0.00001);
  // axial
  if (imageNormal2.GetNorm() <= eps)
  {
    affectedDimension = 2;
  }
  // sagittal
  else if (imageNormal1.GetNorm() <= eps)
  {
    affectedDimension = 1;
  }
  // coronal
  else if (imageNormal0.GetNorm() <= eps)
  {
    affectedDimension = 0;
  }
  else
  {
    affectedDimension = -1; // no idea
    return false;
  }

  // determine slice number in image
  BaseGeometry *imageGeometry = image->GetGeometry(0);
  Point3D testPoint = imageGeometry->GetCenter();
  Point3D projectedPoint;
  plane->Project(testPoint, projectedPoint);

  Point3D indexPoint;

  imageGeometry->WorldToIndex(projectedPoint, indexPoint);
  affectedSlice = ROUND(indexPoint[affectedDimension]);
  MITK_DEBUG << "indexPoint " << indexPoint << " affectedDimension " << affectedDimension << " affectedSlice "
             << affectedSlice;

  // check if this index is still within the image
  if (affectedSlice < 0 || affectedSlice >= static_cast<int>(image->GetDimension(affectedDimension)))
    return false;

  return true;
}

void mitk::SegTool2D::UpdateAllSurfaceInterpolations(const MultiLabelSegmentation *workingSeg,
                                                 TimeStepType timeStep,
                                                 const PlaneGeometry *plane,
                                                 bool detectIntersection)
{
  if (nullptr == workingSeg) mitkThrow() << "Cannot update surface interpolation. Invalid working image passed.";
  if (nullptr == plane) mitkThrow() << "Cannot update surface interpolation. Invalid plane passed.";

  auto affectedLabels = mitk::SurfaceInterpolationController::GetInstance()->GetAffectedLabels(workingSeg, timeStep, plane);
  auto affectedGroupLabelMapping = LabelSetImageHelper::SplitLabelValuesByGroup(workingSeg, affectedLabels);

  for (const auto& [groupID, relevantLabels] : affectedGroupLabelMapping)
  {
    const auto groupImage = workingSeg->GetGroupImage(groupID);
    auto slice = GetAffectedImageSliceAs2DImage(plane, groupImage, timeStep);
    for (auto relevantLabel : relevantLabels)
    {
      std::vector<SliceInformation> slices = { SliceInformation(slice, plane, timeStep) };
      Self::UpdateSurfaceInterpolation(slices, groupImage, detectIntersection, relevantLabel, true);
    }
  }

  if(!affectedLabels.empty()) mitk::SurfaceInterpolationController::GetInstance()->Modified();
}

void  mitk::SegTool2D::RemoveContourFromInterpolator(const SliceInformation& sliceInfo, MultiLabelSegmentation::LabelValueType labelValue)
{
  mitk::SurfaceInterpolationController::ContourPositionInformation contourInfo;
  contourInfo.LabelValue = labelValue;
  contourInfo.TimeStep = sliceInfo.timestep;
  contourInfo.Plane = sliceInfo.plane;

  mitk::SurfaceInterpolationController::GetInstance()->RemoveContour(contourInfo, true);
}

void mitk::SegTool2D::UpdateSurfaceInterpolation(const std::vector<SliceInformation>& sliceInfos,
  const Image* workingImage,
  bool detectIntersection,
  mitk::Label::PixelType activeLabelValue, bool silent)
{
  if (!m_SurfaceInterpolationEnabled)
    return;

  // Surface interpolation needs a 3D image. 3D+t images (dimension 4)
  // are 3D in space as well, so only 2D images are skipped.
  if (workingImage->GetDimension() < 3)
    return;

  std::vector<mitk::Surface::Pointer> contourList;
  contourList.reserve(sliceInfos.size());

  ImageToContourFilter::Pointer contourExtractor = ImageToContourFilter::New();

  std::vector<SliceInformation> relevantSlices = sliceInfos;

  if (detectIntersection)
  {
    relevantSlices.clear();

    for (const auto& sliceInfo : sliceInfos)
    {
      if (nullptr == sliceInfo.plane || sliceInfo.slice.IsNull())
        continue;

      // Test whether there is something to extract or whether the slice just contains intersections of others

      //Remark we cannot just erode the clone of sliceInfo.slice, because Erode currently only
      //works on pixel value 1. But we need to erode active label. Therefore we use TransferLabelContent
      //as workaround.
      //If MorphologicalOperations::Erode is supports user defined pixel values, the workaround
      //can be removed.
      //Workaround starts
      mitk::Image::Pointer slice2 = Image::New();
      slice2->Initialize(sliceInfo.slice);
      slice2->AllocateZeroedVolume();
      MultiLabelSegmentation::LabelValueType erodeValue = 1;
      auto label = Label::New(erodeValue, "");
      TransferLabelContent(sliceInfo.slice, slice2, { label }, MultiLabelSegmentation::UNLABELED_VALUE, MultiLabelSegmentation::UNLABELED_VALUE, false, { {activeLabelValue, erodeValue} });
      //Workaround ends

      mitk::MorphologicalOperations::Erode(slice2, 2, mitk::MorphologicalOperations::Ball);
      contourExtractor->SetInput(slice2);
      contourExtractor->SetContourValue(erodeValue);
      contourExtractor->Update();
      mitk::Surface::Pointer contour = contourExtractor->GetOutput();

      if (contour->GetVtkPolyData()->GetNumberOfPoints() == 0)
      {
        Self::RemoveContourFromInterpolator(sliceInfo, activeLabelValue);
      }
      else
      {
        relevantSlices.push_back(sliceInfo);
      }
    }
  }

  SurfaceInterpolationController::CPIVector cpis;
  for (const auto& sliceInfo : relevantSlices)
  {
    // Past the end of the time range there is no slice; WriteBackSegmentationResults() skips it too.
    if (nullptr == sliceInfo.plane || sliceInfo.slice.IsNull())
      continue;

    contourExtractor->SetInput(sliceInfo.slice);
    contourExtractor->SetContourValue(activeLabelValue);
    contourExtractor->Update();
    mitk::Surface::Pointer contour = contourExtractor->GetOutput();

    if (contour->GetVtkPolyData()->GetNumberOfPoints() == 0)
    {
      Self::RemoveContourFromInterpolator(sliceInfo, activeLabelValue);
    }
    else
    {
      cpis.emplace_back(contour, sliceInfo.plane->Clone(), activeLabelValue, sliceInfo.timestep);
    }
  }

  //this call is relevant even if cpis is empty to ensure SurfaceInterpolationController::Modified is triggered if silent==false;
  mitk::SurfaceInterpolationController::GetInstance()->AddNewContours(cpis, false, silent);
}



mitk::Image::Pointer mitk::SegTool2D::GetAffectedImageSliceAs2DImage(const InteractionPositionEvent *positionEvent, const Image *image, unsigned int component /*= 0*/)
{
  if (!positionEvent)
  {
    return nullptr;
  }

  assert(positionEvent->GetSender()); // sure, right?
  // Same conversion as the mappers, so that tools edit the time step the views show.
  const auto timeStep = positionEvent->GetSender()->GetTimeStep(image);
  return GetAffectedImageSliceAs2DImage(positionEvent->GetSender()->GetCurrentWorldPlaneGeometry(), image, timeStep,
                                        component);
}

mitk::Image::Pointer mitk::SegTool2D::GetAffectedImageSliceAs2DImageByTimePoint(const PlaneGeometry* planeGeometry, const Image* image, TimePointType timePoint, unsigned int component /*= 0*/)
{
  if (!image || !planeGeometry)
  {
    return nullptr;
  }

  return SegTool2D::GetAffectedImageSliceAs2DImage(planeGeometry, image, image->GetTimeGeometry()->TimePointToTimeStep(timePoint), component);
}


mitk::Image::Pointer mitk::SegTool2D::GetAffectedImageSliceAs2DImage(const PlaneGeometry *planeGeometry, const Image *image, TimeStepType timeStep, unsigned int component /*= 0*/)
{
  if (!image || !planeGeometry || !image->GetTimeGeometry()->IsValidTimeStep(timeStep))
  {
    return nullptr;
  }

  // Make sure that for reslicing and overwriting the same algorithm is used. We can specify the mode of the vtk reslicer
  vtkSmartPointer<mitkVtkImageOverwrite> reslice = vtkSmartPointer<mitkVtkImageOverwrite>::New();
  // set to false to extract a slice
  reslice->SetOverwriteMode(false);
  reslice->Modified();

  // use ExtractSliceFilter with our specific vtkImageReslice for overwriting and extracting
  mitk::ExtractSliceFilter::Pointer extractor = mitk::ExtractSliceFilter::New(reslice);
  extractor->SetInput(image);
  extractor->SetTimeStep(timeStep);
  extractor->SetWorldGeometry(planeGeometry);
  extractor->SetVtkOutputRequest(false);
  extractor->SetResliceTransformByGeometry(image->GetTimeGeometry()->GetGeometryForTimeStep(timeStep));
  // additionally extract the given component
  // default is 0; the extractor checks for multi-component images
  extractor->SetComponent(component);

  extractor->Modified();
  extractor->Update();

  Image::Pointer slice = extractor->GetOutput();

  return slice;
}

mitk::Image::Pointer mitk::SegTool2D::GetAffectedWorkingSlice(const InteractionPositionEvent *positionEvent) const
{
  const auto workingData = this->GetWorkingData();
  if (!workingData)
  {
    return nullptr;
  }

  return GetAffectedImageSliceAs2DImage(positionEvent, workingData->GetGroupImage(workingData->GetActiveLayer()));
}

mitk::Image::Pointer mitk::SegTool2D::GetAffectedReferenceSlice(const InteractionPositionEvent *positionEvent) const
{
  DataNode* referenceNode = this->GetReferenceDataNode();
  if (!referenceNode)
  {
    return nullptr;
  }

  auto *referenceImage = this->GetReferenceData();
  if (!referenceImage)
  {
    return nullptr;
  }

  int displayedComponent = 0;
  if (referenceNode->GetIntProperty("Image.Displayed Component", displayedComponent))
  {
    // found the displayed component
    return GetAffectedImageSliceAs2DImage(positionEvent, referenceImage, displayedComponent);
  }
  else
  {
    return GetAffectedImageSliceAs2DImage(positionEvent, referenceImage);
  }
}

mitk::Image::Pointer mitk::SegTool2D::GetAffectedReferenceSlice(const PlaneGeometry* planeGeometry, TimeStepType timeStep) const
{
  DataNode* referenceNode = this->GetReferenceDataNode();
  if (!referenceNode)
  {
    return nullptr;
  }

  auto* referenceImage = this->GetReferenceData();
  if (!referenceImage)
  {
    return nullptr;
  }

  int displayedComponent = 0;
  if (referenceNode->GetIntProperty("Image.Displayed Component", displayedComponent))
  {
    // found the displayed component
    return GetAffectedImageSliceAs2DImage(planeGeometry, referenceImage, timeStep, displayedComponent);
  }
  else
  {
    return GetAffectedImageSliceAs2DImage(planeGeometry, referenceImage, timeStep);
  }
}

void mitk::SegTool2D::PushCursor()
{
  this->PushCursor(this->GetCursorIconResource());
}

void mitk::SegTool2D::PushCursor(us::ModuleResource cursorResource)
{
  if (cursorResource.IsValid())
  {
    us::ModuleResourceStream cursor(cursorResource, std::ios::binary);
    ApplicationCursor::GetInstance()->PushCursor(cursor, 0, 0);
    ++m_NumPushedCursors;
  }
}

void mitk::SegTool2D::PopCursor(bool popFirstCursor)
{
  if ((popFirstCursor && m_NumPushedCursors > 0) || m_NumPushedCursors > 1)
  {
    ApplicationCursor::GetInstance()->PopCursor();
    --m_NumPushedCursors;
  }
}

void mitk::SegTool2D::PopAllCursors()
{
  while (m_NumPushedCursors > 0)
    this->PopCursor(true);
}

void mitk::SegTool2D::Activated()
{
  Superclass::Activated();

  this->GetToolManager()->SelectedTimePointChanged +=
    mitk::MessageDelegate<mitk::SegTool2D>(this, &mitk::SegTool2D::OnTimePointChangedInternal);

  m_LastTimePointTriggered = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();

  this->PushCursor();
}

void mitk::SegTool2D::Deactivated()
{
  this->PopAllCursors();

  this->GetToolManager()->SelectedTimePointChanged -=
    mitk::MessageDelegate<mitk::SegTool2D>(this, &mitk::SegTool2D::OnTimePointChangedInternal);
  Superclass::Deactivated();
}

void mitk::SegTool2D::OnTimePointChangedInternal()
{
  if (m_IsTimePointChangeAware && nullptr != this->GetWorkingDataNode())
  {
    const TimePointType timePoint = mitk::RenderingManager::GetInstance()->GetTimeNavigationController()->GetSelectedTimePoint();
    if (timePoint != m_LastTimePointTriggered)
    {
      m_LastTimePointTriggered = timePoint;
      this->OnTimePointChanged();
    }
  }
}

void mitk::SegTool2D::OnTimePointChanged()
{
  //default implementation does nothing
}

mitk::DataNode* mitk::SegTool2D::GetWorkingDataNode() const
{
  if (nullptr != this->GetToolManager())
  {
    return this->GetToolManager()->GetWorkingData(0);
  }
  return nullptr;
}

mitk::MultiLabelSegmentation* mitk::SegTool2D::GetWorkingData() const
{
  auto node = this->GetWorkingDataNode();
  if (nullptr != node)
  {
    return dynamic_cast<MultiLabelSegmentation*>(node->GetData());
  }
  return nullptr;
}

mitk::DataNode* mitk::SegTool2D::GetReferenceDataNode() const
{
  if (nullptr != this->GetToolManager())
  {
    return this->GetToolManager()->GetReferenceData(0);
  }
  return nullptr;
}

mitk::Image* mitk::SegTool2D::GetReferenceData() const
{
  auto node = this->GetReferenceDataNode();
  if (nullptr != node)
  {
    return dynamic_cast<Image*>(node->GetData());
  }
  return nullptr;
}


void mitk::SegTool2D::WriteBackSegmentationResult(const InteractionPositionEvent *positionEvent, const Image * segmentationResult)
{
  if (!positionEvent)
    return;

  const PlaneGeometry *planeGeometry((positionEvent->GetSender()->GetCurrentWorldPlaneGeometry()));
  const auto *abstractTransformGeometry(
    dynamic_cast<const AbstractTransformGeometry *>(positionEvent->GetSender()->GetCurrentWorldPlaneGeometry()));

  if (planeGeometry && segmentationResult && !abstractTransformGeometry)
  {
    auto* segmentation = this->GetWorkingData();
    if (nullptr == segmentation)
    {
      mitkThrow() << "Cannot process WriteBackSegmentationResult. Working data node is not set or does not contain a MultiLabelSegmentation instance.";
    }

    const auto timeStep = positionEvent->GetSender()->GetTimeStep(segmentation);
    this->WriteBackSegmentationResult(planeGeometry, segmentationResult, timeStep);
  }
}

bool mitk::SegTool2D::WriteBackSegmentationResult(const DataNode* workingNode, const PlaneGeometry* planeGeometry, const Image* segmentationResult, TimeStepType timeStep, const std::string& toolName)
{
  if (!planeGeometry || !segmentationResult)
    return false;

  SliceInformation sliceInfo(segmentationResult, const_cast<mitk::PlaneGeometry*>(planeGeometry), timeStep);
  return Self::WriteBackSegmentationResults(workingNode, { sliceInfo }, true, true, toolName);
}

void mitk::SegTool2D::WriteBackSegmentationResult(const PlaneGeometry *planeGeometry,
                                                  const Image * segmentationResult,
                                                  TimeStepType timeStep)
{
  if (!planeGeometry || !segmentationResult)
    return;

  if(m_LastEventSender == nullptr)
  {
    return;
  }
  unsigned int currentSlicePosition = m_LastEventSender->GetSliceNavigationController()->GetStepper()->GetPos();
  SliceInformation sliceInfo(segmentationResult, const_cast<mitk::PlaneGeometry *>(planeGeometry), timeStep);
  sliceInfo.slicePosition = currentSlicePosition;
  WriteBackSegmentationResults({ sliceInfo }, true);
}

void mitk::SegTool2D::WriteBackSegmentationResults(const std::vector<SegTool2D::SliceInformation> &sliceList,
                                                  bool writeSliceToVolume)
{
  if (sliceList.empty())
  {
    return;
  }

  if (nullptr == m_LastEventSender)
  {
    MITK_WARN << "Cannot write tool results. Tool seems to be in an invalid state, as no interaction event was received but is expected.";
    return;
  }

  const auto workingNode = this->GetWorkingDataNode();

  // the first geometry is needed otherwise restoring the position is not working
  const auto* plane3 =
    dynamic_cast<const PlaneGeometry*>(dynamic_cast<const mitk::SlicedGeometry3D*>(
      m_LastEventSender->GetSliceNavigationController()->GetCurrentGeometry3D())
      ->GetPlaneGeometry(0));
  const unsigned int slicePosition = m_LastEventSender->GetSliceNavigationController()->GetStepper()->GetPos();

  if (!mitk::SegTool2D::WriteBackSegmentationResults(workingNode, sliceList, writeSliceToVolume, m_UndoEnabled, this->GetName()))
    return;

  if (writeSliceToVolume)
  {
    // Single choke point for all 2D/manual writebacks: the positionEvent and planeGeometry overloads
    // delegate here, and EditableContourTool calls this directly. GetAffectedLabelValues() reports the
    // label(s) whose pixels were actually written (the active label by default; erase/close override
    // it with the clicked label). Guarded by writeSliceToVolume so a surface-interpolation-only call
    // (no pixel write) records no tool use.
    // The writeback above undoes via the pixel-only SegSliceOperation, which does not capture label
    // properties, so this provenance stamp is not reverted on undo (same limitation as the 2D
    // interpolation accept in QmitkSlicesInterpolator).
    if (auto* segmentation = this->GetWorkingData())
      for (const auto labelValue : this->GetAffectedLabelValues())
        if (mitk::Label* label = segmentation->GetLabel(labelValue))
          label->AddToolUse(this->GetAlgorithmType(), this->GetName());
  }


  /* A cleaner solution would be to add a contour marker for each slice info. It currently
   does not work as the contour markers expect that the plane is always the plane of slice 0.
   Had not the time to do it properly no. Should be solved by T28146*/
  this->AddContourmarker(plane3, slicePosition);
}

mitk::MultiLabelSegmentation::LabelValueVectorType mitk::SegTool2D::GetAffectedLabelValues() const
{
  if (auto* segmentation = this->GetWorkingData())
    if (auto* activeLabel = segmentation->GetActiveLabel())
      return { activeLabel->GetValue() };
  return {};
}

bool mitk::SegTool2D::WriteBackSegmentationResults(const DataNode* workingNode, const std::vector<SliceInformation>& sliceList, bool writeSliceToVolume, bool allowUndo, const std::string& toolName)
{
  if (sliceList.empty())
  {
    return false;
  }

  if (nullptr == workingNode)
  {
    mitkThrow() << "Cannot write slice to working node. Working node is invalid.";
  }

  auto segmentation = dynamic_cast<MultiLabelSegmentation*>(workingNode->GetData());
  if (nullptr == segmentation)
  {
    mitkThrow() << "Working node does not contain labelSetImage.";
  }

  auto activeLabel = segmentation->GetActiveLabel();
  if (nullptr == activeLabel)
  {
    mitkThrow() << "Cannot write slice to working node. No active label set.";
  }
  const auto activeLabelValue = activeLabel->GetValue();
  const auto groupIndex = segmentation->GetGroupIndexOfLabel(activeLabelValue);
  auto groupImage = segmentation->GetGroupImage(groupIndex);
  if (nullptr == groupImage)
  {
    mitkThrow() << "Cannot write slice to working node. Segmentation/tool are in an invalid/inconsistent state.";
  }

  // Slices equal to what they would overwrite are left out: they would add an undo step
  // without effect and feed an unchanged slice to the surface interpolation.
  std::vector<SliceInformation> writtenSlices;

  if (writeSliceToVolume)
  {
    for (const auto& sliceInfo : sliceList)
    {
      if (nullptr != sliceInfo.plane && sliceInfo.slice.IsNotNull())
      {
        const auto originalSlice = GetAffectedImageSliceAs2DImage(sliceInfo.plane, groupImage, sliceInfo.timestep);

        if (HaveEqualPixels(originalSlice, sliceInfo.slice))
          continue;

        writtenSlices.push_back(sliceInfo);
        SegSliceOperation* undoOperation = nullptr;

        if (allowUndo)
        {
          if (1 == writtenSlices.size())
          {
            //ensure that all undo/redo items come in a new dedicated group
            UndoStackItem::IncCurrGroupEventId();
          }

          /*============= BEGIN undo/redo feature block ========================*/
          // Create undo operation by caching the not yet modified slices
          undoOperation =
            new SegSliceOperation(segmentation, groupIndex, originalSlice, sliceInfo.timestep, sliceInfo.plane);
          /*============= END undo/redo feature block ========================*/
        }

        SegTool2D::WriteSliceToVolume(groupImage, sliceInfo);

        if (allowUndo)
        {
          /*============= BEGIN undo/redo feature block ========================*/
          // specify the redo operation with the edited slice
          auto* doOperation =
            new SegSliceOperation(segmentation, groupIndex, sliceInfo.slice, sliceInfo.timestep, sliceInfo.plane);

          // create an operation event for the undo stack
          UndoStackItem::IncCurrObjectEventId();
          OperationEvent* undoStackItem =
            new OperationEvent(SegChangeOperationApplier::GetInstance(), doOperation, undoOperation, "Segmentation "+toolName);

          // add it to the undo controller
          UndoController::GetCurrentUndoModel()->SetOperationEvent(undoStackItem);
          /*============= END undo/redo feature block ========================*/
        }
      }
    }

    if (writtenSlices.empty())
      return false;
  }

  SegTool2D::UpdateSurfaceInterpolation(writeSliceToVolume ? writtenSlices : sliceList, groupImage, false, activeLabelValue);

  // also mark its node as modified (T27308). Can be removed if T27307
  // is properly solved
  if (workingNode != nullptr) workingNode->Modified();

  mitk::RenderingManager::GetInstance()->RequestUpdateAll();

  return true;
}

void mitk::SegTool2D::WriteSliceToVolume(Image* workingImage, const PlaneGeometry* planeGeometry, const Image* slice, TimeStepType timeStep)
{
  if (nullptr == workingImage)
  {
    mitkThrow() << "Cannot write slice to working image. Working image is null.";
  }

  if (nullptr == planeGeometry)
  {
    mitkThrow() << "Cannot write slice to working image. Plane geometry is null.";
  }

  if (nullptr == slice)
  {
    mitkThrow() << "Cannot write slice to working image. Slice is null.";
  }

  // Make sure that for reslicing and overwriting the same algorithm is used. We can specify the mode of the vtk
  // reslicer
  vtkSmartPointer<mitkVtkImageOverwrite> reslice = vtkSmartPointer<mitkVtkImageOverwrite>::New();

  // Set the slice as 'input'
  // casting const away is needed and OK as long the OverwriteMode of
  // mitkVTKImageOverwrite is true.
  // Reason: because then the input slice is not touched but
  // used to overwrite the input of the ExtractSliceFilter.
  auto noneConstSlice = const_cast<Image*>(slice);
  reslice->SetInputSlice(noneConstSlice->GetVtkImageData());

  // set overwrite mode to true to write back to the image volume
  reslice->SetOverwriteMode(true);
  reslice->Modified();

  mitk::ExtractSliceFilter::Pointer extractor = mitk::ExtractSliceFilter::New(reslice);
  extractor->SetInput(workingImage);
  extractor->SetTimeStep(timeStep);
  extractor->SetWorldGeometry(planeGeometry);
  extractor->SetVtkOutputRequest(false);
  extractor->SetResliceTransformByGeometry(workingImage->GetGeometry(timeStep));

  extractor->Modified();
  extractor->Update();

  // the image was modified within the pipeline, but not marked so
  workingImage->Modified();
  workingImage->GetVtkImageData()->Modified();
}

void mitk::SegTool2D::WriteSliceToVolume(Image* workingImage, const SliceInformation &sliceInfo)
{
  WriteSliceToVolume(workingImage, sliceInfo.plane, sliceInfo.slice, sliceInfo.timestep);
}

void mitk::SegTool2D::SetShowMarkerNodes(bool status)
{
  m_ShowMarkerNodes = status;
}

void mitk::SegTool2D::SetEnable3DInterpolation(bool enabled)
{
  m_SurfaceInterpolationEnabled = enabled;
}

void mitk::SegTool2D::DisableContourMarkers()
{
  m_EnableContourMarkers = false;
}

int mitk::SegTool2D::AddContourmarker(const PlaneGeometry* planeGeometry, unsigned int sliceIndex)
{
  if (!m_EnableContourMarkers || planeGeometry == nullptr)
    return -1;

  us::ServiceReference<PlanePositionManagerService> serviceRef =
    us::GetModuleContext()->GetServiceReference<PlanePositionManagerService>();
  PlanePositionManagerService *service = us::GetModuleContext()->GetService(serviceRef);

  unsigned int size = service->GetNumberOfPlanePositions();
  unsigned int id = service->AddNewPlanePosition(planeGeometry, sliceIndex);

  mitk::PlanarCircle::Pointer contourMarker = mitk::PlanarCircle::New();
  mitk::Point2D p1;
  planeGeometry->Map(planeGeometry->GetCenter(), p1);
  contourMarker->SetPlaneGeometry(planeGeometry);
  contourMarker->SetFromSpan(p1, p1);

  std::stringstream markerStream;
  auto workingNode = this->GetWorkingDataNode();

  markerStream << m_Contourmarkername;
  markerStream << " ";
  markerStream << id + 1;

  DataNode::Pointer rotatedContourNode = DataNode::New();

  rotatedContourNode->SetData(contourMarker);
  rotatedContourNode->SetProperty("name", StringProperty::New(markerStream.str()));
  rotatedContourNode->SetProperty("isContourMarker", BoolProperty::New(true));
  rotatedContourNode->SetBoolProperty("PlanarFigureInitializedWindow", true, m_LastEventSender);
  rotatedContourNode->SetProperty("includeInBoundingBox", BoolProperty::New(false));
  rotatedContourNode->SetProperty("helper object", mitk::BoolProperty::New(!m_ShowMarkerNodes));

  if (planeGeometry)
  {
    if (id == size)
    {
      this->GetToolManager()->GetDataStorage()->Add(rotatedContourNode, workingNode);
    }
    else
    {
      mitk::NodePredicateProperty::Pointer isMarker =
        mitk::NodePredicateProperty::New("isContourMarker", mitk::BoolProperty::New(true));

      mitk::DataStorage::SetOfObjects::ConstPointer markers =
        this->GetToolManager()->GetDataStorage()->GetDerivations(workingNode, isMarker);

      for (auto iter = markers->begin(); iter != markers->end(); ++iter)
      {
        std::string nodeName = (*iter)->GetName();
        unsigned int t = nodeName.find_last_of(" ");
        unsigned int markerId = atof(nodeName.substr(t + 1).c_str()) - 1;
        if (id == markerId)
        {
          return id;
        }
      }
      this->GetToolManager()->GetDataStorage()->Add(rotatedContourNode, workingNode);
    }
  }
  return id;
}

void mitk::SegTool2D::InteractiveSegmentationBugMessage(const std::string &message) const
{
  MITK_ERROR << "********************************************************************************" << std::endl
             << " " << message << std::endl
             << "********************************************************************************" << std::endl
             << "  " << std::endl
             << " If your image is rotated or the 2D views don't really contain the patient image, try to press the "
                "button next to the image selection. "
             << std::endl
             << "  " << std::endl
             << " Please file a BUG REPORT: " << std::endl
             << " https://github.com/MITK/MITK/issues" << std::endl
             << " Contain the following information:" << std::endl
             << "  - What image were you working on?" << std::endl
             << "  - Which region of the image?" << std::endl
             << "  - Which tool did you use?" << std::endl
             << "  - What did you do?" << std::endl
             << "  - What happened (not)? What did you expect?" << std::endl;

}

bool mitk::SegTool2D::IsPositionEventInsideImageRegion(mitk::InteractionPositionEvent* positionEvent,
  const mitk::BaseData* data)
{
  bool isPositionEventInsideImageRegion =
    nullptr != data && data->GetGeometry()->IsInside(positionEvent->GetPositionInWorld());

  if (!isPositionEventInsideImageRegion)
    MITK_WARN("EditableContourTool") << "PositionEvent is outside ImageRegion!";

  return isPositionEventInsideImageRegion;
}
