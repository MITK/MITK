/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkMAPAlgorithmParameterHelper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkProperties.h>
#include <mitkRegistrationKernelHelper.h>
#include <mitkRigidRegistrationHelper.h>
#include <mitkStringProperty.h>

#include <mapDefaultKernelInverter.h>
#include <mapFieldRepresentationDescriptor.h>
#include <mapGenericVectorFieldTransform.h>
#include <mapNullRegistrationKernel.h>
#include <mapPreCachedRegistrationKernel.h>
#include <mapRegistrationManipulator.h>

#include <itkAffineTransform.h>
#include <itkEuler3DTransform.h>

#include <cmath>
#include <future>
#include <numbers>
#include <shared_mutex>
#include <thread>

class mitkRigidRegistrationHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRigidRegistrationHelperTestSuite);
  MITK_TEST(Identity_MapsPointsOntoThemselves);
  MITK_TEST(StartOffset_Translates);
  MITK_TEST(EulerConvention_RzRxRy);
  MITK_TEST(EulerAnglesCenterAndTranslation_MapKnownPoint);
  MITK_TEST(InverseKernel_InverseAtGimbalMinus90);
  MITK_TEST(CenterInTargetSpace_MovedByStartOffset);
  MITK_TEST(BaseRegistration_CombinedIntoMatrixKernels);
  MITK_TEST(Decomposition_RoundTrip);
  MITK_TEST(Decomposition_RoundTripAtGimbalMinus90);
  MITK_TEST(Decomposition_CombinedEighthTurnsMapAsQuarterTurn);
  MITK_TEST(Decomposition_Affine);
  MITK_TEST(Decomposition_NearlyRigidForeignKernelExactAtCenter);
  MITK_TEST(Decomposition_NoMatrixKernel);
  MITK_TEST(BaseRegistration_CopyOfAffineMapsAsBase);
  MITK_TEST(MapThroughBase_RotationAroundThePlacedCenterKeepsItInPlace);
  MITK_TEST(MapThroughBase_NothingForALazyKernelWhichStaysLazy);
  MITK_TEST(MapThroughBase_NothingForAMissingKernel);
  MITK_TEST(BaseRegistration_ReportsThePlacedCenterInMovingSpace);
  MITK_TEST(BaseRegistration_MatrixReportsItsCenter);
  MITK_TEST(IsRigid_OnlyRotations);
  MITK_TEST(ChangeRigidTransform_RotationKeepsCenterAndTranslation);
  MITK_TEST(ChangeRigidTransform_CenterKeepsMapping);
  MITK_TEST(ChangeRigidTransform_TargetCenterStaysPut);
  MITK_TEST(ChangeRigidTransform_TargetCenterStaysPutAtGimbalMinus90);
  MITK_TEST(ChangeRigidTransform_CurrentValuesChangeNothing);
  MITK_TEST(ChangeRigidTransform_Idempotent);
  MITK_TEST(ChangeRigidTransform_TargetCenterWithTranslationRefused);
  MITK_TEST(MatrixRegistration_Rigid);
  MITK_TEST(MatrixRegistration_NearlyRigidReproducedByItsParameters);
  MITK_TEST(MatrixRegistration_PermutationAtGimbalMinus90);
  MITK_TEST(MatrixRegistration_SineJustAboveOneStaysFinite);
  MITK_TEST(MatrixRegistration_Affine);
  MITK_TEST(MatrixRegistration_Singular_Throws);
  MITK_TEST(GenerateMatrixRegistration_NonFiniteInverse_Throws);
  MITK_TEST(GenerateRigidRegistration_NonFiniteOffset_Throws);
  MITK_TEST(BaseRegistration_NonFiniteCombination_Throws);
  MITK_TEST(ReplaceableTransform_MatrixRegistration);
  MITK_TEST(ReplaceableTransform_NotForFields);
  MITK_TEST(ReplaceTransform_KeepsIdentityChangesAlgorithm);
  MITK_TEST(ReplaceTransform_Matrix);
  MITK_TEST(ReplaceTransform_RefusedWhileInUse);
  CPPUNIT_TEST_SUITE_END();

  using RegistrationType = mitk::RigidRegistrationHelper::RegistrationType;
  using PointType = RegistrationType::DirectMappingType::InputPointType;

  static PointType MakePoint(double x, double y, double z)
  {
    PointType point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  static mitk::Vector3D MakeVector(double x, double y, double z)
  {
    mitk::Vector3D vector;
    mitk::FillVector3D(vector, x, y, z);
    return vector;
  }

  static PointType MapDirect(const RegistrationType* registration, const PointType& point)
  {
    PointType result;
    CPPUNIT_ASSERT(registration->getDirectMapping().mapPoint(point, result));
    return result;
  }

  static PointType MapInverse(const RegistrationType* registration, const PointType& point)
  {
    PointType result;
    CPPUNIT_ASSERT(registration->getInverseMapping().mapPoint(point, result));
    return result;
  }

  static void AssertPointsEqual(const PointType& expected, const PointType& actual, double tolerance = 1e-9)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("component " + std::to_string(i), expected[i], actual[i], tolerance);
    }
  }

  /** R = Rz Rx Ry applied to p, written out to state the convention independently of ITK. */
  static PointType RotateZXY(const mitk::Vector3D& anglesDeg, const PointType& p)
  {
    const double deg = std::numbers::pi / 180.0;
    const double cx = std::cos(anglesDeg[0] * deg), sx = std::sin(anglesDeg[0] * deg);
    const double cy = std::cos(anglesDeg[1] * deg), sy = std::sin(anglesDeg[1] * deg);
    const double cz = std::cos(anglesDeg[2] * deg), sz = std::sin(anglesDeg[2] * deg);

    const PointType afterY = MakePoint(cy * p[0] + sy * p[2], p[1], -sy * p[0] + cy * p[2]);
    const PointType afterX = MakePoint(afterY[0], cx * afterY[1] - sx * afterY[2], sx * afterY[1] + cx * afterY[2]);
    return MakePoint(cz * afterX[0] - sz * afterX[1], sz * afterX[0] + cz * afterX[1], afterX[2]);
  }

  using MatrixType = mitk::MatrixKernelDecomposition::MatrixType;

  /** The matrix of RotateZXY(), column by column. */
  static MatrixType RotationMatrix(const mitk::Vector3D& anglesDeg)
  {
    MatrixType matrix;

    for (unsigned int column = 0; column < 3; ++column)
    {
      const auto image = RotateZXY(anglesDeg, MakePoint(0 == column ? 1.0 : 0.0, 1 == column ? 1.0 : 0.0, 2 == column ? 1.0 : 0.0));

      for (unsigned int row = 0; row < 3; ++row)
        matrix[row][column] = image[row];
    }

    return matrix;
  }

  static mitk::Point3D ToMitkPoint(const PointType& point)
  {
    mitk::Point3D result;

    for (unsigned int i = 0; i < 3; ++i)
      result[i] = point[i];

    return result;
  }

  static PointType ToPoint(const mitk::Point3D& point)
  {
    return MakePoint(point[0], point[1], point[2]);
  }

  static mitk::RigidTransformParameters MakeParameters(const mitk::Vector3D& rotationDeg, const mitk::Vector3D& translation,
    const PointType& center)
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = rotationDeg;
    parameters.m_Translation = translation;
    parameters.m_Center = ToMitkPoint(center);
    return parameters;
  }

  static mitk::RigidTransformParameters CurrentParameters()
  {
    return MakeParameters(MakeVector(10.0, -20.0, 35.0), MakeVector(1.0, 2.0, -3.0), MakePoint(12.5, -40.0, 88.0));
  }

  static void AssertParametersEqual(const mitk::RigidTransformParameters& expected, const mitk::RigidTransformParameters& actual)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("rotation " + std::to_string(i), expected.m_RotationDeg[i], actual.m_RotationDeg[i], 1e-9);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("translation " + std::to_string(i), expected.m_Translation[i], actual.m_Translation[i], 1e-9);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("center " + std::to_string(i), expected.m_Center[i], actual.m_Center[i], 1e-9);
    }
  }

  static void AssertFinite(const mitk::RigidTransformParameters& parameters)
  {
    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_MESSAGE("rotation " + std::to_string(i), std::isfinite(parameters.m_RotationDeg[i]));
      CPPUNIT_ASSERT_MESSAGE("translation " + std::to_string(i), std::isfinite(parameters.m_Translation[i]));
    }
  }

  static void AssertDecompositionsEqual(const mitk::MatrixKernelDecomposition& expected, const mitk::MatrixKernelDecomposition& actual)
  {
    for (unsigned int row = 0; row < 3; ++row)
    {
      for (unsigned int column = 0; column < 3; ++column)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("matrix " + std::to_string(row) + "," + std::to_string(column),
          expected.m_Matrix[row][column], actual.m_Matrix[row][column], 1e-9);
      }

      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("offset " + std::to_string(row), expected.m_Offset[row], actual.m_Offset[row], 1e-9);
    }
  }

  static mitk::MatrixKernelDecomposition DecomposeDirect(const RegistrationType* registration)
  {
    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(registration->getDirectMapping());
    CPPUNIT_ASSERT(decomposition.has_value());
    return *decomposition;
  }

  static void AssertMapsAlike(const RegistrationType* expected, const RegistrationType* actual)
  {
    for (const auto& point : { MakePoint(0.0, 0.0, 0.0), MakePoint(30.0, 7.0, -12.0), MakePoint(-5.0, 60.0, 4.0) })
    {
      AssertPointsEqual(MapDirect(expected, point), MapDirect(actual, point));
      AssertPointsEqual(MapInverse(expected, point), MapInverse(actual, point));
    }
  }

  static MatrixType AffineMatrix()
  {
    MatrixType matrix;
    matrix.SetIdentity();
    matrix[0][0] = 2.0;
    matrix[1][2] = 0.5;
    return matrix;
  }

  static ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer CreateEulerKernel()
  {
    auto transform = itk::Euler3DTransform<::map::core::continuous::ScalarType>::New();
    transform->SetRotation(0.0, 0.0, 0.5);

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);
    return kernel;
  }

  using FieldTransformType = ::itk::GenericVectorFieldTransform<::map::core::continuous::ScalarType, 3, 3>;
  using FieldType = FieldTransformType::GenericVectorFieldType;

  /** A displacement field of 3 x 3 x 3 samples from the origin, spacing 1, all displaced by (1, 0, 0). */
  static FieldType::Pointer CreateField()
  {
    auto field = FieldType::New();
    FieldType::SizeType size;
    size.Fill(3);
    field->SetRegions(FieldType::RegionType(size));
    field->Allocate();
    FieldType::PixelType displacement;
    displacement.Fill(0.0);
    displacement[0] = 1.0;
    field->FillBuffer(displacement);
    return field;
  }

  /** A kernel of CreateField(). */
  static ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer CreateFieldKernel()
  {
    auto transform = FieldTransformType::New();
    transform->SetDisplacementField(CreateField());

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);
    return kernel;
  }

  static RegistrationType::Pointer CreateRegistration(RegistrationType::DirectMappingType* directKernel,
    RegistrationType::InverseMappingType* inverseKernel)
  {
    auto registration = RegistrationType::New();
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
    manipulator.setDirectMapping(directKernel);
    manipulator.setInverseMapping(inverseKernel);
    return registration;
  }

  static const RegistrationType* Get3DRegistration(const mitk::MAPRegistrationWrapper* wrapper)
  {
    const auto* registration = dynamic_cast<const RegistrationType*>(wrapper->GetRegistration());
    CPPUNIT_ASSERT(nullptr != registration);
    return registration;
  }

