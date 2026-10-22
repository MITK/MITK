/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackVolumes.h>

#include <QmitkImageStatisticsDataGenerator.h>

#include <mitkImageStatisticsConstants.h>
#include <mitkImageStatisticsContainer.h>
#include <mitkImageStatisticsContainerManager.h>

#include <set>

std::vector<mitk::DataNode*> mitk::LongiTrack::Volumes::GetResultNodes() const
{
  std::vector<DataNode*> nodes;

  for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
  {
    const auto predicate = ImageStatisticsContainerManager::GetStatisticsPredicateForSources(
      m_Case->GetImageNode(timepoint)->GetData(), m_Case->GetSegmentationNode(timepoint)->GetData());

    const auto results = m_Case->GetDataStorage()->GetSubset(predicate);
    for (const auto& node : *results)
      nodes.push_back(node);
  }

  return nodes;
}

mitk::LongiTrack::Volumes::Volumes(Case* aCase, QObject* parent)
  : QObject(parent),
    m_Case(aCase)
{
  if (nullptr == m_Case)
    mitkThrowException(Exception) << "Volumes need a case.";

  connect(m_Case, &Case::Changed, this, &Volumes::Update);
  this->Update();
}

mitk::LongiTrack::Volumes::~Volumes() = default;

void mitk::LongiTrack::Volumes::Update()
{
  std::set<const DataNode*> segmentations;

  for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
  {
    const auto* segmentationNode = m_Case->GetSegmentationNode(timepoint);
    segmentations.insert(segmentationNode);

    if (m_Generators.count(segmentationNode) > 0)
      continue;

    auto generator = std::make_unique<QmitkImageStatisticsDataGenerator>(m_Case->GetDataStorage());
    generator->SetImageNodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ m_Case->GetImageNode(timepoint) });
    generator->SetROINodes(QmitkImageAndRoiDataGeneratorBase::ConstNodeVectorType{ segmentationNode });

    connect(generator.get(), &QmitkDataGeneratorBase::NewDataAvailable, this, [this, segmentationNode]()
      {
        m_Errors.erase(segmentationNode);
        emit Changed();
      });
    connect(generator.get(), &QmitkDataGeneratorBase::JobError, this, [this, segmentationNode](QString error)
      {
        m_Errors[segmentationNode] = error.toStdString();
        emit Changed();
      });

    generator->SetAutoUpdate(true);
    generator->Generate();
    m_Generators.emplace(segmentationNode, std::move(generator));
  }

  for (auto iter = m_Generators.begin(); iter != m_Generators.end();)
  {
    if (segmentations.count(iter->first) > 0)
    {
      ++iter;
    }
    else
    {
      m_Errors.erase(iter->first);
      iter = m_Generators.erase(iter);
    }
  }
}

mitk::LongiTrack::Volumes::Cell mitk::LongiTrack::Volumes::Get(const LesionUID& lesion, std::size_t timepoint) const
{
  Cell cell;
  const auto entry = m_Case->GetEntry(lesion, timepoint);

  if (!entry.has_value())
    return cell;

  if (PointState::Absent == entry->State)
  {
    cell.State = Cell::Kind::Value;
    return cell;
  }

  if (PointState::NotAssessable == entry->State || !entry->Basis.has_value())
    return cell;

  const auto* segmentationNode = m_Case->GetSegmentationNode(timepoint);
  const auto generator = m_Generators.find(segmentationNode);
  if (m_Generators.end() == generator)
    return cell;

  const auto* imageNode = m_Case->GetImageNode(timepoint);
  const auto result = generator->second->GetLatestResult(imageNode, segmentationNode, false, false);

  if (result.IsNull())
  {
    cell.State = Cell::Kind::Pending;
    return cell;
  }

  std::string status;
  if (result->GetStringProperty(STATS_GENERATION_STATUS_PROPERTY_NAME.c_str(), status))
  {
    if (STATS_GENERATION_STATUS_VALUE_FAILED == status)
    {
      const auto error = m_Errors.find(segmentationNode);
      cell.State = Cell::Kind::Failed;
      cell.Error = m_Errors.end() != error ? error->second : "Computing the volume failed.";
    }
    else
    {
      cell.State = Cell::Kind::Pending;
    }

    return cell;
  }

  const auto* statistics = dynamic_cast<const ImageStatisticsContainer*>(result->GetData());
  if (nullptr == statistics)
  {
    cell.State = Cell::Kind::Pending;
    return cell;
  }

  cell.State = Cell::Kind::Value;

  // Only voxels change a volume, so the lesion's group image, not the
  // segmentation, decides whether the result is outdated. The segmentation's
  // own MTime, which the statistics test, also moves with label records and
  // with the active label, which the lesion focus sets; every volume would
  // read outdated then, with no computation to follow. Once #999 takes the
  // active label out of the segmentation, this can go back to the statistics'
  // own test, at the price of outdated marks after label-only changes.
  const auto* segmentation = m_Case->GetSegmentation(timepoint);
  const auto value = static_cast<Label::PixelType>(m_Case->GetLesionNumber(lesion));
  const auto voxelsTime = segmentation->ExistLabel(value)
    ? segmentation->GetGroupImage(segmentation->GetGroupIndexOfLabel(value))->GetMTime()
    : segmentation->GetMTime();
  const auto resultTime = statistics->GetMTime();
  cell.Outdated = !(imageNode->GetData()->GetMTime() < resultTime && voxelsTime < resultTime);

  // A label without voxels gets no statistics at all.
  const auto number = static_cast<ImageStatisticsContainer::LabelValueType>(m_Case->GetLesionNumber(lesion));
  if (statistics->StatisticsExist(number, 0))
  {
    const auto cubicMillimeters = statistics->GetStatistics(number, 0).GetValueConverted<ImageStatisticsContainer::RealType>(
      ImageStatisticsConstants::VOLUME());
    cell.Milliliters = cubicMillimeters / 1000.0;
  }

  return cell;
}
