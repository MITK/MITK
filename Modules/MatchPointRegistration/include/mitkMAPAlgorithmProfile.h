/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMAPAlgorithmProfile_h
#define mitkMAPAlgorithmProfile_h

#include <mapRegistrationAlgorithmBase.h>
#include <mapUID.h>

#include <optional>
#include <string>
#include <vector>

#include <MitkMatchPointRegistrationExports.h>

namespace mitk
{
  /**
   * \brief The identity of a registration algorithm and the profile its deployment states.
   *
   * MatchPoint keeps every profile entry as a list of values. A list is empty if the profile
   * lacks the entry.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT MAPAlgorithmProfile
  {
    /** \brief "namespace::name::version": the UID without its build tag, which changes with every build. */
    std::string m_Id;
    std::string m_Namespace;
    std::string m_Name;
    std::string m_Version;
    std::string m_BuildTag;

    std::string m_Description;
    std::vector<std::string> m_Contact;
    std::optional<std::string> m_Terms;
    std::vector<std::string> m_Citation;

    std::vector<std::string> m_DataType;
    std::vector<std::string> m_ComputationStyle;
    /**
     * \brief True if the profile states that the algorithm is deterministic, else nothing: the
     *        profile entry is a flag, so its absence does not mean the opposite.
     */
    std::optional<bool> m_Deterministic;
    std::vector<std::string> m_ResolutionStyle;
    std::optional<unsigned int> m_MovingDimensions;
    std::vector<std::string> m_MovingModality;
    std::optional<unsigned int> m_TargetDimensions;
    std::vector<std::string> m_TargetModality;
    std::vector<std::string> m_Subject;
    std::vector<std::string> m_Object;
    std::vector<std::string> m_TransformModel;
    std::vector<std::string> m_TransformDomain;
    std::vector<std::string> m_Metric;
    std::vector<std::string> m_Optimization;
    std::vector<std::string> m_Keywords;

    /**
     * \brief The profile of an algorithm from its UID and profile string, as a deployment DLL
     *        states them.
     *
     * An empty or invalid profile string gives a profile with identity only.
     */
    static MAPAlgorithmProfile Parse(const ::map::algorithm::UID& uid, const std::string& profile);

    /** \brief The id of an algorithm UID: "namespace::name::version". */
    static std::string GetId(const ::map::algorithm::UID& uid);
  };

  /**
   * \brief The parts of an algorithm UID that a registration stores as text,
   *        "namespace::name::version::build tag", as MatchPoint's UID::toStr() writes it.
   *
   * Also takes the shorter texts that registrations not computed by an algorithm store, like
   * "org.mitk::manual_registration".
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT MAPAlgorithmUIDText
  {
    /** \brief "namespace::name::version" as MAPAlgorithmProfile::GetId() gives it, or the whole text if it has fewer parts. */
    std::string m_Id;
    /** \brief Empty if the text has a name only. */
    std::string m_Namespace;
    std::string m_Name;
    /** \brief Empty if the text has none. */
    std::string m_Version;
    /** \brief Empty if the text has none. */
    std::string m_BuildTag;

    /** \throw mitk::Exception if the text is empty. */
    static MAPAlgorithmUIDText Parse(const std::string& text);
  };

  /**
   * \brief Selects registration algorithms by their profiles. Criteria that are not set match
   *        every profile; text comparisons ignore case.
   */
  struct MITKMATCHPOINTREGISTRATION_EXPORT MAPAlgorithmFilter
  {
    /** \brief The kinds of data an algorithm registers. */
    enum class DataType
    {
      Image,
      PointSet
    };

    /** \brief The profile's data types contain this kind. */
    std::optional<DataType> m_DataType;
    /** \brief The profile's transform models contain this value, like "rigid" or "deformable". */
    std::optional<std::string> m_TransformModel;
    /** \brief Moving and target dimensions both equal this. */
    std::optional<unsigned int> m_Dimension;
    /** \brief The moving or the target modalities contain this value, or allow any modality. */
    std::optional<std::string> m_Modality;
    /** \brief A keyword equals this. */
    std::optional<std::string> m_Keyword;
    /** \brief The name, the description or a keyword contains this text. */
    std::optional<std::string> m_Search;

    bool Matches(const MAPAlgorithmProfile& profile) const;
  };

  /** \brief What an algorithm instance can do, as far as runs and their monitoring concern. */
  struct MITKMATCHPOINTREGISTRATION_EXPORT MAPAlgorithmCapabilities
  {
    struct Iterative
    {
      /**
       * \brief The maximum number of iterations, of the current resolution level for
       *        multi-resolution algorithms; nothing if the algorithm does not know it.
       */
      std::optional<unsigned long> m_MaxIterations;
    };

    struct MultiResolution
    {
      unsigned int m_Levels = 0;
      /** \brief Per level, the scaling factor per dimension. */
      std::vector<std::vector<unsigned int>> m_MovingSchedule;
      std::vector<std::vector<unsigned int>> m_TargetSchedule;
    };

    bool m_ImageInput = false;
    bool m_PointSetInput = false;
    bool m_Masks = false;
    /** \brief Whether a run can be stopped; only then it can be cancelled. */
    bool m_Stoppable = false;
    /** \brief Nothing if the algorithm does not iterate. */
    std::optional<Iterative> m_Iterative;
    /** \brief Nothing for single-resolution algorithms. */
    std::optional<MultiResolution> m_MultiResolution;

    static MAPAlgorithmCapabilities Get(const ::map::algorithm::RegistrationAlgorithmBase& algorithm);
  };
}

#endif
