/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkVoxTellTool.h>

#include <mitkCoreServices.h>
#include <mitkIPreferences.h>
#include <mitkIPreferencesService.h>
#include <mitkLabelGroupPlacer.h>
#include <mitkLabelSetImageHelper.h>
#include <mitkProgressTask.h>
#include <mitkPythonHelper.h>
#include <mitkPythonWorker.h>
#include <mitkRenderingManager.h>
#include <mitkSharedBuffer.h>
#include <mitkToolManager.h>

#include "mitkPythonWorkerModules.h"
#include "mitkStopHook.h"

#include <usGetModuleContext.h>
#include <usModule.h>
#include <usModuleContext.h>
#include <usModuleResource.h>

#include <atomic>
#include <chrono>
#include <map>
#include <optional>
#include <set>

namespace mitk
{
  MITK_TOOL_MACRO(MITKPYTHONSEGMENTATION_EXPORT, VoxTellTool, "VoxTell")
}

namespace
{
  // VoxTell does not state how much memory the device needs. This is a
  // conservative guess to be replaced by a measured value. A device that falls
  // short is replaced by the CPU, unless the GPU backend is enforced.
  constexpr int MIN_GPU_MEMORY_MB = 6000;

  // A run checks for a cancellation after every patch of its sliding window,
  // which takes a fraction of this even on the CPU. A run that takes longer
  // to stop hangs, e.g. in the GPU driver, and its worker is ended.
  constexpr auto STOP_GRACE_PERIOD = std::chrono::seconds(10);

  // The overlap tolerance of the LabelGroupPlacer for the results of VoxTell.
  // Measured on a chest CT with 20 prompts: the border of two neighbors took at
  // most 0.96% of the smaller one, while structures that contain one another or
  // genuinely overlap shared 4.9% to 100%.
  constexpr double OVERLAP_TOLERANCE = 0.02;

  mitk::IPreferences* GetPreferences()
  {
    auto* preferencesService = mitk::CoreServices::GetPreferencesService();
    return preferencesService->GetSystemPreferences()->Node("org.mitk.views.segmentation");
  }

  // mitk::Exception::GetDescription() may return nullptr; treat that as an empty
  // message.
  std::string Description(const mitk::Exception& e)
  {
    const char* description = e.GetDescription();
    return description != nullptr ? description : "";
  }

  // What the user can make sense of: the Python exception without its frames,
  // or that the worker is gone.
  std::string DescribeFailure(const mitk::Exception& e)
  {
    if (dynamic_cast<const mitk::PythonWorkerExitedException*>(&e) != nullptr)
      return "VoxTell stopped unexpectedly.";

    return Description(e);
  }

  // Calls the worker for a result the caller has to tell the user about. The
  // failure is logged in full and thrown with just the error.
  nlohmann::json CallWithReadableError(mitk::PythonWorker& worker, const std::string& method, const nlohmann::json& params = nullptr)
  {
    try
    {
      return worker.Call(method, params);
    }
    catch (const mitk::PythonWorkerError& e)
    {
      MITK_ERROR << "VoxTell: " << e.GetTraceback();
      mitkThrow() << "VoxTell: " << DescribeFailure(e);
    }
    catch (const mitk::PythonWorkerExitedException& e)
    {
      MITK_ERROR << "VoxTell: " << Description(e);
      mitkThrow() << DescribeFailure(e);
    }
    catch (const mitk::Exception& e)
    {
      MITK_ERROR << "VoxTell: " << Description(e);
      mitkThrow() << "VoxTell: " << DescribeFailure(e);
    }
  }

  // Calls a function of the hub files module, which returns (repo_id, patterns) pairs.
  std::vector<mitk::VoxTell::RepoFiles> QueryRepoFiles(mitk::PythonWorker& worker, const std::string& function, const mitk::PythonWorker::ProgressHook& progress = {})
  {
    std::vector<mitk::VoxTell::RepoFiles> files;

    for (const auto& pair : worker.Call("voxtell_hub_files." + function, {}, {}, progress))
    {
      mitk::VoxTell::RepoFiles repoFiles;
      repoFiles.RepoId = pair.at(0).get<std::string>();
      repoFiles.Patterns = pair.at(1).get<std::vector<std::string>>();

      if (!repoFiles.RepoId.empty())
        files.push_back(std::move(repoFiles));
    }

    return files;
  }

  // The masks of a run are as large as the image and are not kept by the
  // worker once the run is over.
  class ScopedRun
  {
  public:
    explicit ScopedRun(mitk::PythonWorker& worker)
      : m_Worker(worker)
    {
    }

    ~ScopedRun()
    {
      try
      {
        if (m_Worker.IsRunning())
          m_Worker.Call("voxtell_worker.release_run");
      }
      catch (...)
      {
        // The run has ended already. Not being able to clean up is not worth
        // an exception from a destructor.
      }
    }

    ScopedRun(const ScopedRun&) = delete;
    ScopedRun& operator=(const ScopedRun&) = delete;

  private:
    mitk::PythonWorker& m_Worker;
  };
}

