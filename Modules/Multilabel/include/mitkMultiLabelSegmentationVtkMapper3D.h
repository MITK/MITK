/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMultiLabelSegmentationVtkMapper3D_h
#define mitkMultiLabelSegmentationVtkMapper3D_h

// MITK
#include <MitkMultilabelExports.h>
#include <mitkCommon.h>

// MITK Rendering
#include <mitkBaseRenderer.h>
#include <mitkExtractSliceFilter.h>
#include <mitkLabelSetImage.h>
#include <mitkVtkMapper.h>

// VTK
#include <vtkSmartPointer.h>
#include <vtkType.h>

#include <memory>
#include <optional>
#include <vector>

class vtkActor;
class vtkImageData;
class vtkLookupTable;
class vtkPolyDataMapper;
class vtkPolyDataNormals;
class vtkSurfaceNets3D;

namespace mitk
{
  class MultiLabelSegmentationGroupMapping;
  class MultiLabelSurfaceExtractionScheduler;
  class IPreferences;

  /** \brief 3D mapper for mitk::MultiLabelSegmentation.
   *
   * Renders all label groups of a multi-label segmentation as smooth polygonal
   * surfaces, using vtkSurfaceNets3D to extract a single shared mesh per group
   * (one execution covers all labels in that group). The internal constrained
   * smoothing filter preserves sharp inter-label boundaries while removing voxel
   * staircasing.
   *
   * Where a thread owns the data storage, as in the Workbench, the extraction runs on a
   * worker (see MultiLabelSurfaceExtractionScheduler), so that editing a large segmentation
   * does not freeze the GUI. Until its new surface arrives, a group keeps showing its
   * previous one. Without such a thread, the extraction runs during rendering.
   *
   * A group surface with more than MAX_NUMBER_OF_TRIANGLES triangles is not shown, as it
   * would make every frame slow, and a warning tells the user how to show it anyway.
   *
   * Properties consumed:
   *   - "visible" (BoolProperty)
   *   - "opacity" (FloatProperty)
   *   - "org.mitk.multilabel.3D.hide" (BoolProperty)
   *   - PROPERTY_NAME_3D_HIDDEN_LABELS() (IntVectorProperty)
   *   - PROPERTY_NAME_3D_IGNORE_SIZE_LIMIT() (BoolProperty)
   *   - "org.mitk.multilabel.3D.smoothed" (BoolProperty)
   *   - "/org.mitk.views.segmentation" -> "activate 3D rendering" preference
   *   - "/org.mitk.views.segmentation" -> "3D rendering smoothed" preference
   *   - "/org.mitk.views.segmentation" -> "opacity factor" preference
   *   - LabelHighlightGuard properties to fade non-highlighted labels
   *
   * \ingroup Mapper
   */
  class MITKMULTILABEL_EXPORT MultiLabelSegmentationVtkMapper3D : public VtkMapper
  {
  public:
    /** Standard class typedefs. */
    mitkClassMacro(MultiLabelSegmentationVtkMapper3D, VtkMapper);

    /** Method for creation through the object factory. */
    itkNewMacro(Self);

    /** \brief Checks whether this mapper needs to update itself and generate
     * data. */
    void Update(mitk::BaseRenderer *renderer) override;

    /** \brief Get the VTK prop for MITK-VTK rendering pipeline.
     * \param renderer The renderer to get the prop for.
     * \return The vtkProp for rendering.
     */
    vtkProp *GetVtkProp(mitk::BaseRenderer *renderer) override;

    /** \brief Per-renderer cache of VTK actors and the surface-extraction state. */
    class MITKMULTILABEL_EXPORT LocalStorage : public mitk::Mapper::BaseLocalStorage
    {
    public:
      /** \brief Assembly of all VTK actors used for rendering (one actor per group). */
      vtkSmartPointer<vtkPropAssembly> m_Actors;

      /** \brief Map from group images to their respective rendering pipelines. */
      std::map<const Image*, std::unique_ptr<MultiLabelSegmentationGroupMapping>> m_GroupPipelines;

      /** \brief Lookup table keyed by integer label value, shared by all per-group mappers.
       *
       * Replaces the previous color/opacity transfer-function trio. Highlighting is encoded
       * here directly via the alpha channel: highlighted labels are forced opaque and
       * non-highlighted labels are faded.
       */
      vtkSmartPointer<vtkLookupTable> m_VtkLookupTable;

