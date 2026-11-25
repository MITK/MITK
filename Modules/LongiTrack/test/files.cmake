set(H_FILES
  mitkLongiTrackLogCapture.h
  mitkLongiTrackStubBackend.h
  QmitkTestQApplication.h
)

set(MODULE_TESTS
  mitkLockFileTest.cpp
  mitkLongiTrackCaseTest.cpp
  mitkLongiTrackExplorationTest.cpp
  mitkLongiTrackFakeBackendTest.cpp
  mitkLongiTrackLesionEntryTest.cpp
  mitkLongiTrackMaskTransferTest.cpp
  mitkLongiTrackOutsideChangesTest.cpp
  mitkLongiTrackPairOverviewTest.cpp
  mitkLongiTrackPersistenceTest.cpp
  mitkLongiTrackQualityTest.cpp
  mitkLongiTrackScanCacheTest.cpp
  mitkLongiTrackScanFileTest.cpp
  mitkLongiTrackScanFolderSweepTest.cpp
  mitkLongiTrackSessionTest.cpp
  mitkLongiTrackVolumesTest.cpp
  mitkLongiTrackWorkerBackendTest.cpp
)

set(MODULE_RENDERING_TESTS
  mitkLongiTrackFitTest.cpp
  mitkLongiTrackPointGestureTest.cpp
  mitkLongiTrackWindowAnchorTest.cpp
)

set(MODULE_CUSTOM_TESTS
  QmitkLongiTrackDecisionPlatesTest.cpp
  QmitkLongiTrackGlyphsTest.cpp
  mitkLongiTrackDICOMSegTest.cpp
  mitkLongiTrackDisplayTest.cpp
  mitkLongiTrackPointSetInteractionTest.cpp
)
