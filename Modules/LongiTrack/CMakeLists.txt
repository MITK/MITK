mitk_create_module(
  AUTOMOC
  DEPENDS
    MitkImageStatisticsUI
    MitkMultilabel
    MitkQtWidgets
    MitkSceneSerialization
    MitkSegmentation
    MitkVolumeVisualization
)

if(BUILD_TESTING)
  add_subdirectory(test)
endif()
