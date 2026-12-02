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
#include <mitkPythonHelper.h>

#include <usGetModuleContext.h>
#include <usModule.h>
#include <usModuleContext.h>
#include <usModuleResource.h>
#include <usModuleResourceStream.h>

#include <nlohmann/json.hpp>

#include <sstream>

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
