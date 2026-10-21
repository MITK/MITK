/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackExploration.h>

#include <mitkPropertyNameHelper.h>

#include <algorithm>

namespace
{
  using mitk::LongiTrack::ExplorationCell;
  using mitk::LongiTrack::PointState;
  using Kind = ExplorationCell::Kind;
  using OpenWork = ExplorationCell::OpenWork;

  ExplorationCell Open(OpenWork work)
  {
    ExplorationCell cell;
    cell.State = Kind::Open;
    cell.Work = work;
    return cell;
  }

  ExplorationCell Plain(Kind state)
  {
    ExplorationCell cell;
    cell.State = state;
    return cell;
  }

  /** The timepoint of the lesion's last entry. */
  std::size_t LastEntry(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion)
  {
    std::size_t last = aCase.GetStart(lesion);
    for (auto timepoint = last; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
    {
      if (aCase.GetEntry(lesion, timepoint).has_value())
        last = timepoint;
    }

    return last;
  }

  ExplorationCell CellOf(const mitk::LongiTrack::Case& aCase, const mitk::LongiTrack::LesionUID& lesion, std::size_t timepoint,
    const mitk::LongiTrack::VolumeLookup& volume)
  {
    const auto entry = aCase.GetEntry(lesion, timepoint);

    if (!entry.has_value())
    {
      if (timepoint < aCase.GetStart(lesion))
        return Plain(Kind::Blank);

      return aCase.GetEntry(lesion, LastEntry(aCase, lesion))->EndsChain() ? Plain(Kind::Blank) : Open(OpenWork::NotPropagated);
    }

    switch (entry->State)
    {
      case PointState::Absent:
        return Plain(Kind::Absent);

      case PointState::NotAssessable:
        return Plain(Kind::NotAssessable);

      case PointState::NoProposal:
        return Open(OpenWork::NoProposal);

      case PointState::Proposed:
        return Open(entry->PointStale ? OpenWork::Stale : OpenWork::Proposed);

      default:
        break;
    }

    // An unlocked start point waits for Accept, as a proposal does.
    if (!entry->IsConfirmed())
      return Open(OpenWork::Proposed);

    if (entry->PointStale)
      return Open(OpenWork::Stale);

    if (!entry->Basis.has_value())
    {
      const auto next = timepoint + 1 < aCase.GetNumberOfTimepoints() ? aCase.GetEntry(lesion, timepoint + 1) : std::nullopt;
      const bool maskWaits = aCase.GetStart(lesion) == timepoint && next.has_value() && next->EndsChain();
      return maskWaits ? Plain(Kind::MaskWaits) : Open(OpenWork::NotSegmented);
    }

    if (entry->MaskStale)
      return Open(OpenWork::Stale);

    const auto computed = volume(lesion, timepoint);
    switch (computed.State)
    {
      case mitk::LongiTrack::Volumes::Cell::Kind::Value:
      {
        auto cell = Plain(Kind::Volume);
        cell.Milliliters = computed.Milliliters;
        cell.Outdated = computed.Outdated;
        return cell;
      }

      case mitk::LongiTrack::Volumes::Cell::Kind::Failed:
        return Plain(Kind::Failed);

      default:
        return Plain(Kind::Computing);
    }
  }

  std::optional<double> PercentChange(double from, double to)
  {
    if (0.0 == from)
      return std::nullopt;

    return (to / from - 1.0) * 100.0;
  }
}

bool mitk::LongiTrack::ExplorationCell::IsFinal() const
{
  return Kind::Volume == State || Kind::Absent == State || Kind::NotAssessable == State || Kind::Blank == State ||
    Kind::MaskWaits == State;
}

bool mitk::LongiTrack::ExplorationCell::HasValue() const
{
  return Kind::Volume == State || Kind::Absent == State;
}

std::vector<mitk::LongiTrack::ExplorationRow> mitk::LongiTrack::GetExplorationRows(const Case& aCase, const VolumeLookup& volume)
{
  std::vector<ExplorationRow> rows;

  for (const auto& lesion : aCase.GetLesions())
  {
    ExplorationRow row;
    row.Lesion = lesion;
    row.Number = aCase.GetLesionNumber(lesion);

    std::optional<double> first;
    std::optional<double> previous;

    for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
    {
      auto cell = CellOf(aCase, lesion, timepoint, volume);

      if (cell.HasValue())
      {
        if (Kind::Volume == cell.State && previous.has_value())
          cell.PercentFromPrevious = PercentChange(*previous, cell.Milliliters);

        if (!first.has_value())
          first = cell.Milliliters;
        else
          row.PercentSinceFirst = PercentChange(*first, cell.Milliliters);

        previous = cell.Milliliters;
      }

      row.HasOpenWork = row.HasOpenWork || Kind::Open == cell.State;
      row.Cells.push_back(cell);
    }

    rows.push_back(row);
  }

  return rows;
}

std::vector<unsigned int> mitk::LongiTrack::GetOpenCounts(const std::vector<ExplorationRow>& rows, std::size_t numberOfTimepoints)
{
  std::vector<unsigned int> counts(numberOfTimepoints, 0);

  for (const auto& row : rows)
  {
    for (std::size_t timepoint = 0; timepoint < numberOfTimepoints && timepoint < row.Cells.size(); ++timepoint)
    {
      if (Kind::Open == row.Cells[timepoint].State)
        ++counts[timepoint];
    }
  }

  return counts;
}

std::vector<mitk::LongiTrack::ChartSeries> mitk::LongiTrack::GetChartSeries(const std::vector<ExplorationRow>& rows, ChartAxis axis)
{
  std::vector<ChartSeries> allSeries;

  for (const auto& row : rows)
  {
    const auto firstCell = std::find_if(row.Cells.begin(), row.Cells.end(), [](const ExplorationCell& cell) { return cell.HasValue(); });
    if (row.Cells.end() == firstCell || (ChartAxis::PercentSinceFirst == axis && 0.0 == firstCell->Milliliters))
      continue;

    const auto first = firstCell->Milliliters;
    const auto toAxis = [axis, first](double milliliters)
      {
        return ChartAxis::PercentSinceFirst == axis ? (milliliters / first - 1.0) * 100.0 : milliliters;
      };

    ChartSeries series;
    series.Lesion = row.Lesion;
    std::vector<ChartPoint> run;
    std::optional<double> lastValue;

    for (std::size_t timepoint = 0; timepoint < row.Cells.size(); ++timepoint)
    {
      const auto& cell = row.Cells[timepoint];

      if (cell.HasValue())
      {
        lastValue = cell.Milliliters;
        run.push_back({ timepoint, toAxis(cell.Milliliters), true });
      }
      else if (Kind::NotAssessable == cell.State)
      {
        if (!run.empty())
          series.Runs.push_back(run);
        run.clear();
      }
      else if (Kind::Open == cell.State && lastValue.has_value())
      {
        run.push_back({ timepoint, toAxis(*lastValue), false });
      }
    }

    if (!run.empty())
      series.Runs.push_back(run);

    allSeries.push_back(series);
  }

  return allSeries;
}

std::vector<QDate> mitk::LongiTrack::GetStudyDates(const Case& aCase)
{
  std::vector<QDate> dates;

  for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
  {
    const auto* data = aCase.GetImageNode(timepoint)->GetData();
    std::string value;

    if (nullptr == data || !GetDICOMPropertyValue(0x0008, 0x0020, data->GetPropertyList(), value))
      return {};

    const auto date = QDate::fromString(QString::fromStdString(value).trimmed(), "yyyyMMdd");
    if (!date.isValid())
      return {};

    dates.push_back(date);
  }

  return dates;
}