      /** \brief Indicates whether label highlighting is active.
       *
       * Kept as a flag so CheckForOutdatedGroups can detect highlight-mode toggles, even
       * though there is no longer a separate faded actor.
       */
      bool m_UseFadedPipeline;

      /** \brief Time of the last GenerateDataForRenderer() pass.
       *
       * Data or property changes after it make Update() run the next pass. Whether a
       * group surface is outdated is decided per group, against what it was extracted
       * from.
       */
      itk::TimeStamp m_LastGenerateTime;

      /** \brief Time step of the last GenerateDataForRenderer() pass.
       *
       * Navigating in time changes no MTime, so Update() compares against this.
       */
      mitk::TimeStepType m_LastUpdateTimeStep;

      /** \brief Whether the last GenerateDataForRenderer() pass left any group waiting for its surface.
       *
       * Keeps Update() running passes until every surface has arrived: a result, a smoothing
       * or a time step change leaves no MTime that would do so.
       */
      bool m_HasPendingExtractions = false;

      /** \brief Look up table for label colors (cloned from the segmentation). */
      mitk::LookupTable::Pointer m_LabelLookupTable;

      /** \brief Label values whose LUT entries were populated during the previous update.
       *
       * Used to clear only those entries on the next refresh instead of zeroing the full
       * MAX_LABEL_VALUE+1 range every time.
       */
      std::vector<vtkIdType> m_PopulatedLabelEntries;

      /** \brief Whether 3D rendering is preferred. */
      bool m_3DRenderingPreference;

      /** \brief Smoothing resolved in the last GenerateDataForRenderer() pass.
       *
       * It may come from a preference, which carries no MTime, so Update() compares
       * ResolveSmoothed() against this to notice a change.
       */
      bool m_LastSmoothed;

      /** \brief Pointer to the segmentation preferences. */
      IPreferences* m_SegPreferences;

      /** \brief The "opacity factor" preference value baked into the current LUT.
       *
       * The factor is a global preference, not a node property, so it carries no
       * MTime. Caching the applied value lets Update()/GenerateDataForRenderer detect
       * a change and rebuild the LUT, mirroring m_LastSmoothed / m_3DRenderingPreference.
       */
      float m_LastOpacityFactor;

      /** \brief Default constructor of the local storage. */
      LocalStorage();
      /** \brief Default destructor of the local storage. */
      ~LocalStorage() override;
    };

    /** \brief Get the LocalStorage corresponding to the current renderer. */
    LocalStorage* GetLocalStorage(mitk::BaseRenderer* renderer);

    /** \brief Whether a render window shows a surface of a group that was extracted before the
     * group image reached the given MTime.
     *
     * As surfaces may be extracted in the background, a change of a group image may show up in
     * the 3D windows only later. This tells when it has, e.g. to show a stand-in until then.
     *
     * Only render windows count that showed the segmentation when they last rendered, that have
     * a size, and whose rendering is not suspended (see RenderingManager::SetRenderingSuspended()).
     * A render window still waiting for the first surface of the group counts as showing an older
     * one.
     *
     * \param groupImage A group image of the segmentation.
     * \param mTime An MTime of the group image.
     */
    bool ShowsSurfaceOlderThan(const Image* groupImage, itk::ModifiedTimeType mTime);

    /** \brief Set the default properties for multilabel segmentation rendering.
     * \param node The data node to set the properties on.
     * \param renderer The renderer for renderer-specific properties, or nullptr for global properties.
     * \param overwrite If true, existing properties will be overwritten.
     */
    static void SetDefaultProperties(mitk::DataNode* node, mitk::BaseRenderer* renderer = nullptr, bool overwrite = false);

    /** \brief Resolve the active surface-smoothing state for a node.
     *
     * Reads the per-node "org.mitk.multilabel.3D.smoothed" property if set,
     * otherwise falls back to the "/org.mitk.views.segmentation -> 3D rendering smoothed"
     * preference (default true).
     *
     * \remark The 3D-visualization context-menu action (Qmitk3DMultiSegVisStyleAction)
     * mirrors this resolution rule. It is duplicated rather than reused because
     * org.mitk.gui.qt.application must not depend on MitkMultilabel. Keep both
     * implementations in sync if defaults or preference keys change.
     */
    static bool ResolveSmoothed(const mitk::DataNode* node, mitk::BaseRenderer* renderer);

