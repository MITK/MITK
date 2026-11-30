/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMAPRegistrationWrapper.h>
#include <mitkMatchPointPropertyTags.h>
#include <mitkRegistrationKernelHelper.h>
#include <mitkStringProperty.h>

#include <mapExceptionObjectMacros.h>
#include <mapRegistrationManipulator.h>

#include <mutex>

namespace
{
  using Registration3DType = ::map::core::Registration<3, 3>;

  const Registration3DType& Get3DRegistration(const ::map::core::RegistrationBase* registration)
  {
    if (nullptr == registration)
    {
      mitkThrow() << "Error. Wrapper points to invalid registration (nullptr).";
    }

    const auto* registration3D = dynamic_cast<const Registration3DType*>(registration);

    if (nullptr == registration3D)
    {
      mitkThrow() << "Error. Only 3D registrations are supported. Moving dimensions: "
                  << registration->getMovingDimensions() << "; target dimensions: " << registration->getTargetDimensions();
    }

    return *registration3D;
  }
}

mitk::MAPRegistrationWrapper::MAPRegistrationWrapper(map::core::RegistrationBase* registration) : m_spRegistration(registration)
{
  if (registration == nullptr)
  {
    mitkThrow() << "Error. Cannot create MAPRegistrationWrapper with invalid registration instance (nullptr).";
  }

  Identifiable::SetUID(registration->getRegistrationUID());
}

mitk::MAPRegistrationWrapper::~MAPRegistrationWrapper()
{
}

void mitk::MAPRegistrationWrapper::SetRequestedRegionToLargestPossibleRegion()
{
    //nothing to do
}

bool mitk::MAPRegistrationWrapper::RequestedRegionIsOutsideOfTheBufferedRegion()
{
    return false;
}

bool mitk::MAPRegistrationWrapper::VerifyRequestedRegion()
{
    return true;
}

bool mitk::MAPRegistrationWrapper::IsEmptyTimeStep(TimeStepType /*t*/) const
{
  return m_spRegistration.IsNull();
}

bool mitk::MAPRegistrationWrapper::IsEmpty() const
{
  return m_spRegistration.IsNull();
}

void mitk::MAPRegistrationWrapper::SetRequestedRegion(const itk::DataObject*)
{
    //nothing to do
}

unsigned int mitk::MAPRegistrationWrapper::GetMovingDimensions() const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot return moving dimension. Wrapper points to invalid registration (nullptr).";
    }
    return m_spRegistration->getMovingDimensions();
}


unsigned int mitk::MAPRegistrationWrapper::GetTargetDimensions() const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot return target dimension. Wrapper points to invalid registration (nullptr).";
    }
    return m_spRegistration->getTargetDimensions();
}

const mitk::MAPRegistrationWrapper::TagMapType& mitk::MAPRegistrationWrapper::GetTags() const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot return registration tags. Wrapper points to invalid registration (nullptr).";
    }
    return m_spRegistration->getTags();
}

bool mitk::MAPRegistrationWrapper::GetTagValue(const TagType & tag, ValueType & value) const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot return registration tag value. Wrapper points to invalid registration (nullptr). Tag: " << tag;
    }
    return m_spRegistration->getTagValue(tag,value);
}

bool mitk::MAPRegistrationWrapper::HasLimitedTargetRepresentation() const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot determine HasLimitedTargetRepresentation(). Wrapper points to invalid registration (nullptr).";
    }
    return m_spRegistration->hasLimitedTargetRepresentation();
}

bool mitk::MAPRegistrationWrapper::HasLimitedMovingRepresentation() const
{
    if (m_spRegistration.IsNull())
    {
        mitkThrow()<< "Error. Cannot determine HasLimitedMovingRepresentation(). Wrapper points to invalid registration (nullptr).";
    }
    return m_spRegistration->hasLimitedMovingRepresentation();
}

mitk::Geometry3D::Pointer mitk::MAPRegistrationWrapper::GetDirectFieldRepresentation() const
{
  return RegistrationKernelHelper::GetLimitedRepresentation(Get3DRegistration(m_spRegistration).getDirectMapping());
}

mitk::Geometry3D::Pointer mitk::MAPRegistrationWrapper::GetInverseFieldRepresentation() const
{
  return RegistrationKernelHelper::GetLimitedRepresentation(Get3DRegistration(m_spRegistration).getInverseMapping());
}

