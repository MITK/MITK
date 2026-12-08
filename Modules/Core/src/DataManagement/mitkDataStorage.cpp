/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkDataStorage.h>

#include <itkCommand.h>
#include <mitkDataNode.h>
#include <mitkGroupTagProperty.h>
#include <mitkImage.h>
#include <mitkNodePredicateBase.h>
#include <mitkNodePredicateFunction.h>
#include <mitkNodePredicateProperty.h>
#include <mitkProperties.h>
#include <mitkArbitraryTimeGeometry.h>
#include <mitkStorageThreadDispatcherBase.h>

#include <charconv>
#include <regex>
#include <set>

mitk::DataStorage::DataStorage() : itk::Object(), m_BlockNodeModifiedEvents(false)
{
}

mitk::DataStorage::~DataStorage()
{
  ///// we can not call GetAll() in destructor, because it is implemented in a subclass
  // SetOfObjects::ConstPointer all = this->GetAll();
  // for (SetOfObjects::ConstIterator it = all->Begin(); it != all->End(); ++it)
  //  this->RemoveListeners(it->Value());
  // m_NodeModifiedObserverTags.clear();
  // m_NodeDeleteObserverTags.clear();
}

void mitk::DataStorage::Add(DataNode *node, DataNode *parent)
{
  DataStorage::SetOfObjects::Pointer parents = DataStorage::SetOfObjects::New();
  if (parent != nullptr) //< Return empty set if parent is null
    parents->InsertElement(0, parent);
  this->Add(node, parents);
}

void mitk::DataStorage::Add(DataNode *node, const ConstSetOfObjects *parents)
{
  if (parents == nullptr)
  {
    this->Add(node, static_cast<const SetOfObjects *>(nullptr));
    return;
  }
  // Convert ConstSetOfObjects to SetOfObjects. The const_cast below is a deliberate, justified
  // exception to the "avoid const_cast" rule: the DataStorage owns all nodes as mutable objects,
  // and the ConstPointer only reflects the caller's limited access, not the storage's ownership.
  // This centralizes the cast here instead of requiring it at every call site.
  SetOfObjects::Pointer mutableParents = SetOfObjects::New();
  for (ConstSetOfObjects::ConstIterator it = parents->Begin(); it != parents->End(); it++)
    mutableParents->InsertElement(mutableParents->Size(), const_cast<DataNode *>(it.Value().GetPointer()));
  this->Add(node, mutableParents);
}

void mitk::DataStorage::Remove(const DataStorage::SetOfObjects *nodes)
{
  if (nodes == nullptr)
    return;

  // Handed over as one batch. Removing the nodes one at a time hands each of
  // them over separately, and clearing a scene is then a scene's worth of
  // round trips to the owning thread. The task blocks until it has run, so
  // the list stays alive.
  if (DispatchToStorageThread([this, nodes]() { this->Remove(nodes); }))
    return;

  for (DataStorage::SetOfObjects::ConstIterator it = nodes->Begin(); it != nodes->End(); it++)
    this->Remove(it.Value());
}

void mitk::DataStorage::Remove(const ConstSetOfObjects *nodes)
{
  if (nodes == nullptr)
    return;

  if (DispatchToStorageThread([this, nodes]() { this->Remove(nodes); }))
    return;

  for (ConstSetOfObjects::ConstIterator it = nodes->Begin(); it != nodes->End(); it++)
    this->Remove(it.Value());
}

mitk::DataStorage::SetOfObjects::ConstPointer mitk::DataStorage::GetSubset(const NodePredicateBase *condition) const
{
  DataStorage::SetOfObjects::ConstPointer result = this->FilterSetOfObjects(this->GetAll(), condition);
  return result;
}

mitk::DataNode *mitk::DataStorage::GetNamedNode(const char *name) const

