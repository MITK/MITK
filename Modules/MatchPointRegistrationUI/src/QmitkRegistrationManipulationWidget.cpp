/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

//Qmitk
#include <QmitkRegistrationManipulationWidget.h>

#include <mitkExceptionMacro.h>
#include <mitkRigidRegistrationHelper.h>

//MatchPoint
#include <mapRegistrationManipulator.h>
#include <mapPreCachedRegistrationKernel.h>
#include <mapCombinedRegistrationKernel.h>
#include <mapNullRegistrationKernel.h>

#include <itkCompositeTransform.h>
#include <itkVersor.h>

#include <numbers>

#include <ui_QmitkRegistrationManipulationWidget.h>

QmitkRegistrationManipulationWidget::QmitkRegistrationManipulationWidget(QWidget *parent)
  : QWidget(parent), m_Controls(std::make_unique<Ui::QmitkRegistrationManipulationWidget>()), m_CenterOfRotationIsRelativeToTarget(false), m_internalUpdate(false)
{
  m_Controls->setupUi(this);

  connect(m_Controls->slideRotX, SIGNAL(valueChanged(int)), this, SLOT(OnRotXSlideChanged(int)));
  connect(m_Controls->sbRotX, SIGNAL(valueChanged(double)), this, SLOT(OnRotXChanged(double)));
  connect(m_Controls->slideRotY, SIGNAL(valueChanged(int)), this, SLOT(OnRotYSlideChanged(int)));
  connect(m_Controls->sbRotY, SIGNAL(valueChanged(double)), this, SLOT(OnRotYChanged(double)));
  connect(m_Controls->slideRotZ, SIGNAL(valueChanged(int)), this, SLOT(OnRotZSlideChanged(int)));
  connect(m_Controls->sbRotZ, SIGNAL(valueChanged(double)), this, SLOT(OnRotZChanged(double)));

  connect(m_Controls->slideTransX, SIGNAL(valueChanged(int)), this, SLOT(OnTransXSlideChanged(int)));
  connect(m_Controls->sbTransX, SIGNAL(valueChanged(double)), this, SLOT(OnTransXChanged(double)));
  connect(m_Controls->slideTransY, SIGNAL(valueChanged(int)), this, SLOT(OnTransYSlideChanged(int)));
  connect(m_Controls->sbTransY, SIGNAL(valueChanged(double)), this, SLOT(OnTransYChanged(double)));
  connect(m_Controls->slideTransZ, SIGNAL(valueChanged(int)), this, SLOT(OnTransZSlideChanged(int)));
  connect(m_Controls->sbTransZ, SIGNAL(valueChanged(double)), this, SLOT(OnTransZChanged(double)));
}

QmitkRegistrationManipulationWidget::~QmitkRegistrationManipulationWidget()
{
}

void QmitkRegistrationManipulationWidget::Initialize()
{
  this->ResetTransforms();
  this->InitControls();
};

void QmitkRegistrationManipulationWidget::Initialize(MAPRegistrationType* precedingRegistration)
{
  if (nullptr == precedingRegistration)
    mitkThrow() << "Cannot initialize the registration manipulation. The preceding registration is missing.";

  this->ResetTransforms();
  this->m_PreRegistration = precedingRegistration;

  ::map::core::RegistrationManipulator<MAPRegistrationType> manipulator(m_CurrentRegistration);
  ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();

  const map::core::RegistrationKernel<3, 3>* preKernel = dynamic_cast<const map::core::RegistrationKernel<3, 3>*>(&this->m_PreRegistration->getInverseMapping());
  itk::CompositeTransform < ::map::core::continuous::ScalarType, 3>::Pointer compTransform = itk::CompositeTransform < ::map::core::continuous::ScalarType, 3>::New();
  compTransform->AddTransform(preKernel->getTransformModel()->Clone());
  compTransform->AddTransform(this->m_InverseCurrentTransform);

  kernel->setTransformModel(compTransform);
  manipulator.setInverseMapping(kernel);

  this->InitControls();
};

void QmitkRegistrationManipulationWidget::Initialize(const mitk::Point3D& movingReference, const mitk::Point3D& targetReference)
{
  this->ResetTransforms();

  auto offset = targetReference - movingReference;
  m_DirectCurrentTransform->SetOffset(offset);
  m_DirectCurrentTransform->GetInverse(m_InverseCurrentTransform);

  this->InitControls();
};