mitk::MAPRegistrationWrapper::KernelStatus mitk::MAPRegistrationWrapper::GetDirectKernelStatus() const
{
  return RegistrationKernelHelper::GetKernelStatus(Get3DRegistration(m_spRegistration).getDirectMapping());
}

mitk::MAPRegistrationWrapper::KernelStatus mitk::MAPRegistrationWrapper::GetInverseKernelStatus() const
{
  return RegistrationKernelHelper::GetKernelStatus(Get3DRegistration(m_spRegistration).getInverseMapping());
}

void mitk::MAPRegistrationWrapper::PrecomputeDirectMapping()
{
  // A null kernel throws a MatchPoint exception when asked to precompute.
  if (KernelStatus::Missing == this->GetDirectKernelStatus())
  {
    mitkThrow() << "Cannot precompute the direct mapping. The registration has no direct kernel.";
  }

  Get3DRegistration(m_spRegistration).getDirectMapping().precomputeKernel();
}

void mitk::MAPRegistrationWrapper::PrecomputeInverseMapping()
{
  if (KernelStatus::Missing == this->GetInverseKernelStatus())
  {
    mitkThrow() << "Cannot precompute the inverse mapping. The registration has no inverse kernel.";
  }

  Get3DRegistration(m_spRegistration).getInverseMapping().precomputeKernel();
}

mitk::MAPRegistrationWrapper::UseGuard mitk::MAPRegistrationWrapper::AcquireUse() const
{
  return UseGuard(m_UseLock);
}

void mitk::MAPRegistrationWrapper::ReplaceKernels(Kernel3DType* direct, Kernel3DType* inverse, const std::string& algorithmUID)
{
  auto* registration = dynamic_cast<Registration3DType*>(m_spRegistration.GetPointer());

  if (nullptr == registration)
    mitkThrow() << "Only the kernels of a 3D registration can be replaced.";

  std::unique_lock<std::shared_mutex> lock(m_UseLock, std::try_to_lock);

  if (!lock.owns_lock())
  {
    mitkThrowException(RegistrationInUseException)
      << "Running work, like a mapping, reads the registration; its kernels can be replaced once that has ended.";
  }

  ::map::core::RegistrationManipulator<Registration3DType> manipulator(registration);
  manipulator.setDirectMapping(direct);
  manipulator.setInverseMapping(inverse);

  ::map::core::RegistrationBaseManipulator tagManipulator(registration);
  tagManipulator.getTagValues()[::map::tags::AlgorithmUID] = algorithmUID;
  this->SetProperty(Prop_RegAlgUsed, StringProperty::New(algorithmUID));
  this->Modified();
}

map::core::RegistrationBase* mitk::MAPRegistrationWrapper::GetRegistration()
{
    return m_spRegistration;
}

const map::core::RegistrationBase* mitk::MAPRegistrationWrapper::GetRegistration() const
{
    return m_spRegistration;
}

void mitk::MAPRegistrationWrapper::PrintSelf (std::ostream &os, itk::Indent indent) const
{
    Superclass::PrintSelf(os,indent);
    if (m_spRegistration.IsNull())
    {
        os<< "Error. Wrapper points to invalid registration (nullptr).";
    }
    else
    {
        os<<std::endl<<indent<<"MatchPoint registration instance:";
        m_spRegistration->Print(os,indent.GetNextIndent());

        typedef map::core::Registration<3,3> CastedRegType;
        const CastedRegType* pCastedReg = dynamic_cast<const CastedRegType*>(m_spRegistration.GetPointer());

        os<<std::endl<<indent<<"MatchPoint registration direct kernel instance:";
        pCastedReg->getDirectMapping().Print(os,indent.GetNextIndent());

        os<<std::endl<<indent<<"MatchPoint registration inverse kernel instance:";
        pCastedReg->getInverseMapping().Print(os,indent.GetNextIndent());

    }
}

void  mitk::MAPRegistrationWrapper::SetUID(const UIDType& uid)
{
  if (m_spRegistration.IsNull())
  {
    mitkThrow() << "Error. Cannot set UID. Wrapper points to invalid registration (nullptr).";
  }
  Identifiable::SetUID(uid);
  ::map::core::RegistrationBaseManipulator manip(m_spRegistration);
  manip.getTagValues()[::map::tags::RegistrationUID] = uid;
};

mitk::Identifiable::UIDType mitk::MAPRegistrationWrapper::GetUID() const
{
  if (m_spRegistration.IsNull())
  {
    mitkThrow() << "Error. Cannot return UID. Wrapper points to invalid registration (nullptr).";
  }
  return m_spRegistration->getRegistrationUID();
};
