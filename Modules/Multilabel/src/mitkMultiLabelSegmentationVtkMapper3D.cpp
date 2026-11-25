/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkMultiLabelSegmentationVtkMapper3D.h>

// MITK
#include <mitkDataNode.h>
#include <mitkLabelHighlightGuard.h>
#include <mitkMultiLabelSurfaceExtractionScheduler.h>
#include <mitkMultiLabelSurfaceNetsExtractor.h>
#include <mitkProperties.h>
#include <mitkRenderingManager.h>
#include <mitkStatusBar.h>
#include <mitkVectorProperty.h>

#include <mitkCoreServices.h>
#include <mitkIPreferencesService.h>
#include <mitkIPreferences.h>

// VTK
#include <vtkActor.h>
#include <vtkLookupTable.h>
#include <vtkMatrix4x4.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkPropAssembly.h>
#include <vtkPropCollection.h>
#include <vtkSmartPointer.h>

#include <algorithm>
#include <optional>
#include <string>

namespace
{
  bool PropertyTimeStampIsNewer(const mitk::IPropertyProvider* provider, mitk::BaseRenderer* renderer, const std::string& propName, itk::ModifiedTimeType refMT)
  {
    const std::string context = renderer != nullptr ? renderer->GetName() : "";
    auto prop = provider->GetConstProperty(propName, context);
    if (prop != nullptr)
    {
      return prop->GetTimeStamp() > refMT;
    }
    return false;
  }

  float GetOpacityFactor(mitk::IPreferences* prefs)
  {
    return prefs != nullptr ? prefs->GetFloat("opacity factor", 1.0f) : 1.0f;
  }

  std::optional<vtkIdType> ResolveMaxNumberOfTriangles(const mitk::DataNode* node, mitk::BaseRenderer* renderer)
  {
    using Mapper = mitk::MultiLabelSegmentationVtkMapper3D;

    bool ignoreSizeLimit = false;
    node->GetBoolProperty(Mapper::PROPERTY_NAME_3D_IGNORE_SIZE_LIMIT(), ignoreSizeLimit, renderer);

    if (ignoreSizeLimit)
      return std::nullopt;

    return Mapper::MAX_NUMBER_OF_TRIANGLES;
  }
}

bool mitk::MultiLabelSegmentationVtkMapper3D::ResolveSmoothed(const mitk::DataNode* node, mitk::BaseRenderer* renderer)
{
  bool smoothed = true;
  if (node != nullptr && node->GetBoolProperty("org.mitk.multilabel.3D.smoothed", smoothed, renderer))
  {
    return smoothed;
  }

  if (auto* prefService = mitk::CoreServices::GetPreferencesService())
  {
    if (auto* systemPref = prefService->GetSystemPreferences())
    {
      return systemPref->Node("/org.mitk.views.segmentation")->GetBool("3D rendering smoothed", true);
    }
  }
  return true;
}

namespace mitk
{
  class MultiLabelSegmentationGroupMapping
  {
  public:
    vtkSmartPointer<vtkPolyDataMapper>              m_PolyMapper;
    vtkSmartPointer<vtkActor>                       m_Actor;

    // The actor index in the group order. Used to detect group reordering.
    MultiLabelSegmentation::GroupIndexType m_ActorOrder = 0;

    // What the surface on display was extracted from. Empty until the first extraction.
    std::optional<MultiLabelSurfaceExtractionScheduler::Stamp> m_Shown;

    // Whether the surface on display was left empty for being too large.
    bool m_TooLarge = false;

    MultiLabelSegmentationGroupMapping()
      : m_PolyMapper(vtkSmartPointer<vtkPolyDataMapper>::New()),
        m_Actor(vtkSmartPointer<vtkActor>::New())
    {
    }
  };
}

namespace
{
  using Scheduler = mitk::MultiLabelSurfaceExtractionScheduler;