void QmitkRegistrationManipulationWidget::ResetTransforms()
{
  this->m_CenterOfRotation.Fill(0.0);
  this->m_PreRegistration = nullptr;


  this->m_InverseCurrentTransform = TransformType::New();
  this->m_InverseCurrentTransform->SetIdentity();
  this->m_DirectCurrentTransform = TransformType::New();
  this->m_DirectCurrentTransform->SetIdentity();

  m_CurrentRegistration = MAPRegistrationType::New();

  ::map::core::RegistrationManipulator<MAPRegistrationType> manipulator(m_CurrentRegistration);
  ::map::core::PreCachedRegistrationKernel<3, 3>::Pointer kernel = ::map::core::PreCachedRegistrationKernel<3, 3>::New();
  kernel->setTransformModel(m_InverseCurrentTransform);
  manipulator.setInverseMapping(kernel);

  manipulator.setDirectMapping(::map::core::NullRegistrationKernel < 3, 3 >::New());
};

void QmitkRegistrationManipulationWidget::SetCenterOfRotation(const mitk::Point3D& center)
{
  // A typed translation refers to the current center, and the refresh below would discard it.
  this->ApplyPendingInput();
  this->m_CenterOfRotation = center;
  this->ConfigureTransformCenter();
  this->UpdateTransformWidgets();
};

void QmitkRegistrationManipulationWidget::SetCenterOfRotationIsRelativeToTarget(bool targetRelative)
{
  this->ApplyPendingInput();
  this->m_CenterOfRotationIsRelativeToTarget = targetRelative;
  this->ConfigureTransformCenter();
  this->UpdateTransformWidgets();
};

void QmitkRegistrationManipulationWidget::ApplyTranslationDelta(const mitk::Vector3D& delta)
{
  auto currentTranslation = this->m_DirectCurrentTransform->GetTranslation();
  currentTranslation[0] += delta[0];
  currentTranslation[1] += delta[1];
  currentTranslation[2] += delta[2];

  this->m_DirectCurrentTransform->SetTranslation(currentTranslation);
  this->m_DirectCurrentTransform->GetInverse(this->m_InverseCurrentTransform);

  this->UpdateTransformWidgets();
  emit RegistrationChanged(this->m_CurrentRegistration);
};

void QmitkRegistrationManipulationWidget::ApplyRotationDelta(const mitk::Vector3D& axis, double angleDeg)
{
  const double angleRad = angleDeg * std::numbers::pi / 180.0;

  // Build incremental rotation using itk::Versor (axis-angle representation)
  using VersorType = itk::Versor<::map::core::continuous::ScalarType>;
  VersorType deltaVersor;
  // SetRotationAroundAxis expects a normalized axis
  mitk::Vector3D normalizedAxis = axis;
  normalizedAxis.Normalize();
  VersorType::VectorType itkAxis;
  itkAxis[0] = normalizedAxis[0];
  itkAxis[1] = normalizedAxis[1];
  itkAxis[2] = normalizedAxis[2];
  deltaVersor.Set(itkAxis, angleRad);

  // Get the current rotation matrix and compose with the incremental rotation
  const auto currentMatrix = this->m_DirectCurrentTransform->GetMatrix();
  const auto deltaMatrix = deltaVersor.GetMatrix();
  const auto newMatrix = deltaMatrix * currentMatrix;

  // Compute the correct new offset so the rotation pivots around the same fixed-space
  // point that the slider-based rotation uses: T_old(c_itk), i.e. the ITK transform
  // center mapped through the current transform.
  //
  // This is consistent across all center modes:
  //   Mode 0 (moving image center): c_itk = image center; T(c_itk) shifts with translation.
  //   Mode 1 (world origin):        c_itk = (0,0,0);       T(c_itk) = current translation.
  //   Mode 2 (navigator position):  c_itk = T_inv(nav);    T(c_itk) = nav position.
  //
  // Derivation: T_new(x) = R_delta * T_old(x) + (I - R_delta) * p_world
  //   => new_offset = R_delta * (old_offset - p_world) + p_world
  const auto currentOffset = this->m_DirectCurrentTransform->GetOffset();
  using OffsetType = TransformType::OffsetType;
  const auto p_world_point =
    this->m_DirectCurrentTransform->TransformPoint(this->m_DirectCurrentTransform->GetCenter());
  OffsetType p_world_vec;
  p_world_vec[0] = p_world_point[0];
  p_world_vec[1] = p_world_point[1];
  p_world_vec[2] = p_world_point[2];
  const OffsetType newOffset = deltaMatrix * (currentOffset - p_world_vec) + p_world_vec;

  // SetMatrix decomposes the rotation matrix back into Euler angles internally.
  // This may throw if the matrix is not a valid rotation (should not happen here).
  this->m_DirectCurrentTransform->SetMatrix(newMatrix);
  this->m_DirectCurrentTransform->SetOffset(newOffset);

  this->m_DirectCurrentTransform->GetInverse(this->m_InverseCurrentTransform);

  this->UpdateTransformWidgets();
  emit RegistrationChanged(this->m_CurrentRegistration);
};