public:
  void Identity_MapsPointsOntoThemselves()
  {
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(mitk::RigidTransformParameters());
    const auto point = MakePoint(1.5, -2.0, 30.0);

    AssertPointsEqual(point, MapDirect(registration, point));
    AssertPointsEqual(point, MapInverse(registration, point));
  }

  void StartOffset_Translates()
  {
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(
      mitk::RigidTransformParameters(), MakeVector(10.0, -5.0, 2.0));

    AssertPointsEqual(MakePoint(11.0, -5.0, 5.0), MapDirect(registration, MakePoint(1.0, 0.0, 3.0)));
    AssertPointsEqual(MakePoint(1.0, 0.0, 3.0), MapInverse(registration, MakePoint(11.0, -5.0, 5.0)));
  }

  void EulerConvention_RzRxRy()
  {
    // Rotating (0, 0, 1) by 90 degrees around y, then x, then z gives (0, 1, 0); every other
    // order of the three rotations gives a different point.
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(90.0, 90.0, 90.0);
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    AssertPointsEqual(MakePoint(0.0, 1.0, 0.0), MapDirect(registration, MakePoint(0.0, 0.0, 1.0)));
  }

  void EulerAnglesCenterAndTranslation_MapKnownPoint()
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(10.0, -20.0, 35.0);
    parameters.m_Translation = MakeVector(1.0, 2.0, -3.0);
    parameters.m_Center[0] = 12.5;
    parameters.m_Center[1] = -40.0;
    parameters.m_Center[2] = 88.0;

    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    const auto point = MakePoint(30.0, 7.0, -12.0);
    const auto rotated = RotateZXY(parameters.m_RotationDeg,
      MakePoint(point[0] - parameters.m_Center[0], point[1] - parameters.m_Center[1], point[2] - parameters.m_Center[2]));
    const auto expected = MakePoint(rotated[0] + parameters.m_Center[0] + parameters.m_Translation[0],
                                    rotated[1] + parameters.m_Center[1] + parameters.m_Translation[1],
                                    rotated[2] + parameters.m_Center[2] + parameters.m_Translation[2]);

    AssertPointsEqual(expected, MapDirect(registration, point));
    AssertPointsEqual(point, MapInverse(registration, expected));
  }

  void InverseKernel_InverseAtGimbalMinus90()
  {
    // The inverse rotation has X = -90 deg, where only Y - Z is determined.
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(0.0, 90.0, -90.0);
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    for (const auto& point : { MakePoint(1.0, 0.0, 0.0), MakePoint(30.0, 7.0, -12.0) })
      AssertPointsEqual(point, MapInverse(registration, MapDirect(registration, point)));
  }

  void CenterInTargetSpace_MovedByStartOffset()
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(0.0, 0.0, 90.0);
    parameters.m_Center[0] = 15.0;
    parameters.m_Center[1] = 0.0;
    parameters.m_Center[2] = 0.0;

    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(
      parameters, MakeVector(10.0, 0.0, 0.0), mitk::RigidTransformCenterSpace::Target);

    // The moving point that the start offset places onto the target center stays there under the rotation.
    AssertPointsEqual(MakePoint(15.0, 0.0, 0.0), MapDirect(registration, MakePoint(5.0, 0.0, 0.0)));
    AssertPointsEqual(MakePoint(15.0, 1.0, 0.0), MapDirect(registration, MakePoint(6.0, 0.0, 0.0)));
  }

  void BaseRegistration_CombinedIntoMatrixKernels()
  {
    mitk::RigidTransformParameters baseParameters;
    baseParameters.m_Translation = MakeVector(5.0, 0.0, 0.0);
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(baseParameters);

    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(0.0, 0.0, 90.0);
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(
      parameters, MakeVector(0.0, 0.0, 0.0), mitk::RigidTransformCenterSpace::Moving, base);

    AssertPointsEqual(MakePoint(0.0, 6.0, 0.0), MapDirect(registration, MakePoint(1.0, 0.0, 0.0)));
    AssertPointsEqual(MakePoint(1.0, 0.0, 0.0), MapInverse(registration, MakePoint(0.0, 6.0, 0.0)));

    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::DecomposeMatrixKernel(registration->getDirectMapping()).has_value());
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::DecomposeMatrixKernel(registration->getInverseMapping()).has_value());
  }

  void Decomposition_RoundTrip()
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(10.0, 20.0, -30.0);
    parameters.m_Translation = MakeVector(1.0, 2.0, 3.0);
    parameters.m_Center[0] = 4.0;
    parameters.m_Center[1] = 5.0;
    parameters.m_Center[2] = 6.0;

    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);
    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(registration->getDirectMapping());

    CPPUNIT_ASSERT(decomposition.has_value());
    CPPUNIT_ASSERT(decomposition->m_Rigid.has_value());

    const auto& rigid = *decomposition->m_Rigid;

    for (unsigned int i = 0; i < 3; ++i)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL(parameters.m_RotationDeg[i], rigid.m_RotationDeg[i], 1e-9);
      CPPUNIT_ASSERT_DOUBLES_EQUAL(parameters.m_Translation[i], rigid.m_Translation[i], 1e-9);
      CPPUNIT_ASSERT_DOUBLES_EQUAL(parameters.m_Center[i], rigid.m_Center[i], 1e-9);

      // t = offset - c + R c
      const auto& matrix = decomposition->m_Matrix;
      const double rotatedCenter = matrix[i][0] * rigid.m_Center[0] + matrix[i][1] * rigid.m_Center[1] + matrix[i][2] * rigid.m_Center[2];
      CPPUNIT_ASSERT_DOUBLES_EQUAL(decomposition->m_Offset[i] - rigid.m_Center[i] + rotatedCenter, rigid.m_Translation[i], 1e-9);
    }

    const auto regenerated = mitk::RigidRegistrationHelper::GenerateRigidRegistration(rigid);
    const auto point = MakePoint(-7.0, 3.0, 11.0);
    AssertPointsEqual(MapDirect(registration, point), MapDirect(regenerated, point));
  }

  void Decomposition_RoundTripAtGimbalMinus90()
  {
    // At X = -90 deg only Y - Z is determined, so the reported angles may split it differently,
    // but they must give the same transform.
    const auto parameters = MakeParameters(MakeVector(-90.0, 30.0, 20.0), MakeVector(1.0, 2.0, 3.0), MakePoint(4.0, 5.0, 6.0));
    const auto registration = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters);

    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertMapsAlike(registration, mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition.m_Rigid));
  }

  void Decomposition_CombinedEighthTurnsMapAsQuarterTurn()
  {
    // The combined matrix is a product of rounded matrices, at the gimbal X = 90 deg.
    mitk::RigidTransformParameters eighthTurn;
    eighthTurn.m_RotationDeg = MakeVector(45.0, 0.0, 0.0);
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(eighthTurn);
    const auto combined = mitk::RigidRegistrationHelper::GenerateRigidRegistration(eighthTurn, MakeVector(0.0, 0.0, 0.0),
      mitk::RigidTransformCenterSpace::Moving, base);

    const auto decomposition = DecomposeDirect(combined);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertFinite(*decomposition.m_Rigid);

    const auto regenerated = mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition.m_Rigid);

    for (const auto& point : { MakePoint(0.0, 1.0, 0.0), MakePoint(30.0, 7.0, -12.0) })
      AssertPointsEqual(RotateZXY(MakeVector(90.0, 0.0, 0.0), point), MapDirect(regenerated, point));
  }

  void Decomposition_Affine()
  {
    using AffineTransformType = itk::AffineTransform<::map::core::continuous::ScalarType, 3>;
    auto transform = AffineTransformType::New();
    transform->Scale(2.0);
    AffineTransformType::OutputVectorType translation;
    translation.Fill(1.0);
    transform->SetTranslation(translation);

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);

    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(*kernel);

    CPPUNIT_ASSERT(decomposition.has_value());
    CPPUNIT_ASSERT(!decomposition->m_Rigid.has_value());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(2.0, decomposition->m_Matrix[0][0], 1e-12);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(1.0, decomposition->m_Offset[2], 1e-12);
  }

  void Decomposition_NearlyRigidForeignKernelExactAtCenter()
  {
    // A kernel made elsewhere, rigid only within the tolerance. The Euler angles are not read
    // from element [1][0], so their rotation differs from the matrix there.
    auto matrix = RotationMatrix(MakeVector(10.0, 20.0, -30.0));
    matrix[1][0] += 1e-7;
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::IsRigid(matrix));

    using AffineTransformType = itk::AffineTransform<::map::core::continuous::ScalarType, 3>;
    const auto center = MakePoint(100.0, -200.0, 300.0);
    auto transform = AffineTransformType::New();
    transform->SetCenter(center);
    transform->SetMatrix(matrix);
    AffineTransformType::OutputVectorType translation;
    translation[0] = 1.0;
    translation[1] = -2.0;
    translation[2] = 3.0;
    transform->SetTranslation(translation);

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);

    const auto decomposition = mitk::RigidRegistrationHelper::DecomposeMatrixKernel(*kernel);
    CPPUNIT_ASSERT(decomposition.has_value());
    CPPUNIT_ASSERT(decomposition->m_Rigid.has_value());
    const auto regenerated = mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition->m_Rigid);

    AssertPointsEqual(transform->TransformPoint(center), MapDirect(regenerated, center));

    // Away from the center the two rotations differ: the near-rigid case was taken.
    const auto distant = MakePoint(center[0] + 500.0, center[1], center[2]);
    CPPUNIT_ASSERT(std::abs(transform->TransformPoint(distant)[1] - MapDirect(regenerated, distant)[1]) > 1e-9);
  }

  void Decomposition_NoMatrixKernel()
  {
    const auto kernel = ::map::core::NullRegistrationKernel<3, 3>::New();

    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::DecomposeMatrixKernel(*kernel).has_value());
  }

  void BaseRegistration_CopyOfAffineMapsAsBase()
  {
    using AffineTransformType = itk::AffineTransform<::map::core::continuous::ScalarType, 3>;
    auto directTransform = AffineTransformType::New();
    directTransform->SetMatrix(AffineMatrix());
    AffineTransformType::OutputVectorType offset;
    offset[0] = 1.0;
    offset[1] = -2.0;
    offset[2] = 3.0;
    directTransform->SetOffset(offset);
    auto inverseTransform = AffineTransformType::New();
    CPPUNIT_ASSERT(directTransform->GetInverse(inverseTransform));

    auto directKernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    directKernel->setTransformModel(directTransform);
    auto inverseKernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    inverseKernel->setTransformModel(inverseTransform);
    const auto base = CreateRegistration(directKernel, inverseKernel);

    mitk::RigidTransformParameters identity;
    identity.m_Center = ToMitkPoint(MakePoint(10.0, 20.0, 30.0));
    const auto copy = mitk::RigidRegistrationHelper::GenerateRigidRegistration(identity, MakeVector(0.0, 0.0, 0.0),
      mitk::RigidTransformCenterSpace::Moving, base);

    AssertMapsAlike(base, copy);
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::DecomposeMatrixKernel(copy->getDirectMapping()).has_value());
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::DecomposeMatrixKernel(copy->getInverseMapping()).has_value());
  }

  void MapThroughBase_RotationAroundThePlacedCenterKeepsItInPlace()
  {
    // A refinement of a base that moves the moving data by 100 mm: a rotation around the unplaced
    // center would shift the data by 2 * 100 mm * sin(2.5 deg), about 8.7 mm.
    mitk::RigidTransformParameters baseParameters;
    baseParameters.m_Translation = MakeVector(100.0, 0.0, 0.0);
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(baseParameters);
    const auto movingCenter = MakePoint(10.0, 20.0, 30.0);

    const auto placed = mitk::RigidRegistrationHelper::MapThroughBase(ToMitkPoint(movingCenter), *base);
    CPPUNIT_ASSERT(placed.has_value());
    AssertPointsEqual(MakePoint(110.0, 20.0, 30.0), ToPoint(*placed));

    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(0.0, 0.0, 5.0);
    parameters.m_Center = *placed;
    const auto refined = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters, MakeVector(0.0, 0.0, 0.0),
      mitk::RigidTransformCenterSpace::Moving, base);

    AssertPointsEqual(MakePoint(110.0, 20.0, 30.0), MapDirect(refined, movingCenter));
  }

  void MapThroughBase_NothingForALazyKernelWhichStaysLazy()
  {
    const auto fieldKernel = CreateFieldKernel();
    const auto representation = ::map::core::createFieldRepresentation(*CreateField());
    const auto lazyKernel = ::map::core::DefaultKernelInverter<3, 3>::New()->invertKernel(*fieldKernel, representation, representation);
    const auto base = CreateRegistration(lazyKernel, fieldKernel);
    CPPUNIT_ASSERT_MESSAGE("Fixture: a lazy direct kernel", mitk::MAPRegistrationWrapper::KernelStatus::Lazy ==
      mitk::RegistrationKernelHelper::GetKernelStatus(base->getDirectMapping()));

    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::MapThroughBase(ToMitkPoint(MakePoint(1.0, 1.0, 1.0)), *base).has_value());
    CPPUNIT_ASSERT_MESSAGE("The kernel was not generated", mitk::MAPRegistrationWrapper::KernelStatus::Lazy ==
      mitk::RegistrationKernelHelper::GetKernelStatus(base->getDirectMapping()));
  }

  void MapThroughBase_NothingForAMissingKernel()
  {
    const auto base = CreateRegistration(::map::core::NullRegistrationKernel<3, 3>::New(), CreateEulerKernel());

    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::MapThroughBase(ToMitkPoint(MakePoint(1.0, 1.0, 1.0)), *base).has_value());
  }

  void BaseRegistration_ReportsThePlacedCenterInMovingSpace()
  {
    // The base turns the moving data and moves it by about 100 mm, so its target space and the
    // moving space are far apart where the data is.
    mitk::RigidTransformParameters baseParameters;
    baseParameters.m_RotationDeg = MakeVector(0.0, 0.0, 30.0);
    baseParameters.m_Translation = MakeVector(100.0, 0.0, 0.0);
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(baseParameters);
    const auto movingCenter = MakePoint(10.0, 20.0, 30.0);

    const auto placed = mitk::RigidRegistrationHelper::MapThroughBase(ToMitkPoint(movingCenter), *base);
    CPPUNIT_ASSERT(placed.has_value());

    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg = MakeVector(0.0, 0.0, 5.0);
    parameters.m_Center = *placed;
    const auto refined = mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters, MakeVector(0.0, 0.0, 0.0),
      mitk::RigidTransformCenterSpace::Moving, base);

    const auto decomposition = DecomposeDirect(refined);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertPointsEqual(movingCenter, ToPoint(decomposition.m_Rigid->m_Center));

    // Turning further around the reported center, as a PATCH of rotation_deg does, keeps the data's center in place.
    mitk::RigidTransformChange change;
    change.m_RotationDeg = decomposition.m_Rigid->m_RotationDeg + MakeVector(0.0, 0.0, 5.0);
    const auto turned = mitk::RigidRegistrationHelper::GenerateRigidRegistration(
      mitk::RigidRegistrationHelper::ChangeRigidTransform(*decomposition.m_Rigid, change));

    AssertPointsEqual(MapDirect(refined, movingCenter), MapDirect(turned, movingCenter));
  }

  void BaseRegistration_MatrixReportsItsCenter()
  {
    mitk::RigidTransformParameters baseParameters;
    baseParameters.m_RotationDeg = MakeVector(0.0, 0.0, 30.0);
    baseParameters.m_Translation = MakeVector(100.0, 0.0, 0.0);
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(baseParameters);
    const auto center = MakePoint(10.0, 20.0, 30.0);

    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(
      RotationMatrix(MakeVector(0.0, 0.0, 5.0)), MakeVector(1.0, 2.0, 3.0), ToMitkPoint(center), base);

    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertPointsEqual(center, ToPoint(decomposition.m_Rigid->m_Center));
  }

  void IsRigid_OnlyRotations()
  {
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::IsRigid(RotationMatrix(MakeVector(10.0, -20.0, 35.0))));
    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::IsRigid(AffineMatrix()));

    MatrixType reflection;
    reflection.SetIdentity();
    reflection[2][2] = -1.0;
    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::IsRigid(reflection));
  }

  void ChangeRigidTransform_RotationKeepsCenterAndTranslation()
  {
    const auto current = CurrentParameters();
    mitk::RigidTransformChange change;
    change.m_RotationDeg = MakeVector(0.0, 0.0, 10.0);

    auto expected = current;
    expected.m_RotationDeg = *change.m_RotationDeg;
    AssertParametersEqual(expected, mitk::RigidRegistrationHelper::ChangeRigidTransform(current, change));
  }

  void ChangeRigidTransform_CenterKeepsMapping()
  {
    const auto current = CurrentParameters();
    mitk::RigidTransformChange change;
    change.m_Center = ToMitkPoint(MakePoint(-3.0, 7.0, 20.0));

    const auto changed = mitk::RigidRegistrationHelper::ChangeRigidTransform(current, change);

    AssertPointsEqual(ToPoint(*change.m_Center), ToPoint(changed.m_Center));
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(current),
                    mitk::RigidRegistrationHelper::GenerateRigidRegistration(changed));
  }

  void ChangeRigidTransform_TargetCenterStaysPut()
  {
    const auto current = CurrentParameters();
    const auto pivot = MakePoint(30.0, 7.0, -12.0);

    mitk::RigidTransformChange change;
    change.m_RotationDeg = MakeVector(0.0, 15.0, 0.0);
    change.m_Center = ToMitkPoint(pivot);
    change.m_CenterSpace = mitk::RigidTransformCenterSpace::Target;

    const auto changed = mitk::RigidRegistrationHelper::ChangeRigidTransform(current, change);

    // The center is the moving point that the current transform maps onto the pivot, and the new
    // rotation turns around it, so that the pivot stays where it is.
    AssertPointsEqual(pivot, MapDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(current), ToPoint(changed.m_Center)));
    AssertPointsEqual(pivot, MapDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(changed), ToPoint(changed.m_Center)));

    for (unsigned int i = 0; i < 3; ++i)
      CPPUNIT_ASSERT_DOUBLES_EQUAL((*change.m_RotationDeg)[i], changed.m_RotationDeg[i], 1e-12);
  }

  void ChangeRigidTransform_TargetCenterStaysPutAtGimbalMinus90()
  {
    // The center is moved into moving space by the inverse rotation, which has X = -90 deg.
    const auto current = MakeParameters(MakeVector(0.0, 90.0, -90.0), MakeVector(1.0, 2.0, -3.0), MakePoint(12.5, -40.0, 88.0));
    const auto pivot = MakePoint(30.0, 7.0, -12.0);

    mitk::RigidTransformChange change;
    change.m_Center = ToMitkPoint(pivot);
    change.m_CenterSpace = mitk::RigidTransformCenterSpace::Target;

    const auto changed = mitk::RigidRegistrationHelper::ChangeRigidTransform(current, change);

    AssertPointsEqual(pivot, MapDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(current), ToPoint(changed.m_Center)));
  }

  void ChangeRigidTransform_CurrentValuesChangeNothing()
  {
    const auto current = CurrentParameters();
    mitk::RigidTransformChange change;
    change.m_RotationDeg = current.m_RotationDeg;
    change.m_Translation = current.m_Translation;
    change.m_Center = current.m_Center;

    AssertParametersEqual(current, mitk::RigidRegistrationHelper::ChangeRigidTransform(current, change));
  }

  void ChangeRigidTransform_Idempotent()
  {
    mitk::RigidTransformChange change;
    change.m_RotationDeg = MakeVector(0.0, 0.0, -25.0);
    change.m_Center = ToMitkPoint(MakePoint(30.0, 7.0, -12.0));
    change.m_CenterSpace = mitk::RigidTransformCenterSpace::Target;

    const auto once = mitk::RigidRegistrationHelper::ChangeRigidTransform(CurrentParameters(), change);
    const auto twice = mitk::RigidRegistrationHelper::ChangeRigidTransform(once, change);

    AssertParametersEqual(once, twice);
  }

  void ChangeRigidTransform_TargetCenterWithTranslationRefused()
  {
    mitk::RigidTransformChange change;
    change.m_Translation = MakeVector(5.0, 0.0, 0.0);
    change.m_Center = ToMitkPoint(MakePoint(10.0, 0.0, 0.0));
    change.m_CenterSpace = mitk::RigidTransformCenterSpace::Target;

    // The center is derived from the transform the translation replaces, so applying
    // the same change twice would move it.
    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::ChangeRigidTransform(CurrentParameters(), change), mitk::Exception);
  }

  void MatrixRegistration_Rigid()
  {
    const auto matrix = RotationMatrix(MakeVector(10.0, 20.0, -30.0));
    const auto offset = MakeVector(1.0, 2.0, 3.0);
    const auto center = ToMitkPoint(MakePoint(4.0, 5.0, 6.0));

    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, offset, center);

    const auto point = MakePoint(-7.0, 3.0, 11.0);
    const auto rotated = RotateZXY(MakeVector(10.0, 20.0, -30.0), point);
    const auto expected = MakePoint(rotated[0] + offset[0], rotated[1] + offset[1], rotated[2] + offset[2]);
    AssertPointsEqual(expected, MapDirect(registration, point));
    AssertPointsEqual(point, MapInverse(registration, expected));

    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertPointsEqual(ToPoint(center), ToPoint(decomposition.m_Rigid->m_Center));
    AssertDecompositionsEqual(decomposition,
      DecomposeDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition.m_Rigid)));
  }

  void MatrixRegistration_NearlyRigidReproducedByItsParameters()
  {
    auto matrix = RotationMatrix(MakeVector(10.0, 20.0, -30.0));
    matrix[0][1] += 1e-7;
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::IsRigid(matrix));

    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, MakeVector(1.0, 2.0, 3.0),
      ToMitkPoint(MakePoint(4.0, 5.0, 6.0)));

    // Writing back what the registration reports gives the registration again.
    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertDecompositionsEqual(decomposition,
      DecomposeDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition.m_Rigid)));
  }

  void MatrixRegistration_PermutationAtGimbalMinus90()
  {
    // A rotation with X = -90 deg, Y = -90 deg and Z = 0; at X = -90 deg only Y - Z is determined.
    MatrixType matrix;
    matrix.Fill(0.0);
    matrix[0][2] = -1.0;
    matrix[1][0] = 1.0;
    matrix[2][1] = -1.0;
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::IsRigid(matrix));

    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, MakeVector(0.0, 0.0, 0.0),
      ToMitkPoint(MakePoint(0.0, 0.0, 0.0)));

    AssertPointsEqual(MakePoint(0.0, 1.0, 0.0), MapDirect(registration, MakePoint(1.0, 0.0, 0.0)));
    AssertPointsEqual(MakePoint(1.0, 0.0, 0.0), MapInverse(registration, MakePoint(0.0, 1.0, 0.0)));
  }

  void MatrixRegistration_SineJustAboveOneStaysFinite()
  {
    // A quarter turn around x whose sine is rounded just above 1: still a rotation within the
    // tolerance, so it is taken by its Euler angles.
    auto matrix = RotationMatrix(MakeVector(90.0, 0.0, 0.0));
    matrix[2][1] = std::nextafter(1.0, 2.0);
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::IsRigid(matrix));

    const auto offset = MakeVector(0.0, 0.0, 0.0);
    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, offset,
      ToMitkPoint(MakePoint(0.0, 0.0, 0.0)));

    AssertPointsEqual(MakePoint(0.0, 0.0, 1.0), MapDirect(registration, MakePoint(0.0, 1.0, 0.0)));
    AssertPointsEqual(MakePoint(0.0, 1.0, 0.0), MapInverse(registration, MakePoint(0.0, 0.0, 1.0)));

    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(decomposition.m_Rigid.has_value());
    AssertFinite(*decomposition.m_Rigid);

    mitk::MatrixKernelDecomposition expected;
    expected.m_Matrix = matrix;
    expected.m_Offset = offset;
    AssertDecompositionsEqual(expected,
      DecomposeDirect(mitk::RigidRegistrationHelper::GenerateRigidRegistration(*decomposition.m_Rigid)));
  }

  void MatrixRegistration_Affine()
  {
    const auto center = ToMitkPoint(MakePoint(4.0, 5.0, 6.0));
    const auto registration = mitk::RigidRegistrationHelper::GenerateMatrixRegistration(AffineMatrix(), MakeVector(1.0, -2.0, 3.0), center);

    AssertPointsEqual(MakePoint(3.0, 1.5, 6.0), MapDirect(registration, MakePoint(1.0, 2.0, 3.0)));
    AssertPointsEqual(MakePoint(1.0, 2.0, 3.0), MapInverse(registration, MakePoint(3.0, 1.5, 6.0)));

    const auto decomposition = DecomposeDirect(registration);
    CPPUNIT_ASSERT(!decomposition.m_Rigid.has_value());
    AssertPointsEqual(ToPoint(center), ToPoint(decomposition.m_Center));
  }

  void MatrixRegistration_Singular_Throws()
  {
    MatrixType matrix;
    matrix.Fill(0.0);
    const auto offset = MakeVector(0.0, 0.0, 0.0);
    const auto center = ToMitkPoint(MakePoint(0.0, 0.0, 0.0));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, offset, center),
      mitk::SingularTransformException);

    const auto before = CurrentParameters();
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, matrix, offset, center, "an external tool"),
      mitk::SingularTransformException);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before), Get3DRegistration(wrapper));
    CPPUNIT_ASSERT(wrapper->GetConstProperty(mitk::Prop_RegAlgUsed).IsNull());
  }

  void GenerateMatrixRegistration_NonFiniteInverse_Throws()
  {
    // The determinant is not zero, but the inverse overflows: 1 / 1e-310 exceeds the double range.
    MatrixType matrix;
    matrix.SetIdentity();
    matrix[0][0] = 1e-310;
    const auto offset = MakeVector(1.0, -2.0, 3.0);
    const auto center = ToMitkPoint(MakePoint(4.0, 5.0, 6.0));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::GenerateMatrixRegistration(matrix, offset, center),
      mitk::NonFiniteTransformException);

    const auto before = CurrentParameters();
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, matrix, offset, center, "an external tool"),
      mitk::NonFiniteTransformException);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before), Get3DRegistration(wrapper));
    CPPUNIT_ASSERT(wrapper->GetConstProperty(mitk::Prop_RegAlgUsed).IsNull());
  }

  void GenerateRigidRegistration_NonFiniteOffset_Throws()
  {
    // Finite but huge: the offset c - R c of a quarter turn around z overflows.
    const auto huge = MakeParameters(MakeVector(0.0, 0.0, 90.0), MakeVector(0.0, 0.0, 0.0), MakePoint(1e308, 1e308, 0.0));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::GenerateRigidRegistration(huge), mitk::NonFiniteTransformException);

    const auto before = CurrentParameters();
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, huge, "an external tool"),
      mitk::NonFiniteTransformException);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before), Get3DRegistration(wrapper));
    CPPUNIT_ASSERT(wrapper->GetConstProperty(mitk::Prop_RegAlgUsed).IsNull());
  }

  void BaseRegistration_NonFiniteCombination_Throws()
  {
    // Each translation is finite on its own; together they exceed the double range.
    const auto huge = MakeParameters(MakeVector(0.0, 0.0, 0.0), MakeVector(1e308, 0.0, 0.0), MakePoint(0.0, 0.0, 0.0));
    const auto base = mitk::RigidRegistrationHelper::GenerateRigidRegistration(huge);
    CPPUNIT_ASSERT_NO_THROW(mitk::RigidRegistrationHelper::GenerateRigidRegistration(huge));

    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::GenerateRigidRegistration(
      huge, MakeVector(0.0, 0.0, 0.0), mitk::RigidTransformCenterSpace::Moving, base), mitk::NonFiniteTransformException);

    MatrixType identity;
    identity.SetIdentity();
    CPPUNIT_ASSERT_THROW(mitk::RigidRegistrationHelper::GenerateMatrixRegistration(
      identity, MakeVector(1e308, 0.0, 0.0), ToMitkPoint(MakePoint(0.0, 0.0, 0.0)), base), mitk::NonFiniteTransformException);
  }

  void ReplaceableTransform_MatrixRegistration()
  {
    const auto parameters = CurrentParameters();
    const auto transform = mitk::RigidRegistrationHelper::GetReplaceableTransform(
      *mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters));

    CPPUNIT_ASSERT(transform.has_value());
    CPPUNIT_ASSERT(transform->m_Rigid.has_value());
    AssertParametersEqual(parameters, *transform->m_Rigid);

    // A missing inverse is derived from the direct transform when it is replaced.
    const auto oneWay = CreateRegistration(CreateEulerKernel(), ::map::core::NullRegistrationKernel<3, 3>::New());
    CPPUNIT_ASSERT(mitk::RigidRegistrationHelper::GetReplaceableTransform(*oneWay).has_value());
  }

  void ReplaceableTransform_NotForFields()
  {
    const auto field = CreateRegistration(CreateFieldKernel(), ::map::core::NullRegistrationKernel<3, 3>::New());
    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::GetReplaceableTransform(*field).has_value());

    const auto fieldInverse = CreateRegistration(CreateEulerKernel(), CreateFieldKernel());
    CPPUNIT_ASSERT(!mitk::RigidRegistrationHelper::GetReplaceableTransform(*fieldInverse).has_value());
  }

  void ReplaceTransform_KeepsIdentityChangesAlgorithm()
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(CurrentParameters()));
    const auto registrationUID = wrapper->GetRegistration()->getRegistrationUID();

    {
      ::map::core::RegistrationBaseManipulator manipulator(wrapper->GetRegistration());
      manipulator.getTagValues()["Custom"] = "kept";
      manipulator.getTagValues()[::map::tags::AlgorithmUID] = "org.mitk::MultiModal.rigid.default::1.0.0";
    }

    wrapper->SetProperty(mitk::Prop_RegAlgUsed, mitk::StringProperty::New("org.mitk::MultiModal.rigid.default::1.0.0"));
    mitk::MAPAlgorithmParameterHelper::SetStoredParameterValues(*wrapper, { { "NumberOfIterations", mitk::UIntProperty::New(100).GetPointer() } });
    const auto modifiedBefore = wrapper->GetMTime();

    const auto parameters = MakeParameters(MakeVector(0.0, 0.0, 90.0), MakeVector(1.0, 2.0, 3.0), MakePoint(4.0, 5.0, 6.0));
    mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, parameters, "org.mitk::manual_registration");

    const auto* registration = Get3DRegistration(wrapper);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters), registration);
    AssertParametersEqual(parameters, *DecomposeDirect(registration).m_Rigid);
    CPPUNIT_ASSERT_EQUAL(registrationUID, registration->getRegistrationUID());

    std::string tag;
    CPPUNIT_ASSERT(wrapper->GetTagValue("Custom", tag));
    CPPUNIT_ASSERT_EQUAL(std::string("kept"), tag);
    CPPUNIT_ASSERT(wrapper->GetTagValue(::map::tags::AlgorithmUID, tag));
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::manual_registration"), tag);
    CPPUNIT_ASSERT_EQUAL(std::string("org.mitk::manual_registration"), wrapper->GetConstProperty(mitk::Prop_RegAlgUsed)->GetValueAsString());
    CPPUNIT_ASSERT(mitk::MAPAlgorithmParameterHelper::GetStoredParameterValues(*wrapper).empty());
    CPPUNIT_ASSERT(wrapper->GetMTime() > modifiedBefore);
  }

  void ReplaceTransform_Matrix()
  {
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(CurrentParameters()));
    const auto offset = MakeVector(1.0, -2.0, 3.0);
    const auto center = ToMitkPoint(MakePoint(4.0, 5.0, 6.0));

    mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, AffineMatrix(), offset, center, "an external tool");

    const auto* registration = Get3DRegistration(wrapper);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateMatrixRegistration(AffineMatrix(), offset, center), registration);
    AssertPointsEqual(ToPoint(center), ToPoint(DecomposeDirect(registration).m_Center));
    CPPUNIT_ASSERT_EQUAL(std::string("an external tool"), wrapper->GetConstProperty(mitk::Prop_RegAlgUsed)->GetValueAsString());
  }

  void ReplaceTransform_RefusedWhileInUse()
  {
    const auto before = CurrentParameters();
    const auto after = MakeParameters(MakeVector(0.0, 0.0, 45.0), MakeVector(0.0, 0.0, 0.0), MakePoint(0.0, 0.0, 0.0));
    auto wrapper = mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before));

    // The guard is held in another thread, as mapping jobs hold it in theirs; a thread that holds
    // one itself must not replace the kernels.
    std::promise<void> locked;
    std::promise<void> release;
    std::thread reader([&wrapper, &locked, released = release.get_future()]() {
      const auto use = wrapper->AcquireUse();
      locked.set_value();
      released.wait();
    });
    locked.get_future().wait();

    bool refused = false;

    try
    {
      mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, after, "org.mitk::manual_registration");
    }
    catch (const mitk::RegistrationInUseException&)
    {
      refused = true;
    }
    catch (...)
    {
    }

    release.set_value();
    reader.join();

    CPPUNIT_ASSERT(refused);
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(before), Get3DRegistration(wrapper));
    CPPUNIT_ASSERT(wrapper->GetConstProperty(mitk::Prop_RegAlgUsed).IsNull());

    mitk::RigidRegistrationHelper::ReplaceTransform(*wrapper, after, "org.mitk::manual_registration");
    AssertMapsAlike(mitk::RigidRegistrationHelper::GenerateRigidRegistration(after), Get3DRegistration(wrapper));
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRigidRegistrationHelper)
