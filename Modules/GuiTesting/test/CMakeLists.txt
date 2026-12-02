MITK_CREATE_MODULE_TESTS()

mitkAddCustomModuleTest(QmitkWidgetInspectorTest QmitkWidgetInspectorTest
  -platform minimal
)

mitkAddCustomModuleTest(QmitkGuiDriverTest QmitkGuiDriverTest
  -platform minimal
)

# Where widget pixels and screen pixels differ, as on scaled screens, a mix-up
# of the two shows only there.
mitkAddCustomModuleTest(QmitkGuiDriverTest_ScaledScreen QmitkGuiDriverTest
  -platform minimal
)

if(TEST QmitkGuiDriverTest_ScaledScreen)
  set_property(TEST QmitkGuiDriverTest_ScaledScreen PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=2" APPEND)
endif()

mitkAddCustomModuleTest(mitkGuiTestingRoutesTest mitkGuiTestingRoutesTest
  -platform minimal
)
