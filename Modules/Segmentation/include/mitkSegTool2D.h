/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkSegTool2D_h
#define mitkSegTool2D_h

#include <mitkCommon.h>
#include <mitkImage.h>
#include <mitkTool.h>
#include <MitkSegmentationExports.h>

#include <mitkInteractionPositionEvent.h>

#include <mitkInteractionConst.h>
#include <mitkPlanePositionManager.h>
#include <mitkRestorePlanePositionOperation.h>

#include <mitkSegSliceOperation.h>

#include <usModuleResource.h>

namespace mitk
{
  class BaseRenderer;

  /**
    \brief Abstract base class for segmentation tools.

    \sa Tool

    \ingroup Interaction
    \ingroup ToolManagerEtAl

    Implements 2D segmentation specific helper methods, that might be of use to
    all kind of 2D segmentation tools. At the moment these are:
     - Determination of the slice where the user paints upon (DetermineAffectedImageSlice)
     - Projection of a 3D contour onto a 2D plane/slice

     SegTool2D tries to structure the interaction a bit. If you pass "PressMoveRelease" as the interaction type
     of your derived tool, you might implement the methods OnMousePressed, OnMouseMoved, and OnMouseReleased.
     Yes, your guess about when they are called is correct.

    \warning Only to be instantiated by mitk::ToolManager.

    $Author$
  */
  class MITKSEGMENTATION_EXPORT SegTool2D : public Tool
  {
  public:
    mitkClassMacro(SegTool2D, Tool);

    /**
      \brief Calculates for a given Image and PlaneGeometry, which slice of the image (in index coordinates) is meant by
      the plane.

      \return false, if no slice direction seems right (e.g. rotated planes)
      \param image
      \param plane
      \param affectedDimension The image dimension, which is constant for all points in the plane, e.g. Axial --> 2
      \param affectedSlice The index of the image slice
    */
    static bool DetermineAffectedImageSlice(const Image *image,
                                            const PlaneGeometry *plane,
                                            int &affectedDimension,
                                            int &affectedSlice);

    /**
     * \brief Updates the surface interpolations by extracting contours from the given slice.
     *
     * Updates contour information for all labels that have surface contour data stored
     * for the given plane at the given time step.
     *
     * \param[in] workingImage The segmentation image.
     * \param[in] timeStep The time step for which the surface interpolation should be updated.
     * \param[in] plane The plane in which the slice lies.
     * \param[in] detectIntersection If true, the slice is eroded before contour extraction.
     *            If the slice is empty after the erosion, it is most likely an intersecting
     *            contour and will not be added to the SurfaceInterpolationController.
     */
    static void UpdateAllSurfaceInterpolations(const MultiLabelSegmentation* workingImage,
                                           TimeStepType timeStep,
                                           const PlaneGeometry *plane,
                                           bool detectIntersection);

    /**
    * \brief Extract the slice of an image that the user just scribbles on. The given component denotes the vector component of an vector image.
    *
    * \param positionEvent Event that specifies the plane that should be used to slice
    * \param image Image that should be sliced
    * \param component  The component to be extracted of a given multi-component image. Defaults to the first component.
    *
    * \return 'nullptr' if SegTool2D is either unable to determine which slice was affected, or if there was some problem
    *         getting the image data at that position.
    */
    static Image::Pointer GetAffectedImageSliceAs2DImage(const InteractionPositionEvent* positionEvent, const Image* image, unsigned int component = 0);

    /**
    * \brief Extract the slice of an image cut by given plane. The given component denotes the vector component of a vector image.
    *
    * \param planeGeometry Geometry defining the slice that should be cut out.
    * \param image Image that should be sliced
    * \param timeStep TimeStep of the image that should be sliced
    * \param component  The component to be extracted of a given multi-component image. Defaults to the first component.
    *
    * \return 'nullptr' if SegTool2D is either unable to determine which slice was affected, or if there was some problem
    *         getting the image data at that position.
    */
    static Image::Pointer GetAffectedImageSliceAs2DImage(const PlaneGeometry* planeGeometry,
      const Image* image,
      TimeStepType timeStep,
      unsigned int component = 0);
    /**
     * \brief Extract the slice of an image cut by the given plane at a specified time point.
     *
     * A time point before the image's first time point gives its first time step, as in the views.
     *
     * \param[in] planeGeometry Geometry defining the slice that should be cut out.
     * \param[in] image Image that should be sliced.
     * \param[in] timePoint Time point of the image that should be sliced.
     * \param[in] component The component to extract of a given multi-component image.
     * \return The extracted 2D slice, or nullptr on failure.
     */
    static Image::Pointer GetAffectedImageSliceAs2DImageByTimePoint(const PlaneGeometry* planeGeometry,
      const Image* image,
      TimePointType timePoint,
      unsigned int component = 0);

