/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <type_traits>

#include <itkInterpolateImageFunction.h>
#include <itkNearestNeighborInterpolateImageFunction.h>
#include <itkLinearInterpolateImageFunction.h>
#include <itkBSplineInterpolateImageFunction.h>
#include <itkWindowedSincInterpolateImageFunction.h>
#include <itkRGBPixel.h>
#include <itkRGBAPixel.h>

#include <mitkImageAccessByItk.h>
#include <mitkImageCast.h>
#include <mitkGeometry3D.h>
#include <mitkImageToItk.h>
#include <mitkImageTimeSelector.h>
#include <mitkLabelSetImage.h>

#include <mapRegistration.h>

#include <mitkImageMappingHelper.h>
#include <mitkRegistrationHelper.h>

template <typename TImage>
typename ::itk::InterpolateImageFunction<TImage>::Pointer
generateInterpolator(mitk::ImageMappingInterpolator::Type interpolatorType)
{
  using PixelType = typename TImage::PixelType;

  if constexpr (!std::is_arithmetic_v<PixelType>)
  {
    // Composite pixel types (RGB, RGBA) only support NearestNeighbor and Linear.
    // BSpline and WindowedSinc require scalar arithmetic and won't compile for these types.
    if (interpolatorType == mitk::ImageMappingInterpolator::NearestNeighbor)
      return ::itk::NearestNeighborInterpolateImageFunction<TImage>::New();

    return ::itk::LinearInterpolateImageFunction<TImage>::New();
  }
  else
  {
    typedef ::itk::InterpolateImageFunction<TImage> BaseInterpolatorType;
    typename BaseInterpolatorType::Pointer result;

    switch (interpolatorType)
    {
    case mitk::ImageMappingInterpolator::NearestNeighbor:
      {
        result = ::itk::NearestNeighborInterpolateImageFunction<TImage>::New();
        break;
      }
    case mitk::ImageMappingInterpolator::BSpline_3:
      {
        typename ::itk::BSplineInterpolateImageFunction<TImage>::Pointer spInterpolator =
          ::itk::BSplineInterpolateImageFunction<TImage>::New();
        spInterpolator->SetSplineOrder(3);
        result = spInterpolator;
        break;
      }
    case mitk::ImageMappingInterpolator::WSinc_Hamming:
      {
        result = ::itk::WindowedSincInterpolateImageFunction<TImage, 4>::New();
        break;
      }
    case mitk::ImageMappingInterpolator::WSinc_Welch:
      {
        result = ::itk::WindowedSincInterpolateImageFunction<TImage, 4,
          ::itk::Function::WelchWindowFunction<4>>::New();
        break;
      }
    default:
      {
        result = ::itk::LinearInterpolateImageFunction<TImage>::New();
        break;
      }
    }

    return result;
  }
}

namespace
{
  /** Convert a scalar double value to the given pixel type.
   *  For scalar types this performs a static_cast.
   *  For composite types (RGBPixel, RGBAPixel) all components are filled with the value. */
  template <typename TPixelType>
  TPixelType ConvertToPixelValue(double value)
  {
    if constexpr (std::is_arithmetic_v<TPixelType>)
    {
      return static_cast<TPixelType>(value);
    }
    else
    {
      TPixelType result;
      result.Fill(static_cast<typename TPixelType::ComponentType>(value));
      return result;
    }
  }
}

