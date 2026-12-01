MITK_CREATE_MODULE_TESTS()

mitkAddCustomModuleTest(QmitkWidgetInspectorTest QmitkWidgetInspectorTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkGuiDriverTest QmitkGuiDriverTest
  -platform minimal
)

mitkAddCustomModuleTest(mitkGuiTestingRoutesTest mitkGuiTestingRoutesTest
  -platform minimal
)
