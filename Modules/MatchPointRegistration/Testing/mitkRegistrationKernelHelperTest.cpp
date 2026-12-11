/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <mitkMAPRegistrationWrapper.h>
#include <mitkRegistrationKernelHelper.h>
#include <mitkRigidRegistrationHelper.h>

#include <mapDefaultKernelInverter.h>
#include <mapFieldRepresentationDescriptor.h>
#include <mapGenericVectorFieldTransform.h>
#include <mapNullRegistrationKernel.h>
#include <mapPreCachedRegistrationKernel.h>
#include <mapRegistrationManipulator.h>

#include <itkAffineTransform.h>

class mitkRegistrationKernelHelperTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkRegistrationKernelHelperTestSuite);
  MITK_TEST(MatrixRegistration_BothAvailable);
  MITK_TEST(FieldRegistration_InverseLazyUntilPrecomputed);
  MITK_TEST(MissingDirection_PrecomputeThrows);
  MITK_TEST(PrecomputeAvailable_ChangesNothing);
  MITK_TEST(Facts_Rigid);
  MITK_TEST(Facts_Affine);
  MITK_TEST(Facts_Field);
  MITK_TEST(Facts_Lazy);
  MITK_TEST(Facts_Missing);
  MITK_TEST(FieldRepresentation_LimitedAndUnlimited);
  CPPUNIT_TEST_SUITE_END();

  using RegistrationType = ::map::core::Registration<3, 3>;
  using KernelStatus = mitk::MAPRegistrationWrapper::KernelStatus;
  using FieldTransformType = ::itk::GenericVectorFieldTransform<::map::core::continuous::ScalarType, 3, 3>;
  using FieldType = FieldTransformType::GenericVectorFieldType;

  /** 5 x 4 x 3 samples, spacing 2 mm, origin (1, 2, 3), every sample displaced by (1, 0, 0). */
  static FieldType::Pointer CreateField()
  {
    auto field = FieldType::New();
    FieldType::RegionType region;
    FieldType::SizeType size;
    size[0] = 5;
    size[1] = 4;
    size[2] = 3;
    region.SetSize(size);
    field->SetRegions(region);

    FieldType::SpacingType spacing;
    spacing.Fill(2.0);
    field->SetSpacing(spacing);

    FieldType::PointType origin;
    origin[0] = 1.0;
    origin[1] = 2.0;
    origin[2] = 3.0;
    field->SetOrigin(origin);

    field->Allocate();
    FieldType::PixelType displacement;
    displacement.Fill(0.0);
    displacement[0] = 1.0;
    field->FillBuffer(displacement);

    return field;
  }

  static ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer CreateFieldKernel()
  {
    auto transform = FieldTransformType::New();
    transform->SetDisplacementField(CreateField());

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);
    return kernel;
  }

  /** Direct kernel: a displacement field; inverse kernel: its lazy numeric inversion. */
  static mitk::MAPRegistrationWrapper::Pointer CreateFieldRegistration()
  {
    auto directKernel = CreateFieldKernel();
    auto representation = ::map::core::createFieldRepresentation(*CreateField());

    auto inverter = ::map::core::DefaultKernelInverter<3, 3>::New();
    auto inverseKernel = inverter->invertKernel(*directKernel, representation, representation);

    auto registration = RegistrationType::New();
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
    manipulator.setDirectMapping(directKernel);
    manipulator.setInverseMapping(inverseKernel);

    return mitk::MAPRegistrationWrapper::New(registration);
  }

  static mitk::MAPRegistrationWrapper::Pointer CreateRigidRegistration()
  {
    mitk::RigidTransformParameters parameters;
    parameters.m_RotationDeg[2] = 30.0;
    parameters.m_Translation[0] = 5.0;
    parameters.m_Center[1] = 7.0;

    return mitk::MAPRegistrationWrapper::New(mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters));
  }

  static const RegistrationType& Get3DRegistration(const mitk::MAPRegistrationWrapper* wrapper)
  {
    const auto* registration = dynamic_cast<const RegistrationType*>(wrapper->GetRegistration());
    CPPUNIT_ASSERT(nullptr != registration);
    return *registration;
  }