template <typename TPixelType, unsigned int VImageDimension >
void doMITKMap(const ::itk::Image<TPixelType,VImageDimension>* input, mitk::ImageMappingHelper::ResultImageType::Pointer& result, const mitk::ImageMappingHelper::RegistrationType*& registration,
  bool throwOnOutOfInputAreaError, const double& paddingValue, const mitk::ImageMappingHelper::ResultImageGeometryType*& resultGeometry,
  bool throwOnMappingError, const double& errorValue, mitk::ImageMappingInterpolator::Type interpolatorType)
{
  typedef ::map::core::Registration<VImageDimension,VImageDimension> ConcreteRegistrationType;
  typedef ::map::core::ImageMappingTask<ConcreteRegistrationType, ::itk::Image<TPixelType,VImageDimension>, ::itk::Image<TPixelType,VImageDimension> > MappingTaskType;
  typename MappingTaskType::Pointer spTask = MappingTaskType::New();

  typedef typename MappingTaskType::ResultImageDescriptorType ResultImageDescriptorType;
  typename ResultImageDescriptorType::Pointer resultDescriptor;

  //check if image and result geometry fits the passed registration
  /////////////////////////////////////////////////////////////////
  if (registration->getMovingDimensions()!=VImageDimension)
  {
    map::core::OStringStream str;
    str << "Dimension of MITK image ("<<VImageDimension<<") does not equal the moving dimension of the registration object ("<<registration->getMovingDimensions()<<").";
    throw mitk::AccessByItkException(str.str());
  }

  if (registration->getTargetDimensions()!=VImageDimension)
  {
    map::core::OStringStream str;
    str << "Dimension of MITK image ("<<VImageDimension<<") does not equal the target dimension of the registration object ("<<registration->getTargetDimensions()<<").";
    throw mitk::AccessByItkException(str.str());
  }

  const ConcreteRegistrationType* castedReg = dynamic_cast<const ConcreteRegistrationType*>(registration);

  if (registration->getTargetDimensions()==2 && resultGeometry)
  {
    mitk::ImageMappingHelper::ResultImageGeometryType::BoundsArrayType bounds = resultGeometry->GetBounds();

    if (bounds[4]!=0 || bounds[5]!=0)
    {
      //array "bounds" is constructed as [min Dim1, max Dim1, min Dim2, max Dim2, min Dim3, max Dim3]
      //therefore [4] and [5] must be 0

      map::core::OStringStream str;
      str << "Dimension of defined result geometry does not equal the target dimension of the registration object ("<<registration->getTargetDimensions()<<").";
      throw mitk::AccessByItkException(str.str());
    }
  }

  //check/create resultDescriptor
  /////////////////////////
  if (resultGeometry)
  {
    resultDescriptor = ResultImageDescriptorType::New();

    typename ResultImageDescriptorType::PointType origin;
    typename ResultImageDescriptorType::SizeType size;
    typename ResultImageDescriptorType::SpacingType fieldSpacing;
    typename ResultImageDescriptorType::DirectionType matrix;

    const mitk::ImageMappingHelper::ResultImageGeometryType::BoundsArrayType geoBounds = resultGeometry->GetBounds();
    const mitk::Vector3D geoSpacing = resultGeometry->GetSpacing();
    const mitk::Point3D geoOrigin = resultGeometry->GetOrigin();
    const mitk::AffineTransform3D::MatrixType geoMatrix = resultGeometry->GetIndexToWorldTransform()->GetMatrix();

    for (unsigned int i = 0; i<VImageDimension; ++i)
    {
      origin[i] = static_cast<typename ResultImageDescriptorType::PointType::ValueType>(geoOrigin[i]);
      fieldSpacing[i] = static_cast<typename ResultImageDescriptorType::SpacingType::ValueType>(geoSpacing[i]);
      const auto voxelCount = static_cast<typename ResultImageDescriptorType::SizeType::SizeValueType>(geoBounds[(2 * i) + 1] - geoBounds[2 * i]);
      size[i] = voxelCount*fieldSpacing[i];

      if (std::floor(size[i] / fieldSpacing[i]) < std::floor(voxelCount))
      {
        // MatchPoint in the ImageMappingTask internally computes the number of voxels and floors the result
        // to ensure the discretized voxel volume is never larger then the requested real world coordinate
        // result volume. Due to imprecision in double math operations in combination with floor() this can
        // lead in loosing one slice. Such a case was just detected. To compensate for that double precision
        // error we add half a spacing to ensure the number of voxel in the dimension match.
        size[i] += 0.5 * fieldSpacing[i];
        MITK_DEBUG << "Fixed field size for ResultImageDescriptor of image mapping operation.";
      }
    }

    //Matrix extraction
    matrix.SetIdentity();
    unsigned int i;
    unsigned int j;

    /// \warning 2D MITK images could have a 3D rotation, since they have a 3x3 geometry matrix.
    /// If it is only a rotation around the transversal plane normal, it can be express with a 2x2 matrix.
    /// In this case, the ITK image conserves this information and is identical to the MITK image!
    /// If the MITK image contains any other rotation, the ITK image will have no rotation at all.
    /// Spacing is of course conserved in both cases.

    // the following loop divides by spacing now to normalize columns.
    // counterpart of InitializeByItk in mitkImage.h line 372 of revision 15092.

    // Check if information is lost
    if (  VImageDimension == 2)
    {
      if (  ( geoMatrix[0][2] != 0) ||
        ( geoMatrix[1][2] != 0) ||
        ( geoMatrix[2][0] != 0) ||
        ( geoMatrix[2][1] != 0) ||
        (( geoMatrix[2][2] != 1) &&  ( geoMatrix[2][2] != -1) ))
      {
        // The 2D MITK image contains 3D rotation information.
        // This cannot be expressed in a 2D ITK image, so the ITK image will have no rotation
      }
      else
      {
        // The 2D MITK image can be converted to an 2D ITK image without information loss!
        for ( i=0; i < 2; ++i)
        {
          for( j=0; j < 2; ++j )
          {
            matrix[i][j] = geoMatrix[i][j]/fieldSpacing[j];
          }
        }
      }
    }
    else if (VImageDimension == 3)
    {
      // Normal 3D image. Conversion possible without problem!
      for ( i=0; i < 3; ++i)
      {
        for( j=0; j < 3; ++j )
        {
          matrix[i][j] = geoMatrix[i][j]/fieldSpacing[j];
        }
      }
    }
    else
    {
      assert(0);
      throw mitk::AccessByItkException("Usage of resultGeometry for 2D images is not yet implemented.");
      /**@TODO Implement extraction of 2D-Rotation-Matrix out of 3D-Rotation-Matrix
      * to cover this case as well.
      * matrix = extract2DRotationMatrix(resultGeometry)*/
    }

    resultDescriptor->setOrigin(origin);
    resultDescriptor->setSize(size);
    resultDescriptor->setSpacing(fieldSpacing);
    resultDescriptor->setDirection(matrix);
  }

  //do the mapping
  /////////////////////////
  typedef ::itk::InterpolateImageFunction< ::itk::Image<TPixelType,VImageDimension> > BaseInterpolatorType;
  typename BaseInterpolatorType::Pointer interpolator = generateInterpolator< ::itk::Image<TPixelType,VImageDimension> >(interpolatorType);
  assert(interpolator.IsNotNull());
  spTask->setImageInterpolator(interpolator);
  spTask->setInputImage(input);
  spTask->setRegistration(castedReg);
  spTask->setResultImageDescriptor(resultDescriptor);
  spTask->setThrowOnMappingError(throwOnMappingError);
  spTask->setErrorValue(ConvertToPixelValue<TPixelType>(errorValue));
  spTask->setThrowOnPaddingError(throwOnOutOfInputAreaError);
  spTask->setPaddingValue(ConvertToPixelValue<TPixelType>(paddingValue));

  spTask->execute();
  mitk::CastToMitkImage<>(spTask->getResultImage(),result);
}


