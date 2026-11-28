/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QmitkRegistrationJob_h
#define QmitkRegistrationJob_h

// QT
#include <QObject>
#include <QRunnable>

// ITK
#include <itkCommand.h>

// MITK
#include <mitkDataNode.h>
#include <mitkImage.h>
#include <mitkMAPRegistrationWrapper.h>
#include <mitkProgressTask.h>

// MatchPoint
#include <mapDeploymentDLLInfo.h>
#include <mapIterativeAlgorithmInterface.h>
#include <mapMultiResRegistrationAlgorithmInterface.h>
#include <mapRegistrationAlgorithmBase.h>
#include <mapRegistrationBase.h>

#include <MitkMatchPointRegistrationUIExports.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

/**
 * \class QmitkRegistrationJob
 * \brief QRunnable job that performs image registration using a MatchPoint algorithm in a background thread.
 *
 * This job executes a MatchPoint registration algorithm on a pair of moving and target
 * data sets (typically images) in a QThreadPool, keeping the GUI thread responsive. It
 * observes algorithm events (iterations, level changes, status updates) and relays them
 * as Qt signals for progress reporting.
 *
 * Optional masks can be set for both moving and target data. On successful completion,
 * the job emits RegResultIsAvailable with a mitk::MAPRegistrationWrapper containing
 * the computed registration. The Finished signal is always emitted at the end.
 *
 * The job shows itself as a mitk::ProgressTask from construction to destruction, with the
 * levels times the maximum iterations as steps when the algorithm tells them. The task is
 * cancelable if the algorithm is stoppable; a cancel request stops the algorithm as the Stop
 * of the views does, at the algorithm's next iteration or level event. A run whose cancel was
 * requested before the algorithm delivered its registration delivers none, also if the
 * algorithm completed it because no such event followed the request. A cancel request before
 * run() skips the run.
 *
 * Every live instance counts as a registration run (GetLiveRunCount()), from construction
 * until it is deleted, so a run counts while it is queued and while a canceled algorithm is
 * still stopping.
 *
 * The registration the job delivers carries the values of the algorithm's parameters that the
 * run started with (mitk::MAPAlgorithmParameterHelper::GetStoredParameterValues()).
 *
 * \sa QmitkFramesRegistrationJob, QmitkMappingJob, mitk::MAPAlgorithmHelper
 */
class MITKMATCHPOINTREGISTRATIONUI_EXPORT QmitkRegistrationJob : public QObject, public QRunnable
{
  // this is needed for all Qt objects that should have a Qt meta-object
  // (everything that derives from QObject and wants to have signal/slots)
  Q_OBJECT

public:
  /**
   * \brief Constructs the registration job with the given algorithm.
   *
   * Registers an ITK observer on the algorithm and starts the progress
   * task that shows the job, cancelable if the algorithm is stoppable.
   * The task handle belongs to the constructing thread until run()
   * starts, then to the worker; the task ends when the job is deleted.
   *
   * \param[in] pAlgorithm Pointer to the MatchPoint registration algorithm to use.
   *   The job takes shared ownership via a smart pointer.
   * \param[in] taskName What the task card shows, e.g. "Register 'MR' onto 'CT' as 'Reg #3'".
   * \pre pAlgorithm must not be \c nullptr.
   */
  QmitkRegistrationJob(::map::algorithm::RegistrationAlgorithmBase *pAlgorithm, const std::string &taskName);

  /**
   * \brief Destructor. Removes the algorithm event observer and ends the progress task.
   */
  ~QmitkRegistrationJob() override;

  /**
   * \brief The id of the job's progress task, or 0 without a progress service.
   *
   * Fixed at construction; safe to call from any thread.
   */
  mitk::ProgressTaskId GetTaskId() const;

  /**
   * \brief Whether the cancel of the job's task was requested before the algorithm delivered
   *        its registration (or before run() started).
   *
   * Safe to call from any thread.
   */
  bool IsCanceledBeforeResult() const;

  /**
   * \brief Who asked the job's task to stop: the ActionOriginScope name of the requesting thread,
   *        like the client of a REST request; empty for the user in the Workbench, and while no
   *        cancel was requested or the job has no task.
   *
   * Safe to call from any thread.
   */
  std::string GetCancelOrigin() const;

  /**
   * \brief The number of live registration runs of this process: instances of
   *        QmitkRegistrationJob and QmitkFramesRegistrationJob that are not deleted yet.
   */
  static std::size_t GetLiveRunCount();

  /** \brief How far a run has come, as far as its algorithm tells. */
  struct RunProgress
  {
    /** \brief The current resolution level, counted from 1; absent for algorithms without levels. */
    std::optional<unsigned long> m_Level;
    /** \brief The number of resolution levels; absent where m_Level is. */
    std::optional<unsigned long> m_Levels;
    /** \brief The current iteration of the level; absent if the algorithm does not count them. */
    std::optional<unsigned long> m_Iteration;
    /** \brief The maximum iterations of the current level, as the algorithm reports it; absent if it reports none. */
    std::optional<unsigned long> m_MaxIterations;
    /** \brief The part of the run that is done, from 0 to 1; absent if the algorithm reports no maximum iterations. */
    std::optional<double> m_Fraction;
  };

