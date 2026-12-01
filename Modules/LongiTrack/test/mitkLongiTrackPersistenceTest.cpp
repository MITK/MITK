/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkLongiTrackCase.h>
#include <mitkLongiTrackDisplay.h>
#include <mitkLongiTrackExceptions.h>
#include <mitkLongiTrackScanFile.h>

#include <mitkIOUtil.h>
#include <mitkImagePixelReadAccessor.h>
#include <mitkImageWriteAccessor.h>
#include <mitkNodePredicateNot.h>
#include <mitkNodePredicateProperty.h>
#include <mitkProperties.h>
#include <mitkSceneIO.h>
#include <mitkSegmentationTaskList.h>
#include <mitkStandaloneDataStorage.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <fstream>
#include <map>
#include <sstream>

namespace
{
  using mitk::LongiTrack::Case;
  using mitk::LongiTrack::LesionUID;

  constexpr unsigned int SizeX = 12;
  constexpr unsigned int SizeY = 10;
  constexpr unsigned int SizeZ = 8;

  mitk::DataNode::Pointer AddImage(mitk::DataStorage* storage, const std::string& name, double originZ)
  {
    auto image = mitk::Image::New();
    unsigned int dimensions[3] = { SizeX, SizeY, SizeZ };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dimensions);

    {
      mitk::ImageWriteAccessor accessor(image);
      std::fill_n(static_cast<short*>(accessor.GetData()), SizeX * SizeY * SizeZ, short(0));
    }

    mitk::Point3D origin;
    origin[0] = 0.0;
    origin[1] = 0.0;
    origin[2] = originZ;
    image->GetGeometry()->SetOrigin(origin);

    auto node = mitk::DataNode::New();
    node->SetName(name);
    node->SetData(image);
    storage->Add(node);
    return node;
  }

  mitk::Point3D MakePoint(double x, double y, double z)
  {
    mitk::Point3D point;
    point[0] = x;
    point[1] = y;
    point[2] = z;
    return point;
  }

  /** A full-size backend mask with one voxel set at (x,y,z). */
  mitk::Image::Pointer BuildMask(unsigned int x, unsigned int y, unsigned int z)
  {
    auto mask = mitk::Image::New();
    unsigned int dimensions[3] = { SizeX, SizeY, SizeZ };
    mask->Initialize(mitk::MakeScalarPixelType<mitk::Label::PixelType>(), 3, dimensions);

    mitk::ImageWriteAccessor accessor(mask);
    auto* voxels = static_cast<mitk::Label::PixelType*>(accessor.GetData());
    std::fill_n(voxels, SizeX * SizeY * SizeZ, mitk::Label::PixelType(0));
    voxels[(z * SizeY + y) * SizeX + x] = 1;
    return mask;
  }

  /** Voxel count per label value of a segmentation's lesion group. */
  std::map<int, int> CountVoxels(const mitk::MultiLabelSegmentation* segmentation)
  {
    mitk::ImagePixelReadAccessor<mitk::Label::PixelType, 3> accessor(segmentation->GetGroupImage(0));
    std::map<int, int> counts;
    const auto* voxels = accessor.GetData();
    for (unsigned int i = 0; i < SizeX * SizeY * SizeZ; ++i)
    {
      if (0 != voxels[i])
        ++counts[voxels[i]];
    }

    return counts;
  }

  /** The timepoints' images and voxels and each lesion's colour, point record, tracking IDs and mask basis, in a form
   *  two cases can be compared by. Acceptance, opacity, description and provenance are not part of it. */
  std::string Describe(const Case& aCase)
  {
    std::ostringstream out;

    for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
    {
      out << "TP" << timepoint << " image \"" << aCase.GetImageNode(timepoint)->GetName() << "\" at "
          << aCase.GetImageNode(timepoint)->GetData()->GetGeometry()->GetOrigin() << ", voxels";
      for (const auto& [value, count] : CountVoxels(aCase.GetSegmentation(timepoint)))
        out << " " << value << ":" << count;
      out << "\n";
    }

    for (const auto& lesion : aCase.GetLesions())
    {
      const auto number = aCase.GetLesionNumber(lesion);
      out << "Lesion " << number << " " << lesion << " colour " << aCase.GetLesionColor(lesion) << "\n";

      for (std::size_t timepoint = 0; timepoint < aCase.GetNumberOfTimepoints(); ++timepoint)
      {
        const auto entry = aCase.GetEntry(lesion, timepoint);
        if (!entry.has_value())
          continue;

        const auto label = aCase.GetSegmentation(timepoint)->GetLabel(static_cast<mitk::Label::PixelType>(number));
        out << "  TP" << timepoint << " " << mitk::LongiTrack::ToString(entry->State)
            << " point " << (entry->Point.has_value() ? *entry->Point : MakePoint(-1, -1, -1))
            << " proposal " << (entry->Proposal.has_value() ? *entry->Proposal : MakePoint(-1, -1, -1))
            << " stale " << entry->PointStale << entry->MaskStale << " unlocked " << entry->Unlocked
            << " tracking " << label->GetTrackingID() << " / " << label->GetTrackingUID();

        if (entry->Basis.has_value())
        {
          out << " basis " << entry->Basis->BaselinePoint << " "
              << (entry->Basis->FollowupPoint.has_value() ? *entry->Basis->FollowupPoint : MakePoint(-1, -1, -1)) << " "
              << entry->Basis->Snapshot.Voxels << " " << entry->Basis->Snapshot.Hash;
        }

        out << "\n";
      }
    }

    return out.str();
  }
}

