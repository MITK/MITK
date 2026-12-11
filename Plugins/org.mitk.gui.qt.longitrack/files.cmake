set(SRC_CPP_FILES
)

set(INTERNAL_CPP_FILES
  mitkPluginActivator.cpp
  QmitkLongiTrackActiveCase.cpp
  QmitkLongiTrackClientInstall.cpp
  QmitkLongiTrackDisplays.cpp
  QmitkLongiTrackExplorationView.cpp
  QmitkLongiTrackMockBackend.cpp
  QmitkLongiTrackPreferencePage.cpp
  QmitkLongiTrackTimepointsDialog.cpp
  QmitkLongiTrackTrackingDisplayPreferencePage.cpp
  QmitkLongiTrackView.cpp
  QmitkLongiTrackViewIcons.cpp
  QmitkLongiTrackViewSwitch.cpp
)

set(MOC_H_FILES
  src/internal/mitkPluginActivator.h
  src/internal/QmitkLongiTrackActiveCase.h
  src/internal/QmitkLongiTrackExplorationView.h
  src/internal/QmitkLongiTrackPreferencePage.h
  src/internal/QmitkLongiTrackTimepointsDialog.h
  src/internal/QmitkLongiTrackTrackingDisplayPreferencePage.h
  src/internal/QmitkLongiTrackView.h
  src/internal/QmitkLongiTrackViewSwitch.h
)

set(CACHED_RESOURCE_FILES
  plugin.xml
  resources/ExplorationView.svg
  resources/LongiTrackExploration.json
  resources/LongiTrackTracking.json
  resources/TrackingView.svg
)

set(QRC_FILES
  resources/LongiTrack.qrc
)

foreach(file ${SRC_CPP_FILES})
  set(CPP_FILES ${CPP_FILES} src/${file})
endforeach(file ${SRC_CPP_FILES})

foreach(file ${INTERNAL_CPP_FILES})
  set(CPP_FILES ${CPP_FILES} src/internal/${file})
endforeach(file ${INTERNAL_CPP_FILES})
