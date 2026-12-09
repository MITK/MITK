/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "mitkTestFixture.h"
#include "mitkTestingMacros.h"

#include "mitkMAPAlgorithmLoader.h"

#include <mitkIOUtil.h>

#include <mapDeploymentDLLAccess.h>

#include <filesystem>

/* A file that exists but is no library is not tested: Windows answers the attempt to
   load it with a "Bad Image" message box. */
class mitkMAPAlgorithmLoaderTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkMAPAlgorithmLoaderTestSuite);
  MITK_TEST(LoadMAPAlgorithm_MissingFile_Throws);
  CPPUNIT_TEST_SUITE_END();

private:
  std::string m_Directory;

public:
  void setUp() override
  {
    m_Directory = mitk::IOUtil::CreateTemporaryDirectory();
  }

  void tearDown() override
  {
    std::error_code error;
    std::filesystem::remove_all(m_Directory, error);
  }

  void LoadMAPAlgorithm_MissingFile_Throws()
  {
    const auto name = ::map::deployment::getDeploymentDLLMDRAPrefix() + "_Test" + ::map::deployment::getDeploymentDLLExtension();
    const auto path = (std::filesystem::path(m_Directory) / name).string();

    CPPUNIT_ASSERT_THROW(mitk::LoadMAPAlgorithm(path), mitk::Exception);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkMAPAlgorithmLoader)
