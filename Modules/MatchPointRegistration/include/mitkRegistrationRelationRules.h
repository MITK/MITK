/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRegistrationRelationRules_h
#define mitkRegistrationRelationRules_h

#include <mitkSourceImageRelationRule.h>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief Prefix of the relation UIDs under which the registration relation rules report a
   *        relation found only on their legacy layer.
   *
   * The key of the legacy property that holds the relation follows the prefix.
   */
  const char* const RegistrationLegacyRelationUIDPrefix = "matchpoint.legacy.";

  /**
   * \brief Names below MITK.Relations.\<instanceID\> of the properties in which
   *        RegistrationDataRelationRuleBase keeps the destination's Series Instance UID,
   *        Frame of Reference UID and Study Instance UID.
   */
  const char* const RelationPropSourceSeriesInstanceUID = "SourceSeriesInstanceUID";
  const char* const RelationPropSourceFrameOfReferenceUID = "SourceFrameOfReferenceUID";
  const char* const RelationPropSourceStudyInstanceUID = "SourceStudyInstanceUID";

  /**
   * \brief Base of the rules that relate registrations and mapped data to the data they were
   *        computed from or mapped from.
   *
   * The rules use three layers:
   * - The ID layer of PropertyRelationRuleBase.
   * - The DICOM data layer of SourceImageRelationRule (a Source Image Sequence item with the
   *   destination's SOP Instance and SOP Class UIDs and the rule's purpose), plus the
   *   destination's Series Instance UID, Frame of Reference UID and Study Instance UID, kept
   *   with the relation's ID layer (RelationPropSourceSeriesInstanceUID and its siblings) and
   *   removed only with it. Together they are what a DICOM (Deformable) Spatial Registration
   *   object needs to reference its data. Destinations without SOP Instance UID or SOP Class
   *   UID connect on the ID layer only. The three UIDs are kept wherever the destination has them, also when it lacks one of the SOP
   *   UIDs and so gets no Source Image Sequence item: such a relation connects on the ID layer
   *   only, but still names the series of its data when the data cannot be found.
   * - A legacy layer: a deprecated MatchPoint property on the source that holds the
   *   destination's data.UID (see mitkMatchPointPropertyTags.h). Connect does not write it. It
   *   counts only while the source has no ID-layer or DICOM-layer relation of the rule, so a
   *   relation kept on several layers counts once. Relations found there are reported under
   *   relation UIDs that start with RegistrationLegacyRelationUIDPrefix. Disconnecting a relation
   *   on the data layer removes the property, since a source has one relation per rule.
   *
   * Images, segmentations and point sets qualify as destinations.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT RegistrationDataRelationRuleBase : public SourceImageRelationRule
  {
  public:
    mitkClassMacro(RegistrationDataRelationRuleBase, SourceImageRelationRule);

    /**
     * \brief Connect a source to a destination of the rule.
     *
     * Hides SourceImageRelationRule::Connect(Image*, const Image*), which neither takes
     * registrations, segmentations and point sets nor checks candidacy. The source is data, not
     * its node: readers find the relations of a node on its data.
     *
     * \return The UID of the relation.
     * \throw mitk::Exception if source or destination is no candidate of the rule.
     */
    RelationUIDType Connect(BaseData* source, const IPropertyProvider* destination) const;

    /** \brief Images, segmentations and point sets qualify as destination. */
    bool IsDestinationCandidate(const IPropertyProvider* owner) const override;

  protected:
    /**
     * \param[in] purposeTag Purpose of the rule; the rule ID is "SourceImageRelation <purposeTag>".
     * \param[in] displayName Human-readable name of the rule.
     * \param[in] sourceRole Human-readable role of the source.
     * \param[in] destinationRole Human-readable role of the destination.
     * \param[in] legacyPropertyKey Key of the deprecated property on the source that holds the
     *            destination's data.UID.
     */
    RegistrationDataRelationRuleBase(const RuleIDType& purposeTag,
                                     const std::string& displayName,
                                     const std::string& sourceRole,
                                     const std::string& destinationRole,
                                     const std::string& legacyPropertyKey);
    RegistrationDataRelationRuleBase(const RegistrationDataRelationRuleBase& other);
    ~RegistrationDataRelationRuleBase() override = default;

    DataRelationUIDVectorType GetRelationUIDs_DataLayer(const IPropertyProvider* source,
      const IPropertyProvider* destination, const InstanceIDVectorType& instances_IDLayer) const override;

    void Connect_datalayer(IPropertyOwner* source,
                           const IPropertyProvider* destination,
                           const InstanceIDType& instanceID) const override;

    void Disconnect_datalayer(IPropertyOwner* source, const RelationUIDType& relationUID) const override;

    std::vector<PropertyKeyPath> GetRelationPropertyPaths_DataLayer(const IPropertyProvider* source,
      const RelationUIDType& relationUID) const override;

  private:
    std::string m_LegacyPropertyKey;
  };

  /**
   * \brief Relation from a registration (source) to the data it was computed for as moving
   *        data (destination).
   *
   * Legacy layer: Prop_RegAlgMovingData.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT RegistrationMovingDataRelationRule : public RegistrationDataRelationRuleBase
  {
  public:
    mitkClassMacro(RegistrationMovingDataRelationRule, RegistrationDataRelationRuleBase);
    itkNewMacro(Self);

    /** \brief Registrations qualify as source. */
    bool IsSourceCandidate(const IPropertyProvider* owner) const override;

  protected:
    RegistrationMovingDataRelationRule();
    RegistrationMovingDataRelationRule(const RegistrationMovingDataRelationRule& other);
    ~RegistrationMovingDataRelationRule() override = default;

    mitkCloneMacro(Self);
  };

  /**
   * \brief Relation from a registration (source) to the data it was computed for as target
   *        data (destination).
   *
   * Legacy layer: Prop_RegAlgTargetData.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT RegistrationTargetDataRelationRule : public RegistrationDataRelationRuleBase
  {
  public:
    mitkClassMacro(RegistrationTargetDataRelationRule, RegistrationDataRelationRuleBase);
    itkNewMacro(Self);

    /** \brief Registrations qualify as source. */
    bool IsSourceCandidate(const IPropertyProvider* owner) const override;

  protected:
    RegistrationTargetDataRelationRule();
    RegistrationTargetDataRelationRule(const RegistrationTargetDataRelationRule& other);
    ~RegistrationTargetDataRelationRule() override = default;

    mitkCloneMacro(Self);
  };

  /**
   * \brief Relation from mapped data (source) to the data it was mapped from (destination).
   *
   * Legacy layer: Prop_MappingInputData.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT MappingInputRelationRule : public RegistrationDataRelationRuleBase
  {
  public:
    mitkClassMacro(MappingInputRelationRule, RegistrationDataRelationRuleBase);
    itkNewMacro(Self);

    /** \brief Images, segmentations and point sets qualify as source. */
    bool IsSourceCandidate(const IPropertyProvider* owner) const override;

  protected:
    MappingInputRelationRule();
    MappingInputRelationRule(const MappingInputRelationRule& other);
    ~MappingInputRelationRule() override = default;

    mitkCloneMacro(Self);
  };

  /**
   * \brief Relation from mapped data (source) to the registration it was mapped with
   *        (destination).
   *
   * ID layer and a legacy layer (Prop_RegUID on the source holds the registration's MatchPoint
   * registration UID), as described for RegistrationDataRelationRuleBase. No DICOM
   * layer: a registration has no SOP instance of its own. The rule derives from
   * PropertyRelationRuleBase directly, so abstract SourceImageRelationRule queries never take a
   * registration for a source image.
   */
  class MITKMATCHPOINTREGISTRATION_EXPORT MappingRegistrationRelationRule : public PropertyRelationRuleBase
  {
  public:
    mitkClassMacro(MappingRegistrationRelationRule, PropertyRelationRuleBase);
    itkNewMacro(Self);

    RuleIDType GetRuleID() const override;
    bool IsAbstract() const override;
    std::string GetDisplayName() const override;
    std::string GetSourceRoleName() const override;
    std::string GetDestinationRoleName() const override;

    /** \brief Images, segmentations and point sets qualify as source. */
    bool IsSourceCandidate(const IPropertyProvider* owner) const override;

    /** \brief Registrations qualify as destination. */
    bool IsDestinationCandidate(const IPropertyProvider* owner) const override;

    /**
     * \brief Connect mapped data to the registration it was mapped with.
     *
     * The source is data, not its node: readers find the relations of a node on its data.
     *
     * \return The UID of the relation.
     * \throw mitk::Exception if source or destination is no candidate of the rule.
     */
    RelationUIDType Connect(BaseData* source, const IPropertyProvider* destination) const;

  protected:
    MappingRegistrationRelationRule() = default;
    MappingRegistrationRelationRule(const MappingRegistrationRelationRule& other);
    ~MappingRegistrationRelationRule() override = default;

    DataRelationUIDVectorType GetRelationUIDs_DataLayer(const IPropertyProvider* source,
      const IPropertyProvider* destination, const InstanceIDVectorType& instances_IDLayer) const override;

    void Connect_datalayer(IPropertyOwner* source,
                           const IPropertyProvider* destination,
                           const InstanceIDType& instanceID) const override;

    void Disconnect_datalayer(IPropertyOwner* source, const RelationUIDType& relationUID) const override;

    std::vector<PropertyKeyPath> GetRelationPropertyPaths_DataLayer(const IPropertyProvider* source,
      const RelationUIDType& relationUID) const override;

    mitkCloneMacro(Self);
  };
}

#endif
