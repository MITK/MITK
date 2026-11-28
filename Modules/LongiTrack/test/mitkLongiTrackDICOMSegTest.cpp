/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkPreferenceListReaderOptionsFunctor.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#ifndef MITK_LONGITRACK_DCMQI_CT3SLICE_DIR
#define MITK_LONGITRACK_DCMQI_CT3SLICE_DIR ""
#endif

namespace
{
  using mitk::LongiTrack::Case;

  /** The case's lesion in a segmentation read back, found by its Tracking UID. */
  mitk::Label::ConstPointer FindByTrackingUID(const mitk::MultiLabelSegmentation* segmentation, const std::string& uid)
  {
    for (const auto& label : segmentation->GetLabels())
    {
      if (label->GetTrackingUID() == uid)
        return label;
    }

    return nullptr;
  }
}

/** LongiTrack segmentations export as DICOM SEG with their lesion identity.
 *
 * The DICOM SEG writer's strict mode refuses a segmentation whose source it
 * cannot reference, so a strict export that succeeds shows the reference.
 * Every lesion here has voxels on both timepoints: the writer still drops
 * labels without voxels, which the user manual warns about.
 */
class mitkLongiTrackDICOMSegTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackDICOMSegTestSuite);
  MITK_TEST(DICOMTimepointExportsInStrictMode);
  MITK_TEST(ReopenedDICOMTimepointExportsInStrictMode);
  MITK_TEST(OtherTimepointNeedsSyntheticMode);
  MITK_TEST(TheMaskDecisionIsTheSegmentDescription);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_Directory;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;
  std::string m_Lesion;

  static std::string FixtureDirOrSkip()
  {
    const std::string directory(MITK_LONGITRACK_DCMQI_CT3SLICE_DIR);

    if (directory.empty() || !fs::is_directory(directory))
    {
      MITK_INFO << "dcmqi's ct-3slice DICOM series is unavailable; skipping.";

      // CppUnit reports an exception from setUp as an error; ctest reads 77 as a skip.
      std::exit(77);
    }

    return directory;
  }

  mitk::DataNode::Pointer AddDICOMImage(const std::string& name)
  {
    mitk::PreferenceListReaderOptionsFunctor readerFunctor({ "MITK DICOM Reader v2 (autoselect)" }, { "" });
    auto image = mitk::IOUtil::Load<mitk::Image>((fs::path(FixtureDirOrSkip()) / "01.dcm").string(), &readerFunctor);
    CPPUNIT_ASSERT_MESSAGE("Test precondition: the series loads as an image", image.IsNotNull());

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    m_Storage->Add(node);
    return node;
  }

  mitk::DataNode::Pointer AddOtherImage(const std::string& name, const mitk::Image* likeImage)
  {
    auto image = mitk::Image::New();
    image->Initialize(likeImage->GetPixelType(), *likeImage->GetTimeGeometry());

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<char*>(accessor.GetData()),
        image->GetDimension(0) * image->GetDimension(1) * image->GetDimension(2) * image->GetPixelType().GetSize(), char(0));
    }

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    m_Storage->Add(node);
    return node;
  }

  /** A full-size backend mask with a few voxels around the scan's centre. */
  mitk::LongiTrack::TimepointMask CentreMask(std::size_t timepoint)
  {
    if (m_Scans.empty())
    {
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_Directory));
    }

    const auto* image = static_cast<const mitk::Image*>(m_Case->GetImageNode(timepoint)->GetData());
    unsigned int dimensions[3] = { image->GetDimension(0), image->GetDimension(1), image->GetDimension(2) };

    auto mask = mitk::Image::New();
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dimensions);

    {
      mitk::ImageWriteAccessor accessor(mask);
      auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
      std::fill_n(voxels, dimensions[0] * dimensions[1] * dimensions[2], mitk::Label::PixelType(0));

      const auto z = dimensions[2] / 2;
      for (unsigned int y = dimensions[1] / 2; y < dimensions[1] / 2 + 3; ++y)
      {
        for (unsigned int x = dimensions[0] / 2; x < dimensions[0] / 2 + 3; ++x)
          voxels[(static_cast<std::size_t>(z) * dimensions[1] + y) * dimensions[0] + x] = 1;
      }
    }

    return { mask, { { { 0, 1 }, { 0, 1 }, { 0, 1 } } }, m_Scans[timepoint].get() };
  }

  /** One lesion, verified and segmented on both timepoints. */
  void CreateSegmentedCase(mitk::DataNode* baseline, mitk::DataNode* followup)
  {
    m_Case = Case::Create(m_Storage, { baseline, followup }, "patient");

    const auto centre = baseline->GetData()->GetGeometry()->GetCenter();
    m_Lesion = m_Case->Prompt(0, centre);
    m_Case->ApplyPropagation(0, { { m_Lesion, centre } });
    m_Case->Accept(m_Lesion, 1);

    for (const auto& request : m_Case->GetSegmentationRequests(0))
    {
      m_Case->ApplySegmentation(request, this->CentreMask(1), this->CentreMask(0),
        mitk::LongiTrack::MaskProvenance{ "owner/model@1.2", "Model", "/models/model", true });
    }
  }

  /** Exports a timepoint's segmentation, checks the lesion's identity in what reads back, and returns its label. */
  mitk::Label::ConstPointer ExportAndCheck(const Case& aCase, std::size_t timepoint, const mitk::IFileWriter::Options& options)
  {
    const auto path = (m_Directory / ("tp" + std::to_string(timepoint) + ".dcm")).string();
    mitk::IOUtil::Save(aCase.GetSegmentation(timepoint), path, options);

    const auto read = mitk::IOUtil::Load<mitk::MultiLabelSegmentation>(path);
    CPPUNIT_ASSERT(read.IsNotNull());

    const auto label = FindByTrackingUID(read, m_Lesion);
    CPPUNIT_ASSERT_MESSAGE("the lesion keeps its Tracking UID", label.IsNotNull());
    CPPUNIT_ASSERT_EQUAL(std::string("Lesion 1"), label->GetTrackingID());
    return label;
  }

