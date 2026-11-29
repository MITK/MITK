/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackSession.h>

#include "mitkLongiTrackErrorMessage.h"

#include <mitkLongiTrackScanCache.h>

#include <mitkCoreServices.h>
#include <mitkIProgressService.h>
#include <mitkLog.h>

#include <algorithm>
#include <set>
#include <sstream>

namespace
{
  mitk::LongiTrack::ScanCache::Timepoint MakeTimepoint(const mitk::LongiTrack::Case& aCase, std::size_t timepoint)
  {
    auto* const node = aCase.GetImageNode(timepoint);
    auto* const image = aCase.GetImage(timepoint);

    // Rendering brings the time geometry up to date when it gets to it,
    // which raises the MTime without any change to the image. Doing it now
    // keeps that from making a scan file look outdated later.
    image->GetUpdatedTimeGeometry();

    return { node, image, image->GetMTime(), aCase.GetShortTimepointLabel(timepoint) };
  }

  /** The model the backend reports with the masks, not the configured location: an empty location names no model,
   *  and a backend's default model may change. */
  mitk::LongiTrack::MaskProvenance MakeProvenance(const mitk::LongiTrack::TrackResult& result, bool testTimeAugmentation)
  {
    mitk::LongiTrack::MaskProvenance provenance{ result.ModelLocation, {}, {}, testTimeAugmentation };
    if (result.Model.has_value())
    {
      provenance.ModelName = result.Model->Name;
      provenance.ModelFolder = result.Model->Folder;
    }

    return provenance;
  }

  std::vector<mitk::LongiTrack::ScanCache::Timepoint> GetWriteAheadTimepoints(const mitk::LongiTrack::Case& aCase, std::size_t activePair)
  {
    std::vector<mitk::LongiTrack::ScanCache::Timepoint> timepoints;

    for (const auto timepoint : mitk::LongiTrack::GetWriteAheadOrder(aCase.GetNumberOfTimepoints(), activePair))
      timepoints.push_back(MakeTimepoint(aCase, timepoint));

    return timepoints;
  }
}

mitk::LongiTrack::Session::Session(std::unique_ptr<Case> aCase, QObject* parent)
  : QObject(parent),
    m_Case(std::move(aCase)),
    m_ScanCache(std::make_shared<ScanCache>()),
    m_Worker(new QObject)
{
  if (nullptr == m_Case)
    mitkThrowException(Exception) << "A session needs a case.";

  connect(m_Case.get(), &Case::TimepointsChanged, this, [this]() { this->ScheduleWritingAhead(false); });

  // A cancel from the task's card goes the way of the view's.
  m_CancelPoll.setInterval(100);
  connect(&m_CancelPoll, &QTimer::timeout, this, [this]()
    {
      if (m_Task.has_value() && m_Task->IsCancelRequested() && !m_CancelRequested)
        this->Cancel();
    });

  m_Worker->moveToThread(&m_Thread);
  connect(&m_Thread, &QThread::finished, m_Worker, &QObject::deleteLater);
  m_Thread.start();

  // Scan folders that ended sessions left behind go before this session
  // writes any.
  this->Post([cache = m_ScanCache]() { cache->SweepAbandonedFolders(); });

  m_Case->GetDataStorage()->RemoveNodeEvent.AddListener(
    MessageDelegate1<Session, const DataNode*>(this, &Session::OnNodeRemoved));

  connect(m_Case.get(), &Case::Invalidated, this, &Session::CloseOrDiscard);
}

mitk::LongiTrack::Session::~Session()
{
  m_CancelRequested = true;

  // Between calls the backend may still run a release, which the join would
  // otherwise wait out. A call runs only while the application shuts down:
  // every action that closes the case is disabled meanwhile.
  if (nullptr != m_Backend)
  {
    if (m_Busy)
      m_Backend->Abort();
    else
      m_Backend->Cancel();
  }

  // A call would otherwise write every file it still needs before the join
  // returns, and a queued write ahead would start another file.
  m_ScanCache->Stop();

  m_Thread.quit();
  m_Thread.wait();

  m_Case->GetDataStorage()->RemoveNodeEvent.RemoveListener(
    MessageDelegate1<Session, const DataNode*>(this, &Session::OnNodeRemoved));
}

