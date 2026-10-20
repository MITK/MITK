MITK_CREATE_MODULE(
  DEPENDS MitkQtWidgets MitkQtWidgetsExt MitkMatchPointRegistration
  PACKAGE_DEPENDS Qt6|Core CTK|CTKWidgets
)

if(BUILD_TESTING)
  add_subdirectory(test)
endif()