mitk::VoxTell::ModelSource mitk::VoxTell::ParseModelSource(const std::string& value)
{
  if (value == "huggingface")
    return ModelSource::HuggingFace;

  if (value == "local")
    return ModelSource::Local;

  mitkThrow() << "Unknown model source \"" << value << "\". Expected \"huggingface\" or \"local\".";
}

nlohmann::json mitk::VoxTell::IndexToWorld(const BaseGeometry* geometry)
{
  return GetIndexToWorld(geometry);
}

std::string mitk::VoxTell::ReadHubFilesCode()
{
  return ReadWorkerModule("VoxTell/voxtell_hub_files.py").Source;
}

namespace mitk
{
  class VoxTellTool::Impl
  {
  public:
    /** What the cached masks are the result of. */
    struct Run
    {
      std::vector<std::string> Prompts;
      unsigned long long ImageModifiedTime = 0;
      TimeStepType ReferenceTimeStep = 0;
      std::string Device;

      bool operator==(const Run&) const = default;
    };

    std::unique_ptr<PythonWorker> Worker;
    bool ModelLoaded = false;
    std::optional<Torch::Backend> Backend;
    std::optional<VoxTell::ModelSource> ModelSource;
    std::string Device;
    std::vector<std::string> Prompts;
    bool CreateGroupsAsNeeded = true;
    std::optional<Run> CachedRun;

    /** The result of the cached run, one mask per prompt. */
    std::vector<MaskRuns> CachedMasks;

    /** One label per prompt, in their order, made for the current update. */
    std::vector<Label::Pointer> PreviewLabels;

    /** The groups of the preview that its labels went into in the current update. */
    std::map<MultiLabelSegmentation::LabelValueType, MultiLabelSegmentation::GroupIndexType> LabelGroups;

    /** The labels with a result in any time step of the current update. */
    std::set<MultiLabelSegmentation::LabelValueType> LabelValuesWithResult;

    std::vector<std::string> PromptsWithoutResult;
    std::string LastErrorMessage;
    bool LastUpdateCancelled = false;
    bool RunFailed = false;
    // Read by the work off the GUI thread, which it stops.
    std::atomic<bool> AbortRequested = false;

    // Initialize(), the download included, and EmbedPrompts(), during which the
    // tool may be deactivated. They unload the model once they have stopped.
    bool Initializing = false;
  };
}

mitk::VoxTellTool::VoxTellTool()
  : SegWithPreviewTool(true), // prevents auto-compute across all time steps
    m_Impl(std::make_unique<Impl>())
{
  // The prompts do not depend on the time point, and a run is too costly to be
  // repeated just because the user moved through time.
  this->IsTimePointChangeAwareOff();
  this->ResetsToEmptyPreviewOn();
  this->RequestDeactivationConfirmationOn();

  // Stay active after a segmentation is confirmed, so the user can run more
  // prompts without having to initialize the model again.
  this->KeepActiveAfterAcceptOn();
  this->RequiresExistingLabelsOff();
  this->RequiresVolumetricReferenceOn();
  this->RequiresReferenceGeometryOn();

  // Results that overlap go into groups of their own (see SetCreateGroupsAsNeeded()).
  this->TransfersAllPreviewGroupsOn();
}

mitk::VoxTellTool::~VoxTellTool()
{
  // The work uses the worker.
  m_Impl->AbortRequested = true;
  this->WaitForWorkOffGUIThread();
}

const char* mitk::VoxTellTool::GetName() const
{
  return "VoxTell";
}

std::vector<mitk::Tool::Citation> mitk::VoxTellTool::GetCitations() const
{
  // The CVPR paper has no DOI of its own, so the link leads to its preprint.
  return { { "Rokuss et al., CVPR 2026", "https://doi.org/10.48550/arXiv.2511.11450" } };
}

us::ModuleResource mitk::VoxTellTool::GetIconResource() const
{
  return us::GetModuleContext()->GetModule()->GetResource("VoxTell/VoxTell.svg");
}

void mitk::VoxTellTool::Activated()
{
  m_Impl->Prompts.clear();
  m_Impl->CachedRun.reset();
  m_Impl->LastErrorMessage.clear();
  m_Impl->RunFailed = false;

  Superclass::Activated();

  this->SetLabelTransferScope(LabelTransferScope::AllLabels);
  this->SetLabelTransferMode(LabelTransferMode::AddLabel);
}

void mitk::VoxTellTool::Deactivated()
{
  this->UnloadModel();
  Superclass::Deactivated();
}

bool mitk::VoxTellTool::IsCancelable() const
{
  return true;
}

bool mitk::VoxTellTool::HasResultToConfirm() const
{
  const auto* preview = this->GetPreviewSegmentation();
  return preview != nullptr && !preview->GetAllLabelValues().empty();
}

mitk::Label::AlgorithmType mitk::VoxTellTool::GetAlgorithmType() const
{
  return Label::AlgorithmType::AUTOMATIC;
}

std::string mitk::VoxTellTool::GetVirtualEnvName() const
{
  return VoxTell::VENV_NAME;
}

const std::vector<std::pair<std::string, std::string>>& mitk::VoxTellTool::GetSessionDefiningPreferences()
{
  // Key, default-as-stored. The defaults must match what LoadModel() reads and
  // what the preference page writes, so that seeding leaves the stored value
  // equal to the effective one.
  static const std::vector<std::pair<std::string, std::string>> keys = {
    { "VoxTell/backend", "auto" },
    { "VoxTell/gpuBackend", "cuda:0" },
    { "VoxTell/modelSource", "huggingface" },
    { "VoxTell/localModelPath", "" },
  };

  return keys;
}

mitk::PythonWorker& mitk::VoxTellTool::GetWorker()
{
  if (m_Impl->Worker == nullptr || !m_Impl->Worker->IsRunning())
  {
    m_Impl->Worker.reset();
    m_Impl->ModelLoaded = false;

    const auto python = PythonHelper::GetVirtualEnvExecutablePath(this->GetVirtualEnvName());

    if (python.empty())
      mitkThrow() << "VoxTell is not installed.";

    m_Impl->Worker = std::make_unique<PythonWorker>(python, std::vector<PythonWorker::Module> {
      ReadWorkerModule("torch_device.py"),
      ReadWorkerModule("VoxTell/voxtell_bridge.py"),
      ReadWorkerModule("VoxTell/voxtell_hub_files.py"),
      ReadWorkerModule("VoxTell/voxtell_worker.py")
    }, "VoxTell");
  }

  return *m_Impl->Worker;
}

void mitk::VoxTellTool::Initialize(DownloadCallback download, InitializeCallback done)
{
  // Before anything changes: the running work still uses the worker and
  // reads the abort request, and a start under way has a caller of its own.
  if (this->IsUpdating() || this->IsRunningOffGUIThread() || m_Impl->Initializing)
  {
    done(MakeExceptionPtr("VoxTell is busy."), false);
    return;
  }

  m_Impl->Initializing = true;
  m_Impl->AbortRequested = false;

  auto filesTask = std::make_shared<ProgressTask>("Preparing VoxTell", ProgressTask::Indeterminate, true);

  // Held, as the tool can go while the download runs an event loop.
  this->GetModelFiles(filesTask, [self = Pointer(this), filesTask, download, done](std::exception_ptr error, const std::vector<VoxTell::RepoFiles>& files) {
    const bool cancelled = filesTask->IsCancelRequested();

    // The download shows a progress notification of its own.
    filesTask->Finish();

    if (error != nullptr)
    {
      done(error, cancelled);
      return;
    }

    try
    {
      if (!files.empty())
        download(files);

      if (self->m_Impl->AbortRequested)
        mitkThrow() << "VoxTell: aborted.";
    }
    catch (...)
    {
      self->EndFailedInitialization();
      done(std::current_exception(), false);
      return;
    }

    auto loadTask = std::make_shared<ProgressTask>("Loading VoxTell", ProgressTask::Indeterminate, true);

    self->LoadModel(loadTask, [loadTask, done](std::exception_ptr loadError) {
      const bool loadCancelled = loadTask->IsCancelRequested();
      loadTask->Finish();
      done(loadError, loadCancelled);
    });
  });
}

void mitk::VoxTellTool::GetModelFiles(std::shared_ptr<ProgressTask> task, ModelFilesCallback done)
{
  PythonWorker* worker = nullptr;
  std::vector<std::string> functions;

  try
  {
    worker = &this->GetWorker();

    // VoxTell loads the embeddings of the prompts it knows with a local model as well.
    functions.push_back("voxtell_prompt_list_files");

    if (VoxTell::ParseModelSource(GetPreferences()->Get("VoxTell/modelSource", "huggingface")) == VoxTell::ModelSource::HuggingFace)
      functions.push_back("voxtell_model_files");
  }
  catch (...)
  {
    this->EndFailedInitialization();
    done(std::current_exception(), {});
    return;
  }

  const auto progress = MakeStopHook(this, task.get(), [this]() { return m_Impl->AbortRequested.load(); });
  auto files = std::make_shared<std::vector<VoxTell::RepoFiles>>();

  this->RunOffGUIThread(
    [worker, progress, functions, files]() {
      for (const auto& function : functions)
      {
        try
        {
          const auto functionFiles = QueryRepoFiles(*worker, function, progress);
          files->insert(files->end(), functionFiles.begin(), functionFiles.end());
        }
        catch (const PythonWorkerError& e)
        {
          // VoxTell downloads them itself then, only without telling how far it is.
          // A cancelled call or a worker that is gone has to reach the caller.
          MITK_WARN << "VoxTell: " << function << "() failed: " << DescribeFailure(e);
        }
      }
    },
    [this, task, files, done](std::exception_ptr error) {
      // Unloaded after the files were known: the model is not wanted any more.
      if (error == nullptr && m_Impl->AbortRequested)
        error = MakeExceptionPtr("VoxTell: aborted.");

      if (error != nullptr)
      {
        this->EndFailedInitialization();
        done(error, {});
        return;
      }

      done(nullptr, *files);
    });
}

void mitk::VoxTellTool::EndFailedInitialization()
{
  m_Impl->Worker.reset();
  m_Impl->Initializing = false;

  // Unloaded meanwhile, see UnloadModel().
  if (m_Impl->AbortRequested)
  {
    m_Impl->AbortRequested = false;
    this->DoUnloadModel();
  }
}

