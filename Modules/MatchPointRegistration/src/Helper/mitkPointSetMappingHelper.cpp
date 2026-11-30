/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mapRegistration.h>

#include <mitkPointSetMappingHelper.h>
#include <mitkRegistrationHelper.h>


#include <mapPointSetMappingTask.h>

::map::core::continuous::Elements<3>::InternalPointSetType::Pointer mitk::PointSetMappingHelper::ConvertPointSetMITKtoMAP(const mitk::PointSet* pointSet, TimeStepType timeStep)
{
  if (!pointSet) mapDefaultExceptionStaticMacro(<< "Error, cannot convert point set. Passed mitk point set is null.");
  if (timeStep >= pointSet->GetTimeSteps()) mapDefaultExceptionStaticMacro(<< "Error, cannot convert point set. It has no time step " << timeStep << ".");

  using MAPPointSetType = ::map::core::continuous::Elements<3>::InternalPointSetType;
  auto mapSet = MAPPointSetType::New();
  mapSet->SetPoints(MAPPointSetType::PointsContainer::New());
  mapSet->SetPointData(MAPPointSetType::PointDataContainer::New());

  const auto mitkSet = pointSet->GetPointSet(timeStep);
  const auto* points = mitkSet->GetPoints();

  // MatchPoint's point container is a vector: an id gap would become extra points at the origin.
  MAPPointSetType::PointIdentifier position = 0;
  for (auto pos = points->Begin(); pos != points->End(); ++pos, ++position)
  {
    const auto pointId = pos->Index();
    mapSet->SetPoint(position, pointSet->GetPoint(pointId, timeStep));

    mitk::PointSet::PointDataType data;
    if (mitkSet->GetPointData(pointId, &data))
    {
      mapSet->SetPointData(position, data.id);
    }
  }

  return mapSet;
}

::mitk::PointSet::Pointer
  mitk::PointSetMappingHelper::map(const ::mitk::PointSet* input, const mitk::PointSetMappingHelper::RegistrationType* registration,
  ::mitk::TimeStepType timeStep, bool throwOnMappingError, const ::mitk::PointSet::PointDataType& errorPointValue)
{
  if (!registration)
  {
    mitkThrow() << "Cannot map point set. Passed registration wrapper pointer is nullptr.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot map point set. Passed point set pointer is nullptr.";
  }
  if (input->GetTimeSteps()<=timeStep && timeStep!=::mitk::TIMESTEP_INVALID)
  {
    mitkThrow() << "Cannot set point set. Selected time step is larger then mitk point set. MITK time step count: "<<input->GetTimeSteps()<<"; selected time step: "<<timeStep;
  }

  ::mitk::PointSet::Pointer result = input->Clone();

  typedef ::map::core::continuous::Elements<3>::InternalPointSetType MAPPointSetType;
  typedef ::map::core::Registration<3,3> ConcreteRegistrationType;
  const ConcreteRegistrationType* castedReg = dynamic_cast<const ConcreteRegistrationType*>(registration);
  if (!castedReg)
  {
    mitkThrow() <<"Moving and/or fixed dimension of the registration is not 3. Cannot map point 3D set.";
  }

  typedef ::map::core::PointSetMappingTask<ConcreteRegistrationType, MAPPointSetType, MAPPointSetType> MappingTaskType;
  MappingTaskType::ErrorPointValueType internalErrorValue = itk::NumericTraits<MappingTaskType::ErrorPointValueType>::NonpositiveMin();
  MappingTaskType::Pointer spTask = MappingTaskType::New();
  spTask->setRegistration(castedReg);
  spTask->setThrowOnMappingError(throwOnMappingError);
  spTask->setErrorPointValue(internalErrorValue);

  ::mitk::TimeStepType timePos = timeStep;
  ::mitk::TimeStepType timeEndPos = timeStep+1;
  if (timeStep == ::mitk::TIMESTEP_INVALID)
  {
    timePos = 0;
    timeEndPos = input->GetTimeSteps();
  }

  while (timePos<timeEndPos)
  {
    MAPPointSetType::Pointer inputTempSet = ConvertPointSetMITKtoMAP(input, timePos);
    spTask->setInputPointSet(inputTempSet);
    spTask->execute();

    MAPPointSetType::Pointer mappedSet = spTask->getResultPointSet();

    const auto* inputPoints = input->GetPointSet(timePos)->GetPoints();

    MAPPointSetType::PointIdentifier position = 0;
    for (auto pos = inputPoints->Begin(); pos != inputPoints->End(); ++pos, ++position)
    {
      const auto pointId = pos->Index();
      result->SetPoint(pointId, mappedSet->GetPoint(position), timePos);
      bool invalid = true;
      MAPPointSetType::PixelType mappedData;
      if (mappedSet->GetPointData(position,&mappedData))
      {
        invalid = mappedData == internalErrorValue;
      }

      if (invalid)
      {
        result->GetPointSet(timePos)->GetPointData()->SetElement(pointId,errorPointValue);
      }
      else
      {
        result->GetPointSet(timePos)->GetPointData()->SetElement(pointId,input->GetPointSet(timePos)->GetPointData()->GetElement(pointId));
      }
    }

    ++timePos;
  }

  return result;
}

::mitk::PointSet::Pointer
  mitk::PointSetMappingHelper::map(const ::mitk::PointSet* input, const MITKRegistrationType* registration,
  ::mitk::TimeStepType timeStep, bool throwOnMappingError, const ::mitk::PointSet::PointDataType& errorPointValue)
{
  if (!registration)
  {
    mitkThrow() << "Cannot map point set. Passed registration wrapper pointer is nullptr.";
  }
  if (!registration->GetRegistration())
  {
    mitkThrow() << "Cannot map point set. Passed registration wrapper contains no registration.";
  }
  if (!input)
  {
    mitkThrow() << "Cannot map point set. Passed point set pointer is nullptr.";
  }

  ::mitk::PointSet::Pointer result = map(input, registration->GetRegistration(), timeStep, throwOnMappingError, errorPointValue);
  return result;
}