/**Helper function to ensure the mapping of all time steps of an image.*/
void doMapTimesteps(const mitk::ImageMappingHelper::InputImageType* input, mitk::Image* result, const mitk::ImageMappingHelper::RegistrationType* registration, bool throwOnOutOfInputAreaError,double paddingValue, const mitk::ImageMappingHelper::ResultImageGeometryType* resultGeometry, bool throwOnMappingError, double errorValue, mitk::ImageMappingInterpolator::Type interpolatorType)
{
  for (mitk::TimeStepType i = 0; i < input->GetTimeSteps(); ++i)
  {
    mitk::ImageMappingHelper::InputImageType::ConstPointer timeStepInput = mitk::SelectImageByTimeStep(input, i);
    mitk::ImageMappingHelper::ResultImageType::Pointer timeStepResult;

    if (timeStepInput->GetPixelType().GetNumberOfComponents() > 1)
    {
      AccessFixedTypeByItk_n(timeStepInput, doMITKMap,
        MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES_SEQ, (3),
        (timeStepResult, registration, throwOnOutOfInputAreaError, paddingValue,
         resultGeometry, throwOnMappingError, errorValue, interpolatorType));
    }
    else
    {
      AccessByItk_n(timeStepInput, doMITKMap,
        (timeStepResult, registration, throwOnOutOfInputAreaError, paddingValue,
         resultGeometry, throwOnMappingError, errorValue, interpolatorType));
    }
    mitk::ImageReadAccessor readAccess(timeStepResult);
    result->SetVolume(readAccess.GetData(), i);
  }
}