void mitk::VoxTellTool::LoadModel(std::shared_ptr<ProgressTask> task, DoneCallback done)
{
  // Work that began during the download, on a model loaded before. It still
  // uses the worker and reads the abort request, so only the start ends.
  if (this->IsUpdating() || this->IsRunningOffGUIThread())
  {
    m_Impl->Initializing = false;
    done(MakeExceptionPtr("VoxTell is busy."));
    return;
  }

  // A fresh process frees whatever the previous model held.
  if (this->IsModelLoaded())
    m_Impl->Worker.reset();

  m_Impl->ModelLoaded = false;
  m_Impl->Backend.reset();
  m_Impl->ModelSource.reset();
  m_Impl->Device.clear();
  m_Impl->CachedRun.reset();

  auto* prefs = GetPreferences();

  // Materialize the session-defining preferences with their effective values so a
  // later no-op preferences "OK" does not register as a value change and unload
  // the model (mitk::Preferences fires its change event only on an actual
  // change, and a default written into a never-stored key counts as one). Safe
  // here: no model is loaded yet, so the GUI's observer is a no-op for these
  // writes.
  for (const auto& [key, defaultValue] : GetSessionDefiningPreferences())
    prefs->Put(key, prefs->Get(key, defaultValue));

  const auto modelSource = VoxTell::ParseModelSource(prefs->Get("VoxTell/modelSource", "huggingface"));
  const bool useLocalModel = modelSource == VoxTell::ModelSource::Local;
  const auto localModelPath = prefs->Get("VoxTell/localModelPath", "");

  if (useLocalModel && localModelPath.empty())
  {
    this->EndFailedInitialization();
    done(MakeExceptionPtr("VoxTell: Local model mode is selected but no model folder is configured. "
                   "Set the path in Preferences -> Segmentation -> VoxTell."));
    return;
  }

  PythonWorker* worker = nullptr;
  auto backend = Torch::BackendPreference::Auto;

  try
  {
    worker = &this->GetWorker();
    backend = Torch::ParseBackendPreference(prefs->Get("VoxTell/backend", "auto"));
  }
  catch (...)
  {
    this->EndFailedInitialization();
    done(std::current_exception());
    return;
  }

  const auto gpuDevice = prefs->Get("VoxTell/gpuBackend", "cuda:0");

  const auto progress = MakeStopHook(this, task.get(), [this]() { return m_Impl->AbortRequested.load(); });
  auto selection = std::make_shared<Torch::DeviceSelection>();

  this->RunOffGUIThread(
    [worker, progress, backend, gpuDevice, useLocalModel, localModelPath, selection]() {
      *selection = Torch::SelectDevice(*worker, backend, gpuDevice, MIN_GPU_MEMORY_MB, progress);

      // Without a model folder VoxTell downloads its default model on first use
      // and takes it from its cache afterwards. The same goes for the embeddings
      // of the prompts it knows. Failures come back as a message for the user
      // instead of a traceback.
      const auto result = worker->Call("voxtell_worker.load_model", {
        { "model_dir", useLocalModel ? nlohmann::json(localModelPath) : nlohmann::json(nullptr) },
        { "device", selection->Device }
      }, {}, progress);

      if (const auto modelError = result.value("error", std::string()); !modelError.empty())
      {
        if (useLocalModel)
          mitkThrow() << "VoxTell: Could not load the model from the configured folder. (" << modelError << ")";

        mitkThrow() << "VoxTell: Could not obtain the model. Check your internet connection, or set a local "
                       "model folder in Preferences -> Segmentation -> VoxTell. ("
                    << modelError << ")";
      }
    },
    [this, task, selection, modelSource, done](std::exception_ptr error) {
      // Unloaded after the model was loaded: it is not wanted any more.
      if (error == nullptr && m_Impl->AbortRequested)
        error = MakeExceptionPtr("VoxTell: aborted.");

      if (error != nullptr)
      {
        this->EndFailedInitialization();
        done(error);
        return;
      }

      m_Impl->ModelLoaded = true;
      m_Impl->Backend = selection->SelectedBackend;
      m_Impl->ModelSource = modelSource;
      m_Impl->Device = selection->Device;
      m_Impl->Initializing = false;

      // Before done, so that a GUI whose own load this is can tell.
      this->ModelLoadedEvent.Send();
      done(nullptr);
    });
}

void mitk::VoxTellTool::UnloadModel()
{
  // The worker cannot be destroyed while work off the GUI thread uses it. The
  // progress hook ends the worker at once, and UpdateCleanUp() or the end of
  // the initialization or of EmbedPrompts() unloads the model then.
  if (this->IsUpdating() || m_Impl->Initializing)
  {
    m_Impl->AbortRequested = true;
    return;
  }

  this->DoUnloadModel();
}

void mitk::VoxTellTool::DoUnloadModel()
{
  // Ending the process frees the memory of the device.
  m_Impl->Worker.reset();
  m_Impl->ModelLoaded = false;

  m_Impl->Backend.reset();
  m_Impl->ModelSource.reset();
  m_Impl->Device.clear();
  m_Impl->CachedRun.reset();
  m_Impl->CachedMasks.clear();
}

