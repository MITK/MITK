/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkMAPAlgorithmCatalog_h
#define mitkMAPAlgorithmCatalog_h

#include <mapDeploymentDLLDirectoryBrowser.h>
#include <mapDeploymentDLLHandle.h>
#include <mapDeploymentDLLInfo.h>
#include <mapRegistrationAlgorithmBase.h>
#include <mapUID.h>

#include <itkEventObject.h>

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <org_mitk_matchpoint_core_helper_Export.h>

namespace mitk
{
  class IPreferences;

  /**
   * \brief The registration algorithms MITK finds: the algorithm DLLs in the search locations
   *        that the MatchPoint page of the user's preferences defines.
   *
   * The catalogue scans on first use, again on first use after the search locations changed,
   * and when Scan() is called. Scanning loads and unloads every DLL in the search locations to
   * read its info, which runs the DLL's static initializers.
   *
   * Algorithms are identified by their id "namespace::name::version" (MAPAlgorithmProfile::GetId()),
   * their UID without the build tag, which changes with every build. If several DLLs provide the same id, the first
   * in search order is the one in use.
   *
   * All functions are thread-safe. The preferences are read only on the GUI thread: at
   * construction, by Scan() and when they change.
   */
  class MITK_MATCHPOINT_CORE_HELPER_EXPORT MAPAlgorithmCatalog
  {
  public:
    using DLLInfoType = ::map::deployment::DLLInfo;
    using DLLInfoListType = ::map::deployment::DLLDirectoryBrowser::DLLInfoListType;
    using AlgorithmType = ::map::algorithm::RegistrationAlgorithmBase;

    /** \brief An algorithm id and the DLLs that provide it, in search order. */
    struct MITK_MATCHPOINT_CORE_HELPER_EXPORT Entry
    {
      /** \brief "namespace::name::version", as MAPAlgorithmProfile::GetId() gives it. */
      std::string m_Id;

      /** \brief The DLLs that provide the id, in search order; never empty. The first is in use. */
      std::vector<DLLInfoType::ConstPointer> m_Builds;
    };

    /**
     * \brief The catalogue of the running application.
     * \throw mitk::Exception if the MatchPoint core helper plugin is not started.
     */
    static MAPAlgorithmCatalog& GetInstance();

    /** \brief Reads the search locations from the preferences. Call from the GUI thread. */
    MAPAlgorithmCatalog();
    ~MAPAlgorithmCatalog();

    MAPAlgorithmCatalog(const MAPAlgorithmCatalog&) = delete;
    MAPAlgorithmCatalog& operator=(const MAPAlgorithmCatalog&) = delete;

    /** \brief Reads the search locations from the preferences and scans them. Call from the GUI thread. */
    void Scan();

    /**
     * \brief All DLLs found, in search order, including several that provide the same id.
     *        Scans if needed.
     */
    DLLInfoListType GetDLLInfos();

    /** \brief The algorithms grouped by id, in the order their first DLL was found. Scans if needed. */
    std::vector<Entry> GetEntries();

    /**
     * \brief The entry of an id, or of a full UID, whose build tag is then ignored. Scans if needed.
     * \return The entry, or nothing if the catalogue has no algorithm of that id.
     */
    std::optional<Entry> FindEntry(const std::string& idOrUID);

    /**
     * \brief Instantiates the algorithm of the build in use of an entry.
     *
     * The DLL stays loaded as long as the catalogue exists, so that registrations made by the
     * algorithm stay valid; the catalogue lives until the MatchPoint core helper plugin stops.
     *
     * \throw mitk::Exception if the DLL cannot be loaded or gives no algorithm.
     */
    AlgorithmType::Pointer CreateAlgorithm(const Entry& entry);

    /**
     * \brief Why the last scan found no search location or could not inspect DLLs; empty if it could.
     *        Each error is also logged when the scan finds it.
     */
    std::vector<std::string> GetScanErrors() const;

    /** \brief Counts the scans; changes whenever the content of the catalogue may have changed. */
    unsigned long GetScanCount() const;

  private:
    using SearchLocationsType = std::vector<std::string>;

    static SearchLocationsType ReadSearchLocations(const IPreferences* preferences);

    void OnPreferencesChanged(const IPreferences* preferences);
    void ScanIfNeeded();
    void ScanLocked(const SearchLocationsType& locations);
    void AddScanError(const std::string& error);
    void OnInvalidDLL(const itk::Object* caller, const itk::EventObject& event);
    void OnValidDLL(const itk::Object* caller, const itk::EventObject& event);

    /** Guards everything but m_SearchLocations. Held during a scan; taken before m_LocationsMutex. */
    mutable std::mutex m_Mutex;
    /** Guards m_SearchLocations only, so that a change of the preferences does not wait for a scan. */
    std::mutex m_LocationsMutex;
    IPreferences* m_Preferences;
    SearchLocationsType m_SearchLocations;
    std::optional<SearchLocationsType> m_ScannedLocations;
    DLLInfoListType m_DLLInfos;
    std::vector<std::string> m_ScanErrors;
    unsigned long m_ScanCount;
    /** By library path; algorithms of a DLL a later scan no longer finds may still exist. */
    std::map<std::string, ::map::deployment::DLLHandle::Pointer> m_LoadedDLLs;
  };
}

#endif