mitk::LongiTrack::Case* mitk::LongiTrack::Session::GetCase() const
{
  return m_Case.get();
}

void mitk::LongiTrack::Session::SetBackend(std::shared_ptr<Backend> backend)
{
  this->EnsureUsable();

  if (m_Busy)
    mitkThrowException(CaseBusyException) << "The backend cannot change while a call runs.";

  m_Backend = backend;
  this->Post([cache = m_ScanCache]() { cache->ForgetPrepared(); });

  if (nullptr != m_Backend)
    this->ScheduleWritingAhead(true);
}

bool mitk::LongiTrack::Session::HasBackend() const
{
  return nullptr != m_Backend;
}

void mitk::LongiTrack::Session::SetQuality(Quality quality)
{
  m_Quality = quality;
}

mitk::LongiTrack::Quality mitk::LongiTrack::Session::GetQuality() const
{
  return m_Quality;
}

bool mitk::LongiTrack::Session::IsBusy() const
{
  return m_Busy;
}

bool mitk::LongiTrack::Session::IsClosed() const
{
  return m_Closed;
}

std::size_t mitk::LongiTrack::Session::GetActivePair() const
{
  return m_ActivePair;
}

void mitk::LongiTrack::Session::SetActivePair(std::size_t pair)
{
  this->EnsureUsable();

  if (m_Busy)
    mitkThrowException(CaseBusyException) << "The pair cannot change while a backend call runs.";

  if (pair >= m_Case->GetNumberOfPairs())
    mitkThrowException(Exception) << "The case has no pair " << pair << ".";

  m_ActivePair = pair;
  this->ScheduleWritingAhead(false);

  if (nullptr == m_Backend)
    return;

  const std::set<const DataNode*> pairScans = { m_Case->GetImageNode(pair), m_Case->GetImageNode(pair + 1) };

  // Releasing what leaves the pair is normal backend use, and it keeps a
  // single user well below the backend's scan cache limit. Not a call: it
  // touches no case data, and behind a file being written ahead a call
  // would keep the case busy until that file is done.
  this->Post([backend = m_Backend, cache = m_ScanCache, pairScans]() { cache->ReleaseExcept(*backend, pairScans); });
}

void mitk::LongiTrack::Session::Propagate()
{
  this->EnsureUsable();
  this->EnsureBackend();

  const auto inputs = m_Case->GetPropagationInputs(m_ActivePair);
  if (!inputs.empty())
    this->StartPropagation(inputs, true);
}

void mitk::LongiTrack::Session::Repropagate(const LesionUID& lesion)
{
  this->EnsureUsable();
  this->EnsureBackend();
  this->StartPropagation({ m_Case->GetRepropagationInput(lesion, m_ActivePair) }, false);
}

void mitk::LongiTrack::Session::StartPropagation(const std::vector<PropagationInput>& inputs, bool announce)
{
  const auto pair = m_ActivePair;
  const auto baselineTimepoint = MakeTimepoint(*m_Case, pair);
  const auto followupTimepoint = MakeTimepoint(*m_Case, pair + 1);
  const auto refinementSteps = GetRefinementSteps(m_Quality);

  this->Start(announce ? "Propagating lesions" : "Propagating a lesion",
    [this, backend = m_Backend, cache = m_ScanCache, progress = this->MakeProgressCallback(), pair, inputs,
                baselineTimepoint, followupTimepoint, refinementSteps, announce]() -> Finisher
    {
      const auto baseline = cache->Get(baselineTimepoint, progress);
      this->ThrowIfCancelled();
      const auto followup = cache->Get(followupTimepoint, progress);
      this->ThrowIfCancelled();
      cache->Prepare(*backend, { { baselineTimepoint.Node, baseline.get() }, { followupTimepoint.Node, followup.get() } }, progress);

      std::vector<ScanIndex> points;
      for (const auto& input : inputs)
        points.push_back(baseline->WorldToIndex(input.BaselinePoint));

      this->ThrowIfCancelled();
      const auto proposals = backend->Propagate(baseline->GetPath(), followup->GetPath(), points, followup->GetShape(),
        refinementSteps, progress);

      if (proposals.size() != inputs.size())
        mitkThrowException(BackendRequestException) << "The backend returned " << proposals.size() << " proposals for " << inputs.size() << " points.";

      std::vector<PropagationOutcome> outcomes;
      std::ostringstream errors;

      for (std::size_t i = 0; i < inputs.size(); ++i)
      {
        const auto& proposal = proposals[i];
        const bool usable = proposal.FollowupIndex.has_value() && proposal.Error.empty();
        outcomes.push_back({ inputs[i].Lesion, usable ? std::optional<Point3D>(followup->IndexToWorld(*proposal.FollowupIndex)) : std::nullopt,
          usable && proposal.OutOfBounds });

        if (!proposal.Error.empty())
          errors << "\n" << proposal.Error;
      }

      return [this, pair, outcomes, announce, errors = errors.str()]()
        {
          m_Case->ApplyPropagation(pair, outcomes);

          if (announce)
          {
            emit Propagated();
          }
          else
          {
            for (const auto& outcome : outcomes)
              emit Repropagated(QString::fromStdString(outcome.Lesion));
          }

          if (!errors.empty())
            emit Failed(QString::fromStdString("The backend could not propagate every lesion:" + errors));
        };
    });
}

