/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "QmitkMxNTestSupport.h"
#include "QmitkTestQApplication.h"

#include <QmitkMxN3DCamera.h>
#include <QmitkMxNMultiWidget.h>
#include <QmitkRenderWindow.h>
#include <QmitkRenderWindowWidget.h>
#include <QmitkRenderWindowUtilityWidget.h>
#include <QmitkSynchronizedNodeSelectionWidget.h>

#include <mitkBaseRenderer.h>
#include <mitkException.h>
#include <mitkImageGenerator.h>
#include <mitkRenderingManager.h>
#include <mitkSliceNavigationController.h>
#include <mitkStandaloneDataStorage.h>
#include <mitkStepper.h>

#include <vtkCamera.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <mitkTestFixture.h>
#include <mitkTestingMacros.h>

#include <nlohmann/json.hpp>

#include <usModule.h>
#include <usModuleRegistry.h>
#include <usModuleResource.h>
#include <usModuleResourceStream.h>

#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QResizeEvent>

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

/**
 * Tests the v3 layout format on QmitkMxNMultiWidget:
 *   - The loader accepts "2.0" and "3.0" in one code path; a v2 document
 *     keeps its lenient treatment of unknown link keys while a "3.0"
 *     document has a closed `links` object (unknown keys, unknown
 *     modifiers, and misplaced or mistyped offsets throw).
 *   - Every link key parses in string and object form and
 *     round-trip through SerializeLayout / ApplyLayout, including the
 *     slice / zoom / pan offsets.
 *   - Strict mode requires every referenced group declared, across all
 *     dimensions; lazy mode does not.
 *   - Every "3.0" window carries `"time": "global"`, which the writer always
 *     writes; the reserved group 'global' is no target elsewhere and no
 *     `groups` key, in "2.0" documents either, and the cosmetics it keeps to
 *     itself are ignored on load.
 *   - A "3.0" window is closed as well; `render_mode` and `free` are
 *     validated, also across the windows of an orientation group.
 *   - The v3 documents shipped in the tree load.
 *   - A layout applied while data is loaded shows every cell in its declared
 *     view direction, initialized like a view set to that direction.
 */
class QmitkMxNLayoutV3TestSuite : public mitk::TestFixture
{
  CPPUNIT_TEST_SUITE(QmitkMxNLayoutV3TestSuite);

  MITK_TEST(V2Doc_UnknownLinkKey_Tolerated);
  MITK_TEST(V3Doc_UnknownLinkKey_Throws);
  MITK_TEST(V3Doc_MisplacedOffset_Throws);
  MITK_TEST(V3Doc_UnknownModifier_Throws);
  MITK_TEST(V3Doc_MistypedOffset_Throws);
  MITK_TEST(V3Doc_SelectionObjectForm_OK);
  MITK_TEST(V3Doc_TimeGlobal_StringAndObjectForm_OK);
  MITK_TEST(V3Doc_MissingTime_Throws);
  MITK_TEST(V3Doc_TimeOtherGroup_Throws);
  MITK_TEST(V3Doc_TimeOffset_Throws);
  MITK_TEST(V3_StrictMode_GlobalNeedsNoGroupsEntry);
  MITK_TEST(V2Doc_TimeKey_StillIgnored);
  MITK_TEST(Serialize_WritesTimeGlobalForEveryWindow);
  MITK_TEST(Serialize_NeverWritesGroupsGlobal);
  MITK_TEST(V3Doc_GlobalOnOtherLink_Throws);
  MITK_TEST(V3Doc_GroupsDeclaresGlobal_Throws);
  MITK_TEST(V2Doc_SelectionGlobal_Throws);
  MITK_TEST(V2Doc_GroupsDeclaresGlobal_Throws);
  MITK_TEST(ReservedId_CaseVariants_Throw);
  MITK_TEST(V3_RoundTrip_AllDimensionsAndOffsets);
  MITK_TEST(V3_RoundTrip_GlobalOnSliceAndCrosshair);
  MITK_TEST(V3Doc_ReservedGroupInAnySpelling_StoredAsGlobal);
  MITK_TEST(V3_StrictMode_NavGroupUndeclared_Throws);
  MITK_TEST(V3_LazyMode_NavLinks_OK);
  MITK_TEST(GroupCosmetics_RoundTripVerbatim);
  MITK_TEST(GroupCosmetics_AbsentStaysAbsent);
  MITK_TEST(GroupCosmetics_MalformedColorIgnored);
  MITK_TEST(GroupCosmetics_ColorInReservedBandIgnored);
  MITK_TEST(GroupCosmetics_ReservedDisplayNameIgnored);
  MITK_TEST(GroupCosmetics_UnknownEntryKeyTolerated);
  MITK_TEST(GroupCosmetics_SetWritesRoundTripAndLeaveLinksAlone);
  MITK_TEST(EmptyGroup_SurvivesSaveAndLoad);
  MITK_TEST(DeclaredEmptyGroup_KeepsItsCosmeticsToItself);
  MITK_TEST(LinkOnlyGroup_ClearedLastLink_NewGroupStartsClean);
  MITK_TEST(LinkOnlyGroup_Regrouped_NewGroupStartsClean);
  MITK_TEST(RemovedGroup_CosmeticSettersThrow);
  MITK_TEST(NavGroupWithSelectAll_IsRegistered);
  MITK_TEST(CuratedGroup_LoadsWithNothingSelected);
  MITK_TEST(EmptyNavEntry_GroupGoesWithItsLastLink);
  MITK_TEST(Apply_NotifiesSyncLinksOncePerLoad);
  MITK_TEST(Apply_ActiveCellIsFirstInDocumentOrder);
  MITK_TEST(V3Doc_UnknownWindowKey_Throws);
  MITK_TEST(V3Doc_UnknownRenderMode_Throws);
  MITK_TEST(V3Doc_FreeOn2DWindow_Throws);
  MITK_TEST(V3Doc_FreeAnd2DInOneOrientationGroup_Throws);
  MITK_TEST(V3Doc_FreeAndCanonicalInOneOrientationGroup_Throws);
  MITK_TEST(V3Doc_FreeOrientationGroup_LoadsAndRoundTrips);
  MITK_TEST(V3Doc_ThreeDWindows_Load);
  MITK_TEST(InTreeV3Documents_Load);
  MITK_TEST(InTreeV3Documents_TurnSharedPlanesTogether);
  MITK_TEST(Apply_WithDataLoaded_CellsShowTheirDeclaredDirection);
  MITK_TEST(Apply_NarrowWindow_ShowsItsWholePlane);
  MITK_TEST(SetLayout_NarrowNewWindows_ShowTheirWholePlane);
  MITK_TEST(AddGridColumn_NarrowNewWindows_ShowTheirWholePlane);
  MITK_TEST(AddGridRow_NarrowNewWindows_ShowTheirWholePlane);
  MITK_TEST(Apply_WhileHidden_EndsAsAppliedWhileShown);
  MITK_TEST(Apply_WhileHidden_ThreeDWindowInZoomGroup_EndsAsAppliedWhileShown);
  MITK_TEST(Apply_WhileHidden_FocusContextPreset_EndsAsAppliedWhileShown);
  MITK_TEST(Apply_WhileHidden_ThreeDWindowSortsFirst_ZoomGroupEndsAsAppliedWhileShown);
  MITK_TEST(Apply_WhileHidden_ThreeDWindowsAroundTwoD_ZoomGroupEndsAsAppliedWhileShown);
  MITK_TEST(Apply_WhileHidden_CameraSetBeforeShowIsKept);
  MITK_TEST(Apply_WhileHidden_PartialCameraChange_KeepsTheFit);
  MITK_TEST(Apply_WhileHidden_CameraPositionSetBeforeShow_KeepsTheGroupZoom);
  MITK_TEST(Apply_WhileHidden_PartialCameraChangeOnThreeDWindow_KeepsTheViewInitialization);
  MITK_TEST(Apply_WhileHidden_CamerasSetOnGroupMembers_EndAsSetWhileShown);
  MITK_TEST(Apply_WhileHidden_HiddenDuringTheDeferredFit_KeepsTheCameraAndFitsOnShow);
  MITK_TEST(Apply_WhileShowing_LeavesNoStaleFitForReusedIds);
  MITK_TEST(GridOperation_WhileShowing_FitsTheDeferredCellsAfterwards);
  MITK_TEST(GridOperations_QueuedCallDuringTheFit_FindsTheEditorBusy);
  MITK_TEST(Apply_DeclaredSizes_SetTheProportions);
  MITK_TEST(Apply_ThreeDWindow_FramesTheData);

  CPPUNIT_TEST_SUITE_END();

  mitk::DataStorage::Pointer m_DataStorage;
  mitk::DataNode::Pointer m_Node1;
  mitk::DataNode::Pointer m_Node2;

public:
  void setUp() override
  {
    EnsureQApplication();

    m_DataStorage = mitk::StandaloneDataStorage::New();

    // QmitkRenderWindowDataNodeTableModel comparator workaround (see
    // QmitkMxNSyncGroupApiTest for the long-form rationale).
    m_Node1 = mitk::DataNode::New();
    m_Node1->SetName("node1");
    m_Node1->SetIntProperty("layer", 0);
    m_DataStorage->Add(m_Node1);

    m_Node2 = mitk::DataNode::New();
    m_Node2->SetName("node2");
    m_Node2->SetIntProperty("layer", 1);
    m_DataStorage->Add(m_Node2);
  }

  void tearDown() override
  {
    m_Node1 = nullptr;
    m_Node2 = nullptr;
    m_DataStorage = nullptr;
  }

  /** Make a usable, initialized MxN editor wired to the test data storage. */
  std::unique_ptr<QmitkMxNMultiWidget> MakeEditor()
  {
    auto editor = std::make_unique<QmitkMxNMultiWidget>();
    editor->SetDataStorage(m_DataStorage);
    editor->InitializeMultiWidget();
    return editor;
  }

  /** Pumps the event loop so a shown widget is laid out and rendered. */
  static void Pump()
  {
    for (int i = 0; i < 20; ++i)
    {
      QCoreApplication::processEvents();
    }
  }

