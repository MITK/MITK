set(MODULE_TESTS
  mitkContourModelSetToImageFilterTest.cpp
  mitkImageToContourFilterTest.cpp
  mitkLabelGroupPlacerTest.cpp
  mitkSegmentationInterpolationTest.cpp
  mitkSegmentationTaskListIOTest.cpp
  mitkOtsuSegmentationFilterTest.cpp
  mitkOverwriteSliceFilterTest.cpp
  mitkOverwriteSliceFilterObliquePlaneTest.cpp
#  mitkToolManagerTest.cpp
  mitkToolManagerProviderTest.cpp
  mitkManualSegmentationToSurfaceFilterTest.cpp #new cpp unit style
  mitkToolInteractionTest.cpp
  mitkToolCanHandleTest.cpp
  mitkToolManagerExclusiveInteractionTest.cpp
  mitkSegWithPreviewToolAsyncTest.cpp
  mitkSegTool2DWriteBackTest.cpp
  mitkSegChangeOperationApplierTest.cpp
)

set(MODULE_CUSTOM_TESTS
  mitkSingleImageSceneDICOMPropertiesTest.cpp
)

set(MODULE_TESTIMAGE
  US4DCyl.nrrd
  Pic3D.nrrd
  Pic2DplusT.nrrd
  BallBinary30x30x30.nrrd
  Png2D-bw.png
)