void mitk::LongiTrack::Session::Segment(const std::vector<SegmentationRequest>& requests)
{
  this->EnsureUsable();
  this->EnsureBackend();

  if (requests.empty())
    return;

  struct Scans
  {
    ScanCache::Timepoint Baseline;
    ScanCache::Timepoint Followup;
  };

  std::vector<Scans> scans;
  for (const auto& request : requests)
    scans.push_back({ MakeTimepoint(*m_Case, request.Pair), MakeTimepoint(*m_Case, request.Pair + 1) });

  const bool testTimeAugmentation = UsesTestTimeAugmentation(m_Quality);

  this->Start("Segmenting lesions",
    [this, backend = m_Backend, cache = m_ScanCache, progress = this->MakeProgressCallback(), requests, scans,
                testTimeAugmentation]() -> Finisher
    {
      struct Computed
      {
        SegmentationRequest Request;
        TrackResult Result;
        std::shared_ptr<const ScanFile> Baseline;
        std::shared_ptr<const ScanFile> Followup;
      };

      std::vector<Computed> computed;
      std::vector<std::pair<LesionUID, std::string>> rejected;
      std::string failure;

      // The masks computed so far stay valid however the loop ends.
      try
      {
        for (std::size_t i = 0; i < requests.size(); ++i)
        {
          const auto& request = requests[i];
          this->ThrowIfCancelled();
          const auto baseline = cache->Get(scans[i].Baseline, progress);
          this->ThrowIfCancelled();

          std::shared_ptr<const ScanFile> followup;
          if (request.FollowupPoint.has_value())
          {
            followup = cache->Get(scans[i].Followup, progress);
            this->ThrowIfCancelled();
            cache->Prepare(*backend, { { scans[i].Baseline.Node, baseline.get() }, { scans[i].Followup.Node, followup.get() } }, progress);
          }
          else
          {
            cache->Prepare(*backend, { { scans[i].Baseline.Node, baseline.get() } }, progress);
          }

          this->ThrowIfCancelled();

          // The backend's engine segments a single timepoint by pairing the
          // scan with itself (TrackingEngine.segment_baseline); its protocol
          // reaches that computation only through track.
          const auto& second = nullptr != followup ? *followup : *baseline;
          const auto secondPoint = request.FollowupPoint.value_or(request.BaselinePoint);

          try
          {
            auto result = backend->Track(baseline->GetPath(), baseline->GetShape(), baseline->WorldToIndex(request.BaselinePoint),
              second.GetPath(), second.GetShape(), second.WorldToIndex(secondPoint), nullptr != followup && request.SegmentBaseline,
              !testTimeAugmentation, progress);

            computed.push_back({ request, std::move(result), baseline, followup });
          }
          catch (const BackendRequestException& e)
          {
            // A rejection concerns this lesion alone, as a point Propagate cannot place.
            rejected.emplace_back(request.Lesion, e.GetDescription());
          }
        }
      }
      catch (const CancelledException&)
      {
      }
      catch (const std::exception& e)
      {
        // Any other failure is the connection's or the client's; going on would repeat it.
        failure = ToMessage(e);
      }

      return [this, computed = std::move(computed), rejected = std::move(rejected), failure, testTimeAugmentation]()
        {
          std::ostringstream errors;

          // One Segment is one undo step, however many masks it transfers.
          Case::UndoStep step(m_Case.get(), "LongiTrack: Segment");

          for (const auto& item : computed)
          {
            std::optional<TimepointMask> followup;
            std::optional<TimepointMask> baseline;

            if (item.Request.FollowupPoint.has_value())
            {
              followup = TimepointMask{ item.Result.Followup.Mask, item.Result.Followup.Bounds, item.Followup.get() };
              if (item.Result.Baseline.has_value())
                baseline = TimepointMask{ item.Result.Baseline->Mask, item.Result.Baseline->Bounds, item.Baseline.get() };
            }
            else
            {
              // Paired with itself, the scan's own mask comes back as the follow-up's.
              baseline = TimepointMask{ item.Result.Followup.Mask, item.Result.Followup.Bounds, item.Baseline.get() };
            }

            try
            {
              const auto provenance = MakeProvenance(item.Result, testTimeAugmentation);
              for (const auto timepoint : m_Case->ApplySegmentation(item.Request, followup, baseline, provenance))
              {
                errors << "\nL" << m_Case->GetLesionNumber(item.Request.Lesion) << " on " << m_Case->GetTimepointLabel(timepoint)
                  << ": the mask was edited during the call and was kept. Segment again to overwrite it.";
              }
            }
            catch (const std::exception& e)
            {
              // Nothing may stop the other masks, the undo step and the signals.
              errors << "\n" << ToMessage(e);
            }
          }

          step.Commit();

          for (const auto& [lesion, message] : rejected)
          {
            // The lesion may have been removed from outside meanwhile.
            const auto lesions = m_Case->GetLesions();
            if (std::find(lesions.begin(), lesions.end(), lesion) != lesions.end())
              errors << "\nL" << m_Case->GetLesionNumber(lesion) << ": " << message;
            else
              errors << "\n" << message;
          }

          emit Segmented();

          if (!failure.empty())
            emit Failed(QString::fromStdString("Segmentation stopped: " + failure + errors.str()));
          else if (!errors.str().empty())
            emit Failed(QString::fromStdString("Not every lesion could be segmented:" + errors.str()));
        };
    });
}