{
  if (name == nullptr)
    return nullptr;

  StringProperty::Pointer s(StringProperty::New(name));
  NodePredicateProperty::Pointer p = NodePredicateProperty::New("name", s);
  DataStorage::SetOfObjects::ConstPointer rs = this->GetSubset(p);
  if (rs->Size() >= 1)
    return rs->GetElement(0);
  else
    return nullptr;
}

mitk::DataNode *mitk::DataStorage::GetNode(const NodePredicateBase *condition) const
{
  if (condition == nullptr)
    return nullptr;

  DataStorage::SetOfObjects::ConstPointer rs = this->GetSubset(condition);
  if (rs->Size() >= 1)
    return rs->GetElement(0);
  else
    return nullptr;
}

mitk::DataNode *mitk::DataStorage::GetNamedDerivedNode(const char *name,
                                                       const DataNode *sourceNode,
                                                       bool onlyDirectDerivations) const
{
  if (name == nullptr)
    return nullptr;

  StringProperty::Pointer s(StringProperty::New(name));
  NodePredicateProperty::Pointer p = NodePredicateProperty::New("name", s);
  DataStorage::SetOfObjects::ConstPointer rs = this->GetDerivations(sourceNode, p, onlyDirectDerivations);
  if (rs->Size() >= 1)
    return rs->GetElement(0);
  else
    return nullptr;
}

std::string mitk::DataStorage::GetUniqueName(const std::string& baseName, const DataNode* sourceNode, bool onlyDirectDerivations) const
{
  if (sourceNode == nullptr)
  {
    if (this->GetNamedNode(baseName) == nullptr)
      return baseName;
  }
  else
  {
    if (this->GetNamedDerivedNode(baseName.c_str(), sourceNode, onlyDirectDerivations) == nullptr)
      return baseName;
  }

  const std::regex numberPattern("\\s(\\d+)$");
  std::set<int> takenNumbers;

  auto condition = mitk::NodePredicateFunction::New([&](const mitk::DataNode *node) {
    const auto name = node->GetName();

    if (name.rfind(baseName, 0) == 0)
    {
      std::string remainingName = name.substr(baseName.length());
      std::smatch match;

      if (std::regex_match(remainingName, match, numberPattern))
      {
        const auto digits = match[1].str();
        int number = 0;

        // A number beyond the int range cannot collide with the numbers handed out.
        if (std::from_chars(digits.data(), digits.data() + digits.size(), number).ec == std::errc())
          takenNumbers.insert(number);

        return true;
      }
    }

    return false;
  });

  auto nodes = sourceNode != nullptr
    ? this->GetDerivations(sourceNode, condition, onlyDirectDerivations)
    : this->GetSubset(condition);

  if (nodes->empty())
    return baseName + " 2";

  int nextNumber = 2;

  for (int takenNumber : takenNumbers)
  {
    if (takenNumber == nextNumber)
    {
      ++nextNumber;
    }
    else if (takenNumber > nextNumber)
    {
      break;
    }
  }

  return baseName + ' ' + std::to_string(nextNumber);
}

void mitk::DataStorage::PrintSelf(std::ostream &os, itk::Indent indent) const
{
  // Superclass::PrintSelf(os, indent);
  DataStorage::SetOfObjects::ConstPointer all = this->GetAll();
  os << indent << "DataStorage " << this << " is managing " << all->Size() << " objects. List of objects:" << std::endl;
  for (DataStorage::SetOfObjects::ConstIterator allIt = all->Begin(); allIt != all->End(); allIt++)
  {
    std::string name;
    allIt.Value()->GetName(name);
    std::string datatype;
    if (allIt.Value()->GetData() != nullptr)
      datatype = allIt.Value()->GetData()->GetNameOfClass();
    os << indent << " " << allIt.Value().GetPointer() << "<" << datatype << ">: " << name << std::endl;
    DataStorage::SetOfObjects::ConstPointer parents = this->GetSources(allIt.Value());
    if (parents->Size() > 0)
    {
      os << indent << "  Direct sources: ";
      for (DataStorage::SetOfObjects::ConstIterator parentIt = parents->Begin(); parentIt != parents->End();
           parentIt++)
        os << parentIt.Value().GetPointer() << ", ";
      os << std::endl;
    }
    DataStorage::SetOfObjects::ConstPointer derivations = this->GetDerivations(allIt.Value());
    if (derivations->Size() > 0)
    {
      os << indent << "  Direct derivations: ";
      for (DataStorage::SetOfObjects::ConstIterator derivationIt = derivations->Begin();
           derivationIt != derivations->End();
           derivationIt++)
        os << derivationIt.Value().GetPointer() << ", ";
      os << std::endl;
    }
  }
  os << std::endl;
}