    /**
     * \brief Writes the provided segmentation result slice into the data of the passed workingNode.
     *
     * Public convenience wrapper that: (1) writes the slice to the working node and generates
     * an undo/redo step; (2) updates the surface interpolation; and (3) marks the node as modified.
     *
     * \param[in] workingNode Pointer to the node that contains the working image.
     * \param[in] planeGeometry Indicates where the slice should be added in the data of the working node.
     * \param[in] segmentationResult Pointer to the slice image that should be written.
     * \param[in] timeStep Time step of the working node data that should be modified.
     * \param[in] toolName Name of the tool used as description in the undo operation.
     * \return False if nothing was written, e.g. because the slice equals the content it would overwrite.
     * \pre workingNode must point to a valid instance and contain an image instance as data.
     * \pre planeGeometry must point to a valid instance.
     * \pre segmentationResult must point to a valid instance.
     */
    static bool WriteBackSegmentationResult(const DataNode* workingNode, const PlaneGeometry* planeGeometry, const Image* segmentationResult, TimeStepType timeStep, const std::string& toolName);

    /**
     * \brief Writes a provided slice into the passed working image.
     *
     * The content of working image that is covered by the slice will be completely overwritten.
     *
     * \param[in,out] workingImage Pointer to the image that is the target of the write operation.
     * \param[in] planeGeometry Geometry that indicates the plane that should be overwritten by the slice.
     * \param[in] slice Image containing the slice that should be written into working image.
     * \param[in] timeStep Time step of the working image that should be overwritten.
     * \pre workingImage, planeGeometry and slice must point to valid instances.
     */
    static void WriteSliceToVolume(Image* workingImage, const PlaneGeometry* planeGeometry, const Image* slice, TimeStepType timeStep);

    /**
     * \brief Sets whether contour marker nodes should be visible in the DataStorage.
     * \param[in] show If true, marker nodes are shown; otherwise hidden.
     */
    void SetShowMarkerNodes(bool show);

    /**
     * \brief Enables or disables the 3D interpolation after writing back the 2D segmentation result, and defaults to
     * true.
     */
    void SetEnable3DInterpolation(bool);

    void Activated() override;
    void Deactivated() override;

    /** \brief In addition to Tool::CanHandle(), requires the reference data to be an
     * Image and the working data a MultiLabelSegmentation that already contains at
     * least one label, as 2D tools operate on existing labels. Tools that read the
     * reference slice additionally require Tool::HasSingleComponentSlices(), see
     * RequiresScalarReferenceSlice. */
    bool CanHandle(const BaseData *referenceData, const BaseData *workingData) const override;

    itkSetMacro(IsTimePointChangeAware, bool);
    itkGetMacro(IsTimePointChangeAware, bool);
    itkBooleanMacro(IsTimePointChangeAware);

    /**
     * \brief Returns the segmentation node that should be modified by the tool.
     * \return Pointer to the working data node, or nullptr if none is set.
     */
    DataNode* GetWorkingDataNode() const;

    /** \brief Returns the working data (multi-label segmentation image). */
    MultiLabelSegmentation* GetWorkingData() const;

    /** \brief Returns the reference data node. */
    DataNode* GetReferenceDataNode() const;

    /** \brief Returns the reference image data. */
    Image* GetReferenceData() const;

  protected:
    SegTool2D();             // purposely hidden
    SegTool2D(const char *, const us::Module *interactorModule = nullptr); // purposely hidden
    ~SegTool2D() override;