mitk::TimeGeometry::Pointer mitk::ImageMappingHelper::CreateResultTimeGeometry(const BaseData* input, const mitk::ImageMappingHelper::ResultImageGeometryType* resultGeometry)
{
  const auto timeGeometry = input->GetTimeGeometry();
  auto mappedTimeGeometry = timeGeometry->Clone();

  if (nullptr != resultGeometry)
    mappedTimeGeometry->ReplaceTimeStepGeometries(resultGeometry);

  return mappedTimeGeometry;
}


mitk::ImageMappingHelper::ResultImageType::Pointer
  mitk::ImageMappingHelper::map(const InputImageType* input, const RegistrationType* registration,
  bool throwOnOutOfInputAreaError, const double& paddingValue, const ResultImageGeometryType* resultGeometry,
  bool throwOnMappingError, const double& errorValue, mitk::ImageMappingInterpolator::Type interpolatorType)
{
  if (!registration)
  {
    mitkThrow() << "Cannot map image. Passed registration wrapper pointer is nullptr.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot map image. Passed image pointer is nullptr.";
  }

  ResultImageType::Pointer result;

  // An image of dimension 4 goes per time step even with a single one, because AccessByItk
  // takes only dimensions 2 and 3.
  if (input->GetTimeSteps() > 1 || 4 == input->GetDimension())
  {
    // Pre-allocate the result image and map each time step individually.
    // doMapTimesteps internally dispatches between scalar and composite pixel
    // types per time step.
    auto mappedTimeGeometry = CreateResultTimeGeometry(input, resultGeometry);
    result = mitk::Image::New();
    result->Initialize(input->GetPixelType(), *mappedTimeGeometry, 1, input->GetTimeSteps());

    doMapTimesteps(input, result, registration, throwOnOutOfInputAreaError,
      paddingValue, resultGeometry, throwOnMappingError, errorValue, interpolatorType);
  }
  else if (input->GetPixelType().GetNumberOfComponents() > 1)
  {
    AccessFixedTypeByItk_n(input, doMITKMap,
      MITK_ACCESSBYITK_COMPOSITE_PIXEL_TYPES_SEQ, (3),
      (result, registration, throwOnOutOfInputAreaError, paddingValue,
       resultGeometry, throwOnMappingError, errorValue, interpolatorType));
  }
  else
  {
    AccessByItk_n(input, doMITKMap,
      (result, registration, throwOnOutOfInputAreaError, paddingValue,
       resultGeometry, throwOnMappingError, errorValue, interpolatorType));
  }

  return result;
}

mitk::ImageMappingHelper::ResultImageType::Pointer
  mitk::ImageMappingHelper::map(const InputImageType* input, const MITKRegistrationType* registration,
  bool throwOnOutOfInputAreaError, const double& paddingValue, const ResultImageGeometryType* resultGeometry,
  bool throwOnMappingError, const double& errorValue, mitk::ImageMappingInterpolator::Type interpolatorType)
{
  if (!registration)
  {
    mitkThrow() << "Cannot map image. Passed registration wrapper pointer is nullptr.";
  }
  if (!registration->GetRegistration())
  {
    mitkThrow() << "Cannot map image. Passed registration wrapper contains no registration.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot map image. Passed image pointer is nullptr.";
  }

  ResultImageType::Pointer result = map(input, registration->GetRegistration(), throwOnOutOfInputAreaError, paddingValue, resultGeometry, throwOnMappingError, errorValue, interpolatorType);
  return result;
}

