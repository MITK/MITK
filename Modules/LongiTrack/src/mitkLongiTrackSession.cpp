/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackSession.h>

#include <mitkIOUtil.h>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace
{
  QString ToMessage(const std::exception& e)
  {
    if (const auto* mitkException = dynamic_cast<const mitk::Exception*>(&e))
      return QString::fromStdString(mitkException->GetDescription());

    return QString::fromStdString(e.what());
  }
}

/** Scan files and what the backend holds. Only the session thread touches it while the session lives. */
struct mitk::LongiTrack::Session::ScanCache
{
  fs::path Directory;
  std::map<const DataNode*, std::shared_ptr<const ScanFile>> Files;
  std::set<const DataNode*> Prepared;

  ~ScanCache()
  {
    Files.clear();

    std::error_code error;
    if (!Directory.empty())
      fs::remove_all(Directory, error);
  }

  std::shared_ptr<const ScanFile> Get(const DataNode* node, const Image* image)
  {
    const auto iter = Files.find(node);
    if (Files.end() != iter)
      return iter->second;

    if (Directory.empty())
      Directory = IOUtil::CreateTemporaryDirectory("mitk-LongiTrack-XXXXXX");

    auto file = std::make_shared<const ScanFile>(image, Directory);
    Files.emplace(node, file);
    return file;
  }

  /** The backend needs both scans of a pair before its first call on them. */
  void Prepare(Backend& backend, const std::vector<std::pair<const DataNode*, const ScanFile*>>& scans, const ProgressCallback& progress)
  {
    const bool allPrepared = std::all_of(scans.begin(), scans.end(), [this](const auto& scan) { return Prepared.count(scan.first) > 0; });
    if (allPrepared)
      return;

    std::vector<fs::path> paths;
    for (const auto& [node, file] : scans)
      paths.push_back(file->GetPath());

    backend.PrepareScans(paths, progress);

    for (const auto& [node, file] : scans)
      Prepared.insert(node);
  }
};

mitk::LongiTrack::Session::Session(std::unique_ptr<Case> aCase, QObject* parent)
  : QObject(parent),
    m_Case(std::move(aCase)),
    m_ScanCache(std::make_shared<ScanCache>()),
    m_Worker(new QObject)
{
  if (nullptr == m_Case)
    mitkThrowException(Exception) << "A session needs a case.";

  m_Worker->moveToThread(&m_Thread);
  connect(&m_Thread, &QThread::finished, m_Worker, &QObject::deleteLater);
  m_Thread.start();

  m_Case->GetDataStorage()->RemoveNodeEvent.AddListener(
    MessageDelegate1<Session, const DataNode*>(this, &Session::OnNodeRemoved));

  connect(m_Case.get(), &Case::Invalidated, this, &Session::CloseOrDiscard);
}