/** The working directory: writing a case there, saving it, and opening it again from its file or a project. */
class mitkLongiTrackPersistenceTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkLongiTrackPersistenceTestSuite);
  MITK_TEST(InMemoryCaseIsAnUnsavedHelper);
  MITK_TEST(OnlyANewOrEmptyFolderIsAccepted);
  MITK_TEST(WorkingDirectoryHoldsTheCase);
  MITK_TEST(OpeningTheCaseFileReproducesTheCase);
  MITK_TEST(AResultOffItsImageGridIsRejected);
  MITK_TEST(ACaseOfANewerVersionDoesNotOpen);
  MITK_TEST(LesionNumbersContinueAfterTheHighest);
  MITK_TEST(ProjectReproducesTheCase);
  MITK_TEST(AppendAndReorderReachTheCaseFile);
  MITK_TEST(EveryChangeIsUnsavedUntilSaved);
  MITK_TEST(SavingLeavesTheSegmentationsAlone);
  MITK_TEST(FocusingALesionKeepsTheCaseSaved);
  MITK_TEST(ABoundingBoxUpdateLeavesTheCaseSaved);
  MITK_TEST(OpeningLeavesNothingUnsaved);
  MITK_TEST(ACaseFileOpensOnlyOnce);
  MITK_TEST(AProjectOfAnOpenCaseFileDoesNotOpenBesideIt);
  MITK_TEST(OwnNodesLeaveThePickedImagesOut);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_Directory;
  mitk::StandaloneDataStorage::Pointer m_Storage;
  std::unique_ptr<Case> m_Case;
  std::vector<std::unique_ptr<mitk::LongiTrack::ScanFile>> m_Scans;

  fs::path CaseFolder() const
  {
    return m_Directory / "case";
  }

  void CreateCase(mitk::DataStorage* storage)
  {
    const auto a = AddImage(storage, "TP A", 0.0);
    const auto b = AddImage(storage, "TP B", 10.0);
    const auto c = AddImage(storage, "TP C", 20.0);
    m_Case = Case::Create(storage, { a, b, c }, "patient");
  }

  mitk::LongiTrack::TimepointMask MaskFor(std::size_t timepoint, unsigned int x)
  {
    if (m_Scans.size() <= timepoint)
    {
      m_Scans.clear();
      for (std::size_t tp = 0; tp < m_Case->GetNumberOfTimepoints(); ++tp)
        m_Scans.push_back(std::make_unique<mitk::LongiTrack::ScanFile>(static_cast<mitk::Image*>(m_Case->GetImageNode(tp)->GetData()), m_Directory));
    }

    return { BuildMask(x, 2, 3), { { { 0, 1 }, { 0, 1 }, { 0, 1 } } }, m_Scans[timepoint].get() };
  }

  void Segment(std::size_t pair, unsigned int x)
  {
    for (const auto& request : m_Case->GetSegmentationRequests(pair))
    {
      std::optional<mitk::LongiTrack::TimepointMask> baseline;
      if (request.SegmentBaseline)
        baseline = this->MaskFor(request.Pair, x);

      m_Case->ApplySegmentation(request, this->MaskFor(request.Pair + 1, x), baseline,
        mitk::LongiTrack::MaskProvenance{ "owner/model@1.2", "Model", "/models/model", true });
    }
  }

  /** Lesions in every kind of state: segmented, a moved proposal, absent, and unlocked. */
  void Populate()
  {
    const auto segmented = m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->ApplyPropagation(0, { { segmented, MakePoint(4, 4, 14) } });
    m_Case->Accept(segmented, 1);
    this->Segment(0, 4);

    const auto moved = m_Case->Prompt(0, MakePoint(6, 5, 3));
    m_Case->ApplyPropagation(0, { { moved, MakePoint(6, 5, 13) } });
    m_Case->MovePoint(moved, 1, MakePoint(7, 5, 13));

    const auto absent = m_Case->Prompt(0, MakePoint(9, 7, 3));
    m_Case->ApplyPropagation(0, { { absent, MakePoint(9, 7, 13) } });
    m_Case->MarkAbsent(absent, 1);

    m_Case->Unlock(segmented, 1);
  }

  /** The case opened from its file in a storage of its own. */
  std::unique_ptr<Case> Reopen(mitk::StandaloneDataStorage::Pointer& storage) const
  {
    storage = mitk::StandaloneDataStorage::New();
    return Case::OpenFile(storage, this->CaseFolder() / mitk::LongiTrack::CaseFileName);
  }