    /** \brief Name of the node property listing the label values that are not drawn in 3D.
     *
     * Unlike hiding a label, it leaves the 2D views alone, and it takes precedence over
     * highlighting. The property is transient: a scene does not save it.
     *
     * \return The property name string "labels.3D.hidden".
     */
    constexpr static const char* PROPERTY_NAME_3D_HIDDEN_LABELS()
    {
      return "labels.3D.hidden";
    }

    /** \brief Name of the node property that shows group surfaces of any size.
     *
     * Without it, a group surface with more than MAX_NUMBER_OF_TRIANGLES triangles is not shown.
     *
     * \remark The 3D-visualization context-menu action (Qmitk3DMultiSegVisStyleAction) spells
     * the name out, as org.mitk.gui.qt.application must not depend on MitkMultilabel.
     *
     * \return The property name string "org.mitk.multilabel.3D.ignoreSizeLimit".
     */
    constexpr static const char* PROPERTY_NAME_3D_IGNORE_SIZE_LIMIT()
    {
      return "org.mitk.multilabel.3D.ignoreSizeLimit";
    }

    /** \brief The most triangles a group surface may have to be shown, unless
     * PROPERTY_NAME_3D_IGNORE_SIZE_LIMIT() is set.
     *
     * At the default opacity, a mid-range GPU takes about 50 ms to draw this many.
     */
    static constexpr vtkIdType MAX_NUMBER_OF_TRIANGLES = 10'000'000;

  protected:
    /** \brief Default constructor. */
    MultiLabelSegmentationVtkMapper3D();
    /** \brief Default destructor. */
    ~MultiLabelSegmentationVtkMapper3D() override;

    /** \brief Drives surface re-extraction and lookup-table refresh for all outdated groups. */
    void GenerateDataForRenderer(mitk::BaseRenderer *renderer) override;

    /** \brief Generates the look up table that should be used.
      */
    void UpdateLookupTable(LocalStorage* localStorage);

    /** \brief Type for a vector of outdated group indices paired with their images. */
    using OutdatedGroupVectorType = std::vector<std::pair<mitk::MultiLabelSegmentation::GroupIndexType, const mitk::Image*>>;
    /** \brief Check if groups are outdated or obsolete.
      *
      * Obsolete groups will be removed. A group is outdated when its surface was
      * extracted from other group image contents, another time step, another
      * smoothing or another size limit, or when its position changed. New groups will
      * be added to the local storage and also marked as outdated.
      *
      * \param ls The local storage to check.
      * \param seg The multi-label segmentation to check against.
      * \param fadedPipelineChanged Whether the faded pipeline state has changed.
      * \param timeStep The time step to show.
      * \param smoothed The smoothing to show.
      * \param maxNumberOfTriangles The size limit to apply, or std::nullopt for none.
      * \return A vector of outdated group index / image pairs.
      */
    OutdatedGroupVectorType CheckForOutdatedGroups(mitk::MultiLabelSegmentationVtkMapper3D::LocalStorage* ls,
      mitk::MultiLabelSegmentation* seg, bool fadedPipelineChanged, TimeStepType timeStep, bool smoothed,
      std::optional<vtkIdType> maxNumberOfTriangles);

    /** \brief Show the newest surfaces of the given outdated groups, and request extractions
      * where they are still outdated.
      * \param localStorage The local storage to update.
      * \param outdatedData The outdated group data to process.
      * \param timeStep The time step to show.
      * \param smoothed The smoothing to show.
      * \param maxNumberOfTriangles The size limit to apply, or std::nullopt for none.
      * \return Whether any of the groups is still waiting for its surface.
      */
    bool UpdateSurfaceMapping(LocalStorage* localStorage, const OutdatedGroupVectorType& outdatedData,
      TimeStepType timeStep, bool smoothed, std::optional<vtkIdType> maxNumberOfTriangles);

    /** \brief The LocalStorageHandler holds all (three) LocalStorages for the three 2D render windows. */
    mitk::LocalStorageHandler<LocalStorage> m_LSH;

    /** \brief Extracts the group surfaces for all renderers of this mapper. */
    std::unique_ptr<MultiLabelSurfaceExtractionScheduler> m_Scheduler;
  };

} // namespace mitk

#endif
