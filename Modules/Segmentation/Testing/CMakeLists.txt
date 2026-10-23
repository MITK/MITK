MITK_CREATE_MODULE_TESTS(EXTRA_DEPENDS MitkSceneSerialization)

# The single-image scene test needs DICOM input. dcmqi's checked-in ct-3slice
# series serves, as for Multilabel's DICOM SEG tests; a build without the dcmqi
# source tree skips the registration rather than failing the run. The directory
# reaches the test through a compile definition, because a CppUnit fixture
# cannot read the driver's argv.
set(_dicomSegCt3SliceDir "${MITK_EXTERNAL_PROJECT_PREFIX}/src/DCMQI/data/segmentations/ct-3slice")

if(EXISTS "${_dicomSegCt3SliceDir}/01.dcm")
  mitkAddCustomModuleTest(mitkSingleImageSceneDICOMPropertiesTest mitkSingleImageSceneDICOMPropertiesTest)

  if(TARGET ${TESTDRIVER})
    file(TO_CMAKE_PATH "${_dicomSegCt3SliceDir}" _dicomSegCt3SliceBakedDir)
    target_compile_definitions(${TESTDRIVER} PRIVATE
      MITK_SEGMENTATION_DCMQI_CT3SLICE_DIR="${_dicomSegCt3SliceBakedDir}")
  endif()
else()
  message(STATUS "MITK Segmentation: skipping mitkSingleImageSceneDICOMPropertiesTest "
    "(dcmqi ct-3slice source DICOMs not found under ${MITK_EXTERNAL_PROJECT_PREFIX}/src/DCMQI).")
endif()

#mitkAddCustomModuleTest(mitkSegmentationInterpolationTest mitkSegmentationInterpolationTest ${MITK_DATA_DIR}/interpolation_test_manual.nrrd ${MITK_DATA_DIR}/interpolation_test_result.nrrd)