public:
  void MatrixRegistration_BothAvailable()
  {
    const auto wrapper = CreateRigidRegistration();

    CPPUNIT_ASSERT(KernelStatus::Available == wrapper->GetDirectKernelStatus());
    CPPUNIT_ASSERT(KernelStatus::Available == wrapper->GetInverseKernelStatus());
  }

  void FieldRegistration_InverseLazyUntilPrecomputed()
  {
    auto wrapper = CreateFieldRegistration();

    CPPUNIT_ASSERT(KernelStatus::Available == wrapper->GetDirectKernelStatus());
    CPPUNIT_ASSERT(KernelStatus::Lazy == wrapper->GetInverseKernelStatus());

    wrapper->PrecomputeInverseMapping();

    CPPUNIT_ASSERT(KernelStatus::Available == wrapper->GetInverseKernelStatus());

    ::itk::Point<mitk::ScalarType, 3> target;
    target[0] = 6.0;
    target[1] = 4.0;
    target[2] = 5.0;
    ::itk::Point<mitk::ScalarType, 3> moving;
    CPPUNIT_ASSERT((wrapper->MapPointInverse<3, 3>(target, moving)));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, moving[0], 0.05);
  }

  void MissingDirection_PrecomputeThrows()
  {
    auto registration = RegistrationType::New();
    ::map::core::RegistrationManipulator<RegistrationType> manipulator(registration);
    manipulator.setDirectMapping(CreateFieldKernel());
    manipulator.setInverseMapping(::map::core::NullRegistrationKernel<3, 3>::New());
    auto wrapper = mitk::MAPRegistrationWrapper::New(registration);

    CPPUNIT_ASSERT(KernelStatus::Missing == wrapper->GetInverseKernelStatus());
    CPPUNIT_ASSERT_THROW(wrapper->PrecomputeInverseMapping(), mitk::Exception);
    CPPUNIT_ASSERT_NO_THROW(wrapper->PrecomputeDirectMapping());
  }

  void PrecomputeAvailable_ChangesNothing()
  {
    auto wrapper = CreateRigidRegistration();
    const auto* inverseKernel = &(Get3DRegistration(wrapper).getInverseMapping());

    wrapper->PrecomputeDirectMapping();
    wrapper->PrecomputeInverseMapping();

    CPPUNIT_ASSERT(inverseKernel == &(Get3DRegistration(wrapper).getInverseMapping()));
    CPPUNIT_ASSERT(KernelStatus::Available == wrapper->GetInverseKernelStatus());
  }

  void Facts_Rigid()
  {
    const auto wrapper = CreateRigidRegistration();
    const auto facts = mitk::RegistrationKernelHelper::GetKernelFacts(Get3DRegistration(wrapper).getDirectMapping());

    CPPUNIT_ASSERT(KernelStatus::Available == facts.m_Status);
    CPPUNIT_ASSERT(mitk::RegistrationKernelModel::Matrix == facts.m_Model);
    CPPUNIT_ASSERT_EQUAL(std::string("Euler3DTransform"), facts.m_ModelName.value_or(""));
    CPPUNIT_ASSERT(facts.m_Decomposition.has_value());
    CPPUNIT_ASSERT(facts.m_Decomposition->m_Rigid.has_value());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(30.0, facts.m_Decomposition->m_Rigid->m_RotationDeg[2], 1e-9);
    CPPUNIT_ASSERT(facts.m_Field.IsNull());
    CPPUNIT_ASSERT(facts.m_LimitedTo.IsNull());
  }

  void Facts_Affine()
  {
    using AffineTransformType = itk::AffineTransform<::map::core::continuous::ScalarType, 3>;
    auto transform = AffineTransformType::New();
    transform->Scale(1.5);

    auto kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
    kernel->setTransformModel(transform);

    const auto facts = mitk::RegistrationKernelHelper::GetKernelFacts(*kernel);

    CPPUNIT_ASSERT(mitk::RegistrationKernelModel::Matrix == facts.m_Model);
    CPPUNIT_ASSERT_EQUAL(std::string("AffineTransform"), facts.m_ModelName.value_or(""));
    CPPUNIT_ASSERT(facts.m_Decomposition.has_value());
    CPPUNIT_ASSERT(!facts.m_Decomposition->m_Rigid.has_value());
  }

  void Facts_Field()
  {
    const auto facts = mitk::RegistrationKernelHelper::GetKernelFacts(*CreateFieldKernel());

    CPPUNIT_ASSERT(KernelStatus::Available == facts.m_Status);
    CPPUNIT_ASSERT(mitk::RegistrationKernelModel::Field == facts.m_Model);
    CPPUNIT_ASSERT(facts.m_ModelName.has_value());
    CPPUNIT_ASSERT(!facts.m_Decomposition.has_value());
    CPPUNIT_ASSERT(facts.m_Field.IsNotNull());
    CPPUNIT_ASSERT(facts.m_LimitedTo.IsNotNull());

    mitk::Point3D expectedOrigin;
    mitk::FillVector3D(expectedOrigin, 1.0, 2.0, 3.0);
    CPPUNIT_ASSERT(mitk::Equal(expectedOrigin, facts.m_Field->GetOrigin()));
    CPPUNIT_ASSERT(mitk::Equal(mitk::Vector3D(2.0), facts.m_Field->GetSpacing()));
    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, facts.m_Field->GetExtent(0), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(4.0, facts.m_Field->GetExtent(1), 1e-9);
    CPPUNIT_ASSERT_DOUBLES_EQUAL(3.0, facts.m_Field->GetExtent(2), 1e-9);
  }

  void Facts_Lazy()
  {
    const auto wrapper = CreateFieldRegistration();
    const auto& inverseKernel = Get3DRegistration(wrapper).getInverseMapping();
    const auto facts = mitk::RegistrationKernelHelper::GetKernelFacts(inverseKernel);

    CPPUNIT_ASSERT(KernelStatus::Lazy == facts.m_Status);
    CPPUNIT_ASSERT(!facts.m_Model.has_value());
    CPPUNIT_ASSERT(!facts.m_ModelName.has_value());
    CPPUNIT_ASSERT(facts.m_LimitedTo.IsNotNull());

    // Telling the facts must not generate the kernel.
    CPPUNIT_ASSERT(KernelStatus::Lazy == wrapper->GetInverseKernelStatus());
  }

  void Facts_Missing()
  {
    const auto facts = mitk::RegistrationKernelHelper::GetKernelFacts(*::map::core::NullRegistrationKernel<3, 3>::New());

    CPPUNIT_ASSERT(KernelStatus::Missing == facts.m_Status);
    CPPUNIT_ASSERT(!facts.m_Model.has_value());
    CPPUNIT_ASSERT(facts.m_LimitedTo.IsNull());
  }

  void FieldRepresentation_LimitedAndUnlimited()
  {
    const auto field = CreateFieldRegistration();
    const auto representation = field->GetDirectFieldRepresentation();
    CPPUNIT_ASSERT(representation.IsNotNull());
    CPPUNIT_ASSERT_DOUBLES_EQUAL(5.0, representation->GetExtent(0), 1e-9);

    CPPUNIT_ASSERT(KernelStatus::Lazy == field->GetInverseKernelStatus());
    CPPUNIT_ASSERT(field->GetInverseFieldRepresentation().IsNotNull());
    CPPUNIT_ASSERT(KernelStatus::Lazy == field->GetInverseKernelStatus());

    const auto rigid = CreateRigidRegistration();
    CPPUNIT_ASSERT(rigid->GetDirectFieldRepresentation().IsNull());
    CPPUNIT_ASSERT(rigid->GetInverseFieldRepresentation().IsNull());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkRegistrationKernelHelper)
