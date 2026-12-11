/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkFileSystem.h>
#include <mitkIOUtil.h>
#include <mitkImage.h>
#include <mitkLog.h>
#include <mitkPreferenceListReaderOptionsFunctor.h>
#include <mitkPropertyNameHelper.h>
#include <mitkSceneIO.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

#include <cstdlib>
#include <filesystem>

#ifndef MITK_SEGMENTATION_DCMQI_CT3SLICE_DIR
#define MITK_SEGMENTATION_DCMQI_CT3SLICE_DIR ""
#endif

namespace
{
  void SaveSingleImageScene(mitk::Image* image, const std::string& name, const fs::path& path)
  {
    auto storage = mitk::StandaloneDataStorage::New();
    auto node = mitk::DataNode::New();
    node->SetData(image);
    node->SetName(name);
    storage->Add(node);

    fs::create_directories(path.parent_path());
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(storage->GetAll(), storage, path.string()));
  }
}

/** The DICOM properties of an image read from DICOM survive a single-image scene. */
class mitkSingleImageSceneDICOMPropertiesTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSingleImageSceneDICOMPropertiesTestSuite);
  MITK_TEST(DICOMTagsSurviveSingleImageScene);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_FixtureDir;
  fs::path m_TempPath;

  /** Resolve the dcmqi source fixtures, or skip the suite.
   *  The directory arrives as MITK_SEGMENTATION_DCMQI_CT3SLICE_DIR, set by the
   *  module's CMakeLists, which registers the test only when the fixtures are
   *  present. The macro is empty otherwise, so this guard is what a driver
   *  launched by hand runs into. */
  static std::string FixtureDirOrSkip()
  {
    const std::string dir(MITK_SEGMENTATION_DCMQI_CT3SLICE_DIR);

    if (dir.empty() || !std::filesystem::is_directory(dir))
    {
      MITK_INFO << "dcmqi ct-3slice source DICOMs are unavailable; skipping. "
                   "They ship with the dcmqi source tree, which a non-SuperBuild "
                   "build does not check out.";

      // CppUnit reports an exception from setUp as a test error, so exiting
      // is the only route from inside a fixture to the 77 exit code ctest
      // reads as a skip.
      std::exit(77);
    }

    return dir;
  }

public:
  void setUp() override
  {
    m_FixtureDir = FixtureDirOrSkip();
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-SingleImageSceneDICOMPropertiesTest-XXXXXX");
  }

  void tearDown() override
  {
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath.string());
  }

  void DICOMTagsSurviveSingleImageScene()
  {
    mitk::PreferenceListReaderOptionsFunctor readerFunctor({ "MITK DICOM Reader v2 (autoselect)" }, { "" });
    auto source = mitk::IOUtil::Load<mitk::Image>((m_FixtureDir / "01.dcm").string(), &readerFunctor);
    CPPUNIT_ASSERT(source.IsNotNull());

    std::string studyDate;
    CPPUNIT_ASSERT(mitk::GetDICOMPropertyValue(0x0008, 0x0020, source->GetPropertyList(), studyDate));

    const auto scenePath = m_TempPath / "images" / "0.mitk";
    SaveSingleImageScene(source, "CT", scenePath);

    auto scene = mitk::SceneIO::New()->LoadScene(scenePath.string());
    auto node = scene->GetNamedNode("CT");
    CPPUNIT_ASSERT(nullptr != node);
    const auto* reloaded = dynamic_cast<const mitk::Image*>(node->GetData());
    CPPUNIT_ASSERT(nullptr != reloaded);

    std::size_t dicomProperties = 0;
    for (const auto& [key, property] : *source->GetPropertyList()->GetMap())
    {
      if (key.rfind("DICOM.", 0) != 0)
        continue;

      ++dicomProperties;
      const auto reloadedProperty = reloaded->GetConstProperty(key);
      CPPUNIT_ASSERT_MESSAGE("DICOM property " + key + " survives the scene", reloadedProperty.IsNotNull());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("DICOM property " + key + " keeps its type",
        std::string(property->GetNameOfClass()), std::string(reloadedProperty->GetNameOfClass()));
      CPPUNIT_ASSERT_EQUAL_MESSAGE("DICOM property " + key + " keeps its value",
        property->GetValueAsString(), reloadedProperty->GetValueAsString());
    }
    MITK_INFO << dicomProperties << " DICOM properties compared after the single-image scene";
    CPPUNIT_ASSERT(dicomProperties > 0);

    std::string reloadedStudyDate;
    CPPUNIT_ASSERT(mitk::GetDICOMPropertyValue(0x0008, 0x0020, reloaded->GetPropertyList(), reloadedStudyDate));
    CPPUNIT_ASSERT_EQUAL(studyDate, reloadedStudyDate);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkSingleImageSceneDICOMProperties)
