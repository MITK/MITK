/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include <mitkIOUtil.h>
#include <mitkImageWriteAccessor.h>
#include <mitkLabelSetImage.h>
#include <mitkNodePredicateDataType.h>
#include <mitkProperties.h>
#include <mitkSceneIO.h>
#include <mitkSegmentationTaskList.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStringProperty.h>

#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <itksys/SystemTools.hxx>

#include <filesystem>

namespace
{
  const std::string ImageNodeName = "image";

  mitk::Image::Pointer BuildImage(double originX)
  {
    auto image = mitk::Image::New();
    unsigned int dim[3] = { 6u, 5u, 4u };
    image->Initialize(mitk::MakeScalarPixelType<short>(), 3, dim);

    mitk::ImageWriteAccessor accessor(image);
    std::fill_n(static_cast<short*>(accessor.GetData()), 6 * 5 * 4, short(7));

    mitk::Point3D origin;
    origin[0] = originX;
    origin[1] = -20.0;
    origin[2] = 3.5;
    image->GetGeometry()->SetOrigin(origin);
    return image;
  }

  mitk::MultiLabelSegmentation::Pointer BuildSegmentation(const mitk::Image* image)
  {
    auto seg = mitk::MultiLabelSegmentation::New();
    seg->Initialize(image);
    seg->AddLabel(mitk::Label::New(1, "Lesion 1"), 0, false, false);
    return seg;
  }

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

  mitk::SegmentationTaskList::Pointer LoadTaskList(const fs::path& path)
  {
    const auto loaded = mitk::IOUtil::Load(path.string());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), loaded.size());
    mitk::SegmentationTaskList::Pointer taskList = dynamic_cast<mitk::SegmentationTaskList*>(loaded[0].GetPointer());
    CPPUNIT_ASSERT(taskList.IsNotNull());
    return taskList;
  }
}

/** A task list with one single-image scene per task, written into a folder,
 *  read back, saved into and read from a project scene. */
class mitkSegmentationTaskListIOTestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(mitkSegmentationTaskListIOTestSuite);
  MITK_TEST(SceneTasksRoundTripThroughFolder);
  MITK_TEST(SaveTaskIntoMissingFolderThrows);
  MITK_TEST(TaskListInProjectSceneKeepsInputLocation);
  MITK_TEST(ReaderRejectsMissingSceneFile);
  MITK_TEST(CustomPropertiesSurviveProjectScene);
  CPPUNIT_TEST_SUITE_END();

  fs::path m_TempPath;
  std::vector<mitk::Image::Pointer> m_Images;

  mitk::SegmentationTaskList::Pointer BuildTaskList() const
  {
    auto taskList = mitk::SegmentationTaskList::New();
    taskList->SetProperty("name", mitk::StringProperty::New("case"));

    for (std::size_t k = 0; k < m_Images.size(); ++k)
    {
      mitk::SegmentationTaskList::Task task;
      task.SetName("TP" + std::to_string(k + 1));
      task.SetScene({ fs::path("images") / (std::to_string(k) + ".mitk"), ImageNodeName, "" });
      task.SetResult(fs::path("results") / (std::to_string(k) + ".nrrd"));
      taskList->AddTask(task);
    }

    return taskList;
  }

  /** Writes the scenes and case.json into the folder and returns the path of case.json. */
  fs::path WriteCase(const fs::path& folder) const
  {
    for (std::size_t k = 0; k < m_Images.size(); ++k)
      SaveSingleImageScene(m_Images[k], ImageNodeName, folder / "images" / (std::to_string(k) + ".mitk"));

    const auto casePath = folder / "case.json";
    mitk::IOUtil::Save(this->BuildTaskList(), casePath.string());
    return casePath;
  }