mitk::DataStorage::SetOfObjects::ConstPointer mitk::DataStorage::FilterSetOfObjects(const SetOfObjects *set,
                                                                                    const NodePredicateBase *condition) const
{
  if (set == nullptr)
    return nullptr;

  DataStorage::SetOfObjects::Pointer result = DataStorage::SetOfObjects::New();
  for (DataStorage::SetOfObjects::ConstIterator it = set->Begin(); it != set->End(); it++)
    if (condition == nullptr ||
        condition->CheckNode(it.Value()) ==
          true) // always copy the set, otherwise the iterator in DataStorage::Remove() will crash
      result->InsertElement(result->Size(), it.Value());

  return DataStorage::SetOfObjects::ConstPointer(result);
}

const mitk::DataNode::GroupTagList mitk::DataStorage::GetGroupTags() const
{
  DataNode::GroupTagList result;
  SetOfObjects::ConstPointer all = this->GetAll();
  if (all.IsNull())
    return result;

  for (DataStorage::SetOfObjects::ConstIterator nodeIt = all->Begin(); nodeIt != all->End();
       nodeIt++) // for each node
  {
    PropertyList *pl = nodeIt.Value()->GetPropertyList();
    for (auto propIt = pl->GetMap()->begin(); propIt != pl->GetMap()->end();
         ++propIt)
      if (dynamic_cast<GroupTagProperty *>(propIt->second.GetPointer()) != nullptr)
        result.insert(propIt->first);
  }

  return result;
}

void mitk::DataStorage::EmitAddNodeEvent(const DataNode *node)
{
  AddNodeEvent.Send(node);
}

void mitk::DataStorage::EmitRemoveNodeEvent(const DataNode *node)
{
  RemoveNodeEvent.Send(node);
}

void mitk::DataStorage::EmitSourcesChangedNodeEvent(const DataNode *node)
{
  SourcesChangedNodeEvent.Send(node);
}

void mitk::DataStorage::OnNodeInteractorChanged(itk::Object *caller, const itk::EventObject &)
{
  const auto *_Node = dynamic_cast<const DataNode *>(caller);
  if (_Node)
  {
    InteractorChangedNodeEvent.Send(_Node);
  }
}

void mitk::DataStorage::OnNodeModifiedOrDeleted(const itk::Object *caller, const itk::EventObject &event)
{
  if (m_BlockNodeModifiedEvents)
    return;

  const auto *_Node = dynamic_cast<const DataNode *>(caller);
  if (_Node)
  {
    const auto *modEvent = dynamic_cast<const itk::ModifiedEvent *>(&event);
    if (modEvent)
      ChangedNodeEvent.Send(_Node);
    else
      DeleteNodeEvent.Send(_Node);
  }
}

