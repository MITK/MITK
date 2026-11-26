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

#include <algorithm>
#include <set>

namespace
{
  /** Whether the timepoint's newest finished result is older than its image or its voxels. */
  bool IsOutdated(const mitk::LongiTrack::Case& aCase, std::size_t timepoint, const QmitkImageStatisticsDataGenerator& generator)
  {
    const auto* imageNode = aCase.GetImageNode(timepoint);
    const auto result = generator.GetLatestResult(imageNode, aCase.GetSegmentationNode(timepoint), false, false);
    const auto* statistics = result.IsNotNull() ? dynamic_cast<const mitk::ImageStatisticsContainer*>(result->GetData()) : nullptr;

    // Without a result, or while one is computed, a computation runs already.
    if (nullptr == statistics || statistics->IsWIP())
      return false;

    const auto* segmentation = aCase.GetSegmentation(timepoint);
    auto changed = imageNode->GetData()->GetMTime();
    for (unsigned int group = 0; group < segmentation->GetNumberOfGroups(); ++group)
      changed = std::max(changed, segmentation->GetGroupImage(group)->GetMTime());

    return statistics->GetMTime() < changed;
  }
}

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

mitk::LongiTrack::Volumes::Volumes(const Case* aCase, QObject* parent)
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

    // The results carry their state, also those of the Image Statistics
    // view's generator, which reach this one only as a finished generation.
    connect(generator.get(), &QmitkDataGeneratorBase::NewDataAvailable, this, &Volumes::Changed);
    connect(generator.get(), &QmitkDataGeneratorBase::JobError, this, &Volumes::Changed);
    connect(generator.get(), &QmitkDataGeneratorBase::GenerationFinished, this, &Volumes::Changed);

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
      iter = m_Generators.erase(iter);
    }
  }

  // The generators watch the nodes. An undo restores the voxels without
  // modifying the segmentation's node, so no computation would follow, and
  // Get() would show the outdated values as pending forever.
  for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
  {
    auto& generator = *m_Generators.at(m_Case->GetSegmentationNode(timepoint));
    if (IsOutdated(*m_Case, timepoint, generator))
      generator.Generate();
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

  // The newest result, a computation's placeholder included, tells whether
  // one runs or failed; it may also be the Image Statistics view's.
  const auto* imageNode = m_Case->GetImageNode(timepoint);
  const auto result = generator->second->GetLatestResult(imageNode, segmentationNode, false, false);
  const auto* statistics = result.IsNotNull() ? dynamic_cast<const ImageStatisticsContainer*>(result->GetData()) : nullptr;

  if (nullptr != statistics && statistics->IsFailed())
  {
    const auto reason = statistics->GetFailureReason();
    cell.State = Cell::Kind::Failed;
    cell.Error = reason.empty() ? "Computing the volume failed." : reason;
    return cell;
  }

  cell.State = Cell::Kind::Pending;
  if (nullptr == statistics || statistics->IsWIP())
    return cell;

  // Only voxels change a volume, so the lesion's group image, not the
  // segmentation, decides whether the result is outdated. The segmentation's
  // own MTime, which the statistics test, also moves with label records and
  // with the active label, which the lesion focus sets; no volume would show
  // then, with no computation to follow. Once #999 takes the active label out
  // of the segmentation, this can go back to the statistics' own test.
  const auto* segmentation = m_Case->GetSegmentation(timepoint);
  const auto value = static_cast<Label::PixelType>(m_Case->GetLesionNumber(lesion));
  const auto voxelsTime = segmentation->ExistLabel(value)
    ? segmentation->GetGroupImage(segmentation->GetGroupIndexOfLabel(value))->GetMTime()
    : segmentation->GetMTime();
  const auto resultTime = statistics->GetMTime();

  // An outdated value is never shown: the change also started its computation.
  if (!(imageNode->GetData()->GetMTime() < resultTime && voxelsTime < resultTime))
    return cell;

  cell.State = Cell::Kind::Value;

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