void QmitkRegistrationManipulationWidget::InitControls()
{
  this->ConfigureTransformCenter();

  //set bounds of the translation slider widget to have sensible ranges
  this->m_internalUpdate = true;
  auto currenttrans = m_DirectCurrentTransform->GetTranslation();
  m_Controls->slideTransX->setMinimum(currenttrans[0] - 250);
  m_Controls->slideTransY->setMinimum(currenttrans[1] - 250);
  m_Controls->slideTransZ->setMinimum(currenttrans[2] - 250);
  m_Controls->slideTransX->setMaximum(currenttrans[0] + 250);
  m_Controls->slideTransY->setMaximum(currenttrans[1] + 250);
  m_Controls->slideTransZ->setMaximum(currenttrans[2] + 250);
  this->m_internalUpdate = false;

  this->UpdateTransformWidgets();
};

void QmitkRegistrationManipulationWidget::UpdateTransformWidgets()
{
  this->m_internalUpdate = true;
  m_Controls->sbTransX->setValue(this->m_DirectCurrentTransform->GetTranslation()[0]);
  m_Controls->sbTransY->setValue(this->m_DirectCurrentTransform->GetTranslation()[1]);
  m_Controls->sbTransZ->setValue(this->m_DirectCurrentTransform->GetTranslation()[2]);
  m_Controls->slideTransX->setValue(qRound(this->m_DirectCurrentTransform->GetTranslation()[0]));
  m_Controls->slideTransY->setValue(qRound(this->m_DirectCurrentTransform->GetTranslation()[1]));
  m_Controls->slideTransZ->setValue(qRound(this->m_DirectCurrentTransform->GetTranslation()[2]));

  m_Controls->sbRotX->setValue(this->m_DirectCurrentTransform->GetAngleX()*(180 / std::numbers::pi));
  m_Controls->sbRotY->setValue(this->m_DirectCurrentTransform->GetAngleY()*(180 / std::numbers::pi));
  m_Controls->sbRotZ->setValue(this->m_DirectCurrentTransform->GetAngleZ()*(180 / std::numbers::pi));
  m_Controls->slideRotX->setValue(qRound(this->m_DirectCurrentTransform->GetAngleX()*(180 / std::numbers::pi)));
  m_Controls->slideRotY->setValue(qRound(this->m_DirectCurrentTransform->GetAngleY()*(180 / std::numbers::pi)));
  m_Controls->slideRotZ->setValue(qRound(this->m_DirectCurrentTransform->GetAngleZ()*(180 / std::numbers::pi)));
  this->m_internalUpdate = false;
};

void QmitkRegistrationManipulationWidget::UpdateTransform(bool updateRotation)
{
  if (updateRotation)
  {
    if (this->m_CenterOfRotationIsRelativeToTarget)
    {
     ConfigureTransformCenter();
    }

    this->m_DirectCurrentTransform->SetRotation(m_Controls->sbRotX->value()*(std::numbers::pi / 180),
      m_Controls->sbRotY->value()*(std::numbers::pi / 180),
      m_Controls->sbRotZ->value()*(std::numbers::pi / 180));
  }
  else
  {
    TransformType::OutputVectorType trans;
    trans[0] = m_Controls->sbTransX->value();
    trans[1] = m_Controls->sbTransY->value();
    trans[2] = m_Controls->sbTransZ->value();

    this->m_DirectCurrentTransform->SetTranslation(trans);
  }

  this->m_DirectCurrentTransform->GetInverse(this->m_InverseCurrentTransform);

  this->UpdateTransformWidgets();

  emit RegistrationChanged(this->m_CurrentRegistration);
};