  /**
   * \brief How far the run has come.
   *
   * Updated before AlgorithmIterated and LevelChanged are emitted. Safe to call from any thread.
   */
  RunProgress GetRunProgress() const;

  /**
   * \brief Why the algorithm stopped, as MatchPoint words it, like the stop condition of its
   *        optimizer; empty before the algorithm stopped and if it gives no reason.
   *
   * Safe to call from any thread.
   */
  std::string GetStopCondition() const;

  /**
   * \brief Executes the registration algorithm.
   *
   * Sets moving and target data (and optional masks) on the algorithm via
   * mitk::MAPAlgorithmHelper, reads the values of the algorithm's parameters,
   * runs the registration, and wraps the result in a mitk::MAPRegistrationWrapper
   * that stores the parameter values. Emits RegResultIsAvailable on success
   * or Error on failure, also when a cancel stopped the algorithm. A registration
   * the algorithm completed although the cancel came before the result
   * (IsCanceledBeforeResult()) is discarded: AlgorithmInfo instead of
   * RegResultIsAvailable. Always emits Finished.
   */
  void run() override;

signals:
  /** \brief Emitted when the job has completed (regardless of success or failure). */
  void Finished();

  /**
   * \brief Emitted when an error occurs during registration.
   * \param[in] err Description of the error.
   */
  void Error(QString err);

  /**
   * \brief Emitted when the registration result is available; not after a cancel before the result.
   * \param[in] spResultRegistration The computed registration wrapped in a MAPRegistrationWrapper.
   * \param[in] pJob Pointer to this job instance for context.
   */
  void RegResultIsAvailable(mitk::MAPRegistrationWrapper::Pointer spResultRegistration,
                            const QmitkRegistrationJob *pJob);

  /**
   * \brief Emitted when the algorithm completes an iteration.
   * \param[in] info Descriptive text about the iteration.
   * \param[in] hasIterationCount True if the algorithm provides an iteration count.
   * \param[in] currentIteration The current iteration number (valid only if \p hasIterationCount is true).
   */
  void AlgorithmIterated(QString info, bool hasIterationCount, unsigned long currentIteration);

  /**
   * \brief Emitted when the algorithm changes its multi-resolution level.
   * \param[in] info Descriptive text about the level change.
   * \param[in] hasLevelCount True if the algorithm provides a level count.
   * \param[in] currentLevel The current level number (valid only if \p hasLevelCount is true).
   */
  void LevelChanged(QString info, bool hasLevelCount, unsigned long currentLevel);

  /**
   * \brief Emitted when the algorithm status changes (e.g., initializing, starting, stopping).
   * \param[in] info Status description string.
   */
  void AlgorithmStatusChanged(QString info);

  /**
   * \brief Emitted for general algorithm information messages.
   * \param[in] info Information message string.
   */
  void AlgorithmInfo(QString info);

public:
  /** \brief The target (fixed) data for the registration. */
  mitk::BaseData::ConstPointer m_spTargetData;

  /** \brief The moving data for the registration. */
  mitk::BaseData::ConstPointer m_spMovingData;

  /** \brief Optional mask image for the target data. */
  mitk::Image::ConstPointer m_spTargetMask;

  /** \brief Optional mask image for the moving data. */
  mitk::Image::ConstPointer m_spMovingMask;

  /**
   * \brief Not used: the job never maps the moving entity.
   * \deprecated Will be removed; the view that runs the job maps the result itself.
   */
  bool m_MapEntity;

  /** \brief If true, the registration result is stored. */
  bool m_StoreReg;

  /**
   * \brief Not used: the job never sets it; errors are reported by the Error() signal.
   * \deprecated Will be removed.
   */
  bool m_ErrorOccured;

  /** \brief Human-readable name for the registration job. */
  std::string m_JobName;

  /**
   * \brief Returns the registration algorithm used by this job.
   * \return Const pointer to the loaded MatchPoint registration algorithm.
   */
  const ::map::algorithm::RegistrationAlgorithmBase *GetLoadedAlgorithm() const;

protected:
  typedef ::map::algorithm::facet::IterativeAlgorithmInterface IIterativeAlgorithm;
  typedef ::map::algorithm::facet::MultiResRegistrationAlgorithmInterface IMultiResAlgorithm;

  // Result registration.
  ::map::core::RegistrationBase::Pointer m_spResultRegistration;
  mitk::DataNode::Pointer m_spRegNode;
  // mapped image. May be null if m_MapEntity is false.
  mitk::DataNode::Pointer m_spMappedImageNode;

  ::itk::MemberCommand<QmitkRegistrationJob>::Pointer m_spCommand;
  unsigned long m_ObserverID;
  ::map::algorithm::RegistrationAlgorithmBase::Pointer m_spLoadedAlgorithm;

  std::unique_ptr<mitk::ProgressTask> m_Task;
  mitk::ProgressTaskId m_TaskId;
  std::atomic<bool> m_CanceledBeforeResult;
  bool m_StopRequested;
  unsigned long m_IterationsPerLevel;

  mutable std::mutex m_ReportMutex;
  RunProgress m_RunProgress;
  std::string m_StopCondition;

  void UpdateTask();

  // Helper functions
  const mitk::Image *GetTargetDataAsImage() const;
  const mitk::Image *GetMovingDataAsImage() const;

  void OnMapAlgorithmEvent(::itk::Object *, const itk::EventObject &event);
};

#endif
