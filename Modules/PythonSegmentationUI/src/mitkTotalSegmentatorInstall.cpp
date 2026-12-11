/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkTotalSegmentatorInstall.h>

#include <mitkTotalSegmentatorTool.h>
#include <mitkTorchInstall.h>

#include <utility>

namespace
{
  std::vector<mitk::PipInstallGroup> BuildGroups()
  {
    std::vector<mitk::PipInstallGroup> groups;

    groups.push_back(mitk::Torch::BuildInstallGroup());

    mitk::PipInstallGroup totalSegGroup;
    totalSegGroup.requirements = {
      std::string("TotalSegmentator==") + mitk::TotalSegmentator::REQUIRED_VERSION,
      std::string("nnunetv2==") + mitk::TotalSegmentator::NNUNETV2_VERSION
    };
    groups.push_back(std::move(totalSegGroup));

    return groups;
  }

  // TotalSegmentator sends anonymous usage statistics to its own server by
  // default. Opt out on behalf of the user right after install. set_config_key()
  // changes an existing config file only, which TotalSegmentator would create
  // at its first run, with the statistics enabled. Its notice that it sends them
  // would then be wrong. Optional: a failure leaves the default behavior.
  mitk::PostInstallStep DisableUsageStatsStep()
  {
    mitk::PostInstallStep step;
    step.displayName = "Disable usage statistics";
    step.pythonCode =
      "from totalsegmentator.config import setup_totalseg, set_config_key\n"
      "setup_totalseg()\n"
      "set_config_key('send_usage_stats', False)\n"
      "set_config_key('statistics_disclaimer_shown', True)\n";
    step.optional = true;
    return step;
  }
}

mitk::PipInstallSpec mitk::TotalSegmentator::BuildInstallSpec(const std::string& venvName)
{
  mitk::PipInstallSpec spec;
  spec.name = "TotalSegmentator";
  spec.venvName = venvName;
  spec.upgradePipFirst = true;
  spec.groups = BuildGroups();
  spec.postInstallSteps.push_back(DisableUsageStatsStep());

  return spec;
}