void mitk::DataStorage::AddListeners(const DataNode *_Node)
{
  std::lock_guard<std::mutex> locked(m_MutexOne);
  // node must not be 0 and must not be yet registered
  auto *NonConstNode = const_cast<DataNode *>(_Node);
  if (_Node && m_NodeModifiedObserverTags.find(NonConstNode) == m_NodeModifiedObserverTags.end())
  {
    itk::MemberCommand<DataStorage>::Pointer nodeModifiedCommand = itk::MemberCommand<DataStorage>::New();
    nodeModifiedCommand->SetCallbackFunction(this, &DataStorage::OnNodeModifiedOrDeleted);
    m_NodeModifiedObserverTags[NonConstNode] = NonConstNode->AddObserver(itk::ModifiedEvent(), nodeModifiedCommand);

    itk::MemberCommand<DataStorage>::Pointer interactorChangedCommand =
      itk::MemberCommand<DataStorage>::New();
    interactorChangedCommand->SetCallbackFunction(this, &DataStorage::OnNodeInteractorChanged);
    m_NodeInteractorChangedObserverTags[NonConstNode] =
      NonConstNode->AddObserver(InteractorChangedEvent(), interactorChangedCommand);

    // add itk delete listener on datastorage
    itk::MemberCommand<DataStorage>::Pointer deleteCommand = itk::MemberCommand<DataStorage>::New();
    deleteCommand->SetCallbackFunction(this, &DataStorage::OnNodeModifiedOrDeleted);
    // add observer
    m_NodeDeleteObserverTags[NonConstNode] = NonConstNode->AddObserver(itk::DeleteEvent(), deleteCommand);
  }
}

void mitk::DataStorage::RemoveListeners(const DataNode *_Node)
{
  std::lock_guard<std::mutex> locked(m_MutexOne);
  // node must not be 0 and must be registered
  auto *NonConstNode = const_cast<DataNode *>(_Node);
  if (_Node && m_NodeModifiedObserverTags.find(NonConstNode) != m_NodeModifiedObserverTags.end())
  {
    // const cast is bad! but sometimes it is necessary. removing an observer does not really
    // touch the internal state
    NonConstNode->RemoveObserver(m_NodeModifiedObserverTags.find(NonConstNode)->second);
    NonConstNode->RemoveObserver(m_NodeDeleteObserverTags.find(NonConstNode)->second);
    NonConstNode->RemoveObserver(m_NodeInteractorChangedObserverTags.find(NonConstNode)->second);

    m_NodeModifiedObserverTags.erase(NonConstNode);
    m_NodeDeleteObserverTags.erase(NonConstNode);
    m_NodeInteractorChangedObserverTags.erase(NonConstNode);
  }
}

