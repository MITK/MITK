/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLabelSetImageHelper_h
#define mitkLabelSetImageHelper_h

#include <MitkMultilabelExports.h>

#include <mitkDataNode.h>
#include <mitkLabelSetImage.h>

namespace mitk
{
  class DataStorage;

  namespace LabelSetImageHelper
  {
    /**
     * \brief This function creates and returns a new empty segmentation data node.
     * \remark The data is not set. Set it manually to have a properly setup node.
     * \param segmentationName A name for the new segmentation node.
     * \return The new segmentation node as a data node pointer.
     */
    MITKMULTILABEL_EXPORT mitk::DataNode::Pointer CreateEmptySegmentationNode(const std::string& segmentationName = std::string());

    /**
     * \brief This function creates and returns a new data node with a new empty segmentation
     * data structure.
     * The segmentation node is named according to the given reference data node, otherwise a name
     * is passed explicitly.
     * Some properties are set to ensure a proper setup segmentation and node
     * (e.g. link the segmentation node with its parent node).
     *
     * \param referenceNode             The reference node from which the name of the new segmentation node
     *                                  is derived. If passed pointer is null, the name "unknown" will be used.
     * \param initialSegmentationImage  The segmentation image that is used to initialize the label set image.
     * \param segmentationName          An optional name for the new segmentation node.
     * \param dataStorage               The data storage of the reference node (if given, used to generate a unique node name).
     *
     * \return                          The new segmentation node as a data node pointer.
     */
    MITKMULTILABEL_EXPORT mitk::DataNode::Pointer CreateNewSegmentationNode(const DataNode* referenceNode,
      const Image* initialSegmentationImage = nullptr, const std::string& segmentationName = std::string(),
      const DataStorage* dataStorage = nullptr);

    /**
     * \brief Apply the typical defaults for a segmentation derived from a
     *        source image: establish the source-image relation and inherit
     *        the source's patient, study, and frame-of-reference identity
     *        and its body part examined.
     *
     * Single source of truth for "what makes a freshly-created seg behave
     * as a typical derived seg" so the C++ factory (CreateNewSegmentationNode)
     * and the Python `MultiLabelSegmentation(image)` constructor stay in
     * lockstep. A future change to the default setup edits one location.
     *
     * Each step is best-effort: a mitk::Exception from any step is logged via
     * MITK_WARN and swallowed (a non-mitk std::exception still propagates).
     * Callers that want explicit control over the individual
     * steps should call SegSourceImageRelationRule::Connect and the
     * DICOMSegmentationPropertyHelper::InheritXxxFromSource functions
     * directly instead.
     *
     * \pre seg and source must be valid pointers.
     */
    MITKMULTILABEL_EXPORT void SetupDerivedSegmentation(MultiLabelSegmentation* seg,
                                                        const Image* source);

    /**
     * \brief This function creates and returns a new label. The label is automatically assigned an
     *        unused generic label name, depending on existing label names in all label sets of the
     *        given label set image.
     *        The color of the label is selected from the MULTILABEL lookup table, following the same
     *        rules of the naming to likely chose a unique color.
     *
     * \param labelSetImage   The label set image that the new label is added to
     * \param namePrefix      The prefix of the label name that is prepended by a sequential number
     * \param hideIDIfUnique Indicates if the ID suffix should be added if the label name prefix would be already unique.
     * true: only add if not unique; false: add always.
     *
     * \return                The new label.
     */
    MITKMULTILABEL_EXPORT Label::Pointer CreateNewLabel(const MultiLabelSegmentation* labelSetImage, const std::string& namePrefix = "Label", bool hideIDIfUnique = false);

    /**
     * \brief The color in which segmentation tools draw their previews.
     */
    MITKMULTILABEL_EXPORT mitk::Color GetPreviewColor();

    /**
     * \brief Suggests the next color from the MULTILABEL color scheme, given the colors already in use.
     *
     *        This is the color-selection used by CreateNewLabel, exposed so the same scheme can be
     *        applied outside of a MultiLabelSegmentation (e.g. to assign distinct colors to several
     *        binary mask nodes). The first color of an otherwise empty set is palette index 0; every
     *        subsequent color is the candidate (curated palette first, then generated colors) whose
     *        nearest distance in CIE Lab space to the in-use colors, the reserved black background
     *        and the reserved preview color (see GetPreviewColor()) is the largest.
     *
     * \param usedColors The colors already in use. The black background and the preview color are
     *                    always reserved implicitly and must not be included.
     *
     * \return           The suggested color.
     */
    MITKMULTILABEL_EXPORT mitk::Color SuggestNewLabelColor(const std::vector<mitk::Color>& usedColors);

