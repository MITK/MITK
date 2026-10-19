mitk_create_module(
  AUTOMOC
  DEPENDS
    MitkMultilabel
    MitkQtWidgets
    MitkSegmentation
)

if(BUILD_TESTING)
  add_subdirectory(test)
endif()