namespace
{
  // Template helper to compute bounding geometry from any node container whose elements
  // are implicitly convertible to const mitk::DataNode* (i.e. DataNode::Pointer or DataNode::ConstPointer).
  template <typename Container>
  mitk::TimeGeometry::ConstPointer ComputeBoundingGeometry3DImpl(const Container *input,
                                                                  const char *boolPropertyKey,
                                                                  const mitk::BaseRenderer *renderer,
                                                                  const char *boolPropertyKey2)
  {
    mitk::BoundingBox::PointsContainer::Pointer pointscontainer = mitk::BoundingBox::PointsContainer::New();

    mitk::BoundingBox::PointIdentifier pointid = 0;
    mitk::Point3D point;

    mitk::Vector3D minSpacing;
    minSpacing.Fill(itk::NumericTraits<mitk::ScalarType>::max());

    const mitk::TimePointType stmax = itk::NumericTraits<mitk::TimePointType>::max();
    const mitk::TimePointType stmin = itk::NumericTraits<mitk::TimePointType>::NonpositiveMin();

    std::set<mitk::TimePointType> existingTimePoints;
    mitk::TimePointType maximalTime = 0;

    // Needed for check of zero bounding boxes
    mitk::ScalarType nullpoint[] = {0, 0, 0, 0, 0, 0};
    mitk::BoundingBox::BoundsArrayType itkBoundsZero(nullpoint);

    for (const auto &node : *input)
    {
      if (node.IsNotNull() && node->GetData() != nullptr && !node->GetData()->IsEmpty() &&
          node->IsOn(boolPropertyKey, renderer) && node->IsOn(boolPropertyKey2, renderer))
      {
        const mitk::TimeGeometry *timeGeometry = node->GetData()->GetUpdatedTimeGeometry();

        if (timeGeometry != nullptr)
        {
          // bounding box (only if non-zero)
          mitk::BoundingBox::BoundsArrayType itkBounds = timeGeometry->GetBoundingBoxInWorld()->GetBounds();
          if (itkBounds == itkBoundsZero)
          {
            continue;
          }

          unsigned char i;
          for (i = 0; i < 8; ++i)
          {
            point = timeGeometry->GetCornerPointInWorld(i);
            if (point[0] * point[0] + point[1] * point[1] + point[2] * point[2] < mitk::large)
              pointscontainer->InsertElement(pointid++, point);
            else
            {
              itkGenericOutputMacro(<< "Unrealistically distant corner point encountered. Ignored. Node: " << node);
            }
          }
          try
          {
            // time bounds
            // iterate over all time steps
            // Attention: Objects with zero bounding box are not respected in time bound calculation
            for (mitk::TimeStepType j = 0; j < timeGeometry->CountTimeSteps(); j++)
            {
              // We must not use 'node->GetData()->GetGeometry(j)->GetSpacing()' here, as it returns the spacing
              // in its original space, which, in case of an image geometry, can have the values in different
              // order than in world space. For the further calculations, we need to have the spacing values
              // in world coordinate order (sag-cor-ax).
              mitk::Vector3D spacing;
              spacing.Fill(1.0);
              node->GetData()->GetGeometry(j)->IndexToWorld(spacing, spacing);
              for (int axis = 0; axis < 3; ++axis)
              {
                const mitk::ScalarType space = std::abs(spacing[axis]);
                if (space < minSpacing[axis])
                {
                  minSpacing[axis] = space;
                }
              }

              const auto curTimeBounds = timeGeometry->GetTimeBounds(j);
              if ((curTimeBounds[0] > stmin) && (curTimeBounds[0] < stmax))
              {
                existingTimePoints.insert(curTimeBounds[0]);
              }
              if ((curTimeBounds[1] > maximalTime) && (curTimeBounds[1] < stmax))
              {
                maximalTime = curTimeBounds[1];
              }
            }
          }
          catch (const itk::ExceptionObject &e)
          {
            MITK_ERROR << e.GetDescription() << std::endl;
          }
        }
      }
    }

    mitk::BoundingBox::Pointer result = mitk::BoundingBox::New();
    result->SetPoints(pointscontainer);
    result->ComputeBoundingBox();

    // compute the number of time steps
    if (existingTimePoints.empty()) // make sure that there is at least one time sliced geometry in the data storage
    {
      existingTimePoints.insert(0.0);
      maximalTime = 1.0;
    }

    mitk::ArbitraryTimeGeometry::Pointer timeGeometry = nullptr;
    if (result->GetPoints()->Size() > 0)
    {
      // Initialize a geometry of a single time step
      mitk::Geometry3D::Pointer geometry = mitk::Geometry3D::New();
      geometry->Initialize();
      // correct bounding-box (is now in mm, should be in index-coordinates)
      // according to spacing
      mitk::BoundingBox::BoundsArrayType bounds = result->GetBounds();
      mitk::AffineTransform3D::OutputVectorType offset;
      for (int i = 0; i < 3; ++i)
      {
        offset[i] = bounds[i * 2];
        bounds[i * 2] = 0.0;
        bounds[i * 2 + 1] = (bounds[i * 2 + 1] - offset[i]) / minSpacing[i];
      }
      geometry->GetIndexToWorldTransform()->SetOffset(offset);
      geometry->SetBounds(bounds);
      geometry->SetSpacing(minSpacing);

      // Initialize the time sliced geometry
      auto tsIterator = existingTimePoints.cbegin();
      auto tsPredecessor = tsIterator++;
      const auto tsEnd = existingTimePoints.cend();
      timeGeometry = mitk::ArbitraryTimeGeometry::New();
      for (; tsIterator != tsEnd; ++tsIterator, ++tsPredecessor)
      {
        timeGeometry->AppendNewTimeStep(geometry, *tsPredecessor, *tsIterator);
      }
      timeGeometry->AppendNewTimeStep(geometry, *tsPredecessor, maximalTime);

      timeGeometry->Update();
    }
    return timeGeometry.GetPointer();
  }
} // namespace

