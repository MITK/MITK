mitk_create_module(
  AUTOMOC
  DEPENDS
    MitkImageStatisticsUI
    MitkMultilabel
    MitkPythonHelper
    MitkPythonInstaller
    MitkPythonWorker
    MitkQtWidgets
    MitkSceneSerialization
    MitkSegmentation
    MitkVolumeVisualization
  PACKAGE_DEPENDS
    PRIVATE ITK|IONRRD
)

if(TARGET ${MODULE_TARGET})
  if(BUILD_TESTING)
    add_subdirectory(test)
  endif()
endif()