void mitk::LongiTrack::Session::Cancel()
{
  if (!m_Busy)
    return;

  m_CancelRequested = true;

  if (nullptr != m_Backend)
    m_Backend->Cancel();

  // The card shows the cancel, too, whichever side it came from.
  if (m_Task.has_value())
  {
    if (auto* service = CoreServices::GetProgressService(); nullptr != service)
    {
      service->RequestCancel(m_Task->GetId());
      CoreServices::Unget(service);
    }
  }
}

void mitk::LongiTrack::Session::EnsureUsable() const
{
  if (m_Closed)
    mitkThrowException(Exception) << "The session is closed.";
}

void mitk::LongiTrack::Session::EnsureBackend() const
{
  if (nullptr == m_Backend)
    mitkThrowException(Exception) << "No LongiTrack backend is connected.";
}

void mitk::LongiTrack::Session::Start(const std::string& name, Job job)
{
  if (m_Busy)
    mitkThrowException(CaseBusyException) << "A backend call is already running.";

  m_Busy = true;
  m_Case->SetBusy(true);
  m_CancelRequested = false;
  m_Task.emplace("LongiTrack: " + name, ProgressTask::Indeterminate, true);
  m_CancelPoll.start();
  emit BusyChanged(true);

  QMetaObject::invokeMethod(m_Worker, [this, job]()
    {
      Finisher finisher;
      std::exception_ptr error;

      try
      {
        // Cancelled while it waited behind a file being written ahead.
        this->ThrowIfCancelled();
        finisher = job();
      }
      catch (...)
      {
        error = std::current_exception();
      }

      // The destructor waits for this thread, so the session is still alive here.
      QMetaObject::invokeMethod(this, [this, finisher = std::move(finisher), error]() { this->Finish(finisher, error); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void mitk::LongiTrack::Session::Post(std::function<void()> job)
{
  QMetaObject::invokeMethod(m_Worker, [job = std::move(job)]()
    {
      // An exception leaving a queued job would end the process.
      try
      {
        job();
      }
      catch (const CancelledException&)
      {
      }
      catch (const std::exception& e)
      {
        MITK_WARN << "A background job of the LongiTrack session failed: " << ToMessage(e);
      }
      catch (...)
      {
        MITK_WARN << "A background job of the LongiTrack session failed.";
      }
    }, Qt::QueuedConnection);
}

void mitk::LongiTrack::Session::ScheduleWritingAhead(bool start)
{
  this->Post([this, order = GetWriteAheadTimepoints(*m_Case, m_ActivePair), start]()
    {
      m_ScanCache->UpdateWritingAhead(order);

      if (start)
        m_ScanCache->StartWritingAhead();

      this->ContinueWritingAhead();
    });
}

void mitk::LongiTrack::Session::ContinueWritingAhead()
{
  if (m_WriteAheadQueued)
    return;

  m_WriteAheadQueued = true;

  // One file per job, and the next job is queued only once the file is
  // written: a call queued meanwhile waits for one file at most.
  this->Post([this]()
    {
      m_WriteAheadQueued = false;

      if (m_ScanCache->WriteNextAhead())
        this->ContinueWritingAhead();
    });
}

void mitk::LongiTrack::Session::ThrowIfCancelled() const
{
  if (m_CancelRequested)
    mitkThrowException(CancelledException) << "Cancelled.";
}

void mitk::LongiTrack::Session::Finish(const Finisher& finisher, std::exception_ptr error)
{
  m_Busy = false;
  m_Case->SetBusy(false);

  if (!m_DiscardReason.isEmpty())
  {
    this->Close(m_DiscardReason);
  }
  else if (nullptr != error)
  {
    try
    {
      std::rethrow_exception(error);
    }
    catch (const CancelledException&)
    {
    }
    catch (const std::exception& e)
    {
      emit Failed(QString::fromStdString(ToMessage(e)));
    }
  }
  else if (finisher)
  {
    try
    {
      finisher();
    }
    catch (const std::exception& e)
    {
      emit Failed(QString::fromStdString(ToMessage(e)));
    }
  }

  // The card and the busy state end together, unless a handler of the
  // finisher's signals has started the next call, which they belong to now.
  if (!m_Busy)
  {
    m_CancelPoll.stop();
    m_Task.reset();
    emit BusyChanged(false);
  }
}

void mitk::LongiTrack::Session::Close(const QString& reason)
{
  // The storage listener stays until destruction: removing it here could
  // delete the delegate that is calling this.
  m_Closed = true;
  m_ScanCache->Stop();
  emit Closed(reason);
}

void mitk::LongiTrack::Session::OnNodeRemoved(const DataNode* node)
{
  if (m_Closed)
    return;

  const auto nodes = m_Case->GetNodes();
  if (std::find(nodes.begin(), nodes.end(), node) == nodes.end())
    return;

  this->CloseOrDiscard(QString("The case was closed because \"%1\" was removed from the data storage.")
    .arg(QString::fromStdString(node->GetName())));
}

void mitk::LongiTrack::Session::CloseOrDiscard(const QString& reason)
{
  if (m_Closed)
    return;

  if (m_Busy)
  {
    // Nothing of the call's result will be applied, so it need not finish.
    m_DiscardReason = reason;
    this->Cancel();
    m_ScanCache->Stop();
  }
  else
  {
    this->Close(reason);
  }
}

mitk::LongiTrack::ProgressCallback mitk::LongiTrack::Session::MakeProgressCallback()
{
  return [this](const std::string& message)
    {
      QMetaObject::invokeMethod(this, [this, message]()
        {
          if (m_Task.has_value())
            m_Task->SetName("LongiTrack: " + message);

          emit Progress(QString::fromStdString(message));
        }, Qt::QueuedConnection);
    };
}
