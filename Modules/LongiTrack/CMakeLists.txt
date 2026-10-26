mitk_create_module(
  AUTOMOC
  DEPENDS
    MitkImageStatisticsUI
    MitkMultilabel
    MitkQtWidgets
    MitkSceneSerialization
    MitkSegmentation
    MitkVolumeVisualization
  PACKAGE_DEPENDS
    PRIVATE ITK|IONRRD
)

if(BUILD_TESTING)
  add_subdirectory(test)
endif()
