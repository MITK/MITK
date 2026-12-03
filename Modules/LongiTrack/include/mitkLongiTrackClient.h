/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef mitkLongiTrackClient_h
#define mitkLongiTrackClient_h

#include <mitkFileSystem.h>
#include <mitkPipPackageInfo.h>
#include <mitkPythonWorker.h>

#include <MitkLongiTrackExports.h>

#include <string>
#include <vector>

namespace mitk::LongiTrack
{
  /** \brief Name of the virtual environment that holds the backend client. */
  inline constexpr const char* CLIENT_VENV_NAME = "LongiTrack";

  /** \brief A package of the client's environment, pinned to one revision. */
  struct ClientPackage
  {
    /** \brief The distribution name, as pip reports it. */
    std::string Distribution;

    /** \brief The archive this build installs it from. */
    std::string Url;

    bool WithoutDependencies = false;
  };

  /** \brief The packages of the client's environment.
   *
   * The client, BackendClient, ships only in the package of the LongiTrack
   * napari plugin. It is installed without its dependencies, which keeps
   * napari and Qt out of the environment; the client needs nothing beyond
   * longitrack-backend.
   */
  MITKLONGITRACK_EXPORT std::vector<ClientPackage> GetClientPackages();

  /** \brief What to install into a new client environment. */
  MITKLONGITRACK_EXPORT PipInstallSpec BuildClientInstallSpec();

  /** \brief The interpreter of the client's environment; empty if there is none. */
  MITKLONGITRACK_EXPORT fs::path GetClientPython();

  /** \brief Where the client's package keeps its cache folders: inside the
   *  environment, so they go with it. */
  MITKLONGITRACK_EXPORT fs::path GetClientCacheFolder();

  enum class ClientState
  {
    NotInstalled,
    /** \brief The environment exists, but the client cannot be imported. */
    Unusable,
    /** \brief Installed from other revisions than this build pins. */
    Outdated,
    Installed
  };

  struct ClientStatus
  {
    ClientState State = ClientState::NotInstalled;

    /** \brief Why the client is unusable or outdated; empty otherwise. */
    std::string Details;
  };

  /** \brief Checks the client's environment.
   *
   * Runs a worker on the environment's interpreter, which imports the client
   * and reads where pip installed each package from, and ends it before
   * returning, so that the environment is not in use afterwards. Takes about
   * a second; call it off the UI thread. Does not throw: a check that fails
   * gives ClientState::Unusable, with the reason in Details.
   */
  MITKLONGITRACK_EXPORT ClientStatus CheckClient();

  /** \brief Checks the environment of the given interpreter; does not throw, as CheckClient() does not.
   *
   * \param python The environment's interpreter; empty means not installed.
   * \param cacheFolder Where the client's package creates its cache folders.
   * \param extraModules Run before the check, e.g. a stand-in for the client in tests.
   */
  MITKLONGITRACK_EXPORT ClientStatus CheckClient(const fs::path& python, const fs::path& cacheFolder,
    const std::vector<PythonWorker::Module>& extraModules = {});
}

#endif
