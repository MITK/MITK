# The dynamic layout tests classify real multi-label segmentations, which
# MitkQtWidgets itself only knows by class name.
MITK_CREATE_MODULE_TESTS(EXTRA_DEPENDS MitkMultilabel)

mitkAddCustomModuleTest(QmitkDataStorageListModelTest QmitkDataStorageListModelTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkDataStorageSimpleTreeModelTest QmitkDataStorageSimpleTreeModelTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkDataStorageTreeModelTest QmitkDataStorageTreeModelTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkAbstractNodeSelectionWidgetTest QmitkAbstractNodeSelectionWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkSingleNodeSelectionWidgetTest QmitkSingleNodeSelectionWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkNodeSelectionDialogTest QmitkNodeSelectionDialogTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkIconThemeTest QmitkIconThemeTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkButtonOverlayWidgetTest QmitkButtonOverlayWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkCitationCardTest QmitkCitationCardTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkLineCompletionTextEditTest QmitkLineCompletionTextEditTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkLinkHandlerTest QmitkLinkHandlerTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkLineEditLevelWindowWidgetTest QmitkLineEditLevelWindowWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxN3DCellTest QmitkMxN3DCellTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNExplicitNameTest QmitkMxNExplicitNameTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNLayoutV2Test QmitkMxNLayoutV2Test
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNGeometryAuthorityTest QmitkMxNGeometryAuthorityTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNLayoutV3Test QmitkMxNLayoutV3Test
  -platform minimal
)

# The example plugin's layouts are read from the source tree, so they are
# checked even when the examples are not built.
mitkAddCustomModuleTest(QmitkMxNLayoutLockTest QmitkMxNLayoutLockTest
  -platform minimal
  ${MITK_SOURCE_DIR}/Examples/Plugins/org.mitk.example.gui.mxneditor/resources
)

mitkAddCustomModuleTest(QmitkMxNGridOpsTest QmitkMxNGridOpsTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNNavLinksTest QmitkMxNNavLinksTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNLayoutEditorWidgetTest QmitkMxNLayoutEditorWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNArrangeModeTest QmitkMxNArrangeModeTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNCellNameTest QmitkMxNCellNameTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNCellOverlayTest QmitkMxNCellOverlayTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNDynamicLayoutDialogTest QmitkMxNDynamicLayoutDialogTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNDynamicLayoutTest QmitkMxNDynamicLayoutTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNNavigatorTest QmitkMxNNavigatorTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNGroupStateTest QmitkMxNGroupStateTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNFirstInitializationTest QmitkMxNFirstInitializationTest
  -platform minimal
)

mitkAddCustomModuleTest(mitkMxNSliceAxisTest mitkMxNSliceAxisTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNPresetsTest QmitkMxNPresetsTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNSyncGroupApiTest QmitkMxNSyncGroupApiTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNSynchronizeScopeTest QmitkMxNSynchronizeScopeTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNSyncPeekTest QmitkMxNSyncPeekTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkMxNUtilityStripTest QmitkMxNUtilityStripTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkRenderWindowDataStorageTreeModelTest QmitkRenderWindowDataStorageTreeModelTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkRenderWindowProximityTest QmitkRenderWindowProximityTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkStdMultiWidgetTest QmitkStdMultiWidgetTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkSynchronizedWidgetConnectorTest QmitkSynchronizedWidgetConnectorTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkRunInputBlockingTest QmitkRunInputBlockingTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkRunAsyncBlockingTest QmitkRunAsyncBlockingTest
  -platform minimal
)

# The v3 layout documents shipped outside this module's resources - the
# schema's own examples and the REST API's example - must load. The
# Workbench style sheets pin the colours the reserved sync group copies.
if(TARGET MitkQtWidgetsTestDriver)
  target_compile_definitions(MitkQtWidgetsTestDriver PRIVATE
    MITK_MXN_LAYOUT_V3_SCHEMA_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../resource/mxn-layout-v3.schema.json"
    MITK_REST_API_OPENAPI_PATH="${MITK_SOURCE_DIR}/Modules/RESTAPI/resource/openapi.json"
    MITK_DARKSTYLE_QSS_PATH="${MITK_SOURCE_DIR}/Plugins/org.blueberry.ui.qt/resources/darkstyle.qss"
    MITK_LIGHTSTYLE_QSS_PATH="${MITK_SOURCE_DIR}/Plugins/org.blueberry.ui.qt/resources/lightstyle.qss"
  )
endif()

# Schema validation of the MxN v2 layout (schema examples, in-tree preset,
# MITK-Data fixtures) is exercised by the pytest suite in
# Modules/Python/test/pytest/test_layout/test_schema_round_trip.py. That
# suite runs cross-platform inside the embedded-Python venv set up by
# mitkPythonBindingsTest, which now also installs 'jsonschema'.

# Behavioural tests for the v1 -> v2 migration script. The script's
# self-validation covers structural drift; this unittest pins
# behavioural details (group naming convention, selectAll first-encounter,
# pre-order widget numbering, sibling-size GCD reduction, root wrapping).
# Stays cross-OS (no Linux gate) because the unittest runs against the
# Python stdlib only and verifies code behaviour, which is worth
# exercising on every supported platform.
if(MITK_USE_Python3 AND BUILD_TESTING)
  add_test(
    NAME mitkMxNLayoutMigrationScriptTest
    COMMAND ${Python3_EXECUTABLE} -m unittest
            -v test_migrate_mxn_layout
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  set_tests_properties(mitkMxNLayoutMigrationScriptTest PROPERTIES
    LABELS "MxN;Migration")
endif()