    /**
     * \brief Gives a label the color and the coding of the label class it joins.
     *
     *        A label class consists of the labels with the same name in a group. The label takes the
     *        color and the DICOM codes (anatomic region, primary anatomic structure, segmented property
     *        category and type) of the class's label with the lowest value, so that all instances of a
     *        class look and are coded alike. Everything else stays the label's own, e.g. visibility,
     *        lock, opacity, description and tracking ID. The label itself does not have to be part of
     *        the segmentation yet.
     *
     * \param label         The label that has got the name of the class.
     * \param segmentation  The segmentation that contains the class.
     * \param groupID       The group of the class.
     * \param ignoredLabels Labels that do not count as members of the class, e.g. the ones renamed
     *                      together with the label.
     *
     * \return True if the group has a class of that name and the label took over its properties.
     */
    MITKMULTILABEL_EXPORT bool ApplyLabelClassProperties(Label* label, const MultiLabelSegmentation* segmentation,
      MultiLabelSegmentation::GroupIndexType groupID, const MultiLabelSegmentation::LabelValueVectorType& ignoredLabels = {});

    using GroupIDToLabelValueMapType = std::map<mitk::MultiLabelSegmentation::GroupIndexType, MultiLabelSegmentation::LabelValueVectorType>;
    MITKMULTILABEL_EXPORT GroupIDToLabelValueMapType SplitLabelValuesByGroup(const MultiLabelSegmentation* labelSetImage, const MultiLabelSegmentation::LabelValueVectorType& labelValues);

    using LabelClassNameToLabelValueMapType = std::map<std::string, MultiLabelSegmentation::LabelValueVectorType>;
    MITKMULTILABEL_EXPORT LabelClassNameToLabelValueMapType SplitLabelValuesByClassName(const MultiLabelSegmentation* labelSetImage, MultiLabelSegmentation::GroupIndexType groupID);
    MITKMULTILABEL_EXPORT LabelClassNameToLabelValueMapType SplitLabelValuesByClassName(const MultiLabelSegmentation* labelSetImage, MultiLabelSegmentation::GroupIndexType groupID, const MultiLabelSegmentation::LabelValueVectorType& labelValues);

    /** Type that represents the mapping from a source group id to relevant target group ids (first map) and then to mapping to respective
    label value mapping vectors for each target group id (inner/second map).*/
    using SourceToTargetGroupIDToLabelValueMappingMapType = std::map<MultiLabelSegmentation::GroupIndexType, std::map<MultiLabelSegmentation::GroupIndexType, LabelValueMappingVector> >;
    /** Helper function that takes a label mapping vector and deduces which group ids are needed in the source segmentation and target segmentation to conduct a mapping of pixel values.
    The result is e.g. used by TransferLabelContent.*/
    MITKMULTILABEL_EXPORT SourceToTargetGroupIDToLabelValueMappingMapType SplitLabelValueMappingBySourceAndTargetGroup(const MultiLabelSegmentation* sourceSeg, const MultiLabelSegmentation* targetSeg, const LabelValueMappingVector& labelMapping);

    MITKMULTILABEL_EXPORT std::string CreateDisplayGroupName(const MultiLabelSegmentation* labelSetImage, MultiLabelSegmentation::GroupIndexType groupID);

    /** Helper that creates the human readable display name for a label. If label segmentation image is not null, the function will also check
    * if the label is the only label with its name in the segmentation. If not, the tracking ID will be added in square brackets to the display
    * name.
    */
    MITKMULTILABEL_EXPORT std::string CreateDisplayLabelName(const MultiLabelSegmentation* labelSetImage, const Label* label);

    /** Helper that creates a HTML string that contains the display name and a square glyph with the color of the label.
    */
    MITKMULTILABEL_EXPORT std::string CreateHTMLLabelName(const Label* label, const MultiLabelSegmentation* segmentation = nullptr);

    /** Helper that creates a HTML string that contains the detailed information of the label as html content.
    * If the segmentation instance is provided, also the group information will be printed if the segmentation has more then one group and
    * contains the label.
    */
    MITKMULTILABEL_EXPORT std::string CreateHTMLLabelDetails(const mitk::Label* label, const MultiLabelSegmentation* segmentation = nullptr);

    /**
     * \brief Splits the content of a label into its connected components.
     *
     * The label keeps its largest component. Every further component moves to a new instance of the
     * label in the same group: a clone with the same name and color, but without center of mass and
     * without DICOM tracking ID and UID, because these identify a single finding. Voxels connect via
     * faces, edges and corners (26-neighborhood). No voxel is added or removed. Locks are not regarded:
     * a locked label is split as well, and the new instances are locked like it.
     *
     * \param segmentation The segmentation of the label.
     * \param labelValue The value of the label that should be split.
     * \param t The time step whose content is split; the content of other time steps stays with the
     * label. A segmentation with a single time step serves every time step.
     * \return The value of the label followed by the values of the new instances, ordered by voxel
     * count, largest first; components of equal size keep the order of their first voxels in the
     * image. Only the label value if it has at most one component at the time step.
     * \pre segmentation must not be null.
     * \pre labelValue must exist.
     * \pre t must be a valid time step.
     * \throw LabelValuesExhaustedException if the segmentation cannot hold the new instances.
     */
    MITKMULTILABEL_EXPORT MultiLabelSegmentation::LabelValueVectorType SplitLabelIntoConnectedComponents(MultiLabelSegmentation* segmentation,
      MultiLabelSegmentation::LabelValueType labelValue, TimeStepType t);

  } // namespace LabelSetImageHelper
} // namespace mitk

#endif
