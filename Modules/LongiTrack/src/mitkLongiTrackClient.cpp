/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackClient.h>

#include "mitkLongiTrackErrorMessage.h"
#include "mitkLongiTrackWorkerModule.h"

#include <mitkExceptionMacro.h>
#include <mitkLongiTrackExceptions.h>
#include <mitkPythonHelper.h>

#include <usGetModuleContext.h>
#include <usModule.h>
#include <usModuleContext.h>
#include <usModuleResource.h>
#include <usModuleResourceStream.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace
{
  bool IsAsciiLetterOrDigit(char c)
  {
    return ('A' <= c && c <= 'Z') || ('a' <= c && c <= 'z') || ('0' <= c && c <= '9');
  }

  /** The client's interpreter and cache folder; finding the environment can fail, e.g. on a folder the user may
   *  not list. */
  std::pair<fs::path, fs::path> FindClient()
  {
    try
    {
      return { mitk::LongiTrack::GetClientPython(), mitk::LongiTrack::GetClientCacheFolder() };
    }
    catch (const std::exception& e)
    {
      mitkThrowException(mitk::LongiTrack::Exception) << mitk::LongiTrack::ToMessage(e);
    }
  }

  /** Runs one function of the worker module in a worker of its own and reads its result. What the function raised
   *  comes through as PythonWorkerError, for the caller to map; anything else becomes Exception. */
  template <typename Read>
  auto CallKeyTooling(const fs::path& python, const std::vector<mitk::PythonWorker::Module>& extraModules,
    const std::string& function, const nlohmann::json& params, Read read)
  {
    if (python.empty())
      mitkThrowException(mitk::LongiTrack::Exception) << "The LongiTrack client is not installed.";

    try
    {
      auto modules = extraModules;
      modules.push_back(mitk::LongiTrack::ReadWorkerModule());

      mitk::PythonWorker worker(python, modules, "LongiTrack key tooling");
      return read(worker.Call("longitrack_worker." + function, params));
    }
    catch (const mitk::PythonWorkerError&)
    {
      throw;
    }
    catch (const std::exception& e)
    {
      mitkThrowException(mitk::LongiTrack::Exception) << mitk::LongiTrack::ToMessage(e);
    }
  }
}

mitk::PythonWorker::Module mitk::LongiTrack::ReadWorkerModule()
{
  const std::string resourcePath = "Python/longitrack_worker.py";
  auto resource = us::GetModuleContext()->GetModule()->GetResource(resourcePath);

  if (!resource.IsValid())
    mitkThrow() << "The resource " << resourcePath << " could not be found.";

  us::ModuleResourceStream stream(resource);

  std::ostringstream source;
  source << stream.rdbuf();

  return { "longitrack_worker", source.str() };
}