mitk::LongiTrack::Session::~Session()
{
  if (m_Busy && nullptr != m_Backend)
    m_Backend->Cancel();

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

  // A different backend holds none of the scans the previous one prepared.
  m_ScanCache->Prepared.clear();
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

void mitk::LongiTrack::Session::SetModelLocation(const std::string& modelLocation)
{
  m_ModelLocation = modelLocation;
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

  if (nullptr == m_Backend)
    return;

  const std::set<const DataNode*> pairScans = { m_Case->GetImageNode(pair), m_Case->GetImageNode(pair + 1) };

  // Releasing what leaves the pair is normal backend use, and it keeps a
  // single user well below the backend's scan cache limit.
  this->Start([backend = m_Backend, cache = m_ScanCache, pairScans]() -> Finisher
    {
      for (auto iter = cache->Prepared.begin(); iter != cache->Prepared.end();)
      {
        if (pairScans.count(*iter) > 0)
        {
          ++iter;
          continue;
        }

        backend->ReleaseScan(cache->Files.at(*iter)->GetPath());
        iter = cache->Prepared.erase(iter);
      }

      return {};
    });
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
  const DataNode* baselineNode = m_Case->GetImageNode(pair);
  const DataNode* followupNode = m_Case->GetImageNode(pair + 1);
  Image::ConstPointer baselineImage = m_Case->GetImage(pair);
  Image::ConstPointer followupImage = m_Case->GetImage(pair + 1);
  const auto refinementSteps = GetRefinementSteps(m_Quality);

  this->Start([this, backend = m_Backend, cache = m_ScanCache, progress = this->MakeProgressCallback(), pair, inputs,
                baselineNode, followupNode, baselineImage, followupImage, refinementSteps, announce]() -> Finisher
    {
      const auto baseline = cache->Get(baselineNode, baselineImage);
      const auto followup = cache->Get(followupNode, followupImage);
      cache->Prepare(*backend, { { baselineNode, baseline.get() }, { followupNode, followup.get() } }, progress);

      std::vector<ScanIndex> points;
      for (const auto& input : inputs)
        points.push_back(baseline->WorldToIndex(input.BaselinePoint));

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
            emit Propagated();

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
    const DataNode* BaselineNode;
    const DataNode* FollowupNode;
    Image::ConstPointer BaselineImage;
    Image::ConstPointer FollowupImage;
  };

  std::vector<Scans> scans;
  for (const auto& request : requests)
  {
    const DataNode* baselineNode = m_Case->GetImageNode(request.Pair);
    const DataNode* followupNode = m_Case->GetImageNode(request.Pair + 1);
    scans.push_back({ baselineNode, followupNode, m_Case->GetImage(request.Pair), m_Case->GetImage(request.Pair + 1) });
  }

  const bool testTimeAugmentation = UsesTestTimeAugmentation(m_Quality);
  const auto provenance = MakeMaskProvenance(m_ModelLocation, testTimeAugmentation);

  this->Start([this, backend = m_Backend, cache = m_ScanCache, progress = this->MakeProgressCallback(), requests, scans,
                testTimeAugmentation, provenance]() -> Finisher
    {
      struct Computed
      {
        SegmentationRequest Request;
        TrackResult Result;
        std::shared_ptr<const ScanFile> Baseline;
        std::shared_ptr<const ScanFile> Followup;
      };

      std::vector<Computed> computed;

      try
      {
        for (std::size_t i = 0; i < requests.size(); ++i)
        {
          const auto& request = requests[i];
          const auto baseline = cache->Get(scans[i].BaselineNode, scans[i].BaselineImage);

          if (!request.FollowupPoint.has_value())
          {
            cache->Prepare(*backend, { { scans[i].BaselineNode, baseline.get() } }, progress);

            // The backend's engine segments a single timepoint by pairing the
            // scan with itself (TrackingEngine.segment_baseline); its protocol
            // reaches that computation only through track.
            const auto point = baseline->WorldToIndex(request.BaselinePoint);
            auto result = backend->Track(baseline->GetPath(), point, baseline->GetPath(), point, false, !testTimeAugmentation, progress);

            computed.push_back({ request, std::move(result), baseline, nullptr });
            continue;
          }

          const auto followup = cache->Get(scans[i].FollowupNode, scans[i].FollowupImage);
          cache->Prepare(*backend, { { scans[i].BaselineNode, baseline.get() }, { scans[i].FollowupNode, followup.get() } }, progress);

          auto result = backend->Track(baseline->GetPath(), baseline->WorldToIndex(request.BaselinePoint), followup->GetPath(),
            followup->WorldToIndex(*request.FollowupPoint), request.SegmentBaseline, !testTimeAugmentation, progress);

          computed.push_back({ request, std::move(result), baseline, followup });
        }
      }
      catch (const CancelledException&)
      {
        // The masks computed so far are still valid.
      }

      return [this, computed, provenance]()
        {
          std::ostringstream errors;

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
              for (const auto timepoint : m_Case->ApplySegmentation(item.Request, followup, baseline, provenance))
              {
                errors << "\nL" << m_Case->GetLesionNumber(item.Request.Lesion) << " on " << m_Case->GetTimepointLabel(timepoint)
                  << ": the mask was edited during the call and was kept. Segment again to overwrite it.";
              }
            }
            catch (const Exception& e)
            {
              errors << "\n" << e.GetDescription();
            }
          }

          emit Segmented();

          if (!errors.str().empty())
            emit Failed(QString::fromStdString("Not every mask could be transferred:" + errors.str()));
        };
    });
}

void mitk::LongiTrack::Session::Cancel()
{
  if (m_Busy && nullptr != m_Backend)
    m_Backend->Cancel();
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

void mitk::LongiTrack::Session::Start(Job job)
{
  if (m_Busy)
    mitkThrowException(CaseBusyException) << "A backend call is already running.";

  m_Busy = true;
  m_Case->SetBusy(true);
  emit BusyChanged(true);

  QMetaObject::invokeMethod(m_Worker, [this, job]()
    {
      Finisher finisher;
      std::exception_ptr error;

      try
      {
        finisher = job();
      }
      catch (...)
      {
        error = std::current_exception();
      }

      // The destructor waits for this thread, so the session is still alive here.
      QMetaObject::invokeMethod(this, [this, finisher, error]() { this->Finish(finisher, error); }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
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
      emit Failed(ToMessage(e));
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
      emit Failed(ToMessage(e));
    }
  }

  emit BusyChanged(false);
}

void mitk::LongiTrack::Session::Close(const QString& reason)
{
  // The storage listener stays until destruction: removing it here could
  // delete the delegate that is calling this.
  m_Closed = true;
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
    m_DiscardReason = reason;
  else
    this->Close(reason);
}

mitk::LongiTrack::ProgressCallback mitk::LongiTrack::Session::MakeProgressCallback()
{
  return [this](const std::string& message)
    {
      QMetaObject::invokeMethod(this, [this, message]() { emit Progress(QString::fromStdString(message)); }, Qt::QueuedConnection);
    };
}