public:
  void setUp() override
  {
    m_TempPath = mitk::IOUtil::CreateTemporaryDirectory("mitk-SegmentationTaskListIOTest-XXXXXX");
    m_Images = { BuildImage(0.0), BuildImage(100.0) };
  }

  void tearDown() override
  {
    m_Images.clear();
    if (!m_TempPath.empty())
      itksys::SystemTools::RemoveADirectory(m_TempPath.string());
  }

  void SceneTasksRoundTripThroughFolder()
  {
    const auto folder = m_TempPath / "case";
    const auto casePath = this->WriteCase(folder);

    auto taskList = LoadTaskList(casePath);
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), taskList->GetNumberOfTasks());
    const auto name = taskList->GetProperty("name");
    CPPUNIT_ASSERT_MESSAGE("the task list keeps its name property", name.IsNotNull());
    CPPUNIT_ASSERT_EQUAL(std::string("case"), name->GetValueAsString());
    CPPUNIT_ASSERT_EQUAL(fs::path(casePath).lexically_normal(), taskList->GetInputLocation());

    fs::create_directories(folder / "results");
    for (std::size_t k = 0; k < 2; ++k)
    {
      const auto* task = taskList->GetTask(k);
      CPPUNIT_ASSERT_EQUAL("TP" + std::to_string(k + 1), task->GetName());
      CPPUNIT_ASSERT(task->HasScene());
      CPPUNIT_ASSERT_EQUAL(ImageNodeName, task->GetScene().Image);

      const auto scenePath = taskList->GetAbsolutePath(task->GetScene().Path);
      CPPUNIT_ASSERT(fs::exists(scenePath));
      auto scene = mitk::SceneIO::New()->LoadScene(scenePath.string());
      auto imageNode = scene->GetNamedNode(task->GetScene().Image);
      CPPUNIT_ASSERT(nullptr != imageNode);
      const auto* image = dynamic_cast<const mitk::Image*>(imageNode->GetData());
      CPPUNIT_ASSERT(nullptr != image);
      CPPUNIT_ASSERT(mitk::Equal(*m_Images[k]->GetGeometry(), *image->GetGeometry(), mitk::eps, true));

      CPPUNIT_ASSERT(!taskList->IsDone(k));
      taskList->SaveTask(k, BuildSegmentation(image));
      CPPUNIT_ASSERT(fs::exists(folder / "results" / (std::to_string(k) + ".nrrd")));
      CPPUNIT_ASSERT(taskList->IsDone(k));
    }
  }

  void SaveTaskIntoMissingFolderThrows()
  {
    auto taskList = LoadTaskList(this->WriteCase(m_TempPath / "case"));

    CPPUNIT_ASSERT_THROW_MESSAGE("SaveTask into a missing results folder throws",
      taskList->SaveTask(0, BuildSegmentation(m_Images[0])), mitk::Exception);
    CPPUNIT_ASSERT_MESSAGE("a failed SaveTask leaves the task undone", !taskList->IsDone(0));
  }

  void TaskListInProjectSceneKeepsInputLocation()
  {
    const auto folder = m_TempPath / "case";
    const auto casePath = this->WriteCase(folder);
    auto taskList = LoadTaskList(casePath);

    auto storage = mitk::StandaloneDataStorage::New();
    auto node = mitk::DataNode::New();
    node->SetData(taskList);
    node->SetName("case");
    storage->Add(node);

    const auto projectPath = m_TempPath / "project" / "project.mitk";
    fs::create_directories(projectPath.parent_path());
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(storage->GetAll(), storage, projectPath.string()));

    auto scene = mitk::SceneIO::New()->LoadScene(projectPath.string());
    auto taskListNodes = scene->GetSubset(mitk::TNodePredicateDataType<mitk::SegmentationTaskList>::New());
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), static_cast<std::size_t>(taskListNodes->Size()));
    auto* reloaded = dynamic_cast<mitk::SegmentationTaskList*>(taskListNodes->front()->GetData());
    CPPUNIT_ASSERT(nullptr != reloaded);

    CPPUNIT_ASSERT_EQUAL_MESSAGE("the task list in a project keeps the location of case.json",
      fs::path(casePath).lexically_normal(), reloaded->GetInputLocation());
    const auto name = reloaded->GetProperty("name");
    CPPUNIT_ASSERT_MESSAGE("the reloaded task list keeps its name property", name.IsNotNull());
    CPPUNIT_ASSERT_EQUAL(std::string("case"), name->GetValueAsString());
    CPPUNIT_ASSERT_EQUAL(std::size_t(2), reloaded->GetNumberOfTasks());
    CPPUNIT_ASSERT(fs::exists(reloaded->GetAbsolutePath(reloaded->GetTask(1)->GetScene().Path)));

    fs::create_directories(folder / "results");
    reloaded->SaveTask(1, BuildSegmentation(m_Images[1]));
    CPPUNIT_ASSERT_MESSAGE("SaveTask of the reloaded project writes into the case folder",
      fs::exists(folder / "results" / "1.nrrd"));
  }

  void ReaderRejectsMissingSceneFile()
  {
    const auto casePath = m_TempPath / "dangling" / "case.json";
    fs::create_directories(casePath.parent_path());
    mitk::IOUtil::Save(this->BuildTaskList(), casePath.string());

    CPPUNIT_ASSERT_THROW_MESSAGE("a task list whose scene files do not exist cannot be read",
      mitk::IOUtil::Load(casePath.string()), mitk::Exception);
  }

  void CustomPropertiesSurviveProjectScene()
  {
    auto seg = BuildSegmentation(m_Images[0]);
    seg->SetProperty("org.mitk.test.caseUID", mitk::StringProperty::New("1.2.3.4"));
    seg->SetProperty("org.mitk.test.taskIndex", mitk::IntProperty::New(2));

    auto taskList = LoadTaskList(this->WriteCase(m_TempPath / "case"));
    taskList->SetProperty("org.mitk.test.caseUID", mitk::StringProperty::New("1.2.3.4"));

    auto storage = mitk::StandaloneDataStorage::New();
    auto imageNode = mitk::DataNode::New();
    imageNode->SetData(m_Images[0]);
    imageNode->SetName(ImageNodeName);
    storage->Add(imageNode);

    auto segNode = mitk::DataNode::New();
    segNode->SetData(seg);
    segNode->SetName("segmentation");
    segNode->SetProperty("org.mitk.test.nodeTaskIndex", mitk::IntProperty::New(2));
    storage->Add(segNode, imageNode);

    auto taskListNode = mitk::DataNode::New();
    taskListNode->SetData(taskList);
    taskListNode->SetName("case");
    taskListNode->SetProperty("org.mitk.test.nodeCaseUID", mitk::StringProperty::New("1.2.3.4"));
    storage->Add(taskListNode);

    const auto projectPath = m_TempPath / "project" / "props.mitk";
    fs::create_directories(projectPath.parent_path());
    CPPUNIT_ASSERT(mitk::SceneIO::New()->SaveScene(storage->GetAll(), storage, projectPath.string()));

    auto scene = mitk::SceneIO::New()->LoadScene(projectPath.string());
    auto reloadedSegNode = scene->GetNamedNode("segmentation");
    CPPUNIT_ASSERT(nullptr != reloadedSegNode);
    const auto* reloadedSeg = reloadedSegNode->GetData();
    CPPUNIT_ASSERT_MESSAGE("the segmentation node keeps its data", nullptr != reloadedSeg);

    const auto segCaseUID = reloadedSeg->GetProperty("org.mitk.test.caseUID");
    CPPUNIT_ASSERT_MESSAGE("the segmentation keeps org.mitk.test.caseUID", segCaseUID.IsNotNull());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.4"), segCaseUID->GetValueAsString());

    const auto taskIndex = reloadedSeg->GetProperty("org.mitk.test.taskIndex");
    CPPUNIT_ASSERT_MESSAGE("the segmentation keeps org.mitk.test.taskIndex", taskIndex.IsNotNull());
    CPPUNIT_ASSERT(nullptr != dynamic_cast<const mitk::IntProperty*>(taskIndex.GetPointer()));
    CPPUNIT_ASSERT_EQUAL(std::string("2"), taskIndex->GetValueAsString());
    CPPUNIT_ASSERT(nullptr != dynamic_cast<const mitk::IntProperty*>(reloadedSegNode->GetProperty("org.mitk.test.nodeTaskIndex")));

    auto parents = scene->GetSources(reloadedSegNode);
    CPPUNIT_ASSERT_EQUAL(std::size_t(1), static_cast<std::size_t>(parents->Size()));
    CPPUNIT_ASSERT_EQUAL(ImageNodeName, parents->front()->GetName());

    auto reloadedTaskListNode = scene->GetNamedNode("case");
    CPPUNIT_ASSERT(nullptr != reloadedTaskListNode);
    CPPUNIT_ASSERT(nullptr != reloadedTaskListNode->GetProperty("org.mitk.test.nodeCaseUID"));
    const auto* reloadedTaskList = reloadedTaskListNode->GetData();
    CPPUNIT_ASSERT_MESSAGE("the task list node keeps its data", nullptr != reloadedTaskList);
    const auto caseUID = reloadedTaskList->GetProperty("org.mitk.test.caseUID");
    CPPUNIT_ASSERT_MESSAGE("a data property on the task list survives the project scene", caseUID.IsNotNull());
    CPPUNIT_ASSERT_EQUAL(std::string("1.2.3.4"), caseUID->GetValueAsString());
  }
};

MITK_TEST_SUITE_REGISTRATION(mitkSegmentationTaskListIO)