public:
  void setUp() override
  {
    FixtureDirOrSkip();
    m_Directory = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackDICOMSegTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;

    std::error_code error;
    if (!m_Directory.empty())
      fs::remove_all(m_Directory, error);
  }

  void DICOMTimepointExportsInStrictMode()
  {
    this->CreateSegmentedCase(this->AddDICOMImage("baseline"), this->AddDICOMImage("follow-up"));

    for (std::size_t timepoint = 0; timepoint < 2; ++timepoint)
      this->ExportAndCheck(*m_Case, timepoint, {});
  }

  void ReopenedDICOMTimepointExportsInStrictMode()
  {
    this->CreateSegmentedCase(this->AddDICOMImage("baseline"), this->AddDICOMImage("follow-up"));
    m_Case->SetWorkingDirectory(m_Directory / "case");

    auto storage = mitk::StandaloneDataStorage::New();
    const auto reopened = Case::OpenFile(storage, m_Directory / "case" / mitk::LongiTrack::CaseFileName);

    for (std::size_t timepoint = 0; timepoint < 2; ++timepoint)
      this->ExportAndCheck(*reopened, timepoint, {});
  }

  void OtherTimepointNeedsSyntheticMode()
  {
    const auto dicom = this->AddDICOMImage("baseline");
    this->CreateSegmentedCase(dicom, this->AddOtherImage("follow-up", static_cast<mitk::Image*>(dicom->GetData())));

    // IOUtil reports writer errors as plain mitk::Exception, so the strict
    // mode's DICOMSegStrictModeException is known here only by its message.
    try
    {
      mitk::IOUtil::Save(m_Case->GetSegmentation(1), (m_Directory / "strict.dcm").string());
      CPPUNIT_FAIL("strict mode must refuse a timepoint that is no DICOM image");
    }
    catch (const mitk::Exception& e)
    {
      CPPUNIT_ASSERT_MESSAGE(e.GetDescription(), std::string(e.GetDescription()).find("strict mode") != std::string::npos);
    }

    mitk::IFileWriter::Options synthetic;
    synthetic["Strict / synthetic mode"] = std::string("synthetic");
    this->ExportAndCheck(*m_Case, 1, synthetic);
  }

  void TheMaskDecisionIsTheSegmentDescription()
  {
    this->CreateSegmentedCase(this->AddDICOMImage("baseline"), this->AddDICOMImage("follow-up"));
    m_Case->AcceptMask(m_Lesion, 1);

    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask not reviewed"), this->ExportAndCheck(*m_Case, 0, {})->GetDescription());
    CPPUNIT_ASSERT_EQUAL(std::string("LongiTrack: mask accepted"), this->ExportAndCheck(*m_Case, 1, {})->GetDescription());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackDICOMSeg)
