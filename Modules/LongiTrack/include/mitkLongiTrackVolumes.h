/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackVolumes_h
#define mitkLongiTrackVolumes_h

#include <mitkLongiTrackCase.h>

#include <QObject>

#include <map>
#include <memory>
#include <string>

class QmitkImageStatisticsDataGenerator;

namespace mitk::LongiTrack
{
  /** \brief Lesion volumes of a case, computed by MITK's image statistics.
   *
   * One QmitkImageStatisticsDataGenerator per timepoint computes the
   * statistics of the timepoint image within its LongiTrack segmentation, per
   * label, in the background. A single generator for all timepoints would
   * compute every image with every segmentation. The generators keep the
   * default settings of the Image Statistics view, so the view and
   * LongiTrack find each other's results instead of computing twice.
   *
   * The generators update by themselves when a segmentation node is
   * modified, which every mask transfer and every Segmentation tool does.
   * An undo restores the voxels without modifying the node; the next change
   * of the case, which the undo causes, starts the computation then.
   */
  class MITKLONGITRACK_EXPORT Volumes : public QObject
  {
    Q_OBJECT

  public:
    /** \brief What a lesion's volume cell shows on one timepoint. */
    struct Cell
    {
      enum class Kind
      {
        /** No volume: no entry, not segmented, or NotAssessable. */
        None,
        /** Being computed. A value computed before the voxels or the image last changed is never shown; the
         *  computation that the change started replaces it. A change of a lesion's record, or of the active
         *  label, changes no voxel and keeps the value. */
        Pending,
        /** Computing failed; see Error. */
        Failed,
        Value
      };

      Kind State = Kind::None;
      double Milliliters = 0.0;
      std::string Error;
    };

    explicit Volumes(const Case* aCase, QObject* parent = nullptr);
    ~Volumes() override;

    /** \brief Absent counts as 0 ml without computation; a segmented lesion without voxels has 0 ml, too. */
    Cell Get(const LesionUID& lesion, std::size_t timepoint) const;

    /** \brief Matches the generators to the case's timepoints, and computes again where a timepoint's result is
     *  older than its image or its voxels. Called on every change of the case. */
    void Update();

    /** \brief The statistics nodes in the data storage of every timepoint's image and segmentation, finished or not.
     *
     * The computations add them as helper objects, and the Image Statistics
     * view finds the same ones. They go with the case's segmentations, which
     * are their masks.
     */
    std::vector<DataNode*> GetResultNodes() const;

  signals:
    /** \brief A result arrived, a computation failed, or all computations settled. */
    void Changed();

  private:
    const Case* m_Case;
    std::map<const DataNode*, std::unique_ptr<QmitkImageStatisticsDataGenerator>> m_Generators;
  };
}

#endif