bool mitk::VoxTellTool::IsModelLoaded() const
{
  return m_Impl->ModelLoaded && m_Impl->Worker != nullptr && m_Impl->Worker->IsRunning();
}

bool mitk::VoxTellTool::IsInitializing() const
{
  return m_Impl->Initializing;
}

std::string mitk::VoxTellTool::GetWorkerExitDescription() const
{
  return m_Impl->Worker != nullptr ? m_Impl->Worker->GetExitDescription() : std::string();
}

std::optional<mitk::Torch::Backend> mitk::VoxTellTool::GetBackend() const
{
  return m_Impl->Backend;
}

std::optional<mitk::VoxTell::ModelSource> mitk::VoxTellTool::GetModelSource() const
{
  return m_Impl->ModelSource;
}

void mitk::VoxTellTool::SetPrompts(const std::vector<std::string>& prompts)
{
  if (m_Impl->Prompts == prompts)
    return;

  m_Impl->Prompts = prompts;
  this->PromptsChangedEvent.Send();
}

const std::vector<std::string>& mitk::VoxTellTool::GetPrompts() const
{
  return m_Impl->Prompts;
}

void mitk::VoxTellTool::SetCreateGroupsAsNeeded(bool createGroupsAsNeeded)
{
  if (m_Impl->CreateGroupsAsNeeded == createGroupsAsNeeded)
    return;

  m_Impl->CreateGroupsAsNeeded = createGroupsAsNeeded;
  this->PromptsChangedEvent.Send();
}

bool mitk::VoxTellTool::GetCreateGroupsAsNeeded() const
{
  return m_Impl->CreateGroupsAsNeeded;
}

std::vector<std::string> mitk::VoxTellTool::GetPromptsWithoutPrecomputedEmbedding(const std::vector<std::string>& prompts) const
{
  if (!this->IsModelLoaded())
    return {};

  // VoxTell turns prompts into lower case before it looks them up. Asking it
  // keeps this in agreement with what it does for any alphabet.
  return CallWithReadableError(*m_Impl->Worker, "voxtell_worker.unknown_prompts", { { "prompts", prompts } })
    .get<std::vector<std::string>>();
}

std::vector<std::string> mitk::VoxTellTool::GetKnownPrompts() const
{
  if (!this->IsModelLoaded())
    return {};

  return CallWithReadableError(*m_Impl->Worker, "voxtell_worker.known_prompts").get<std::vector<std::string>>();
}

std::vector<mitk::VoxTell::RepoFiles> mitk::VoxTellTool::GetTextModelFiles()
{
  if (!this->IsModelLoaded())
    mitkThrow() << "VoxTell is not initialized.";

  try
  {
    return QueryRepoFiles(*m_Impl->Worker, "voxtell_text_model_files");
  }
  catch (const Exception& e)
  {
    // VoxTell downloads them itself then, only without telling how far it is.
    MITK_WARN << "VoxTell: voxtell_text_model_files() failed: " << DescribeFailure(e);
    return {};
  }
}

bool mitk::VoxTellTool::IsTextModelLoaded() const
{
  if (!this->IsModelLoaded())
    return false;

  return CallWithReadableError(*m_Impl->Worker, "voxtell_worker.is_text_model_loaded").get<bool>();
}

bool mitk::VoxTellTool::IsTextModelCached() const
{
  if (!this->IsModelLoaded())
    return false;

  return CallWithReadableError(*m_Impl->Worker, "voxtell_hub_files.voxtell_text_model_cached").get<bool>();
}

void mitk::VoxTellTool::EmbedPrompts(const std::vector<std::string>& prompts, std::shared_ptr<ProgressTask> task, DoneCallback done)
{
  // Before anything changes: the running work still uses the worker and
  // reads the abort request.
  if (this->IsUpdating() || this->IsRunningOffGUIThread())
  {
    done(MakeExceptionPtr("VoxTell is busy."));
    return;
  }

  if (!this->IsModelLoaded())
  {
    done(MakeExceptionPtr("VoxTell is not initialized."));
    return;
  }

  if (prompts.empty())
  {
    done(nullptr);
    return;
  }

  m_Impl->Initializing = true;
  m_Impl->AbortRequested = false;

  auto* worker = m_Impl->Worker.get();
  const auto progress = MakeStopHook(this, task.get(), [this]() { return m_Impl->AbortRequested.load(); });

  this->RunOffGUIThread(
    [worker, progress, prompts]() {
      // VoxTell keeps the embeddings it computes for the session, so the run that
      // follows finds them.
      worker->Call("voxtell_worker.embed_prompts", { { "prompts", prompts } }, {}, progress);
    },
    [this, task, done](std::exception_ptr error) {
      m_Impl->Initializing = false;

      if (error != nullptr)
      {
        try
        {
          std::rethrow_exception(error);
        }
        catch (const PythonWorkerError& e)
        {
          // The worker and its model survive an exception in Python, e.g. for
          // lack of memory.
          MITK_ERROR << "VoxTell: " << e.GetTraceback();
          error = MakeExceptionPtr("VoxTell: " + DescribeFailure(e));
        }
        catch (...)
        {
          // A cancellation ended the worker, or it is gone. It is kept, so that
          // GetWorkerExitDescription() can tell why.
        }
      }
      else if (m_Impl->AbortRequested)
      {
        error = MakeExceptionPtr("VoxTell: aborted.");
      }

      // Unloaded meanwhile, see UnloadModel().
      if (m_Impl->AbortRequested.exchange(false))
        this->DoUnloadModel();

      done(error);
    });
}