mitk::TimeGeometry::ConstPointer mitk::DataStorage::ComputeBoundingGeometry3D(const SetOfObjects *input,
                                                                               const char *boolPropertyKey,
                                                                               const BaseRenderer *renderer,
                                                                               const char *boolPropertyKey2) const
{
  if (input == nullptr)
    throw std::invalid_argument("DataStorage: input is invalid");

  return ComputeBoundingGeometry3DImpl(input, boolPropertyKey, renderer, boolPropertyKey2);
}

mitk::TimeGeometry::ConstPointer mitk::DataStorage::ComputeBoundingGeometry3D(const ConstSetOfObjects *input,
                                                                               const char *boolPropertyKey,
                                                                               const BaseRenderer *renderer,
                                                                               const char *boolPropertyKey2) const
{
  if (input == nullptr)
    throw std::invalid_argument("DataStorage: input is invalid");

  return ComputeBoundingGeometry3DImpl(input, boolPropertyKey, renderer, boolPropertyKey2);
}

mitk::TimeGeometry::ConstPointer mitk::DataStorage::ComputeBoundingGeometry3D(const char *boolPropertyKey,
                                                                              const BaseRenderer *renderer,
                                                                              const char *boolPropertyKey2) const
{
  return this->ComputeBoundingGeometry3D(this->GetAll(), boolPropertyKey, renderer, boolPropertyKey2);
}

mitk::TimeGeometry::ConstPointer mitk::DataStorage::ComputeVisibleBoundingGeometry3D(const BaseRenderer *renderer,
                                                                                     const char *boolPropertyKey)
{
  return ComputeBoundingGeometry3D("visible", renderer, boolPropertyKey);
}

mitk::BoundingBox::Pointer mitk::DataStorage::ComputeBoundingBox(const char *boolPropertyKey,
                                                                 const BaseRenderer *renderer,
                                                                 const char *boolPropertyKey2)
{
  BoundingBox::PointsContainer::Pointer pointscontainer = BoundingBox::PointsContainer::New();

  BoundingBox::PointIdentifier pointid = 0;
  Point3D point;

  // Needed for check of zero bounding boxes
  ScalarType nullpoint[] = {0, 0, 0, 0, 0, 0};
  BoundingBox::BoundsArrayType itkBoundsZero(nullpoint);

  SetOfObjects::ConstPointer all = this->GetAll();
  for (SetOfObjects::ConstIterator it = all->Begin(); it != all->End(); ++it)
  {
    DataNode::Pointer node = it->Value();
    if ((node.IsNotNull()) && (node->GetData() != nullptr) && (node->GetData()->IsEmpty() == false) &&
        node->IsOn(boolPropertyKey, renderer) && node->IsOn(boolPropertyKey2, renderer))
    {
      const TimeGeometry *geometry = node->GetData()->GetUpdatedTimeGeometry();
      if (geometry != nullptr)
      {
        // bounding box (only if non-zero)
        BoundingBox::BoundsArrayType itkBounds = geometry->GetBoundingBoxInWorld()->GetBounds();
        if (itkBounds == itkBoundsZero)
        {
          continue;
        }

        unsigned char i;
        for (i = 0; i < 8; ++i)
        {
          point = geometry->GetCornerPointInWorld(i);
          if (point[0] * point[0] + point[1] * point[1] + point[2] * point[2] < large)
            pointscontainer->InsertElement(pointid++, point);
          else
          {
            itkGenericOutputMacro(<< "Unrealistically distant corner point encountered. Ignored. Node: " << node);
          }
        }
      }
    }
  }

  BoundingBox::Pointer result = BoundingBox::New();
  result->SetPoints(pointscontainer);
  result->ComputeBoundingBox();

  return result;
}

