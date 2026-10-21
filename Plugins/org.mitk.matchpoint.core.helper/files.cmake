set(SRC_CPP_FILES
  mitkMAPAlgorithmCatalog.cpp
  mitkMAPAlgorithmInfoSelection.cpp
  mitkMAPAlgorithmInfoObject.cpp
)

set(INTERNAL_CPP_FILES
  org_mitk_matchpoint_core_helper_Activator.cpp
  MatchPointBrowserPreferencesPage.cpp
  MatchPointBrowserConstants.cpp
  QmitkDirectoryListWidget.cpp
  QmitkFileListWidget.cpp
)

if(MITK_HAS_RESTAPI)
  list(APPEND INTERNAL_CPP_FILES QmitkRegistrationRestRoutes.cpp)
endif()

set(UI_FILES
  src/internal/QmitkPathListWidget.ui
)

set(H_FILES
  src/MatchPointBrowserConstants.h
  src/mitkMAPAlgorithmCatalog.h
  src/mitkMAPAlgorithmInfoSelection.h
  src/mitkMAPAlgorithmInfoObject.h
)

set(MOC_H_FILES
  src/internal/org_mitk_matchpoint_core_helper_Activator.h
  src/internal/MatchPointBrowserPreferencesPage.h
  src/internal/QmitkDirectoryListWidget.h
  src/internal/QmitkFileListWidget.h
)

# list of resource files which can be used by the plug-in
# system without loading the plug-ins shared library,
# for example the icon used in the menu and tabs for the
# plug-in views in the workbench
set(CACHED_RESOURCE_FILES
  plugin.xml
  resources/MAPRegData.svg
)

# list of Qt .qrc files which contain additional resources
# specific to this plugin
set(QRC_FILES
  resources/QmitkMatchPointCore.qrc
)

foreach(file ${SRC_CPP_FILES})
  set(CPP_FILES ${CPP_FILES} src/${file})
endforeach(file ${SRC_CPP_FILES})

foreach(file ${INTERNAL_CPP_FILES})
  set(CPP_FILES ${CPP_FILES} src/internal/${file})
endforeach(file ${INTERNAL_CPP_FILES})