    /** \brief If true, CanHandle() rejects reference images whose slices do not
     * reduce to a single component (see Tool::HasSingleComponentSlices()).
     *
     * Off by default, as most 2D tools only modify the segmentation slice.
     * Tools that evaluate the intensities of the reference slice (e.g. region
     * growing, live wire) switch this on.
     */
    itkSetMacro(RequiresScalarReferenceSlice, bool);
    itkGetConstMacro(RequiresScalarReferenceSlice, bool);
    itkBooleanMacro(RequiresScalarReferenceSlice);

    /**
     * This function can be reimplemented by derived classes to react on changes of the current
     * time point. Default implementation does nothing.*/
    virtual void OnTimePointChanged();

    struct SliceInformation
    {
      mitk::Image::ConstPointer slice;
      const mitk::PlaneGeometry *plane = nullptr;
      mitk::TimeStepType timestep = 0;
      unsigned int slicePosition;

      SliceInformation() = default;
      SliceInformation(const mitk::Image* aSlice, const mitk::PlaneGeometry* aPlane, mitk::TimeStepType aTimestep);
    };

    /**
     * \brief Updates the surface interpolation by extracting contours from given slices.
     *
     * \param[in] sliceInfos Vector of slice information instances from which contours are extracted.
     * \param[in] workingImage The segmentation image.
     * \param[in] detectIntersection If true, the slice is eroded before contour extraction.
     *            If the slice is empty after erosion, it is likely an intersecting contour
     *            and will not be added to the SurfaceInterpolationController.
     * \param[in] activeLabelValue The label value of the active label.
     * \param[in] silent If true, suppresses the modification event of the SurfaceInterpolationController.
     */
    static void UpdateSurfaceInterpolation(const std::vector<SliceInformation>& sliceInfos,
      const Image* workingImage,
      bool detectIntersection,
      mitk::Label::PixelType activeLabelValue, bool silent = false);


    /**
    * \brief Filters events that cannot be handled by 2D segmentation tools
    *
    * An event is discarded if it was not sent by a 2D render window or if it is neither
    * an InteractionPositionEvent nor a key press or release event.
    */
    bool FilterEvents(InteractionEvent *interactionEvent, DataNode *dataNode) override;

    /**
      \brief Extract the slice of the currently selected working image that the user just scribbles on.
      \return nullptr if SegTool2D is either unable to determine which slice was affected, or if there was some problem
      getting the image data at that position,
                   or just no working image is selected.
    */
    Image::Pointer GetAffectedWorkingSlice(const InteractionPositionEvent *) const;

    /**
      \brief Extract the slice of the currently selected reference image that the user just scribbles on.
      \return nullptr if SegTool2D is either unable to determine which slice was affected, or if there was some problem
      getting the image data at that position,
                   or just no reference image is selected.
    */
    Image::Pointer GetAffectedReferenceSlice(const InteractionPositionEvent *) const;
    /** Overload version that gets the reference slice passed on the passed plane geometry and timestep.*/
    Image::Pointer GetAffectedReferenceSlice(const PlaneGeometry* planeGeometry, TimeStepType timeStep) const;

    /** Convenience version that can be called for a given event (which is used to deduce timepoint and plane) and a slice image.
     * Calls non static WriteBackSegmentationResults*/
    void WriteBackSegmentationResult(const InteractionPositionEvent *, const Image* segmentationResult);

    /** Convenience version that can be called for a given planeGeometry, slice image and time step.
     * Calls non static WriteBackSegmentationResults*/
    void WriteBackSegmentationResult(const PlaneGeometry *planeGeometry, const Image* segmentationResult, TimeStepType timeStep);

    /** Overloaded version that calls the static version and also adds the contour markers.
     * @remark If the sliceList is empty, this function does nothing.*/
    void WriteBackSegmentationResults(const std::vector<SliceInformation> &sliceList, bool writeSliceToVolume = true);

