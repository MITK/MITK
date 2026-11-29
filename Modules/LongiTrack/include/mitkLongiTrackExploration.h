/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackExploration_h
#define mitkLongiTrackExploration_h

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackVolumes.h>

#include <QDate>

#include <functional>
#include <optional>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief What the exploration table shows for a lesion on one timepoint.
   *
   * Every cell is final, open work or transient, so that a missing value is
   * never read as remission while work is left.
   */
  struct MITKLONGITRACK_EXPORT ExplorationCell
  {
    enum class Kind
    {
      /** Confirmed with a current mask: a volume. Final. */
      Volume,
      /** Absent: 0 ml. Final. */
      Absent,
      /** Not assessable: no value. Final. */
      NotAssessable,
      /** The chain ended earlier, or the lesion starts later. Final. */
      Blank,
      /** Work is left on this timepoint; see Work. */
      Open,
      /** The volume is being computed. Transient. */
      Computing,
      /** Computing the volume failed. Transient. */
      Failed
    };

    enum class OpenWork
    {
      Proposed,
      NoProposal,
      NotSegmented,
      Stale,
      /** No entry, and the lesion's nearest earlier entry does not end its chain. */
      NotPropagated
    };

    Kind State = Kind::Blank;

    /** Only for Kind::Open. */
    OpenWork Work = OpenWork::NotPropagated;

    /** For Volume, and 0 for Absent. */
    double Milliliters = 0.0;

    /** For Volume: the mask waits for the user's review, so the value is provisional; see Case::IsMaskAccepted(). */
    bool Unreviewed = false;

    /** For Volume: the change against the previous final value, if that is not 0. */
    std::optional<double> PercentFromPrevious;

    bool IsFinal() const;

    /** Volume or Absent. */
    bool HasValue() const;
  };

  /** \brief A lesion's row of the exploration table, one cell per timepoint. */
  struct ExplorationRow
  {
    LesionUID Lesion;
    unsigned int Number = 0;
    std::vector<ExplorationCell> Cells;

    /** The last final value against the first, if there are two and the first is not 0. */
    std::optional<double> PercentSinceFirst;

    /** Some cell is open, so PercentSinceFirst may still change. */
    bool HasOpenWork = false;
  };

  /** \brief A lesion's volume on a timepoint, as Volumes::Get() gives it. */
  using VolumeLookup = std::function<Volumes::Cell(const LesionUID& lesion, std::size_t timepoint)>;

  /** \brief The rows of all lesions, ordered by number. */
  MITKLONGITRACK_EXPORT std::vector<ExplorationRow> GetExplorationRows(const Case& aCase, const VolumeLookup& volume);

  /** \brief The change from \c from to \c to in percent; none if \c from is 0. */
  MITKLONGITRACK_EXPORT std::optional<double> GetPercentChange(double from, double to);

  /** \brief The number of open cells per timepoint. */
  MITKLONGITRACK_EXPORT std::vector<unsigned int> GetOpenCounts(const std::vector<ExplorationRow>& rows, std::size_t numberOfTimepoints);

  /** \brief One point of a lesion's curve. */
  struct ChartPoint
  {
    std::size_t Timepoint = 0;
    double Value = 0.0;

    /** A final value. An open cell repeats the last final value as a point that is not final. */
    bool Final = true;
  };

  /** \brief A lesion's curve: runs of points, broken where the lesion is not assessable. */
  struct ChartSeries
  {
    LesionUID Lesion;
    std::vector<std::vector<ChartPoint>> Runs;
  };

  enum class ChartAxis
  {
    Milliliters,
    PercentSinceFirst
  };

  /** \brief The curves of all lesions with a final value.
   *
   * A final value gives a point, Absent a point at 0. Not assessable breaks
   * the curve. An open cell gives a point that is not final at the last
   * final value. With ChartAxis::PercentSinceFirst, values are relative to
   * the lesion's first final value, and lesions whose first value is 0 have
   * no curve.
   */
  MITKLONGITRACK_EXPORT std::vector<ChartSeries> GetChartSeries(const std::vector<ExplorationRow>& rows, ChartAxis axis);

  /** \brief Each timepoint's date, see Case::GetDate(), or none at all if one is missing. */
  MITKLONGITRACK_EXPORT std::vector<QDate> GetDates(const Case& aCase);
}

#endif