public:
  void setUp() override
  {
    m_Directory = mitk::IOUtil::CreateTemporaryDirectory("mitk-LongiTrackPersistenceTest-XXXXXX");
    m_Storage = mitk::StandaloneDataStorage::New();
    this->CreateCase(m_Storage);
  }

  void tearDown() override
  {
    m_Scans.clear();
    m_Case.reset();
    m_Storage = nullptr;

    std::error_code error;
    fs::remove_all(m_Directory, error);
  }

  void InMemoryCaseIsAnUnsavedHelper()
  {
    CPPUNIT_ASSERT(!m_Case->GetWorkingDirectory().has_value());
    CPPUNIT_ASSERT(m_Case->HasUnsavedChanges());

    bool helper = false;
    CPPUNIT_ASSERT_MESSAGE("a project saved now must not contain the task list",
      m_Case->GetTaskListNode()->GetBoolProperty("helper object", helper) && helper);

    CPPUNIT_ASSERT_THROW(m_Case->Save(), mitk::LongiTrack::InvalidActionException);
  }

  void OnlyANewOrEmptyFolderIsAccepted()
  {
    fs::create_directories(this->CaseFolder());
    std::ofstream(this->CaseFolder() / "notes.txt") << "taken";

    CPPUNIT_ASSERT_THROW(m_Case->SetWorkingDirectory(this->CaseFolder()), mitk::LongiTrack::InvalidActionException);
    CPPUNIT_ASSERT(!m_Case->GetWorkingDirectory().has_value());

    fs::remove(this->CaseFolder() / "notes.txt");
    m_Case->SetWorkingDirectory(this->CaseFolder());
    CPPUNIT_ASSERT_THROW_MESSAGE("a case has one working directory", m_Case->SetWorkingDirectory(m_Directory / "other"),
      mitk::LongiTrack::InvalidActionException);
  }

  void WorkingDirectoryHoldsTheCase()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    CPPUNIT_ASSERT(fs::equivalent(this->CaseFolder(), m_Case->GetWorkingDirectory().value()));
    CPPUNIT_ASSERT(fs::exists(this->CaseFolder() / mitk::LongiTrack::CaseFileName));
    for (std::size_t timepoint = 1; timepoint <= 3; ++timepoint)
    {
      CPPUNIT_ASSERT(fs::exists(this->CaseFolder() / "images" / (std::to_string(timepoint) + ".mitk")));
      CPPUNIT_ASSERT(fs::exists(this->CaseFolder() / "results" / (std::to_string(timepoint) + ".nrrd")));
    }

    bool helper = true;
    m_Case->GetTaskListNode()->GetBoolProperty("helper object", helper);
    CPPUNIT_ASSERT_MESSAGE("a project now keeps the task list", !helper);
    CPPUNIT_ASSERT(!m_Case->HasUnsavedChanges());
  }

  void OpeningTheCaseFileReproducesTheCase()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);

    CPPUNIT_ASSERT_EQUAL(Describe(*m_Case), Describe(*reopened));
    CPPUNIT_ASSERT(fs::equivalent(this->CaseFolder(), reopened->GetWorkingDirectory().value()));
    CPPUNIT_ASSERT_MESSAGE("a reopened case is a case of its own", m_Case->GetUID() != reopened->GetUID());

    for (std::size_t timepoint = 0; timepoint < 3; ++timepoint)
    {
      const auto parents = storage->GetSources(reopened->GetSegmentationNode(timepoint), nullptr, true);
      CPPUNIT_ASSERT(1 == parents->Size() && reopened->GetImageNode(timepoint) == parents->front());
    }
  }

  void AResultOffItsImageGridIsRejected()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    // As a damaged or hand-edited case holds it: a result on another voxel grid than its image's.
    auto scratch = mitk::StandaloneDataStorage::New();
    auto shifted = mitk::MultiLabelSegmentation::New();
    shifted->Initialize(static_cast<mitk::Image*>(AddImage(scratch, "shifted", 15.0)->GetData()));
    mitk::IOUtil::Save(shifted, (this->CaseFolder() / "results" / "2.nrrd").string());

    mitk::StandaloneDataStorage::Pointer storage;
    CPPUNIT_ASSERT_THROW(this->Reopen(storage), mitk::LongiTrack::InvalidCaseException);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("nothing of the case stays behind", 0u, storage->GetAll()->Size());
  }

  void ACaseOfANewerVersionDoesNotOpen()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    // As a later LongiTrack would write it: a lesion record of another format version.
    const auto result = (this->CaseFolder() / "results" / "1.nrrd").string();
    auto segmentation = mitk::IOUtil::Load<mitk::MultiLabelSegmentation>(result);
    bool changed = false;
    for (auto& label : segmentation->GetLabels())
    {
      if (!changed && mitk::LongiTrack::HasLesionEntry(label))
      {
        label->SetProperty("org.mitk.longitrack.recordVersion", mitk::IntProperty::New(2));
        changed = true;
      }
    }
    CPPUNIT_ASSERT(changed);
    mitk::IOUtil::Save(segmentation, result);

    mitk::StandaloneDataStorage::Pointer storage;
    CPPUNIT_ASSERT_THROW(this->Reopen(storage), mitk::LongiTrack::InvalidCaseException);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("nothing of the case stays behind", 0u, storage->GetAll()->Size());
  }

  void LesionNumbersContinueAfterTheHighest()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    const auto lesion = reopened->Prompt(0, MakePoint(1, 1, 1));
    CPPUNIT_ASSERT_EQUAL(4u, reopened->GetLesionNumber(lesion));
    CPPUNIT_ASSERT_MESSAGE("prompting locks the order also in a reopened case", !reopened->CanReorder());
  }

  void ProjectReproducesTheCase()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    // As "Save Project" does: everything but helper objects.
    const auto project = (m_Directory / "project.mitk").string();
    const auto notHelper = mitk::NodePredicateNot::New(mitk::NodePredicateProperty::New("helper object", mitk::BoolProperty::New(true)));
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(m_Storage->GetSubset(notHelper), m_Storage, project));

    const auto storage = mitk::SceneIO::New()->LoadScene(project);
    const auto nodes = storage->GetAll();
    mitk::DataNode::Pointer taskListNode;
    for (const auto& node : *nodes)
    {
      if (Case::IsCaseNode(node))
        taskListNode = node;
    }

    CPPUNIT_ASSERT(taskListNode.IsNotNull());
    const auto reopened = Case::Open(storage, taskListNode);
    CPPUNIT_ASSERT_EQUAL(Describe(*m_Case), Describe(*reopened));
    CPPUNIT_ASSERT(fs::equivalent(this->CaseFolder(), reopened->GetWorkingDirectory().value()));
    CPPUNIT_ASSERT(!reopened->HasUnsavedChanges());

    // The project brought the images; the case's own nodes are its results.
    const auto own = reopened->GetOwnNodes();
    CPPUNIT_ASSERT_EQUAL(reopened->GetNumberOfTimepoints() + 1, own.size());
    CPPUNIT_ASSERT(taskListNode == own.back());
  }

  void OwnNodesLeaveThePickedImagesOut()
  {
    const auto isImage = [](const Case& aCase, const mitk::DataNode* node)
      {
        for (std::size_t tp = 0; tp < aCase.GetNumberOfTimepoints(); ++tp)
        {
          if (aCase.GetImageNode(tp) == node)
            return true;
        }
        return false;
      };

    m_Case->AppendTimepoint(AddImage(m_Storage, "TP D", 30.0));
    auto own = m_Case->GetOwnNodes();
    CPPUNIT_ASSERT_EQUAL(std::size_t(5), own.size());
    CPPUNIT_ASSERT(std::none_of(own.begin(), own.end(), [&](const mitk::DataNode* node) { return isImage(*m_Case, node); }));
    CPPUNIT_ASSERT(m_Case->GetTaskListNode() == own.back());
    for (std::size_t tp = 0; tp < 4; ++tp)
      CPPUNIT_ASSERT(own.end() != std::find(own.begin(), own.end(), m_Case->GetSegmentationNode(tp)));

    m_Case->SetWorkingDirectory(this->CaseFolder());
    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    own = reopened->GetOwnNodes();
    CPPUNIT_ASSERT_MESSAGE("a case opened from its file loaded its images itself", 9 == own.size());

    // Segmentations are derived from the images, so they come first.
    const auto firstImage = std::find_if(own.begin(), own.end(), [&](const mitk::DataNode* node) { return isImage(*reopened, node); });
    CPPUNIT_ASSERT(std::all_of(firstImage, own.end() - 1, [&](const mitk::DataNode* node) { return isImage(*reopened, node); }));
  }

  void AppendAndReorderReachTheCaseFile()
  {
    m_Case->SetWorkingDirectory(this->CaseFolder());
    m_Case->Reorder({ 1, 0, 2 });
    m_Case->AppendTimepoint(AddImage(m_Storage, "TP D", 30.0));
    CPPUNIT_ASSERT(m_Case->HasUnsavedChanges());
    m_Case->Save();
    CPPUNIT_ASSERT(!m_Case->HasUnsavedChanges());

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    CPPUNIT_ASSERT_EQUAL(std::size_t(4), reopened->GetNumberOfTimepoints());
    CPPUNIT_ASSERT_EQUAL(Describe(*m_Case), Describe(*reopened));
  }

  void EveryChangeIsUnsavedUntilSaved()
  {
    m_Case->SetWorkingDirectory(this->CaseFolder());

    const auto expectUnsaved = [this](const std::string& change, const std::function<void()>& action)
      {
        CPPUNIT_ASSERT_MESSAGE("saved before: " + change, !m_Case->HasUnsavedChanges());
        action();
        CPPUNIT_ASSERT_MESSAGE("unsaved after: " + change, m_Case->HasUnsavedChanges());
        m_Case->Save();
      };

    LesionUID lesion;
    LesionUID other;
    expectUnsaved("Prompt", [&]() { lesion = m_Case->Prompt(0, MakePoint(3, 3, 3)); });
    expectUnsaved("ApplyPropagation", [&]() { m_Case->ApplyPropagation(0, { { lesion, MakePoint(4, 4, 14) } }); });
    expectUnsaved("MovePoint", [&]() { m_Case->MovePoint(lesion, 1, MakePoint(5, 4, 14)); });
    expectUnsaved("Accept", [&]() { m_Case->Accept(lesion, 1); });
    expectUnsaved("ApplySegmentation", [&]() { this->Segment(0, 4); });
    expectUnsaved("MarkAbsent", [&]()
      {
        other = m_Case->Prompt(0, MakePoint(9, 7, 3));
        m_Case->Save();
        m_Case->ApplyPropagation(0, { { other, MakePoint(9, 7, 13) } });
        m_Case->Save();
        m_Case->MarkAbsent(other, 1);
      });
    expectUnsaved("DeleteLesion", [&]() { m_Case->DeleteLesion(other); });
    expectUnsaved("a tool writing voxels", [&]()
      {
        auto* groupImage = m_Case->GetSegmentation(0)->GetGroupImage(0);
        {
          mitk::ImageWriteAccessor accessor(groupImage);
          static_cast<mitk::Label::PixelType*>(accessor.GetData())[0] = 1;
        }
        groupImage->Modified();
      });
    expectUnsaved("AppendTimepoint", [&]() { m_Case->AppendTimepoint(AddImage(m_Storage, "TP D", 30.0)); });
  }

  void FocusingALesionKeepsTheCaseSaved()
  {
    // Two lesions, so that the focus changes the active label.
    const auto first = m_Case->Prompt(0, MakePoint(3, 3, 3));
    const auto second = m_Case->Prompt(0, MakePoint(6, 5, 3));
    m_Case->SetWorkingDirectory(this->CaseFolder());
    CPPUNIT_ASSERT(!m_Case->HasUnsavedChanges());

    mitk::LongiTrack::ActivateLesionLabels(*m_Case, first);
    mitk::LongiTrack::ActivateLesionLabels(*m_Case, second);
    CPPUNIT_ASSERT_MESSAGE("the active label is not saved", !m_Case->HasUnsavedChanges());
  }

  void ABoundingBoxUpdateLeavesTheCaseSaved()
  {
    m_Case->Prompt(0, MakePoint(3, 3, 3));
    m_Case->SetWorkingDirectory(this->CaseFolder());

    // A loaded segmentation's time geometry lags its step geometry until
    // something updates the bounding box.
    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    CPPUNIT_ASSERT(!reopened->HasUnsavedChanges());

    // What the 2D mapper does before it renders.
    for (std::size_t timepoint = 0; timepoint < reopened->GetNumberOfTimepoints(); ++timepoint)
      reopened->GetSegmentation(timepoint)->UpdateOutputInformation();

    CPPUNIT_ASSERT_MESSAGE("the bounding box is not saved", !reopened->HasUnsavedChanges());
  }

  void SavingLeavesTheSegmentationsAlone()
  {
    this->Populate();

    // Labels first: reading a label's time can modify the segmentation.
    const auto timeOf = [](const mitk::MultiLabelSegmentation* segmentation)
      {
        for (const auto& label : segmentation->GetLabels())
          label->GetMTime();

        return segmentation->GetMTime();
      };

    std::vector<itk::ModifiedTimeType> times;
    for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
    {
      times.push_back(m_Case->GetImageNode(timepoint)->GetData()->GetMTime());
      times.push_back(timeOf(m_Case->GetSegmentation(timepoint)));
    }

    m_Case->SetWorkingDirectory(this->CaseFolder());

    for (std::size_t timepoint = 0; timepoint < m_Case->GetNumberOfTimepoints(); ++timepoint)
    {
      CPPUNIT_ASSERT_EQUAL_MESSAGE("writing the image scene leaves the image alone",
        times[2 * timepoint], m_Case->GetImageNode(timepoint)->GetData()->GetMTime());
      CPPUNIT_ASSERT_EQUAL_MESSAGE("writing the result leaves the segmentation alone",
        times[2 * timepoint + 1], timeOf(m_Case->GetSegmentation(timepoint)));
    }

    const auto moved = m_Case->GetLesions()[1];
    m_Case->MovePoint(moved, 1, MakePoint(8, 5, 13));
    const auto* segmentation = m_Case->GetSegmentation(1);
    const auto before = timeOf(segmentation);

    m_Case->Save();
    CPPUNIT_ASSERT_EQUAL_MESSAGE("a save that modified the segmentation would make its volumes outdated",
      before, timeOf(segmentation));
  }

  void OpeningLeavesNothingUnsaved()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    CPPUNIT_ASSERT(!reopened->HasUnsavedChanges());
  }

  void ACaseFileOpensOnlyOnce()
  {
    m_Case->SetWorkingDirectory(this->CaseFolder());

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    CPPUNIT_ASSERT_THROW(Case::OpenFile(storage, this->CaseFolder() / mitk::LongiTrack::CaseFileName),
      mitk::LongiTrack::InvalidCaseException);
    CPPUNIT_ASSERT_THROW_MESSAGE("not even in the storage it was written from",
      Case::OpenFile(m_Storage, this->CaseFolder() / mitk::LongiTrack::CaseFileName), mitk::LongiTrack::InvalidCaseException);
  }

  /** Two task lists of one case file would save into the same folder; a project keeps the file's location. */
  void AProjectOfAnOpenCaseFileDoesNotOpenBesideIt()
  {
    this->Populate();
    m_Case->SetWorkingDirectory(this->CaseFolder());

    const auto project = (m_Directory / "project.mitk").string();
    const auto notHelper = mitk::NodePredicateNot::New(mitk::NodePredicateProperty::New("helper object", mitk::BoolProperty::New(true)));
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(m_Storage->GetSubset(notHelper), m_Storage, project));

    mitk::StandaloneDataStorage::Pointer storage;
    const auto reopened = this->Reopen(storage);
    mitk::SceneIO::New()->LoadScene(project, storage);

    mitk::DataNode::Pointer projectTaskList;
    const auto nodes = storage->GetAll();
    for (const auto& node : *nodes)
    {
      if (Case::IsCaseNode(node) && node != reopened->GetTaskListNode())
        projectTaskList = node;
    }

    CPPUNIT_ASSERT(projectTaskList.IsNotNull());
    CPPUNIT_ASSERT_THROW_MESSAGE("the project's task list claims the open case file's folder",
      Case::Open(storage, projectTaskList), mitk::LongiTrack::InvalidCaseException);
    CPPUNIT_ASSERT_THROW_MESSAGE("and the case file's task list is refused while the project's is there",
      Case::Open(storage, reopened->GetTaskListNode()), mitk::LongiTrack::InvalidCaseException);
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkLongiTrackPersistence)
