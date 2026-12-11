/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

//MITK
#include <mitkAbstractTransformGeometry.h>
#include <mitkDataNode.h>
#include <mitkImageSliceSelector.h>
#include <mitkImageTimeSelector.h>
#include <mitkLevelWindowProperty.h>
#include <mitkLookupTableProperty.h>
#include <mitkPlaneGeometry.h>
#include <mitkProperties.h>
#include <mitkResliceMethodProperty.h>
#include <mitkVtkResliceInterpolationProperty.h>
#include <mitkPixelType.h>
#include <mitkTransferFunctionProperty.h>
#include <mitkImageStatisticsHolder.h>
#include <mitkPlaneClipping.h>

#include <mitkRegVisPropertyTags.h>
#include <mitkRegVisHelper.h>
#include <mitkRegEvalStyleProperty.h>
#include <mitkRegEvalWipeStyleProperty.h>

//MITK Rendering
#include <mitkRegEvaluationMapper2D.h>
#include <vtkMitkThickSlicesFilter.h>
#include <vtkMitkLevelWindowFilter.h>
#include <vtkTexture.h>
#include <vtkInformation.h>

//VTK
#include <vtkProperty.h>
#include <vtkTransform.h>
#include <vtkMatrix4x4.h>
#include <vtkLookupTable.h>
#include <vtkImageData.h>
#include <vtkPoints.h>
#include <vtkGeneralTransform.h>
#include <vtkImageExtractComponents.h>
#include <vtkImageReslice.h>
#include <vtkImageChangeInformation.h>
#include <vtkPlaneSource.h>
#include <vtkPolyDataMapper.h>
#include <vtkCellArray.h>
#include <vtkCamera.h>
#include <vtkColorTransferFunction.h>
#include <vtkImageCheckerboard.h>
#include <vtkImageMathematics.h>
#include <vtkImageRectilinearWipe.h>
#include <vtkImageGradientMagnitude.h>
#include <vtkImageAppendComponents.h>
#include <vtkImageCast.h>
#include <vtkImageLuminance.h>
#include <vtkStreamingDemandDrivenPipeline.h>

#include <algorithm>

//ITK
#include <itkRGBAPixel.h>
#include <mitkRenderingModeProperty.h>

//MatchPoint
#include <mitkRegEvaluationObject.h>
#include <mitkImageMappingHelper.h>

mitk::RegEvaluationMapper2D::RegEvaluationMapper2D()
{
}

mitk::RegEvaluationMapper2D::~RegEvaluationMapper2D()
{
}

//set the two points defining the textured plane according to the dimension and spacing
void mitk::RegEvaluationMapper2D::GeneratePlane(mitk::BaseRenderer* renderer, double planeBounds[6])
{
  LocalStorage *localStorage = m_LSH.GetLocalStorage(renderer);

  float depth = this->CalculateLayerDepth(renderer);
  //Set the origin to (xMin; yMin; depth) of the plane. This is necessary for obtaining the correct
  //plane size in crosshair rotation.
  localStorage->m_Plane->SetOrigin(planeBounds[0], planeBounds[2], depth);
  //These two points define the axes of the plane in combination with the origin.
  //Point 1 is the x-axis and point 2 the y-axis.
  //Each plane is transformed according to the view (axial, coronal and sagittal) afterwards.
  localStorage->m_Plane->SetPoint1(planeBounds[1] , planeBounds[2], depth); //P1: (xMax, yMin, depth)
  localStorage->m_Plane->SetPoint2(planeBounds[0], planeBounds[3], depth); //P2: (xMin, yMax, depth)
}

float mitk::RegEvaluationMapper2D::CalculateLayerDepth(mitk::BaseRenderer* renderer)
{
  //get the clipping range to check how deep into z direction we can render images
  double maxRange = renderer->GetVtkRenderer()->GetActiveCamera()->GetClippingRange()[1];

  //Due to a VTK bug, we cannot use the whole clipping range. /100 is empirically determined
  float depth = -maxRange*0.01; // divide by 100
  int layer = 0;
  GetDataNode()->GetIntProperty( "layer", layer, renderer);
  //add the layer property for each image to render images with a higher layer on top of the others
  depth += layer*10; //*10: keep some room for each image (e.g. for ODFs in between)
  if(depth > 0.0f) {
    depth = 0.0f;
    MITK_WARN << "Layer value exceeds clipping range. Set to minimum instead.";
  }
  return depth;
}

const mitk::Image* mitk::RegEvaluationMapper2D::GetTargetImage( void )
{
  const mitk::RegEvaluationObject* evalObj = dynamic_cast< const mitk::RegEvaluationObject* >( GetDataNode()->GetData() );
  if (evalObj)
  {
    return evalObj->GetTargetImage();
  }

  return nullptr;
}

const mitk::Image* mitk::RegEvaluationMapper2D::GetMovingImage( void )
{
  const mitk::RegEvaluationObject* evalObj = dynamic_cast< const mitk::RegEvaluationObject* >( GetDataNode()->GetData() );
  if (evalObj)
  {
    return evalObj->GetMovingImage();
  }

  return nullptr;
}

const mitk::DataNode* mitk::RegEvaluationMapper2D::GetTargetNode(void)
{
  const mitk::RegEvaluationObject* evalObj = dynamic_cast< const mitk::RegEvaluationObject* >(GetDataNode()->GetData());
  if (evalObj)
  {
    return evalObj->GetTargetNode();
  }

  return nullptr;
}

const mitk::DataNode* mitk::RegEvaluationMapper2D::GetMovingNode(void)
{
  const mitk::RegEvaluationObject* evalObj = dynamic_cast< const mitk::RegEvaluationObject* >(GetDataNode()->GetData());
  if (evalObj)
  {
    return evalObj->GetMovingNode();
  }

  return nullptr;
}

const mitk::MAPRegistrationWrapper* mitk::RegEvaluationMapper2D::GetRegistration( void )
{
  const mitk::RegEvaluationObject* evalObj = dynamic_cast< const mitk::RegEvaluationObject* >( GetDataNode()->GetData() );
  if (evalObj)
  {
    return evalObj->GetRegistration();
  }

  return nullptr;
}