std::string mitk::LongiTrack::ToUtf8(const fs::path& path)
{
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

fs::path mitk::LongiTrack::FromUtf8(const std::string& text)
{
  return fs::path(std::u8string(text.begin(), text.end()));
}

std::vector<mitk::LongiTrack::ClientPackage> mitk::LongiTrack::GetClientPackages()
{
  // When the backend's revision changes, check by hand that its server still
  // reads MITK's scan files as SimpleITK does, since MITK's points are voxel
  // indices into them. In the server's environment,
  // longitrack_backend.scan_io.read_scan(file) must give the array of
  // SimpleITK's GetArrayFromImage(ReadImage(file)) as (1, z, y, x), and its
  // "sitk_stuff" property the image's origin, spacing and direction. Any
  // .nrrd in a "mitk-LongiTrack-" folder of the temp directory serves while a
  // case is open. The server reads scans with LongiSeg, which the backend pins
  // only in its "gpu" extra. MITK installs no extras, so the pin binds only a
  // server installed with that extra; any other server brings its own
  // LongiSeg and can change this, too.
  return {
    { "longitrack-backend", "https://github.com/MIC-DKFZ/LongiTrack-backend/archive/b197cad.zip", false },
    { "longitrack-napari", "https://github.com/MIC-DKFZ/LongiTrack-napari/archive/0ee1042.zip", true }
  };
}

mitk::PipInstallSpec mitk::LongiTrack::BuildClientInstallSpec()
{
  PipInstallSpec spec;
  spec.name = "LongiTrack client";
  spec.venvName = CLIENT_VENV_NAME;
  spec.upgradePipFirst = true;

  // The backend package comes first: it brings what the client needs, and
  // the client's package is installed without dependencies.
  for (const auto& package : GetClientPackages())
  {
    PipInstallGroup group;
    group.requirements = { package.Distribution + " @ " + package.Url };

    if (package.WithoutDependencies)
      group.extraPipArgs = { "--no-deps" };

    spec.groups.push_back(group);
  }

  return spec;
}

fs::path mitk::LongiTrack::GetClientPython()
{
  return PythonHelper::GetVirtualEnvExecutablePath(CLIENT_VENV_NAME);
}

fs::path mitk::LongiTrack::GetClientCacheFolder()
{
  const auto environment = PythonHelper::GetVirtualEnvPath(CLIENT_VENV_NAME);
  return environment.empty() ? environment : environment / "longitrack-cache";
}

mitk::LongiTrack::ClientStatus mitk::LongiTrack::CheckClient()
{
  // Finding the environment can fail as well, e.g. on a folder the user may not list.
  try
  {
    return CheckClient(GetClientPython(), GetClientCacheFolder());
  }
  catch (const std::exception& e)
  {
    return { ClientState::Unusable, ToMessage(e) };
  }
}

mitk::LongiTrack::ClientStatus mitk::LongiTrack::CheckClient(const fs::path& python, const fs::path& cacheFolder,
  const std::vector<PythonWorker::Module>& extraModules)
{
  if (python.empty())
    return { ClientState::NotInstalled, {} };

  const auto packages = GetClientPackages();

  auto distributions = nlohmann::json::array();
  for (const auto& package : packages)
    distributions.push_back(package.Distribution);

  // A report the check cannot read, e.g. from a damaged environment, makes the client unusable as well.
  try
  {
    auto modules = extraModules;
    modules.push_back(ReadWorkerModule());

    PythonWorker worker(python, modules, "LongiTrack client check");
    const auto report = worker.Call("longitrack_worker.check_install", { { "distributions", distributions }, { "cache", ToUtf8(cacheFolder) } });

    if (const auto& error = report.at("import_error"); !error.is_null())
      return { ClientState::Unusable, error.get<std::string>() };

    std::ostringstream differences;

    for (const auto& package : packages)
    {
      const auto& installed = report.at("packages").at(package.Distribution);

      if (installed.is_null())
        return { ClientState::Unusable, package.Distribution + " is not installed." };

      const auto& url = installed.at("url");
      if (url.is_null() || url.get<std::string>() != package.Url)
      {
        differences << (differences.tellp() > 0 ? "\n" : "") << package.Distribution << " is installed from "
          << (url.is_null() ? std::string("an unknown source") : url.get<std::string>()) << ", this version of MITK uses "
          << package.Url << ".";
      }
    }

    if (differences.tellp() > 0)
      return { ClientState::Outdated, differences.str() };

    return { ClientState::Installed, {} };
  }
  catch (const std::exception& e)
  {
    return { ClientState::Unusable, ToMessage(e) };
  }
}

std::optional<std::string> mitk::LongiTrack::GetRemoteIdentityNameProblem(const std::string& name)
{
  if (name.empty())
    return "A key name cannot be empty.";

  const auto allowed = [](char c) { return IsAsciiLetterOrDigit(c) || '.' == c || '_' == c || '-' == c; };
  if (!std::all_of(name.begin(), name.end(), allowed))
    return "A key name can contain only the letters A to Z, digits, dots, underscores and hyphens.";

  if (!IsAsciiLetterOrDigit(name.front()) || !IsAsciiLetterOrDigit(name.back()))
    return "A key name has to start and end with a letter or a digit.";

  std::string upper = name;
  std::transform(upper.begin(), upper.end(), upper.begin(),
    [](char c) { return 'a' <= c && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });

  // The tooling names the public key "<name>.pub", so the private key would get a public key's name and take the
  // public key file of the key named without it.
  if (upper.ends_with(".PUB"))
    return "A key name cannot end in .pub: that is the name of a public key file.";

  const auto stem = upper.substr(0, upper.find('.'));
  const bool numbered = 4 == stem.size() && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
    '0' <= stem.back() && stem.back() <= '9';

  if (numbered || "CON" == stem || "PRN" == stem || "AUX" == stem || "NUL" == stem)
    return "Windows reserves the name " + name.substr(0, stem.size()) + " for a device, even with an extension.";

  return std::nullopt;
}

mitk::LongiTrack::RemoteIdentity mitk::LongiTrack::CreateRemoteIdentity(const std::string& name, bool replace)
{
  const auto [python, cacheFolder] = FindClient();
  return CreateRemoteIdentity(python, cacheFolder, name, replace);
}

mitk::LongiTrack::RemoteIdentity mitk::LongiTrack::CreateRemoteIdentity(const fs::path& python,
  const fs::path& cacheFolder, const std::string& name, bool replace, const std::vector<PythonWorker::Module>& extraModules)
{
  if (const auto problem = GetRemoteIdentityNameProblem(name))
    mitkThrowException(Exception) << *problem;

  try
  {
    return CallKeyTooling(python, extraModules, "create_identity",
      { { "name", name }, { "force", replace }, { "cache", ToUtf8(cacheFolder) } },
      [](const nlohmann::json& result)
      {
        return RemoteIdentity{ FromUtf8(result.at("private").get<std::string>()),
          FromUtf8(result.at("public").get<std::string>()), result.at("fingerprint").get<std::string>() };
      });
  }
  catch (const PythonWorkerError& e)
  {
    if ("FileExistsError" == e.GetPythonType())
      mitkThrowException(RemoteIdentityExistsException) << GetUserMessage(e);

    if ("ValueError" == e.GetPythonType())
      mitkThrowException(Exception) << GetUserMessage(e);

    ThrowClientFailure(e);
  }
}

fs::path mitk::LongiTrack::GetRemoteIdentityFolder()
{
  const auto [python, cacheFolder] = FindClient();
  return GetRemoteIdentityFolder(python, cacheFolder);
}

fs::path mitk::LongiTrack::GetRemoteIdentityFolder(const fs::path& python, const fs::path& cacheFolder,
  const std::vector<PythonWorker::Module>& extraModules)
{
  try
  {
    return CallKeyTooling(python, extraModules, "identity_folder", { { "cache", ToUtf8(cacheFolder) } },
      [](const nlohmann::json& result) { return FromUtf8(result.get<std::string>()); });
  }
  catch (const PythonWorkerError& e)
  {
    ThrowClientFailure(e);
  }
}

std::string mitk::LongiTrack::ReadPublicKey(const fs::path& publicKeyFile)
{
  std::ifstream file(publicKeyFile, std::ios::binary);
  if (!file)
    mitkThrowException(Exception) << "Cannot read " << ToUtf8(publicKeyFile) << ".";

  std::string key{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
  key.erase(key.find_last_not_of(" \t\r\n\v\f") + 1);

  if (!key.starts_with("ssh-ed25519 "))
  {
    mitkThrowException(Exception) << ToUtf8(publicKeyFile) << " is no Ed25519 public key. The backend accepts only "
      "Ed25519 keys.";
  }

  return key;
}