  /** Single-window document skeleton; callers patch version / links / groups. */
  static nlohmann::json SingleWindowDoc()
  {
    return nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial",
            "links": { "selection": "main", "time": "global" } }
        ]
      }
    })json");
  }

  static nlohmann::json& WindowLinks(nlohmann::json& doc, std::size_t childIndex = 0)
  {
    return doc["root"]["children"][childIndex]["links"];
  }

  /** Applying 'doc' fails with exactly 'message', and the editor keeps its cells. */
  void AssertLoadFails(const nlohmann::json& doc, const std::string& message)
  {
    auto editor = MakeEditor();
    const auto cellsBefore = editor->GetNumberOfRenderWindowWidgets();
    try
    {
      editor->ApplyLayout(doc);
    }
    catch (const mitk::Exception& e)
    {
      CPPUNIT_ASSERT_EQUAL(message, std::string(e.GetDescription()));
      CPPUNIT_ASSERT_EQUAL_MESSAGE("A refused document leaves the layout alone",
                                   cellsBefore, editor->GetNumberOfRenderWindowWidgets());
      return;
    }
    CPPUNIT_FAIL("The load must fail with: " + message);
  }

  /** The `links` objects of the windows below 'node', in pre-order. */
  static void CollectWindowLinks(const nlohmann::json& node, std::vector<nlohmann::json>& links)
  {
    if ("window" == node.value("type", std::string()))
    {
      links.push_back(node.at("links"));
    }
    for (const auto& child : node.value("children", nlohmann::json::array()))
    {
      CollectWindowLinks(child, links);
    }
  }

  void V2Doc_UnknownLinkKey_Tolerated()
  {
    auto doc = SingleWindowDoc();
    doc["version"] = "2.0";
    WindowLinks(doc)["slize"] = "nav";  // typo'd key: v2 files must keep loading

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
    CPPUNIT_ASSERT_MESSAGE("The ignored key must not materialize as a link",
      !editor->GetSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice).has_value());
  }

  void V3Doc_UnknownLinkKey_Throws()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["slize"] = "nav";

    auto editor = MakeEditor();
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
  }

  void V3Doc_MisplacedOffset_Throws()
  {
    // Crosshair accepts no offset (absolute propagation), nor does selection.
    for (const auto* dimension : { "crosshair", "orientation", "windowing", "lut", "selection" })
    {
      auto doc = SingleWindowDoc();
      WindowLinks(doc)[dimension] = nlohmann::json{ { "target", "nav" }, { "offset", 1 } };

      auto editor = MakeEditor();
      CPPUNIT_ASSERT_THROW_MESSAGE(std::string("offset on '") + dimension + "' must throw",
                                   editor->ApplyLayout(doc), mitk::Exception);
    }
  }

  void V3Doc_UnknownModifier_Throws()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["slice"] = nlohmann::json{ { "target", "nav" }, { "mirror", true } };

    auto editor = MakeEditor();
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
  }

  void V3Doc_MistypedOffset_Throws()
  {
    const nlohmann::json badOffsets[] = {
      { "slice", nlohmann::json::array({ 1, 2 }) },   // array on slice (wants integer)
      { "slice", 1.5 },                               // fraction on slice
      { "zoom", "double" },                           // string on zoom (wants number > 0)
      { "zoom", 0.0 },                                // zero factor is not a zoom relation
      { "zoom", -2.0 },
      { "pan", 5.0 },                                 // scalar on pan (wants [x, y])
      { "pan", nlohmann::json::array({ 1.0 }) },
      { "pan", nlohmann::json::array({ 1.0, 2.0, 3.0 }) },
      { "pan", nlohmann::json::array({ "a", "b" }) },
    };
    for (const auto& spec : badOffsets)
    {
      const auto dimension = spec[0].get<std::string>();
      auto doc = SingleWindowDoc();
      WindowLinks(doc)[dimension] = nlohmann::json{ { "target", "nav" }, { "offset", spec[1] } };

      auto editor = MakeEditor();
      CPPUNIT_ASSERT_THROW_MESSAGE("mistyped offset on '" + dimension + "' must throw",
                                   editor->ApplyLayout(doc), mitk::Exception);
    }
  }

  void V3Doc_SelectionObjectForm_OK()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["selection"] = nlohmann::json{ { "target", "main" } };

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    // The object form is accepted on load; the writer normalizes to the
    // string shorthand (selection carries no modifiers).
    const auto serialized = editor->SerializeLayout();
    CPPUNIT_ASSERT_EQUAL(std::string("main"),
      serialized.at("root").at("children").at(0).at("links").at("selection").get<std::string>());
  }

  void V3Doc_TimeGlobal_StringAndObjectForm_OK()
  {
    for (const auto& time : { nlohmann::json("global"), nlohmann::json{ { "target", "global" } } })
    {
      auto doc = SingleWindowDoc();
      WindowLinks(doc)["time"] = time;

      auto editor = MakeEditor();
      editor->ApplyLayout(doc);
      CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
    }
  }

  void V3Doc_MissingTime_Throws()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc).erase("time");
    AssertLoadFails(doc, "Layout window 'mxn__w0' is missing the required 'links.time'. Every window follows the "
                         "application's time, written as \"time\": \"global\".");
  }

  void V3Doc_TimeOtherGroup_Throws()
  {
    const std::pair<nlohmann::json, std::string> targets[] = {
      { "main", "main" },
      { nlohmann::json{ { "target", "nav" } }, "nav" },
    };
    for (const auto& [time, group] : targets)
    {
      auto doc = SingleWindowDoc();
      WindowLinks(doc)["time"] = time;
      AssertLoadFails(doc, "Layout window 'mxn__w0': 'links.time' targets group '" + group
                             + "', but time supports only the reserved group 'global'.");
    }
  }

  void V3Doc_TimeOffset_Throws()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["time"] = nlohmann::json{ { "target", "global" }, { "offset", 1 } };
    AssertLoadFails(doc, "Layout window 'mxn__w0': 'links.time' does not accept an 'offset' modifier.");
  }

  void V3_StrictMode_GlobalNeedsNoGroupsEntry()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } } };

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
  }

  void V2Doc_TimeKey_StillIgnored()
  {
    // A 2.0 document ignores every link key but selection; time is no exception.
    for (const auto& time : { nlohmann::json("global"), nlohmann::json("main"), nlohmann::json(5) })
    {
      auto doc = SingleWindowDoc();
      doc["version"] = "2.0";
      WindowLinks(doc)["time"] = time;

      auto editor = MakeEditor();
      editor->ApplyLayout(doc);
      CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
    }
  }

  void Serialize_WritesTimeGlobalForEveryWindow()
  {
    // A 2.0 document carries no time; whatever was loaded, the writer adds it.
    for (const auto* version : { "2.0", "3.0" })
    {
      auto doc = nlohmann::json::parse(R"json({
        "root": {
          "type": "split", "orientation": "horizontal",
          "children": [
            { "type": "window", "id": "mxn__w0", "view_direction": "axial",
              "links": { "selection": "main", "time": "global" } },
            { "type": "split", "orientation": "vertical",
              "children": [
                { "type": "window", "id": "mxn__w1", "view_direction": "sagittal",
                  "links": { "selection": "main", "time": "global" } },
                { "type": "window", "id": "mxn__w2", "view_direction": "coronal",
                  "links": { "selection": "other", "time": { "target": "global" } } }
              ] }
          ]
        }
      })json");
      doc["version"] = version;

      auto editor = MakeEditor();
      editor->ApplyLayout(doc);

      std::vector<nlohmann::json> links;
      CollectWindowLinks(editor->SerializeLayout().at("root"), links);
      CPPUNIT_ASSERT_EQUAL(std::size_t{ 3 }, links.size());
      for (const auto& windowLinks : links)
      {
        CPPUNIT_ASSERT_MESSAGE(std::string("time is written as the string form after a ") + version + " load",
                               windowLinks.contains("time") && nlohmann::json("global") == windowLinks.at("time"));
      }
    }
  }

  void Serialize_NeverWritesGroupsGlobal()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["slice"] = "nav";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto groups = editor->SerializeLayout().at("groups");
    CPPUNIT_ASSERT_MESSAGE("The reserved group takes no entry", !groups.contains("global"));
    CPPUNIT_ASSERT_MESSAGE("The other referenced groups stay declared", groups.contains("main") && groups.contains("nav"));
  }

  static std::string GlobalOnLinkMessage(const std::string& key)
  {
    return "Layout window 'mxn__w0': 'links." + key
           + "' targets the reserved group 'global'. 'global' is accepted only on: 'links.slice', 'links.time', "
             "'links.crosshair'.";
  }

  void V3Doc_GlobalOnOtherLink_Throws()
  {
    for (const auto* key : { "selection", "pan", "zoom", "orientation", "windowing", "lut" })
    {
      for (const auto& target : { nlohmann::json("global"), nlohmann::json{ { "target", "global" } } })
      {
        auto doc = SingleWindowDoc();
        WindowLinks(doc)[key] = target;
        AssertLoadFails(doc, GlobalOnLinkMessage(key));
      }
    }
  }

  static constexpr const char* GroupsDeclaresGlobalMessage =
    "Layout 'groups' declares the reserved group 'global'. It always exists and takes no entry.";

  void V3Doc_GroupsDeclaresGlobal_Throws()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } }, { "global", nlohmann::json::object() } };
    AssertLoadFails(doc, GroupsDeclaresGlobalMessage);
  }

  static constexpr const char* SelectionGlobalV2Message =
    "Layout window 'mxn__w0': 'links.selection' targets the reserved group 'global'. Rename the group; 'global' "
    "is reserved.";

  void V2Doc_SelectionGlobal_Throws()
  {
    auto doc = SingleWindowDoc();
    doc["version"] = "2.0";
    WindowLinks(doc)["selection"] = "global";
    AssertLoadFails(doc, SelectionGlobalV2Message);
  }

  void V2Doc_GroupsDeclaresGlobal_Throws()
  {
    auto doc = SingleWindowDoc();
    doc["version"] = "2.0";
    doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } }, { "global", { { "select_all", true } } } };
    AssertLoadFails(doc, GroupsDeclaresGlobalMessage);
  }

  void ReservedId_CaseVariants_Throw()
  {
    {
      auto doc = SingleWindowDoc();
      WindowLinks(doc)["selection"] = "Global";
      AssertLoadFails(doc, GlobalOnLinkMessage("selection"));
    }
    {
      auto doc = SingleWindowDoc();
      WindowLinks(doc)["zoom"] = nlohmann::json{ { "target", "gLoBaL" }, { "offset", 2.0 } };
      AssertLoadFails(doc, GlobalOnLinkMessage("zoom"));
    }
    {
      auto doc = SingleWindowDoc();
      doc["version"] = "2.0";
      WindowLinks(doc)["selection"] = "GLOBAL";
      AssertLoadFails(doc, SelectionGlobalV2Message);
    }
    for (const auto* version : { "2.0", "3.0" })
    {
      auto doc = SingleWindowDoc();
      doc["version"] = version;
      doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } }, { "Global", nlohmann::json::object() } };
      AssertLoadFails(doc, GroupsDeclaresGlobalMessage);
    }
  }

  void V3_RoundTrip_AllDimensionsAndOffsets()
  {
    const auto fixture = nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": {
        "main": { "select_all": true },
        "nav": {},
        "planes": {},
        "wl": {}
      },
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial",
            "links": { "selection": "main", "time": "global", "pan": "nav", "zoom": "nav", "slice": "nav",
                       "crosshair": "nav", "orientation": "planes",
                       "windowing": "wl", "lut": "wl" } },
          { "type": "window", "id": "mxn__w1", "view_direction": "axial",
            "links": { "selection": "main", "time": "global",
                       "pan":   { "target": "nav", "offset": [12.5, -3.0] },
                       "zoom":  { "target": "nav", "offset": 2.0 },
                       "slice": { "target": "nav", "offset": -1 },
                       "crosshair": "nav" } }
        ]
      }
    })json");

    auto editor = MakeEditor();
    editor->ApplyLayout(fixture);

    const auto roundTrip = editor->SerializeLayout();
    CPPUNIT_ASSERT_EQUAL(std::string("3.0"), roundTrip.at("version").get<std::string>());

    // Every referenced group is declared on the way out (strict mode).
    for (const auto* group : { "main", "nav", "planes", "wl" })
    {
      CPPUNIT_ASSERT_MESSAGE(std::string("groups dict must declare '") + group + "'",
                             roundTrip.at("groups").contains(group));
    }

    const auto& w0 = roundTrip.at("root").at("children").at(0).at("links");
    const auto& w1 = roundTrip.at("root").at("children").at(1).at("links");

    CPPUNIT_ASSERT_EQUAL(fixture.at("root").at("children").at(0).at("links"), w0);
    CPPUNIT_ASSERT_EQUAL(fixture.at("root").at("children").at(1).at("links"), w1);
  }

  void V3_RoundTrip_GlobalOnSliceAndCrosshair()
  {
    // Strict: 'groups' declares only the selection group; the reserved group takes no entry.
    const auto fixture = nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": { "main": { "select_all": true } },
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial",
            "links": { "selection": "main", "time": "global",
                       "slice": { "target": "global", "offset": -1 }, "crosshair": "global" } },
          { "type": "window", "id": "mxn__w1", "view_direction": "axial",
            "links": { "selection": "main", "time": "global", "slice": "global", "crosshair": "global" } }
        ]
      }
    })json");

    auto editor = MakeEditor();
    editor->ApplyLayout(fixture);

    for (const auto& info : editor->GetSyncGroupInfos())
    {
      CPPUNIT_ASSERT_MESSAGE("The reserved group is not among the user's groups", QmitkMxNGlobalGroupId != info.id);
    }

    const auto roundTrip = editor->SerializeLayout();
    CPPUNIT_ASSERT_MESSAGE("The reserved group takes no entry", !roundTrip.at("groups").contains("global"));
    CPPUNIT_ASSERT_EQUAL(fixture.at("root").at("children").at(0).at("links"),
                         roundTrip.at("root").at("children").at(0).at("links"));
    CPPUNIT_ASSERT_EQUAL(fixture.at("root").at("children").at(1).at("links"),
                         roundTrip.at("root").at("children").at(1).at("links"));

    editor->ApplyLayout(roundTrip);
    CPPUNIT_ASSERT_EQUAL(roundTrip, editor->SerializeLayout());
  }

  void V3Doc_ReservedGroupInAnySpelling_StoredAsGlobal()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["time"] = "Global";
    WindowLinks(doc)["slice"] = nlohmann::json{ { "target", "gLoBaL" }, { "offset", 1 } };
    WindowLinks(doc)["crosshair"] = "GLOBAL";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto slice = editor->GetSyncLink(QStringLiteral("mxn__w0"), QmitkMxNSyncDimension::Slice);
    const auto crosshair = editor->GetSyncLink(QStringLiteral("mxn__w0"), QmitkMxNSyncDimension::Crosshair);
    CPPUNIT_ASSERT(slice.has_value() && crosshair.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId), slice->group);
    CPPUNIT_ASSERT_EQUAL(std::string(QmitkMxNGlobalGroupId), crosshair->group);

    const auto links = editor->SerializeLayout().at("root").at("children").at(0).at("links");
    CPPUNIT_ASSERT_EQUAL(nlohmann::json("global"), links.at("time"));
    CPPUNIT_ASSERT_EQUAL((nlohmann::json{ { "target", "global" }, { "offset", 1 } }), links.at("slice"));
    CPPUNIT_ASSERT_EQUAL(nlohmann::json("global"), links.at("crosshair"));
  }

  void V3_StrictMode_NavGroupUndeclared_Throws()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } } };
    WindowLinks(doc)["slice"] = "nav";  // 'nav' not declared

    auto editor = MakeEditor();
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
  }

  void V3_LazyMode_NavLinks_OK()
  {
    auto doc = SingleWindowDoc();
    WindowLinks(doc)["slice"] = "nav";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto link = editor->GetSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT(link.has_value());
    CPPUNIT_ASSERT_EQUAL(std::string("nav"), link->group);
  }

  /** Document with a selection group and a nav group, both carrying cosmetics. */
  static nlohmann::json CosmeticsDoc()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true }, { "color", "#6FA8DC" }, { "name", "Navigation" } } },
      { "nav", { { "color", "#E1707A" } } }
    };
    WindowLinks(doc)["slice"] = "nav";
    return doc;
  }

  void GroupCosmetics_RoundTripVerbatim()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(CosmeticsDoc());

    CPPUNIT_ASSERT_EQUAL(std::string("Navigation"), editor->GetSyncGroupDisplayName("main"));
    CPPUNIT_ASSERT(QColor("#6FA8DC") == editor->GetSyncGroupColor("main"));
    CPPUNIT_ASSERT_EQUAL(std::string("nav"), editor->GetSyncGroupDisplayName("nav"));
    CPPUNIT_ASSERT(QColor("#E1707A") == editor->GetSyncGroupColor("nav"));

    const auto roundTrip = editor->SerializeLayout();
    // Verbatim: the hex string survives byte-for-byte, including case.
    CPPUNIT_ASSERT_EQUAL(std::string("#6FA8DC"),
      roundTrip.at("groups").at("main").at("color").get<std::string>());
    CPPUNIT_ASSERT_EQUAL(std::string("Navigation"),
      roundTrip.at("groups").at("main").at("name").get<std::string>());
    CPPUNIT_ASSERT_EQUAL(std::string("#E1707A"),
      roundTrip.at("groups").at("nav").at("color").get<std::string>());
    CPPUNIT_ASSERT_MESSAGE("No display name was set for 'nav'; none may be emitted",
      !roundTrip.at("groups").at("nav").contains("name"));
  }

  void GroupCosmetics_AbsentStaysAbsent()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{ { "main", { { "select_all", true } } } };

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    CPPUNIT_ASSERT_EQUAL(std::string("main"), editor->GetSyncGroupDisplayName("main"));
    CPPUNIT_ASSERT_MESSAGE("Default hue must be assigned without a persisted color",
      editor->GetSyncGroupColor("main").isValid());

    const auto roundTrip = editor->SerializeLayout();
    CPPUNIT_ASSERT(!roundTrip.at("groups").at("main").contains("color"));
    CPPUNIT_ASSERT(!roundTrip.at("groups").at("main").contains("name"));
  }

  void GroupCosmetics_MalformedColorIgnored()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true }, { "color", "red" }, { "name", 42 } } }
    };

    auto editor = MakeEditor();
    // A cosmetic field must never make a layout unloadable.
    editor->ApplyLayout(doc);

    CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
    CPPUNIT_ASSERT_MESSAGE("Malformed color falls back to the default hue",
      editor->GetSyncGroupColor("main").isValid());
    CPPUNIT_ASSERT_EQUAL(std::string("main"), editor->GetSyncGroupDisplayName("main"));

    const auto roundTrip = editor->SerializeLayout();
    CPPUNIT_ASSERT(!roundTrip.at("groups").at("main").contains("color"));
    CPPUNIT_ASSERT(!roundTrip.at("groups").at("main").contains("name"));
  }

  void GroupCosmetics_ColorInReservedBandIgnored()
  {
    // Near the reserved group's gray and near #424242, the color the reserved
    // group takes in the Light style.
    for (const auto* color : { "#C7C7C7", "#e8e8e8", "#a0a0a0", "#424242", "#303030" })
    {
      auto doc = SingleWindowDoc();
      doc["groups"] = nlohmann::json{ { "main", { { "select_all", true }, { "color", color } } } };

      auto editor = MakeEditor();
      editor->ApplyLayout(doc);

      const std::string what = std::string(" (") + color + ")";
      CPPUNIT_ASSERT_MESSAGE("The default hue applies" + what, QColor(color) != editor->GetSyncGroupColor("main"));
      CPPUNIT_ASSERT_MESSAGE("Nothing is written back" + what,
                             !editor->SerializeLayout().at("groups").at("main").contains("color"));
    }
  }

  void GroupCosmetics_ReservedDisplayNameIgnored()
  {
    for (const auto* name : { "Global", "global", " GLOBAL " })
    {
      auto doc = SingleWindowDoc();
      doc["groups"] = nlohmann::json{ { "main", { { "select_all", true }, { "name", name } } } };

      auto editor = MakeEditor();
      editor->ApplyLayout(doc);

      const std::string what = std::string(" ('") + name + "')";
      CPPUNIT_ASSERT_EQUAL_MESSAGE("The id is shown instead" + what, std::string("main"),
                                   editor->GetSyncGroupDisplayName("main"));
      CPPUNIT_ASSERT_MESSAGE("Nothing is written back" + what,
                             !editor->SerializeLayout().at("groups").at("main").contains("name"));
    }
  }

  void GroupCosmetics_UnknownEntryKeyTolerated()
  {
    // The loader stays lenient on group-entry keys (unlike the closed v3
    // 'links' object); the schema documents the shape for authors.
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true }, { "frobnicate", 1 } } }
    };

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    CPPUNIT_ASSERT_EQUAL(1u, editor->GetNumberOfRenderWindowWidgets());
  }

  void GroupCosmetics_SetWritesRoundTripAndLeaveLinksAlone()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(CosmeticsDoc());

    const auto linkBefore = editor->GetSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);

    editor->SetSyncGroupDisplayName("nav", "Detail");
    editor->SetSyncGroupColor("nav", QColor("#93C47D"));

    const auto linkAfter = editor->GetSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);
    CPPUNIT_ASSERT_MESSAGE("Cosmetic writes must not touch links",
      linkAfter.has_value() && linkAfter->group == linkBefore->group);

    const auto roundTrip = editor->SerializeLayout();
    CPPUNIT_ASSERT_EQUAL(std::string("Detail"),
      roundTrip.at("groups").at("nav").at("name").get<std::string>());
    CPPUNIT_ASSERT_EQUAL(std::string("#93c47d"),
      roundTrip.at("groups").at("nav").at("color").get<std::string>());
    CPPUNIT_ASSERT_MESSAGE("The URL-safe id itself never changes",
      roundTrip.at("groups").contains("nav"));

    // Empty display name reverts to the id.
    editor->SetSyncGroupDisplayName("nav", "");
    CPPUNIT_ASSERT_EQUAL(std::string("nav"), editor->GetSyncGroupDisplayName("nav"));

    CPPUNIT_ASSERT_THROW(editor->SetSyncGroupDisplayName("no-such-group", "x"), mitk::Exception);
    CPPUNIT_ASSERT_THROW(editor->SetSyncGroupColor("no-such-group", QColor("#000000")), mitk::Exception);
    CPPUNIT_ASSERT_THROW(editor->SetSyncGroupColor("nav", QColor()), mitk::Exception);
  }

  static const QmitkMxNMultiWidget::SyncGroupInfo* FindGroup(
    const std::vector<QmitkMxNMultiWidget::SyncGroupInfo>& infos, const std::string& id)
  {
    const auto it = std::find_if(infos.begin(), infos.end(), [&id](const auto& info) { return info.id == id; });
    return it != infos.end() ? &*it : nullptr;
  }

  void EmptyGroup_SurvivesSaveAndLoad()
  {
    // A group no window is in yet is still a card in the editor, so Save keeps it.
    auto editor = MakeEditor();
    editor->ApplyLayout(SingleWindowDoc());
    const auto index = editor->NextFreeSyncGroupIndex();
    editor->AddSynchronizationGroup(index);
    const auto id = editor->GetSyncGroupName(index);
    editor->SetSyncGroupDisplayName(id, "Tumor");
    editor->SetSyncGroupColor(id, QColor("#ff0000"));

    const auto saved = editor->SerializeLayout();
    CPPUNIT_ASSERT_MESSAGE("Save declares the empty group", saved.at("groups").contains(id));

    editor.reset();
    auto reloaded = MakeEditor();
    reloaded->ApplyLayout(saved);
    const auto infos = reloaded->GetSyncGroupInfos();
    const auto* group = FindGroup(infos, id);
    CPPUNIT_ASSERT_MESSAGE("The empty group is a card again after loading", nullptr != group);
    CPPUNIT_ASSERT_EQUAL(std::string("Tumor"), group->displayName);
    CPPUNIT_ASSERT(QColor("#ff0000") == group->color);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The default group stays the referenced one",
                                 std::string("main"), reloaded->GetDefaultSyncGroupName());
  }

  void DeclaredEmptyGroup_KeepsItsCosmeticsToItself()
  {
    // A declared group whose name a new group would derive from its index must
    // not lend that new group its color and name.
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true } } },
      { "g_3", { { "color", "#ff0000" }, { "name", "Tumor" } } }
    };
    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto infos = editor->GetSyncGroupInfos();
    const auto* declared = FindGroup(infos, "g_3");
    CPPUNIT_ASSERT_MESSAGE("The declared group is registered", nullptr != declared);
    CPPUNIT_ASSERT_EQUAL(std::string("Tumor"), declared->displayName);

    for (int created = 0; created < 2; ++created)
    {
      const auto index = editor->NextFreeSyncGroupIndex();
      editor->AddSynchronizationGroup(index);
      const auto id = editor->GetSyncGroupName(index);
      CPPUNIT_ASSERT_MESSAGE("A new group does not alias the declared one", "g_3" != id);
      CPPUNIT_ASSERT_EQUAL_MESSAGE("A new group carries no borrowed display name",
                                   id, editor->GetSyncGroupDisplayName(id));
    }
  }

  /** One window in "main", linked on slice to a link-only "g_2" that carries cosmetics. */
  static nlohmann::json LinkOnlyCosmeticsDoc()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true } } },
      { "g_2", { { "color", "#ff0000" }, { "name", "Tumor" } } }
    };
    WindowLinks(doc)["slice"] = "g_2";
    return doc;
  }

  /** Creates a group under a derived name and asserts it shows nothing of a former "g_2". */
  static void AssertNewGroupStartsClean(QmitkMxNMultiWidget& editor)
  {
    const auto index = editor.NextFreeSyncGroupIndex();
    editor.AddSynchronizationGroup(index);
    const auto id = editor.GetSyncGroupName(index);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The new group takes the name the vanished group had",
                                 std::string("g_2"), id);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("A new group carries no display name of a vanished group",
                                 id, editor.GetSyncGroupDisplayName(id));
    const auto infos = editor.GetSyncGroupInfos();
    const auto* group = FindGroup(infos, id);
    CPPUNIT_ASSERT(nullptr != group);
    CPPUNIT_ASSERT_MESSAGE("A new group carries no color of a vanished group", !group->hasExplicitColor);
  }

  void LinkOnlyGroup_ClearedLastLink_NewGroupStartsClean()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(LinkOnlyCosmeticsDoc());
    editor->ClearSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);

    AssertNewGroupStartsClean(*editor);
  }

  void LinkOnlyGroup_Regrouped_NewGroupStartsClean()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(LinkOnlyCosmeticsDoc());
    editor->SetSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice, "main");

    AssertNewGroupStartsClean(*editor);
  }

  void RemovedGroup_CosmeticSettersThrow()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(SingleWindowDoc());
    const auto index = editor->NextFreeSyncGroupIndex();
    editor->AddSynchronizationGroup(index);
    const auto removed = editor->GetSyncGroupName(index);
    editor->RemoveSynchronizationGroup(removed);

    CPPUNIT_ASSERT_THROW_MESSAGE("A removed group cannot be renamed",
      editor->SetSyncGroupDisplayName(removed, "Tumor"), mitk::Exception);
    CPPUNIT_ASSERT_THROW_MESSAGE("A removed group cannot be recolored",
      editor->SetSyncGroupColor(removed, QColor("#ff0000")), mitk::Exception);

    editor.reset();
    auto linkOnly = MakeEditor();
    linkOnly->ApplyLayout(LinkOnlyCosmeticsDoc());
    linkOnly->ClearSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);

    CPPUNIT_ASSERT_THROW_MESSAGE("A link-only group without links cannot be renamed",
      linkOnly->SetSyncGroupDisplayName("g_2", "Lesion"), mitk::Exception);
    CPPUNIT_ASSERT_THROW_MESSAGE("A link-only group without links cannot be recolored",
      linkOnly->SetSyncGroupColor("g_2", QColor("#00ff00")), mitk::Exception);
  }

  void NavGroupWithSelectAll_IsRegistered()
  {
    // An entry with select_all describes a group of its own, as SerializeLayout
    // writes it for a registered group that only navigation links reach.
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true } } },
      { "nav", { { "select_all", false } } }
    };
    WindowLinks(doc)["slice"] = "nav";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    editor->ClearSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);

    const auto infos = editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT_MESSAGE("The group outlives its last link", nullptr != FindGroup(infos, "nav"));
    const auto saved = editor->SerializeLayout();
    CPPUNIT_ASSERT_MESSAGE("Save keeps the group", saved.at("groups").contains("nav"));
    CPPUNIT_ASSERT_MESSAGE("Save keeps its select_all",
      saved.at("groups").at("nav").contains("select_all")
        && false == saved.at("groups").at("nav").at("select_all").get<bool>());
  }

  void CuratedGroup_LoadsWithNothingSelected()
  {
    // A document cannot name nodes, so a curated group has nothing to start
    // from but an empty selection; its owner populates it explicitly.
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "groups": { "everything": { "select_all": true }, "picked": { "select_all": false } },
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__all", "view_direction": "axial", "links": { "selection": "everything", "time": "global" } },
          { "type": "window", "id": "mxn__picked0", "view_direction": "axial", "links": { "selection": "picked", "time": "global" } },
          { "type": "window", "id": "mxn__picked1", "view_direction": "sagittal", "links": { "selection": "picked", "time": "global" } }
        ]
      }
    })json");

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto selectionOf = [&editor](const char* id)
      {
        return editor->GetRenderWindowWidget(QString(id))->GetUtilityWidget()->GetNodeSelectionWidget();
      };
    const auto rendererOf = [&editor](const char* id)
      {
        return mitk::BaseRenderer::GetInstance(editor->GetRenderWindowWidget(QString(id))->GetRenderWindow()->GetVtkRenderWindow());
      };

    CPPUNIT_ASSERT_EQUAL(2, static_cast<int>(selectionOf("mxn__all")->GetSelectedNodes().size()));

    for (const auto* id : { "mxn__picked0", "mxn__picked1" })
    {
      CPPUNIT_ASSERT(!selectionOf(id)->GetSelectAll());
      CPPUNIT_ASSERT_MESSAGE(std::string(id) + " selects nothing", selectionOf(id)->GetSelectedNodes().isEmpty());
      CPPUNIT_ASSERT(!m_Node1->IsVisible(rendererOf(id)));
      CPPUNIT_ASSERT(!m_Node2->IsVisible(rendererOf(id)));
    }

    auto late = mitk::DataNode::New();
    late->SetName("late");
    late->SetIntProperty("layer", 2);
    m_DataStorage->Add(late);
    CPPUNIT_ASSERT_MESSAGE("a node added later stays out of the curated cells", !late->IsVisible(rendererOf("mxn__picked0")));
    CPPUNIT_ASSERT(late->IsVisible(rendererOf("mxn__all")));
    m_DataStorage->Remove(late);
  }

  void EmptyNavEntry_GroupGoesWithItsLastLink()
  {
    auto doc = SingleWindowDoc();
    doc["groups"] = nlohmann::json{
      { "main", { { "select_all", true } } },
      { "nav", nlohmann::json::object() }
    };
    WindowLinks(doc)["slice"] = "nav";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    const auto linked = editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT(nullptr != FindGroup(linked, "nav"));

    editor->ClearSyncLink("mxn__w0", QmitkMxNSyncDimension::Slice);
    const auto unlinked = editor->GetSyncGroupInfos();
    CPPUNIT_ASSERT_MESSAGE("A link-only group goes with its last link",
                           nullptr == FindGroup(unlinked, "nav"));
    CPPUNIT_ASSERT_MESSAGE("Save does not declare a group that is gone",
                           !editor->SerializeLayout().at("groups").contains("nav"));
  }

  /** A grid document of 'rows' x 'columns' windows, all in the 'main' group. */
  static nlohmann::json GridDoc(int rows, int columns)
  {
    auto rowNodes = nlohmann::json::array();
    for (int r = 0; r < rows; ++r)
    {
      auto windows = nlohmann::json::array();
      for (int c = 0; c < columns; ++c)
      {
        windows.push_back({ { "type", "window" },
                            { "id", "mxn__r" + std::to_string(r) + "c" + std::to_string(c) },
                            { "view_direction", "axial" },
                            { "links", { { "selection", "main" }, { "time", "global" } } } });
      }
      rowNodes.push_back({ { "type", "split" }, { "orientation", "horizontal" }, { "children", windows } });
    }
    return { { "version", "3.0" },
             { "root", { { "type", "split" }, { "orientation", "vertical" }, { "children", rowNodes } } } };
  }

  /** How often SyncLinksChanged fires while 'editor' loads 'doc'. */
  static int SyncNotificationsDuringLoad(QmitkMxNMultiWidget& editor, const nlohmann::json& doc)
  {
    int count = 0;
    const auto connection = QObject::connect(&editor, &QmitkMxNMultiWidget::SyncLinksChanged,
                                             [&count]() { ++count; });
    editor.ApplyLayout(doc);
    QObject::disconnect(connection);
    return count;
  }

  void Apply_NotifiesSyncLinksOncePerLoad()
  {
    // Every listener repaints every cell per notification, so a per-cell
    // notification would make a load quadratic in the number of cells.
    auto editor = MakeEditor();
    const int single = SyncNotificationsDuringLoad(*editor, GridDoc(1, 1));
    const int grid = SyncNotificationsDuringLoad(*editor, GridDoc(4, 4));

    CPPUNIT_ASSERT_EQUAL_MESSAGE("A 4x4 load notifies as often as a 1x1 load", single, grid);
  }

  void Apply_ActiveCellIsFirstInDocumentOrder()
  {
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__zeta",  "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
          { "type": "window", "id": "mxn__alpha", "view_direction": "axial", "links": { "selection": "main", "time": "global" } }
        ]
      }
    })json");

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);

    const auto active = editor->GetActiveRenderWindowWidget();
    CPPUNIT_ASSERT(nullptr != active);
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The first window of the document is active, not the first id in sort order",
                                 std::string("mxn__zeta"), active->GetWidgetName().toStdString());
  }

  void V3Doc_UnknownWindowKey_Throws()
  {
    auto doc = SingleWindowDoc();
    doc["root"]["children"][0]["rendermode"] = "3d";  // typo'd key

    auto editor = MakeEditor();
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
  }

  void V3Doc_UnknownRenderMode_Throws()
  {
    for (const auto& renderMode : { nlohmann::json("4d"), nlohmann::json(3) })
    {
      auto doc = SingleWindowDoc();
      doc["root"]["children"][0]["render_mode"] = renderMode;

      auto editor = MakeEditor();
      CPPUNIT_ASSERT_THROW_MESSAGE("render_mode " + renderMode.dump() + " must throw",
                                   editor->ApplyLayout(doc), mitk::Exception);
    }
  }

  void V3Doc_FreeOn2DWindow_Throws()
  {
    for (const auto* renderMode : { "2d", "" })
    {
      auto doc = SingleWindowDoc();
      doc["root"]["children"][0]["view_direction"] = "free";
      if (std::string(renderMode).size() > 0)
      {
        doc["root"]["children"][0]["render_mode"] = renderMode;
      }

      auto editor = MakeEditor();
      CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
    }
  }

  /** Two windows linked on orientation; callers patch modes and directions. */
  static nlohmann::json OrientationGroupDoc()
  {
    return nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": {
        "type": "split", "orientation": "horizontal",
        "children": [
          { "type": "window", "id": "mxn__w0", "view_direction": "axial", "render_mode": "3d",
            "links": { "selection": "main", "time": "global", "orientation": "planes" } },
          { "type": "window", "id": "mxn__w1", "view_direction": "axial", "render_mode": "3d",
            "links": { "selection": "main", "time": "global", "orientation": "planes" } }
        ]
      }
    })json");
  }

  void V3Doc_FreeAnd2DInOneOrientationGroup_Throws()
  {
    auto doc = OrientationGroupDoc();
    doc["root"]["children"][0]["view_direction"] = "free";
    doc["root"]["children"][1].erase("render_mode");

    auto editor = MakeEditor();
    editor->ApplyLayout(SingleWindowDoc());
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
    CPPUNIT_ASSERT_MESSAGE("A rejected document leaves the previous layout in place",
                           nullptr != editor->GetRenderWindowWidget("mxn__w0")
                             && QmitkMxNMultiWidget::RenderMode::TwoD == editor->GetRenderMode("mxn__w0"));
  }

  void V3Doc_FreeAndCanonicalInOneOrientationGroup_Throws()
  {
    auto doc = OrientationGroupDoc();
    doc["root"]["children"][1]["view_direction"] = "free";

    auto editor = MakeEditor();
    CPPUNIT_ASSERT_THROW(editor->ApplyLayout(doc), mitk::Exception);
  }

  void V3Doc_FreeOrientationGroup_LoadsAndRoundTrips()
  {
    auto doc = OrientationGroupDoc();
    doc["root"]["children"][0]["view_direction"] = "free";
    doc["root"]["children"][1]["view_direction"] = "free";

    auto editor = MakeEditor();
    editor->ApplyLayout(doc);
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::ViewDirection::Free == editor->GetViewDirection("mxn__w0"));
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::ViewDirection::Free == editor->GetViewDirection("mxn__w1"));
    CPPUNIT_ASSERT(editor->GetSyncLink("mxn__w1", QmitkMxNSyncDimension::Orientation).has_value());

    const auto saved = editor->SerializeLayout();
    for (const auto& child : saved["root"]["children"])
    {
      CPPUNIT_ASSERT_EQUAL(std::string("free"), child["view_direction"].get<std::string>());
      CPPUNIT_ASSERT_EQUAL(std::string("planes"), child["links"]["orientation"].get<std::string>());
    }
  }

  void V3Doc_ThreeDWindows_Load()
  {
    auto editor = MakeEditor();
    editor->ApplyLayout(OrientationGroupDoc());
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::RenderMode::ThreeD == editor->GetRenderMode("mxn__w0"));
    CPPUNIT_ASSERT(QmitkMxNMultiWidget::ViewDirection::Axial == editor->GetViewDirection("mxn__w1"));
  }

  static nlohmann::json ReadJson(const std::string& path)
  {
    std::ifstream stream(path);
    CPPUNIT_ASSERT_MESSAGE("Cannot open " + path, stream.good());
    return nlohmann::json::parse(stream);
  }

  /** Every 3.0 document in the tree that is applied as it is: the presets, the schema's
   *  examples and the REST examples, each with what it is. */
  static std::vector<std::pair<std::string, nlohmann::json>> InTreeV3Documents()
  {
    std::vector<std::pair<std::string, nlohmann::json>> documents;

    // Every shipped preset, found the way the layout selection widget finds them.
    const auto presets =
      us::ModuleRegistry::GetModule("MitkQtWidgets")->FindResources("/", "mxnLayout_*.json", false);
    CPPUNIT_ASSERT_MESSAGE("The module ships presets", !presets.empty());
    for (const auto& resource : presets)
    {
      us::ModuleResourceStream resourceStream(resource);
      documents.emplace_back(resource.GetName(), nlohmann::json::parse(resourceStream));
    }

    const auto schema = ReadJson(MITK_MXN_LAYOUT_V3_SCHEMA_PATH);
    for (const auto& example : schema.at("examples"))
    {
      documents.emplace_back("schema example '" + example.value("name", std::string()) + "'", example);
    }

    const auto openApi = ReadJson(MITK_REST_API_OPENAPI_PATH);
    const auto& layoutPath = openApi.at("paths").at("/rendering/editors/mxn/layout");
    documents.emplace_back("openapi.json GET layout example",
      layoutPath.at("get").at("responses").at("200").at("content").at("application/json").at("example"));
    documents.emplace_back("openapi.json PUT layout example",
      layoutPath.at("put").at("requestBody").at("content").at("application/json").at("example"));
    return documents;
  }

  void InTreeV3Documents_Load()
  {
    for (const auto& [what, document] : InTreeV3Documents())
    {
      auto editor = MakeEditor();
      try
      {
        editor->ApplyLayout(document);
      }
      catch (const mitk::Exception& e)
      {
        CPPUNIT_FAIL(what + " does not load: " + e.GetDescription());
      }
    }
  }

  void InTreeV3Documents_TurnSharedPlanesTogether()
  {
    for (const auto& [what, document] : InTreeV3Documents())
    {
      auto editor = MakeEditor();
      editor->ApplyLayout(document);
      QmitkMxNTest::AssertSharedPlanesTurnTogether(*editor, " in " + what);
    }
  }

  void Apply_WithDataLoaded_CellsShowTheirDeclaredDirection()
  {
    // Every new cell initializes itself on construction from the loaded data,
    // in its own default direction. The document's direction must replace that
    // state completely: the plane, and the slice and camera fitted to it. The
    // extents differ per axis, so a camera fitted for another direction shows.
    auto image = mitk::ImageGenerator::GenerateGradientImage<short>(24, 16, 8, 1.0f, 1.0f, 1.0f);
    auto imageNode = mitk::DataNode::New();
    imageNode->SetName("image");
    imageNode->SetData(image);
    imageNode->SetIntProperty("layer", 2);
    m_DataStorage->Add(imageNode);

    auto editor = MakeEditor();
    editor->resize(900, 300);
    editor->show();
    Pump();

    editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__axial", "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__sagittal", "view_direction": "sagittal", "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__coronal", "view_direction": "coronal", "links": { "selection": "main", "time": "global" } }
      ] }
    })json"));
    Pump();

    const std::pair<const char*, int> expectations[] = {
      { "mxn__axial", 2 }, { "mxn__sagittal", 0 }, { "mxn__coronal", 1 }
    };
    for (const auto& [id, normalAxis] : expectations)
    {
      const std::string where = std::string(" (cell ") + id + ")";
      auto* renderWindow = editor->GetRenderWindowWidget(QString::fromLatin1(id))->GetRenderWindow();
      auto* renderer = mitk::BaseRenderer::GetInstance(renderWindow->GetVtkRenderWindow());

      auto normal = renderer->GetCurrentWorldPlaneGeometry()->GetNormal();
      normal.Normalize();
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The cell shows its declared direction" + where,
                                           1.0, std::abs(normal[normalAxis]), 1e-6);

      // A view freshly initialized in that direction is the reference for the
      // slice and the camera.
      auto* sliceNavigation = renderer->GetSliceNavigationController();
      const auto slice = sliceNavigation->GetStepper()->GetPos();
      auto* camera = renderer->GetVtkRenderer()->GetActiveCamera();
      const double parallelScale = camera->GetParallelScale();
      double focalPoint[3];
      camera->GetFocalPoint(focalPoint);

      mitk::RenderingManager::GetInstance()->InitializeView(renderWindow->GetVtkRenderWindow(),
                                                            sliceNavigation->GetInputWorldTimeGeometry());
      Pump();

      CPPUNIT_ASSERT_EQUAL_MESSAGE("The slice is the one a fresh view selects" + where,
                                   sliceNavigation->GetStepper()->GetPos(), slice);
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera is fitted to the declared direction" + where,
                                           camera->GetParallelScale(), parallelScale, 1e-6);
      double freshFocalPoint[3];
      camera->GetFocalPoint(freshFocalPoint);
      for (int i = 0; i < 3; ++i)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera is centered like a fresh view" + where,
                                             freshFocalPoint[i], focalPoint[i], 1e-6);
      }
    }
  }

  /**
   * Stands in for the GL widget, which never sizes its VTK window headless:
   * every render window's VTK window takes the size the window is laid out to.
   */
  class VtkSizeFollowsWidget : public QObject
  {
  public:
    VtkSizeFollowsWidget()
    {
      QCoreApplication::instance()->installEventFilter(this);
    }
    ~VtkSizeFollowsWidget() override
    {
      QCoreApplication::instance()->removeEventFilter(this);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
      if (QEvent::Resize == event->type())
      {
        if (auto* renderWindow = qobject_cast<QmitkRenderWindow*>(watched))
        {
          const auto size = static_cast<QResizeEvent*>(event)->size();
          renderWindow->GetVtkRenderWindow()->SetSize(size.width(), size.height());
        }
      }
      return false;
    }
  };

  /** A 16 x 16 mm axial plane: a fit to its height has a half-height of 8 mm. */
  void AddSquareImage()
  {
    auto imageNode = mitk::DataNode::New();
    imageNode->SetName("image");
    imageNode->SetData(mitk::ImageGenerator::GenerateGradientImage<short>(16, 16, 8, 1.0f, 1.0f, 1.0f));
    imageNode->SetIntProperty("layer", 2);
    m_DataStorage->Add(imageNode);
  }

  /** The half-height at which the cell shows its whole plane and no more. */
  static double FittedHalfHeight(mitk::BaseRenderer* renderer)
  {
    const auto* plane = renderer->GetCurrentWorldPlaneGeometry();
    const double widthInMM = plane->GetExtentInMM(0);
    double heightInMM = plane->GetExtentInMM(1);
    const double displayWidth = renderer->GetViewportSize()[0];
    const double displayHeight = renderer->GetViewportSize()[1];
    if (displayWidth / widthInMM < displayHeight / heightInMM)
    {
      heightInMM = widthInMM / displayWidth * displayHeight;
    }
    return heightInMM * 0.5;
  }

  static void AssertShowsWholePlane(const QmitkMxNMultiWidget& editor, const QString& windowId)
  {
    auto* renderer = mitk::BaseRenderer::GetInstance(
      editor.GetRenderWindowWidget(windowId)->GetRenderWindow()->GetVtkRenderWindow());
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The window shows its whole plane (" + windowId.toStdString() + ")",
                                         FittedHalfHeight(renderer),
                                         renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale(), 1e-6);
  }

  void Apply_NarrowWindow_ShowsItsWholePlane()
  {
    // A cell fits its camera when it is constructed, before the editor has laid
    // it out. Core narrows a fit when a window shrinks but never widens it, so
    // a window laid out narrower than it was constructed would show its plane
    // cut off at the sides. The wide window is the control.
    AddSquareImage();
    auto editor = MakeEditor();
    editor->resize(900, 600);
    editor->show();
    Pump();
    const VtkSizeFollowsWidget vtkSizes;

    editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__narrow", "size": 20, "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__wide", "size": 80, "view_direction": "axial", "links": { "selection": "main", "time": "global" } }
      ] }
    })json"));
    Pump();

    auto* narrow = mitk::BaseRenderer::GetInstance(
      editor->GetRenderWindowWidget("mxn__narrow")->GetRenderWindow()->GetVtkRenderWindow());
    CPPUNIT_ASSERT_MESSAGE("Fixture: the narrow window is fitted to its width", FittedHalfHeight(narrow) > 8.5);
    AssertShowsWholePlane(*editor, "mxn__narrow");
    AssertShowsWholePlane(*editor, "mxn__wide");
  }

  static std::vector<QString> WindowIds(const QmitkMxNMultiWidget& editor)
  {
    std::vector<QString> ids;
    for ([[maybe_unused]] const auto& [windowId, cell] : editor.GetRenderWindowWidgets())
    {
      ids.push_back(windowId);
    }
    return ids;
  }

  /** A cell that already existed keeps its zoom; only the new ones are checked. */
  static void AssertNewWindowsShowTheirWholePlane(const QmitkMxNMultiWidget& editor,
                                                  const std::vector<QString>& existing)
  {
    const auto ids = WindowIds(editor);
    CPPUNIT_ASSERT_MESSAGE("Fixture: windows were added", ids.size() > existing.size());
    for (const auto& windowId : ids)
    {
      if (std::find(existing.begin(), existing.end(), windowId) == existing.end())
      {
        AssertShowsWholePlane(editor, windowId);
      }
    }
  }

  /** A shown editor of the given size, holding the square image. */
  std::unique_ptr<QmitkMxNMultiWidget> MakeShownEditor(int width, int height)
  {
    AddSquareImage();
    auto editor = MakeEditor();
    editor->resize(width, height);
    editor->show();
    Pump();
    return editor;
  }

  void SetLayout_NarrowNewWindows_ShowTheirWholePlane()
  {
    // The grid picker's new cells are constructed before they are laid out,
    // like a loaded layout's.
    auto editor = MakeShownEditor(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    const auto existing = WindowIds(*editor);

    editor->SetLayout(1, 4);
    Pump();

    CPPUNIT_ASSERT_EQUAL(4u, editor->GetNumberOfRenderWindowWidgets());
    AssertNewWindowsShowTheirWholePlane(*editor, existing);
  }

  void AddGridColumn_NarrowNewWindows_ShowTheirWholePlane()
  {
    // A column added to a narrow editor makes windows taller than wide.
    auto editor = MakeShownEditor(400, 600);
    const VtkSizeFollowsWidget vtkSizes;
    const auto existing = WindowIds(*editor);

    editor->AddGridColumn();
    Pump();

    AssertNewWindowsShowTheirWholePlane(*editor, existing);
  }

  void AddGridRow_NarrowNewWindows_ShowTheirWholePlane()
  {
    // A row added to a tall editor makes windows taller than wide.
    auto editor = MakeShownEditor(300, 900);
    const VtkSizeFollowsWidget vtkSizes;
    const auto existing = WindowIds(*editor);

    editor->AddGridRow();
    Pump();

    AssertNewWindowsShowTheirWholePlane(*editor, existing);
  }

  /** The cameras' parallel scales after applying 'doc' to an editor that is
   *  shown before or only after the layout is applied. */
  std::map<QString, double> ParallelScalesAfterApplying(const nlohmann::json& doc, bool shownBefore)
  {
    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    if (shownBefore)
    {
      editor->show();
      Pump();
    }
    editor->ApplyLayout(doc);
    editor->show();
    Pump();

    std::map<QString, double> scales;
    for (const auto& windowId : WindowIds(*editor))
    {
      auto* renderer = mitk::BaseRenderer::GetInstance(
        editor->GetRenderWindowWidget(windowId)->GetRenderWindow()->GetVtkRenderWindow());
      scales[windowId] = renderer->GetVtkRenderer()->GetActiveCamera()->GetParallelScale();
    }
    return scales;
  }

  void Apply_WhileHidden_EndsAsAppliedWhileShown()
  {
    // A layout can reach a display before it is shown: an editor's initial
    // layout, a preset applied on opening, a call while the editor's tab is
    // hidden. The windows must end as if it had been applied while shown -
    // fitted to their size, a zoom group converged on its seed.
    AddSquareImage();
    for (const bool zoomGroup : { false, true })
    {
      auto doc = nlohmann::json::parse(R"json({
        "version": "3.0",
        "root": { "type": "split", "orientation": "horizontal", "children": [
          { "type": "window", "id": "mxn__narrow", "size": 20, "view_direction": "axial",
            "links": { "selection": "main", "time": "global" } },
          { "type": "window", "id": "mxn__wide", "size": 80, "view_direction": "axial",
            "links": { "selection": "main", "time": "global" } }
        ] }
      })json");
      if (zoomGroup)
      {
        doc["root"]["children"][0]["links"]["zoom"] = "z";
        doc["root"]["children"][1]["links"]["zoom"] = "z";
      }
      const std::string where = zoomGroup ? " (zoom group)" : " (no zoom group)";

      const auto shown = this->ParallelScalesAfterApplying(doc, true);
      const auto hidden = this->ParallelScalesAfterApplying(doc, false);

      CPPUNIT_ASSERT_EQUAL_MESSAGE("The same windows" + where, shown.size(), hidden.size());
      for (const auto& [windowId, scale] : shown)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera of " + windowId.toStdString() + where, scale,
                                             hidden.at(windowId), 1e-6);
      }
    }
  }

  /** The parallel scale and focal point of a window's camera. */
  struct CameraValues
  {
    double scale = 0.0;
    mitk::Point3D focalPoint;
  };

  /** The cameras of the 2D windows after applying 'doc' to an editor of 'size' that is shown
   *  before or only after the layout is applied. With 'slicesKeptByTheShow', the 2D windows'
   *  slice positions of an editor shown only afterwards must be the ones the apply set. */
  std::map<QString, CameraValues> TwoDCamerasAfterApplying(const nlohmann::json& doc, bool shownBefore,
                                                           const QSize& size, bool slicesKeptByTheShow)
  {
    auto editor = MakeEditor();
    editor->resize(size);
    const VtkSizeFollowsWidget vtkSizes;
    if (shownBefore)
    {
      editor->show();
      Pump();
    }
    editor->ApplyLayout(doc);
    std::map<QString, unsigned int> slicesBeforeTheShow;
    for (const auto& windowId : WindowIds(*editor))
    {
      slicesBeforeTheShow[windowId] =
        editor->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetStepper()->GetPos();
    }
    editor->show();
    Pump();

    std::map<QString, CameraValues> cameras;
    for (const auto& windowId : WindowIds(*editor))
    {
      if (QmitkMxNMultiWidget::RenderMode::ThreeD == editor->GetRenderMode(windowId))
      {
        continue;
      }
      if (!shownBefore && slicesKeptByTheShow)
      {
        CPPUNIT_ASSERT_EQUAL_MESSAGE("The show keeps the slice of " + windowId.toStdString(),
                                     slicesBeforeTheShow.at(windowId),
                                     editor->GetRenderWindowWidget(windowId)->GetSliceNavigationController()->GetStepper()->GetPos());
      }
      auto* camera = CameraOf(*editor, windowId);
      CameraValues values;
      values.scale = camera->GetParallelScale();
      camera->GetFocalPoint(values.focalPoint.GetDataPointer());
      cameras[windowId] = values;
    }
    return cameras;
  }

  /** The 2D windows end with the same cameras whether 'doc' was applied while shown or hidden. */
  void AssertHiddenApplyEndsAsShown(const nlohmann::json& doc, bool comparePositions,
                                    const QSize& size = QSize(900, 600), bool slicesKeptByTheShow = false)
  {
    const auto shown = this->TwoDCamerasAfterApplying(doc, true, size, false);
    const auto hidden = this->TwoDCamerasAfterApplying(doc, false, size, slicesKeptByTheShow);

    CPPUNIT_ASSERT_MESSAGE("Precondition: the document has 2D windows", !shown.empty());
    CPPUNIT_ASSERT_EQUAL_MESSAGE("The same 2D windows", shown.size(), hidden.size());
    for (const auto& [windowId, values] : shown)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The zoom of " + windowId.toStdString(), values.scale,
                                           hidden.at(windowId).scale, 1e-6);
      if (comparePositions)
      {
        CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera position of " + windowId.toStdString(), 0.0,
                                             (values.focalPoint - hidden.at(windowId).focalPoint).GetNorm(), 1e-6);
      }
    }
  }

  void Apply_WhileHidden_ThreeDWindowInZoomGroup_EndsAsAppliedWhileShown()
  {
    // A 3D window initializes its view in the deferred fit; that must not show the group's value
    // from before the fit on a 2D window fitted earlier. Both paths seed the zoom group from the
    // same window only because 'mxn__narrow' comes first in window-id order (the hidden path)
    // and in document order (the shown path).
    AddSquareImage();
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__narrow", "size": 20, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__wide", "size": 50, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__volume", "size": 30, "view_direction": "axial", "render_mode": "3d",
          "links": { "selection": "main", "time": "global", "zoom": "z" } }
      ] }
    })json");

    this->AssertHiddenApplyEndsAsShown(doc, false);
  }

  void Apply_WhileHidden_FocusContextPreset_EndsAsAppliedWhileShown()
  {
    // The shipped preset as the layout a display opens with. In a portrait editor the working
    // plane is taller than wide, so its fit differs from the camera it was built with. Only
    // the 2D windows' slices are compared: a 3D window shows no slice.
    AddSquareImage();
    const auto resource = us::ModuleRegistry::GetModule("MitkQtWidgets")->GetResource("mxnLayout_02_focusContext.json");
    CPPUNIT_ASSERT(resource.IsValid());
    us::ModuleResourceStream stream(resource);
    const auto doc = nlohmann::json::parse(stream);

    this->AssertHiddenApplyEndsAsShown(doc, false, QSize(600, 900), true);
  }

  void Apply_WhileHidden_ThreeDWindowSortsFirst_ZoomGroupEndsAsAppliedWhileShown()
  {
    // A 3D window that comes first initializes its view before the 2D windows are fitted. The
    // projection that follows seeds the 2D windows' zoom group, which the 3D window is not in,
    // from the first of them; it must find that camera fitted.
    AddSquareImage();
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__a3d", "size": 30, "view_direction": "axial", "render_mode": "3d",
          "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__b", "size": 20, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z", "pan": "p" } },
        { "type": "window", "id": "mxn__c", "size": 50, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z", "pan": "p" } }
      ] }
    })json");

    this->AssertHiddenApplyEndsAsShown(doc, true);
  }

  void Apply_WhileHidden_ThreeDWindowsAroundTwoD_ZoomGroupEndsAsAppliedWhileShown()
  {
    // The deferred fit initializes the 3D windows in window-id order, 'mxn__a3d' first. The
    // group's first member in layout order, 'mxn__z3d', still has the camera of its 2D
    // construction then, hundreds of meters from its plane; the group must not take that.
    AddSquareImage();
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__z3d", "size": 40, "view_direction": "axial", "render_mode": "3d",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__narrow", "size": 20, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__a3d", "size": 40, "view_direction": "axial", "render_mode": "3d",
          "links": { "selection": "main", "time": "global", "zoom": "z" } }
      ] }
    })json");

    {
      auto editor = MakeEditor();
      editor->resize(900, 600);
      const VtkSizeFollowsWidget vtkSizes;
      editor->ApplyLayout(doc);
      editor->show();
      Pump();
      for (const auto& windowId : { QStringLiteral("mxn__z3d"), QStringLiteral("mxn__a3d") })
      {
        const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(CameraOf(*editor, windowId));
        CPPUNIT_ASSERT_MESSAGE("The 3D window " + windowId.toStdString()
                                 + " frames the 16 mm image; it shows a half-height of "
                                 + std::to_string(halfHeight) + " mm",
                               halfHeight < 100.0);
      }
    }
    this->AssertHiddenApplyEndsAsShown(doc, false);
  }

  static nlohmann::json TwoAxialWindowsDoc()
  {
    return nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__narrow", "size": 20, "view_direction": "axial",
          "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__wide", "size": 80, "view_direction": "axial",
          "links": { "selection": "main", "time": "global" } }
      ] }
    })json");
  }

  static vtkCamera* CameraOf(const QmitkMxNMultiWidget& editor, const QString& windowId)
  {
    return mitk::BaseRenderer::GetInstance(editor.GetRenderWindowWidget(windowId)->GetRenderWindow()->GetVtkRenderWindow())
      ->GetVtkRenderer()
      ->GetActiveCamera();
  }

  void Apply_WhileHidden_CameraSetBeforeShowIsKept()
  {
    // A REST client may apply a layout to an editor whose tab is hidden and
    // then set a window's camera. The fit the display defers until it is
    // shown must not replace that camera.
    AddSquareImage();
    const auto doc = TwoAxialWindowsDoc();
    const auto fitted = this->ParallelScalesAfterApplying(doc, true);

    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->ApplyLayout(doc);
    const double zoomed = 0.5 * fitted.at("mxn__wide");
    editor->SetCamera("mxn__wide", [zoomed](mitk::BaseRenderer* renderer)
                      { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(zoomed); });
    editor->show();
    Pump();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera set while hidden is kept", zoomed,
                                         CameraOf(*editor, "mxn__wide")->GetParallelScale(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The other window is fitted to its size", fitted.at("mxn__narrow"),
                                         CameraOf(*editor, "mxn__narrow")->GetParallelScale(), 1e-6);
  }

  void Apply_WhileHidden_PartialCameraChange_KeepsTheFit()
  {
    // A camera change that leaves the zoom alone, such as a pan over REST,
    // must not cost a window built while hidden the fit to its size.
    AddSquareImage();
    const auto doc = TwoAxialWindowsDoc();
    const auto fitted = this->ParallelScalesAfterApplying(doc, true);

    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->ApplyLayout(doc);
    double focalPoint[3];
    double position[3];
    CameraOf(*editor, "mxn__narrow")->GetFocalPoint(focalPoint);
    CameraOf(*editor, "mxn__narrow")->GetPosition(position);
    focalPoint[0] += 3.0;
    position[0] += 3.0;
    editor->SetCamera("mxn__narrow", [focalPoint, position](mitk::BaseRenderer* renderer)
                      {
                        auto* camera = renderer->GetVtkRenderer()->GetActiveCamera();
                        camera->SetFocalPoint(focalPoint);
                        camera->SetPosition(position);
                      });
    editor->show();
    Pump();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The window is fitted to its size", fitted.at("mxn__narrow"),
                                         CameraOf(*editor, "mxn__narrow")->GetParallelScale(), 1e-6);
    double shownFocalPoint[3];
    CameraOf(*editor, "mxn__narrow")->GetFocalPoint(shownFocalPoint);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The pan is kept", focalPoint[0], shownFocalPoint[0], 1e-6);
  }

  void Apply_WhileHidden_CameraPositionSetBeforeShow_KeepsTheGroupZoom()
  {
    // Both windows share a zoom group, seeded by the narrow one. The wide one
    // shows less of the square image and stands at its limit; a position set
    // on it while hidden must not pass that limit on once it is shown.
    AddSquareImage();
    auto doc = TwoAxialWindowsDoc();
    for (auto& window : doc["root"]["children"])
      window["links"]["zoom"] = "z";
    const auto fitted = this->ParallelScalesAfterApplying(doc, true);

    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->ApplyLayout(doc);
    double focalPoint[3];
    CameraOf(*editor, "mxn__wide")->GetFocalPoint(focalPoint);
    mitk::Point2D position;
    position[0] = focalPoint[0];
    position[1] = focalPoint[1];
    editor->SetCameraPosition("mxn__wide", position);
    editor->show();
    Pump();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The group keeps the narrow window's fit", fitted.at("mxn__narrow"),
                                         CameraOf(*editor, "mxn__narrow")->GetParallelScale(), 1e-6);
    CPPUNIT_ASSERT_MESSAGE("Fixture: the wide window stands at its zoom-out limit",
                           editor->GetCameraProjection("mxn__wide")->zoomLimited);
  }

  void Apply_WhileHidden_PartialCameraChangeOnThreeDWindow_KeepsTheViewInitialization()
  {
    // A 3D window built while hidden is initialized as a 3D view once shown;
    // until then it has the camera of its 2D construction, which shows
    // nothing. Changing only the view angle must not keep that camera.
    AddSquareImage();
    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__slice", "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__volume", "view_direction": "coronal", "render_mode": "3d",
          "links": { "selection": "main", "time": "global" } }
      ] }
    })json"));
    editor->SetCamera("mxn__volume", [](mitk::BaseRenderer* renderer)
                      { renderer->GetVtkRenderer()->GetActiveCamera()->SetViewAngle(20.0); });
    editor->show();
    Pump();

    auto* camera = CameraOf(*editor, "mxn__volume");
    const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(camera);
    CPPUNIT_ASSERT_MESSAGE("The 3D window frames the 16 mm image; it shows a half-height of "
                             + std::to_string(halfHeight) + " mm",
                           halfHeight < 100.0);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The view angle is kept", 20.0, camera->GetViewAngle(), 1e-6);
  }

  /** The cameras' parallel scales after applying 'doc' and then setting the
   *  zoom of the windows in 'zooms', on an editor shown before or only after. */
  std::map<QString, double> ParallelScalesAfterSettingZooms(const nlohmann::json& doc,
                                                           const std::map<QString, double>& zooms, bool shownBefore)
  {
    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    if (shownBefore)
    {
      editor->show();
      Pump();
    }
    editor->ApplyLayout(doc);
    if (shownBefore)
    {
      Pump();
    }
    for (const auto& [windowId, zoom] : zooms)
    {
      editor->SetCamera(windowId, [zoom = zoom](mitk::BaseRenderer* renderer)
                        { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(zoom); });
    }
    editor->show();
    Pump();

    std::map<QString, double> scales;
    for (const auto& windowId : WindowIds(*editor))
    {
      scales[windowId] = CameraOf(*editor, windowId)->GetParallelScale();
    }
    return scales;
  }

  void Apply_WhileHidden_CamerasSetOnGroupMembers_EndAsSetWhileShown()
  {
    // On a shown display a camera a client sets becomes its window's zoom
    // group's value, so the group shows the one set last. A layout applied
    // while hidden must end the same, with the cameras set before the
    // display is shown.
    AddSquareImage();
    const auto doc = nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__a", "size": 20, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__b", "size": 40, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } },
        { "type": "window", "id": "mxn__c", "size": 40, "view_direction": "axial",
          "links": { "selection": "main", "time": "global", "zoom": "z" } }
      ] }
    })json");
    const double converged = this->ParallelScalesAfterApplying(doc, true).at("mxn__a");
    const std::map<QString, double> zooms{ { "mxn__b", 0.5 * converged }, { "mxn__c", 0.75 * converged } };

    // The wider windows show it as far as their zoom-out limit allows.
    const auto shown = this->ParallelScalesAfterSettingZooms(doc, zooms, true);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Fixture: on a shown display the narrow window shows the zoom set last "
                                         "in its group",
                                         zooms.at("mxn__c"), shown.at("mxn__a"), 1e-6);
    const auto hidden = this->ParallelScalesAfterSettingZooms(doc, zooms, false);
    for (const auto& [windowId, scale] : shown)
    {
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The camera of " + windowId.toStdString() + " ends as on a shown display",
                                           scale, hidden.at(windowId), 1e-6);
    }
  }

  void Apply_WhileHidden_HiddenDuringTheDeferredFit_KeepsTheCameraAndFitsOnShow()
  {
    // A timer or a queued call can hide the display while the fit deferred
    // for showing lets the event loop lay the cells out. Hidden cells cannot
    // be fitted; they wait for the next show, and a camera set for them while
    // hidden must outlast that fit as it outlasts any other.
    AddSquareImage();
    const auto doc = TwoAxialWindowsDoc();
    const auto fitted = this->ParallelScalesAfterApplying(doc, true);

    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    auto* widget = editor.get();
    editor->ApplyLayout(doc);
    const double zoomed = 0.5 * fitted.at("mxn__wide");
    editor->SetCamera("mxn__wide", [zoomed](mitk::BaseRenderer* renderer)
                      { renderer->GetVtkRenderer()->GetActiveCamera()->SetParallelScale(zoomed); });

    // Posted again until the display is busy, so it hides the display from
    // inside the deferred fit's event pass, whenever that runs.
    bool hiddenDuringFit = false;
    int attempts = 0;
    std::function<void()> hideWhenBusy;
    hideWhenBusy = [widget, &hiddenDuringFit, &attempts, &hideWhenBusy]()
    {
      if (widget->IsBusy())
      {
        hiddenDuringFit = true;
        widget->hide();
      }
      else if (++attempts < 100)
      {
        QMetaObject::invokeMethod(widget, hideWhenBusy, Qt::QueuedConnection);
      }
    };
    editor->show();
    QMetaObject::invokeMethod(widget, hideWhenBusy, Qt::QueuedConnection);
    Pump();
    CPPUNIT_ASSERT_MESSAGE("Fixture: the display is hidden while the deferred fit lays the cells out",
                           hiddenDuringFit && !editor->isVisible());
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("While hidden the window keeps the camera set for it", zoomed,
                                         CameraOf(*editor, "mxn__wide")->GetParallelScale(), 1e-6);

    editor->show();
    Pump();
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Once shown, the camera set while hidden is kept", zoomed,
                                         CameraOf(*editor, "mxn__wide")->GetParallelScale(), 1e-6);
    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("The other window is fitted to its size", fitted.at("mxn__narrow"),
                                         CameraOf(*editor, "mxn__narrow")->GetParallelScale(), 1e-6);
  }

  void Apply_WhileShowing_LeavesNoStaleFitForReusedIds()
  {
    // A layout applied while the fit deferred for showing is still queued
    // rebuilds the cells under the same ids. The new cells are fitted by the
    // load; the deferred fit of the old ones must not linger and later reset
    // the new cells' cameras.
    AddSquareImage();
    const auto doc = TwoAxialWindowsDoc();
    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->ApplyLayout(doc);
    editor->show();
    editor->ApplyLayout(doc);
    Pump();

    const double zoomed = 0.5 * CameraOf(*editor, "mxn__wide")->GetParallelScale();
    CameraOf(*editor, "mxn__wide")->SetParallelScale(zoomed);
    editor->hide();
    editor->show();
    Pump();

    CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("A zoom set after the load survives hiding and showing", zoomed,
                                         CameraOf(*editor, "mxn__wide")->GetParallelScale(), 1e-6);
  }

  void GridOperation_WhileShowing_FitsTheDeferredCellsAfterwards()
  {
    // Cells built while hidden wait for the display to be shown. A grid
    // operation running when it is shown must not leave them unfitted until
    // the display is hidden and shown again.
    AddSquareImage();
    auto editor = MakeEditor();
    editor->resize(900, 600);
    const VtkSizeFollowsWidget vtkSizes;
    editor->SetLayout(1, 2);
    const auto deferred = WindowIds(*editor);
    editor->show();
    editor->AddGridColumn();
    // The deferred fit retries on a timer while the editor is busy.
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 250)
    {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }

    for (const auto& windowId : deferred)
    {
      AssertShowsWholePlane(*editor, windowId);
    }
  }

  void GridOperations_QueuedCallDuringTheFit_FindsTheEditorBusy()
  {
    // The fit of new cells pumps the event loop to lay them out. A queued
    // call it delivers - a REST request, say - must find the editor busy,
    // as during a layout load, or it could rebuild the cell tree under the
    // running operation.
    auto editor = MakeShownEditor(900, 600);
    auto* widget = editor.get();
    const std::pair<std::string, std::function<void()>> operations[] = {
      { "SetLayout", [widget]() { widget->SetLayout(1, 3); } },
      { "AddGridColumn", [widget]() { widget->AddGridColumn(); } },
      { "AddGridRow", [widget]() { widget->AddGridRow(); } } };
    for (const auto& [name, operation] : operations)
    {
      bool ran = false;
      bool busy = false;
      QMetaObject::invokeMethod(widget, [widget, &ran, &busy]() {
        ran = true;
        busy = widget->IsBusy();
      }, Qt::QueuedConnection);
      operation();
      CPPUNIT_ASSERT_MESSAGE("Fixture: " + name + " delivers the queued call", ran);
      CPPUNIT_ASSERT_MESSAGE("The queued call finds the editor busy during " + name, busy);
      Pump();
    }
  }

  void Apply_DeclaredSizes_SetTheProportions()
  {
    // Sizes are weights: only their ratio counts, however small they are.
    auto editor = MakeEditor();
    editor->resize(1200, 600);
    editor->show();
    Pump();

    for (const int scale : { 1, 100 })
    {
      auto doc = nlohmann::json::parse(R"json({
        "version": "3.0",
        "root": { "type": "split", "orientation": "horizontal", "children": [
          { "type": "window", "id": "mxn__large", "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
          { "type": "split", "orientation": "vertical", "children": [
            { "type": "window", "id": "mxn__top", "view_direction": "sagittal", "links": { "selection": "main", "time": "global" } },
            { "type": "window", "id": "mxn__bottom", "view_direction": "coronal", "links": { "selection": "main", "time": "global" } }
          ] }
        ] }
      })json");
      doc["root"]["children"][0]["size"] = 3 * scale;
      doc["root"]["children"][1]["size"] = 1 * scale;
      editor->ApplyLayout(doc);
      Pump();

      const double large = editor->GetRenderWindowWidget("mxn__large")->width();
      const double top = editor->GetRenderWindowWidget("mxn__top")->width();
      CPPUNIT_ASSERT_DOUBLES_EQUAL_MESSAGE("Weights 3:1 at scale " + std::to_string(scale), 3.0, large / top, 0.1);
    }
  }

  void Apply_ThreeDWindow_FramesTheData()
  {
    // Every cell is constructed as 2D, with a camera hundreds of meters away
    // from its plane. A window the layout declares 3D must be initialized like
    // a cell switched to 3D later; kept, that camera shows nothing.
    AddSquareImage();
    auto editor = MakeEditor();
    editor->resize(900, 600);
    editor->show();
    Pump();
    const VtkSizeFollowsWidget vtkSizes;

    editor->ApplyLayout(nlohmann::json::parse(R"json({
      "version": "3.0",
      "root": { "type": "split", "orientation": "horizontal", "children": [
        { "type": "window", "id": "mxn__slice", "view_direction": "axial", "links": { "selection": "main", "time": "global" } },
        { "type": "window", "id": "mxn__volume", "view_direction": "coronal", "render_mode": "3d",
          "links": { "selection": "main", "time": "global" } }
      ] }
    })json"));
    Pump();

    auto* renderer = mitk::BaseRenderer::GetInstance(
      editor->GetRenderWindowWidget("mxn__volume")->GetRenderWindow()->GetVtkRenderWindow());
    const double halfHeight = QmitkMxN3DCamera::VisibleHalfHeight(renderer->GetVtkRenderer()->GetActiveCamera());
    CPPUNIT_ASSERT_MESSAGE("The 3D window frames the 16 mm image; it shows a half-height of "
                             + std::to_string(halfHeight) + " mm",
                           halfHeight < 100.0);
  }

};

MITK_TEST_SUITE_REGISTRATION(QmitkMxNLayoutV3)