mitk::ImageMappingHelper::ResultImageGeometryType::Pointer
mitk::ImageMappingHelper::GenerateSuperSampledGeometry(const ResultImageGeometryType* inputGeometry, double xScaling, double yScaling, double zScaling)
{
  // Written as a negation, so that NaN is refused as well.
  if (!(xScaling > 0.0 && yScaling > 0.0 && zScaling > 0.0))
  {
    mitkThrow() << "Cannot generate super sampled geometry. All scaling factors must be greater than 0, but are "
                << xScaling << ", " << yScaling << " and " << zScaling << ".";
  }

  auto resultGeometry = inputGeometry->Clone();

  //change the pixel count and  spacing of the geometry
  mitk::BaseGeometry::BoundsArrayType geoBounds = inputGeometry->GetBounds();
  auto oldSpacing = inputGeometry->GetSpacing();
  mitk::Vector3D geoSpacing;

  geoSpacing[0] = oldSpacing[0] / xScaling;
  geoSpacing[1] = oldSpacing[1] / yScaling;
  geoSpacing[2] = oldSpacing[2] / zScaling;

  geoBounds[1] = geoBounds[1] * xScaling;
  geoBounds[3] = geoBounds[3] * yScaling;
  geoBounds[5] = geoBounds[5] * zScaling;

  resultGeometry->SetBounds(geoBounds);
  resultGeometry->SetSpacing(geoSpacing);

  //if we change the spacing we must also correct the origin to ensure
  //that the voxel matrix still covers the same space. This is due the fact
  //that the origin is not in the corner of the voxel matrix, but in the center
  // of the voxel that is in the corner. The center of the new corner voxel
  // lies at the continuous index -0.5 + 0.5 / scaling of the old grid.
  mitk::Point3D newCornerIndex;
  newCornerIndex[0] = -0.5 + 0.5 / xScaling;
  newCornerIndex[1] = -0.5 + 0.5 / yScaling;
  newCornerIndex[2] = -0.5 + 0.5 / zScaling;

  mitk::Point3D newOrigin;
  inputGeometry->IndexToWorld(newCornerIndex, newOrigin);
  resultGeometry->SetOrigin(newOrigin);

  return resultGeometry;
}


mitk::ImageMappingHelper::ResultImageType::Pointer
  mitk::ImageMappingHelper::
  refineGeometry(const InputImageType * input, const RegistrationType * registration,
    bool throwOnError)
{
  mitk::ImageMappingHelper::ResultImageType::Pointer result = nullptr;

  if (!registration)
  {
    mitkThrow() << "Cannot refine image geometry. Passed registration pointer is nullptr.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot refine image geometry. Passed image pointer is nullptr.";
  }

  mitk::MITKRegistrationHelper::Affine3DTransformType::Pointer spTransform = mitk::MITKRegistrationHelper::getAffineMatrix(registration, false);
  if (spTransform.IsNull() && throwOnError)
  {
    mitkThrow() << "Cannot refine image geometry. Registration does not contain a suitable direct mapping kernel (3D affine transformation or compatible required).";
  }

  if (spTransform.IsNotNull())
  {
    //copy input image
    result = input->Clone();

    //refine geometries
    for (mitk::TimeStepType i = 0; i < result->GetTimeSteps(); ++i)
    { //refine every time step
      result->GetGeometry(i)->Compose(spTransform);
    }
    result->GetTimeGeometry()->Update();
  }

  return result;
}



mitk::ImageMappingHelper::ResultImageType::Pointer
  mitk::ImageMappingHelper::
  refineGeometry(const InputImageType* input, const MITKRegistrationType* registration,
  bool throwOnError)
{
  if (!registration)
  {
    mitkThrow() << "Cannot refine image geometry. Passed registration wrapper pointer is nullptr.";
  }
  if (!registration->GetRegistration())
  {
    mitkThrow() << "Cannot refine image geometry. Passed registration wrapper contains no registration.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot refine image geometry. Passed image pointer is nullptr.";
  }

  ResultImageType::Pointer result = refineGeometry(input, registration->GetRegistration(), throwOnError);
  return result;
}

bool
  mitk::ImageMappingHelper::
  canRefineGeometry(const RegistrationType* registration)
{
  bool result = true;

  if (!registration)
  {
    mitkThrow() << "Cannot check refine capability of registration. Passed registration pointer is nullptr.";
  }

  //if the helper does not return null, we can refine the geometry.
  result = mitk::MITKRegistrationHelper::getAffineMatrix(registration,false).IsNotNull();

  return result;
}

bool
  mitk::ImageMappingHelper::
  canRefineGeometry(const MITKRegistrationType* registration)
{
  if (!registration)
  {
    mitkThrow() << "Cannot check refine capability of registration. Passed registration wrapper pointer is nullptr.";
  }
  if (!registration->GetRegistration())
  {
    mitkThrow() << "Cannot check refine capability of registration. Passed registration wrapper contains no registration.";
  }

  return canRefineGeometry(registration->GetRegistration());
}

