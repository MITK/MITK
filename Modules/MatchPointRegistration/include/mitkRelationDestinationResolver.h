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
    /** \brief The destination's UID: its Identifiable UID from the ID layer, else the data.UID of the legacy layer. */
    std::string dataUID;
    /** \brief The destination's SOP Instance UIDs from the DICOM data layer, each once. */
    std::vector<std::string> sopInstanceUIDs;
    /** \brief The destination's Series Instance UID as the registration relation rules keep it. */
    std::string seriesInstanceUID;
  };

  /** \brief The node a relation of a source points to, as found in a data storage. */
  struct RelationDestination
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
  };

  /**
   * \brief Find the node that a relation of the source points to.
   *
   * Checks every node of the storage whose data qualifies as destination of the rule, except the
   * source itself. Nodes related on the ID layer decide over nodes related only on the DICOM data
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
}

#endif