vtkProp* mitk::RegEvaluationMapper2D::GetVtkProp(mitk::BaseRenderer* renderer)
{
  //return the actor corresponding to the renderer
  return m_LSH.GetLocalStorage(renderer)->m_Actors;
}

void mitk::RegEvaluationMapper2D::GenerateDataForRenderer( mitk::BaseRenderer *renderer )
{
  bool updated = false;
  LocalStorage *localStorage = m_LSH.GetLocalStorage(renderer);

  mitk::Image::Pointer targetInput = const_cast< mitk::Image * >( this->GetTargetImage() );
  mitk::DataNode* datanode = this->GetDataNode();

  if ( targetInput.IsNull() || targetInput->IsInitialized() == false )
  {
    this->SetToInvalidState(localStorage);
    return;
  }

  mitk::Image::ConstPointer movingInput = this->GetMovingImage();

  if ( movingInput.IsNull() || movingInput->IsInitialized() == false )
  {
    this->SetToInvalidState(localStorage);
    return;
  }

  // The moving image has a time geometry of its own, so the time step of the target does not apply to it.
  const auto movingTimeStep = renderer->GetTimeStep(movingInput);

  if (!movingInput->GetTimeGeometry()->IsValidTimeStep(movingTimeStep))
  {
    this->SetToInvalidState(localStorage);
    return;
  }

  mitk::MAPRegistrationWrapper::ConstPointer reg = this->GetRegistration();

  //check if there is a valid worldGeometry
  const PlaneGeometry *worldGeometry = renderer->GetCurrentWorldPlaneGeometry();
  if( ( worldGeometry == nullptr ) || ( !worldGeometry->IsValid() ) || ( !worldGeometry->HasReferenceGeometry() ))
  {
    this->SetToInvalidState(localStorage);
    return;
  }

  // Without a sliced target, the plane missed the target or the data was invalid when it was last
  // checked; whatever changed since, the decision has to be made again before anything is mapped.
  if(localStorage->m_slicedTargetImage.IsNull()
    || targetInput->GetMTime()>localStorage->m_LastUpdateTime
    || (localStorage->m_LastUpdateTime < renderer->GetCurrentWorldPlaneGeometryUpdateTime()) //was the geometry modified?
    || (localStorage->m_LastUpdateTime < renderer->GetCurrentWorldPlaneGeometry()->GetMTime())
    || (localStorage->m_LastUpdateTimeStep != this->GetTimestep()))
  { //target input has been modified -> reslice target input
    targetInput->Update();

    // early out if there is no intersection of the current rendering geometry
    // and the geometry of the image that is to be rendered.
    if ( !RenderingGeometryIntersectsImage( worldGeometry, targetInput->GetSlicedGeometry() ) )
    {
      this->SetToInvalidState(localStorage);
      return;
    }

    //set main input for ExtractSliceFilter
    localStorage->m_Reslicer->SetInput(targetInput);
    localStorage->m_Reslicer->SetWorldGeometry(worldGeometry);
    localStorage->m_Reslicer->SetTimeStep( this->GetTimestep() );


    //set the transformation of the image to adapt reslice axis
    localStorage->m_Reslicer->SetResliceTransformByGeometry( targetInput->GetTimeGeometry()->GetGeometryForTimeStep( this->GetTimestep() ) );


    //is the geometry of the slice based on the input image or the worldgeometry?
    bool inPlaneResampleExtentByGeometry = false;
    datanode->GetBoolProperty("in plane resample extent by geometry", inPlaneResampleExtentByGeometry, renderer);
    localStorage->m_Reslicer->SetInPlaneResampleExtentByGeometry(inPlaneResampleExtentByGeometry);


    // Initialize the interpolation mode for resampling; switch to nearest
    // neighbor if the input image is too small.
    if ( (targetInput->GetDimension() >= 3) && (targetInput->GetDimension(2) > 1) )
    {
      VtkResliceInterpolationProperty *resliceInterpolationProperty;
      datanode->GetProperty(
        resliceInterpolationProperty, "reslice interpolation" );

      int interpolationMode = VTK_RESLICE_NEAREST;
      if ( resliceInterpolationProperty != nullptr )
      {
        interpolationMode = resliceInterpolationProperty->GetInterpolation();
      }

      switch ( interpolationMode )
      {
      case VTK_RESLICE_NEAREST:
        localStorage->m_Reslicer->SetInterpolationMode(ExtractSliceFilter::RESLICE_NEAREST);
        break;
      case VTK_RESLICE_LINEAR:
        localStorage->m_Reslicer->SetInterpolationMode(ExtractSliceFilter::RESLICE_LINEAR);
        break;
      case VTK_RESLICE_CUBIC:
        localStorage->m_Reslicer->SetInterpolationMode(ExtractSliceFilter::RESLICE_CUBIC);
        break;
      }
    }
    else
    {
      localStorage->m_Reslicer->SetInterpolationMode(ExtractSliceFilter::RESLICE_NEAREST);
    }

    //this is needed when thick mode was enable before. These variable have to be reset to default values
    localStorage->m_Reslicer->SetOutputDimensionality( 2 );
    localStorage->m_Reslicer->SetOutputSpacingZDirection(1.0);
    localStorage->m_Reslicer->SetOutputExtentZDirection( 0, 0 );

    localStorage->m_Reslicer->Modified();
    //start the pipeline with updating the largest possible, needed if the geometry of the input has changed
    localStorage->m_Reslicer->UpdateLargestPossibleRegion();
    localStorage->m_slicedTargetImage = localStorage->m_Reslicer->GetOutput();
    updated = true;
  }

  if(updated ||
    movingInput->GetMTime() > localStorage->m_LastUpdateTime ||
    reg->GetMTime() > localStorage->m_LastUpdateTime ||
    localStorage->m_LastUpdateMovingTimeStep != movingTimeStep)
  {
    //Map moving image
    // A throw would unwind through the render of VTK, which can leave the render window frozen.
    try
    {
      const auto movingVolume = mitk::SelectImageByTimeStep(movingInput, movingTimeStep);
      localStorage->m_slicedMappedImage = mitk::ImageMappingHelper::map(movingVolume,reg,false,0,localStorage->m_slicedTargetImage->GetGeometry(),false,0);
    }
    catch (const std::exception& e)
    {
      if (!localStorage->m_MovingNotMapped)
      {
        MITK_WARN << "The registration evaluation \"" << datanode->GetName() << "\" is not drawn in "
          << renderer->GetName() << ": its moving image cannot be mapped. " << e.what();
        localStorage->m_MovingNotMapped = true;
      }

      this->SetToInvalidState(localStorage);
      return;
    }

    localStorage->m_MovingNotMapped = false;
    updated = true;
  }

  // Bounds information for reslicing (only required if reference geometry
  // is present)
  //this used for generating a vtkPLaneSource with the right size
  double sliceBounds[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

  if (updated
    || (localStorage->m_LastUpdateTime < datanode->GetPropertyList()->GetMTime()) //was a property modified?
    || (localStorage->m_LastUpdateTime < datanode->GetPropertyList(renderer)->GetMTime())
    || (localStorage->m_LastUpdateTime < this->GetTargetNode()->GetMTime())
    || (localStorage->m_LastUpdateTime < this->GetMovingNode()->GetMTime()))
  {
    localStorage->m_Reslicer->GetClippedPlaneBounds(sliceBounds);

    //get the spacing of the slice
    localStorage->m_mmPerPixel = localStorage->m_Reslicer->GetOutputSpacing();

    // calculate minimum bounding rect of IMAGE in texture
    {
      double textureClippingBounds[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

      // Calculate the actual bounds of the transformed plane clipped by the
      // dataset bounding box; this is required for drawing the texture at the
      // correct position during 3D mapping.

      const PlaneGeometry *planeGeometry = dynamic_cast<const PlaneGeometry *>(worldGeometry);
      mitk::PlaneClipping::CalculateClippedPlaneBounds(targetInput->GetGeometry(), planeGeometry, textureClippingBounds);

      textureClippingBounds[0] = mitk::PlaneClipping::RoundToPixelIndex(textureClippingBounds[0], localStorage->m_mmPerPixel[0]);
      textureClippingBounds[1] = mitk::PlaneClipping::RoundToPixelIndex(textureClippingBounds[1], localStorage->m_mmPerPixel[0]);
      textureClippingBounds[2] = mitk::PlaneClipping::RoundToPixelIndex(textureClippingBounds[2], localStorage->m_mmPerPixel[1]);
      textureClippingBounds[3] = mitk::PlaneClipping::RoundToPixelIndex(textureClippingBounds[3], localStorage->m_mmPerPixel[1]);

      //clipping bounds for cutting the image
      localStorage->m_TargetLevelWindowFilter->SetClippingBounds(textureClippingBounds);
      localStorage->m_MappedLevelWindowFilter->SetClippingBounds(textureClippingBounds);
    }

    this->ApplyLookuptable(renderer, this->GetTargetNode(), localStorage->m_TargetLevelWindowFilter);
    this->ApplyLookuptable(renderer, this->GetMovingNode(), localStorage->m_MappedLevelWindowFilter);
    this->ApplyLevelWindow(renderer, this->GetTargetNode(), localStorage->m_TargetLevelWindowFilter);
    this->ApplyLevelWindow(renderer, this->GetMovingNode(), localStorage->m_MappedLevelWindowFilter);

    //connect the input with the level-window filter
    localStorage->m_TargetLevelWindowFilter->SetInputData(localStorage->m_slicedTargetImage->GetVtkImageData());
    localStorage->m_MappedLevelWindowFilter->SetInputData(localStorage->m_slicedMappedImage->GetVtkImageData());

    // Scalar extraction for evaluation modes that need single-component data.
    // If EITHER image is multi-component, both go through the perceptual luminance path
    // (extract RGB 0,1,2 from RGBA level-window output, then apply luminance weights).
    // For single-component images in this path, R=G=B in the RGBA level-window output,
    // so luminance(R,G,B) = R = component 0 -> result is numerically identical to simple extraction.
    // Using the same path for both ensures diff/blend/contour comparisons are consistent.
    const bool usePerceptualGrayscale =
      targetInput->GetPixelType().GetNumberOfComponents() > 1 ||
      movingInput->GetPixelType().GetNumberOfComponents() > 1;

    if (usePerceptualGrayscale)
    {
      localStorage->m_TargetExtractFilter->SetInputConnection(localStorage->m_TargetLevelWindowFilter->GetOutputPort());
      localStorage->m_TargetExtractFilter->SetComponents(0, 1, 2);
      localStorage->m_TargetLuminanceFilter->SetInputConnection(localStorage->m_TargetExtractFilter->GetOutputPort());
      localStorage->m_TargetScalarOutput = localStorage->m_TargetLuminanceFilter->GetOutputPort();

      localStorage->m_MappedExtractFilter->SetInputConnection(localStorage->m_MappedLevelWindowFilter->GetOutputPort());
      localStorage->m_MappedExtractFilter->SetComponents(0, 1, 2);
      localStorage->m_MappedLuminanceFilter->SetInputConnection(localStorage->m_MappedExtractFilter->GetOutputPort());
      localStorage->m_MappedScalarOutput = localStorage->m_MappedLuminanceFilter->GetOutputPort();
    }
    else
    {
      localStorage->m_TargetExtractFilter->SetInputConnection(localStorage->m_TargetLevelWindowFilter->GetOutputPort());
      localStorage->m_TargetExtractFilter->SetComponents(0);
      localStorage->m_TargetScalarOutput = localStorage->m_TargetExtractFilter->GetOutputPort();

      localStorage->m_MappedExtractFilter->SetInputConnection(localStorage->m_MappedLevelWindowFilter->GetOutputPort());
      localStorage->m_MappedExtractFilter->SetComponents(0);
      localStorage->m_MappedScalarOutput = localStorage->m_MappedExtractFilter->GetOutputPort();
    }

    // Color output path: 3-component RGB extracted from the RGBA level window filter output.
    // vtkMitkLevelWindowFilter processes RGB images via HSI, preserving hue and saturation.
    // For single-component images it outputs R=G=B, so extracting [0,1,2] gives neutral gray-as-RGB.
    // This path is used by blend, checkerboard, and wipe which can meaningfully display color.
    localStorage->m_TargetColorExtractFilter->SetInputConnection(
      localStorage->m_TargetLevelWindowFilter->GetOutputPort());
    localStorage->m_TargetColorExtractFilter->SetComponents(0, 1, 2);
    localStorage->m_TargetColorOutput = localStorage->m_TargetColorExtractFilter->GetOutputPort();

    localStorage->m_MappedColorExtractFilter->SetInputConnection(
      localStorage->m_MappedLevelWindowFilter->GetOutputPort());
    localStorage->m_MappedColorExtractFilter->SetComponents(0, 1, 2);
    localStorage->m_MappedColorOutput = localStorage->m_MappedColorExtractFilter->GetOutputPort();

    updated = true;
  }

  //Generate evaluation image
  bool isStyleOutdated = mitk::PropertyIsOutdated(datanode,mitk::nodeProp_RegEvalStyle,localStorage->m_LastUpdateTime);
  bool isBlendOutdated = mitk::PropertyIsOutdated(datanode,mitk::nodeProp_RegEvalBlendFactor,localStorage->m_LastUpdateTime);
  bool isCheckerOutdated = mitk::PropertyIsOutdated(datanode,mitk::nodeProp_RegEvalCheckerCount,localStorage->m_LastUpdateTime);
  bool isWipeStyleOutdated = mitk::PropertyIsOutdated(datanode,mitk::nodeProp_RegEvalWipeStyle,localStorage->m_LastUpdateTime);
  bool isContourOutdated = mitk::PropertyIsOutdated(datanode,mitk::nodeProp_RegEvalTargetContour,localStorage->m_LastUpdateTime);
  bool isPositionOutdated = mitk::PropertyIsOutdated(datanode, mitk::nodeProp_RegEvalCurrentPosition, localStorage->m_LastUpdateTime);

  if (updated ||
    isStyleOutdated ||
    isBlendOutdated ||
    isCheckerOutdated ||
    isWipeStyleOutdated ||
    isContourOutdated ||
    isPositionOutdated)
  {
    mitk::RegEvalStyleProperty::Pointer evalStyleProp = mitk::RegEvalStyleProperty::New();
    datanode->GetProperty(evalStyleProp, mitk::nodeProp_RegEvalStyle);

    switch (evalStyleProp->GetValueAsId())
    {
    case 0 :
      {
        PrepareBlend(datanode, localStorage);
        break;
      }
    case 1 :
      {
        PrepareColorBlend(localStorage);
        break;
      }
    case 2 :
      {
        PrepareCheckerBoard(datanode, localStorage);
        break;
      }
    case 3 :
      {
        const PlaneGeometry *worldGeometry = renderer->GetCurrentWorldPlaneGeometry();

        Point3D currentPos3D;
        datanode->GetPropertyValue<Point3D>(mitk::nodeProp_RegEvalCurrentPosition, currentPos3D);

        Point2D currentPos2D;
        worldGeometry->Map(currentPos3D, currentPos2D);
        Point2D currentIndex2D;
        worldGeometry->WorldToIndex(currentPos2D, currentIndex2D);

        PrepareWipe(datanode, localStorage, currentIndex2D);
        break;
      }
    case 4 :
      {
        PrepareDifference(localStorage);
        break;
      }
    case 5 :
      {
        PrepareContour(datanode, localStorage);
        break;
      }
    }
    updated = true;
  }

  if(updated
    || (localStorage->m_LastUpdateTime < datanode->GetPropertyList()->GetMTime()) //was a property modified?
    || (localStorage->m_LastUpdateTime < datanode->GetPropertyList(renderer)->GetMTime()) )
  {
    this->ApplyOpacity( renderer );

    // do not use a VTK lookup table (we do that ourselves in m_LevelWindowFilter)
    localStorage->m_Texture->SetColorModeToDirectScalars();

    // check for texture interpolation property
    bool textureInterpolation = false;
    GetDataNode()->GetBoolProperty( "texture interpolation", textureInterpolation, renderer );

    //set the interpolation modus according to the property
    localStorage->m_Texture->SetInterpolate(textureInterpolation);

    // connect the texture with the output of the levelwindow filter
    localStorage->m_Texture->SetInputData(localStorage->m_EvaluationImage);

    this->TransformActor( renderer );

    vtkActor* contourShadowActor = dynamic_cast<vtkActor*> (localStorage->m_Actors->GetParts()->GetItemAsObject(0));

    //Connect the mapper with the input texture. This is the standard case.
    //setup the textured plane
    this->GeneratePlane( renderer, sliceBounds );
    //set the plane as input for the mapper
    localStorage->m_Mapper->SetInputConnection(localStorage->m_Plane->GetOutputPort());
    //set the texture for the actor

    localStorage->m_Actor->SetTexture(localStorage->m_Texture);
    contourShadowActor->SetVisibility( false );

    // We have been modified => save this for next Update()
    localStorage->m_LastUpdateTime.Modified();
  }
}


void mitk::RegEvaluationMapper2D::PrepareContour( mitk::DataNode* datanode, LocalStorage * localStorage )
{
  bool targetContour = true;
  datanode->GetBoolProperty(mitk::nodeProp_RegEvalTargetContour,targetContour);

  vtkSmartPointer<vtkImageGradientMagnitude> magFilter =
    vtkSmartPointer<vtkImageGradientMagnitude>::New();

  if(targetContour)
  {
    magFilter->SetInputConnection(localStorage->m_TargetScalarOutput);
  }
  else
  {
    magFilter->SetInputConnection(localStorage->m_MappedScalarOutput);
  }

  vtkSmartPointer<vtkImageAppendComponents> appendFilter =
    vtkSmartPointer<vtkImageAppendComponents>::New();

  appendFilter->AddInputConnection(magFilter->GetOutputPort());
  appendFilter->AddInputConnection(magFilter->GetOutputPort());
  if(targetContour)
  {
    appendFilter->AddInputConnection(localStorage->m_MappedScalarOutput);
  }
  else
  {
    appendFilter->AddInputConnection(localStorage->m_TargetScalarOutput);
  }
  appendFilter->Update();

  localStorage->m_EvaluationImage = appendFilter->GetOutput();
}

void mitk::RegEvaluationMapper2D::PrepareDifference( LocalStorage * localStorage )
{
  vtkSmartPointer<vtkImageMathematics> diffFilter =
    vtkSmartPointer<vtkImageMathematics>::New();
  vtkSmartPointer<vtkImageMathematics> minFilter =
    vtkSmartPointer<vtkImageMathematics>::New();
  vtkSmartPointer<vtkImageMathematics> maxFilter =
    vtkSmartPointer<vtkImageMathematics>::New();

  minFilter->SetInputConnection(0, localStorage->m_TargetScalarOutput);
  minFilter->SetInputConnection(1, localStorage->m_MappedScalarOutput);
  minFilter->SetOperationToMin();
  maxFilter->SetInputConnection(0, localStorage->m_TargetScalarOutput);
  maxFilter->SetInputConnection(1, localStorage->m_MappedScalarOutput);
  maxFilter->SetOperationToMax();

  diffFilter->SetInputConnection(0, maxFilter->GetOutputPort());
  diffFilter->SetInputConnection(1, minFilter->GetOutputPort());
  diffFilter->SetOperationToSubtract();
  diffFilter->Update();
  localStorage->m_EvaluationImage = diffFilter->GetOutput();
}

void mitk::RegEvaluationMapper2D::PrepareWipe(mitk::DataNode* datanode, LocalStorage * localStorage, const Point2D& currentIndex2D)
{
  mitk::RegEvalWipeStyleProperty::Pointer evalWipeStyleProp = mitk::RegEvalWipeStyleProperty::New();
  datanode->GetProperty(evalWipeStyleProp, mitk::nodeProp_RegEvalWipeStyle);

  vtkSmartPointer<vtkImageRectilinearWipe> wipedFilter =
    vtkSmartPointer<vtkImageRectilinearWipe>::New();
  wipedFilter->SetInputConnection(0, localStorage->m_TargetColorOutput);
  wipedFilter->SetInputConnection(1, localStorage->m_MappedColorOutput);
  wipedFilter->SetPosition(currentIndex2D[0], currentIndex2D[1]);

  if (evalWipeStyleProp->GetValueAsId() == 0)
  {
    wipedFilter->SetWipeToQuad();
  }
  else if (evalWipeStyleProp->GetValueAsId() == 1)
  {
    wipedFilter->SetWipeToHorizontal();
  }
  else if (evalWipeStyleProp->GetValueAsId() == 2)
  {
    wipedFilter->SetWipeToVertical();
  }

  wipedFilter->Update();

  localStorage->m_EvaluationImage = wipedFilter->GetOutput();
}

void mitk::RegEvaluationMapper2D::PrepareCheckerBoard( mitk::DataNode* datanode, LocalStorage * localStorage )
{
  int checkerCount = 5;
  datanode->GetIntProperty(mitk::nodeProp_RegEvalCheckerCount,checkerCount);

  vtkSmartPointer<vtkImageCheckerboard> checkerboardFilter =
    vtkSmartPointer<vtkImageCheckerboard>::New();
  checkerboardFilter->SetInputConnection(0, localStorage->m_TargetColorOutput);
  checkerboardFilter->SetInputConnection(1, localStorage->m_MappedColorOutput);
  checkerboardFilter->SetNumberOfDivisions(checkerCount, checkerCount, 1);

  // Clamp divisions to avoid integer division-by-zero in vtkImageCheckerboard.
  // vtkImageCheckerboard computes divSize = dimWhole / numDivisions per axis.
  // If dimWhole < numDivisions (e.g. 2D images with 1-pixel degenerate slices),
  // divSize becomes 0, causing a division-by-zero crash.
  checkerboardFilter->UpdateInformation();
  int wholeExt[6];
  checkerboardFilter->GetOutputInformation(0)->Get(
    vtkStreamingDemandDrivenPipeline::WHOLE_EXTENT(), wholeExt);

  const int dimX = wholeExt[1] - wholeExt[0] + 1;
  const int dimY = wholeExt[3] - wholeExt[2] + 1;

  const int clampedX = std::max(1, std::min(checkerCount, dimX));
  const int clampedY = std::max(1, std::min(checkerCount, dimY));
  // The 2D mapper always sees a single slice, so a single Z division is correct
  // and avoids any chance of a divide-by-zero when the slice extent is degenerate.
  const int clampedZ = 1;

  checkerboardFilter->SetNumberOfDivisions(clampedX, clampedY, clampedZ);

  checkerboardFilter->Update();

  localStorage->m_EvaluationImage = checkerboardFilter->GetOutput();
}

void mitk::RegEvaluationMapper2D::PrepareColorBlend( LocalStorage * localStorage )
{
  vtkSmartPointer<vtkImageAppendComponents> appendFilter =
    vtkSmartPointer<vtkImageAppendComponents>::New();

  //red channel
  appendFilter->AddInputConnection(localStorage->m_MappedScalarOutput);
  //green channel
  appendFilter->AddInputConnection(localStorage->m_MappedScalarOutput);

  //blue channel
  appendFilter->AddInputConnection(localStorage->m_TargetScalarOutput);
  appendFilter->Update();

  localStorage->m_EvaluationImage = appendFilter->GetOutput();
}

void mitk::RegEvaluationMapper2D::PrepareBlend( mitk::DataNode* datanode, LocalStorage * localStorage )
{
  int blendfactor = 50;
  datanode->GetIntProperty(mitk::nodeProp_RegEvalBlendFactor,blendfactor);

  const double w0 = (100 - blendfactor) / 100.0;
  const double w1 = blendfactor / 100.0;

  // Use vtkImageMathematics (MULTIPLYBYK + ADD) instead of vtkImageWeightedSum.
  // vtkImageWeightedSum computes output extent as the intersection of its inputs,
  // which can produce a narrower image than the target when the mapped image has
  // even a 1-pixel smaller extent (rounding in ImageMappingHelper::map).
  // vtkImageMathematics::ADD uses port-0's extent as the output extent, so the
  // result always matches the target image dimensions exactly.
  // Both MULTIPLYBYK and ADD operate element-wise over all components, so
  // 3-component (RGB) inputs are handled correctly without per-channel extraction.
  vtkSmartPointer<vtkImageMathematics> scaledTarget = vtkSmartPointer<vtkImageMathematics>::New();
  scaledTarget->SetOperationToMultiplyByK();
  scaledTarget->SetConstantK(w0);
  scaledTarget->SetInputConnection(0, localStorage->m_TargetColorOutput);

  vtkSmartPointer<vtkImageMathematics> scaledMapped = vtkSmartPointer<vtkImageMathematics>::New();
  scaledMapped->SetOperationToMultiplyByK();
  scaledMapped->SetConstantK(w1);
  scaledMapped->SetInputConnection(0, localStorage->m_MappedColorOutput);

  // Port 0 (target) determines the output extent.
  vtkSmartPointer<vtkImageMathematics> blend = vtkSmartPointer<vtkImageMathematics>::New();
  blend->SetOperationToAdd();
  blend->SetInputConnection(0, scaledTarget->GetOutputPort());
  blend->SetInputConnection(1, scaledMapped->GetOutputPort());

  vtkSmartPointer<vtkImageCast> result = vtkSmartPointer<vtkImageCast>::New();
  result->SetInputConnection(blend->GetOutputPort());
  result->SetOutputScalarTypeToUnsignedChar();
  result->ClampOverflowOn();
  result->Update();

  localStorage->m_EvaluationImage = result->GetOutput();
}

void mitk::RegEvaluationMapper2D::ApplyLevelWindow(mitk::BaseRenderer *renderer, const mitk::DataNode* dataNode, vtkMitkLevelWindowFilter* levelFilter)
{
  LevelWindow levelWindow;
  dataNode->GetLevelWindow(levelWindow, renderer, "levelwindow");
  levelFilter->GetLookupTable()->SetRange(levelWindow.GetLowerWindowBound(), levelWindow.GetUpperWindowBound());

  mitk::LevelWindow opacLevelWindow;
  if (dataNode->GetLevelWindow(opacLevelWindow, renderer, "opaclevelwindow"))
  {
    //pass the opaque level window to the filter
    levelFilter->SetMinOpacity(opacLevelWindow.GetLowerWindowBound());
    levelFilter->SetMaxOpacity(opacLevelWindow.GetUpperWindowBound());
  }
  else
  {
    //no opaque level window
    levelFilter->SetMinOpacity(0.0);
    levelFilter->SetMaxOpacity(255.0);
  }
}

void mitk::RegEvaluationMapper2D::ApplyLookuptable(mitk::BaseRenderer* renderer, const mitk::DataNode* dataNode, vtkMitkLevelWindowFilter* levelFilter)
{
  LocalStorage* localStorage = m_LSH.GetLocalStorage(renderer);
  vtkLookupTable* usedLookupTable = localStorage->m_ColorLookupTable;

  // If lookup table or transferfunction use is requested...
  mitk::LookupTableProperty::Pointer lookupTableProp = dynamic_cast<mitk::LookupTableProperty*>(dataNode->GetProperty("LookupTable"));

  if (lookupTableProp.IsNotNull()) // is a lookuptable set?
  {
    usedLookupTable = lookupTableProp->GetLookupTable()->GetVtkLookupTable();
  }
  else
  {
    //"Image Rendering.Mode was set to use a lookup table but there is no property 'LookupTable'.
    //A default (rainbow) lookup table will be used.
    //Here have to do nothing. Warning for the user has been removed, due to unwanted console output
    //in every iteration of the rendering.
  }
  levelFilter->SetLookupTable(usedLookupTable);
}

void mitk::RegEvaluationMapper2D::ApplyOpacity( mitk::BaseRenderer* renderer )
{
  LocalStorage* localStorage = this->GetLocalStorage( renderer );
  float opacity = 1.0f;
  // check for opacity prop and use it for rendering if it exists
  GetDataNode()->GetOpacity( opacity, renderer, "opacity" );
  //set the opacity according to the properties
  SetOpacityAndRenderPass(localStorage->m_Actor, opacity);
  if ( localStorage->m_Actors->GetParts()->GetNumberOfItems() > 1 )
  {
    dynamic_cast<vtkActor*>( localStorage->m_Actors->GetParts()->GetItemAsObject(0) )->GetProperty()->SetOpacity(opacity);
  }
}

void mitk::RegEvaluationMapper2D::Update(mitk::BaseRenderer* renderer)
{

  bool visible = true;
  GetDataNode()->GetVisibility(visible, renderer, "visible");

  if ( !visible )
  {
    return;
  }

  mitk::Image* data  = const_cast<mitk::Image *>( this->GetTargetImage() );
  if ( data == nullptr )
  {
    return;
  }

  // Calculate time step of the input data for the specified renderer (integer value)
  this->CalculateTimeStep( renderer );

  LocalStorage *localStorage = m_LSH.GetLocalStorage(renderer);

  // Check if time step is valid
  const TimeGeometry *dataTimeGeometry = data->GetTimeGeometry();
  if ( ( dataTimeGeometry == nullptr )
    || ( dataTimeGeometry->CountTimeSteps() == 0 )
    || ( !dataTimeGeometry->IsValidTimeStep( this->GetTimestep() ) ) )
  {
    localStorage->m_LastUpdateTimeStep = TIMESTEP_INVALID;
    this->SetToInvalidState(localStorage);
    return;
  }

  const DataNode *node = this->GetDataNode();
  const auto* registration = this->GetRegistration();
  const auto movingTimeStep = renderer->GetTimeStep(this->GetMovingImage());
  data->UpdateOutputInformation();

  //check if something important has changed and we need to rerender
  if ( (localStorage->m_LastUpdateTime < node->GetMTime()) //was the node modified?
    || (localStorage->m_LastUpdateTime < data->GetPipelineMTime()) //Was the data modified?
    || (localStorage->m_LastUpdateTime < renderer->GetCurrentWorldPlaneGeometryUpdateTime()) //was the geometry modified?
    || (localStorage->m_LastUpdateTime < renderer->GetCurrentWorldPlaneGeometry()->GetMTime())
    || (localStorage->m_LastUpdateTime < node->GetPropertyList()->GetMTime()) //was a property modified?
    || (localStorage->m_LastUpdateTime < node->GetPropertyList(renderer)->GetMTime())
    || (localStorage->m_LastUpdateTime < this->GetTargetNode()->GetMTime()) //was the target node modified?
    || (localStorage->m_LastUpdateTime < this->GetMovingNode()->GetMTime()) //was the moving node modified?
    || (localStorage->m_LastUpdateTime < this->GetTargetNode()->GetPropertyList()->GetMTime()) //was a target node property modified?
    || (localStorage->m_LastUpdateTime < this->GetTargetNode()->GetPropertyList(renderer)->GetMTime())
    || (localStorage->m_LastUpdateTime < this->GetMovingNode()->GetPropertyList()->GetMTime()) //was a moving node property modified?
    || (localStorage->m_LastUpdateTime < this->GetMovingNode()->GetPropertyList(renderer)->GetMTime())
    || (nullptr != registration && localStorage->m_LastUpdateTime < registration->GetMTime()) //was the registration changed in place? The node does not see it.
    || (localStorage->m_LastUpdateTimeStep != this->GetTimestep())
    || (localStorage->m_LastUpdateMovingTimeStep != movingTimeStep))
  {
    this->GenerateDataForRenderer( renderer );
  }

  // since we have checked that nothing important has changed, we can set
  // m_LastUpdateTime to the current time
  localStorage->m_LastUpdateTime.Modified();
  localStorage->m_LastUpdateTimeStep = this->GetTimestep();
  localStorage->m_LastUpdateMovingTimeStep = movingTimeStep;
}

void mitk::RegEvaluationMapper2D::CalculateTimeStep(mitk::BaseRenderer* renderer)
{
  if (nullptr == renderer || nullptr == this->GetDataNode())
  {
    this->SetTimestep(0);
    return;
  }

  // The evaluation object has no time geometry of its own.
  this->SetTimestep(renderer->GetTimeStep(this->GetTargetImage()));
}

void mitk::RegEvaluationMapper2D::SetToInvalidState(LocalStorage* localStorage)
{
  // set image to nullptr, to clear the texture in 3D, because
  // the latest image is used there if the plane is out of the geometry
  // see bug-13275
  localStorage->m_EvaluationImage = nullptr;
  localStorage->m_Mapper->SetInputData(localStorage->m_EmptyPolyData);
  localStorage->m_slicedTargetImage = nullptr;
  localStorage->m_slicedMappedImage = nullptr;
}

void mitk::RegEvaluationMapper2D::SetDefaultProperties(mitk::DataNode* node, mitk::BaseRenderer* renderer, bool overwrite)
{
  mitk::RegEvaluationObject* regEval = dynamic_cast<mitk::RegEvaluationObject*>(node->GetData());

  if(!regEval)
  {
    return;
  }

  // Properties common for both images and segmentations
  node->AddProperty( "depthOffset", mitk::FloatProperty::New( 0.0 ), renderer, overwrite );
  if(regEval->GetTargetImage() && regEval->GetTargetImage()->IsRotated()) node->AddProperty( "reslice interpolation", mitk::VtkResliceInterpolationProperty::New(VTK_RESLICE_CUBIC) );
  else node->AddProperty( "reslice interpolation", mitk::VtkResliceInterpolationProperty::New() );
  node->AddProperty( "texture interpolation", mitk::BoolProperty::New( false ) );  // set to user configurable default value (see global options)
  node->AddProperty( "in plane resample extent by geometry", mitk::BoolProperty::New( false ) );
  node->AddProperty( "bounding box", mitk::BoolProperty::New( false ) );

  mitk::RenderingModeProperty::Pointer renderingModeProperty = mitk::RenderingModeProperty::New();
  node->AddProperty( "Image Rendering.Mode", renderingModeProperty);

  // Set default grayscale look-up table
  mitk::LookupTable::Pointer mitkLut = mitk::LookupTable::New();
  mitk::LookupTableProperty::Pointer mitkLutProp = mitk::LookupTableProperty::New();
  mitkLutProp->SetLookupTable(mitkLut);
  node->SetProperty("LookupTable", mitkLutProp);

  node->AddProperty( "opacity", mitk::FloatProperty::New(1.0f), renderer, overwrite );
  node->AddProperty( "color", ColorProperty::New(1.0,1.0,1.0), renderer, overwrite );
  node->AddProperty( "binary", mitk::BoolProperty::New( false ), renderer, overwrite );
  node->AddProperty("layer", mitk::IntProperty::New(0), renderer, overwrite);

  node->AddProperty(mitk::nodeProp_RegEvalStyle, mitk::RegEvalStyleProperty::New(0), renderer, overwrite);
  node->AddProperty(mitk::nodeProp_RegEvalBlendFactor, mitk::IntProperty::New(50), renderer, overwrite);
  node->AddProperty(mitk::nodeProp_RegEvalCheckerCount, mitk::IntProperty::New(3), renderer, overwrite);
  node->AddProperty(mitk::nodeProp_RegEvalTargetContour, mitk::BoolProperty::New(true), renderer, overwrite);
  node->AddProperty(mitk::nodeProp_RegEvalWipeStyle, mitk::RegEvalWipeStyleProperty::New(0), renderer, overwrite);
  node->AddProperty(mitk::nodeProp_RegEvalCurrentPosition, mitk::Point3dProperty::New(mitk::Point3D()), renderer, overwrite);

  Superclass::SetDefaultProperties(node, renderer, overwrite);
}

mitk::RegEvaluationMapper2D::LocalStorage* mitk::RegEvaluationMapper2D::GetLocalStorage(mitk::BaseRenderer* renderer)
{
  return m_LSH.GetLocalStorage(renderer);
}

void mitk::RegEvaluationMapper2D::TransformActor(mitk::BaseRenderer* renderer)
{
  LocalStorage *localStorage = m_LSH.GetLocalStorage(renderer);
  //get the transformation matrix of the reslicer in order to render the slice as axial, coronal or sagittal
  vtkSmartPointer<vtkTransform> trans = vtkSmartPointer<vtkTransform>::New();
  vtkSmartPointer<vtkMatrix4x4> matrix = localStorage->m_Reslicer->GetResliceAxes();
  trans->SetMatrix(matrix);
  //transform the plane/contour (the actual actor) to the corresponding view (axial, coronal or sagittal)
  localStorage->m_Actor->SetUserTransform(trans);
  //transform the origin to center based coordinates, because MITK is center based.
  localStorage->m_Actor->SetPosition( -0.5*localStorage->m_mmPerPixel[0], -0.5*localStorage->m_mmPerPixel[1], 0.0);

  if ( localStorage->m_Actors->GetNumberOfPaths() > 1 )
  {
    vtkActor* secondaryActor = dynamic_cast<vtkActor*>( localStorage->m_Actors->GetParts()->GetItemAsObject(0) );
    secondaryActor->SetUserTransform(trans);
    secondaryActor->SetPosition( -0.5*localStorage->m_mmPerPixel[0], -0.5*localStorage->m_mmPerPixel[1], 0.0);
  }
}

bool mitk::RegEvaluationMapper2D::RenderingGeometryIntersectsImage( const PlaneGeometry* renderingGeometry, SlicedGeometry3D* imageGeometry )
{
  // if either one of the two geometries is nullptr we return true
  // for safety reasons
  if ( renderingGeometry == nullptr || imageGeometry == nullptr )
    return true;

  // get the distance for the first cornerpoint
  ScalarType initialDistance = renderingGeometry->SignedDistance( imageGeometry->GetCornerPoint( 0 ) );
  for( int i=1; i<8; i++ )
  {
    mitk::Point3D cornerPoint = imageGeometry->GetCornerPoint( i );

    // get the distance to the other cornerpoints
    ScalarType distance = renderingGeometry->SignedDistance( cornerPoint );

    // if it has not the same signing as the distance of the first point
    if ( initialDistance * distance < 0 )
    {
      // we have an intersection and return true
      return true;
    }
  }

  // all distances have the same sign, no intersection and we return false
  return false;
}

mitk::RegEvaluationMapper2D::LocalStorage::~LocalStorage()
{
}

mitk::RegEvaluationMapper2D::LocalStorage::LocalStorage()
{
  m_TargetLevelWindowFilter = vtkSmartPointer<vtkMitkLevelWindowFilter>::New();
  m_MappedLevelWindowFilter = vtkSmartPointer<vtkMitkLevelWindowFilter>::New();

  m_TargetExtractFilter = vtkSmartPointer<vtkImageExtractComponents>::New();
  m_MappedExtractFilter = vtkSmartPointer<vtkImageExtractComponents>::New();

  m_TargetLuminanceFilter = vtkSmartPointer<vtkImageLuminance>::New();
  m_MappedLuminanceFilter = vtkSmartPointer<vtkImageLuminance>::New();

  m_TargetColorExtractFilter = vtkSmartPointer<vtkImageExtractComponents>::New();
  m_MappedColorExtractFilter = vtkSmartPointer<vtkImageExtractComponents>::New();

  m_mmPerPixel = nullptr;

  //Do as much actions as possible in here to avoid double executions.
  m_Plane = vtkSmartPointer<vtkPlaneSource>::New();
  m_Texture = vtkSmartPointer<vtkTexture>::New();
  m_DefaultLookupTable = vtkSmartPointer<vtkLookupTable>::New();
  m_ColorLookupTable = vtkSmartPointer<vtkLookupTable>::New();
  m_Mapper = vtkSmartPointer<vtkPolyDataMapper>::New();
  m_Actor = vtkSmartPointer<vtkActor>::New();
  m_Actors = vtkSmartPointer<vtkPropAssembly>::New();
  m_Reslicer = mitk::ExtractSliceFilter::New();
  m_EvaluationImage = vtkSmartPointer<vtkImageData>::New();
  m_EmptyPolyData = vtkSmartPointer<vtkPolyData>::New();

  mitk::LookupTable::Pointer mitkLUT = mitk::LookupTable::New();
  //built a default lookuptable
  mitkLUT->SetType(mitk::LookupTable::GRAYSCALE);
  m_DefaultLookupTable = mitkLUT->GetVtkLookupTable();

  mitkLUT->SetType(mitk::LookupTable::JET);
  m_ColorLookupTable = mitkLUT->GetVtkLookupTable();

  //do not repeat the texture (the image)
  m_Texture->RepeatOff();

  //set the mapper for the actor
  m_Actor->SetMapper( m_Mapper );

  vtkSmartPointer<vtkActor> outlineShadowActor = vtkSmartPointer<vtkActor>::New();
  outlineShadowActor->SetMapper( m_Mapper );

  m_Actors->AddPart( outlineShadowActor );
  m_Actors->AddPart( m_Actor );
}