    /** \brief Writes all provided source slices into the data of the passed workingNode.
     * The function does the following: 1) for every passed slice write it to workingNode (and generate and undo/redo step);
     * 2) update the surface interpolation and 3) mark the node as modified.
     * @param workingNode Pointer to the node that contains the working image.
     * @param sliceList Vector of all slices that should be written into the workingNode. If the list is
     * empty, the function call does nothing.
     * @param writeSliceToVolume If set to false the write operation (WriteSliceToVolume will be skipped)
     * and only the surface interpolation will be updated.
     * @param allowUndo Indicates if undo/redo operations should be registered for the write operation
     * @param toolName Name of the tool that should be used as description in the undo operation.
     * @return True if slices were written or, with writeSliceToVolume set to false, the surface
     * interpolation was updated. False if the list is empty or no slice was written: slices without
     * plane or image are ignored, and slices that equal the content they would overwrite are skipped
     * with their undo step and surface interpolation update.
     * @pre workingNode must point to a valid instance and contain an image instance as data.*/
    static bool WriteBackSegmentationResults(const DataNode* workingNode, const std::vector<SliceInformation>& sliceList, bool writeSliceToVolume = true, bool allowUndo = true, const std::string& toolName = "");

    /** \brief Returns the label value(s) whose pixels this tool's writeback actually modifies, so the
     * provenance stamp at the writeback choke point lands on the right label. The default is the active
     * label; tools that write a label other than the active one (e.g. erase/close operate on the
     * clicked label) override this. An empty result records no tool use.*/
    virtual MultiLabelSegmentation::LabelValueVectorType GetAffectedLabelValues() const;

    /** Convenience overloaded version that can be called with a slice info.
    * Writes a provided slice into the passed working image. The content of working image that is covered
    * by the slice will be completely overwritten. If asked for it also generates the needed
    * undo/redo steps.
    * @param workingImage Pointer to the image that is the target of the write operation.
    * @param sliceInfo SliceInfo instance that contains the slice image, the defining plane geometry and time step.
    * @pre workingImage must point to a valid instance.*/
    static void WriteSliceToVolume(Image* workingImage, const SliceInformation &sliceInfo);

    /**
      \brief Adds a new node called Contourmarker to the datastorage which holds a mitk::PlanarFigure.
      By selecting this node the slicestack will be reoriented according to the passed
      PlanarFigure's Geometry
    */
    int AddContourmarker(const PlaneGeometry* planeGeometry, unsigned int sliceIndex);
    void DisableContourMarkers();

    void InteractiveSegmentationBugMessage(const std::string &message) const;

    /** Helper function to check if a position events points to a point inside the boundingbox of a passed
     data instance.*/
    static bool IsPositionEventInsideImageRegion(InteractionPositionEvent* positionEvent, const BaseData* data);

    BaseRenderer *m_LastEventSender = nullptr;
    unsigned int m_LastEventSlice = 0;

    itkGetMacro(LastTimePointTriggered, TimePointType);

    /** \brief Pushes the current tool cursor onto the cursor stack. */
    void PushCursor();

    /**
     * \brief Pushes a custom cursor onto the cursor stack.
     * \param[in] cursorResource The cursor icon to push.
     */
    void PushCursor(us::ModuleResource cursorResource);

    /**
     * \brief Pops the most recently pushed cursor from the stack.
     * \param[in] popFirstCursor If true, also pops the first/initial cursor.
     */
    void PopCursor(bool popFirstCursor = false);

    /** \brief Pops all cursors from the stack, restoring the default cursor. */
    void PopAllCursors();

  private:
    /** Internal method that gets triggered as soon as the tool manager indicates a
     * time point change. If the time point has changed since last time and tool
     * is set to be time point change aware, OnTimePointChanged() will be called.*/
    void OnTimePointChangedInternal();

    static void  RemoveContourFromInterpolator(const SliceInformation& sliceInfo, MultiLabelSegmentation::LabelValueType labelValue);

    // The prefix of the contourmarkername. Suffix is a consecutive number
    const std::string m_Contourmarkername;
    bool m_EnableContourMarkers = true;
    bool m_ShowMarkerNodes = false;
    static bool m_SurfaceInterpolationEnabled;

    bool m_IsTimePointChangeAware = true;
    bool m_RequiresScalarReferenceSlice = false;

    TimePointType m_LastTimePointTriggered = 0.;

    unsigned int m_NumPushedCursors = 0;
  };

} // namespace

#endif
