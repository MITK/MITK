MITK_CREATE_MODULE_TESTS()

# Fusion, as in the applications on macOS: the native style of macOS draws
# through the native platform and crashes on the minimal one.

mitkAddCustomModuleTest(QmitkWidgetInspectorTest QmitkWidgetInspectorTest
  -platform minimal -style fusion
)

mitkAddCustomModuleTest(QmitkGuiDriverTest QmitkGuiDriverTest
  -platform minimal -style fusion
)

# Where widget pixels and screen pixels differ, as on scaled screens, a mix-up
# of the two shows only there.
mitkAddCustomModuleTest(QmitkGuiDriverTest_ScaledScreen QmitkGuiDriverTest
  -platform minimal -style fusion
)

if(TEST QmitkGuiDriverTest_ScaledScreen)
  set_property(TEST QmitkGuiDriverTest_ScaledScreen PROPERTY ENVIRONMENT "QT_SCALE_FACTOR=2" APPEND)
endif()

mitkAddCustomModuleTest(mitkGuiTestingRoutesTest mitkGuiTestingRoutesTest
  -platform minimal -style fusion
)
