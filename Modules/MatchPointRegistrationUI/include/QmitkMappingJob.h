/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkMappingJob_h
#define QmitkMappingJob_h

// QT
#include <QObject>
#include <QRunnable>

// ITK
#include <itkCommand.h>

// MatchPoint
#include <mapRegistrationBase.h>

// MITK
#include <mitkDataMappingHelper.h>
#include <mitkDataNode.h>
#include <mitkImageMappingHelper.h>
#include <mitkPointSet.h>
#include <mitkProgressTask.h>

#include <MitkMatchPointRegistrationUIExports.h>

#include <memory>

/**
 * \struct QmitkMappingJobSettings
 * \brief Settings of a mapping (image, segmentation or point set transformation) job: how the
 *        data is mapped, and the name of the result.
 *
 * \sa QmitkMappingJob, QmitkFramesRegistrationJob, QmitkMapperSettingsWidget
 */
struct MITKMATCHPOINTREGISTRATIONUI_EXPORT QmitkMappingJobSettings
{
public:
  /** \brief Display name for the mapped result. */
  std::string m_MappedName;

  /** \brief How the data is mapped. */
  mitk::DataMappingSettings m_MappingSettings;
};

/**
 * \class QmitkMappingJob
 * \brief QRunnable job that maps (transforms) data using a MatchPoint registration in a background thread.
 *
 * This job applies a registration stored in a mitk::MAPRegistrationWrapper (wrapped in a
 * DataNode) to input data, which can be a mitk::Image, mitk::PointSet, or
 * mitk::MultiLabelSegmentation. The mapping behavior is controlled by the inherited
 * QmitkMappingJobSettings.
 *
 * When m_MappingSettings.m_RefineGeometry is true, the job performs geometry refinement instead of
 * full pixel-wise mapping (only applicable to images and segmentations; point sets are refused).
 *
 * The job emits MapResultIsAvailable with the transformed data upon success, or Error
 * with a description string upon failure.
 *
 * The job shows itself as an indeterminate, not cancelable mitk::ProgressTask from
 * construction to destruction. While it maps, it holds a use guard of the registration
 * (mitk::MAPRegistrationWrapper::AcquireUse()).
 *
 * \sa QmitkMappingJobSettings, QmitkRegistrationJob, QmitkFramesRegistrationJob
 */
class MITKMATCHPOINTREGISTRATIONUI_EXPORT QmitkMappingJob : public QObject,
                                                            public QRunnable,
                                                            public QmitkMappingJobSettings
{
  // this is needed for all Qt objects that should have a Qt meta-object
  // (everything that derives from QObject and wants to have signal/slots)
  Q_OBJECT

public:
  /**
   * \brief Constructs the job with default mapping settings and starts the progress task
   *        that shows it.
   *
   * The task handle belongs to the constructing thread until run() starts, then to the
   * worker; the task ends when the job is deleted.
   *
   * \param[in] taskName What the task card shows, e.g. "Map 'MR' as 'MR in CT space'".
   */
  explicit QmitkMappingJob(const std::string &taskName);

  /** \brief Destructor. Ends the progress task. */
  ~QmitkMappingJob() override;

  /**
   * \brief The id of the job's progress task, or 0 without a progress service.
   *
   * Fixed at construction; safe to call from any thread.
   */
  mitk::ProgressTaskId GetTaskId() const;

  /**
   * \brief Executes the mapping or geometry refinement operation.
   *
   * Depending on m_MappingSettings.m_RefineGeometry, either refines the geometry of the input image or
   * segmentation, or maps the input data (image, point set, or multi-label segmentation) using
   * the stored registration.
   * Emits MapResultIsAvailable on success or Error on failure.
   */
  void run() override;

signals:
  /**
   * \brief Emitted when an error occurs during mapping.
   * \param[in] err Description of the error.
   */
  void Error(QString err);

  /**
   * \brief Emitted when the mapped result data is available.
   * \param[in] spMappedData The transformed/mapped data.
   * \param[in] job Pointer to this job instance for context.
   */
  void MapResultIsAvailable(mitk::BaseData::Pointer spMappedData, const QmitkMappingJob *job);

  /**
   * \brief Meant for MatchPoint event messages during mapping; currently not emitted, because the
   *        job observes no mapping events.
   * \param[in] info Information message string.
   */
  void AlgorithmInfo(QString info);

public:
  /** \brief Data node containing the mitk::MAPRegistrationWrapper to use for mapping. */
  mitk::DataNode::Pointer m_spRegNode;

  /** \brief The input data to be mapped (image, point set, or multi-label segmentation). */
  mitk::BaseData::ConstPointer m_spInputData;

  /** \brief Optional reference geometry for image and segmentation mapping. If null, the result has the grid of the input. */
  mitk::BaseGeometry::Pointer m_spRefGeometry;

  /**
   * \brief Returns the MatchPoint registration extracted from the registration data node.
   * \return Const pointer to the underlying MatchPoint registration.
   * \pre m_spRegNode must contain a valid mitk::MAPRegistrationWrapper.
   */
  const map::core::RegistrationBase *GetRegistration() const;

protected:
  // mapped data.
  mitk::BaseData::Pointer m_spMappedData;

  ::itk::MemberCommand<QmitkMappingJob>::Pointer m_spCommand;
  unsigned long m_ObserverID;

  std::unique_ptr<mitk::ProgressTask> m_Task;
  mitk::ProgressTaskId m_TaskId;

  // Helper functions
  const mitk::Image *GetInputDataAsImage() const;
  const mitk::PointSet *GetInputDataAsPointSet() const;

  void OnMapAlgorithmEvent(::itk::Object *, const itk::EventObject &event);
};

#endif
