set(MODULE_TESTS
  QmitkIOUtilSaveFilterTest.cpp
)

if(BUG_15479_FIXED)
  # test fails easily on MacOS, rarely on Windows, needs to be fixed before permanent activation (bug 15479)
  list(APPEND MODULE_TESTS QmitkThreadedLogTest.cpp)
endif()

set(MODULE_CUSTOM_TESTS
  QmitkDataStorageListModelTest.cpp
  QmitkDataStorageSimpleTreeModelTest.cpp
  QmitkDataStorageTreeModelTest.cpp
  QmitkAbstractNodeSelectionWidgetTest.cpp
  QmitkSingleNodeSelectionWidgetTest.cpp
  QmitkButtonOverlayWidgetTest.cpp
  QmitkIconThemeTest.cpp
  QmitkLineCompletionTextEditTest.cpp
  QmitkLinkHandlerTest.cpp
  QmitkMxN3DCellTest.cpp
  QmitkMxNExplicitNameTest.cpp
  QmitkMxNFirstInitializationTest.cpp
  QmitkMxNGeometryAuthorityTest.cpp
  QmitkMxNLayoutV2Test.cpp
  QmitkMxNLayoutV3Test.cpp
  QmitkMxNLayoutLockTest.cpp
  QmitkMxNGridOpsTest.cpp
  QmitkMxNGroupStateTest.cpp
  mitkMxNSliceAxisTest.cpp
  QmitkMxNNavLinksTest.cpp
  QmitkMxNLayoutEditorWidgetTest.cpp
  QmitkMxNArrangeModeTest.cpp
  QmitkMxNCellNameTest.cpp
  QmitkMxNCellOverlayTest.cpp
  QmitkMxNDynamicLayoutDialogTest.cpp
  QmitkMxNDynamicLayoutTest.cpp
  QmitkMxNNavigatorTest.cpp
  QmitkMxNPresetsTest.cpp
  QmitkMxNSyncGroupApiTest.cpp
  QmitkMxNSynchronizeScopeTest.cpp
  QmitkMxNSyncPeekTest.cpp
  QmitkMxNUtilityStripTest.cpp
  QmitkRenderWindowDataStorageTreeModelTest.cpp
  QmitkRenderWindowProximityTest.cpp
  QmitkStdMultiWidgetTest.cpp
  QmitkSynchronizedWidgetConnectorTest.cpp
  QmitkRunInputBlockingTest.cpp
)