const std::string& mitk::VoxTellTool::GetLastErrorMessage() const
{
  return m_Impl->LastErrorMessage;
}

bool mitk::VoxTellTool::WasLastUpdateCancelled() const
{
  return m_Impl->LastUpdateCancelled;
}

void mitk::VoxTellTool::InitiateToolByInput()
{
  this->RemoveAllPreviewLabels();
}

void mitk::VoxTellTool::UpdatePrepare()
{
  Superclass::UpdatePrepare();

  m_Impl->LastErrorMessage.clear();
  m_Impl->LastUpdateCancelled = false;
  m_Impl->PreviewLabels.clear();
  m_Impl->LabelGroups.clear();
  m_Impl->LabelValuesWithResult.clear();
  m_Impl->PromptsWithoutResult.clear();
  m_Impl->RunFailed = false;
  m_Impl->AbortRequested = false;

  // The labels are made here and not as the result arrives, so an update that
  // covers several time steps makes each of them only once. They are added to
  // the preview once it is known which group they go into.
  this->RemoveAllPreviewLabels();

  // Confirming copies the labels with their colors into the segmentation, so
  // the colors are chosen to be distinct from its labels as well as from each
  // other.
  std::vector<Color> usedColors;

  if (const auto* segmentation = this->GetTargetSegmentation(); segmentation != nullptr)
  {
    for (const auto& label : segmentation->GetLabels())
      usedColors.push_back(label->GetColor());
  }

  MultiLabelSegmentation::LabelValueType value = 1;

  for (const auto& prompt : m_Impl->Prompts)
  {
    const auto color = LabelSetImageHelper::SuggestNewLabelColor(usedColors);
    usedColors.push_back(color);

    auto label = Label::New(value, prompt);
    label->SetColor(color);

    m_Impl->PreviewLabels.push_back(label);

    ++value;
  }
}

void mitk::VoxTellTool::UpdateCleanUp()
{
  Superclass::UpdateCleanUp();

  // Unloaded meanwhile, see UnloadModel().
  if (m_Impl->AbortRequested)
  {
    m_Impl->AbortRequested = false;
    this->DoUnloadModel();
    return;
  }

  this->RemoveLabelsWithoutResult();
}

void mitk::VoxTellTool::ConfirmCleanUp()
{
  this->RemoveAllPreviewLabels();
  RenderingManager::GetInstance()->RequestUpdateAll();
}

void mitk::VoxTellTool::RemoveLabelsWithoutResult()
{
  auto* preview = this->GetPreviewSegmentation();

  // A failed or cancelled update has removed its labels already.
  if (preview == nullptr || m_Impl->RunFailed)
    return;

  // Only now that every time step of the update is done: a label can be
  // empty in one of them and not in another.
  const auto hasResult = [this](MultiLabelSegmentation::LabelValueType value)
  {
    return m_Impl->LabelValuesWithResult.count(value) != 0;
  };

  for (const auto& label : m_Impl->PreviewLabels)
  {
    if (!hasResult(label->GetValue()))
      m_Impl->PromptsWithoutResult.push_back(label->GetName());
  }

  // A prompt that VoxTell found nothing for has no label in the preview. One
  // whose voxels other labels took has.
  std::map<MultiLabelSegmentation::GroupIndexType, MultiLabelSegmentation::ConstLabelVectorType> changedGroups;

  for (const auto& [value, group] : m_Impl->LabelGroups)
  {
    if (!hasResult(value))
      changedGroups[group];
  }

  if (changedGroups.empty())
    return;

  for (auto& [group, labelsWithResult] : changedGroups)
  {
    for (const auto& label : preview->GetConstLabelsByValue(preview->GetLabelValuesByGroup(group)))
    {
      if (hasResult(label->GetValue()))
        labelsWithResult.push_back(label);
    }
  }

  // The labels without result have no pixels, which RemoveLabels() would still
  // erase in a pass over the whole preview for each of them.
  preview->ReplaceGroupLabels(changedGroups);
  RenderingManager::GetInstance()->RequestUpdateAll();
}

const std::vector<std::string>& mitk::VoxTellTool::GetPromptsWithoutResult() const
{
  return m_Impl->PromptsWithoutResult;
}