map::core::RegistrationBase* QmitkRegistrationManipulationWidget::GetInterimRegistration() const
{
  return this->m_CurrentRegistration.GetPointer();
};

map::core::RegistrationBase::Pointer QmitkRegistrationManipulationWidget::GenerateRegistration() const
{
  mitk::RigidTransformParameters parameters;
  parameters.m_RotationDeg[0] = this->m_DirectCurrentTransform->GetAngleX() * (180 / std::numbers::pi);
  parameters.m_RotationDeg[1] = this->m_DirectCurrentTransform->GetAngleY() * (180 / std::numbers::pi);
  parameters.m_RotationDeg[2] = this->m_DirectCurrentTransform->GetAngleZ() * (180 / std::numbers::pi);

  const auto translation = this->m_DirectCurrentTransform->GetTranslation();
  const auto center = this->m_DirectCurrentTransform->GetCenter();

  for (unsigned int i = 0; i < 3; ++i)
  {
    parameters.m_Translation[i] = translation[i];
    parameters.m_Center[i] = center[i];
  }

  return mitk::RigidRegistrationHelper::GenerateRigidRegistration(parameters,
                                                                  mitk::Vector3D(0.0),
                                                                  mitk::RigidTransformCenterSpace::Moving,
                                                                  this->m_PreRegistration).GetPointer();
};

void QmitkRegistrationManipulationWidget::OnRotXChanged(double x)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideRotX->setValue(qRound(x));
    m_internalUpdate = false;
    this->UpdateTransform(true);
  }
};

void QmitkRegistrationManipulationWidget::OnRotXSlideChanged(int x)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbRotX->setValue(x);
  }
};

void QmitkRegistrationManipulationWidget::OnRotYChanged(double y)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideRotY->setValue(qRound(y));
    m_internalUpdate = false;
    this->UpdateTransform(true);
  }
};

void QmitkRegistrationManipulationWidget::OnRotYSlideChanged(int y)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbRotY->setValue(y);
  }
};

void QmitkRegistrationManipulationWidget::OnRotZChanged(double z)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideRotZ->setValue(qRound(z));
    m_internalUpdate = false;
    this->UpdateTransform(true);
  }
};

void QmitkRegistrationManipulationWidget::OnRotZSlideChanged(int z)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbRotZ->setValue(z);
  }
};

void QmitkRegistrationManipulationWidget::OnTransXChanged(double x)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideTransX->setValue(qRound(x));
    m_internalUpdate = false;
    this->UpdateTransform();
  }
};

void QmitkRegistrationManipulationWidget::OnTransXSlideChanged(int x)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbTransX->setValue(x);
  }
};

void QmitkRegistrationManipulationWidget::OnTransYChanged(double y)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideTransY->setValue(qRound(y));
    m_internalUpdate = false;
    this->UpdateTransform();
  }
};

void QmitkRegistrationManipulationWidget::OnTransYSlideChanged(int y)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbTransY->setValue(y);
  }
};

void QmitkRegistrationManipulationWidget::OnTransZChanged(double z)
{
  if (!m_internalUpdate)
  {
    m_internalUpdate = true;
    m_Controls->slideTransZ->setValue(qRound(z));
    m_internalUpdate = false;
    this->UpdateTransform();
  }
};

void QmitkRegistrationManipulationWidget::OnTransZSlideChanged(int z)
{
  if (!m_internalUpdate)
  {
    m_Controls->sbTransZ->setValue(z);
  }
};

void QmitkRegistrationManipulationWidget::ConfigureTransformCenter()
{
  auto offset = m_DirectCurrentTransform->GetOffset();


  if (this->m_CenterOfRotationIsRelativeToTarget)
  {
    auto newCenter = m_InverseCurrentTransform->TransformPoint(m_CenterOfRotation);
    m_DirectCurrentTransform->SetCenter(newCenter);
  }
  else
  {
    m_DirectCurrentTransform->SetCenter(m_CenterOfRotation);
  }

  m_DirectCurrentTransform->SetOffset(offset);
  m_DirectCurrentTransform->GetInverse(m_InverseCurrentTransform);
};

void QmitkRegistrationManipulationWidget::ApplyPendingInput()
{
  for (auto* spinBox : { m_Controls->sbTransX, m_Controls->sbTransY, m_Controls->sbTransZ,
                         m_Controls->sbRotX, m_Controls->sbRotY, m_Controls->sbRotZ })
  {
    spinBox->interpretText();
  }
};