  // Newer data wins even with another smoothing or size limit, so that painting shows
  // progress; at equal data, the wanted ones win. A surface of another time step is never
  // shown, but any surface of the current one replaces it.
  bool IsBetter(const Scheduler::Stamp& result, const std::optional<Scheduler::Stamp>& shown, const Scheduler::Stamp& wanted)
  {
    if (result.m_TimeStep != wanted.m_TimeStep)
      return false;

    if (!shown.has_value() || shown->m_TimeStep != wanted.m_TimeStep)
      return true;

    if (result.m_DataMTime != shown->m_DataMTime)
      return result.m_DataMTime > shown->m_DataMTime;

    const auto isAsWanted = [&wanted](const Scheduler::Stamp& stamp)
    {
      return stamp.m_Smoothed == wanted.m_Smoothed && stamp.m_MaxNumberOfTriangles == wanted.m_MaxNumberOfTriangles;
    };

    return isAsWanted(result) && !isAsWanted(*shown);
  }

  // One decimal at most, e.g. "126.7 million" or "10 million".
  std::string InMillions(vtkIdType number)
  {
    const auto tenths = (number + 50'000) / 100'000;
    const auto fraction = tenths % 10;

    return std::to_string(tenths / 10) + (0 != fraction ? "." + std::to_string(fraction) : "") + " million";
  }

  void WarnTooLarge(const std::string& segmentationName, const Scheduler::Result& result)
  {
    const auto message = "The 3D surface of \"" + segmentationName + "\" is not shown: it has " +
      InMillions(result.m_NumberOfTriangles) + " triangles, the limit is " +
      InMillions(result.m_Stamp.m_MaxNumberOfTriangles.value()) +
      ". To show it anyway, choose \"3D visualization > Ignore size limit\" from its context menu in the Data Manager.";

    MITK_WARN << message;
    mitk::StatusBar::GetInstance()->DisplayWarningText(message.c_str(), 15000);
  }

  void ShowIfBetter(mitk::MultiLabelSegmentationGroupMapping& pipeline,
    const std::optional<Scheduler::Result>& result, const Scheduler::Stamp& wanted, const std::string& segmentationName)
  {
    if (!result.has_value() || !IsBetter(result->m_Stamp, pipeline.m_Shown, wanted))
      return;

    // Once when a surface becomes too large, not on every stroke that keeps it so.
    if (result->m_TooLarge && !pipeline.m_TooLarge)
      WarnTooLarge(segmentationName, *result);

    pipeline.m_PolyMapper->SetInputData(result->m_Surface);
    pipeline.m_Shown = result->m_Stamp;
    pipeline.m_TooLarge = result->m_TooLarge;
  }
}

mitk::MultiLabelSegmentationVtkMapper3D::MultiLabelSegmentationVtkMapper3D()
  : m_Scheduler(std::make_unique<MultiLabelSurfaceExtractionScheduler>())
{
}

mitk::MultiLabelSegmentationVtkMapper3D::~MultiLabelSegmentationVtkMapper3D()
{
}

vtkProp *mitk::MultiLabelSegmentationVtkMapper3D::GetVtkProp(mitk::BaseRenderer *renderer)
{
  return m_LSH.GetLocalStorage(renderer)->m_Actors;
}

mitk::MultiLabelSegmentationVtkMapper3D::LocalStorage *mitk::MultiLabelSegmentationVtkMapper3D::GetLocalStorage(
  mitk::BaseRenderer *renderer)
{
  return m_LSH.GetLocalStorage(renderer);
}

bool mitk::MultiLabelSegmentationVtkMapper3D::ShowsSurfaceOlderThan(const Image* groupImage, itk::ModifiedTimeType mTime)
{
  const auto* renderingManager = RenderingManager::GetInstance();

  for (auto* renderer : m_LSH.GetRegisteredBaseRenderer())
  {
    // The RenderingManager does not render windows without a size, e.g. collapsed by a splitter.
    if (renderingManager->IsRenderingSuspended(renderer->GetRenderWindow()) ||
        0 == renderer->GetSizeX() || 0 == renderer->GetSizeY())
      continue;

    const auto* localStorage = m_LSH.GetLocalStorage(renderer);
    const auto pipeline = localStorage->m_GroupPipelines.find(groupImage);

    // Update() empties the assembly where the segmentation is not shown.
    if (pipeline == localStorage->m_GroupPipelines.end() ||
        0 == localStorage->m_Actors->GetParts()->IsItemPresent(pipeline->second->m_Actor))
      continue;

    const auto& shown = pipeline->second->m_Shown;

    if (!shown.has_value() || shown->m_DataMTime < mTime)
      return true;
  }

  return false;
}

void mitk::MultiLabelSegmentationVtkMapper3D::UpdateLookupTable(LocalStorage* localStorage)
{
  mitk::DataNode* node = this->GetDataNode();
  auto* image = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
  assert(image && image->IsInitialized());

  localStorage->m_LabelLookupTable = image->GetLookupTable()->Clone();
  auto sourceLookUpTable = localStorage->m_LabelLookupTable->GetVtkLookupTable();

  const auto labelValues = image->GetAllLabelValues();

  const auto* prop = dynamic_cast<const mitk::IntVectorProperty*>(node->GetProperty(LabelHighlightGuard::PROPERTY_NAME_LABELS_HIGHLIGHTED(), nullptr, false));
  const auto highlightedLabelValues = nullptr != prop ? prop->GetValue() : std::vector<int>{};
  auto highlightEnd = highlightedLabelValues.cend();

  const auto* boolProp = dynamic_cast<const mitk::BoolProperty*>(node->GetProperty(LabelHighlightGuard::PROPERTY_NAME_HIGHLIGHT_INVISIBLE(), nullptr, false));
  const bool highlightInvisibleLabels = nullptr != boolProp && boolProp->GetValue();
  const bool highlightingActive = !highlightedLabelValues.empty();
  localStorage->m_UseFadedPipeline = highlightingActive;

  const auto* hiddenProp = dynamic_cast<const mitk::IntVectorProperty*>(node->GetProperty(PROPERTY_NAME_3D_HIDDEN_LABELS(), nullptr, false));
  const auto hiddenLabelValues = nullptr != hiddenProp ? hiddenProp->GetValue() : std::vector<int>{};

  float nodeOpacity = 1.0f;
  node->GetFloatProperty("opacity", nodeOpacity);

  const float opacityFactor = GetOpacityFactor(localStorage->m_SegPreferences);

  // Clear only the entries we populated last time. Labels that disappeared since
  // the previous update are reset to fully transparent without touching the
  // ~65k entries that have always been zero.
  auto& lut = localStorage->m_VtkLookupTable;
  for (auto idx : localStorage->m_PopulatedLabelEntries)
  {
    lut->SetTableValue(idx, 0.0, 0.0, 0.0, 0.0);
  }
  localStorage->m_PopulatedLabelEntries.clear();
  localStorage->m_PopulatedLabelEntries.reserve(labelValues.size());

  // Node-level "opacity" and the global "opacity factor" preference define the base
  // (normal) opacity. The actor's own opacity is fixed at 1.0 so the LUT alpha is the
  // sole source of transparency.
  const double base = static_cast<double>(nodeOpacity) * opacityFactor;

  double rgba[4];
  for (const auto& value : labelValues)
  {
    sourceLookUpTable->GetTableValue(value, rgba);

    // The segmentation LUT stores each label's own opacity in alpha (0 = hidden).
    const double labelOpacity = rgba[3];
    const double normalOpacity = labelOpacity * base;

    if (highlightingActive)
    {
      const bool isHighlightedValue = highlightEnd != std::find(highlightedLabelValues.begin(), highlightedLabelValues.end(), value);
      if (isHighlightedValue)
      {
        // Spotlight the hovered label at full opacity, decoupled from the base so it
        // pops regardless of how transparent the segmentation is. A hidden label is
        // only revealed when explicitly requested (Shift-highlight of invisible labels).
        rgba[3] = (labelOpacity != 0.0 || highlightInvisibleLabels) ? HIGHLIGHTED_LABEL_OPACITY : 0.0;
      }
      else
      {
        // Fade the other labels to a low floor, but never above their normal appearance.
        rgba[3] = std::min(FADED_LABEL_OPACITY, normalOpacity);
      }
    }
    else
    {
      rgba[3] = normalOpacity;
    }

    if (hiddenLabelValues.cend() != std::find(hiddenLabelValues.cbegin(), hiddenLabelValues.cend(), value))
    {
      rgba[3] = 0.0;
    }

    lut->SetTableValue(value, rgba);
    localStorage->m_PopulatedLabelEntries.push_back(static_cast<vtkIdType>(value));
  }

  localStorage->m_LastOpacityFactor = opacityFactor;

  localStorage->m_LabelLookupTable->Modified();
  lut->Modified();
}

mitk::MultiLabelSegmentationVtkMapper3D::OutdatedGroupVectorType
mitk::MultiLabelSegmentationVtkMapper3D::CheckForOutdatedGroups(mitk::MultiLabelSegmentationVtkMapper3D::LocalStorage* ls,
  mitk::MultiLabelSegmentation* seg, bool fadedPipelineChanged, TimeStepType timeStep, bool smoothed,
  std::optional<vtkIdType> maxNumberOfTriangles)
{
  assert(seg && seg->IsInitialized());

  const auto nrOfGroups = seg->GetNumberOfGroups();
  OutdatedGroupVectorType result;
  OutdatedGroupVectorType positionChanges;
  std::unordered_set<mitk::Image*> existingGroupImages;

  for (mitk::MultiLabelSegmentation::GroupIndexType groupID = 0; groupID < nrOfGroups; ++groupID)
  {
    const auto groupImage = seg->GetGroupImage(groupID);
    existingGroupImages.insert(groupImage);

    auto finding = ls->m_GroupPipelines.find(groupImage);

    if (finding != ls->m_GroupPipelines.end())
    {
      const bool surfaceIsOutdated =
        finding->second->m_Shown != Scheduler::Stamp::Of(groupImage, timeStep, smoothed, maxNumberOfTriangles);
      const bool groupPositionHasChanged = groupID != finding->second->m_ActorOrder;
      if (surfaceIsOutdated || groupPositionHasChanged)
      {
        result.push_back({ groupID, groupImage });

        if (groupPositionHasChanged)
        {
          positionChanges.push_back({ groupID, groupImage });
          finding->second->m_ActorOrder = groupID;
        }
      }
    }
    else
    {
      auto newPipeline = ls->m_GroupPipelines.insert(std::make_pair(groupImage, std::make_unique<mitk::MultiLabelSegmentationGroupMapping>()));

      auto& pipeline = newPipeline.first->second;

      // Configure the per-group polydata mapper. UpdateSurfaceMapping sets its input to each
      // extracted surface that is better than the one shown.
      pipeline->m_PolyMapper->SetScalarModeToUseCellFieldData();
      pipeline->m_PolyMapper->SelectColorArray("BoundaryLabels");
      // BoundaryLabels component 0 always holds a foreground label: vtkSurfaceNets3D
      // places the background value into component 1 for boundary cells, and orders
      // foreground values ascending for interior (label-vs-label) cells. Component 0
      // is therefore the right scalar to drive label-color lookup.
      pipeline->m_PolyMapper->SetArrayComponent(0);
      pipeline->m_PolyMapper->SetUseLookupTableScalarRange(true);
      pipeline->m_PolyMapper->SetLookupTable(ls->m_VtkLookupTable);
      pipeline->m_PolyMapper->ScalarVisibilityOn();
      pipeline->m_PolyMapper->InterpolateScalarsBeforeMappingOff();
      // Rendered until the first extraction arrives; without any input the mapper reports an error.
      pipeline->m_PolyMapper->SetInputData(vtkSmartPointer<vtkPolyData>::New());

      pipeline->m_Actor->SetMapper(pipeline->m_PolyMapper);
      pipeline->m_Actor->GetProperty()->SetAmbient(0.1);
      pipeline->m_Actor->GetProperty()->SetDiffuse(1.0);
      pipeline->m_Actor->GetProperty()->SetSpecular(0.2);
      pipeline->m_Actor->GetProperty()->SetSpecularPower(20.0);
      pipeline->m_Actor->GetProperty()->SetInterpolationToPhong();
      pipeline->m_Actor->GetProperty()->SetBackfaceCulling(false);
      // Opacity is encoded in the lookup table; keep the actor opacity at 1.0 so it
      // does not stack multiplicatively with the per-label alpha.
      pipeline->m_Actor->GetProperty()->SetOpacity(1.0);

      pipeline->m_ActorOrder = groupID;

      // New pipelines are always outdated.
      result.push_back({ groupID, groupImage });
      positionChanges.push_back({ groupID, groupImage });
    }
  }

  // Find pipelines that refer to images no longer in the segmentation and remove them.
  std::vector<const mitk::Image*> missing;
  for (auto const& [key, value] : ls->m_GroupPipelines)
  {
    if (std::find(existingGroupImages.begin(), existingGroupImages.end(), key)
      == existingGroupImages.end())
    {
      missing.push_back(key);
    }
  }
  for (auto& key : missing)
  {
    ls->m_Actors->RemovePart(ls->m_GroupPipelines[key]->m_Actor);
    ls->m_GroupPipelines.erase(key);
    m_Scheduler->Forget(key);
  }

  if (!positionChanges.empty()
    || fadedPipelineChanged
    || (!ls->m_GroupPipelines.empty() && ls->m_Actors->GetParts()->GetNumberOfItems() == 0)
    )
  {
    // Reassemble the actor set from scratch: positions changed (group added, removed,
    // reordered), the highlight-mode flag flipped, or rendering was previously empty
    // (e.g., the 3D-rendering preference was just turned on).
    ls->m_Actors = vtkSmartPointer<vtkPropAssembly>::New();
    for (auto& [key, pipeline] : ls->m_GroupPipelines)
    {
      ls->m_Actors->AddPart(pipeline->m_Actor);
    }
  }

  return result;
}

bool mitk::MultiLabelSegmentationVtkMapper3D::UpdateSurfaceMapping(LocalStorage* localStorage,
  const OutdatedGroupVectorType& outdatedGroups, TimeStepType timeStep, bool smoothed,
  std::optional<vtkIdType> maxNumberOfTriangles)
{
  mitk::DataNode* node = this->GetDataNode();
  auto* segmentation = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
  assert(segmentation && segmentation->IsInitialized());

  segmentation->Update();

  const auto segmentationName = node->GetName();
  bool hasPendingExtractions = false;

  for (auto& [groupID, groupImage] : outdatedGroups)
  {
    auto finding = localStorage->m_GroupPipelines.find(groupImage);
    if (finding == localStorage->m_GroupPipelines.end())
    {
      MITK_ERROR << "MultiLabelSegmentationVtkMapper3D is in invalid state. Group image is indicated as outdated that has no pipeline: Group image pointer: " << groupImage;
      return hasPendingExtractions;
    }
    auto& pipeline = *finding->second;

    const auto wanted = Scheduler::Stamp::Of(groupImage, timeStep, smoothed, maxNumberOfTriangles);

    ShowIfBetter(pipeline, m_Scheduler->GetResult(groupImage, timeStep, smoothed), wanted, segmentationName);

    if (pipeline.m_Shown != wanted)
    {
      m_Scheduler->Request(groupImage, timeStep, smoothed, maxNumberOfTriangles,
        segmentation->GetLabelValuesByGroup(groupID));

      // Without a thread that owns the data storage, the extraction has already happened.
      ShowIfBetter(pipeline, m_Scheduler->GetResult(groupImage, timeStep, smoothed), wanted, segmentationName);
    }

    hasPendingExtractions = hasPendingExtractions || pipeline.m_Shown != wanted;
  }

  localStorage->m_Actors->Modified();

  return hasPendingExtractions;
}

void mitk::MultiLabelSegmentationVtkMapper3D::GenerateDataForRenderer(mitk::BaseRenderer* renderer)
{
  LocalStorage* localStorage = m_LSH.GetLocalStorage(renderer);
  mitk::DataNode* node = this->GetDataNode();
  auto* image = dynamic_cast<mitk::MultiLabelSegmentation*>(node->GetData());
  assert(image && image->IsInitialized());
  image->Update();

  const bool isLookupModified = localStorage->m_LabelLookupTable.IsNull() ||
    (localStorage->m_LabelLookupTable->GetMTime() < image->GetLookupTable()->GetMTime()) ||
    PropertyTimeStampIsNewer(node, renderer, LabelHighlightGuard::PROPERTY_NAME_LABELS_HIGHLIGHTED(), localStorage->m_LabelLookupTable->GetMTime()) ||
    PropertyTimeStampIsNewer(node, renderer, LabelHighlightGuard::PROPERTY_NAME_HIGHLIGHT_INVISIBLE(), localStorage->m_LabelLookupTable->GetMTime()) ||
    PropertyTimeStampIsNewer(node, renderer, PROPERTY_NAME_3D_HIDDEN_LABELS(), localStorage->m_LabelLookupTable->GetMTime()) ||
    PropertyTimeStampIsNewer(node, renderer, "opacity", localStorage->m_LabelLookupTable->GetMTime()) ||
    GetOpacityFactor(localStorage->m_SegPreferences) != localStorage->m_LastOpacityFactor;

  const auto oldUseFadedPipeline = localStorage->m_UseFadedPipeline;
  if (isLookupModified)
  {
    this->UpdateLookupTable(localStorage);
  }
  const auto fadedPipelineChanged = oldUseFadedPipeline != localStorage->m_UseFadedPipeline;

  // Lookup-only changes (color, alpha, highlight, per-label visibility via alpha=0) do not
  // require surface re-extraction: the polydata mapper picks up the LUT change automatically.
  // Nothing about the view enters the extraction either, so plane geometry, camera and
  // visibility changes need none.
  const auto timeStep = this->GetTimestep();
  const bool smoothed = ResolveSmoothed(node, renderer);
  const auto maxNumberOfTriangles = ResolveMaxNumberOfTriangles(node, renderer);

  const auto outdatedGroups = this->CheckForOutdatedGroups(localStorage, image, fadedPipelineChanged, timeStep, smoothed,
    maxNumberOfTriangles);

  localStorage->m_HasPendingExtractions = !outdatedGroups.empty()
    && this->UpdateSurfaceMapping(localStorage, outdatedGroups, timeStep, smoothed, maxNumberOfTriangles);

  localStorage->m_LastUpdateTimeStep = timeStep;
  localStorage->m_LastSmoothed = smoothed;
}

void mitk::MultiLabelSegmentationVtkMapper3D::Update(mitk::BaseRenderer *renderer)
{
  auto localStorage = m_LSH.GetLocalStorage(renderer);
  const auto* node = this->GetDataNode();

  if (nullptr == localStorage || nullptr == node)
  {
    return;
  }

  bool visible = true;
  node->GetVisibility(visible, renderer, "visible");

  bool hide3Dvisualize = false;
  node->GetBoolProperty("org.mitk.multilabel.3D.hide", hide3Dvisualize, renderer);

  const auto pref3DRendering = nullptr != localStorage->m_SegPreferences ? localStorage->m_SegPreferences->GetBool("activate 3D rendering", true) : true;
  const auto changed3DRendering = pref3DRendering != localStorage->m_3DRenderingPreference;
  localStorage->m_3DRenderingPreference = pref3DRendering;

  // The "opacity factor" is a global preference (no MTime), so detect a change by
  // comparing against the value baked into the current LUT. m_LastOpacityFactor is
  // refreshed in UpdateLookupTable, which the matching isLookupModified check in
  // GenerateDataForRenderer forces to run once this flag opens the regeneration gate.
  const auto changedOpacityFactor = GetOpacityFactor(localStorage->m_SegPreferences) != localStorage->m_LastOpacityFactor;

  // The smoothing may come from a preference, which carries no MTime, so a flip is
  // detected against the smoothing of the last pass.
  const auto changedSmoothed = ResolveSmoothed(node, renderer) != localStorage->m_LastSmoothed;

  if (!visible
    || hide3Dvisualize
    || !pref3DRendering)
  {
    // Nothing to see. Clear the actor. We regenerate its contents later if necessary.
    localStorage->m_Actors = vtkSmartPointer<vtkPropAssembly>::New();
    return;
  }

  auto *segmentation = dynamic_cast<mitk::MultiLabelSegmentation *>(node->GetData());

  if (segmentation == nullptr || segmentation->IsInitialized() == false)
  {
    // Nothing to see. Clear the actor. We regenerate its contents later if necessary.
    localStorage->m_Actors = vtkSmartPointer<vtkPropAssembly>::New();
    return;
  }

  // Calculate time step of the segmentation data for the specified renderer (integer value)
  this->CalculateTimeStep(renderer);

  // Check if time step is valid
  const TimeGeometry *dataTimeGeometry = segmentation->GetTimeGeometry();
  if ((dataTimeGeometry == nullptr) || (dataTimeGeometry->CountTimeSteps() == 0) ||
      (!dataTimeGeometry->IsValidTimeStep(this->GetTimestep())))
  {
    return;
  }

  segmentation->UpdateOutputInformation();

  if (localStorage->m_LabelLookupTable.IsNull() ||
      (localStorage->m_LabelLookupTable->GetMTime() < segmentation->GetLookupTable()->GetMTime()) ||
      (localStorage->m_LastGenerateTime < segmentation->GetMTime()) ||
      (localStorage->m_LastGenerateTime < segmentation->GetPipelineMTime()) ||
      (localStorage->m_LastGenerateTime < node->GetPropertyList()->GetMTime()) ||
      (localStorage->m_LastGenerateTime < node->GetPropertyList(renderer)->GetMTime()) ||
      (localStorage->m_LastGenerateTime < segmentation->GetPropertyList()->GetMTime()) ||
      this->GetTimestep() != localStorage->m_LastUpdateTimeStep ||
      localStorage->m_HasPendingExtractions ||
      changed3DRendering ||
      changedSmoothed ||
      changedOpacityFactor)
  {
    this->GenerateDataForRenderer(renderer);
    localStorage->m_LastGenerateTime.Modified();
  }

  // Checked on every render: a geometry-only edit may leave the MTime of the segmentation
  // unchanged, which would keep the check above closed. Set only on a change, as setting
  // it modifies the actor.
  const auto imageToWorld = MultiLabelSurfaceNetsExtractor::GetImageToWorldMatrix(segmentation->GetGeometry());
  for (auto& [groupImage, pipeline] : localStorage->m_GroupPipelines)
  {
    const auto* current = pipeline->m_Actor->GetUserMatrix();

    if (nullptr == current || !std::equal(current->GetData(), current->GetData() + 16, imageToWorld->GetData()))
      pipeline->m_Actor->SetUserMatrix(imageToWorld);
  }
}

void mitk::MultiLabelSegmentationVtkMapper3D::SetDefaultProperties(mitk::DataNode *node,
                                                          mitk::BaseRenderer *renderer,
                                                          bool overwrite)
{
  Superclass::SetDefaultProperties(node, renderer, overwrite);

  node->SetProperty("org.mitk.multilabel.3D.hide", BoolProperty::New(false), renderer);
}

mitk::MultiLabelSegmentationVtkMapper3D::LocalStorage::~LocalStorage()
{
}

mitk::MultiLabelSegmentationVtkMapper3D::LocalStorage::LocalStorage() : m_LastUpdateTimeStep(0)
{
  m_Actors = vtkSmartPointer<vtkPropAssembly>::New();

  m_VtkLookupTable = vtkSmartPointer<vtkLookupTable>::New();
  m_VtkLookupTable->SetNumberOfTableValues(static_cast<vtkIdType>(mitk::Label::MAX_LABEL_VALUE) + 1);
  m_VtkLookupTable->SetTableRange(0.0, static_cast<double>(mitk::Label::MAX_LABEL_VALUE));
  m_VtkLookupTable->IndexedLookupOff();
  // Initialize all entries to fully transparent so unused label values do not pick up
  // a default ramp color when referenced by surface-nets cell scalars.
  for (vtkIdType i = 0; i <= mitk::Label::MAX_LABEL_VALUE; ++i)
  {
    m_VtkLookupTable->SetTableValue(i, 0.0, 0.0, 0.0, 0.0);
  }
  m_VtkLookupTable->Build();

  m_UseFadedPipeline = false;

  m_SegPreferences = nullptr;
  m_3DRenderingPreference = true;
  m_LastSmoothed = true;
  m_LastOpacityFactor = 1.0f;

  auto prefService = mitk::CoreServices::GetPreferencesService();
  if (nullptr != prefService)
  {
    auto systemPref = prefService->GetSystemPreferences();
    if (nullptr != systemPref)
    {
      m_SegPreferences = systemPref->Node("/org.mitk.views.segmentation");
    }
  }
}
