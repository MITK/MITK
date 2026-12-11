/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkRelationDestinationResolver_h
#define mitkRelationDestinationResolver_h

#include <mitkDataNode.h>
#include <mitkPropertyRelationRuleBase.h>

#include <MitkMatchPointRegistrationExports.h>

#include <string>
#include <vector>

namespace mitk
{
  class DataStorage;

  /** \brief The layer on which a relation to a destination was found. */
  enum class RelationLayer
  {
    Complete, /**< ID layer and DICOM data layer. */
    ID,       /**< ID layer only. */
    Data,     /**< DICOM data layer only. */
    Legacy    /**< Only the deprecated MatchPoint relation properties. */
  };

  /** \brief What a relation stores about its destination; fields are empty where nothing is stored. */
  struct RelationReference
  {
    /**
     * \brief The destination's UID: its Identifiable UID from the ID layer, else the value of the legacy layer, which
     *        is the destination's data.UID, or the registration UID for MappingRegistrationRelationRule.
     */
    std::string dataUID;
    /** \brief The destination's SOP Instance UIDs from the DICOM data layer, each once. */
    std::vector<std::string> sopInstanceUIDs;
    /** \brief The destination's Series Instance UID as the registration relation rules keep it. */
    std::string seriesInstanceUID;
  };

  /** \brief The node a relation of a source points to, as found in a data storage. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT RelationDestination
  {
    enum class Status
    {
      NoRelation, /**< The source has no relation of the rule. */
      Resolved,   /**< One node matches; see node and layer. */
      Ambiguous,  /**< Several nodes match on the deciding layer; see candidates. */
      Unresolved  /**< No node of the data storage matches; see reference. */
    };

    Status status = Status::NoRelation;
    DataNode::Pointer node;
    RelationLayer layer = RelationLayer::ID;
    std::vector<DataNode::Pointer> candidates;
    RelationReference reference;

    /** \brief Whether the relation points to the node, also as one of the candidates of an ambiguous relation. */
    bool Refers(const DataNode* other) const;
  };

  /**
   * \brief Find the node that a relation of the source points to.
   *
   * Checks every node of the storage whose data qualifies as destination of the rule, except the
   * source itself and, for a registration as source, data mapped with that registration: a refined
   * result is a clone of its input with the input's DICOM identity, but lives in the target space.
   * Nodes related on the ID layer decide over nodes related only on the DICOM data
   * layer, which decide over nodes related only on the legacy layer of the registration relation
   * rules (mitkRegistrationRelationRules.h). Several nodes on the deciding layer make the result
   * ambiguous; this happens on the data layers, e.g. for clones that share their DICOM UIDs or
   * their data.UID. The reference describes the source's first relation of the rule.
   *
   * \param[in] rule A concrete rule.
   * \param[in] source The source of the relation, as data or as its node.
   * \param[in] storage The data storage to search.
   * \throw mitk::Exception if source is nullptr.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT RelationDestination ResolveRelationDestination(
    const PropertyRelationRuleBase& rule, const IPropertyProvider* source, const DataStorage& storage);

  /** \brief A node whose relation of a rule points to a given destination. */
  struct RelationSource
  {
    DataNode::Pointer node;
    /** \brief The layer on which the source relates to the destination. */
    RelationLayer layer = RelationLayer::ID;
    /** \brief Whether the source's relation matches other nodes as well as the destination. */
    bool ambiguous = false;
  };

  /**
   * \brief Find the nodes whose relation of the rule points to the destination.
   *
   * A node counts if ResolveRelationDestination() for it gives the destination, or names it among the
   * candidates of an ambiguous relation. A node whose relation matches the destination on a layer
   * that another node decides over does not count, so both directions agree.
   *
   * \param[in] rule A concrete rule.
   * \param[in] destination A node of the storage.
   * \param[in] storage The data storage to search.
   * \return The sources in no particular order; empty if the destination's data is no destination
   *         candidate of the rule.
   * \throw mitk::Exception if destination is nullptr.
   */
  MITKMATCHPOINTREGISTRATION_EXPORT std::vector<RelationSource> FindRelationSources(
    const PropertyRelationRuleBase& rule, const DataNode* destination, const DataStorage& storage);
}

#endif