void mitk::VoxTellTool::DoUpdatePreview(const Image* /*inputAtTimeStep*/, const Image* /*oldSegAtTimeStep*/, MultiLabelSegmentation* previewImage, TimeStepType timeStep)
{
  if (m_Impl->Prompts.empty())
  {
    this->ResetPreviewContentAtTimeStep(timeStep);
    return;
  }

  // A failed or aborted run leaves no labels in the preview, so the remaining
  // time steps of the same update must not write pixels without them.
  if (m_Impl->RunFailed)
    return;

  auto* task = m_ProgressCommand->GetProgressTask();

  try
  {
    auto* referenceNode = this->GetToolManager()->GetReferenceData(0);
    auto* referenceImage = referenceNode != nullptr ? referenceNode->GetDataAs<Image>() : nullptr;

    if (referenceImage == nullptr)
      mitkThrow() << "VoxTell needs an image to segment.";

    // Held for the result: the tool can be deactivated while the model
    // computes, and another segmentation selected meanwhile.
    const MultiLabelSegmentation::ConstPointer segmentation = this->GetTargetSegmentation();

    // A static segmentation of a dynamic image has only time step 0, which
    // does not tell the time step of the image.
    const auto referenceTimeStep = referenceImage->GetTimeGeometry()->TimePointToTimeStep(this->GetTimePointOfUpdate(timeStep));

    const Impl::Run run{
      m_Impl->Prompts,
      static_cast<unsigned long long>(referenceImage->GetMTime()),
      referenceTimeStep,
      m_Impl->Device
    };

    // The result of the last run is still around if nothing it depends on has
    // changed. That is the case when the base class asks for an update of the
    // same time step because the active label of the segmentation changed,
    // which makes no difference to VoxTell. Running the model again would take
    // just as long as the first time. Where the results go is decided anew, as
    // the segmentation may have changed. Only the last run is kept, so every
    // other time step of a dynamic image is a run of its own. Placing cached
    // masks needs no worker, so they survive a worker that ended meanwhile.
    if (m_Impl->CachedRun == run)
    {
      this->PlaceMasks(segmentation, previewImage, timeStep);
      return;
    }

    if (!this->IsModelLoaded())
      mitkThrow() << "VoxTell is not initialized.";

    m_Impl->CachedRun.reset();
    m_Impl->CachedMasks.clear();

    // Not the input of the base class: a region of interest is not supported
    // by the transfer of the preview into the segmentation.
    auto imageAtTimeStep = this->GetImageByTimeStep(referenceImage, referenceTimeStep);

    auto* worker = m_Impl->Worker.get();

    std::shared_ptr<SharedBuffer> imageSegment = SharedBuffer::CopyOf(imageAtTimeStep);
    auto maskSegment = std::make_shared<SharedBuffer>(MakeScalarPixelType<unsigned char>(), imageSegment->GetShape());
    const auto maskBuffer = maskSegment->AsImage(*imageAtTimeStep->GetTimeGeometry());

    const auto prompts = m_Impl->Prompts;
    const auto indexToWorld = VoxTell::IndexToWorld(imageAtTimeStep->GetGeometry());

    const auto isStopRequested = [this, task]() {
      return m_Impl->AbortRequested || (task != nullptr && task->IsCancelRequested());
    };

    auto stopRequestedAt = std::make_shared<std::optional<std::chrono::steady_clock::time_point>>();

    // Called with every progress report of VoxTell, after every patch of its
    // sliding window, and in between. It is the only chance to stop the run.
    const auto progress = [this, isStopRequested, stopRequestedAt](const nlohmann::json& fields)
    {
      if (const auto total = fields.is_object() ? fields.value("total", 0) : 0; total > 0)
      {
        const auto fraction = static_cast<float>(fields.value("done", 0)) / static_cast<float>(total);
        this->PostToGUIThread([this, fraction]() { m_ProgressCommand->ReportFraction(fraction); });
      }

      // The tool was deactivated. The model is unloaded anyway, so a throw,
      // which makes the worker end right away, loses nothing and does not
      // wait for VoxTell to check for a cancellation.
      if (m_Impl->AbortRequested)
        mitkThrow() << "VoxTell: the run was aborted.";

      if (!isStopRequested())
        return true;

      const auto now = std::chrono::steady_clock::now();

      if (!stopRequestedAt->has_value())
        *stopRequestedAt = now;
      else if (now - **stopRequestedAt > STOP_GRACE_PERIOD)
        mitkThrow() << "VoxTell: the run did not stop when it was cancelled and was ended.";

      return false;
    };

    const auto setPhase = [this](const std::string& phase) {
      this->PostToGUIThread([this, phase]() {
        if (auto* updateTask = m_ProgressCommand->GetProgressTask(); updateTask != nullptr)
          updateTask->SetName(phase);
      });
    };

    auto masks = std::make_shared<std::vector<MaskRuns>>();

    // Held for the result, as the tool can be deactivated meanwhile.
    const MultiLabelSegmentation::Pointer preview = previewImage;

    this->RunOffGUIThread(
      [worker, imageSegment, maskSegment, maskBuffer, prompts, indexToWorld, isStopRequested, progress, setPhase, masks]() {
        const ScopedRun scopedRun(*worker);

        // The text encoder of VoxTell is loaded here if a prompt needs it that
        // EmbedPrompts() did not process before. That takes long and does not
        // check for a cancellation, so a cancellation ends the worker after the
        // grace period. The sliding window below stops on its own.
        setPhase("VoxTell: embedding prompts");
        worker->Call("voxtell_worker.embed_prompts", { { "prompts", prompts } }, {}, progress);

        if (isStopRequested())
          mitkThrow() << "VoxTell: the run was cancelled.";

        setPhase("VoxTell: segmenting");

        worker->Call("voxtell_worker.segment",
          { { "prompts", prompts }, { "index_to_world", indexToWorld } },
          { { "image", imageSegment.get() }, { "mask", maskSegment.get() } },
          progress);

        // Masks can overlap, so they cannot share a label image. Each of them is
        // kept as the runs of its voxels, which take far less memory than a
        // buffer per prompt.
        for (std::size_t index = 0; index < prompts.size(); ++index)
        {
          worker->Call("voxtell_worker.write_mask", { { "index", index } });
          masks->push_back(ExtractMaskRuns(maskBuffer));
        }
      },
      [this, task, segmentation, preview, timeStep, run, masks](std::exception_ptr error) {
        try
        {
          if (error != nullptr)
            std::rethrow_exception(error);

          // Unloaded after the work had passed its last check for a stop.
          if (m_Impl->AbortRequested)
            mitkThrow() << "VoxTell: aborted.";

          m_Impl->CachedMasks = std::move(*masks);
          m_Impl->CachedRun = run;

          this->PlaceMasks(segmentation, preview, timeStep);
        }
        catch (...)
        {
          this->EndFailedRun(std::current_exception(), task);
        }
      });
  }
  catch (...)
  {
    this->EndFailedRun(std::current_exception(), task);
  }
}