mitk::TimeBounds mitk::DataStorage::ComputeTimeBounds(const char *boolPropertyKey,
                                                      const BaseRenderer *renderer,
                                                      const char *boolPropertyKey2)
{
  TimeBounds timeBounds;

  TimePointType stmin, stmax, cur;

  stmin = itk::NumericTraits<TimePointType>::NonpositiveMin();
  stmax = itk::NumericTraits<TimePointType>::max();

  timeBounds[0] = stmax;
  timeBounds[1] = stmin;

  SetOfObjects::ConstPointer all = this->GetAll();
  for (SetOfObjects::ConstIterator it = all->Begin(); it != all->End(); ++it)
  {
    DataNode::Pointer node = it->Value();
    if ((node.IsNotNull()) && (node->GetData() != nullptr) && (node->GetData()->IsEmpty() == false) &&
        node->IsOn(boolPropertyKey, renderer) && node->IsOn(boolPropertyKey2, renderer))
    {
      const TimeGeometry *geometry = node->GetData()->GetUpdatedTimeGeometry();
      if (geometry != nullptr)
      {
        const TimeBounds &curTimeBounds = geometry->GetTimeBounds();
        cur = curTimeBounds[0];
        // is it after -infinity, but before everything else that we found until now?
        if ((cur > stmin) && (cur < timeBounds[0]))
          timeBounds[0] = cur;

        cur = curTimeBounds[1];
        // is it before infinity, but after everything else that we found until now?
        if ((cur < stmax) && (cur > timeBounds[1]))
          timeBounds[1] = cur;
      }
    }
  }
  if (!(timeBounds[0] < stmax))
  {
    timeBounds[0] = stmin;
    timeBounds[1] = stmax;
  }
  return timeBounds;
}

void mitk::DataStorage::BlockNodeModifiedEvents(bool block)
{
  m_BlockNodeModifiedEvents = block;
}

mitk::DataNode::Pointer mitk::FindTopmostVisibleNode(const DataStorage::SetOfObjects::ConstPointer nodes,
                                                     const Point3D worldPosition,
                                                     const TimePointType timePoint,
                                                     const BaseRenderer* baseRender)
{
   if (nodes.IsNull())
  {
    return nullptr;
  }

  mitk::DataNode::Pointer topLayerNode = nullptr;
  int maxLayer = std::numeric_limits<int>::min();

  for (const auto &node : *nodes)
  {
    if (node.IsNull())
    {
      continue;
    }

    bool isHelperObject = false;
    node->GetBoolProperty("helper object", isHelperObject);
    if (isHelperObject)
    {
      continue;
    }

    auto data = node->GetData();
    if (nullptr == data)
    {
      continue;
    }

    auto geometry = data->GetGeometry();
    if (nullptr == geometry || !geometry->IsInside(worldPosition))
    {
      continue;
    }

    auto timeGeometry = data->GetUpdatedTimeGeometry();
    if (nullptr == timeGeometry)
    {
      continue;
    }

    if (!timeGeometry->IsValidTimePoint(timePoint))
    {
      continue;
    }

    int layer = 0;
    if (!node->GetIntProperty("layer", layer, baseRender))
    {
      continue;
    }

    if (layer <= maxLayer)
    {
      continue;
    }

    if (!node->IsVisible(baseRender))
    {
      continue;
    }

    topLayerNode = node;
    maxLayer = layer;
  }

  return topLayerNode;
}
