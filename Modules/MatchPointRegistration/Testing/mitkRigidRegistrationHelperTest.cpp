/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkRigidRegistrationHelper.h>

#include <mapNullRegistrationKernel.h>
#include <mapPreCachedRegistrationKernel.h>
#include <mapRegistrationManipulator.h>

#include <itkAffineTransform.h>

#include <cmath>
#include <numbers>

class mitkRigidRegistrationHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRigidRegistrationHelperTestSuite);
  MITK_TEST(Identity_MapsPointsOntoThemselves);
  MITK_TEST(StartOffset_Translates);
  MITK_TEST(EulerConvention_RzRxRy);
  MITK_TEST(EulerAnglesCenterAndTranslation_MapKnownPoint);
  MITK_TEST(CenterInTargetSpace_MovedByStartOffset);
  MITK_TEST(BaseRegistration_CombinedIntoMatrixKernels);
  MITK_TEST(Decomposition_RoundTrip);
  MITK_TEST(Decomposition_Affine);
  MITK_TEST(Decomposition_NoMatrixKernel);
  MITK_TEST(BaseRegistration_CopyOfAffineMapsAsBase);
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

  static mitk::Point3D ToMitkPoint(const PointType& point)
  {
    mitk::Point3D result;

    for (unsigned int i = 0; i < 3; ++i)
      result[i] = point[i];

    return result;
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

  static RegistrationType::Pointer CreateRegistration(RegistrationType::DirectMappingType* directKernel,
    RegistrationType::InverseMappingType* inverseKernel)
  {
    auto registration = RegistrationType::New();
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
    manipulator.setDirectMapping(directKernel);
    manipulator.setInverseMapping(inverseKernel);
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
};

MITK_TEST_SUITE_REGISTRATION(mitkRigidRegistrationHelper)