void mitk::VoxTellTool::EndFailedRun(std::exception_ptr error, const ProgressTask* task)
{
  this->MarkUpdateFailed(error);

  // Labels without content would let the user confirm nothing, and the
  // preview may be half written.
  this->RemoveAllPreviewLabels();
  m_Impl->CachedRun.reset();
  m_Impl->CachedMasks.clear();
  m_Impl->RunFailed = true;

  try
  {
    std::rethrow_exception(error);
  }
  catch (const Exception& e)
  {
    // Let the base class treat it as the cancellation it is, instead of as an
    // error to report. The user's cancel has the routes' words; a program
    // that canceled keeps the message, which says it did.
    if (task != nullptr && task->IsCancelRequested())
    {
      m_Impl->LastUpdateCancelled = true;

      if (!task->GetCancelOrigin().empty())
        m_Impl->LastErrorMessage = DescribeFailure(e);

      throw;
    }

    // The model was unloaded while it computed, also by deactivating the tool,
    // maybe by a PATCH of the session that activated it again at once.
    if (m_Impl->AbortRequested)
    {
      m_Impl->LastErrorMessage = "VoxTell was unloaded while it computed.";
      return;
    }

    if (const auto* workerError = dynamic_cast<const PythonWorkerError*>(&e))
      MITK_ERROR << "VoxTell: " << workerError->GetTraceback();
    else
      MITK_ERROR << "VoxTell: " << Description(e);

    m_Impl->LastErrorMessage = DescribeFailure(e);
  }
}

void mitk::VoxTellTool::PlaceMasks(const MultiLabelSegmentation* segmentation, MultiLabelSegmentation* preview, TimeStepType timeStep)
{
  if (segmentation == nullptr)
    mitkThrow() << "VoxTell needs a segmentation to add its results to.";

  // The groups of the preview stand for those of the segmentation, which the
  // user can add to while VoxTell computes.
  while (preview->GetNumberOfGroups() < segmentation->GetNumberOfGroups())
    preview->AddGroup();

  LabelGroupPlacer placer(segmentation, preview, timeStep, OVERLAP_TOLERANCE);

  const auto writeMode = m_Impl->CreateGroupsAsNeeded
    ? LabelGroupPlacer::WriteMode::KeepOccupiedVoxels
    : LabelGroupPlacer::WriteMode::OverwriteVoxels;

  for (std::size_t index = 0; index < m_Impl->CachedMasks.size(); ++index)
  {
    const auto& mask = m_Impl->CachedMasks[index];

    if (mask.VoxelCount == 0)
      continue;

    const auto& label = m_Impl->PreviewLabels[index];
    auto labelGroup = m_Impl->LabelGroups.find(label->GetValue());

    // Decided once per update, so that a label lies in the same group in every
    // time step.
    if (labelGroup == m_Impl->LabelGroups.end())
    {
      const auto group = m_Impl->CreateGroupsAsNeeded
        ? placer.FindGroup(mask)
        : segmentation->GetActiveLayer();

      if (group == preview->GetNumberOfGroups())
        preview->AddGroup();

      preview->AddLabel(label, group, false, false);
      labelGroup = m_Impl->LabelGroups.emplace(label->GetValue(), group).first;
    }

    placer.Write(mask, labelGroup->second, label->GetValue(), writeMode);
  }

  for (const auto& [value, group] : m_Impl->LabelGroups)
  {
    if (placer.GetVoxelCount(value) != 0)
      m_Impl->LabelValuesWithResult.insert(value);
  }
}
