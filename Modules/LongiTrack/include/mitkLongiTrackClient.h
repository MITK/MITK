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

#include <optional>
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

  /** \brief A key the backend can know this workstation by, as the client's tooling created it. */
  struct RemoteIdentity
  {
    fs::path PrivateKeyFile;
    fs::path PublicKeyFile;

    /** \brief Hex SHA-256 of the raw public key. */
    std::string Fingerprint;
  };

  /** \brief Why CreateRemoteIdentity() refuses the name, as a sentence for the user; nullopt if it accepts it.
   *
   * The rule is the same on every platform: ASCII letters, digits, '.', '_' and '-', starting and ending with a
   * letter or digit; not ending in ".pub"; and no device name Windows reserves (CON, PRN, AUX, NUL, COM0-COM9,
   * LPT0-LPT9), in any case and with any extension. Starts no worker.
   */
  MITKLONGITRACK_EXPORT std::optional<std::string> GetRemoteIdentityNameProblem(const std::string& name);

  /** \brief Creates a key pair in the client tooling's identity folder.
   *
   * Runs a one-shot worker on the client's interpreter; call it off the UI thread.
   * \param name The private key file's name; the public key file gets ".pub" added.
   * \param replace Overwrites an existing key of that name.
   * \throw RemoteIdentityExistsException A key of that name exists and replace is false.
   * \throw Exception The name has a problem (GetRemoteIdentityNameProblem(), checked before any worker starts), the
   *   tooling refused it, the client is not installed, or the tooling failed. One type for these, since a caller
   *   that has to tell a name to fix apart asks GetRemoteIdentityNameProblem() first.
   */
  MITKLONGITRACK_EXPORT RemoteIdentity CreateRemoteIdentity(const std::string& name, bool replace);

  /** \brief Creates a key pair with the given interpreter's tooling; throws as CreateRemoteIdentity(name, replace) does.
   *
   * \param python The client environment's interpreter.
   * \param cacheFolder Where the backend package creates its cache folders on import.
   * \param name As for CreateRemoteIdentity(name, replace).
   * \param replace Overwrites an existing key of that name.
   * \param extraModules Run before the call, e.g. a stand-in for the tooling in tests.
   */
  MITKLONGITRACK_EXPORT RemoteIdentity CreateRemoteIdentity(const fs::path& python, const fs::path& cacheFolder,
    const std::string& name, bool replace, const std::vector<PythonWorker::Module>& extraModules = {});

  /** \brief The folder in which the client's tooling keeps keys by name.
   *
   * Runs a one-shot worker on the client's interpreter; call it off the UI thread.
   * \throw Exception The client is not installed or its tooling failed.
   */
  MITKLONGITRACK_EXPORT fs::path GetRemoteIdentityFolder();

  /** \brief The identity folder of the given interpreter's tooling; throws as GetRemoteIdentityFolder() does.
   *
   * \param python The client environment's interpreter.
   * \param cacheFolder Where the backend package creates its cache folders on import.
   * \param extraModules Run before the call, e.g. a stand-in for the tooling in tests.
   */
  MITKLONGITRACK_EXPORT fs::path GetRemoteIdentityFolder(const fs::path& python, const fs::path& cacheFolder,
    const std::vector<PythonWorker::Module>& extraModules = {});

  /** \brief The text of a public key file without trailing whitespace, for handing it to the backend's
   *  administrator. Starts no worker.
   *
   * The backend accepts only Ed25519 keys, and a single file of another type in its authorized-keys folder makes it
   * accept no client at all.
   * \param publicKeyFile E.g. RemoteIdentity::PublicKeyFile, or the ".pub" file next to a private key file.
   * \throw Exception The file cannot be read, or its text does not start with "ssh-ed25519 ".
   */
  MITKLONGITRACK_EXPORT std::string ReadPublicKey(const fs::path& publicKeyFile);
}

#endif
